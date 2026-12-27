#!/usr/bin/env python3
"""Materialize the pinned CPAL source overlay in a disposable High Sierra checkout.

Run before cargo build --locked. --crate takes the original .crate for offline CI.
Never edits the Cargo registry or installs anything on the end user's machine.
"""
import argparse
import hashlib
import io
from pathlib import Path, PurePosixPath
import shutil
import tarfile
import tempfile
from urllib.request import urlopen

NAME = "cpal-0.18.2"
HASH = "6f02e8d0327b42d3e2e4ab2119af397344eb9fc54a34bf0ddeaa1277af8681f1"
CRATE_URL = f"https://static.crates.io/crates/cpal/{NAME}.crate"
REL = "vendor/cpal-high-sierra"
BLOCK = '[patch.crates-io]\n'
ENTRY = f'cpal = {{ path = "{REL}" }}\n'
LOCKNAME = 'name = "cpal"\nversion = "0.18.2"\n'
LOCKSOURCE = f'source = "registry+https://github.com/rust-lang/crates.io-index"\nchecksum = "{HASH}"\n'
TARGET = 'src/host/coreaudio/macos/loopback.rs'
# Only the modern system-audio recording capability is unavailable. CPAL uses
# the unmodified AudioUnit input branch for microphones and real output
# streams for speakers. A loopback device must never be constructible.
REPLACEMENT = """//! High Sierra port: the macOS 14.2+ CoreAudio tap API is unavailable.
//! Replaces only the system-output recording module in CPAL 0.18.2.
//! CPAL is distributed under Apache-2.0; see the bundled LICENSE.
use super::device::Device;
use crate::{Error, ErrorKind};
use std::convert::Infallible;

#[derive(PartialEq, Eq)]
pub struct LoopbackDevice {
    pub aggregate_device: Device,
    _unavailable: Infallible,
}

impl LoopbackDevice {
    pub fn from_device(_device: &Device) -> Result<Self, Error> {
        Err(Error::with_message(
            ErrorKind::UnsupportedOperation,
            "System output recording requires CoreAudio process taps; unavailable in the High Sierra build",
        ))
    }
}
"""


def materialize(root, data):
    if hashlib.sha256(data).hexdigest() != HASH:
        raise ValueError("CPAL archive does not match the pinned Cargo checksum")
    cargo, lock = root / 'Cargo.toml', root / 'Cargo.lock'
    manifest, locked = cargo.read_text(), lock.read_text()
    dest = root / REL
    if manifest.count(ENTRY) == 1 and (LOCKNAME + 'dependencies = [') in locked:
        if not (dest / TARGET).is_file() or (dest / TARGET).read_text() != REPLACEMENT:
            raise ValueError("inconsistent local CPAL overlay; use a clean checkout")
        return
    if (dest.exists() or dest.is_symlink() or manifest.count(BLOCK) != 1
            or ENTRY in manifest or locked.count(LOCKNAME + LOCKSOURCE) != 1):
        raise ValueError("unexpected workspace; use the pinned, unmodified CPAL dependency")
    # Refuse traversal, symlinks, special files; only extract pinned regular files.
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
        if not (src / "LICENSE").is_file() or "AudioHardwareDestroyProcessTap" not in (src / TARGET).read_text():
            raise ValueError("unexpected upstream layout")
        (src / TARGET).write_text(REPLACEMENT)
        src.rename(dest)
    cargo.write_text(manifest.replace(BLOCK, BLOCK + ENTRY, 1))
    lock.write_text(locked.replace(LOCKNAME + LOCKSOURCE, LOCKNAME, 1))


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[3])
    ap.add_argument('--crate', type=Path)
    opt = ap.parse_args()
    if opt.crate:
        data = opt.crate.read_bytes()
    else:
        with urlopen(CRATE_URL, timeout=60) as response:
            data = response.read(4 * 1024 * 1024 + 1)
    materialize(opt.root, data)
    print("Prepared CPAL: microphone and playback retained; system-output taps unavailable.")
