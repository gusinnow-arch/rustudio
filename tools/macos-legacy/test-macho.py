#!/usr/bin/env python3
"""Synthetic dynamic binding regressions for the High Sierra Mach-O checker."""
import importlib.util
import pathlib
import struct
import tempfile
import unittest

CHECKER = pathlib.Path(__file__).resolve().parent / "verify-macho.py"
SPEC = importlib.util.spec_from_file_location("verify_macho", CHECKER)
MOD = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MOD)

def fake_macho(symbol, *, weak=False, lazy=False, chained=False):
    binding = bytes([0x41 if weak else 0x40]) + symbol + b'\0\x90\0'
    minimum = struct.pack("<IIII", 0x24, 16, (10<<16)|(13<<8), 0)
    # Empty nlist intentionally models stripped binaries.
    command_size = 16+24+48+(16 if chained else 0)
    offset = 32+command_size
    symtab = struct.pack("<IIIIII", 2, 24, offset+len(binding), 0, offset+len(binding), 1)
    sizes = [0,0,0,0,0,0,0,0,0,0]
    sizes[6 if lazy else 2:8 if lazy else 4] = [offset, len(binding)]
    dyld = struct.pack("<12I", 0x80000022, 48, *sizes)
    extra = struct.pack("<4I",0x80000034,16,offset,0) if chained else b''
    header = struct.pack("<8I",0xfeedfacf,0x01000007,3,2,4 if chained else 3,command_size,0,0)
    return header+minimum+symtab+dyld+extra+binding+b'\0'

class VerifyImports(unittest.TestCase):
    def verify(self, blob):
        with tempfile.TemporaryDirectory() as d:
            p = pathlib.Path(d) / 'fixture'
            p.write_bytes(blob)
            MOD.verify(p)

    def test_rejects_haswell(self):
        blob=bytearray(fake_macho(b'_good'))
        struct.pack_into('<I', blob, 8, 8)
        with self.assertRaisesRegex(ValueError, 'CPU subtype'):
            self.verify(blob)

    def test_rejects_new_os_floor(self):
        blob=bytearray(fake_macho(b'_good'))
        struct.pack_into('<I', blob, 40, 11<<16)
        with self.assertRaisesRegex(ValueError, 'macOS floor'):
            self.verify(blob)

    def test_allowed(self):
        self.verify(fake_macho(b'_SecKeychainFindGenericPassword'))

    def test_missing_symbol_ordinary(self):
        with self.assertRaisesRegex(ValueError, 'kSecUseDataProtectionKeychain'):
            self.verify(fake_macho(b'_kSecUseDataProtectionKeychain'))

    def test_missing_symbol_lazy(self):
        with self.assertRaisesRegex(ValueError, 'kSecUseDataProtectionKeychain'):
            self.verify(fake_macho(b'_kSecUseDataProtectionKeychain', lazy=True))

    def test_missing_symbol_weak(self):
        with self.assertRaisesRegex(ValueError, 'kSecUseDataProtectionKeychain'):
            self.verify(fake_macho(b'_kSecUseDataProtectionKeychain', weak=True))

    def test_chained_fixups(self):
        with self.assertRaisesRegex(ValueError, 'chained fixups'):
            self.verify(fake_macho(b'_valid', chained=True))

class AngleLabMachO(unittest.TestCase):
    def test_only_opt_in_dylib(self):
        blob=bytearray(fake_macho(b'_good'))
        struct.pack_into('<I',blob,12,6)
        with tempfile.TemporaryDirectory() as d:
            p=pathlib.Path(d)/'libEGL.dylib'
            p.write_bytes(blob)
            with self.assertRaisesRegex(ValueError,'Mach-O file type'):
                MOD.verify(p)
            MOD.verify(p,angle_lab=True)

    def test_exact_dylib_names_only(self):
        blob=bytearray(fake_macho(b'_good'))
        struct.pack_into('<I',blob,12,6)
        with tempfile.TemporaryDirectory() as d:
            p=pathlib.Path(d)/'imposter.dylib'
            p.write_bytes(blob)
            with self.assertRaisesRegex(ValueError,'Mach-O file type'):
                MOD.verify(p,angle_lab=True)

if __name__ == '__main__':
    unittest.main()
