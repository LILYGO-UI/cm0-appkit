#!/usr/bin/env python3
"""Generate target Debian dependencies without executing target binaries.

Use Debian's own symbols/shlibs rules through dpkg-shlibdeps. Cross builds get
an isolated, relocated copy of the target package database, never the host's.
The CPack hook calls this after installing every file of a package component.
"""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile


ARCHITECTURES = {
    "arm64": (183, "aarch64-linux-gnu"),
    "riscv64": (243, "riscv64-linux-gnu"),
    "amd64": (62, "x86_64-linux-gnu"),
}


class DependencyError(RuntimeError):
    pass


def run(command: list[str], **kwargs) -> subprocess.CompletedProcess:
    result = subprocess.run(command, text=True, capture_output=True, **kwargs)
    if result.returncode:
        raise DependencyError(f"{' '.join(command)}\n{result.stderr.strip() or result.stdout.strip()}")
    return result


def inspect_elf(path: Path, architecture: str, objdump: str) -> dict | None:
    with path.open("rb") as source:
        header = source.read(64)
    if header[:4] != b"\x7fELF":
        return None
    if len(header) < 64 or header[4:6] != b"\x02\x01":
        raise DependencyError(f"Expected a 64-bit little-endian {architecture} ELF: {path}")
    elf_type, machine = struct.unpack_from("<HH", header, 16)
    if machine != ARCHITECTURES[architecture][0]:
        raise DependencyError(f"Wrong ELF architecture in {path}: machine {machine}, expected {architecture}")
    if elf_type not in (2, 3):
        return None
    dump = run([objdump, "-p", str(path)]).stdout
    needed = re.findall(r"^\s+NEEDED\s+(\S+)", dump, re.MULTILINE)
    soname = re.findall(r"^\s+SONAME\s+(\S+)", dump, re.MULTILINE)
    return {
        "needed": needed,
        "soname": soname[0] if soname else None,
        "symbol_versions": sorted(set(re.findall(r"\b(?:GLIBC|GLIBCXX|CXXABI|GCC)_[\d.]+", dump))),
    }


def scan_package(root: Path, architecture: str, objdump: str) -> dict[Path, dict]:
    binaries = {}
    for path in sorted(root.rglob("*")):
        if path.is_symlink() or not path.is_file() or "DEBIAN" in path.relative_to(root).parts:
            continue
        details = inspect_elf(path, architecture, objdump)
        if details is not None:
            binaries[path] = details
    return binaries


def library_directories(sysroot: Path, architecture: str) -> list[Path]:
    triplet = ARCHITECTURES[architecture][1]
    relative = [f"usr/lib/{triplet}", f"lib/{triplet}", "usr/lib", "lib", "usr/lib64", "lib64"]
    paths = []
    for name in relative:
        path = sysroot / name
        if path.is_dir() and path.resolve() not in paths:
            resolved = path.resolve()
            if not resolved.is_relative_to(sysroot):
                raise DependencyError(f"Library directory escapes the target sysroot: {path}")
            paths.append(resolved)
    return paths


def resolve_libraries(root: Path, sysroot: Path, architecture: str,
                      objdump: str, binaries: dict[Path, dict]) -> tuple[dict, list[Path]]:
    """Reject missing/wrong-architecture target libraries before host fallback.

    Private bundled libraries are also analyzed as ELF inputs. Their presence
    satisfies a same-package dependency but does not hide their external needs.
    """
    private = {}
    for path, details in binaries.items():
        if details["soname"]:
            private.setdefault(details["soname"], []).append(path)
    directories = library_directories(sysroot, architecture)
    resolved = {}
    for soname in sorted({name for elf in binaries.values() for name in elf["needed"]}):
        if "/" in soname:
            raise DependencyError(f"Non-relocatable DT_NEEDED entry: {soname}")
        candidates = private.get(soname, [])
        if len(candidates) > 1:
            raise DependencyError(f"Ambiguous bundled library {soname}: {candidates}")
        if candidates:
            resolved[soname] = {"path": str(candidates[0]), "bundled": True}
            continue
        candidate = next((directory / soname for directory in directories
                          if (directory / soname).is_file()), None)
        if candidate is None:
            raise DependencyError(f"Missing target library {soname} in {sysroot}; install its matching Debian package in the sysroot")
        if not candidate.resolve().is_relative_to(sysroot):
            raise DependencyError(f"Library symlink escapes the target sysroot: {candidate}")
        details = inspect_elf(candidate, architecture, objdump)
        if details is None:
            raise DependencyError(f"Target library is not an ELF shared object: {candidate}")
        resolved[soname] = {"path": str(candidate), "bundled": False}
    return resolved, directories


def relocate_database(sysroot: Path, destination: Path, architecture: str) -> Path:
    source = sysroot / "var/lib/dpkg"
    info = source / "info"
    if not (source / "status").is_file() or not info.is_dir() or not any(info.glob("*.list")):
        raise DependencyError(
            f"Target Debian package metadata is missing in {source}. "
            "For riscv64 rerun tools/prepare-riscv64-sysroot.py with the updated SDK; "
            "for CM0 rebuild/export the BSP sysroot including var/lib/dpkg/info. "
            "A package manifest alone cannot determine symbol-version dependencies.")
    if sysroot == Path("/"):
        return source
    destination.mkdir()
    target_info = destination / "info"
    target_info.mkdir()
    shutil.copyfile(source / "status", destination / "status")
    (destination / "arch").write_text(architecture + "\n")
    (target_info / "format").write_text("1\n")
    for path in sorted(info.iterdir()):
        if path.suffix in (".symbols", ".shlibs"):
            shutil.copyfile(path, target_info / path.name)
        elif path.suffix == ".list":
            entries = set()
            for entry in path.read_text().splitlines():
                if not entry:
                    continue
                relative = Path(entry.lstrip("/"))
                if ".." in relative.parts:
                    raise DependencyError(f"Invalid package file path in {path}: {entry}")
                target = sysroot / relative
                if target.exists():
                    canonical = target.resolve()
                    if canonical.is_relative_to(sysroot):
                        entries.update((str(target), str(canonical)))
            (target_info / path.name).write_text("\n".join(sorted(entries)) + "\n")
    return destination


def validate_library_metadata(admin: Path, libraries: dict, architecture: str) -> None:
    # A partly populated database must fail as well as a missing database.
    # In particular, dpkg may treat an unowned library as a private library.
    for soname, library in libraries.items():
        if library["bundled"]:
            continue
        path = Path(library["path"])
        result = subprocess.run(
            ["dpkg-query", f"--admindir={admin}", "--search", "--", str(path.resolve())],
            text=True, capture_output=True, env=dict(os.environ, LC_ALL="C"))
        owners = set()
        for line in result.stdout.splitlines():
            owner, separator, _ = line.partition(": ")
            if separator and re.fullmatch(r"[a-z0-9+.,: -]+", owner):
                owners.update(owner.split(", "))
        if result.returncode or not owners:
            raise DependencyError(f"No target Debian package owns {soname} ({path}); the sysroot package file lists are incomplete")
        metadata = []
        for owner in sorted(owners):
            for stem in {owner, owner.split(":")[0], owner.split(":")[0] + ":" + architecture}:
                for suffix in ("symbols", "shlibs"):
                    candidate = admin / "info" / f"{stem}.{suffix}"
                    if candidate.is_file():
                        metadata.append(candidate)
        if not metadata:
            raise DependencyError(f"Missing target symbols/shlibs metadata for {soname}, owned by {', '.join(sorted(owners))}")
        library["packages"] = sorted(owners)


def objdump_adapter(command: list[str]) -> int:
    """Supply GNU file flags that LLVM omits but dpkg uses to identify DSOs."""
    result = subprocess.run(command, text=True, capture_output=True)
    output = result.stdout
    if not result.returncode and "-f" in command and not re.search(r"^architecture:.*flags", output, re.MULTILINE):
        with Path(command[-1]).open("rb") as source:
            header = source.read(64)
        if header[:6] == b"\x7fELF\x02\x01":
            elf_type, machine = struct.unpack_from("<HH", header, 16)
            flags = "DYNAMIC" if elf_type == 3 else "EXEC_P" if elf_type == 2 else "HAS_SYMS"
            output = re.sub(r"(^.*:\s*file format \S+\s*$)",
                            lambda match: match[1] + f"\narchitecture: {machine}, flags 0x00000000:\n{flags}\n",
                            output, count=1, flags=re.MULTILINE)
    sys.stdout.write(output)
    sys.stderr.write(result.stderr)
    return result.returncode


def merge_dependencies(manual: str, automatic: str) -> str:
    """Keep explicit runtime/tool/alternative dependencies and stronger bounds."""
    relations = []
    simple = {}
    pattern = re.compile(r"^([a-z0-9][a-z0-9+.-]*(?::[a-z0-9-]+)?)(?:\s*\(>=\s*([^()]+)\))?$")
    for relation in (manual + "," + automatic).split(","):
        relation = relation.strip()
        if not relation:
            continue
        match = pattern.fullmatch(relation)
        if not match:
            if relation not in relations:
                relations.append(relation)
            continue
        name, version = match.groups()
        if name not in simple:
            simple[name] = len(relations), version
            relations.append(relation)
        else:
            index, previous = simple[name]
            if version and (not previous or subprocess.run(
                    ["dpkg", "--compare-versions", version, "gt", previous],
                    check=False).returncode == 0):
                relations[index] = f"{name} (>= {version})"
                simple[name] = index, version
    return ", ".join(relations)


def generate(args: argparse.Namespace) -> dict:
    root, sysroot = args.root.resolve(), args.sysroot.resolve()
    if not root.is_dir() or not sysroot.is_dir():
        raise DependencyError("Package staging directory and target sysroot must exist")
    if not re.fullmatch(r"[a-z0-9][a-z0-9+.-]+", args.package):
        raise DependencyError(f"Invalid Debian package name: {args.package}")
    binaries = scan_package(root, args.architecture, args.objdump)
    dynamic = [path for path, elf in binaries.items() if elf["needed"]]
    report = {
        "package": args.package, "architecture": args.architecture,
        "sysroot": str(sysroot), "binaries": {
            str(path.relative_to(root)): details for path, details in binaries.items()},
        "automatic_depends": "", "depends": args.depends,
    }
    if not dynamic:
        return report
    libraries, directories = resolve_libraries(root, sysroot, args.architecture, args.objdump, binaries)
    report["libraries"] = libraries
    with tempfile.TemporaryDirectory(prefix="lilygo-dependencies-") as temporary:
        work = Path(temporary)
        admin = relocate_database(sysroot, work / "dpkg", args.architecture)
        validate_library_metadata(admin, libraries, args.architecture)
        # dpkg-shlibdeps discovers the component boundary from DEBIAN/. Use a
        # shadow tree so neither the package payload nor target sysroot changes.
        shadow = work / "package"
        shadow.mkdir()
        (shadow / "DEBIAN").mkdir()
        for entry in root.iterdir():
            if entry.name != "DEBIAN":
                (shadow / entry.name).symlink_to(entry, target_is_directory=entry.is_dir())
        debian = work / "debian"
        debian.mkdir()
        (debian / "control").write_text(
            f"Source: {args.package}\nSection: misc\nPriority: optional\n"
            "Maintainer: LILYGO UI <packages@example.invalid>\n\n"
            f"Package: {args.package}\nArchitecture: {args.architecture}\n"
            "Description: Temporary dependency analysis metadata\n")
        tool_dir = work / "bin"
        tool_dir.mkdir()
        triplet = ARCHITECTURES[args.architecture][1]
        adapter = tool_dir / "objdump"
        adapter.write_text("#!/bin/sh\nexec " + " ".join(shlex.quote(value) for value in
                           (sys.executable, str(Path(__file__).resolve()), "--objdump-adapter", args.objdump)) + ' "$@"\n')
        adapter.chmod(0o755)
        (tool_dir / f"{triplet}-objdump").symlink_to(adapter)
        environment = dict(os.environ, LC_ALL="C", DEB_HOST_ARCH=args.architecture,
                           DEB_BUILD_ARCH=args.architecture, DPKG_ADMINDIR=str(admin))
        environment.pop("DPKG_ROOT", None)
        environment.pop("LD_LIBRARY_PATH", None)
        environment["PATH"] = str(tool_dir) + os.pathsep + os.environ.get("PATH", "")
        private_dirs = sorted({Path("/") / path.relative_to(root).parent for path, elf in binaries.items()
                               if elf["soname"]})
        command = [args.dpkg_shlibdeps, f"--admindir={admin}", "--warnings=1",
                   "-O", "-tdeb", f"-x{args.package}", f"-S{shadow}", f"-S{sysroot}"]
        # -S supplies the root; -l must name paths *inside* that root. Absolute
        # host paths here cause dpkg to fall back to the host filesystem.
        command += [f"-l{directory}" for directory in private_dirs +
                    [Path("/") / directory.relative_to(sysroot) for directory in directories]]
        command += [f"-e{shadow / path.relative_to(root)}" for path in dynamic]
        result = run(command, cwd=work, env=environment)
        # dpkg normally warns about unresolved strong symbols. A release package
        # must not silently accept an incomplete sysroot or symbols database.
        if re.search(r"found in none of the libraries|unresolvable reference|cannot find library|no dependency information", result.stderr):
            raise DependencyError(result.stderr.strip())
        automatic = next((line.partition("=")[2] for line in result.stdout.splitlines()
                          if line.startswith("shlibs:Depends=")), None)
        if automatic is None and all(library["bundled"] for library in libraries.values()):
            automatic = ""
        if automatic is None:
            raise DependencyError(f"dpkg-shlibdeps produced no dependency result: {result.stdout}\n{result.stderr}")
        report["automatic_depends"] = automatic
        report["depends"] = merge_dependencies(args.depends, automatic)
        if result.stderr.strip():
            report["diagnostics"] = result.stderr.strip()
    return report


def main() -> int:
    if sys.argv[1:2] == ["--objdump-adapter"]:
        return objdump_adapter(sys.argv[2:])
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--sysroot", type=Path, required=True)
    parser.add_argument("--architecture", choices=ARCHITECTURES, required=True)
    parser.add_argument("--package", required=True)
    parser.add_argument("--depends", default="")
    parser.add_argument("--objdump", required=True)
    parser.add_argument("--dpkg-shlibdeps", required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        args.output.unlink(missing_ok=True)
        # Keep the adapter's PATH shim from recursively resolving a bare
        # "objdump" back to itself, and report absent host tools explicitly.
        for attribute in ("objdump", "dpkg_shlibdeps"):
            executable = shutil.which(getattr(args, attribute))
            if not executable:
                raise DependencyError(f"Missing host tool: {getattr(args, attribute)}")
            setattr(args, attribute, str(Path(executable).resolve()))
        report = generate(args)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(report, indent=2) + "\n")
        print(report["depends"])
    except (DependencyError, OSError, subprocess.SubprocessError) as error:
        print(f"Debian dependency analysis failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
