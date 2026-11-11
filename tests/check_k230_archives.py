#!/usr/bin/env python3
"""Check real CPack K230 archives: one source SDK followed by applications."""
import argparse
from pathlib import PurePosixPath
import struct
import tarfile


def check(path, sdk):
    with tarfile.open(path) as archive:
        members = archive.getmembers()
        for member in members:
            name = PurePosixPath(member.name)
            if name.is_absolute() or ".." in name.parts:
                raise ValueError(f"unsafe archive path: {member.name}")
        files = {member.name.removeprefix("./"): member for member in members if member.isfile()}
        for name in files:
            if name.endswith(".a") or name.startswith("usr/include/lvgl/"):
                raise ValueError(f"upstream build/install artifact leaked into archive: {name}")
            if "liblvgl.so" in name or "libcm0_app" in name:
                raise ValueError(f"AppKit/LVGL must be statically linked: {name}")
        common_fonts = [name for name in files if name.endswith((
            "Inter[opsz,wght].ttf", "SourceHanSansSC-Normal.otf",
            "FontAwesome5-Solid+Brands+Regular.woff"))]
        if len(common_fonts) != (3 if sdk else 0):
            raise ValueError(f"shared font ownership violated: {common_fonts}")
        for license_name in ("NOTICE.md", "OFL-1.1.txt"):
            if not any(name.startswith("usr/share/doc/") and name.endswith("/" + license_name) for name in files):
                raise ValueError(f"font license missing: {license_name}")
        if sdk:
            for suffix in ("LilyGoUIConfig.cmake", "cmake/k230-toolchain.cmake",
                           "include/cm0/platform.h", "src/runtime.cpp",
                           "patches/lvgl-9.5.0-drm-staging.patch",
                           "patches/lvgl-9.5.0-drm-plane-rotation-reset.patch"):
                if not any(name.endswith("/" + suffix) for name in files):
                    raise ValueError(f"source SDK missing: {suffix}")
        else:
            executables = [name for name in files if name.startswith("usr/bin/lilygo-ui-")]
            if len(executables) != 1:
                raise ValueError(f"expected one primary application: {executables}")
            header = archive.extractfile(files[executables[0]]).read(20)
            if header[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<H", header, 18)[0] != 243:
                raise ValueError(f"not a little-endian RISC-V ELF64: {executables[0]}")
        if "usr/bin/lilygo-ui-launcher" in files:
            for required in ("etc/init.d/S99lilygo-ui-launcher",
                             "etc/init.d/S45lilygo-ui-network",
                             "usr/lib/lilygo-ui-launcher/k230-network.py"):
                if required not in files:
                    raise ValueError(f"K230 startup integration missing: {required}")
            if any("/systemd/" in name or "/pam.d/" in name for name in files):
                raise ValueError("Debian session files included in Buildroot launcher")
    print(f"PASS {path}: {len(files)} files, {len(common_fonts)} shared font faces")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk", help="lilygo-ui-appkit-dev source SDK tar.gz")
    parser.add_argument("applications", nargs="+", help="independent application tar.gz archives")
    args = parser.parse_args()
    check(args.sdk, True)
    for application in args.applications:
        check(application, False)
