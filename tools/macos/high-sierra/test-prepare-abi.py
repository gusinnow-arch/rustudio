#!/usr/bin/env python3
"""Offline regression harness: pass the pinned original cpal .crate as argv[1]."""
import importlib.util
from pathlib import Path
import tempfile
import sys
import tomllib

spec = importlib.util.spec_from_file_location('prepare_abi', Path(__file__).with_name('prepare-abi.py'))
abi = importlib.util.module_from_spec(spec)
spec.loader.exec_module(abi)
archive = Path(sys.argv[1]).read_bytes()
root = Path(__file__).resolve().parents[3]
with tempfile.TemporaryDirectory() as d:
    dst = Path(d)
    (dst / 'vendor').mkdir()
    for f in ('Cargo.toml', 'Cargo.lock'):
        (dst / f).write_bytes((root / f).read_bytes())
    # Corrupted download fails before creating a crate or changing the manifest.
    m0 = (dst / 'Cargo.toml').read_bytes()
    try:
        abi.materialize(dst, archive + b'!')
    except ValueError:
        pass
    else:
        raise AssertionError('accepted corrupted crate')
    assert (dst / 'Cargo.toml').read_bytes() == m0 and not (dst / abi.REL).exists()
    abi.materialize(dst, archive)
    m1 = (dst / 'Cargo.toml').read_bytes()
    l1 = (dst / 'Cargo.lock').read_bytes()
    assert tomllib.loads(m1.decode())['patch']['crates-io']['cpal']['path'] == abi.REL
    entries = [p for p in tomllib.loads(l1.decode())['package'] if p['name']=='cpal']
    assert len(entries)==1 and entries[0]['version']=='0.18.2' and 'source' not in entries[0]
    assert (dst / abi.REL / 'LICENSE').is_file()
    abi.materialize(dst, archive)
    assert (dst / 'Cargo.toml').read_bytes()==m1 and (dst / 'Cargo.lock').read_bytes()==l1
    (dst / abi.REL / abi.TARGET).write_text('inconsistent overlay')
    try:
        abi.materialize(dst, archive)
    except ValueError:
        pass
    else:
        raise AssertionError('accepted inconsistent overlay')
print('PASS: hash rejection, pinned path dependency + lock, license, repeat, inconsistency rejection')
