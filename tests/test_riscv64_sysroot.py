#!/usr/bin/env python3
"""Regression tests for the portable Debian sysroot preparer."""

import argparse
import fcntl
import hashlib
import importlib.util
import json
import lzma
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock


SCRIPT = Path(__file__).resolve().parents[1] / "tools/prepare-riscv64-sysroot.py"
SPEC = importlib.util.spec_from_file_location("prepare_sysroot", SCRIPT)
sysroot = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(sysroot)


class DependencyTests(unittest.TestCase):
    def test_index_filters_architectures_and_unfolds_dependencies(self):
        records = sysroot.parse_index(
            "Package: dev\nVersion: 1\nArchitecture: riscv64\nDepends: first,\n second:any\n\n"
            "Package: data\nVersion: 1\nArchitecture: all\n\n"
            "Package: host-only\nVersion: 1\nArchitecture: amd64\n")
        self.assertEqual(set(records), {"dev", "data"})
        self.assertEqual(records["dev"]["Depends"], "first, second:any")

    def test_dependency_cycles_alternatives_virtual_versions(self):
        records = {
            "dev": {"Version": "1", "Pre-Depends": "runtime (>= 2)",
                    "Depends": "missing | api (>= 3), data:any"},
            "runtime": {"Version": "2", "Depends": "dev"},
            "old": {"Version": "1", "Provides": "api (= 2)"},
            "provider": {"Version": "1", "Provides": "api (= 3)"},
            "data": {"Version": "1"},
        }
        self.assertEqual(sysroot.resolve_packages(records, ["dev"]),
                         ["runtime", "provider", "data", "dev"])
        with self.assertRaisesRegex(ValueError, "satisfies"):
            sysroot.resolve_packages(records, ["runtime (>= 3)"])

    def test_rejects_foreign_architecture_relations(self):
        with self.assertRaisesRegex(ValueError, "relation"):
            sysroot.parse_relation("libc6:amd64")
        self.assertEqual(sysroot.parse_relation("libc6:riscv64 (>= 2)"),
                         ("libc6", ">=", "2"))

    def test_bad_download_is_not_kept_or_extracted(self):
        with tempfile.TemporaryDirectory() as temporary:
            archives = Path(temporary)
            package = {"Package": "libtest", "Version": "1", "Filename": "pool/libtest.deb",
                       "SHA256": hashlib.sha256(b"expected").hexdigest()}
            with mock.patch.object(sysroot, "download", side_effect=lambda _, path: path.write_bytes(b"bad")):
                with self.assertRaisesRegex(ValueError, "SHA-256"):
                    sysroot.fetch_archive(package, archives, "https://example.invalid")
            self.assertFalse((archives / "libtest.deb").exists())


@unittest.skipUnless(shutil.which("dpkg-deb") and shutil.which("curl"), "requires dpkg-deb and curl")
class PreparationTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="test-k230-sysroot-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.mirror = self.root / "mirror"
        self.output = self.root / "cache/sysroot"
        self.records = {}
        self.args = argparse.Namespace(output=self.output, packages=[], refresh_index=True,
                                       mirror=self.mirror.as_uri(), jobs=2)
        patcher = mock.patch.object(sysroot, "DEFAULT_PACKAGES", ("base-dev",))
        patcher.start()
        self.addCleanup(patcher.stop)

    def package(self, name, version, files, dependencies=""):
        content = self.root / f"content-{name}-{version}"
        (content / "DEBIAN").mkdir(parents=True)
        control = (f"Package: {name}\nVersion: {version}\nArchitecture: riscv64\n"
                   "Maintainer: Test <test@example.invalid>\nDescription: Test fixture\n")
        if dependencies:
            control += f"Depends: {dependencies}\n"
        (content / "DEBIAN/control").write_text(control)
        for name_in_archive, data in files.items():
            path = content / name_in_archive
            path.parent.mkdir(parents=True, exist_ok=True)
            if isinstance(data, tuple):
                path.symlink_to(data[0])
            else:
                path.write_text(data)
        archive = self.mirror / f"pool/{name}_{version}_riscv64.deb"
        archive.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["dpkg-deb", "--root-owner-group", "--build", str(content), str(archive)],
                       check=True, stdout=subprocess.DEVNULL)
        record = {"Package": name, "Version": version, "Architecture": "riscv64",
                  "Filename": archive.relative_to(self.mirror).as_posix(),
                  "SHA256": sysroot.checksum(archive)}
        if dependencies:
            record["Depends"] = dependencies
        self.records[name] = record
        index = self.mirror / "dists/trixie/main/binary-riscv64/Packages.xz"
        index.parent.mkdir(parents=True, exist_ok=True)
        index.write_bytes(lzma.compress("\n\n".join(
            "\n".join(f"{key}: {value}" for key, value in fields.items())
            for fields in self.records.values()).encode()))

    def test_extension_is_cumulative_preserves_existing_files_and_is_idempotent(self):
        self.package("base-dev", "1", {"usr/include/base.h": "base"})
        sysroot.prepare(self.args)
        inode = (self.output / "usr/include/base.h").stat().st_ino
        self.package("libextra", "1", {"usr/lib/riscv64-linux-gnu/libextra.so.1": "extra"})
        self.package("extra-dev", "1", {
            "usr/include/extra.h": "header",
            "usr/lib/riscv64-linux-gnu/libextra.so": ("/usr/lib/riscv64-linux-gnu/libextra.so.1",),
        }, "libextra (= 1)")
        self.args.packages = [["extra-dev"]]
        sysroot.prepare(self.args)
        self.assertEqual((self.output / "usr/include/base.h").stat().st_ino, inode)
        self.assertEqual((self.output / "usr/lib/riscv64-linux-gnu/libextra.so").read_text(), "extra")
        self.assertFalse((self.output / "usr/lib/riscv64-linux-gnu/libextra.so").readlink().is_absolute())
        self.args.packages = []
        self.args.refresh_index = False
        with mock.patch.object(sysroot, "fetch_archive", side_effect=AssertionError("already prepared")):
            sysroot.prepare(self.args)
        names = {entry["Package"] for entry in json.loads((self.output / "sysroot-packages.json").read_text())}
        self.assertEqual(names, {"base-dev", "extra-dev", "libextra"})

    def test_version_refresh_replaces_obsolete_files(self):
        self.package("base-dev", "1", {"usr/include/old.h": "old"})
        sysroot.prepare(self.args)
        self.package("base-dev", "2", {"usr/include/new.h": "new"})
        sysroot.prepare(self.args)
        self.assertFalse((self.output / "usr/include/old.h").exists())
        self.assertEqual((self.output / "usr/include/new.h").read_text(), "new")

    def test_runtime_metadata_repairs_legacy_cache_without_changing_libraries(self):
        control = ("Package: libruntime\nVersion: 1\nArchitecture: riscv64\n"
                   "Multi-Arch: same\nMaintainer: Test <test@example.invalid>\n"
                   "Description: Test runtime\n")
        symbols = "libruntime.so.1 libruntime #MINVER#\n runtime@Base 1\n"
        self.package("libruntime", "1", {
            "usr/lib/riscv64-linux-gnu/libruntime.so.1": "runtime",
            "DEBIAN/control": control,
            "DEBIAN/symbols": symbols,
            "DEBIAN/shlibs": "libruntime 1 libruntime (>= 1)\n",
        })
        self.package("base-dev", "1", {"usr/include/base.h": "base"}, "libruntime (= 1)")
        sysroot.prepare(self.args)
        library = self.output / "usr/lib/riscv64-linux-gnu/libruntime.so.1"
        inode = library.stat().st_ino
        database = self.output / "var/lib/dpkg"
        self.assertEqual((database / "info/libruntime:riscv64.symbols").read_text(), symbols)
        owner = subprocess.check_output([
            "dpkg-query", "--admindir=" + str(database), "--search",
            "/usr/lib/riscv64-linux-gnu/libruntime.so.1"], text=True)
        self.assertIn("libruntime:riscv64:", owner)
        self.assertNotIn(str(self.output), (database / "info/libruntime:riscv64.list").read_text())
        shutil.rmtree(database)
        self.args.refresh_index = False
        with mock.patch.object(sysroot, "download", side_effect=AssertionError("must use cached archives")):
            sysroot.prepare(self.args)
        self.assertEqual(library.stat().st_ino, inode)
        self.assertEqual((database / "info/libruntime:riscv64.symbols").read_text(), symbols)
        status = (database / "status").read_text()
        self.assertIn("Package: base-dev\n", status)
        self.assertIn("Package: libruntime\n", status)

    def test_unmanaged_output_is_preserved(self):
        self.output.mkdir(parents=True)
        marker = self.output / "keep.txt"
        marker.write_text("keep")
        with self.assertRaisesRegex(ValueError, "unmanaged"):
            sysroot.prepare(self.args)
        self.assertEqual(marker.read_text(), "keep")

    def test_failed_upgrade_restores_previous_root(self):
        self.package("base-dev", "1", {"usr/include/old.h": "old"})
        sysroot.prepare(self.args)
        self.package("base-dev", "2", {"usr/include/new.h": "new"})
        rename = Path.rename

        def fail_install(path, target):
            if path.name == "root" and target == self.output.resolve():
                raise OSError("simulated publication failure")
            return rename(path, target)

        with mock.patch.object(Path, "rename", new=fail_install):
            with self.assertRaisesRegex(OSError, "publication failure"):
                sysroot.prepare(self.args)
        self.assertEqual((self.output / "usr/include/old.h").read_text(), "old")
        self.assertFalse((self.output / "usr/include/new.h").exists())
        manifest = json.loads((self.output / "sysroot-packages.json").read_text())
        self.assertEqual(manifest[0]["Version"], "1")

    def test_concurrent_processes_wait_and_preserve_both_extensions(self):
        self.package("base-dev", "1", {"usr/include/base.h": "base"})
        self.package("left-dev", "1", {"usr/include/left.h": "left"})
        self.package("right-dev", "1", {"usr/include/right.h": "right"})
        self.output.parent.mkdir(parents=True)
        worker = """
import argparse, importlib.util, sys
from pathlib import Path
spec = importlib.util.spec_from_file_location("prepare_sysroot", sys.argv[1])
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
module.DEFAULT_PACKAGES = ("base-dev",)
args = argparse.Namespace(output=Path(sys.argv[2]), mirror=sys.argv[3],
                          packages=[[sys.argv[4]]], refresh_index=True, jobs=2)
print("ready", flush=True)
module.prepare(args)
"""
        processes = []
        try:
            with (self.output.parent / ".prepare.lock").open("a") as lock:
                fcntl.flock(lock, fcntl.LOCK_EX)
                # A transient unmanaged output must not be inspected until the
                # lock is released, just like a root being replaced by a writer.
                self.output.mkdir()
                for package in ("left-dev", "right-dev"):
                    process = subprocess.Popen(
                        [sys.executable, "-B", "-c", worker, str(SCRIPT),
                         str(self.output), self.mirror.as_uri(), package],
                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                    processes.append(process)
                    self.assertEqual(process.stdout.readline().strip(), "ready")
                time.sleep(0.25)
                self.assertTrue(all(process.poll() is None for process in processes),
                                "A writer inspected sysroot state without acquiring the lock")
                self.assertFalse((self.output.parent / "Packages.xz").exists())
                self.assertFalse((self.output / "sysroot-packages.json").exists())
                self.output.rmdir()
            for process in processes:
                logs, _ = process.communicate(timeout=15)
                self.assertEqual(process.returncode, 0, logs)
        finally:
            for process in processes:
                if process.poll() is None:
                    process.kill()
                    process.wait(timeout=5)
                if process.stdout:
                    process.stdout.close()
        manifest = json.loads((self.output / "sysroot-packages.json").read_text())
        self.assertEqual({entry["Package"] for entry in manifest},
                         {"base-dev", "left-dev", "right-dev"})
        self.assertEqual((self.output / "usr/include/left.h").read_text(), "left")
        self.assertEqual((self.output / "usr/include/right.h").read_text(), "right")


if __name__ == "__main__":
    unittest.main()
