#!/usr/bin/env python3
"""Enforce hexagonal layering (AD-1, AD-13).

- src/core may include only C++ standard headers (<...>) and "core/...".
- src/ports may additionally include "ports/...".
- With --compile-commands, core translation units must not see any include
  path outside src/ (so no Mongoose or Pico SDK include paths).
"""

from __future__ import annotations

import argparse
import json
import re
import shlex
import sys
from pathlib import Path

STANDARD_HEADERS = frozenset(
    """
    algorithm any array atomic barrier bit bitset cassert cctype cerrno cfenv cfloat
    charconv chrono cinttypes climits clocale cmath codecvt compare complex concepts
    condition_variable coroutine csetjmp csignal cstdarg cstddef cstdint cstdio cstdlib
    cstring ctime cuchar cwchar cwctype deque exception execution expected filesystem
    flat_map flat_set format forward_list fstream functional future generator
    initializer_list iomanip ios iosfwd iostream istream iterator latch limits list
    locale map mdspan memory memory_resource mutex new numbers numeric optional ostream
    print queue random ranges ratio regex scoped_allocator semaphore set shared_mutex
    source_location span spanstream sstream stack stacktrace stdexcept stdfloat
    stop_token streambuf string string_view strstream syncstream system_error thread
    tuple type_traits typeindex typeinfo unordered_map unordered_set utility valarray
    variant vector version
    """.split()
)

LAYERS = {
    "core": ("core/",),
    "ports": ("core/", "ports/"),
}

SOURCE_SUFFIXES = {".hpp", ".cpp", ".h", ".cc", ".ipp", ".hh", ".hxx", ".cxx", ".inl", ".tpp", ".c"}
INCLUDE_RE = re.compile(r'^\s*#\s*include(?:_next)?\b\s*(.*)$')
TARGET_RE = re.compile(r'^(<([^>]+)>|"([^"]+)")')


def check_sources(root: Path) -> list[str]:
    errors: list[str] = []
    for layer, allowed_prefixes in LAYERS.items():
        layer_dir = root / "src" / layer
        if not layer_dir.is_dir():
            continue
        for path in sorted(layer_dir.rglob("*")):
            if path.suffix not in SOURCE_SUFFIXES or not path.is_file():
                continue
            relative = path.relative_to(root)
            text = path.read_text(encoding="utf-8")
            for number, line in enumerate(text.splitlines(), start=1):
                match = INCLUDE_RE.match(line)
                if not match:
                    continue
                target = TARGET_RE.match(match.group(1).strip())
                where = f"{relative}:{number}"
                if not target:
                    errors.append(f"{where}: unsupported include form")
                elif target.group(2) is not None:
                    if target.group(2) not in STANDARD_HEADERS:
                        errors.append(f"{where}: <{target.group(2)}> is not a C++ standard header")
                elif not target.group(3).startswith(allowed_prefixes):
                    errors.append(f'{where}: "{target.group(3)}" is outside the {layer} layer')
    return errors


def _include_paths(arguments: list[str], directory: Path) -> list[Path]:
    paths: list[Path] = []
    flags = ("-I", "-isystem", "-iquote", "-idirafter")
    index = 0
    while index < len(arguments):
        argument = arguments[index]
        for flag in flags:
            if argument == flag and index + 1 < len(arguments):
                paths.append(directory / arguments[index + 1])
                index += 1
                break
            if argument.startswith(flag) and len(argument) > len(flag):
                paths.append(directory / argument[len(flag):])
                break
        index += 1
    return paths


def check_compile_commands(root: Path, compile_commands: Path) -> list[str]:
    errors: list[str] = []
    src = (root / "src").resolve()
    core = src / "core"
    checked = 0
    for entry in json.loads(compile_commands.read_text(encoding="utf-8")):
        directory = Path(entry["directory"])
        source = (directory / entry["file"]).resolve()
        if not source.is_relative_to(core):
            continue
        checked += 1
        arguments = entry.get("arguments") or shlex.split(entry["command"])
        for include in _include_paths(arguments, directory):
            if not include.resolve().is_relative_to(src):
                errors.append(f"{source.relative_to(root)}: include path {include} is outside src/")
    if checked == 0:
        errors.append(f"{compile_commands}: no src/core translation units found")
    return errors


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parent.parent)
    parser.add_argument("--compile-commands", type=Path)
    args = parser.parse_args(argv)

    root = args.root.resolve()
    errors = check_sources(root)
    if args.compile_commands:
        errors += check_compile_commands(root, args.compile_commands)
    for error in errors:
        print(f"check_layering: {error}", file=sys.stderr)
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
