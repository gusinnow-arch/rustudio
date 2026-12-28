#!/usr/bin/env python3
"""Source/manifest tests with the original SHA-pinned wgpu-hal crate.
Not a Rust compilation or an OpenGL test. Run before the native build.
"""
import argparse
import hashlib
import importlib.util
import io
from pathlib import Path
import sys
import tarfile
import tomllib

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("prepare_native_cgl", HERE / "prepare-native-cgl.py")
patch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patch)

ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("crate", type=Path)
ap.add_argument("--root", type=Path, default=HERE.parents[2])
opt = ap.parse_args()
data = opt.crate.read_bytes()
assert hashlib.sha256(data).hexdigest() == patch.HASH
with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as archive:
    def file(name):
        return archive.extractfile(patch.NAME + "/" + name).read().decode()
    modules = patch.patch_modules(file("src/gles/mod.rs"))
    assert modules.count("mod cgl;") == 1
    assert modules.count('not(any(windows, webgl, target_os = "macos"))') == 3
    adapter = patch.patch_adapter(file("src/gles/adapter.rs"))
    assert "let sample_count = Tfc::empty();" in adapter
    assert "surface.matches_context(&self.shared.context)" in adapter
    assert "gl.native_half_float_color()" in adapter
    manifest = tomllib.loads(patch.patch_hal_manifest(file("Cargo.toml")))
    assert "dep:dispatch2" in manifest["features"]["gles"]
    assert manifest["target"]['cfg(target_os = "macos")']["dependencies"]["dispatch2"]["version"] == "=0.3.1"
    assert file("LICENSE.MIT") and file("LICENSE.APACHE")
original = (opt.root / "Cargo.lock").read_text()
old, new = tomllib.loads(original), tomllib.loads(patch.patch_lock(original))
hal = next(p for p in old["package"] if p["name"] == "wgpu-hal")
hal.pop("source")
hal.pop("checksum")
hal["dependencies"].append("dispatch2")
hal["dependencies"].sort()
assert old == new, "lockfile changed unrelated package"
for fn in [patch.patch_modules, patch.patch_adapter, patch.patch_lock, patch.patch_hal_manifest]:
    try:
        fn("unexpected upstream")
    except ValueError:
        pass
    else:
        raise AssertionError(f"{fn.__name__} accepted wrong upstream")
try:
    patch.materialize(None, b"wrong", None)
except ValueError:
    pass
else:
    raise AssertionError("incorrect SHA accepted")
source = (HERE / "cgl.rs").read_text()
assert "libEGL" not in source
assert "GLSL ES" not in source
assert "PFA_ACCELERATED" in source and "CGLFlushDrawable" in source
assert "probe_half_float_color" in source
print("PASS: real archive source anchors, scoped macOS cfg, lock, manifest, licenses, bad hash")
