"""Tests for tools/check_firmware.py (run by ctest as `check_firmware`)."""

from __future__ import annotations

import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
WORK_ROOT = Path(os.environ.get("PICOLOCO_TEST_WORK_DIR", REPO_ROOT / "build" / "check_firmware_test"))
SCRIPT = REPO_ROOT / "tools" / "check_firmware.py"

HEADER = "  Type           Offset   VirtAddr   PhysAddr   FileSiz MemSiz  Flg Align\n"
# The Release firmware's segments: the image ends at 0x10080c40, 527424 bytes.
SEGMENTS = (
    "ARM_EXIDX      0x07fca8 0x1007eca8 0x1007eca8 0x00008 0x00008 R   0x4",
    "LOAD           0x001000 0x10000000 0x10000000 0x7ecd0 0x7ecd0 R E 0x1000",
    "LOAD           0x080120 0x20000120 0x1007ecd0 0x01f5c 0x01f5c R E 0x1000",
    "LOAD           0x082c2c 0x10080c2c 0x10080c2c 0x00014 0x00014 R   0x1000",
    "LOAD           0x000080 0x20002080 0x10080c2c 0x00000 0x09770 RW  0x1000",
    "LOAD           0x001000 0x20000000 0x20000000 0x00000 0x00120 RW  0x1000",
)
# nm --print-size: a packed console of 0x53e + 0x358a = 15048 bytes, and a
# static RAM of 0xb7f0 = 47088 bytes with both scratch sections empty.
SYMBOLS = {
    "end": "2000b7f0 B end",
    "__scratch_x_start__": "20080000 ? __scratch_x_start__",
    "__scratch_x_end__": "20080000 ? __scratch_x_end__",
    "__scratch_y_start__": "20081000 ? __scratch_y_start__",
    "__scratch_y_end__": "20081000 ? __scratch_y_end__",
    "picoloco_web_0": "10047088 0000053e r picoloco_web_0",
    "picoloco_web_1": "10043afc 0000358a r picoloco_web_1",
    "picoloco_web_files": "1003ad88 00000198 R picoloco_web_files",
    "main": "10000234 00000044 T main",
}
CXX = "/toolchain/bin/arm-none-eabi-g++"
# Each object, as compile_commands.json names it: relative to the entry's
# directory, which setUp() makes the test's work directory.
COMPILE_COMMANDS = [
    {
        "directory": "/build",
        "command": f"{CXX} -DX=1 -fno-exceptions -fno-rtti -o CMakeFiles/picoloco.dir/src/app/main.cpp.o "
        "-c /repo/src/app/main.cpp",
        "file": "/repo/src/app/main.cpp",
        "output": "CMakeFiles/picoloco.dir/src/app/main.cpp.o",
    },
    {
        "directory": "/build",
        "arguments": [CXX, "-fexceptions", "-fno-exceptions", "-frtti", "-fno-rtti", "-c", "/repo/src/core/poller.cc"],
        "file": "/repo/src/core/poller.cc",
        "output": "CMakeFiles/picoloco_core.dir/src/core/poller.cc.o",
    },
    {
        "directory": "/build",
        "command": "/toolchain/bin/arm-none-eabi-gcc -c /repo/third_party/mongoose/mongoose.c",
        "file": "/repo/third_party/mongoose/mongoose.c",
        "output": "CMakeFiles/picoloco.dir/third_party/mongoose/mongoose.c.o",
    },
]
# As $<TARGET_OBJECTS> gives them, with a "./" after the target's directory.
MAIN_OBJECT = "CMakeFiles/picoloco.dir/./src/app/main.cpp.o"
CORE_OBJECT = "CMakeFiles/picoloco_core.dir/./src/core/poller.cc.o"
SDK_OBJECT = "CMakeFiles/picoloco.dir/./Users/me/.pico-sdk/sdk/2.3.1/src/rp2_common/pico_malloc/malloc.c.o"
MONGOOSE_OBJECT = "CMakeFiles/picoloco.dir/./third_party/mongoose/mongoose.c.o"
WEB_OBJECT = "CMakeFiles/picoloco.dir/./generated_web/picoloco_web_fs.c.o"
# nm -u of each object.
UNDEFINED = {
    MAIN_OBJECT: ("_ZdlPvj", "__cxa_guard_acquire", "__cxa_guard_release", "mg_mgr_poll"),
    CORE_OBJECT: ("_ZdlPvj", "memcpy"),
    SDK_OBJECT: ("_malloc_r", "_free_r"),
    MONGOOSE_OBJECT: ("malloc", "calloc", "free"),
    WEB_OBJECT: (),
}

# Stands in for readelf and nm: prints what the test stored next to the file,
# or, when the test stored a .fail file there instead, fails with its text.
FAKE_TOOL = f"""#!{sys.executable}
import os, sys
path = sys.argv[-1]
suffix = {{"readelf": ".readelf", "nm": ".nm-u" if "-u" in sys.argv else ".nm-size"}}[os.path.basename(sys.argv[0])]
if os.path.exists(path + suffix + ".fail"):
    sys.exit(open(path + suffix + ".fail").read())
if os.path.exists(path + suffix):
    sys.stdout.write(open(path + suffix).read())
"""


class CheckFirmwareTest(unittest.TestCase):
    def setUp(self) -> None:
        WORK_ROOT.mkdir(parents=True, exist_ok=True)
        self.work = Path(tempfile.mkdtemp(dir=WORK_ROOT))
        self.addCleanup(shutil.rmtree, self.work)
        for name in ("readelf", "nm"):
            tool = self.work / name
            tool.write_text(FAKE_TOOL)
            tool.chmod(tool.stat().st_mode | stat.S_IXUSR)
        self.elf = self.work / "picoloco.elf"
        self.compile_commands = self.work / "compile_commands.json"
        self.segments = list(SEGMENTS)
        self.symbols = dict(SYMBOLS)
        self.entries = [dict(entry, directory=str(self.work)) for entry in COMPILE_COMMANDS]
        self.undefined = dict(UNDEFINED)
        self.image = b"\x7fELF...GET /api/state..."

    def write_inputs(self) -> None:
        self.elf.write_bytes(self.image)
        (self.work / "picoloco.elf.readelf").write_text(
            HEADER + "".join(f"  {segment}\n" for segment in self.segments)
        )
        (self.work / "picoloco.elf.nm-size").write_text("".join(f"{line}\n" for line in self.symbols.values()))
        self.compile_commands.write_text(json.dumps(self.entries))
        for name, symbols in self.undefined.items():
            path = self.work / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"object")
            Path(f"{path}.nm-u").write_text("".join(f"         U {symbol}\n" for symbol in symbols))

    def run_script(self, build_type: str = "Release", objects: list[str] | None = None) -> tuple[int, str, str]:
        names = list(self.undefined) if objects is None else objects
        result = subprocess.run(
            [
                sys.executable,
                "-B",
                str(SCRIPT),
                "--elf",
                str(self.elf),
                "--readelf",
                str(self.work / "readelf"),
                "--nm",
                str(self.work / "nm"),
                "--compile-commands",
                str(self.compile_commands),
                f"--build-type={build_type}",
                "--objects",
                *(f"{self.work}/{name}" for name in names),
            ],
            capture_output=True,
            text=True,
            check=False,
        )
        return result.returncode, result.stdout, result.stderr

    def run_check(self, build_type: str = "Release", objects: list[str] | None = None) -> tuple[int, str, str]:
        self.write_inputs()
        return self.run_script(build_type, objects)

    def assert_violation(self, result: tuple[int, str, str], *parts: str) -> None:
        code, stdout, stderr = result
        self.assertEqual(code, 1, stdout + stderr)
        self.assertEqual(stdout, "")
        lines = stderr.splitlines()
        self.assertEqual(len(lines), 1, stderr)
        self.assertTrue(lines[0].startswith("check_firmware: "), stderr)
        for part in parts:
            self.assertIn(part, lines[0])

    def assert_passes(self, result: tuple[int, str, str]) -> list[str]:
        code, stdout, stderr = result
        self.assertEqual(code, 0, stdout + stderr)
        self.assertEqual(stderr, "")
        lines = stdout.splitlines()
        self.assertEqual(len(lines), 4, stdout)
        for line in lines:
            self.assertTrue(line.startswith("check_firmware: "), line)
        return lines

    # --- Success ---------------------------------------------------------------

    def test_a_release_build_within_its_budgets_prints_four_lines(self) -> None:
        flash, ram, objects, route = self.assert_passes(self.run_check())
        self.assertIn("flash image 527424 bytes, 25.1% of the 2 MiB budget (2097152 bytes)", flash)
        self.assertIn("12.6% of the 4 MB flash; the packed console is 15048 bytes of it (2.9%)", flash)
        self.assertIn("static RAM 47088 bytes, 11.5% of the 400 KiB budget (409600 bytes)", ram)
        self.assertIn("stack and heap high-water marks that GET /api/diag reports", ram)
        self.assertIn("2 C++ files built with -fno-exceptions -fno-rtti, and 2 PicoLoco objects", objects)
        self.assertEqual(route, "check_firmware: hang route /api/debug/hang compiled out (Release)")

    def test_a_debug_build_has_the_hang_route(self) -> None:
        self.image += b"\0/api/debug/hang\0"
        route = self.assert_passes(self.run_check("Debug"))[3]
        self.assertEqual(route, "check_firmware: hang route /api/debug/hang present (Debug)")

    # --- Flash -----------------------------------------------------------------

    def test_an_image_ending_at_2_mib_passes(self) -> None:
        self.segments = ["LOAD 0x001000 0x10000000 0x10000000 0x200000 0x200000 R E 0x1000"]
        flash = self.assert_passes(self.run_check())[0]
        self.assertIn("flash image 2097152 bytes, 100.0% of the 2 MiB budget", flash)

    def test_an_image_past_2_mib_fails(self) -> None:
        self.segments.append("LOAD 0x082c40 0x20003000 0x101fff00 0x00101 0x00101 RW  0x1000")
        self.assert_violation(
            self.run_check(),
            "the flash image is 2097153 bytes, ending at 0x10200001, over the 2 MiB budget of 2097152 bytes",
        )

    def test_only_flash_segments_with_file_bytes_count(self) -> None:
        self.segments += [
            "LOAD 0x000000 0x20003000 0x10300000 0x00000 0x01000 RW  0x1000",
            "LOAD 0x000000 0x20004000 0x20004000 0x40000 0x40000 RW  0x1000",
        ]
        self.assertIn("flash image 527424 bytes", self.assert_passes(self.run_check())[0])

    def test_an_image_without_a_flash_segment_fails(self) -> None:
        self.segments = ["LOAD 0x001000 0x20000000 0x20000000 0x01000 0x01000 RW  0x1000"]
        self.assert_violation(self.run_check(), "no LOAD segment of", "loads into flash")

    def test_an_image_without_the_packed_console_fails(self) -> None:
        del self.symbols["picoloco_web_0"], self.symbols["picoloco_web_1"]
        self.assert_violation(self.run_check(), "no packed console symbol (picoloco_web_<n>)")

    # --- Static RAM --------------------------------------------------------------

    def test_static_ram_at_400_kib_passes(self) -> None:
        # 405504 bytes to the end of .bss, and 4096 in SCRATCH_X.
        self.symbols["end"] = "20063000 B end"
        self.symbols["__scratch_x_start__"] = "20080000 ? __scratch_x_start__"
        self.symbols["__scratch_x_end__"] = "20081000 ? __scratch_x_end__"
        ram = self.assert_passes(self.run_check())[1]
        self.assertIn("static RAM 409600 bytes, 100.0% of the 400 KiB budget", ram)

    def test_static_ram_over_400_kib_fails(self) -> None:
        self.symbols["end"] = "20063000 B end"
        self.symbols["__scratch_y_start__"] = "20081000 ? __scratch_y_start__"
        self.symbols["__scratch_y_end__"] = "20082001 ? __scratch_y_end__"
        self.assert_violation(
            self.run_check(), "static RAM is 409601 bytes, over the 400 KiB budget of 409600 bytes"
        )

    def test_a_missing_static_symbol_fails(self) -> None:
        del self.symbols["__scratch_y_end__"]
        self.assert_violation(self.run_check(), "no __scratch_y_end__ symbol in")

    # --- C++ flags -----------------------------------------------------------------

    def test_a_cpp_file_without_fno_rtti_fails(self) -> None:
        self.entries[0]["command"] = f"{CXX} -fno-exceptions -c /repo/src/app/main.cpp"
        self.assert_violation(self.run_check(), "/repo/src/app/main.cpp is built without -fno-rtti")

    def test_a_cpp_file_ending_with_fexceptions_fails(self) -> None:
        self.entries[1]["arguments"] = [CXX, "-fno-exceptions", "-fno-rtti", "-fexceptions", "-c", "x.cc"]
        self.assert_violation(
            self.run_check(), "/repo/src/core/poller.cc is built with -fexceptions, not -fno-exceptions"
        )

    def test_a_cxx_file_with_frtti_last_fails(self) -> None:
        self.entries.append(
            {"directory": "/build", "command": f"{CXX} -fno-exceptions -fno-rtti -frtti -c x.cxx", "file": "/sdk/x.cxx"}
        )
        self.assert_violation(self.run_check(), "/sdk/x.cxx is built with -frtti, not -fno-rtti")

    def test_c_files_need_neither_flag(self) -> None:
        self.entries[2]["command"] = "/toolchain/bin/arm-none-eabi-gcc -fexceptions -c mongoose.c"
        self.assert_passes(self.run_check())

    def test_compile_commands_without_a_cpp_file_fail(self) -> None:
        self.entries = [self.entries[2]]
        self.assert_violation(self.run_check(), "no C++ file in")

    # --- Allocation ------------------------------------------------------------------

    def test_a_picoloco_object_calling_operator_new_fails(self) -> None:
        self.undefined[MAIN_OBJECT] += ("_Znwj",)
        self.assert_violation(self.run_check(), f"{os.path.normpath(MAIN_OBJECT)} references _Znwj, which can allocate")

    def test_a_picoloco_object_calling_malloc_fails(self) -> None:
        self.undefined[CORE_OBJECT] += ("malloc",)
        self.assert_violation(self.run_check(), f"{os.path.normpath(CORE_OBJECT)} references malloc, which can allocate")

    def test_array_and_aligned_new_and_strdup_fail_too(self) -> None:
        for symbol in ("_Znaj", "_ZnwjSt11align_val_t", "_ZnajRKSt9nothrow_t", "strdup", "_realloc_r"):
            with self.subTest(symbol=symbol):
                self.undefined[MAIN_OBJECT] = UNDEFINED[MAIN_OBJECT] + (symbol,)
                self.assert_violation(self.run_check(), f"references {symbol}, which can allocate")

    def test_heap_returning_helpers_and_free_fail_too(self) -> None:
        # Each means PicoLoco code owns heap memory: Mongoose's printf, JSON
        # string, file, file-system, I/O buffer and RPC helpers, a C function
        # that returns heap memory, the heap's own sbrk, and the frees.
        for symbol, does in (
            ("mg_mprintf", "can allocate"),
            ("mg_json_get_str", "can allocate"),
            ("mg_file_read", "can allocate"),
            ("mg_fs_open", "can allocate"),
            ("mg_iobuf_init", "can allocate"),
            ("mg_rpc_add", "can allocate"),
            ("asprintf", "can allocate"),
            ("reallocf", "can allocate"),
            ("_reallocf_r", "can allocate"),
            ("sbrk", "can allocate"),
            ("_sbrk_r", "can allocate"),
            ("free", "frees heap memory"),
            ("mg_fs_close", "frees heap memory"),
            ("mg_iobuf_free", "frees heap memory"),
            ("mg_rpc_del", "frees heap memory"),
        ):
            with self.subTest(symbol=symbol):
                self.undefined[CORE_OBJECT] = UNDEFINED[CORE_OBJECT] + (symbol,)
                self.assert_violation(
                    self.run_check(), f"{os.path.normpath(CORE_OBJECT)} references {symbol}, which {does}"
                )

    def test_allocation_outside_picoloco_code_and_delete_pass(self) -> None:
        # The SDK and Mongoose allocate; PicoLoco's objects only reference
        # operator delete, from virtual destructors, and the static-guard calls.
        lines = self.assert_passes(self.run_check())
        self.assertIn("2 PicoLoco objects that reference no allocator", lines[2])

    def test_no_picoloco_object_fails(self) -> None:
        self.assert_violation(
            self.run_check(objects=[SDK_OBJECT, MONGOOSE_OBJECT, WEB_OBJECT]),
            "no PicoLoco object (under .dir/src/) among 3 objects",
        )

    def test_an_object_built_from_src_but_not_among_the_objects_fails(self) -> None:
        # A dropped $<TARGET_OBJECTS:picoloco_core>.
        poller = self.work / "CMakeFiles" / "picoloco_core.dir" / "src" / "core" / "poller.cc.o"
        self.assert_violation(
            self.run_check(objects=[MAIN_OBJECT, SDK_OBJECT, MONGOOSE_OBJECT, WEB_OBJECT]),
            f"{poller}, built from /repo/src/core/poller.cc, is not among the --objects",
        )
        # A new library target whose objects are never passed.
        self.entries.append(
            {
                "directory": str(self.work),
                "command": f"{CXX} -fno-exceptions -fno-rtti -c /repo/src/adapters/extra.cpp",
                "file": "/repo/src/adapters/extra.cpp",
                "output": "CMakeFiles/picoloco_adapters.dir/src/adapters/extra.cpp.o",
            }
        )
        extra = self.work / "CMakeFiles" / "picoloco_adapters.dir" / "src" / "adapters" / "extra.cpp.o"
        self.assert_violation(
            self.run_check(), f"{extra}, built from /repo/src/adapters/extra.cpp, is not among the --objects"
        )

    def test_objects_built_outside_src_need_not_be_among_the_objects(self) -> None:
        # The SDK's and Mongoose's objects are compiled too, but aren't
        # PicoLoco's; and an absolute output from another directory still
        # names the object that was passed.
        sdk_source = "/Users/me/.pico-sdk/sdk/2.3.1/src/rp2_common/pico_malloc/malloc.c"
        self.entries.append(
            {
                "directory": str(self.work),
                "command": f"/toolchain/bin/arm-none-eabi-gcc -c {sdk_source}",
                "file": sdk_source,
                "output": f"CMakeFiles/picoloco.dir{sdk_source}.o",
            }
        )
        self.entries[0]["directory"] = "/elsewhere"
        self.entries[0]["output"] = f"{self.work}/CMakeFiles/picoloco.dir/src/app/main.cpp.o"
        objects = self.assert_passes(self.run_check(objects=[MAIN_OBJECT, CORE_OBJECT]))[2]
        self.assertIn("and 2 PicoLoco objects that reference no allocator", objects)

    # --- Hang route ------------------------------------------------------------------

    def test_a_release_build_with_the_hang_route_fails(self) -> None:
        self.image += b"/api/debug/hang"
        self.assert_violation(
            self.run_check("Release"), "the Release build contains /api/debug/hang, which only a Debug build may"
        )

    def test_a_debug_build_without_the_hang_route_fails(self) -> None:
        self.assert_violation(self.run_check("Debug"), "the Debug build lacks /api/debug/hang")

    # --- Inputs ------------------------------------------------------------------------

    def test_a_missing_elf_fails(self) -> None:
        self.write_inputs()
        self.elf.unlink()
        self.assert_violation(self.run_script(), f"the ELF file {self.elf} is missing")

    def test_a_missing_compile_commands_file_fails(self) -> None:
        self.write_inputs()
        self.compile_commands.unlink()
        self.assert_violation(self.run_script(), f"the compile commands file {self.compile_commands} is missing")

    def test_a_missing_object_fails(self) -> None:
        missing = "CMakeFiles/picoloco.dir/./src/app/gone.cpp.o"
        self.assert_violation(
            self.run_check(objects=[MAIN_OBJECT, missing]), f"the object {self.work / os.path.normpath(missing)} is missing"
        )

    def test_a_missing_tool_fails(self) -> None:
        (self.work / "nm").unlink()
        self.assert_violation(self.run_check(), f"cannot run {self.work / 'nm'}")

    def test_a_failing_tool_fails(self) -> None:
        # nm starts but can't read an object: its empty output must not pass
        # the allocation check.
        self.write_inputs()
        Path(f"{self.work / CORE_OBJECT}.nm-u.fail").write_text("nm: file format not recognized")
        self.assert_violation(self.run_script(), f"{self.work / 'nm'} -u ", "failed: nm: file format not recognized")


if __name__ == "__main__":
    unittest.main()
