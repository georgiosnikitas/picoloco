"""Tests for tools/check_layering.py (run by ctest as `check_layering`)."""

from __future__ import annotations

import contextlib
import io
import json
import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
WORK_ROOT = Path(os.environ.get("PICOLOCO_TEST_WORK_DIR", REPO_ROOT / "build" / "check_layering_test"))

sys.path.insert(0, str(REPO_ROOT / "tools"))
import check_layering  # noqa: E402


class CheckLayeringTest(unittest.TestCase):
    def setUp(self) -> None:
        WORK_ROOT.mkdir(parents=True, exist_ok=True)
        self.root = Path(tempfile.mkdtemp(dir=WORK_ROOT))
        self.addCleanup(shutil.rmtree, self.root)
        self.write("src/core/ok.hpp", '#include <string_view>\n#include "core/other.hpp"\n')
        self.write("src/ports/port.hpp", '#include <cstddef>\n#include "core/ok.hpp"\n#include "ports/x.hpp"\n')

    def write(self, relative: str, text: str) -> Path:
        path = self.root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        return path

    def compile_commands(self, include_args: list[str], source: str = "src/core/ok.cpp") -> Path:
        self.write(source, "")
        entry = {
            "directory": str(self.root),
            "file": str(self.root / source),
            "command": " ".join(["c++", *include_args, "-c", source]),
        }
        return self.write("compile_commands.json", json.dumps([entry]))

    def run_check(self, *extra: str) -> tuple[int, str]:
        stderr = io.StringIO()
        with contextlib.redirect_stderr(stderr):
            code = check_layering.main(["--root", str(self.root), *extra])
        return code, stderr.getvalue()

    def assert_violation(self, fragment: str, *extra: str) -> None:
        code, stderr = self.run_check(*extra)
        self.assertEqual(code, 1)
        self.assertIn(fragment, stderr)

    def test_compliant_tree_passes(self) -> None:
        commands = self.compile_commands([f"-I{self.root / 'src'}"])
        self.assertEqual(self.run_check("--compile-commands", str(commands)), (0, ""))

    def test_core_rejects_mongoose(self) -> None:
        self.write("src/core/bad.cpp", '#include "mongoose.h"\n')
        self.assert_violation('src/core/bad.cpp:1: "mongoose.h" is outside the core layer')

    def test_core_rejects_pico_sdk_header(self) -> None:
        self.write("src/core/bad.hpp", "#include <pico/stdlib.h>\n")
        self.assert_violation("<pico/stdlib.h> is not a C++ standard header")

    def test_core_rejects_ports(self) -> None:
        self.write("src/core/bad.hpp", '#include "ports/x.hpp"\n')
        self.assert_violation('"ports/x.hpp" is outside the core layer')

    def test_ports_rejects_adapters(self) -> None:
        self.write("src/ports/bad.hpp", '#include "adapters/x.hpp"\n')
        self.assert_violation('"adapters/x.hpp" is outside the ports layer')

    def test_include_next_is_checked(self) -> None:
        self.write("src/core/bad.hpp", "#include_next <pico/stdlib.h>\n")
        self.assert_violation("<pico/stdlib.h> is not a C++ standard header")

    def test_other_source_suffixes_are_checked(self) -> None:
        self.write("src/core/bad.inl", '#include "mongoose.h"\n')
        self.assert_violation("src/core/bad.inl:1")

    def test_outside_include_path_is_rejected_in_both_forms(self) -> None:
        for args in (["-I/outside"], ["-I", "/outside"], ["-isystem", "/outside"]):
            with self.subTest(args=args):
                commands = self.compile_commands(args)
                self.assert_violation("include path /outside is outside src/", "--compile-commands", str(commands))

    def test_compile_commands_without_core_units_is_rejected(self) -> None:
        commands = self.compile_commands([], source="src/app/main.cpp")
        self.assert_violation("no src/core translation units found", "--compile-commands", str(commands))


if __name__ == "__main__":
    unittest.main()
