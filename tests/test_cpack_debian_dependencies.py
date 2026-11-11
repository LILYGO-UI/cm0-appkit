#!/usr/bin/env python3
"""Exercise the SDK's dependency hook through real CPack-generated packages.

The analyzer stub isolates CPack's staging, component and metadata behavior;
the ELF/dependency resolver has its own tests.
"""

from __future__ import annotations

import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


SDK = Path(__file__).resolve().parents[1]
MODULE = SDK / "cmake/LilyGoUIDebianDependencies.cmake"
ANALYZER = '''import argparse, json
from pathlib import Path
import sys
p = argparse.ArgumentParser()
for name in ("root", "sysroot", "architecture", "package", "depends", "objdump", "dpkg-shlibdeps", "output"):
    p.add_argument("--" + name, required=True)
a = p.parse_args()
if "fail" in a.package:
    sys.exit("fixture: unresolved target library")
root = Path(a.root)
if not any(p.is_file() for p in root.rglob("payload")):
    sys.exit("fixture: analyzer ran before install staging")
Path(a.output).write_text(json.dumps(vars(a)))
print(", ".join(filter(None, (a.depends, "libc6 (>= 2.38)"))))
'''


def cmake_quote(value: Path | str) -> str:
    return '"' + str(value).replace("\\", "/").replace('"', '\\"').replace("$", "\\$") + '"'


@unittest.skipUnless(all(shutil.which(tool) for tool in ("cmake", "cpack", "dpkg-deb")),
                     "requires CMake, CPack and dpkg-deb")
class CPackDependencyHookTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temporary = tempfile.TemporaryDirectory(prefix="lilygo-cpack-dependencies-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        (self.root / "payload").write_text("installed fixture\n")
        (self.root / "analyzer.py").write_text(ANALYZER)
        (self.root / "target sysroot").mkdir()

    def command(self, *args: str | Path, success: bool = True) -> subprocess.CompletedProcess[str]:
        result = subprocess.run(list(map(str, args)), text=True, capture_output=True)
        if success:
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        else:
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        return result

    def configure(self, body: str, *, native: bool = False, missing_tool: bool = False,
                  generator: str = "DEB", system: str = "Linux") -> None:
        settings = [
            "cmake_minimum_required(VERSION 3.21)",
            "project(CPackDependencyFixture LANGUAGES NONE)",
            f"include({cmake_quote(MODULE)})",
            f"set(CMAKE_SYSTEM_NAME {system})",
            "set(CMAKE_CROSSCOMPILING FALSE)",
            "set(LILYGO_UI_TARGET_OS debian)",
            f"set(LILYGO_UI_DEBIAN_PYTHON {cmake_quote(sys.executable)})",
            f"set(LILYGO_UI_DPKG_SHLIBDEPS {cmake_quote('/missing/lilygo-dpkg-shlibdeps' if missing_tool else sys.executable)})",
            f"set(LILYGO_UI_DEBIAN_OBJDUMP {cmake_quote(sys.executable)})",
            f"set(CPACK_GENERATOR {generator})",
            "set(CPACK_PACKAGE_NAME lilygo-dependency-fixture)",
            "set(CPACK_PACKAGE_VERSION 1.0.0)",
            "set(CPACK_PACKAGE_CONTACT fixture)",
            "set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE riscv64)",
        ]
        if not native:
            settings.append(f"set(CMAKE_SYSROOT {cmake_quote(self.root / 'target sysroot')})")
        settings.extend([
            body,
            "lilygo_ui_enable_debian_dependencies()",
            # Public registration is idempotent even when a recipe uses a helper.
            "lilygo_ui_enable_debian_dependencies()",
            f"set(CPACK_LILYGO_DEPENDENCY_SCRIPT {cmake_quote(self.root / 'analyzer.py')})",
            "include(CPack)",
        ])
        (self.root / "CMakeLists.txt").write_text("\n".join(settings) + "\n")
        self.command("cmake", "-S", self.root, "-B", self.root / "build")

    def package(self, *, success: bool = True) -> subprocess.CompletedProcess[str]:
        return self.command("cpack", "--config", self.root / "build/CPackConfig.cmake",
                            "-B", self.root / "dist", success=success)

    def fields(self) -> dict[str, str]:
        result = {}
        for package in (self.root / "dist").glob("*.deb"):
            name = self.command("dpkg-deb", "-f", package, "Package").stdout.strip()
            result[name] = self.command("dpkg-deb", "-f", package, "Depends").stdout.strip()
        return result

    def test_components_receive_their_own_generated_dependencies(self) -> None:
        self.configure('''
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL app launcher fonts)
set(CPACK_DEBIAN_APP_PACKAGE_NAME lilygo-fixture-app)
set(CPACK_DEBIAN_APP_PACKAGE_DEPENDS "shared-fonts (>= 1)")
set(CPACK_DEBIAN_LAUNCHER_PACKAGE_ARCHITECTURE arm64)
set(CPACK_DEBIAN_LAUNCHER_PACKAGE_DEPENDS "login-service")
set(CPACK_DEBIAN_FONTS_PACKAGE_ARCHITECTURE all)
set(CPACK_DEBIAN_FONTS_PACKAGE_DEPENDS "fontconfig")
foreach(component IN ITEMS app launcher fonts)
    install(FILES payload DESTINATION share/${component} COMPONENT ${component})
endforeach()
''')
        result = self.package()
        self.assertEqual(result.stdout.count("Executing pre-build script:"), 1)
        self.assertEqual(self.fields(), {
            "lilygo-fixture-app": "shared-fonts (>= 1), libc6 (>= 2.38)",
            "lilygo-dependency-fixture-launcher": "login-service, libc6 (>= 2.38)",
            "lilygo-dependency-fixture-fonts": "fontconfig",
        })
        reports = self.root / "build/debian-dependencies"
        app = json.loads((reports / "app.json").read_text())
        launcher = json.loads((reports / "launcher.json").read_text())
        self.assertEqual(Path(app["root"]).name, "app")
        self.assertEqual(app["architecture"], "riscv64")
        self.assertEqual(app["sysroot"], str(self.root / "target sysroot"))
        self.assertEqual(Path(launcher["root"]).name, "launcher")
        self.assertEqual(launcher["architecture"], "arm64")
        self.assertFalse((reports / "fonts.json").exists())

    def test_native_noncomponent_package_uses_native_root(self) -> None:
        self.configure('''
install(FILES payload DESTINATION share/fixture)
set(CPACK_DEBIAN_PACKAGE_DEPENDS "shared-fonts")
''', native=True)
        self.package()
        self.assertEqual(self.fields(), {
            "lilygo-dependency-fixture": "shared-fonts, libc6 (>= 2.38)",
        })
        report = json.loads((self.root / "build/debian-dependencies/package.json").read_text())
        self.assertEqual(report["sysroot"], "/")

    def test_analyzer_failure_stops_package_creation(self) -> None:
        self.configure('''
install(FILES payload DESTINATION share/fixture)
set(CPACK_DEBIAN_PACKAGE_NAME lilygo-fail-fixture)
''')
        result = self.package(success=False)
        self.assertIn("unresolved target library", result.stdout + result.stderr)
        self.assertFalse(list((self.root / "dist").glob("*.deb")))

    def test_missing_tools_do_not_break_configure_but_stop_deb_packaging(self) -> None:
        self.configure("install(FILES payload DESTINATION share/fixture)", missing_tool=True)
        result = self.package(success=False)
        self.assertIn("Missing host dependency-analysis tool", result.stdout + result.stderr)
        self.assertFalse(list((self.root / "dist").glob("*.deb")))

    def test_other_generators_do_not_require_debian_tools(self) -> None:
        self.configure("install(FILES payload DESTINATION share/fixture)",
                       missing_tool=True, generator="TGZ", system="Darwin")
        self.package()
        self.assertEqual(len(list((self.root / "dist").glob("*.tar.gz"))), 1)
        self.assertFalse((self.root / "build/debian-dependencies").exists())


if __name__ == "__main__":
    unittest.main()
