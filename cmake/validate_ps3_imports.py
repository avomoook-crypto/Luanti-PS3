#!/usr/bin/env python3
"""Validate PS3 import FNID/stub pairing one .lib.stub record at a time.

PSL1GHT's sprxlinker reads each library's FNID start from its .lib.stub
record and infers the run length from the next greater FNID start. This
checker mirrors that rule for both the FNID and stub sections, and compares
the function symbols at the corresponding entries.
"""
import pathlib
import re
import struct
import subprocess
import sys

if len(sys.argv) != 2:
    raise SystemExit("usage: validate_ps3_imports.py <unstripped-ppu-elf>")

elf = pathlib.Path(sys.argv[1])
NM = "powerpc64-ps3-elf-nm"

def read_elf_sections(path):
    data = path.read_bytes()
    if len(data) < 64 or data[:4] != b"\x7fELF":
        raise SystemExit("Input is not an ELF file")
    if data[4] != 2 or data[5] != 2:
        raise SystemExit("Expected a 64-bit, big-endian PS3 PPU ELF")
    shoff = struct.unpack_from(">Q", data, 40)[0]
    shentsize, shnum, shstrndx = struct.unpack_from(">HHH", data, 58)
    expected_size = struct.calcsize(">IIQQQQIIQQ")
    if shentsize < expected_size or shnum == 0 or shstrndx >= shnum:
        raise SystemExit("Invalid or unsupported ELF section-header table")
    if shoff + shentsize * shnum > len(data):
        raise SystemExit("ELF section-header table extends beyond end of file")

    headers = []
    for index in range(shnum):
        offset = shoff + index * shentsize
        headers.append(struct.unpack_from(">IIQQQQIIQQ", data, offset))

    shstr_header = headers[shstrndx]
    shstr_offset, shstr_size = shstr_header[4], shstr_header[5]
    shstr = data[shstr_offset:shstr_offset + shstr_size]
    sections = {}
    for header in headers:
        name_offset = header[0]
        if name_offset >= len(shstr):
            continue
        end = shstr.find(b"\0", name_offset)
        if end < 0:
            continue
        name = shstr[name_offset:end].decode("ascii", errors="replace")
        if name:
            address, offset, size = header[3], header[4], header[5]
            if offset + size > len(data):
                raise SystemExit("ELF section " + name + " extends beyond end of file")
            sections[name] = (address, data[offset:offset + size])
    return sections

sections = read_elf_sections(elf)
required = (".rodata.sceResident", ".rodata.sceFNID", ".lib.stub", ".data.sceFStub")
for name in required:
    if name not in sections:
        raise SystemExit("Missing ELF section: " + name)

resident_addr, resident_data = sections[".rodata.sceResident"]
fnid_addr, fnid_data = sections[".rodata.sceFNID"]
_, libstub_data = sections[".lib.stub"]
stub_addr, stub_data = sections[".data.sceFStub"]

if len(fnid_data) % 4 or len(stub_data) % 4:
    raise SystemExit("FNID/stub section size is not a multiple of four bytes")
if len(libstub_data) % 44:
    raise SystemExit(
        ".lib.stub size is not a whole number of 44-byte PSL1GHT import records: "
        + str(len(libstub_data))
    )

nm_text = subprocess.check_output([NM, "-an", str(elf)], text=True)
fnid_symbols = {}
slot_symbols = {}
for line in nm_text.splitlines():
    fields = line.split()
    if len(fields) < 3:
        continue
    try:
        address = int(fields[0], 16)
    except ValueError:
        continue
    symbol = fields[-1]
    if symbol.endswith("_fnid"):
        fnid_symbols.setdefault(address, set()).add(symbol[:-5])
    elif symbol.endswith("_stub"):
        slot_symbols.setdefault(address, set()).add(symbol[:-5])

record_count = len(libstub_data) // 44
if record_count == 0:
    raise SystemExit("No PS3 library import records found")

records = []
for index in range(record_count):
    fields = struct.unpack_from(">IHH9I", libstub_data, index * 44)
    name_ptr, fnid_start, slot_start = fields[5], fields[6], fields[7]
    if not fnid_start or not slot_start:
        raise SystemExit("Import record " + str(index) + " has a null FNID/stub pointer")
    if fnid_start % 4 or slot_start % 4:
        raise SystemExit("Import record " + str(index) + " has an unaligned table pointer")
    name_offset = name_ptr - resident_addr
    if not (0 <= name_offset < len(resident_data)):
        raise SystemExit(
            "Import record " + str(index) +
            " has a library-name pointer outside .rodata.sceResident"
        )
    raw_name = resident_data[name_offset:].split(b"\0", 1)[0]
    name = raw_name.decode("ascii", errors="replace")
    if not name:
        raise SystemExit("Import record " + str(index) + " has an empty library name")
    records.append({
        "name": name,
        "fnid_start": fnid_start,
        "slot_start": slot_start,
        "record_index": index,
    })

fnid_starts = [record["fnid_start"] for record in records]
slot_starts = [record["slot_start"] for record in records]
if len(set(fnid_starts)) != len(fnid_starts):
    raise SystemExit("Duplicate library FNID start pointers in .lib.stub")
if len(set(slot_starts)) != len(slot_starts):
    raise SystemExit("Duplicate library stub start pointers in .lib.stub")

fnid_end = fnid_addr + len(fnid_data)
stub_end = stub_addr + len(stub_data)

def span_count(start, starts, section_start, section_end, label):
    if start < section_start or start >= section_end:
        raise SystemExit(label + " pointer " + hex(start) + " is outside its section")
    later = [candidate for candidate in starts if candidate > start]
    end = min(later) if later else section_end
    if end < start or (end - start) % 4:
        raise SystemExit(label + " span is not aligned at " + hex(start))
    return (end - start) // 4

errors = []
checked_fnid_addresses = set()
checked_slot_addresses = set()
total_fnids = 0
total_slots = 0

print("PS3 import table, checked per library:")
print("{:<28} {:>7} {:>7}  {}".format("Library", "FNIDs", "Stubs", "Result"))

for record in sorted(records, key=lambda item: item["name"]):
    fnid_start = record["fnid_start"]
    slot_start = record["slot_start"]
    fnid_count = span_count(fnid_start, fnid_starts, fnid_addr, fnid_end, "FNID")
    slot_count = span_count(slot_start, slot_starts, stub_addr, stub_end, "stub")
    total_fnids += fnid_count
    total_slots += slot_count
    library_errors = []

    if fnid_count != slot_count:
        library_errors.append(
            "run lengths differ (FNID " + str(fnid_count) +
            ", stub " + str(slot_count) + ")"
        )

    for index in range(min(fnid_count, slot_count)):
        fnid_entry = fnid_start + index * 4
        slot_entry = slot_start + index * 4
        checked_fnid_addresses.add(fnid_entry)
        checked_slot_addresses.add(slot_entry)
        fnid_names = fnid_symbols.get(fnid_entry, set())
        slot_names = slot_symbols.get(slot_entry, set())
        if not fnid_names:
            library_errors.append("missing _fnid symbol at " + hex(fnid_entry))
        elif not slot_names:
            library_errors.append("missing _stub symbol at " + hex(slot_entry))
        elif not (fnid_names & slot_names):
            library_errors.append(
                "entry " + str(index) + " pairs FNID " +
                ",".join(sorted(fnid_names)) + " with stub " +
                ",".join(sorted(slot_names))
            )

    status = "FAIL" if library_errors else "OK"
    print("{:<28} {:>7} {:>7}  {}".format(
        record["name"], fnid_count, slot_count, status
    ))
    for error in library_errors:
        errors.append(record["name"] + ": " + error)
        print("  ERROR: " + error)

if total_fnids != len(fnid_data) // 4:
    errors.append(
        "library FNID spans cover " + str(total_fnids) +
        " entries, but .rodata.sceFNID contains " + str(len(fnid_data) // 4)
    )
if total_slots != len(stub_data) // 4:
    errors.append(
        "library stub spans cover " + str(total_slots) +
        " entries, but .data.sceFStub contains " + str(len(stub_data) // 4)
    )

unmapped_fnids = set(fnid_symbols) - checked_fnid_addresses
unmapped_slots = set(slot_symbols) - checked_slot_addresses
print(
    "Unscoped nm labels (outside the loader-described table spans): "
    "FNID={}, stub={} (informational)".format(
        len(unmapped_fnids), len(unmapped_slots)
    )
)

if errors:
    print("PS3 per-library import validation FAILED:")
    for error in errors:
        print("  - " + error)
    raise SystemExit(1)

print(
    "PASS: {} libraries, {} matched import entries; "
    ".rodata.sceFNID and .data.sceFStub are fully covered.".format(
        record_count, total_fnids
    )
)
