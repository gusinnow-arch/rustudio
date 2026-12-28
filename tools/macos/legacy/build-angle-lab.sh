#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Historical lab dependency, not a maintained renderer for untrusted workloads.
set -euo pipefail
if [[ "$(uname -s)" != Darwin || $# != 1 ]]; then echo "Usage (macOS build host): $0 /path/to/synced/angle" >&2; exit 2; fi
here=$(cd "$(dirname "$0")" && pwd)
cd "$1"
[[ "$(git rev-parse HEAD)" == b48983ab8c74d2fcd9ef17c80727affb9e690c53 ]] || { echo "Wrong ANGLE revision" >&2; exit 2; }
[[ "$(git -C build rev-parse HEAD)" == e2f84698b415cc56ee0d4a147bf3edced86e73e1 ]] || { echo "Wrong build DEPS revision; gclient sync first" >&2; exit 2; }
# ANGLE's standalone DEPS pins this pair for its own pinned Clang.
# Xcode remains the Apple C/framework SDK, not the C++ standard library.
[[ "$(git -C buildtools/third_party/libc++/trunk rev-parse HEAD)" == 055b2e17ae4f0e2c025ad0c7508b01787df17758 ]] || { echo "Wrong libc++ DEPS revision" >&2; exit 2; }
[[ "$(git -C buildtools/third_party/libc++abi/trunk rev-parse HEAD)" == 8d21803b9076b16d46c32e2f10da191ee758520c ]] || { echo "Wrong libc++abi DEPS revision" >&2; exit 2; }
out=out/RustudioCGL1013
buildtools/mac/gn gen "$out" --fail-on-unused-args --args='target_cpu="x64" is_debug=false is_component_build=false mac_deployment_target="10.13" mac_min_system_version="10.13" angle_enable_gl=true angle_enable_metal=false angle_enable_vulkan=false angle_enable_null=false use_system_xcode=true use_custom_libcxx=true libcxx_is_shared=false treat_warnings_as_errors=false fatal_linker_warnings=false'
# Check the actual command for the translation unit that failed in the old CI.
third_party/ninja/ninja -C "$out" -t commands obj/angle_common/PackedEGLEnums_autogen.o > "$out/first-cxx.commands"
cxx=$(grep -F -- '-c ../../src/common/PackedEGLEnums_autogen.cpp' "$out/first-cxx.commands")
for flag in 'third_party/llvm-build/Release+Asserts/bin/clang++' '-nostdinc++' 'buildtools/third_party/libc++/trunk/include' 'buildtools/third_party/libc++abi/trunk/include' '-mmacos-version-min=10.13'; do
  [[ "$cxx" == *"$flag"* ]] || { echo "Missing required compile flag: $flag" >&2; exit 2; }
done
[[ "$cxx" != *'/usr/include/c++/v1'* ]] || { echo "Unexpected SDK libc++ header path" >&2; exit 2; }
echo "PASS: pinned Clang uses the DEPS-pinned C++ headers with deployment target 10.13"
third_party/ninja/ninja -C "$out" libEGL libGLESv2
for f in "$out"/lib{EGL,GLESv2}.dylib; do test -f "$f"; lipo "$f" -verify_arch x86_64; otool -L "$f"; done
# Make Chromium's exact private sibling paths relocatable BEFORE linking consumers.
# Do not normalize arbitrary paths, paths containing "..", or global search roots.
for lib in libEGL.dylib libGLESv2.dylib; do
  f="$out/$lib"
  id=$(otool -D "$f" | tail -n +2)
  [[ "$id" == "./$lib" ]] || { echo "Unexpected upstream install ID: $id" >&2; exit 1; }
  change=(-id "@rpath/$lib")
  rpaths=$(otool -l "$f" | awk '$1=="cmd"{isr=$2=="LC_RPATH"} isr && $1=="path"{print $2; isr=0}')
  if grep -Fxq '@executable_path/' <<<"$rpaths"; then
    change+=(-rpath '@executable_path/' '@executable_path')
  fi
  # The first listed name in a dylib is LC_ID_DYLIB, not a dependency.
  deps=$(otool -L "$f" | awk 'NR>2{print $1}')
  for other in libEGL.dylib libGLESv2.dylib; do
    if grep -Fxq "./$other" <<<"$deps"; then
      change+=(-change "./$other" "@loader_path/$other")
    fi
  done
  install_name_tool "${change[@]}" "$f"
  [[ "$(otool -D "$f" | tail -n +2)" == "@rpath/$lib" ]]
done
# Locate local libraries next to the executable; no global installation or sudo.
xcrun clang -arch x86_64 -mmacosx-version-min=10.13 -std=c99 -O2 -Wall -Wextra -Iinclude "$here/angle-es3-probe.c" -L"$out" -Wl,-rpath,@loader_path -lEGL -lGLESv2 -o "$out/check-angle-cgl"
# Compile a real AppKit CALayer window diagnostic in addition to the pbuffer.
xcrun clang -arch x86_64 -mmacosx-version-min=10.13 -std=gnu11 -O2 -Wall -Wextra -Iinclude "$here/angle-window-probe.m" -L"$out" -Wl,-rpath,@loader_path -lEGL -lGLESv2 -framework Cocoa -framework QuartzCore -o "$out/check-angle-window"
for probe in check-angle-cgl check-angle-window; do
  deps=$(otool -L "$out/$probe" | awk 'NR>1{print $1}')
  for lib in libEGL.dylib libGLESv2.dylib; do
    grep -Fxq "@rpath/$lib" <<<"$deps" || { echo "$probe lacks expected dependency: $lib" >&2; exit 1; }
  done
done
echo "Laboratory build: copy both dylibs and check-angle-cgl together to the target Mac; run ./check-angle-cgl. Do not treat linking or testing on a newer Mac as proof for the 320M."
