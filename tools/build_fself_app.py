#!/usr/bin/env python3
"""Create an APP-type PS3 fSELF candidate from a big-endian ELF64 PPU executable.

This is an experimental debug/fSELF candidate, not a Sony retail-signed SELF.
It does not prove PS3HEN compatibility.
"""
from pathlib import Path
import hashlib
import struct
import sys


def align(n, a):
    return (n + a - 1) & ~(a - 1)


def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: build_fself_app.py input.elf output.EBOOT.BIN")

    elf_path, out_path = map(Path, sys.argv[1:])
    data = elf_path.read_bytes()

    if len(data) < 64 or data[:4] != b"\x7fELF" or data[4:6] != b"\x02\x02":
        raise SystemExit("Expected ELF64 big-endian input (PS3 PPU ELF)")

    e_phoff, e_shoff = struct.unpack_from(">QQ", data, 0x20)
    e_phentsize, e_phnum, e_shentsize, e_shnum, _ = struct.unpack_from(">5H", data, 0x36)

    if e_phentsize != 56 or e_phnum == 0 or e_phoff + e_phentsize * e_phnum > len(data):
        raise SystemExit("Unexpected or invalid ELF program-header table")
    if e_shentsize != 64 or e_shnum == 0 or e_shoff + e_shentsize * e_shnum > len(data):
        raise SystemExit("Unexpected or invalid ELF section-header table")

    appinfo_off = 0x70
    elf_off = align(appinfo_off + 24, 0x10)
    phdr_off = elf_off + 64
    phdrs = [
        data[e_phoff + i * e_phentsize:e_phoff + (i + 1) * e_phentsize]
        for i in range(e_phnum)
    ]
    phdr_offsets_off = align(phdr_off + len(phdrs) * 56, 0x10)
    digest_off = align(phdr_offsets_off + len(phdrs) * 32, 0x10)
    digest_size = 0x50
    end_header = digest_off + digest_size
    elf_payload_off = align(end_header, 0x80)

    header = struct.pack(
        ">IIHHI" + "Q" * 11,
        0x53434500, 2, 0x8000, 1, end_header - 0x10,
        elf_payload_off, len(data), 3,
        appinfo_off, elf_off, phdr_off,
        elf_payload_off + e_shoff, phdr_offsets_off,
        0, digest_off, digest_size
    )
    if len(header) != 0x68:
        raise SystemExit(f"Internal SELF header size error: {len(header):#x}")

    appinfo = struct.pack(">QIIQ", 0x1010000001000003, 0x01000002, 4, 0x0001000000000000)

    offsets = bytearray()
    for ph in phdrs:
        p_type, _p_flags = struct.unpack_from(">II", ph, 0)
        p_offset, _vaddr, _paddr, p_filesz = struct.unpack_from(">QQQQ", ph, 8)
        offsets += struct.pack(
            ">QQIIII", p_offset + elf_payload_off, p_filesz, 1, 0, 0,
            2 if p_type == 1 else 0
        )

    digest = struct.pack(">IIQ", 2, 0x40, 0)
    digest += bytes.fromhex("627cb1808ab938e32c8c091708726a579e2586e4")
    digest += bytes(0x14 + 0x08)

    out = bytearray()
    out += header
    out += bytes(appinfo_off - len(out))
    out += appinfo
    out += bytes(elf_off - len(out))
    out += data[:64]
    for ph in phdrs:
        out += ph
    out += bytes(phdr_offsets_off - len(out))
    out += offsets
    out += bytes(digest_off - len(out))
    out += digest
    out += bytes(elf_payload_off - len(out))
    out += data

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(out)
    print(f"Created APP-type fSELF candidate: {out_path} ({len(out)} bytes)")
    print(f"Source ELF SHA256: {hashlib.sha256(data).hexdigest()}")
    print(f"Candidate SHA256: {hashlib.sha256(out).hexdigest()}")
    print("AppInfo SELF type: 4 (APP)")
    print("Key revision: 0x8000 (debug/fSELF; not retail-signed)")


if __name__ == "__main__":
    main()
