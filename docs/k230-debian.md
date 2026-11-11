# T-Display-K230 Debian userspace

`LILYGO_UI_PLATFORM=k230` selects the board's display and hardware defaults.
`LILYGO_UI_TARGET_OS=debian` selects Debian packages, systemd, and Launcher PAM
account management. This combination supports the same first-boot account
wizard as the CM0 Debian image. `LILYGO_UI_TARGET_OS=buildroot` retains the
stock K230 SysV integration, tar archives, and local Launcher session.

The existing `k230-cross` preset and toolchain remain Buildroot builds. Use
`k230-debian` for a Debian image. Buildroot binaries and development libraries
must not be mixed into Debian packages, even though both targets are riscv64.

## Compiler and sysroot

On Linux, use a Debian riscv64 cross compiler (`riscv64-linux-gnu-gcc` and
`riscv64-linux-gnu-g++`). On macOS the same toolchain automatically selects
Homebrew LLVM and LLD, which run natively and produce Linux riscv64 binaries:

```sh
brew install cmake ninja llvm lld pkg-config dpkg
python3 tools/prepare-riscv64-sysroot.py
```

The preparation script works on both hosts. It downloads Debian trixie/riscv64
development packages, verifies each archive's SHA-256, resolves `Depends` and
`Pre-Depends`, and extracts files without running target code or maintainer
scripts. Its default packages cover AppKit, all applications, and Launcher
(including DRM, FreeType, ALSA, JSON-C, JPEG, curl, SQLite, OpenSSL, Opus, PAM,
and GLib). The shared default sysroot is `.cache/k230-debian/sysroot` inside
the selected AppKit source SDK. All applications using that SDK share it.
Additional libraries can be installed cumulatively:

```sh
python3 tools/prepare-riscv64-sysroot.py --packages libexample-dev
```

The package index and archives are cached. Use `--refresh-index` to refresh
package versions, or `--output /path/to/sysroot` to prepare another location.
Existing directories without `sysroot-packages.json` are never overwritten.
Adding packages keeps the existing files available for ongoing builds; version
updates prepare a replacement sysroot completely before switching directories.
Do not refresh package versions while a build is using that sysroot.
The build host also needs `lpm` and CPack's Debian packaging tools.

```sh
# Optional when using a sysroot outside the default AppKit cache:
# export LILYGO_UI_DEBIAN_SYSROOT=/path/to/debian-riscv64-sysroot
cmake --preset k230-debian
cmake --build --preset k230-debian --parallel 4
cpack --config build/k230-debian/CPackConfig.cmake -G DEB -B dist/k230-debian
```

`LILYGO_UI_DEBIAN_CROSS_PREFIX` may override the compiler prefix, including an
absolute directory. The toolchain limits header, library, and pkg-config
discovery to the Debian sysroot. It uses `/usr/lib` for package integration
files so systemd services do not end up in an architecture-specific directory.

Build each application separately as a top-level CMake project, using its
pinned AppKit source SDK through `find_package(LilyGoUI CONFIG REQUIRED)`.
During coordinated SDK development, an explicit `-DLilyGoUI_DIR=/path/to/appkit`
selects that source SDK and its matching toolchain. Update the application's
pinned SDK revision before publishing a reproducible release.

Launcher sets `LAUNCHER_SYSTEM_SESSION=ON` in the `k230-debian` preset, installs
its first-boot helpers, systemd units, and PAM policy, and creates the account
through its setup wizard. Its Debian package does not require `raspi-config`
or a VC4 graphics package. K230 uses the software renderer and its board display
profile; this change does not replace the kernel, device tree, or bootloader.

The SDK package remains `lilygo-ui-appkit-dev_*_all.deb`, containing source,
shared font faces, and licenses. Application packages use the actual compiler
target architecture (`riscv64` here), with AppKit and LVGL statically linked.

Application recipes call `lilygo_ui_enable_debian_dependencies()` before
`include(CPack)`. Packaging then checks the staged ELF files against this Debian
sysroot and generates versioned system-library dependencies; missing dependency
information stops packaging. See [Debian application dependencies](debian-packaging.md)
for host tools, explicit runtime dependencies and the per-component JSON reports.

## Validate the resulting packages

```sh
python3 tests/test_debian_packages.py \
  --architecture riscv64 \
  --dev dist/k230-debian/lilygo-ui-appkit-dev_0.1.1_all.deb \
  --app /path/to/lilygo-ui-launcher_0.1.3_riscv64.deb \
  --app /path/to/lilygo-ui-calculator_0.1.2_riscv64.deb \
  --readelf riscv64-linux-gnu-readelf
```

This checks ELF architecture, static SDK linkage, shared font ownership and
licensing, and the Debian Launcher's startup and first-boot integration.
Package validation does not replace an SD-card boot, display/touch, account
creation, and application launch test on the target board.
