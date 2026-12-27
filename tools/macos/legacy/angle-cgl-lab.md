# Optional renderer laboratory — no bundled ANGLE binaries

**What this is:** a way to test an actual ES 3 graphics bridge on the original MacBook. This is separate from the native desktop OpenGL probe. Neither test launches the Rustudio editor.

## Why this exact candidate

- Rustudio 0.11.4 uses wgpu-hal 30.0.1; its [macOS GL backend](https://docs.rs/wgpu-hal/30.0.1/src/wgpu_hal/gles/egl.rs.html) dynamically opens `libEGL.dylib`. Apple ships OpenGL.framework, not an EGL implementation. Software OpenGL and Metal are not acceptable substitutes here.
- [Chromium 116.0.5845.187 DEPS](https://github.com/chromium/chromium/blob/116.0.5845.187/DEPS) pins [ANGLE b48983ab8c](https://github.com/google/angle/tree/b48983ab8c74d2fcd9ef17c80727affb9e690c53). ANGLE [pins its build machinery](https://github.com/google/angle/blob/b48983ab8c74d2fcd9ef17c80727affb9e690c53/DEPS) to e2f84698b415cc56ee0d4a147bf3edced86e73e1; [the pinned mac_sdk.gni](https://chromium.googlesource.com/chromium/src/build/+/e2f84698b415cc56ee0d4a147bf3edced86e73e1/config/mac/mac_sdk.gni) explicitly targets 10.13. ANGLE [has a real CGL backend](https://github.com/google/angle/blob/b48983ab8c74d2fcd9ef17c80727affb9e690c53/src/libANGLE/renderer/gl/cgl/DisplayCGL.mm).
- This is an old, unsupported research baseline, **not a dependency approved for public releases or untrusted places**. Current ANGLE on High Sierra is not established by this pin. Do not copy dylibs from a browser install. A release must have a supported maintenance approach and pass real hardware tests.

## Build from the official source (on a build Mac)

Start with Xcode, Python 3 and Chromium depot_tools, following [the pinned upstream setup](https://github.com/google/angle/blob/b48983ab8c74d2fcd9ef17c80727affb9e690c53/doc/DevSetup.md). Reserve enough disk space for Chromium build dependencies. From a separate empty directory:

```sh
gclient config --name angle https://chromium.googlesource.com/angle/angle.git
gclient sync --revision angle@b48983ab8c74d2fcd9ef17c80727affb9e690c53
/path/to/rustudio/tools/macos/legacy/build-angle-lab.sh "$PWD/angle"
```

This attempts an x86_64, 10.13, CGL-only build, disabling ANGLE Metal, Vulkan and null backends. It verifies source/build revisions, creates local libraries and compiles the ES3 test beside them. It does not install software on the target, modify search paths, or bypass Gatekeeper. An old build can need a period-compatible Xcode/SDK; the upstream pin identifies SDK 13.3 for official builds. Do not silently substitute prebuilt libraries or an unsupported OS.

## On the 320M MacBook

Place `libEGL.dylib`, `libGLESv2.dylib` and `check-angle-cgl` from the single build in the same folder and run `./check-angle-cgl` there. Verify the printed renderer names **NVIDIA GeForce 320M**. No `sudo` or GPU setting changes are required.

The test explicitly requests ANGLE desktop OpenGL, rejects Metal/software, creates an ES 3 pbuffer, compiles ES 3 shaders, draws and verifies two pixels. Missing backend support or an ES-2-only bridge exits nonzero. A 3.3 desktop-capable device need not expose ES 3 via ANGLE: [the pinned capability checks](https://github.com/google/angle/blob/b48983ab8c74d2fcd9ef17c80727affb9e690c53/src/libANGLE/renderer/gl/renderergl_utils.cpp) examine texture formats, shader packing, sampler objects and many limits.

A pass only qualifies the offscreen bridge. The next gates are Rustudio's actual wgpu adapter, window presentation, loading a small place, edit/play and CPU/VRAM profiling on the original hardware. No FPS/RAM target is implied.
