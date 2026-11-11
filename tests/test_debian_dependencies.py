#!/usr/bin/env python3
"""Exercise Debian dependency generation with real cross-compiled ELF fixtures.

No target program is executed and no package is installed. Requires LLVM with
the AArch64/RISC-V backends, lld, and the host dpkg tools.
"""

from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock


SCRIPT = Path(__file__).resolve().parents[1] / "cmake/debian_dependencies.py"
ENV = {**os.environ, "LC_ALL": "C"}
TRIPLES = {"riscv64": "riscv64-linux-gnu", "arm64": "aarch64-linux-gnu"}


def find_tool(name: str, *directories: str) -> str | None:
    for directory in directories:
        path = Path(directory) / name
        if path.is_file() and os.access(path, os.X_OK):
            return str(path)
    return shutil.which(name)


class Fixture:
    def __init__(self, root: Path, tools: dict[str, str], architecture: str = "riscv64"):
        self.root = root
        self.tools = tools
        self.architecture = architecture
        self.sysroot = root / "target sysroot"
        self.staging = root / "package staging"
        self.libdir = self.sysroot / "usr/lib" / TRIPLES[architecture]
        self.info = self.sysroot / "var/lib/dpkg/info"
        self.binary = self.staging / "usr/bin/fixture-tool"
        self.output = root / "dependencies.json"
        self.libdir.mkdir(parents=True)
        self.info.mkdir(parents=True)
        self.binary.parent.mkdir(parents=True)
        (self.info / "format").write_text("1\n")
        (self.info.parent / "arch").write_text(architecture + "\n")
        (self.info.parent / "status").write_text(
            "Package: libfixture1\nStatus: install ok installed\n"
            f"Architecture: {architecture}\nMulti-Arch: same\nVersion: 9.0-1\n"
            "Maintainer: Test <test@example.invalid>\nDescription: Test fixture\n\n")
        self.metadata_prefix = self.info / f"libfixture1:{architecture}"
        Path(str(self.metadata_prefix) + ".list").write_text(
            f"/usr/lib/{TRIPLES[architecture]}/libfixture.so.1\n"
            f"/usr/lib/{TRIPLES[architecture]}/libfixture.so\n")
        Path(str(self.metadata_prefix) + ".symbols").write_text(
            "libfixture.so.1 libfixture1 #MINVER#\n"
            " FIXTURE_1.0@FIXTURE_1.0 1.0\n"
            " fixture_api@FIXTURE_1.0 1.4\n")
        Path(str(self.metadata_prefix) + ".shlibs").write_text(
            "libfixture 1 libfixture1 (>= 3.1)\n")
        self.version_script = root / "fixture.map"
        self.version_script.write_text(
            "FIXTURE_1.0 { global: fixture_api; FIXTURE_1.0; local: *; };\n")
        # GNU ld emits an absolute symbol for each version node. lld does not,
        # so add it explicitly for dpkg's executable version-reference checks.
        self.compile(
            "library.c", "int fixture_api(void) { return 7; }\n",
            self.libdir / "libfixture.so.1", "-shared", "-fPIC",
            "-Wl,-soname,libfixture.so.1", "-Wl,--defsym,FIXTURE_1.0=0",
            f"-Wl,--version-script={self.version_script}")
        (self.libdir / "libfixture.so").symlink_to("libfixture.so.1")
        self.link_application()

    def compile(self, name: str, source: str, output: Path, *flags: str) -> None:
        path = self.root / name
        path.write_text(source)
        command = [self.tools["clang"], f"--target={TRIPLES[self.architecture]}",
                   f"-fuse-ld={self.tools['lld']}", "-nostdlib", "-ffreestanding",
                   "-fno-stack-protector", str(path), *flags, "-o", str(output)]
        result = subprocess.run(command, capture_output=True, text=True, env=ENV, timeout=30)
        if result.returncode:
            raise AssertionError(f"Fixture compilation failed: {command}\n{result.stdout}{result.stderr}")

    def link_application(self, private: bool = False, static: bool = False) -> None:
        if static:
            self.compile("static.c", "void _start(void) { for (;;) {} }\n", self.binary,
                         "-static", "-fno-pie", "-no-pie", "-Wl,-e,_start")
            return
        symbol = "private_api" if private else "fixture_api"
        libraries = [f"-L{self.libdir}", "-lfixture"]
        if private:
            private_dir = self.staging / "usr/lib/fixture-tool"
            private_dir.mkdir(parents=True)
            self.compile(
                "private.c", "extern int fixture_api(void);\n"
                "int private_api(void) { return fixture_api(); }\n",
                private_dir / "libprivate.so.1", "-shared", "-fPIC",
                "-Wl,-soname,libprivate.so.1", f"-L{self.libdir}", "-lfixture")
            (private_dir / "libprivate.so").symlink_to("libprivate.so.1")
            libraries = [f"-L{private_dir}", "-lprivate", f"-Wl,-rpath-link,{self.libdir}",
                         "-Wl,-rpath,$ORIGIN/../lib/fixture-tool"]
        self.compile("application.c", f"extern int {symbol}(void);\n"
                     f"void _start(void) {{ (void){symbol}(); for (;;) {{}} }}\n",
                     self.binary, "-fno-pie", "-no-pie", "-Wl,-e,_start", *libraries)

    def analyze(self, depends: str = "", architecture: str | None = None):
        return subprocess.run(
            [sys.executable, "-B", str(SCRIPT), "--root", str(self.staging),
             "--sysroot", str(self.sysroot), "--architecture", architecture or self.architecture,
             "--package", "fixture-tool", "--depends", depends,
             "--objdump", self.tools["objdump"], "--dpkg-shlibdeps", self.tools["shlibdeps"],
             "--output", str(self.output)],
            capture_output=True, text=True, env=ENV, timeout=40)


class DebianDependencyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        llvm_dirs = ("/opt/homebrew/opt/llvm/bin", "/usr/local/opt/llvm/bin")
        cls.tools = {
            "clang": find_tool("clang", *llvm_dirs),
            "lld": find_tool("ld.lld", "/opt/homebrew/opt/lld/bin", "/usr/local/opt/lld/bin"),
            "objdump": find_tool("llvm-objdump", *llvm_dirs),
            "shlibdeps": find_tool("dpkg-shlibdeps"),
        }
        if not all(cls.tools.values()) or not shutil.which("dpkg-query"):
            raise unittest.SkipTest("requires clang, lld, llvm-objdump, and dpkg development tools")
        # Apple clang and some distribution builds omit cross backends.
        targets = subprocess.run([cls.tools["clang"], "--print-targets"],
                                 capture_output=True, text=True, env=ENV, timeout=10)
        if targets.returncode or any(name not in targets.stdout for name in ("aarch64", "riscv64")):
            raise unittest.SkipTest("clang requires AArch64 and RISC-V target backends")

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="test-debian-dependencies-")
        self.addCleanup(self.temporary.cleanup)
        self.work = Path(self.temporary.name)
        self.fixture = Fixture(self.work / "riscv64", self.tools)

    def dependencies(self, fixture: Fixture, manual: str = "") -> set[str]:
        result = fixture.analyze(manual)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertTrue(fixture.output.is_file(), "dependency JSON report was not written")
        self.assertIsInstance(json.loads(fixture.output.read_text()), dict)
        return {item.strip() for item in result.stdout.strip().splitlines()[-1].split(",")}

    def assert_rejected(self, fixture: Fixture, **kwargs) -> None:
        result = fixture.analyze(**kwargs)
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertTrue(result.stderr.strip() or result.stdout.strip(), "failure needs a diagnostic")

    def test_symbol_minimum_and_manual_dependencies_on_both_architectures(self):
        for architecture in ("riscv64", "arm64"):
            with self.subTest(architecture=architecture):
                fixture = self.fixture if architecture == "riscv64" else Fixture(
                    self.work / architecture, self.tools, architecture)
                dependencies = self.dependencies(
                    fixture, "ca-certificates, helper-api (>= 2), liboptional1 | liboptional2")
                self.assertEqual(dependencies, {
                    "libfixture1 (>= 1.4)", "ca-certificates", "helper-api (>= 2)",
                    "liboptional1 | liboptional2"})

    def test_shlibs_fallback_without_symbols(self):
        Path(str(self.fixture.metadata_prefix) + ".symbols").unlink()
        self.assertEqual(self.dependencies(self.fixture), {"libfixture1 (>= 3.1)"})

    def test_bare_objdump_name_resolves_without_adapter_recursion(self):
        objdump = Path(self.fixture.tools["objdump"])
        self.fixture.tools = {**self.fixture.tools, "objdump": objdump.name}
        with mock.patch.dict(ENV, {"PATH": str(objdump.parent) + os.pathsep + ENV.get("PATH", "")}):
            self.assertEqual(self.dependencies(self.fixture), {"libfixture1 (>= 1.4)"})

    def test_manual_minimum_is_preserved_and_bare_dependency_is_merged(self):
        self.assertEqual(self.dependencies(self.fixture, "libfixture1"), {"libfixture1 (>= 1.4)"})
        # Debian epochs must be compared as versions, not as decimal numbers.
        self.assertEqual(self.dependencies(self.fixture, "libfixture1 (>= 1:1.0)"),
                         {"libfixture1 (>= 1:1.0)"})

    def test_missing_target_library_fails(self):
        (self.fixture.libdir / "libfixture.so.1").unlink()
        self.assert_rejected(self.fixture)

    def test_missing_dependency_metadata_fails(self):
        for suffix in (".symbols", ".shlibs"):
            Path(str(self.fixture.metadata_prefix) + suffix).unlink()
        self.assert_rejected(self.fixture)

    def test_missing_library_ownership_fails_with_other_metadata_present(self):
        # Keep a valid second package in the database: checking only whether
        # any .list exists must not hide the missing owner of a needed library.
        status = self.fixture.info.parent / "status"
        status.write_text(status.read_text() +
                          "Package: fixture-data\nStatus: install ok installed\n"
                          "Architecture: all\nVersion: 1.0\n"
                          "Maintainer: Test <test@example.invalid>\n"
                          "Description: Unrelated installed data\n\n")
        readme = self.fixture.sysroot / "usr/share/doc/fixture-data/README"
        readme.parent.mkdir(parents=True)
        readme.write_text("unrelated package\n")
        (self.fixture.info / "fixture-data.list").write_text(
            "/usr/share/doc/fixture-data/README\n")
        Path(str(self.fixture.metadata_prefix) + ".list").unlink()
        self.assert_rejected(self.fixture)

    def test_foreign_architecture_fails(self):
        self.assert_rejected(self.fixture, architecture="arm64")

    def test_private_library_is_not_a_package_dependency_but_its_runtime_is(self):
        self.fixture.link_application(private=True)
        self.assertEqual(self.dependencies(self.fixture), {"libfixture1 (>= 1.4)"})

    def test_bundled_library_takes_precedence_over_sysroot_with_same_soname(self):
        private_dir = self.fixture.staging / "usr/lib/fixture-tool"
        private_dir.mkdir(parents=True)
        shutil.copy2(self.fixture.libdir / "libfixture.so.1", private_dir / "libfixture.so.1")
        (private_dir / "libfixture.so").symlink_to("libfixture.so.1")
        self.fixture.compile(
            "bundled.c", "extern int fixture_api(void);\n"
            "void _start(void) { (void)fixture_api(); for (;;) {} }\n",
            self.fixture.binary, "-fno-pie", "-no-pie", "-Wl,-e,_start",
            f"-L{private_dir}", "-lfixture", "-Wl,-rpath,$ORIGIN/../lib/fixture-tool")
        # The bundled library has no external dependencies. The matching
        # sysroot SONAME and its Debian metadata must not create a dependency.
        self.assertEqual(self.dependencies(self.fixture, "ca-certificates"), {"ca-certificates"})
        report = json.loads(self.fixture.output.read_text())
        self.assertTrue(report["libraries"]["libfixture.so.1"]["bundled"])

    def test_static_executable_keeps_manual_dependencies(self):
        self.fixture.link_application(static=True)
        self.assertEqual(self.dependencies(self.fixture, "ca-certificates"), {"ca-certificates"})


if __name__ == "__main__":
    unittest.main()
