# Debian application dependencies

Applications enable the SDK's dependency analysis after defining their Debian
package metadata and before including CPack:

```cmake
find_package(LilyGoUI CONFIG REQUIRED)
# Define targets, install rules, and the package's other CPACK_* settings.
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL app)
set(CPACK_DEBIAN_APP_PACKAGE_DEPENDS
    "lilygo-ui-appkit-dev (>= 0.1.0)")
lilygo_ui_enable_debian_dependencies()
include(CPack)
```

Select an AppKit source revision containing this helper when updating an
application's pinned submodule. The helper also works from the installed source
SDK; its CMake hook and analyzer are included in the SDK's `cmake/` directory.
The SDK's two standalone application packaging macros enable it automatically.

During `cpack -G DEB`, the hook runs after all installation rules have populated
the package staging tree. It analyzes every installed ELF file, including
helper executables and bundled shared libraries, using the target development
sysroot and Debian dependency metadata. The generated minimum library versions
are combined with the application's explicit `Depends` entries. A missing
target library or unresolved dependency causes packaging to fail.

Keep explicit dependencies for shared fonts, external commands, services and
libraries loaded through `dlopen`: these are not necessarily represented by ELF
link dependencies. Dependencies introduced by bundled libraries are also
analyzed, without adding a dependency on the package itself.

Each component is checked separately. The current application recipes use
`app`, while Launcher uses `launcher`; component package-name and architecture
overrides are honored. Grouped components require
`CPACK_COMPONENTS_GROUPING=IGNORE`. Architecture-independent source/font
components are skipped. Non-Debian generators, including Buildroot TGZ
packages, do not run this hook.

## Host tools and sysroot

The build host needs Python 3, `dpkg-shlibdeps`, and an `objdump` that understands
the target ELF architecture. On Debian these come from `python3`, `dpkg-dev`
and the appropriate binutils package; on macOS use Python 3, Homebrew `dpkg`
and LLVM. Configuration and host-simulator builds remain usable without these
packaging tools; a DEB packaging attempt reports missing tools explicitly.

The default sysroot is the configured `CMAKE_SYSROOT`, falling back to
`LILYGO_UI_DEBIAN_SYSROOT` or `CM0_SDK_ROOT`. Native Linux builds without an
explicit sysroot use `/`. Cross builds require their target development
sysroot and matching Debian package metadata. Do not substitute host package
metadata when the target libraries differ.

Existing riscv64 caches can be repaired by rerunning
`python3 tools/prepare-riscv64-sysroot.py`: matching cached archives supply the
missing package metadata without executing package scripts. CM0 BSP archives
that only retained `var/lib/dpkg/status` need to be exported again with the
updated CM0 BSP Builder from their source image, including the matching
development packages. Select the new sysroot and its toolchain when configuring
applications. Do not copy metadata from a different image onto the old SDK.

Tool paths can be selected at CMake configuration time with:

```sh
cmake --preset k230-debian \
  -DLILYGO_UI_DEBIAN_PYTHON=/path/to/python3 \
  -DLILYGO_UI_DPKG_SHLIBDEPS=/path/to/dpkg-shlibdeps \
  -DLILYGO_UI_DEBIAN_OBJDUMP=/path/to/llvm-objdump
```

By default the helper prefers the toolchain's `CMAKE_OBJDUMP`, then LLVM or
target binutils. Target executables are inspected without running them.

`CPACK_DEBIAN_PACKAGE_SHLIBDEPS` remains off because CPack's built-in invocation
uses host package metadata and allows missing dependency information. The
SDK's strict pre-build hook supplies the final dependency fields instead.

## Inspect and verify

After packaging, inspect the package's actual dependency field:

```sh
dpkg-deb --field dist/lilygo-ui-calculator_0.1.2_riscv64.deb Depends
```

Per-component JSON diagnostics are written under the application's build
directory, for example `build/k230-debian/debian-dependencies/app.json` or
`build/k230-debian/debian-dependencies/launcher.json`. A non-component package
uses `package.json`.

The CPack hook integration tests exercise real package staging and verify the
generated `Depends` fields, component overrides, non-Debian generators and
failure handling:

```sh
python3 tests/test_cpack_debian_dependencies.py -v
```

Generated package dependencies let APT check the declared library requirements.
Keep target-board startup and application tests in the release process for
hardware drivers, runtime-loaded components and behavior beyond those fields.
