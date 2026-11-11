#!/usr/bin/env python3
"""Prepare a Debian trixie/riscv64 development sysroot without executing target code.

The default package set covers AppKit and every application in this workspace.
Use --packages NAME ... to add libraries to an existing managed sysroot. Debian
Depends/Pre-Depends are resolved recursively; maintainer scripts are never run.
"""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import fcntl
import functools
import hashlib
import io
import json
import lzma
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
import tarfile
import tempfile


MIRROR = "https://deb.debian.org/debian"
DEFAULT_PACKAGES = (
    "libc6-dev", "linux-libc-dev", "libgcc-14-dev", "libstdc++-14-dev",
    "libdrm-dev", "libfreetype-dev", "libpng-dev", "zlib1g-dev",
    "libbrotli-dev", "libbz2-dev", "libasound2-dev", "libjson-c-dev",
    "libjpeg62-turbo-dev", "libcurl4-openssl-dev", "libssl-dev", "libopus-dev",
    "libpam0g-dev", "libglib2.0-dev", "libsqlite3-dev",
)
MANIFEST_FIELDS = ("Package", "Version", "Architecture", "Filename", "SHA256")


def metadata_ready(root: Path, manifest: list[dict[str, str]]) -> bool:
    """Old data-only sysroots need a one-time metadata repair from cached debs."""
    database = root / "var/lib/dpkg"
    try:
        metadata = json.loads((database / "sysroot-metadata.json").read_text())
        return (metadata["packages"] == manifest and
                all((database / path).is_file() for path in metadata["files"]))
    except (OSError, ValueError, KeyError, TypeError):
        return False


def write_debian_metadata(archives: list[Path], root: Path,
                          manifest: list[dict[str, str]]) -> None:
    """Retain relocatable dpkg metadata without installing or executing packages."""
    database = root / "var/lib/dpkg"
    info = database / "info"
    info.mkdir(parents=True, exist_ok=True)
    status = []
    for archive, package in zip(archives, manifest, strict=True):
        control_tar = subprocess.check_output(["dpkg-deb", "--ctrl-tarfile", str(archive)])
        with tarfile.open(fileobj=io.BytesIO(control_tar)) as stream:
            controls = {entry.name.removeprefix("./"): stream.extractfile(entry).read()
                        for entry in stream if entry.isfile() and
                        entry.name.removeprefix("./") in ("control", "symbols", "shlibs")}
        control = controls["control"].decode()
        fields = dict(line.split(": ", 1) for line in control.splitlines()
                      if ": " in line and not line.startswith((" ", "\t")))
        if any(fields.get(key) != package[key] for key in ("Package", "Version", "Architecture")):
            raise ValueError(f"Control metadata does not match package index: {archive}")
        package_id = fields["Package"]
        if fields.get("Multi-Arch") == "same":
            package_id += ":" + fields["Architecture"]
        status.append(control.rstrip() + "\nStatus: install ok installed\n")
        for name in ("symbols", "shlibs"):
            if name in controls:
                (info / f"{package_id}.{name}").write_bytes(controls[name])
        # The .list paths describe the target filesystem, not this host's cache.
        # Packaging can relocate them in its temporary dpkg database.
        paths = []
        with subprocess.Popen(["dpkg-deb", "--fsys-tarfile", str(archive)],
                              stdout=subprocess.PIPE) as process:
            with tarfile.open(fileobj=process.stdout, mode="r|") as stream:
                for entry in stream:
                    path = PurePosixPath(entry.name)
                    if path.is_absolute() or ".." in path.parts:
                        raise ValueError(f"Unsafe package path in {archive}: {entry.name}")
                    paths.append("/" + (path.as_posix() if path.parts else "."))
            process.stdout.read()
            if process.wait() != 0:
                raise ValueError(f"Cannot list package files: {archive}")
        (info / f"{package_id}.list").write_text("\n".join(paths) + "\n")
    (database / "status").write_text("\n".join(status))
    (database / "arch").write_text("riscv64\n")
    # dpkg otherwise interprets info/ as the pre-multiarch database format.
    (info / "format").write_text("1\n")
    files = ["status", "arch"] + sorted(path.relative_to(database).as_posix()
                                       for path in info.iterdir() if path.is_file())
    (database / "sysroot-metadata.json").write_text(json.dumps(
        {"packages": manifest, "files": files}, indent=2) + "\n")


def download(url: str, destination: Path) -> None:
    partial = destination.with_suffix(destination.suffix + ".partial")
    try:
        subprocess.run(
            ["curl", "--fail", "--location", "--silent", "--show-error",
             "--retry", "3", "--connect-timeout", "30", "--max-time", "600",
             "--output", str(partial), url], check=True)
        partial.replace(destination)
    finally:
        partial.unlink(missing_ok=True)


def checksum(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def parse_index(text: str) -> dict[str, dict[str, str]]:
    records = {}
    for paragraph in text.strip().split("\n\n"):
        fields = {}
        previous = None
        for line in paragraph.splitlines():
            if line.startswith((" ", "\t")) and previous:
                fields[previous] += " " + line.strip()
            elif ": " in line:
                previous, value = line.split(": ", 1)
                fields[previous] = value
        if fields.get("Architecture") in ("riscv64", "all") and "Package" in fields:
            records[fields["Package"]] = fields
    return records


def parse_relation(value: str) -> tuple[str, str | None, str | None]:
    # Binary package metadata has already applied architecture/profile filters.
    match = re.fullmatch(
        r"\s*([a-z0-9][a-z0-9+.-]*)(?::(?:any|native|riscv64))?"
        r"\s*(?:\((<<|<=|=|>=|>>)\s*([^()]+)\))?\s*", value)
    if not match:
        raise ValueError(f"Unsupported Debian package relation: {value!r}")
    return match.group(1), match.group(2), match.group(3)


@functools.lru_cache(maxsize=None)
def version_satisfies(actual: str, operator: str | None, expected: str | None) -> bool:
    if not operator:
        return True
    return subprocess.run(
        ["dpkg", "--compare-versions", actual, operator, expected],
        check=False).returncode == 0


def resolve_packages(records: dict[str, dict[str, str]], requested: list[str]) -> list[str]:
    providers = {}
    for package, fields in records.items():
        for entry in filter(None, fields.get("Provides", "").split(",")):
            name, _, version = parse_relation(entry)
            providers.setdefault(name, []).append((package, version))
    selected = set()
    ordered = []

    def choose(group: str) -> str:
        alternatives = [parse_relation(value) for value in group.split("|")]
        candidates = []
        for name, operator, version in alternatives:
            if name in records and version_satisfies(records[name]["Version"], operator, version):
                candidates.append(name)
            for provider, provided_version in sorted(providers.get(name, [])):
                if not operator or (provided_version and version_satisfies(provided_version, operator, version)):
                    candidates.append(provider)
        if not candidates:
            raise ValueError(f"No Debian riscv64 package satisfies: {group}")
        return next((name for name in candidates if name in selected), candidates[0])

    def visit(name: str) -> None:
        if name in selected:
            return
        selected.add(name)  # Break dependency cycles before recursing.
        fields = records[name]
        for key in ("Pre-Depends", "Depends"):
            for group in filter(None, fields.get(key, "").split(",")):
                visit(choose(group))
        ordered.append(name)

    for requested_name in requested:
        visit(choose(requested_name))
    return ordered


def fetch_archive(package: dict[str, str], archives: Path, mirror: str) -> Path:
    archive = archives / Path(package["Filename"]).name
    if not archive.is_file() or checksum(archive) != package["SHA256"]:
        print(f"Downloading {package['Package']} {package['Version']}", flush=True)
        download(f"{mirror}/{package['Filename']}", archive)
    if checksum(archive) != package["SHA256"]:
        archive.unlink(missing_ok=True)
        raise ValueError(f"SHA-256 mismatch: {archive}")
    return archive


def make_symlinks_relative(root: Path) -> None:
    # An absolute target otherwise points to the host /usr or /lib during linking.
    for directory, dirs, files in os.walk(root):
        for name in dirs + files:
            path = Path(directory) / name
            if path.is_symlink():
                target = os.readlink(path)
                if target.startswith("/"):
                    path.unlink()
                    path.symlink_to(os.path.relpath(root / target.lstrip("/"), path.parent))


def merge_extension(source: Path, output: Path) -> None:
    """Publish added packages without replacing the sysroot used by active builds."""
    for directory, dirs, files in os.walk(source):
        relative = Path(directory).relative_to(source)
        destination = output / relative
        destination.mkdir(parents=True, exist_ok=True)
        for name in dirs + files:
            path = Path(directory) / name
            target = destination / name
            if path.is_symlink():
                link = os.readlink(path)
                if target.is_symlink() and os.readlink(target) == link:
                    continue
                temporary = target.with_name(target.name + ".sysroot-new")
                temporary.unlink(missing_ok=True)
                temporary.symlink_to(link)
                temporary.replace(target)
            elif path.is_file():
                temporary = target.with_name(target.name + ".sysroot-new")
                shutil.copy2(path, temporary)
                temporary.replace(target)


def prepare(args: argparse.Namespace) -> Path:
    output = args.output.expanduser().resolve()
    cache = output.parent
    cache.mkdir(parents=True, exist_ok=True)
    # The index and archives are shared even by different output roots under
    # this cache. Hold the lock before checking or reading any sysroot state so
    # a waiting invocation sees the previous invocation's complete manifest.
    # Closing this descriptor also releases the lock after errors or exits.
    with (cache / ".prepare.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        return _prepare_locked(args, output)


def _prepare_locked(args: argparse.Namespace, output: Path) -> Path:
    manifest_path = output / "sysroot-packages.json"
    if output.exists() and not manifest_path.is_file():
        raise ValueError(f"Refusing to overwrite an unmanaged directory: {output}")
    for tool in ("curl", "dpkg", "dpkg-deb"):
        if not shutil.which(tool):
            raise ValueError(f"Missing {tool}; on macOS install with: brew install dpkg")
    cache = output.parent
    index = cache / "Packages.xz"
    if args.refresh_index or not index.is_file():
        print("Reading Debian trixie/riscv64 package index", flush=True)
        download(f"{args.mirror}/dists/trixie/main/binary-riscv64/Packages.xz", index)
    records = parse_index(lzma.decompress(index.read_bytes()).decode())
    requested = list(DEFAULT_PACKAGES)
    requested.extend(name for group in args.packages for name in group)
    # Extension is cumulative, including when migrating the old list manifest.
    existing = json.loads(manifest_path.read_text()) if manifest_path.is_file() else []
    requested.extend(entry["Package"] for entry in existing)
    names = resolve_packages(records, list(dict.fromkeys(requested)))
    manifest = [{key: records[name][key] for key in MANIFEST_FIELDS} for name in names]
    if (sorted(existing, key=lambda entry: entry["Package"]) ==
            sorted(manifest, key=lambda entry: entry["Package"]) and metadata_ready(output, manifest)):
        print(f"Sysroot already prepared ({len(manifest)} packages): {output}")
        return output
    existing_by_name = {entry["Package"]: entry for entry in existing}
    extension = all(entry in manifest for entry in existing)
    extract_names = [name for name in names
                     if not extension or existing_by_name.get(name) !=
                     {key: records[name][key] for key in MANIFEST_FIELDS}]
    archives = cache / "archives"
    archives.mkdir(exist_ok=True)
    print(f"Preparing {len(extract_names)} packages ({len(names)} total)", flush=True)
    with ThreadPoolExecutor(max_workers=args.jobs) as executor:
        archive_paths = list(executor.map(lambda name: fetch_archive(records[name], archives, args.mirror), names))
    archive_by_name = dict(zip(names, archive_paths, strict=True))
    with tempfile.TemporaryDirectory(prefix="sysroot-", dir=cache) as temporary:
        staging = Path(temporary) / "root"
        staging.mkdir()
        (staging / "lib").symlink_to("usr/lib", target_is_directory=True)
        for name in extract_names:
            archive = archive_by_name[name]
            print(f"Extracting {name}", flush=True)
            subprocess.run(["dpkg-deb", "--extract", str(archive), str(staging)], check=True)
        make_symlinks_relative(staging)
        write_debian_metadata(archive_paths, staging, manifest)
        manifest_text = json.dumps(manifest, indent=2) + "\n"
        if output.exists() and extension:
            merge_extension(staging, output)
            pending_manifest = output / "sysroot-packages.json.new"
            pending_manifest.write_text(manifest_text)
            pending_manifest.replace(manifest_path)
            print(f"Sysroot extended ({len(manifest)} packages): {output}")
            return output
        (staging / "sysroot-packages.json").write_text(manifest_text)
        # Prepare completely before replacing an existing managed sysroot. Keep
        # the previous root until the new directory has been installed.
        previous = Path(temporary) / "previous"
        if output.exists():
            output.rename(previous)
        try:
            staging.rename(output)
        except OSError:
            if previous.exists():
                previous.rename(output)
            raise
    print(f"Sysroot ready ({len(manifest)} packages): {output}")
    return output


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path,
                        default=Path(__file__).resolve().parents[1] / ".cache/k230-debian/sysroot")
    parser.add_argument("--packages", nargs="+", action="append", default=[], metavar="NAME",
                        help="Additional Debian packages; repeat to extend the default set")
    parser.add_argument("--refresh-index", action="store_true", help="Refresh the cached Debian package index")
    parser.add_argument("--mirror", default=MIRROR, help="Debian archive mirror URL")
    parser.add_argument("--jobs", type=int, default=4, help="Parallel archive downloads (default: 4)")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    try:
        prepare(args)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"error: {error}\n")


if __name__ == "__main__":
    main()
