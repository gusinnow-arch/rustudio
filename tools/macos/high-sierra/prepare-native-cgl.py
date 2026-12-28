#!/usr/bin/env python3
"""Materialize the pinned wgpu-hal 30.0.1 native CGL overlay.

This is a review candidate, not a verified working macOS editor. Run only on
the disposable legacy build checkout. --crate accepts the original archive
for an offline/reproducible build. The default upstream license files remain
inside the generated vendor directory; never edit a Cargo registry in place.
"""
import argparse
import hashlib
import io
from pathlib import Path, PurePosixPath
import shutil
import tarfile
import tempfile
from urllib.request import urlopen

NAME = "wgpu-hal-30.0.1"
HASH = "b6b7fb58561a792bc237628ba0792e332de418fefe145f13b5ed8201e6d52f58"
URL = f"https://static.crates.io/crates/wgpu-hal/{NAME}.crate"
REL = "vendor/wgpu-hal-native-cgl"
PATCH_HEADER = '[patch.crates-io]\n'
PATCH_ENTRY = f'wgpu-hal = {{ path = "{REL}" }}\n'
LOCKNAME = 'name = "wgpu-hal"\nversion = "30.0.1"\n'
LOCKSOURCE = f'source = "registry+https://github.com/rust-lang/crates.io-index"\nchecksum = "{HASH}"\n'


def replace_one(src, old, new, name):
    if src.count(old) != 1:
        raise ValueError(f"{name}: expected exactly one original anchor")
    return src.replace(old, new, 1)


def patch_modules(src):
    # Only macOS changes; EGL continues to build for other non-Windows targets.
    old = '#[cfg(not(any(windows, webgl)))]'
    if src.count(old) != 3:
        raise ValueError("unexpected gles module layout")
    src = src.replace(old, '#[cfg(not(any(windows, webgl, target_os = "macos")))]')
    return replace_one(
        src, 'mod egl;\n',
        'mod egl;\n#[cfg(target_os = "macos")]\nmod cgl;\n'
        '#[cfg(target_os = "macos")]\npub use self::cgl::{AdapterContext, AdapterContextLock, Instance, Surface};\n',
        'gles module'
    )


def patch_adapter(src):
    # GL_MAX_ELEMENT_INDEX is unavailable on desktop GL3.3 without the
    # ES3 compatibility extension. An invalid query poisons later GL errors.
    # Preserve the old probe everywhere else.
    src = replace_one(
        src,
        'let max_element_index = unsafe { gl.get_parameter_i32(glow::MAX_ELEMENT_INDEX) } as u32;',
        '''#[cfg(not(target_os = "macos"))]
        let max_element_index = unsafe { gl.get_parameter_i32(glow::MAX_ELEMENT_INDEX) } as u32;
        #[cfg(target_os = "macos")]
        let max_element_index = if supported((3, 0), (4, 3))
            || extensions.contains("GL_ARB_ES3_compatibility") {
            (unsafe { gl.get_parameter_i32(glow::MAX_ELEMENT_INDEX) }) as u32
        } else {
            0
        };''',
        'GL element limit'
    )
    # Use an actual R/RG/RGBA16F render+blend result for owned CGL.
    src = replace_one(
        src,
        """        private_caps.set(
            super::PrivateCapabilities::COLOR_BUFFER_HALF_FLOAT,
            color_buffer_half_float || color_buffer_float,
        );""",
        """        let half_float_color = color_buffer_half_float || color_buffer_float;
        #[cfg(target_os = "macos")]
        let half_float_color = gl.native_half_float_color().unwrap_or(half_float_color);
        private_caps.set(
            super::PrivateCapabilities::COLOR_BUFFER_HALF_FLOAT,
            half_float_color,
        );""",
        'measured half float target capabilities'
    )
    # Native GeForce 320M does not implement all sized formats at 4x MSAA.
    # This first CGL backend is intentionally single-sample, matching the
    # Rustudio GL render path. Don't claim a global MAX_SAMPLES for each format.
    src = replace_one(
        src, 'let sample_count = {\n',
        '#[cfg(target_os = "macos")]\n        let sample_count = Tfc::empty();\n'
        '        #[cfg(not(target_os = "macos"))]\n        let sample_count = {\n',
        'native single-sample capabilities'
    )
    src = replace_one(
        src, 'if surface.presentable {\n',
        '#[cfg(target_os = "macos")]\n'
        '        if !surface.matches_context(&self.shared.context) { return None; }\n'
        '        if surface.presentable {\n',
        'surface context identity'
    )
    # Native window presentation is only the verified ordinary UNORM path.
    src = replace_one(
        src,
        '            if self\n                .shared\n                .private_caps\n                .contains(super::PrivateCapabilities::COLOR_BUFFER_HALF_FLOAT)',
        '            #[cfg(not(target_os = "macos"))]\n'
        '            if self\n                .shared\n                .private_caps\n                .contains(super::PrivateCapabilities::COLOR_BUFFER_HALF_FLOAT)',
        'native surface formats',
    )
    return src


def patch_hal_manifest(src):
    src = replace_one(src, 'gles = [\n',
                      'gles = [\n    "dep:dispatch2",\n', 'gles dependencies')
    if 'dependencies.dispatch2]' in src:
        raise ValueError("unexpected existing dispatch2 dependency")
    # Already pinned in the Rustudio Cargo.lock; used to release AppKit views
    # asynchronously on main if Core drops a surface on a worker.
    return src.rstrip() + '''
[target.'cfg(target_os = "macos")'.dependencies.dispatch2]
version = "=0.3.1"
optional = true
'''


def patch_lock(src):
    # Modify only the exact wgpu-hal package entry; reuse existing dispatch2.
    if src.count(LOCKNAME + LOCKSOURCE) != 1:
        raise ValueError("unexpected wgpu-hal lock entry")
    if src.count('name = "dispatch2"\nversion = "0.3.1"\n') != 1:
        raise ValueError("expected pinned dispatch2 0.3.1")
    before, tail = src.split(LOCKNAME + LOCKSOURCE)
    entry, sep, after = tail.partition('\n[[package]]')
    if not sep or '\n "dispatch2",\n' in entry:
        raise ValueError("unexpected wgpu-hal dependency list")
    entry = replace_one(entry, ' "cfg_aliases",\n',
                        ' "cfg_aliases",\n "dispatch2",\n', 'wgpu-hal lock dependencies')
    return before + LOCKNAME + entry + sep + after


def materialize(root, data, source_path):
    if hashlib.sha256(data).hexdigest() != HASH:
        raise ValueError("wgpu-hal archive does not match pinned Cargo checksum")
    cargo, lock = root / 'Cargo.toml', root / 'Cargo.lock'
    manifest, locked = cargo.read_text(), lock.read_text()
    dest = root / REL
    # Refuse stale or partially patched copies; rerun from a clean checkout.
    if (dest.exists() or dest.is_symlink() or PATCH_ENTRY in manifest
            or manifest.count(PATCH_HEADER) != 1
            or locked.count(LOCKNAME + LOCKSOURCE) != 1):
        raise ValueError("unexpected workspace; use a clean pinned checkout")
    new_manifest = replace_one(manifest, PATCH_HEADER,
                               PATCH_HEADER + PATCH_ENTRY, 'workspace patch table')
    new_lock = patch_lock(locked)
    overlay = source_path.read_bytes()
    if not overlay or b'SPDX-License-Identifier: MIT OR Apache-2.0' not in overlay:
        raise ValueError("missing native CGL source/license header")
    with tempfile.TemporaryDirectory(dir=root / "vendor") as tmp:
        base = Path(tmp)
        with tarfile.open(fileobj=io.BytesIO(data), mode='r:gz') as archive:
            for member in archive:
                p = PurePosixPath(member.name)
                if p.parts[:1] != (NAME,) or '..' in p.parts or p.is_absolute():
                    raise ValueError("unexpected member path")
                out = base.joinpath(*p.parts)
                if member.isdir():
                    out.mkdir(parents=True, exist_ok=True)
                elif member.isfile():
                    out.parent.mkdir(parents=True, exist_ok=True)
                    with archive.extractfile(member) as r, out.open('xb') as w:
                        shutil.copyfileobj(r, w)
                else:
                    raise ValueError("nonregular archive member")
        src = base / NAME
        for license_name in ("LICENSE.MIT", "LICENSE.APACHE"):
            if not (src / license_name).is_file():
                raise ValueError(f"missing upstream license notice: {license_name}")
        gles = src / 'src/gles'
        modules, adapter, manifest_file = gles / 'mod.rs', gles / 'adapter.rs', src / 'Cargo.toml'
        if (gles / 'cgl.rs').exists():
            raise ValueError("upstream already contains native CGL")
        modules.write_text(patch_modules(modules.read_text()))
        adapter.write_text(patch_adapter(adapter.read_text()))
        manifest_file.write_text(patch_hal_manifest(manifest_file.read_text()))
        (gles / 'cgl.rs').write_bytes(overlay)
        src.rename(dest)
    cargo.write_text(new_manifest)
    lock.write_text(new_lock)


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[3])
    ap.add_argument('--crate', type=Path)
    opt = ap.parse_args()
    if opt.crate:
        data = opt.crate.read_bytes()
    else:
        with urlopen(URL, timeout=60) as response:
            data = response.read(16 * 1024 * 1024 + 1)
    materialize(opt.root, data, Path(__file__).with_name("cgl.rs"))
    print("Prepared wgpu-hal native CGL review candidate; native compile/runtime still required.")
