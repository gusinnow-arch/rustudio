# Native CGL backend (review candidate, not a release)

This branch is based on the verified headless Rustudio 0.11.4 legacy
candidate dc19c07d48914223e21f0a22c700c887c01e528c. It does not vendor
historical ANGLE or load EGL. The actual MacBook (High Sierra 10.13.6,
Core 2 Duo P8600, GeForce 320M) proved accelerated desktop OpenGL 3.3 and
GLSL 3.30. Native format diagnostics passed 13/15 4x allocations and
RGBA16F, RGB10_A2 and DEPTH32F one-sample texture readbacks. ANGLE's
native-context path failed on that machine. No claim is made that the
editor currently works.

## Source integration

* Keep the existing root `legacy-macos-gl` / egui-wgpu's historically named
  `legacy-macos-angle` feature chain: upstream uses it to enable the HAL
  GL backend on Apple, not to compile or link ANGLE.
* Apply the existing CPAL legacy overlay and this new SHA-pinned wgpu-hal
  30.0.1 overlay in a fresh disposable source checkout **before** invoking
  Cargo with --locked. The latter replaces only macOS's GLES HAL platform
  module with CGL and retains the original device/queue/Naga translation.
* The generated dependency retains upstream LICENSE.MIT and LICENSE.APACHE.
  Include it (or the original pinned crate plus this exact source/recipe)
  in any corresponding source archive.
* New native source: `tools/macos/high-sierra/cgl.rs`.
* No CI workflow change, binary artifact, public release, or GitHub Actions
  run is part of this source-only commit.

Example preparation (original crate archives may be supplied offline):

```sh
python3 tools/macos/high-sierra/prepare-abi.py
python3 tools/macos/high-sierra/prepare-native-cgl.py
# Then run the existing High Sierra build with --locked and legacy-macos-gl.
```

For verification before applying the CGL overlay:

```sh
# Downloaded from https://static.crates.io/crates/wgpu-hal/wgpu-hal-30.0.1.crate
python3 tools/macos/high-sierra/test-native-cgl-overlay.py /path/wgpu-hal-30.0.1.crate
```

The SHA256 is checked against the exact registry checksum in the candidate lock:
`b6b7fb58561a792bc237628ba0792e332de418fefe145f13b5ed8201e6d52f58`.

## Safety and verification gates

Native context requests the accelerated no-recovery 3.2 core profile, checks
actual selected CGL virtual-screen acceleration, requires real desktop GL
3.3+, rejects ANGLE/Metal/software renderer strings, loads only the system
OpenGL framework at its fixed absolute path, and sets FIFO swap interval 1.
No GL driver capability is forged. Separate CGL current guards and one
Rust mutex serialize GL access; window view attach/update happen on main,
async main-queue cleanup handles off-main surface destruction. Window
surface caps expose only unorm presentation formats and 1x rendering.
A new built-in R/RG/RGBA16F render+additive blend readback measures actual
half-float texture and renderbuffer capability before device creation,
instead of trusting possibly absent promoted extension names. If this
fails the HAL reports no half-float renderability rather than faking it.

Unverified: actual macOS compilation and linking of ObjC/CGL dispatch glue;
AppKit layer-backed view drawable association, resize, context lifetime,
retained view cleanup, GL 3.3 shader translation, renderer pipeline and
half-float blend on this GPU; physical FPS, VRAM and CPU use. Native window
present requires main-thread AppKit context and FIFO. This candidate may
not work on a CI VM without accelerated GL; that is a test failure, not a
reason to enable software fallback.

Before changing user-facing release:
1. Review diff and compile the actual Intel High Sierra target (`MACOSX_DEPLOYMENT_TARGET=10.13`,
   target CPU Penryn or equivalent, no AVX/native codegen). Verify all
   binary imports with the existing Mach-O checker, retain source/licenses.
2. Run native renderer regression (real offscreen draw and D2Array mip
   readbacks; require GL so adapter absence cannot silently skip):
   ```sh
   RUSTUDIO_TEST_REQUIRE_GL=1 WGPU_BACKEND=gl cargo test --locked \
     -p rustudio-render --features egui-wgpu/legacy-macos-angle \
     --test opengl -- --nocapture
   ```
3. On a suitable Mac host, use the actual editor entry point to open a
   small local place, require visible native CGL rendering (two presented
   frames, resize and reopen, no GL errors), then sign/package once. Keep
   actual 320M runtime and performance unverified until real integrated
   editor is run there. Do not send further standalone diagnostics.
4. If the integrated renderer fails GL3.3 validation, investigate actual
   required shader/texture formats and source-level fallback; never lower
   the required GL version artificially or bypass GPU error checks.

Portable checks completed before commit: Python compilation of materializer,
exact v30.0.1 module/adapter anchors (fetched upstream source), candidate
wgpu-hal and dispatch2 lock-entry transformation, TOML parsing, rejection
of bad anchor/hash, and presence of native backend source invariants. The
complete archive-based test and Rust/macOS compilation were not run locally
(no Rust toolchain/native Apple SDK available).
