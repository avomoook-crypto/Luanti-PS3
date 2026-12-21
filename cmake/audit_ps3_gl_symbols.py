#!/usr/bin/env python3
"""Compare Luanti's used OpenGL procedure pointers with RSXGL's exported symbols."""

import argparse
import os
import re
import subprocess
from collections import defaultdict
from pathlib import Path

SOURCE_DIRS = (
    "irr/src/OpenGL",
    "irr/src/OpenGL3",
    "src/client",
)
SOURCE_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hpp"}
CALL_RE = re.compile(r"\bGL\.([A-Za-z_][A-Za-z0-9_]*)\s*\(")
LOADER_RE = re.compile(
    r'if\s*\(!([A-Za-z_][A-Za-z0-9_]*)\)\s*\1\s*=\s*'
    r'\([^;]*?\)cmgr->getProcAddress\("([^"]+)"\);'
)
# These are Irrlicht/OpenGLProcedures helper methods, not GL entry points.
NON_PROC_HELPERS = {"LoadAllProcedures", "IsExtensionPresent"}


def read_exported_symbols(nm, libraries):
    exported = set()
    for library in libraries:
        result = subprocess.run(
            [nm, "-g", "--defined-only", str(library)],
            check=True, text=True, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        for line in result.stdout.splitlines():
            fields = line.split()
            if not fields:
                continue
            name = fields[-1]
            if name.startswith("_gl"):
                name = name[1:]
            if name.startswith("gl"):
                exported.add(name)
    return exported


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", required=True, type=Path)
    parser.add_argument("--nm", required=True)
    parser.add_argument("--libraries", required=True, nargs="+", type=Path)
    args = parser.parse_args()

    root = args.root.resolve()
    for library in args.libraries:
        if not library.is_file():
            raise SystemExit("RSXGL library not found: " + str(library))

    loader_path = root / "irr/src/mt_opengl_loader.cpp"
    loader_text = loader_path.read_text(encoding="utf-8", errors="replace")
    member_to_symbol = {
        member: symbol
        for member, symbol in LOADER_RE.findall(loader_text)
    }

    used = defaultdict(set)
    scanned = 0
    for relative_dir in SOURCE_DIRS:
        directory = root / relative_dir
        if not directory.is_dir():
            raise SystemExit("Source directory not found: " + str(directory))
        for source in directory.rglob("*"):
            if not source.is_file() or source.suffix not in SOURCE_SUFFIXES:
                continue
            scanned += 1
            content = source.read_text(encoding="utf-8", errors="replace")
            for match in CALL_RE.finditer(content):
                used[match.group(1)].add(str(source.relative_to(root)))

    exported = read_exported_symbols(args.nm, args.libraries)
    rows = []
    missing_map = []
    missing_export = []
    for member in sorted(used):
        if member in NON_PROC_HELPERS:
            continue
        symbol = member_to_symbol.get(member)
        if not symbol:
            missing_map.append(member)
            rows.append((member, "(no loader mapping)", "NO MAP"))
        elif symbol in exported:
            rows.append((member, symbol, "OK"))
        else:
            missing_export.append((member, symbol))
            rows.append((member, symbol, "MISSING EXPORT"))

    print("RSXGL OpenGL symbol audit")
    print("Source files scanned: %d" % scanned)
    print("Unique GL procedure members used: %d" % len(rows))
    print("RSXGL exported gl* symbols: %d" % len(exported))
    print("")
    print("Complete RSXGL gl* export list:")
    print(" ".join(sorted(exported)))
    print("")
    probes = (
        "glCreateShader", "glLinkProgram", "glBindVertexArray",
        "glDrawArrays", "glDrawElements", "glDrawRangeElements",
        "glClearDepthf", "glDepthRangef",
    )
    print("Requested core-path probes:")
    for probe in probes:
        print("%-24s %s" % (probe, "FOUND" if probe in exported else "MISSING"))
    print("")
    for member, symbol, status in rows:
        print("%-28s %-38s %s" % (member, symbol, status))

    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary:
        with open(summary, "a", encoding="utf-8") as output:
            output.write("## RSXGL OpenGL symbol audit\n\n")
            output.write(
                "| Luanti GL member | RSXGL procedure | Export check |\n"
                "|---|---|---|\n"
            )
            for member, symbol, status in rows:
                output.write("| %s | %s | **%s** |\n" %
                             (member, symbol, status))
            output.write(
                "\nScanned %d source files; found %d unique used GL members "
                "and %d exported gl* symbols.\n" %
                (scanned, len(rows), len(exported))
            )
            output.write("\n### Explicit core-path probes\n\n")
            for probe in probes:
                output.write("- %s: **%s**\n" %
                             (probe, "FOUND" if probe in exported else "MISSING"))
            output.write("\n### Complete RSXGL gl* export list\n\n")
            output.write(", ".join(sorted(exported)) + "\n")

    if missing_map or missing_export:
        print("")
        print("Potentially unresolved used GL calls:")
        for member in missing_map:
            print("NO LOADER MAPPING: GL.%s" % member)
        for member, symbol in missing_export:
            print("MISSING RSXGL EXPORT: GL.%s -> %s" % (member, symbol))
        print("Diagnostic only: review call paths before treating optional APIs as blockers.")
    else:
        print("All directly referenced GL procedure members map to exported RSXGL symbols.")


if __name__ == "__main__":
    main()
