#!/usr/bin/env python3
"""Validate PS3 import FNID/stub pairing one .lib.stub record at a time.

The import record gives the start of a library's FNID run and stub run.
PSL1GHT's sprxlinker determines the run length from the next library FNID
start; this script mirrors that rule, then checks each function name in the
two corresponding spans.
"""
import pathlib
import re
import struct
import subprocess
import sys
import tempfile

if len(sys.argv) != 2:
    raise SystemExit("usage: validate_ps3_imports.py <unstripped-ppu-elf>")

elf = pathlib.Path(sys.argv[1])
NM = "powerpc64-ps3-elf-nm"
READELF = "powerpc64-ps3-elf-readelf"
OBJCOPY = "powerpc64-ps3-elf-objcopy"

def section_info(readelf_text, section_name):
    pattern = (
        r"^\s*\[\s*\d+\]\s+" + re.escape(section_name) +
        r"\s+\S+\s+([0-9a-fA-F]+)\s+[0-9a-fA-F]+\s+([0-9a-fA-F]+)"
    )
    match = re.search(pattern, readelf_text, re.MULTILINE)
    if not match:
        raise SystemExit("Missing ELF section: " + section_name)
    return int(match.group(1), 16), int(match.group(2), 16)

def dump_section(tempdir, section_name):
    output = pathlib.Path(tempdir) / (section_name.replace(".", "_") + ".bin")
    subprocess.run(
        [OBJCOPY, "--dump-section", section_name + "=" + str(output), str(elf)],
        check=True,
    )
    return output.read_bytes()

readelf_text = subprocess.check_output([READELF, "-SW", str(elf)], text=True)
fnid_addr, fnid_size = section_info(readelf_text, ".rodata.sceFNID")
stub_addr, stub_size = section_info(readelf_text, ".data.sceFStub")
resident_addr, resident_size = section_info(readelf_text, ".rodata.sceResident")
libstub_addr, libstub_size = section_info(readelf_text, ".lib.stub")

if fnid_size % 4 or stub_size % 4:
    raise SystemExit("FNID/stub section size is not a multiple of four bytes")

nm_text = subprocess.check_output([NM, "-an", str(elf)], text=True)
fnid_symbols = {}
slot_symbols = {}
symbols_at_address = {}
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
    else:
        symbols_at_address.setdefault(address, set()).add(symbol)

with tempfile.TemporaryDirectory(prefix="ps3-import-check-") as tempdir:
    libstub_data = dump_section(tempdir, ".lib.stub")
    resident_data = dump_section(tempdir, ".rodata.sceResident")

if len(libstub_data) % 44:
    raise SystemExit(
        ".lib.stub size is not a whole number of 44-byte PSL1GHT import records: "
        + str(len(libstub_data))
    )
record_count = len(libstub_data) // 44
if record_count == 0:
    raise SystemExit("No PS3 library import records found")

# sprxlinker.c's packed Stub is 44 bytes:
# I header1, H header2, H imports, then nine big-endian 32-bit fields.
records = []
for index in range(record_count):
    fields = struct.unpack_from(">IHH9I", libstub_data, index * 44)
    name_ptr, fnid_start, slot_start = fields[5], fields[6], fields[7]
    if not fnid_start or not slot_start:
        raise SystemExit("Import record " + str(index) + " has a null FNID/stub pointer")
    if fnid_start % 4 or slot_start % 4:
        raise SystemExit("Import record " + str(index) + " has an unaligned table pointer")
    name = ""
    name_offset = name_ptr - resident_addr
    if 0 <= name_offset < len(resident_data):
        raw_name = resident_data[name_offset:].split(b"\0", 1)[0]
        name = raw_name.decode("ascii", errors="replace")
    if not name:
        aliases = [
            value for value in symbols_at_address.get(fnid_start, set())
            if not value.startswith(".")
        ]
        name = sorted(aliases)[0] if aliases else "library@" + hex(fnid_start)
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

fnid_end = fnid_addr + fnid_size
slot_end = stub_addr + stub_size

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
total_imports = 0

print("PS3 import table, checked per library:")
print("{:<28} {:>7} {:>7}  {}".format("Library", "FNIDs", "Stubs", "Result"))

for record in sorted(records, key=lambda item: item["name"]):
    fnid_start = record["fnid_start"]
    slot_start = record["slot_start"]
    fnid_count = span_count(fnid_start, fnid_starts, fnid_addr, fnid_end, "FNID")
    slot_count = span_count(slot_start, slot_starts, stub_addr, slot_end, "stub")
    total_imports += fnid_count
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

if total_imports != fnid_size // 4:
    errors.append(
        "library FNID spans cover " + str(total_imports) +
        " entries, but .rodata.sceFNID contains " + str(fnid_size // 4)
    )
if sum(
    span_count(record["slot_start"], slot_starts, stub_addr, slot_end, "stub")
    for record in records
) != stub_size // 4:
    errors.append(
        "library stub spans do not cover all " + str(stub_size // 4) +
        " entries in .data.sceFStub"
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
        record_count, total_imports
    )
)
