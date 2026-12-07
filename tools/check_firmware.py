#!/usr/bin/env python3
"""Check the linked Pico 2 W firmware against its budgets (NFR-1, AD-10, AD-11).

The firmware build runs it after the link and before the UF2 is made, so an
image that breaks a budget gets no UF2. At the first violation it prints one
"check_firmware: <reason>" line on stderr and exits 1. It checks, in order:

  flash       The image, from 0x10000000 to the end of its last LOAD segment
              in flash, is at most 2 MiB of the 4 MB flash; the packed
              console (the picoloco_web_<n> symbols) is part of it.
  static RAM  The end of .bss, plus both scratch sections, is at most 400 KiB
              of the 520 KiB SRAM. The runtime peak adds the stack and heap
              high-water marks that GET /api/diag reports.
  C++ flags   Every C++ file in compile_commands.json is built with
              -fno-exceptions and -fno-rtti, each the last of its pair.
  allocation  No PicoLoco object (one under .dir/src/) references operator
              new or new[], a C allocator such as malloc or free, a
              function that returns heap memory such as strdup or
              asprintf, or one of Mongoose's heap helpers such as
              mg_mprintf, mg_json_get_str, mg_file_read or the mg_iobuf_
              functions: a reference to any of them means PicoLoco code
              owns heap memory. Every object that compile_commands.json
              builds under .dir/src/ must be among --objects, so that no
              source in src/ escapes the check.
  hang route  The bytes /api/debug/hang are in the ELF exactly when the build
              type is Debug (AD-11).

On success it prints four "check_firmware:" lines with what it measured.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import shlex
import subprocess
import sys
from pathlib import Path

XIP_BASE = 0x10000000
XIP_END = 0x20000000
SRAM_BASE = 0x20000000
FLASH_BYTES = 4 * 1024 * 1024
FLASH_BUDGET_BYTES = 2 * 1024 * 1024
RAM_BUDGET_BYTES = 400 * 1024

HANG_ROUTE = b"/api/debug/hang"
CPP_SUFFIXES = (".cpp", ".cc", ".cxx")
# CMake keeps each target's objects under <target>.dir/, mirroring the source
# path: PicoLoco's own under .dir/src/, the SDK's under .dir/<its absolute
# path>/, Mongoose's under .dir/third_party/ and the packed console's under
# .dir/generated_web/.
PICOLOCO_OBJECT_MARK = ".dir/src/"
# Any operator new or new[], including the aligned and nothrow forms.
NEW_SYMBOL = re.compile(r"^_Zn[wa]")
# Mongoose's own buffers, connections, timers and TLS stay its business:
# PicoLoco reaches them only through calls that reference none of these.
ALLOCATORS = frozenset(
    {
        # The C allocators, and sbrk, which grows the heap under them.
        "malloc",
        "calloc",
        "realloc",
        "reallocf",
        "_malloc_r",
        "_calloc_r",
        "_realloc_r",
        "_reallocf_r",
        "memalign",
        "_memalign_r",
        "aligned_alloc",
        "posix_memalign",
        "valloc",
        "pvalloc",
        "reallocarray",
        "free",
        "_free_r",
        "sbrk",
        "_sbrk_r",
        # Functions that return heap memory.
        "strdup",
        "strndup",
        "_strdup_r",
        "_strndup_r",
        "asprintf",
        "vasprintf",
        "_asprintf_r",
        "_vasprintf_r",
        "getline",
        "getdelim",
        "open_memstream",
        # Mongoose's heap helpers.
        "mg_calloc",
        "mg_free",
        "mg_mprintf",
        "mg_vmprintf",
        "mg_strdup",
        "mg_json_get_str",
        "mg_json_get_b64",
        "mg_json_get_hex",
        "mg_file_read",
        "mg_fs_open",
        "mg_fs_close",
        "mg_iobuf_init",
        "mg_iobuf_add",
        "mg_iobuf_resize",
        "mg_iobuf_free",
        "mg_rpc_add",
        "mg_rpc_del",
    }
)
# Of ALLOCATORS, those that release heap memory rather than allocate it.
FREES = frozenset({"free", "_free_r", "mg_free", "mg_fs_close", "mg_iobuf_free", "mg_rpc_del"})
WEB_SYMBOL = re.compile(r"^picoloco_web_[0-9]+$")
STATIC_SYMBOLS = (
    "end",
    "__scratch_x_start__",
    "__scratch_x_end__",
    "__scratch_y_start__",
    "__scratch_y_end__",
)
# LOAD <offset> <virtual address> <load address> <file size> ...
HEX = r"0x[0-9a-fA-F]+"
LOAD_SEGMENT = re.compile(rf"^\s*LOAD\s+{HEX}\s+{HEX}\s+({HEX})\s+({HEX})\b")


class Violation(Exception):
    """A budget the firmware breaks, or an input the check cannot use."""


def run_tool(tool: str, *arguments: str) -> str:
    try:
        result = subprocess.run([tool, *arguments], capture_output=True, text=True, check=False)
    except OSError as error:
        raise Violation(f"cannot run {tool}: {error.strerror or error}") from error
    if result.returncode != 0:
        detail = result.stderr.strip() or f"exit status {result.returncode}"
        raise Violation(f"{tool} {' '.join(arguments)} failed: {detail}")
    return result.stdout


def require_file(path: Path, what: str) -> None:
    if not path.is_file():
        raise Violation(f"the {what} {path} is missing")


def image_end(program_headers: str, elf: Path) -> int:
    """The end of the highest LOAD segment that loads into flash."""
    end = None
    for line in program_headers.splitlines():
        match = LOAD_SEGMENT.match(line)
        if match is None:
            continue
        load_address = int(match.group(1), 16)
        file_size = int(match.group(2), 16)
        if file_size > 0 and XIP_BASE <= load_address < XIP_END:
            end = max(end or 0, load_address + file_size)
    if end is None:
        raise Violation(f"no LOAD segment of {elf} loads into flash")
    return end


def parse_symbols(listing: str) -> tuple[dict[str, int], int, int]:
    """The addresses of the static-RAM symbols, and the packed console's size
    and symbol count, from `nm --print-size`."""
    addresses: dict[str, int] = {}
    console_bytes = 0
    console_symbols = 0
    for line in listing.splitlines():
        fields = line.split()
        if len(fields) == 4 and WEB_SYMBOL.match(fields[3]):
            console_bytes += int(fields[1], 16)
            console_symbols += 1
        elif len(fields) in (3, 4) and fields[-1] in STATIC_SYMBOLS:
            addresses[fields[-1]] = int(fields[0], 16)
    return addresses, console_bytes, console_symbols


def static_ram_bytes(addresses: dict[str, int], elf: Path) -> int:
    """chip_diagnostics.cpp's static_bytes: .data and .bss, up to `end`,
    plus both scratch sections."""
    for name in STATIC_SYMBOLS:
        if name not in addresses:
            raise Violation(f"no {name} symbol in {elf}")
    return (
        (addresses["end"] - SRAM_BASE)
        + (addresses["__scratch_x_end__"] - addresses["__scratch_x_start__"])
        + (addresses["__scratch_y_end__"] - addresses["__scratch_y_start__"])
    )


def load_compile_commands(compile_commands: Path) -> list:
    """The entries of the build's compile_commands.json."""
    require_file(compile_commands, "compile commands file")
    try:
        entries = json.loads(compile_commands.read_text(encoding="utf-8"))
    except OSError as error:
        raise Violation(f"cannot read {compile_commands}: {error.strerror or error}") from error
    except ValueError as error:
        raise Violation(f"{compile_commands} is not valid JSON: {error}") from error
    if not isinstance(entries, list):
        raise Violation(f"{compile_commands} is not a list of compile commands")
    return entries


def check_cpp_flags(entries: list, compile_commands: Path) -> int:
    """The number of C++ files checked."""
    checked = 0
    for entry in entries:
        source = str(entry.get("file", "")) if isinstance(entry, dict) else ""
        if not source.endswith(CPP_SUFFIXES):
            continue
        checked += 1
        arguments = entry.get("arguments") or shlex.split(str(entry.get("command", "")))
        for wanted, unwanted in (("-fno-exceptions", "-fexceptions"), ("-fno-rtti", "-frtti")):
            last = None
            for argument in arguments:
                if argument in (wanted, unwanted):
                    last = argument
            if last is None:
                raise Violation(f"{source} is built without {wanted}")
            if last == unwanted:
                raise Violation(f"{source} is built with {unwanted}, not {wanted}")
    if checked == 0:
        raise Violation(f"no C++ file in {compile_commands}")
    return checked


def normalize(path: str) -> str:
    return os.path.normpath(path).replace("\\", "/")


def check_allocation(nm: str, objects: list[str], entries: list) -> int:
    """The number of PicoLoco objects checked."""
    # $<TARGET_OBJECTS> gives paths such as picoloco.dir/./src/app/main.cpp.o.
    picoloco = [path for path in map(normalize, objects) if PICOLOCO_OBJECT_MARK in path]
    if not picoloco:
        raise Violation(f"no PicoLoco object (under {PICOLOCO_OBJECT_MARK}) among {len(objects)} objects")
    for path in picoloco:
        require_file(Path(path), "object")
        for line in run_tool(nm, "-u", path).splitlines():
            fields = line.split()
            if not fields:
                continue
            symbol = fields[-1]
            if NEW_SYMBOL.match(symbol) or symbol in ALLOCATORS:
                does = "frees heap memory" if symbol in FREES else "can allocate"
                raise Violation(f"{path} references {symbol}, which {does}")
    # Every object the build compiles from src/ must have been checked, so a
    # dropped $<TARGET_OBJECTS:...>, or a new library target, cannot quietly
    # shrink what this check covers.
    checked = {normalize(os.path.abspath(path)) for path in picoloco}
    for entry in entries:
        output = entry.get("output") if isinstance(entry, dict) else None
        if not isinstance(output, str):
            continue
        built = normalize(os.path.abspath(os.path.join(str(entry.get("directory", "")), output)))
        if PICOLOCO_OBJECT_MARK in built and built not in checked:
            source = entry.get("file")
            built_from = f", built from {source}," if isinstance(source, str) else ""
            raise Violation(f"{built}{built_from} is not among the --objects, so its allocation would go unchecked")
    return len(picoloco)


def check_hang_route(image: bytes, build_type: str) -> bool:
    """True when the route is in the image, as only a Debug build may have it."""
    present = HANG_ROUTE in image
    debug = build_type.lower() == "debug"
    name = build_type or "unnamed"
    if present and not debug:
        raise Violation(f"the {name} build contains /api/debug/hang, which only a Debug build may")
    if debug and not present:
        raise Violation(f"the {name} build lacks /api/debug/hang, which a Debug build must have")
    return present


def percent(part: int, whole: int) -> str:
    return f"{100 * part / whole:.1f}%"


def check(args: argparse.Namespace) -> list[str]:
    """The success lines; raises Violation at the first violation."""
    elf = args.elf
    require_file(elf, "ELF file")
    end = image_end(run_tool(args.readelf, "--program-headers", "--wide", str(elf)), elf)
    image_bytes = end - XIP_BASE
    if image_bytes > FLASH_BUDGET_BYTES:
        raise Violation(
            f"the flash image is {image_bytes} bytes, ending at {end:#x}, "
            f"over the 2 MiB budget of {FLASH_BUDGET_BYTES} bytes"
        )
    addresses, console_bytes, console_symbols = parse_symbols(run_tool(args.nm, "--print-size", str(elf)))
    if console_symbols == 0:
        raise Violation(f"no packed console symbol (picoloco_web_<n>) in {elf}")

    ram_bytes = static_ram_bytes(addresses, elf)
    if ram_bytes > RAM_BUDGET_BYTES:
        raise Violation(
            f"static RAM is {ram_bytes} bytes, over the 400 KiB budget of {RAM_BUDGET_BYTES} bytes"
        )

    entries = load_compile_commands(args.compile_commands)
    cpp_files = check_cpp_flags(entries, args.compile_commands)
    picoloco_objects = check_allocation(args.nm, args.objects, entries)

    try:
        image = elf.read_bytes()
    except OSError as error:
        raise Violation(f"cannot read {elf}: {error.strerror or error}") from error
    route = (
        f"present ({args.build_type})"
        if check_hang_route(image, args.build_type)
        else f"compiled out ({args.build_type or 'unnamed build type'})"
    )

    return [
        f"flash image {image_bytes} bytes, {percent(image_bytes, FLASH_BUDGET_BYTES)} of the "
        f"2 MiB budget ({FLASH_BUDGET_BYTES} bytes) and {percent(image_bytes, FLASH_BYTES)} of the "
        f"4 MB flash; the packed console is {console_bytes} bytes of it "
        f"({percent(console_bytes, image_bytes)})",
        f"static RAM {ram_bytes} bytes, {percent(ram_bytes, RAM_BUDGET_BYTES)} of the 400 KiB "
        f"budget ({RAM_BUDGET_BYTES} bytes); the runtime peak adds the stack and heap high-water "
        f"marks that GET /api/diag reports",
        f"{cpp_files} C++ files built with -fno-exceptions -fno-rtti, and {picoloco_objects} "
        f"PicoLoco objects that reference no allocator",
        f"hang route /api/debug/hang {route}",
    ]


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("--elf", type=Path, required=True, help="the linked firmware, picoloco.elf")
    parser.add_argument("--readelf", required=True, help="the toolchain's readelf")
    parser.add_argument("--nm", required=True, help="the toolchain's nm")
    parser.add_argument(
        "--compile-commands", type=Path, required=True, help="the build's compile_commands.json"
    )
    parser.add_argument(
        "--build-type", required=True, help="the CMake build type, e.g. Release or Debug"
    )
    parser.add_argument(
        "--objects",
        nargs="*",
        default=[],
        metavar="OBJECT",
        help=(
            "every object linked into the firmware; those under .dir/src/ are PicoLoco's, and must "
            "include every object that compile_commands.json builds there"
        ),
    )
    args = parser.parse_args(argv)
    try:
        lines = check(args)
    except Violation as violation:
        print(f"check_firmware: {violation}", file=sys.stderr)
        return 1
    for line in lines:
        print(f"check_firmware: {line}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
