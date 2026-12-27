#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Historical lab dependency, not a maintained renderer for untrusted workloads.
set -euo pipefail
if [[ "$(uname -s)" != Darwin || $# != 1 ]]; then echo "Usage (macOS build host): $0 /path/to/synced/angle" >&2; exit 2; fi
here=$(cd "$(dirname "$0")" && pwd)
cd "$1"
[[ "$(git rev-parse HEAD)" == b48983ab8c74d2fcd9ef17c80727affb9e690c53 ]] || { echo "Wrong ANGLE revision" >&2; exit 2; }
[[ "$(git -C build rev-parse HEAD)" == e2f84698b415cc56ee0d4a147bf3edced86e73e1 ]] || { echo "Wrong build DEPS revision; gclient sync first" >&2; exit 2; }
out=out/RustudioCGL1013
buildtools/mac/gn gen "$out" --fail-on-unused-args --args='target_cpu="x64" is_debug=false is_component_build=false mac_deployment_target="10.13" mac_min_system_version="10.13" angle_enable_gl=true angle_enable_metal=false angle_enable_vulkan=false angle_enable_null=false use_system_xcode=true use_custom_libcxx=false treat_warnings_as_errors=false fatal_linker_warnings=false'
third_party/ninja/ninja -C "$out" libEGL libGLESv2
for f in "$out"/lib{EGL,GLESv2}.dylib; do test -f "$f"; lipo -verify_arch x86_64 "$f"; otool -L "$f"; done
# Locate local libraries next to the executable; no global installation or sudo.
xcrun clang -arch x86_64 -mmacosx-version-min=10.13 -std=c99 -O2 -Wall -Wextra -Iinclude "$here/angle-es3-probe.c" -L"$out" -Wl,-rpath,@loader_path -lEGL -lGLESv2 -o "$out/check-angle-cgl"
echo "Laboratory build: copy both dylibs and check-angle-cgl together to the target Mac; run ./check-angle-cgl. Do not treat linking or testing on a newer Mac as proof for the 320M."
