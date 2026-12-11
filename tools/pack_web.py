#!/usr/bin/env python3
"""Pack the console in web/ into the build-directory-only Mongoose packed FS (AD-9).

Every file under the web directory, except dot files and anything in a dot
directory, is gzipped at level 9 with a zero gzip mtime and stored as
"/web/<relative path>.gz" in `picoloco_web_files[]`, sorted by path and ended
by an entry whose path is NULL. Each entry's mtime is the first 31 bits of the
SHA-256 of its gzip bytes, so the "mtime.size" ETag Mongoose sends changes
whenever the content does. The same input always gives the same output.

When the web directory has an app.mjs, it is packed as one bundle of itself
and every module it imports, directly or not, so a page load fetches one
script instead of one per module; the bundled modules are not packed on
their own. Each imported module runs in its own function scope, in
dependency order, and app.mjs runs last at the top level with its exports
intact. Only these module forms are understood, each starting a line:
`import { a, b as c } from "./x.mjs";`, `import "./x.mjs";`,
`export { a, b as c } from "./x.mjs";`, `export { a, b as c };` and
`export const|function|async function|class name`. Specifiers must be
relative and name a .mjs file in the web directory.

A web directory without index.html, a module form the bundler does not
understand, an import cycle or a missing module is rejected: the script
prints the reason, exits 1 and writes nothing. With --bundle, it also writes
the bundled app.mjs alone to that path, for tests.
"""

from __future__ import annotations

import argparse
import gzip
import hashlib
import posixpath
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

import gen_config

_BYTES_PER_LINE = 16
_ROOT = "/web"
# Mongoose's MG_PATH_MAX on the Pico, which must hold "/web/<name>.gz" and its NUL.
_MAX_PATH = 128
_ENTRY = "app.mjs"

_IDENT = r"[A-Za-z_$][\w$]*"
_IMPORT_FROM_RE = re.compile(r'import\s*\{([^}]*)\}\s*from\s*"([^"]*)"\s*;', re.A)
_IMPORT_BARE_RE = re.compile(r'import\s*"([^"]*)"\s*;', re.A)
_EXPORT_FROM_RE = re.compile(r'export\s*\{([^}]*)\}\s*from\s*"([^"]*)"\s*;', re.A)
_EXPORT_LIST_RE = re.compile(r"export\s*\{([^}]*)\}\s*;", re.A)
_EXPORT_DECL_RE = re.compile(rf"export\s+((?:const|function|async\s+function|class)\s+)({_IDENT})", re.A)
_STATEMENT_RE = re.compile(r"^(?:import|export)\b", re.M)
_DYNAMIC_RE = re.compile(r"\bimport\s*(?:\(|\.\s*meta\b)")
_SPEC_RE = re.compile(rf"^({_IDENT})(?:\s+as\s+({_IDENT}))?$", re.A)


class PackError(Exception):
    """A web-directory problem."""


@dataclass
class _Module:
    name: str
    # The source between import and export forms, and each form as (kind,
    # module or declaration keyword, [(name, alias)]).
    chunks: list[str | tuple[str, str, list[tuple[str, str]]]] = field(default_factory=list)
    deps: list[str] = field(default_factory=list)


def _specs(text: str, where: str) -> list[tuple[str, str]]:
    """(name, local alias) of each comma-separated specifier in `text`."""
    specs = []
    for part in text.split(","):
        part = " ".join(part.split())
        if not part:
            continue
        match = _SPEC_RE.match(part)
        if match is None:
            raise PackError(f"{where}: unsupported specifier {part!r}")
        specs.append((match.group(1), match.group(2) or match.group(1)))
    return specs


def _resolve(importer: str, specifier: str, where: str, modules: dict[str, bytes]) -> str:
    if not specifier.startswith(("./", "../")):
        raise PackError(f"{where}: only relative imports are bundled, not {specifier!r}")
    resolved = posixpath.normpath(posixpath.join(posixpath.dirname(importer), specifier))
    if resolved.startswith("../") or not resolved.endswith(".mjs") or resolved not in modules:
        raise PackError(f"{where}: no module {specifier!r} in the web directory")
    return resolved


def _parse(name: str, source: str, modules: dict[str, bytes]) -> _Module:
    module = _Module(name)
    if _DYNAMIC_RE.search(source):
        raise PackError(f"{name}: dynamic import() and import.meta are not bundled")
    position = 0
    for statement in _STATEMENT_RE.finditer(source):
        start = statement.start()
        if start < position:
            continue
        line = source.count("\n", 0, start) + 1
        where = f"{name}:{line}"
        module.chunks.append(source[position:start])
        if match := _IMPORT_FROM_RE.match(source, start):
            dep = _resolve(name, match.group(2), where, modules)
            module.deps.append(dep)
            module.chunks.append(("import", dep, _specs(match.group(1), where)))
        elif match := _IMPORT_BARE_RE.match(source, start):
            module.deps.append(_resolve(name, match.group(1), where, modules))
        elif match := _EXPORT_FROM_RE.match(source, start):
            dep = _resolve(name, match.group(2), where, modules)
            module.deps.append(dep)
            module.chunks.append(("reexport", dep, _specs(match.group(1), where)))
        elif match := _EXPORT_LIST_RE.match(source, start):
            specs = _specs(match.group(1), where)
            module.chunks.append(("list", "", specs))
        elif match := _EXPORT_DECL_RE.match(source, start):
            module.chunks.append(("decl", match.group(1), [(match.group(2), match.group(2))]))
        else:
            text = source[start:].split("\n", 1)[0].strip()
            raise PackError(f"{where}: unsupported module syntax: {text!r}")
        position = match.end()
    module.chunks.append(source[position:])
    return module


def _order(modules: dict[str, bytes]) -> list[_Module]:
    """The entry and every module it imports, each after its imports."""
    parsed: dict[str, _Module] = {}
    ordered: list[_Module] = []
    visiting: list[str] = []

    def visit(name: str) -> None:
        if name in visiting:
            cycle = " -> ".join(visiting[visiting.index(name) :] + [name])
            raise PackError(f"import cycle: {cycle}")
        if name in parsed:
            return
        try:
            source = modules[name].decode("utf-8")
        except UnicodeDecodeError as error:
            raise PackError(f"{name}: not UTF-8") from error
        module = _parse(name, source, modules)
        visiting.append(name)
        for dep in module.deps:
            visit(dep)
        visiting.pop()
        parsed[name] = module
        ordered.append(module)

    visit(_ENTRY)
    return ordered


def _variables(ordered: list[_Module], sources: list[str]) -> dict[str, str]:
    """A unique `$name` for each module, which no source already uses."""
    variables: dict[str, str] = {}
    taken: set[str] = set()
    for module in ordered:
        stem = re.sub(r"\W", "_", module.name.removesuffix(".mjs"), flags=re.A)
        variable = f"${stem}"
        suffix = 2
        while variable in taken or any(re.search(re.escape(variable) + r"(?![\w$])", s) for s in sources):
            variable = f"${stem}_{suffix}"
            suffix += 1
        taken.add(variable)
        variables[module.name] = variable
    return variables


def _destructure(specs: list[tuple[str, str]], variable: str) -> str:
    names = ", ".join(local if name == local else f"{name}: {local}" for name, local in specs)
    return f"const {{ {names} }} = {variable};"


def _render_module(module: _Module, variables: dict[str, str], entry: bool) -> str:
    parts = []
    exports = []
    for chunk in module.chunks:
        if isinstance(chunk, str):
            parts.append(chunk)
            continue
        kind, target, specs = chunk
        if kind == "import":
            parts.append(_destructure(specs, variables[target]))
        elif kind == "reexport":
            if entry:
                parts.append(
                    "\n".join(f"export const {alias} = {variables[target]}.{name};" for name, alias in specs)
                )
            else:
                exports += [(alias, f"{variables[target]}.{name}") for name, alias in specs]
        elif kind == "list":
            if entry:
                names = ", ".join(name if name == alias else f"{name} as {alias}" for name, alias in specs)
                parts.append(f"export {{ {names} }};")
            else:
                exports += [(alias, name) for name, alias in specs]
        else:  # decl
            parts.append(("export " if entry else "") + target + specs[0][0])
            exports += [(name, name) for name, _ in specs]
    body = "".join(parts)
    if entry:
        return f"// --- {module.name}\n{body}"
    returned = ", ".join(name if name == value else f"{name}: {value}" for name, value in exports)
    return (
        f"// --- {module.name}\n"
        f"const {variables[module.name]} = (() => {{\n{body.rstrip()}\n\n"
        f"return {{ {returned} }};\n}})();\n"
    )


def _exports(module: _Module) -> set[str]:
    names = set()
    for chunk in module.chunks:
        if isinstance(chunk, tuple) and chunk[0] != "import":
            names.update(alias for _, alias in chunk[2])
    return names


def bundle(modules: dict[str, bytes]) -> tuple[bytes, list[str]]:
    """The bundled app.mjs and the names of the modules it holds.

    `modules` maps each .mjs file's relative path to its contents."""
    ordered = _order(modules)
    exported = {m.name: _exports(m) for m in ordered}
    for module in ordered:
        for chunk in module.chunks:
            if isinstance(chunk, tuple) and chunk[0] in ("import", "reexport"):
                for name, _ in chunk[2]:
                    if name not in exported[chunk[1]]:
                        raise PackError(f"{module.name}: {chunk[1]} does not export {name}")
    variables = _variables(ordered, [modules[m.name].decode("utf-8") for m in ordered])
    rendered = [_render_module(m, variables, m.name == _ENTRY) for m in ordered]
    text = (
        "// Generated by tools/pack_web.py from app.mjs and the modules it imports. DO NOT EDIT.\n"
        + "\n".join(rendered)
    )
    return text.encode("utf-8"), [m.name for m in ordered]


def bundled_files(files: list[tuple[str, bytes]]) -> list[tuple[str, bytes]]:
    """`files` with app.mjs bundled and the modules it holds left out."""
    modules = {name: data for name, data in files if name.endswith(".mjs")}
    if _ENTRY not in modules:
        return files
    data, names = bundle(modules)
    held = set(names) - {_ENTRY}
    return [(name, data if name == _ENTRY else contents) for name, contents in files if name not in held]


def web_files(web: Path) -> list[tuple[str, bytes]]:
    """(relative POSIX path, contents) of every file to pack, sorted by path."""
    if not web.is_dir():
        raise PackError(f"{web} is not a directory")
    files = []
    for path in web.rglob("*"):
        relative = path.relative_to(web)
        if any(part.startswith(".") for part in relative.parts) or not path.is_file():
            continue
        files.append((relative.as_posix(), path.read_bytes()))
    files.sort()
    if "index.html" not in {name for name, _ in files}:
        raise PackError(f"{web} has no index.html")
    return files


def pack(data: bytes) -> bytes:
    return gzip.compress(data, compresslevel=9, mtime=0)


def content_mtime(packed: bytes) -> int:
    """The first 31 bits of the SHA-256 of `packed`: a positive 32-bit time_t."""
    return int.from_bytes(hashlib.sha256(packed).digest()[:4], "big") >> 1


def render(files: list[tuple[str, bytes]]) -> str:
    lines = [
        "// Generated by tools/pack_web.py from web/. DO NOT EDIT.",
        '#include "mongoose.h"',
        "",
    ]
    entries = []
    for index, (name, data) in enumerate(files):
        packed = pack(data)
        array = f"picoloco_web_{index}"
        lines.append(f"// {name}")
        lines.append(f"static const unsigned char {array}[] = {{")
        for start in range(0, len(packed), _BYTES_PER_LINE):
            chunk = packed[start : start + _BYTES_PER_LINE]
            lines.append("    " + ", ".join(f"0x{byte:02x}" for byte in chunk) + ",")
        lines.append("};")
        lines.append("")
        entries.append(
            f'    {{"{_ROOT}/{name}.gz", {array}, sizeof({array}), {content_mtime(packed)}}},'
        )
    lines.append("const struct mg_mem_file picoloco_web_files[] = {")
    lines += entries
    lines.append("    {NULL, NULL, 0, 0},")
    lines.append("};")
    lines.append("")
    return "\n".join(lines)


def check_name(name: str) -> None:
    # Paths are C string literals and Mongoose URL paths: keep them plain.
    if not all(c.isascii() and (c.isalnum() or c in "._-/") for c in name):
        raise PackError(f"{name!r}: file names may hold only ASCII letters, digits and . _ - /")
    if len(f"{_ROOT}/{name}.gz") >= _MAX_PATH:
        raise PackError(f"{name!r}: the path is too long for Mongoose")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--web", required=True, type=Path, help="console source directory (web/)")
    parser.add_argument("--output", type=Path, help="generated C file path")
    parser.add_argument("--bundle", type=Path, help="also write the bundled app.mjs to this path")
    args = parser.parse_args(argv)
    if args.output is None and args.bundle is None:
        parser.error("give --output, --bundle or both")

    try:
        files = bundled_files(web_files(args.web))
        for name, _ in files:
            check_name(name)
    except PackError as error:
        print(f"pack_web: {error}", file=sys.stderr)
        return 1
    except OSError as error:
        print(f"pack_web: cannot read {args.web}: {error.strerror or type(error).__name__}", file=sys.stderr)
        return 1

    bundled = dict(files).get(_ENTRY)
    if args.bundle is not None and bundled is None:
        print(f"pack_web: {args.web} has no {_ENTRY} to bundle", file=sys.stderr)
        return 1
    target = None
    try:
        if args.output is not None:
            target = args.output
            gen_config.write_if_changed(args.output, render(files))
        if args.bundle is not None:
            target = args.bundle
            args.bundle.parent.mkdir(parents=True, exist_ok=True)
            args.bundle.write_bytes(bundled)
    except OSError as error:
        print(f"pack_web: cannot write {target}: {error.strerror or type(error).__name__}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
