# Rustudio Legacy — High Sierra Intel port under development

Target: Intel Core 2 Duo/Penryn, 8 GB, macOS 10.13, an OpenGL-only GPU (including
the intended GeForce 320M test machine). **No claim of a working editor on this
hardware** follows from a linked executable, a plist, a no-render Play test or a
probe on another GPU. Upstream 0.11.4 targets macOS 11+, and its modern GPU editor
is not automatically a native OpenGL/CGL renderer on old Macs.

## What each artifact establishes

* **Rustudio-GL-Probe-Intel** is built independently of the editor. Its ZIP
  includes the executable, matching C source and GPL license. Unzip and run
  `Check-OpenGL.command` on the real Mac; send the renderer, GL/GLSL version,
  limits, read-back pixels and exit code. This is a diagnostic, not Rustudio.
* **Experimental editor/source** is emitted only after the actual Intel
  executable passes a deployment/load-command/import audit, its macOS bundle
  is signed and validated, and the executable loads a one-part local RBXLX
  and runs a real server script in no-render Play (`19 + 23` produces `42`).
  The modern Intel CI VM is **not High Sierra, a 320M, or a Core 2**.
* **Diagnostics** include the build log, target flags, full Mach-O load
  commands, `nm -m -u` output and import inventory. The structural checker
  rejects x86_64h/ARM, chained fixups, deployment targets above 10.13.0,
  known too-new strong symbols/frameworks and non-system dynamic libraries.
  Unknown APIs, weak-symbol guards, Objective-C selectors, dynamically loaded
  libraries, GPU compatibility and real performance require further testing.

## Building

Use a native Intel Mac with a modern Xcode/SDK, Rust 1.101.0 (the version
pinned by upstream CI), Python 3, Git and enough space for Cargo and vendored
sources. Build the **committed** fork including the graphics and ABI patches;
the user's old Mac does not need build tools, sudo, credentials or Xcode.

```sh
rustup toolchain install 1.101.0 --profile minimal --target x86_64-apple-darwin
bash tools/macos-legacy/build-probe.sh
bash tools/macos-legacy/build.sh
```

By default build output goes to a new `dist/high-sierra/` directory.
The native-CGL-experimental candidate is built with `--features legacy-macos-gl`. The SHA-pinned wgpu-hal source overlay replaces the macOS EGL backend with native accelerated desktop CGL; see `tools/macos/high-sierra/NATIVE-CGL.md`. No historical ANGLE dylibs are bundled and the legacy app explicitly selects only a hardware GL adapter. A successful headless test or compiled render regression is not a GUI launch. The physical GeForce 320M native probe already passed; the integrated editor still requires actual testing.

The application build starts from a clean Git archive, materializes the pinned
high-sierra CPAL patch and pinned native CGL HAL overlay in a disposable copy, runs the shadow allocation regression, compiles the desktop executable
only with target-specific baseline x86-64 Rust and C/C++ settings, and does
not change your checkout or CPU's security settings. A local page-probing
implementation preserves guard-page checks instead of relying on a newer
system stack-probe symbol. Explicit target settings apply to source builds,
not precompiled system libraries: official rustc x86_64 macOS std targets
Penryn. No blanket SSE2-only compatibility is claimed. Upstream Luau's x86
native code generator requires AVX and checks CPUID; Core 2 uses interpreted
Luau. The build jobs setting (`2` by default) affects builder pressure, not
in-game FPS; no frame rate figures have been measured on the target machine.

The app carries GPL-3.0, upstream credits, port notices and provenance. Always
distribute the companion **corresponding-source** archive with a binary: it
includes the applied source tree, patched dependencies, exact lock file and
vendored registry crates. Signed builds here are ad hoc, not notarized. The
workflow does not automatically create releases. No Roblox session cookies,
system Keychain items or user projects are needed for the isolated tests.

## Acceptance on the actual device

1. Confirm real macOS 10.13.x and the GPU/CPU with the hardware probe.
2. Run the signed bundle's `Contents/MacOS/rustudio --help` and `--stats`
   on a *copy* of a known local RBXLX. These verify loading/data only.
3. Launch the editor, draw a small local scene, orbit/select/move a part,
   edit a script, save/reopen, then start/stop Play. Verify the real GPU
   backend; no-render or a software renderer is not evidence of hardware GL.
4. Measure RSS, latency and median/slow frame times at a fixed window size
   with the same small scene. Check editing, 3D viewport and Play separately.
   Preserve logs on failure; fixes belong in source, not a plist edit,
   disabling Gatekeeper, or weakening certificates/keychain permissions.

The Mach-O test/checker derives from NCode-Codex 920a434 under Apache-2.0;
adapted for this port. Applicable notices are in `licenses/`. Rustudio is a
modified independent GPL-3.0-only project, not affiliated with Roblox.
