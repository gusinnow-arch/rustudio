#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
[[ $(uname -s) = Darwin && $(uname -m) = x86_64 ]] || { echo "Intel Mac required" >&2; exit 1; }
d=${1:-dist/legacy-gl-probe}
[[ ! -e $d ]] || { echo "Output path already exists" >&2; exit 1; }
mkdir -p "$d"
d=$(cd "$d" && pwd -P)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/rustudio-probe.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
pkg="$tmp/Rustudio GL Probe"; mkdir "$pkg"
export MACOSX_DEPLOYMENT_TARGET=10.13
xcrun clang -std=c99 -O2 -arch x86_64 -march=x86-64 -mmacosx-version-min=10.13 \
  tools/macos/legacy/gl-probe.c -framework OpenGL -o "$pkg/rustudio-gl-probe"
python3 tools/macos-legacy/verify-macho.py --inventory "$pkg/imports.tsv" "$pkg/rustudio-gl-probe"
codesign --force --sign - "$pkg/rustudio-gl-probe"
codesign --verify --strict "$pkg/rustudio-gl-probe"
cp tools/macos/legacy/gl-probe.c LICENSE "$pkg/"
cat > "$pkg/Check-OpenGL.command" <<'CMD'
#!/bin/bash
cd "$(dirname "$0")" || exit 1
export LC_ALL=C
echo "GPU probe only. No account, admin permissions or network needed."
/usr/bin/sw_vers -productVersion
/usr/sbin/sysctl -n machdep.cpu.brand_string
./rustudio-gl-probe
rc=$?
printf 'Probe exit: %s\n' "$rc"
exit "$rc"
CMD
chmod 755 "$pkg/Check-OpenGL.command"
printf '%s\n' 'Hardware diagnostic only, not the editor.' 'Run Check-OpenGL.command on your Intel Mac. No sudo.' 'A pass does not demonstrate wgpu, Rustudio, or usable frame rates.' > "$pkg/README.txt"
(cd "$tmp" && ditto -c -k --keepParent 'Rustudio GL Probe' "$d/Rustudio-GL-Probe-Intel.zip")
(cd "$d" && shasum -a 256 Rustudio-GL-Probe-Intel.zip > SHA256SUMS && shasum -a 256 -c SHA256SUMS)
