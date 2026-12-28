// Native macOS OpenGL backend for wgpu-hal 30.0.1.
// SPDX-License-Identifier: MIT OR Apache-2.0
//
// Uses the same HAL device / queue / shader translation as EGL and WGL.
// One context and mutex per instance, no EGL shim or capability impersonation.
// AppKit view association and updates occur only on the main thread.
use alloc::{sync::Arc, vec::Vec};
use core::{ffi::c_void, mem::ManuallyDrop, ptr, time::Duration};

use glow::HasContext;
use objc2::{
    class, msg_send,
    rc::{autoreleasepool, Allocated, Retained},
    runtime::{AnyObject, Bool},
    MainThreadMarker,
};
use parking_lot::{Mutex, MutexGuard, RwLock};
use raw_window_handle::{RawDisplayHandle, RawWindowHandle};

const LOCK_TIMEOUT: Duration = Duration::from_secs(6);
type CglContext = *mut c_void;
type CglPixelFormat = *mut c_void;

// NSOpenGLPixelFormatAttribute and CGLContextParameter values from the macOS SDK.
const PFA_DOUBLE_BUFFER: u32 = 5;
const PFA_COLOR_SIZE: u32 = 8;
const PFA_ALPHA_SIZE: u32 = 11;
const PFA_DEPTH_SIZE: u32 = 12;
const PFA_STENCIL_SIZE: u32 = 13;
const PFA_NO_RECOVERY: u32 = 72;
const PFA_ACCELERATED: u32 = 73;
const PFA_OPENGL_PROFILE: u32 = 99;
const PROFILE_3_2_CORE: u32 = 0x3200;
const CP_SWAP_INTERVAL: u32 = 222;

#[link(name = "AppKit", kind = "framework")]
unsafe extern "C" {}
#[link(name = "OpenGL", kind = "framework")]
unsafe extern "C" {
    fn CGLGetCurrentContext() -> CglContext;
    fn CGLSetCurrentContext(ctx: CglContext) -> i32;
    fn CGLLockContext(ctx: CglContext) -> i32;
    fn CGLUnlockContext(ctx: CglContext) -> i32;
    fn CGLGetVirtualScreen(ctx: CglContext, screen: *mut i32) -> i32;
    fn CGLDescribePixelFormat(pf: CglPixelFormat, screen: i32, attr: u32, value: *mut i32) -> i32;
    fn CGLSetParameter(ctx: CglContext, param: u32, value: *const i32) -> i32;
    fn CGLFlushDrawable(ctx: CglContext) -> i32;
}

struct Current {
    raw: CglContext,
    previous: CglContext,
}

impl Current {
    fn enter(raw: CglContext) -> Result<Self, i32> {
        unsafe {
            let previous = CGLGetCurrentContext();
            let e = CGLLockContext(raw);
            if e != 0 { return Err(e); }
            let e = CGLSetCurrentContext(raw);
            if e != 0 {
                let _ = CGLUnlockContext(raw);
                return Err(e);
            }
            Ok(Self { raw, previous })
        }
    }
}

impl Drop for Current {
    fn drop(&mut self) {
        unsafe {
            let e = CGLSetCurrentContext(self.previous);
            if e != 0 {
                // Don't keep our context current on this thread after releasing its lock.
                let _ = CGLSetCurrentContext(ptr::null_mut());
                log::error!("restore CGL context: {e}");
            }
            let e = CGLUnlockContext(self.raw);
            if e != 0 { log::error!("unlock CGL context: {e}"); }
        }
    }
}

// NSOpenGLContext is used from different threads only under the Rust mutex and
// CGL context lock. The retained NSView is never messaged or released off-main.
struct Native {
    object: Retained<AnyObject>,
    raw: CglContext,
    view: Option<Retained<AnyObject>>,
    view_epoch: u64,
}

// SAFETY: Native is only accessed through the mutex. View access/release is
// separately restricted to main; the raw CGL object belongs to object.
unsafe impl Send for Native {}

impl Native {
    fn clear_view(&mut self) {
        assert!(MainThreadMarker::new().is_some(), "clear drawable off-main");
        autoreleasepool(|_| unsafe {
            let _: () = msg_send![&*self.object, clearDrawable];
            let _: () = msg_send![&*self.object, setView: ptr::null::<AnyObject>()];
        });
        self.view.take();
    }

    fn attach_view(&mut self, view: *mut AnyObject) -> Result<(), crate::SurfaceError> {
        if MainThreadMarker::new().is_none() {
            return Err(crate::SurfaceError::Other("native CGL presentation requires the main thread"));
        }
        // Every attachment invalidates a deferred cleanup for an older surface.
        self.view_epoch = self.view_epoch.wrapping_add(1);
        autoreleasepool(|_| unsafe {
            if self.view.as_ref().map(Retained::as_ptr) != Some(view.cast_const()) {
                let retained = Retained::retain(view)
                    .ok_or(crate::SurfaceError::Other("NSView is unavailable"))?;
                let window: *mut AnyObject = msg_send![&*retained, window];
                if window.is_null() {
                    return Err(crate::SurfaceError::Lost);
                }
                let _: () = msg_send![&*retained, setWantsBestResolutionOpenGLSurface: Bool::YES];
                let _: () = msg_send![&*retained, setWantsLayer: Bool::YES];
                let _: () = msg_send![&*self.object, setView: &*retained];
                self.view = Some(retained);
            }
            // Refresh drawable geometry after a resize / display move.
            let _: () = msg_send![&*self.object, update];
            Ok(())
        })
    }

    fn finish(mut self) {
        self.clear_view();
        // Both retained AppKit objects are released on the main thread.
    }
}

struct Inner {
    gl: ManuallyDrop<glow::Context>,
    native: Option<Native>,
    // Keep the system-framework loader alive until all GL calls finish.
    _library: Option<libloading::Library>,
    // Measured at instance initialization on the actual native GL context.
    half_float_color: Option<bool>,
}

// SAFETY: every GL invocation is serialized through Mutex<Inner>.
// For the public external-context path the caller must keep its own context
// current for every invocation and drop, just as on platforms using EGL.
unsafe impl Send for Inner {}

impl Drop for Inner {
    fn drop(&mut self) {
        let current = self.native.as_ref().map(|n| Current::enter(n.raw));
        if matches!(&current, Some(Err(_))) {
            // Context loss: don't run glow's destructor against an unrelated context.
            log::error!("CGL context lost during destruction");
        } else {
            unsafe { ManuallyDrop::drop(&mut self.gl) };
        }
        drop(current);
        if let Some(native) = self.native.take() {
            if native.view.is_none() {
                // NSOpenGLContext itself is not main-thread restricted.
                drop(native);
            } else if MainThreadMarker::new().is_some() {
                native.finish();
            } else {
                // No lock held by caller and no synchronous wait for AppKit.
                dispatch2::DispatchQueue::main().exec_async(move || native.finish());
            }
        }
    }
}

#[derive(Clone)]
pub struct AdapterContext {
    inner: Arc<Mutex<Inner>>,
    // Immutable identity; querying ownership while a GL guard is held must not lock.
    raw: usize,
}

impl core::fmt::Debug for AdapterContext {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.debug_struct("CGL AdapterContext").finish_non_exhaustive()
    }
}

impl AdapterContext {
    pub fn is_owned(&self) -> bool {
        self.raw != 0
    }

    pub fn raw_context(&self) -> *mut c_void {
        self.raw as *mut c_void
    }

    fn lock_inner(&self) -> MutexGuard<'_, Inner> {
        self.inner.try_lock_for(LOCK_TIMEOUT)
            .expect("Could not lock native CGL adapter context")
    }

    #[track_caller]
    pub fn lock(&self) -> AdapterContextLock<'_> {
        let inner = self.lock_inner();
        AdapterContextLock::from_inner(inner)
            .expect("Native CGL context could not be made current")
    }

    fn same(&self, other: &Self) -> bool {
        Arc::ptr_eq(&self.inner, &other.inner)
    }

    fn detach_view(&self, view: *mut AnyObject) {
        let view = view as usize;
        let epoch = {
            let mut inner = self.lock_inner();
            let Some(native) = &mut inner.native else { return };
            if native.view.as_ref().map(|v| Retained::as_ptr(v) as usize) != Some(view) {
                return;
            }
            native.view_epoch = native.view_epoch.wrapping_add(1);
            native.view_epoch
        };
        let context = self.clone();
        let detach = move || {
            let mut inner = context.lock_inner();
            if let Some(native) = &mut inner.native {
                if native.view_epoch == epoch
                    && native.view.as_ref().map(|v| Retained::as_ptr(v) as usize) == Some(view)
                {
                    native.clear_view();
                }
            }
        };
        if MainThreadMarker::new().is_some() {
            detach();
        } else {
            // Surface drops may occur on a worker; never synchronously dispatch
            // while that worker might be awaited by the app's main thread.
            dispatch2::DispatchQueue::main().exec_async(detach);
        }
    }
}

pub struct AdapterContextLock<'a> {
    // Drop the current guard before releasing the mutex.
    _current: Option<Current>,
    inner: MutexGuard<'a, Inner>,
}

impl<'a> AdapterContextLock<'a> {
    pub(super) fn native_half_float_color(&self) -> Option<bool> { self.inner.half_float_color }

    fn from_inner(inner: MutexGuard<'a, Inner>) -> Result<Self, i32> {
        let current = inner.native.as_ref().map(|n| Current::enter(n.raw)).transpose()?;
        Ok(Self { _current: current, inner })
    }
}

impl core::ops::Deref for AdapterContextLock<'_> {
    type Target = glow::Context;
    fn deref(&self) -> &Self::Target { &self.inner.gl }
}

impl core::fmt::Debug for AdapterContextLock<'_> {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.debug_struct("AdapterContextLock").finish_non_exhaustive()
    }
}


// The desktop driver may omit promoted extension names on a core context.
// Do not force their advertised flags: test actual R/RG/RGBA16F attachments,
// both textures and renderbuffers, and verify additive draws by readback.
// Runs before a device exists, with the freshly created context current.
unsafe fn probe_half_float_color(gl: &glow::Context) -> bool {
    unsafe fn compile(gl: &glow::Context, kind: u32, src: &str) -> Option<glow::Shader> {
        unsafe {
            let shader = gl.create_shader(kind).ok()?;
            gl.shader_source(shader, src);
            gl.compile_shader(shader);
            if gl.get_shader_compile_status(shader) {
                Some(shader)
            } else {
                log::warn!("CGL half-float shader rejected: {}", gl.get_shader_info_log(shader));
                gl.delete_shader(shader);
                None
            }
        }
    }
    unsafe {
        let Some(vs) = compile(gl, glow::VERTEX_SHADER,
            "#version 330 core\n             const vec2 p[3]=vec2[3](vec2(-1,-1),vec2(3,-1),vec2(-1,3));\n             void main(){gl_Position=vec4(p[gl_VertexID],0,1);}")
        else { return false };
        let Some(fs) = compile(gl, glow::FRAGMENT_SHADER,
            "#version 330 core\n             layout(location=0) out vec4 c;\n             void main(){c=vec4(0.25,0.125,0.0625,0.125);}")
        else { gl.delete_shader(vs); return false };
        let program = match gl.create_program() {
            Ok(p) => p,
            Err(_) => { gl.delete_shader(vs); gl.delete_shader(fs); return false }
        };
        gl.attach_shader(program, vs);
        gl.attach_shader(program, fs);
        gl.link_program(program);
        gl.delete_shader(vs);
        gl.delete_shader(fs);
        if !gl.get_program_link_status(program) {
            log::warn!("CGL half-float program rejected: {}", gl.get_program_info_log(program));
            gl.delete_program(program);
            return false;
        }
        let vao = match gl.create_vertex_array() {
            Ok(v) => v,
            Err(_) => { gl.delete_program(program); return false }
        };
        let fbo = match gl.create_framebuffer() {
            Ok(f) => f,
            Err(_) => { gl.delete_vertex_array(vao); gl.delete_program(program); return false }
        };
        gl.bind_vertex_array(Some(vao));
        gl.use_program(Some(program));
        gl.bind_framebuffer(glow::FRAMEBUFFER, Some(fbo));
        gl.viewport(0, 0, 4, 4);
        gl.disable(glow::SCISSOR_TEST);
        gl.disable(glow::DEPTH_TEST);
        gl.color_mask(true, true, true, true);
        gl.blend_func(glow::ONE, glow::ONE);
        gl.blend_equation(glow::FUNC_ADD);
        gl.enable(glow::BLEND);
        let mut supported = true;
        for (internal, external, channels) in [
            (glow::R16F, glow::RED, 1usize),
            (glow::RG16F, glow::RG, 2usize),
            (glow::RGBA16F, glow::RGBA, 4usize),
        ] {
            for texture in [true, false] {
                // Drain only our own prior probe errors on the new context.
                for _ in 0..16 { if gl.get_error() == glow::NO_ERROR { break; } }
                let mut tex = None;
                let mut rbo = None;
                if texture {
                    tex = gl.create_texture().ok();
                    if let Some(t) = tex {
                        gl.bind_texture(glow::TEXTURE_2D, Some(t));
                        gl.tex_image_2d(
                            glow::TEXTURE_2D, 0, internal as i32, 4, 4, 0,
                            external, glow::FLOAT, glow::PixelUnpackData::Slice(None),
                        );
                        gl.tex_parameter_i32(glow::TEXTURE_2D, glow::TEXTURE_MIN_FILTER, glow::LINEAR as i32);
                        gl.tex_parameter_i32(glow::TEXTURE_2D, glow::TEXTURE_MAG_FILTER, glow::LINEAR as i32);
                        gl.framebuffer_texture_2d(glow::FRAMEBUFFER, glow::COLOR_ATTACHMENT0,
                            glow::TEXTURE_2D, Some(t), 0);
                        gl.bind_texture(glow::TEXTURE_2D, None);
                    }
                } else {
                    rbo = gl.create_renderbuffer().ok();
                    if let Some(r) = rbo {
                        gl.bind_renderbuffer(glow::RENDERBUFFER, Some(r));
                        gl.renderbuffer_storage(glow::RENDERBUFFER, internal, 4, 4);
                        gl.framebuffer_renderbuffer(glow::FRAMEBUFFER, glow::COLOR_ATTACHMENT0,
                            glow::RENDERBUFFER, Some(r));
                        gl.bind_renderbuffer(glow::RENDERBUFFER, None);
                    }
                }
                let ok = if (tex.is_some() || rbo.is_some())
                    && gl.check_framebuffer_status(glow::FRAMEBUFFER) == glow::FRAMEBUFFER_COMPLETE
                    && gl.get_error() == glow::NO_ERROR
                {
                    gl.clear_color(0., 0., 0., 0.);
                    gl.clear(glow::COLOR_BUFFER_BIT);
                    gl.draw_arrays(glow::TRIANGLES, 0, 3);
                    gl.draw_arrays(glow::TRIANGLES, 0, 3);
                    let mut data = [0u8; 16];
                    gl.read_pixels(1, 1, 1, 1, glow::RGBA, glow::FLOAT,
                        glow::PixelPackData::Slice(Some(&mut data)));
                    gl.get_error() == glow::NO_ERROR
                        && data.chunks_exact(4).take(channels)
                            .zip([0.5f32, 0.25, 0.125, 0.25])
                            .all(|(value, expected)| {
                                let actual = f32::from_ne_bytes(value.try_into().unwrap());
                                (actual - expected).abs() < 0.01
                            })
                } else { false };
                if !ok { log::warn!("CGL half-float format 0x{internal:x}, texture={texture}: unsupported"); }
                supported &= ok;
                if let Some(t) = tex { gl.delete_texture(t); }
                if let Some(r) = rbo { gl.delete_renderbuffer(r); }
            }
        }
        gl.disable(glow::BLEND);
        gl.bind_framebuffer(glow::FRAMEBUFFER, None);
        gl.bind_vertex_array(None);
        gl.use_program(None);
        gl.delete_framebuffer(fbo);
        gl.delete_vertex_array(vao);
        gl.delete_program(program);
        for _ in 0..16 { if gl.get_error() == glow::NO_ERROR { break; } }
        supported
    }
}

#[derive(Debug)]
pub struct Instance {
    context: AdapterContext,
    options: wgt::GlBackendOptions,
}

impl crate::Instance for Instance {
    type A = super::Api;

    unsafe fn init(desc: &crate::InstanceDescriptor<'_>) -> Result<Self, crate::InstanceError> {
        let fail = |message: &str| crate::InstanceError::new(message.into());
        let attrs = [
            PFA_OPENGL_PROFILE, PROFILE_3_2_CORE, PFA_ACCELERATED, PFA_NO_RECOVERY,
            PFA_DOUBLE_BUFFER, PFA_COLOR_SIZE, 32, PFA_ALPHA_SIZE, 8,
            PFA_DEPTH_SIZE, 0, PFA_STENCIL_SIZE, 0, 0,
        ];
        let native = autoreleasepool(|_| unsafe {
            let allocated: Allocated<AnyObject> = msg_send![class!(NSOpenGLPixelFormat), alloc];
            let format: Option<Retained<AnyObject>> =
                msg_send![allocated, initWithAttributes: attrs.as_ptr()];
            let format = format.ok_or_else(|| fail("No accelerated OpenGL 3.2 core window pixel format"))?;
            let allocated: Allocated<AnyObject> = msg_send![class!(NSOpenGLContext), alloc];
            let object: Option<Retained<AnyObject>> = msg_send![allocated,
                initWithFormat: &*format, shareContext: ptr::null::<AnyObject>()];
            let object = object.ok_or_else(|| fail("NSOpenGLContext creation failed"))?;
            let raw: CglContext = msg_send![&*object, CGLContextObj];
            let pf: CglPixelFormat = msg_send![&*format, CGLPixelFormatObj];
            let mut screen = 0i32;
            let mut accelerated = 0i32;
            if raw.is_null() || pf.is_null()
                || CGLGetVirtualScreen(raw, &mut screen) != 0
                || CGLDescribePixelFormat(pf, screen, PFA_ACCELERATED, &mut accelerated) != 0
                || accelerated == 0
            {
                return Err(fail("Hardware OpenGL is unavailable; software rendering is not allowed"));
            }
            Ok(Native { object, raw, view: None, view_epoch: 0 })
        })?;
        let library = unsafe { libloading::Library::new(
            "/System/Library/Frameworks/OpenGL.framework/Versions/A/OpenGL"
        ) }.map_err(|e| crate::InstanceError::new(alloc::format!("OpenGL framework: {e}")))?;
        let current = Current::enter(native.raw)
            .map_err(|e| crate::InstanceError::new(alloc::format!("CGL current context: {e}")))?;
        let gl = unsafe { glow::Context::from_loader_function(|name| {
            library.get::<unsafe extern "C" fn()>(name.as_bytes())
                .map_or(ptr::null(), |f| *f as *const c_void)
        }) };
        let version = unsafe { gl.get_parameter_string(glow::VERSION) };
        let renderer = unsafe { gl.get_parameter_string(glow::RENDERER) };
        let parsed = super::Adapter::parse_full_version(&version)?;
        if parsed < (3, 3) || unsafe { gl.get_parameter_i32(glow::CONTEXT_PROFILE_MASK) }
            & glow::CONTEXT_CORE_PROFILE_BIT as i32 == 0
        {
            return Err(fail("Native desktop OpenGL 3.3 core or newer is required"));
        }
        let lower = renderer.to_ascii_lowercase();
        if lower.contains("software") || lower.contains("llvmpipe") || lower.contains("swiftshader")
            || lower.contains("angle") || lower.contains("metal")
        {
            return Err(fail("Native hardware OpenGL renderer required (no software, ANGLE or Metal)"));
        }
        let half_float_color = unsafe { probe_half_float_color(&gl) };
        log::info!("Native CGL R/RG/RGBA16F render+blend checks: {half_float_color}");
        // Desktop GL converts into sRGB attachments only when this is enabled.
        unsafe { gl.enable(glow::FRAMEBUFFER_SRGB) };
        let raw_id = native.raw as usize;
        log::info!("Native CGL backend: {renderer}; OpenGL {version}");
        // No context remains current outside a guard. Store exactly one glow
        // instance and context for all adapters and render/device calls.
        let gl = ManuallyDrop::new(gl);
        drop(current);
        Ok(Self {
            context: AdapterContext { raw: raw_id, inner: Arc::new(Mutex::new(Inner {
                gl, native: Some(native), _library: Some(library), half_float_color: Some(half_float_color),
            })) },
            options: desc.backend_options.gl.clone(),
        })
    }

    unsafe fn create_surface(
        &self, _display: RawDisplayHandle, window: RawWindowHandle,
    ) -> Result<Surface, crate::InstanceError> {
        let RawWindowHandle::AppKit(handle) = window else {
            return Err(crate::InstanceError::new("Native CGL requires an AppKit NSView".into()));
        };
        if MainThreadMarker::new().is_none() {
            return Err(crate::InstanceError::new("Native CGL window creation must run on main".into()));
        }
        Ok(Surface {
            view: handle.ns_view.as_ptr().cast::<AnyObject>(),
            context: self.context.clone(),
            presentable: true,
            swapchain: RwLock::new(None),
        })
    }

    unsafe fn enumerate_adapters(
        &self, _surface_hint: Option<&Surface>,
    ) -> Vec<crate::ExposedAdapter<super::Api>> {
        unsafe { super::Adapter::expose(self.context.clone(), self.options.clone()) }
            .into_iter().collect()
    }
}

impl super::Adapter {
    /// External loader for callers that already own a current GL context.
    ///
    /// # Safety
    /// The caller guarantees its underlying context is current throughout
    /// every call and destruction of all returned objects. This adapter does
    /// not own an AppKit window. Do not mix it with an owned CGL surface.
    pub unsafe fn new_external(
        fun: impl FnMut(&str) -> *const c_void, options: wgt::GlBackendOptions,
    ) -> Option<crate::ExposedAdapter<super::Api>> {
        let gl = unsafe { glow::Context::from_loader_function(fun) };
        unsafe { Self::expose(AdapterContext { raw: 0, inner: Arc::new(Mutex::new(Inner {
            gl: ManuallyDrop::new(gl), native: None, _library: None, half_float_color: None,
        })) }, options) }
    }

    pub fn adapter_context(&self) -> &AdapterContext { &self.shared.context }
}

impl super::Device {
    pub fn context(&self) -> &AdapterContext { &self.shared.context }
}

#[derive(Debug)]
struct Swapchain {
    framebuffer: glow::Framebuffer,
    renderbuffer: glow::Renderbuffer,
    extent: wgt::Extent3d,
    format: wgt::TextureFormat,
    format_desc: super::TextureFormatDesc,
}

#[derive(Debug)]
pub struct Surface {
    // SAFETY: the raw-window-handle contract keeps this NSView alive until
    // surface destruction; AppKit access is limited to main-thread present.
    view: *mut AnyObject,
    context: AdapterContext,
    pub(super) presentable: bool,
    swapchain: RwLock<Option<Swapchain>>,
}

unsafe impl Send for Surface {}
unsafe impl Sync for Surface {}

impl Surface {
    pub(super) fn matches_context(&self, other: &AdapterContext) -> bool {
        self.context.same(other)
    }

    // Until the native window encoding has been measured, expose only unorm
    // presentation formats; offscreen sRGB render targets still work normally.
    pub fn supports_srgb(&self) -> bool { false }

    fn clear_swapchain(&self, gl: &glow::Context) {
        if let Some(sc) = self.swapchain.write().take() {
            unsafe {
                gl.delete_renderbuffer(sc.renderbuffer);
                gl.delete_framebuffer(sc.framebuffer);
            }
        }
    }

    pub(super) unsafe fn present(
        &self, _texture: super::Texture, context: &AdapterContext,
    ) -> Result<(), crate::SurfaceError> {
        if !self.matches_context(context) || MainThreadMarker::new().is_none() {
            return Err(crate::SurfaceError::Other("CGL presentation requires its owning adapter and main thread"));
        }
        // Always acquire context mutex before swapchain lock, including
        // configure/unconfigure. AppKit operations run with the Rust mutex
        // held, but before CGLLockContext to avoid recursive framework locks.
        let mut inner = context.lock_inner();
        let native = inner.native.as_mut().ok_or(crate::SurfaceError::Lost)?;
        native.attach_view(self.view)?;
        let raw = native.raw;
        let gl = AdapterContextLock::from_inner(inner).map_err(|e| {
            log::error!("CGL make current for present: {e}");
            crate::SurfaceError::Lost
        })?;
        let swapchain = self.swapchain.read();
        let sc = swapchain.as_ref().ok_or(crate::SurfaceError::Lost)?;
        unsafe {
            // The context has an actual drawable now. Don't require a swap
            // interval on a surfaceless offscreen adapter; require FIFO here.
            let interval = 1i32;
            let e = CGLSetParameter(raw, CP_SWAP_INTERVAL, &interval);
            if e != 0 {
                log::error!("CGL FIFO swap interval failed: {e}");
                return Err(crate::SurfaceError::Lost);
            }
            gl.bind_framebuffer(glow::DRAW_FRAMEBUFFER, None);
            if gl.check_framebuffer_status(glow::DRAW_FRAMEBUFFER) != glow::FRAMEBUFFER_COMPLETE {
                return Err(crate::SurfaceError::Lost);
            }
            gl.disable(glow::SCISSOR_TEST);
            gl.color_mask(true, true, true, true);
            gl.bind_framebuffer(glow::READ_FRAMEBUFFER, Some(sc.framebuffer));
            let srgb = gl.is_enabled(glow::FRAMEBUFFER_SRGB);
            gl.disable(glow::FRAMEBUFFER_SRGB);
            // Same Y inversion as the upstream EGL/WGL backends.
            gl.blit_framebuffer(
                0, sc.extent.height as i32, sc.extent.width as i32, 0,
                0, 0, sc.extent.width as i32, sc.extent.height as i32,
                glow::COLOR_BUFFER_BIT, glow::NEAREST,
            );
            if srgb { gl.enable(glow::FRAMEBUFFER_SRGB) }
            gl.bind_framebuffer(glow::READ_FRAMEBUFFER, None);
            let e = gl.get_error();
            if e != glow::NO_ERROR {
                log::error!("CGL presentation GL error 0x{e:x}");
                return Err(crate::SurfaceError::Lost);
            }
            let e = CGLFlushDrawable(raw);
            if e != 0 {
                log::error!("CGLFlushDrawable failed: {e}");
                return Err(crate::SurfaceError::Lost);
            }
        }
        Ok(())
    }
}

impl crate::Surface for Surface {
    type A = super::Api;

    unsafe fn configure(
        &self, device: &super::Device, config: &crate::SurfaceConfiguration,
    ) -> Result<(), crate::SurfaceError> {
        if !self.matches_context(&device.shared.context)
            || config.present_mode != wgt::PresentMode::Fifo
            || MainThreadMarker::new().is_none()
        {
            return Err(crate::SurfaceError::Other("Native CGL requires owning device, main thread and FIFO"));
        }
        let gl = self.context.lock();
        self.clear_swapchain(&gl);
        let format_desc = device.shared.describe_texture_format(config.format);
        let renderbuffer = unsafe { gl.create_renderbuffer() }.map_err(|e| {
            log::error!("CGL swapchain renderbuffer: {e}");
            crate::DeviceError::OutOfMemory
        })?;
        unsafe {
            gl.bind_renderbuffer(glow::RENDERBUFFER, Some(renderbuffer));
            gl.renderbuffer_storage(
                glow::RENDERBUFFER, format_desc.internal,
                config.extent.width as i32, config.extent.height as i32,
            );
            gl.bind_renderbuffer(glow::RENDERBUFFER, None);
        }
        let framebuffer = match unsafe { gl.create_framebuffer() } {
            Ok(fb) => fb,
            Err(e) => {
                unsafe { gl.delete_renderbuffer(renderbuffer) };
                log::error!("CGL swapchain framebuffer: {e}");
                return Err(crate::DeviceError::OutOfMemory.into());
            }
        };
        unsafe {
            gl.bind_framebuffer(glow::READ_FRAMEBUFFER, Some(framebuffer));
            gl.framebuffer_renderbuffer(
                glow::READ_FRAMEBUFFER, glow::COLOR_ATTACHMENT0,
                glow::RENDERBUFFER, Some(renderbuffer),
            );
            let status = gl.check_framebuffer_status(glow::READ_FRAMEBUFFER);
            let error = gl.get_error();
            gl.bind_framebuffer(glow::READ_FRAMEBUFFER, None);
            if status != glow::FRAMEBUFFER_COMPLETE || error != glow::NO_ERROR {
                gl.delete_renderbuffer(renderbuffer);
                gl.delete_framebuffer(framebuffer);
                log::error!("CGL swapchain incomplete: FBO 0x{status:x}, GL 0x{error:x}");
                return Err(crate::SurfaceError::Lost);
            }
        }
        *self.swapchain.write() = Some(Swapchain {
            framebuffer, renderbuffer, extent: config.extent,
            format: config.format, format_desc,
        });
        Ok(())
    }

    unsafe fn unconfigure(&self, _device: &super::Device) {
        {
            let gl = self.context.lock();
            self.clear_swapchain(&gl);
        }
        self.context.detach_view(self.view);
    }

    unsafe fn acquire_texture(
        &self, _timeout_ms: Option<Duration>, _fence: &super::Fence,
    ) -> Result<crate::AcquiredSurfaceTexture<super::Api>, crate::SurfaceError> {
        let swapchain = self.swapchain.read();
        let sc = swapchain.as_ref().ok_or(crate::SurfaceError::Lost)?;
        Ok(crate::AcquiredSurfaceTexture {
            texture: super::Texture {
                inner: super::TextureInner::Renderbuffer { raw: sc.renderbuffer },
                drop_guard: None,
                array_layer_count: 1,
                mip_level_count: 1,
                format: sc.format,
                format_desc: sc.format_desc.clone(),
                copy_size: crate::CopyExtent {
                    width: sc.extent.width, height: sc.extent.height, depth: 1,
                },
            },
            suboptimal: false,
        })
    }

    unsafe fn discard_texture(&self, _texture: super::Texture) {}
}

impl Drop for Surface {
    fn drop(&mut self) {
        // Normally core already unconfigured the surface. Still dispose a raw
        // HAL caller's leftover resources and detach the view safely.
        let configured = self.swapchain.read().is_some();
        if configured {
            let gl = self.context.lock();
            self.clear_swapchain(&gl);
        }
        self.context.detach_view(self.view);
    }
}
