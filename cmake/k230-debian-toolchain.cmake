# Debian riscv64 userspace must be built against Debian's libraries and ABI.
# The vendor Buildroot output remains suitable only for its own root filesystem.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR riscv64)
set(LILYGO_UI_DEBIAN_SYSROOT "$ENV{LILYGO_UI_DEBIAN_SYSROOT}" CACHE PATH
    "Debian riscv64 sysroot containing the target development packages")
if(NOT LILYGO_UI_DEBIAN_SYSROOT)
    get_filename_component(_k230_default_sysroot
        "${CMAKE_CURRENT_LIST_DIR}/../.cache/k230-debian/sysroot" ABSOLUTE)
    set(LILYGO_UI_DEBIAN_SYSROOT "${_k230_default_sysroot}" CACHE PATH
        "Debian riscv64 sysroot containing the target development packages" FORCE)
endif()
get_filename_component(LILYGO_UI_DEBIAN_SYSROOT "${LILYGO_UI_DEBIAN_SYSROOT}" ABSOLUTE)
if(NOT IS_DIRECTORY "${LILYGO_UI_DEBIAN_SYSROOT}/usr/include" OR
   NOT IS_DIRECTORY "${LILYGO_UI_DEBIAN_SYSROOT}/usr/lib")
    message(FATAL_ERROR
        "Incomplete Debian development sysroot: ${LILYGO_UI_DEBIAN_SYSROOT}\n"
        "Prepare it with:\n"
        "  python3 ${CMAKE_CURRENT_LIST_DIR}/../tools/prepare-riscv64-sysroot.py\n"
        "Or set LILYGO_UI_DEBIAN_SYSROOT to an existing Debian riscv64 sysroot.")
endif()
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
    include("${CMAKE_CURRENT_LIST_DIR}/k230-macos-clang.cmake")
endif()
set(LILYGO_UI_DEBIAN_CROSS_PREFIX "$ENV{LILYGO_UI_DEBIAN_CROSS_PREFIX}" CACHE STRING
    "Debian riscv64 compiler prefix, optionally including its directory")
if(NOT LILYGO_UI_DEBIAN_CROSS_PREFIX)
    set(LILYGO_UI_DEBIAN_CROSS_PREFIX "riscv64-linux-gnu-" CACHE STRING
        "Debian riscv64 compiler prefix, optionally including its directory" FORCE)
endif()
find_program(CMAKE_C_COMPILER NAMES "${LILYGO_UI_DEBIAN_CROSS_PREFIX}gcc" REQUIRED)
find_program(CMAKE_CXX_COMPILER NAMES "${LILYGO_UI_DEBIAN_CROSS_PREFIX}g++" REQUIRED)
find_program(CMAKE_AR NAMES "${LILYGO_UI_DEBIAN_CROSS_PREFIX}ar" REQUIRED)
find_program(CMAKE_RANLIB NAMES "${LILYGO_UI_DEBIAN_CROSS_PREFIX}ranlib" REQUIRED)
find_program(CMAKE_STRIP NAMES "${LILYGO_UI_DEBIAN_CROSS_PREFIX}strip" REQUIRED)
set(CMAKE_SYSROOT "${LILYGO_UI_DEBIAN_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH "${CMAKE_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
# GNUInstallDirs expects this relative to CMAKE_INSTALL_PREFIX. A PATH cache
# entry would normalize an untyped command-line "lib" against the build cwd.
set(CMAKE_INSTALL_LIBDIR lib CACHE STRING "Target library and system integration directory")
set(LILYGO_UI_PLATFORM k230 CACHE STRING "LILYGO UI product profile")
set(LILYGO_UI_TARGET_OS debian CACHE STRING "Target Linux distribution integration")
if(NOT LILYGO_UI_TARGET_OS STREQUAL "debian")
    message(FATAL_ERROR "The Debian toolchain requires LILYGO_UI_TARGET_OS=debian")
endif()
set(CM0_SIMULATOR OFF CACHE BOOL "Build with the SDL host display")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES
    LILYGO_UI_DEBIAN_SYSROOT LILYGO_UI_DEBIAN_CROSS_PREFIX LILYGO_UI_TARGET_OS)
set(ENV{PKG_CONFIG_SYSROOT_DIR} "${CMAKE_SYSROOT}")
set(ENV{PKG_CONFIG_LIBDIR}
    "${CMAKE_SYSROOT}/usr/lib/riscv64-linux-gnu/pkgconfig:${CMAKE_SYSROOT}/usr/lib/pkgconfig:${CMAKE_SYSROOT}/usr/share/pkgconfig")
set(ENV{PKG_CONFIG_PATH} "")
