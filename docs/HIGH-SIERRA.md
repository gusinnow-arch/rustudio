# Rustudio Legacy — High Sierra port (experimental)

This is an unofficial downstream port of [Rustudio](https://github.com/rustudio-org/rustudio) (GPL-3.0-only). Upstream checkout: `cf3928c5ef4a4ef040151e64a72bae9e2a3bb647`, version 0.11.4. All upstream copyright and license notices are retained. The downstream project is not affiliated with Roblox or the upstream Rustudio team.

## Target machine and acceptance criteria

- Intel MacBook (2010), Core 2 Duo (Penryn/SSE4.1), 8 GiB system memory.
- NVIDIA GeForce 320M with 256 MiB shared graphics memory. No Metal and no AVX requirement.
- macOS High Sierra 10.13, x86_64. Target accelerated Apple OpenGL; never assume a driver extension is present.
- A valid port must launch on actual 10.13, open a local `.rbxlx` test place, show a responsive viewport, edit and save a place, and run a minimal Luau playtest. A Modern Intel CI pass or a 10.13 load-command alone does not establish this.

## Compatibility approach

Rustudio upstream uses eframe/egui-wgpu 0.36 and wgpu 30. Its macOS renderer normally uses Metal. The macOS OpenGL route in wgpu is ANGLE/EGL, not native CGL; an appropriate High Sierra-compatible translation layer or a different native GL backend must be supplied and tested. An arbitrary `WGPU_BACKEND=gl` setting is not sufficient. Older Rustudio tags also use egui-wgpu 0.36, so downgrade alone does not resolve this.

The legacy profile should use low graphics quality and 30 FPS (scheduling target, not a measured frame rate), reduce viewport resolution, and constrain texture usage within the shared graphics budget. Preserve simulation semantics, real file I/O, normal security checks, and user projects. Assess Core 2 Duo CPU performance with Luau interpreter (the upstream JIT checks AVX and falls back without it), not unsafe CPU flags.

## Verification

1. Compile on an Intel macOS runner with the pinned compatible Rust toolchain, x86_64 target, deployment target 10.13, and no global AVX/native optimization flags. Record all dependency choices.
2. Inspect Mach-O minimum versions and imports on all packaged executables and dylibs, especially newer system functions. This is necessary but not sufficient.
3. Run offline command-line smoke tests on the runner. Test the GPU driver path separately using the physical Mac's accelerated CGL/EGL context.
4. On the target, run edit/save/play tests, measure peak RSS, graphics memory where queryable, and frame-time distribution on a small scene; classify unsupported graphics features honestly.
5. Publish only verified artifacts with matching SHA-256 and corresponding source, retaining GPL obligations. Do not claim real hardware support until the actual-machine smoke test passes.

Apple's [MacBook 2010 specs](https://support.apple.com/en-me/112581) identify the GeForce 320M and 256 MB shared VRAM; [Apple's OpenGL guide](https://developer.apple.com/library/archive/documentation/GraphicsImaging/Conceptual/OpenGL-MacProgGuide/opengl_general/opengl_gen_tasks.html) explains renderer-specific capability detection. The [wgpu project](https://github.com/gfx-rs/wgpu) documents its ANGLE requirement on macOS.

The development branch contains a preliminary legacy profile and an isolated
ANGLE/CGL lab recipe, but no validated 10.13-compatible EGL runtime is bundled.
The candidate editor may refuse window launch until that bridge and the actual
GPU meet its requirements. Keep this explicit: the first CI run is an ABI and
headless engine gate, not delivery of a working OpenGL editor. The lab ANGLE
revision is historical and unsuitable for untrusted places/production without
security maintenance. See `tools/macos/legacy/angle-cgl-lab.md`.
