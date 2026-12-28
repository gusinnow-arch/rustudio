#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Produce experimental artifacts, never publish or touch a user's installation.
set -euo pipefail
export LC_ALL=C
root=$(cd "$(dirname "$0")/../.." && pwd -P)
target=x86_64-apple-darwin
toolchain=1.101.0
die() { echo "ERROR: $*" >&2; exit 1; }
[[ $(uname -s) = Darwin && $(uname -m) = x86_64 ]] || die 'native Intel macOS builder required'
cd "$root"
[[ -z $(git status --porcelain --untracked-files=normal) ]] || die 'use a clean committed checkout; matching source is required'
sha=$(git rev-parse HEAD)
out=${1:-"$root/dist/high-sierra"}
mkdir -p "$out"; out=$(cd "$out" && pwd -P)
dist="$out/packages"; report="$out/report"
[[ ! -e $dist && ! -e $report ]] || die 'new output directory required'
mkdir -p "$dist" "$report"
work=$(mktemp -d "${TMPDIR:-/tmp}/rustudio-hs.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
[[ $work != *[[:space:]]* ]] || die 'temporary build path must not contain spaces'
mkdir -p "$work/src"
git archive "$sha" | tar -xf - -C "$work/src"
cd "$work/src"
# Pin target flags independently from host build scripts. Never build with
# -march=native on the newer Intel CI. Runtime-dispatched code can still contain AVX.
for key in RUSTFLAGS CARGO_ENCODED_RUSTFLAGS CFLAGS CXXFLAGS CPPFLAGS LDFLAGS CARGO_TARGET_X86_64_APPLE_DARWIN_RUSTFLAGS; do
  [[ -z $(printenv "$key" || :) ]] || die "unset ambient $key"
done
export MACOSX_DEPLOYMENT_TARGET=10.13
xcrun clang -arch x86_64 -mmacosx-version-min=10.13 -c tools/macos/high-sierra/runtime/stack-probe.S -o "$work/stack-probe.o"
export CARGO_TARGET_X86_64_APPLE_DARWIN_RUSTFLAGS='--cfg rustudio_high_sierra --check-cfg=cfg(rustudio_high_sierra) -C target-cpu=x86-64 -C link-arg=-mmacosx-version-min=10.13'
CARGO_TARGET_X86_64_APPLE_DARWIN_RUSTFLAGS+=" -C link-arg=$work/stack-probe.o"
export CFLAGS_x86_64_apple_darwin='-march=x86-64 -mmacosx-version-min=10.13'
export CXXFLAGS_x86_64_apple_darwin="$CFLAGS_x86_64_apple_darwin"
export CARGO_BUILD_JOBS=${CARGO_BUILD_JOBS:-2}
export CARGO_PROFILE_RELEASE_DEBUG=0 CARGO_INCREMENTAL=0
export CARGO_TARGET_DIR="$work/cargo-target"
export RUSTUDIO_GIT_SHA="$sha"
export CARGO_TERM_COLOR=never
# Run upstream's exact CI toolchain on a newer builder, not on the target Mac.
rustc "+$toolchain" -Vv | tee "$report/toolchain.txt"
[[ $(rustc "+$toolchain" --print deployment-target --target "$target") == *10.13* ]] || die 'rustc ignored deployment target'
rustc "+$toolchain" --target "$target" -C target-cpu=x86-64 --print cfg > "$report/rust-cfg.txt"
if grep -Eq '^target_feature="(avx[^"]*|fma|sse4.2)"' "$report/rust-cfg.txt"; then die 'unexpected global CPU feature'; fi
xcodebuild -version >> "$report/toolchain.txt"; xcrun --show-sdk-version >> "$report/toolchain.txt"
printf '%s\n' "source=$sha" "target=$target" "deployment=$MACOSX_DEPLOYMENT_TARGET" "flags=$CARGO_TARGET_X86_64_APPLE_DARWIN_RUSTFLAGS" >> "$report/toolchain.txt"
python3 tools/macos-legacy/test-macho.py
python3 tools/macos/high-sierra/prepare-abi.py
# Fetch the exact locked wgpu-hal crate once, verify the original archive,
# run source regression, then apply the native CGL overlay before Cargo.
wgpu_crate="$work/wgpu-hal-30.0.1.crate"
curl --fail --location --silent --show-error --retry 2 \
  https://static.crates.io/crates/wgpu-hal/wgpu-hal-30.0.1.crate -o "$wgpu_crate"
python3 tools/macos/high-sierra/test-native-cgl-overlay.py "$wgpu_crate" | tee "$report/native-cgl-overlay.txt"
python3 tools/macos/high-sierra/prepare-native-cgl.py --crate "$wgpu_crate" | tee -a "$report/native-cgl-overlay.txt"
python3 tools/macos/high-sierra/test-shadow-budget.py 2>&1 | tee "$report/shadow-budget.txt"
cargo "+$toolchain" metadata --locked --features legacy-macos-gl --format-version 1 > "$report/cargo-metadata.json"
cargo "+$toolchain" build --release --locked --target "$target" -p rustudio --bin rustudio --features legacy-macos-gl 2>&1 | tee "$report/build.log"
bin="$CARGO_TARGET_DIR/$target/release/rustudio"
otool -l "$bin" > "$report/load-commands.txt"
otool -L "$bin" > "$report/dylibs.txt"
grep -Fq '/System/Library/Frameworks/OpenGL.framework/' "$report/dylibs.txt" || die 'native OpenGL framework missing'
if grep -Ei 'lib(EGL|GLESv2)\.dylib' "$report/dylibs.txt"; then die 'unexpected EGL/GLES dylib dependency'; fi
nm -m -u "$bin" > "$report/undefined-symbols.txt"
python3 tools/macos-legacy/verify-macho.py --inventory "$report/imports.tsv" "$bin" | tee "$report/macho.txt"

app="$work/stage/Rustudio Native CGL Experimental.app"
mac="$app/Contents/MacOS"; res="$app/Contents/Resources"
mkdir -p "$mac" "$res"
install -m 755 "$bin" "$mac/rustudio"
cp api-dump.json LICENSE CREDITS.md "$res"
cp -R plugins "$res/plugins"
cp -R tools/macos-legacy/licenses "$res/port-notices"
cp tools/macos/high-sierra/runtime/LICENSE-LLVM.txt "$res/port-notices/"
cp vendor/cpal-high-sierra/LICENSE "$res/port-notices/CPAL-LICENSE.txt"
cp vendor/wgpu-hal-native-cgl/LICENSE.MIT "$res/port-notices/WGPU-HAL-LICENSE-MIT.txt"
cp vendor/wgpu-hal-native-cgl/LICENSE.APACHE "$res/port-notices/WGPU-HAL-LICENSE-APACHE.txt"
cp tools/macos/high-sierra/NATIVE-CGL.md "$res/port-notices/NATIVE-CGL.md"
iconset="$work/rustudio.iconset"; mkdir -p "$iconset"
for s in 16 32 128 256 512; do
    cp "assets/icons/rustudio-$s.png" "$iconset/icon_${s}x${s}.png"
    cp "assets/icons/rustudio-$((2*s)).png" "$iconset/icon_${s}x${s}@2x.png"
done
iconutil -c icns "$iconset" -o "$res/rustudio.icns"
version=$(sed -n 's/^version = "\([^"]*\)"/\1/p' Cargo.toml | head -1)
python3 - "$version" "$app/Contents/Info.plist" <<'PY'
import plistlib,sys
with open('tools/macos/Info.plist','rb') as f: p=plistlib.load(f)
p.update(CFBundleName="Rustudio Native CGL Experimental",CFBundleDisplayName="Rustudio Native CGL Experimental",
         CFBundleIdentifier="org.rustudio.unofficial.high-sierra-native-cgl",LSMinimumSystemVersion="10.13",
         CFBundleVersion=sys.argv[1],CFBundleShortVersionString=sys.argv[1],
         LSEnvironment={"RUSTUDIO_NO_UPDATE_CHECK":"1","WGPU_BACKEND":"gl"})
with open(sys.argv[2],'wb') as f: plistlib.dump(p,f)
PY
plutil -lint "$app/Contents/Info.plist"
cp tools/macos-legacy/README.md "$res/LEGACY-README.md"
cp "$report/toolchain.txt" "$res/LEGACY-BUILD.txt"
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"
# Exercise the packaged app, not an unrelated developer build. No credentials,
# network sessions or physical GPU/High Sierra runtime are implied by this.
python3 tools/macos-legacy/smoke.py "$mac/rustudio" "$report/play.json" | tee "$report/smoke.txt"
# Compile the real render regression, but do not claim a GPU pass on a CI VM.
# This uses the same legacy backend feature and pinned dependency graph.
if [[ ${RUSTUDIO_CI_COMPILE_GL_TEST:-0} = 1 ]]; then
  cargo "+$toolchain" test --release --locked --target "$target" -p rustudio-render \
    --features egui-wgpu/legacy-macos-angle,rustudio-core/legacy-macos-320m \
    --test opengl --no-run 2>&1 | tee "$report/render-test-compile.log"
fi
basename="rustudio-${version}-native-CGL-experimental-macos10.13-x86_64"
(cd "$work/stage" && ditto -c -k --keepParent 'Rustudio Native CGL Experimental.app' "$dist/$basename.zip")
unzip -tq "$dist/$basename.zip"
# Distribute exact applied source + Cargo dependencies with each candidate. No
# .git, author credentials, CI home, caches or compiler output in the archive.
cargo "+$toolchain" vendor --locked --versioned-dirs cargo-deps > "$work/vendor-config.toml"
cat "$work/vendor-config.toml" >> .cargo/config.toml
# Relative directory path in Cargo config must remain relocatable.
grep -Fq 'directory = "cargo-deps"' .cargo/config.toml || die 'vendor directory is not relocatable'
cargo "+$toolchain" metadata --offline --locked --features legacy-macos-gl --format-version 1 > /dev/null
cp "$report/toolchain.txt" LEGACY-BUILD.txt
tar -czf "$dist/$basename-source.tar.gz" -C "$work" src
(cd "$dist" && shasum -a 256 "$basename.zip" "$basename-source.tar.gz" > SHA256SUMS && shasum -a 256 -c SHA256SUMS)
