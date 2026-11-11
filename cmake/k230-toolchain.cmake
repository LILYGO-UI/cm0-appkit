# Use the staging sysroot and compiler produced by the *same* K230 Buildroot
# image. A bare Xuantie compiler sysroot lacks FreeType/DRM/ALSA development
# files and is not an application SDK.
set(LILYGO_UI_K230_SDK "$ENV{LILYGO_UI_K230_SDK}" CACHE PATH
    "K230 Buildroot output directory (containing host and staging)")
if(NOT LILYGO_UI_K230_SDK)
    message(FATAL_ERROR
        "Set LILYGO_UI_K230_SDK to the built K230 SDK output directory, e.g. "
        "k230_linux_sdk/output/k230_canmv_t_display_rm69a10_defconfig")
endif()
get_filename_component(LILYGO_UI_K230_SDK "${LILYGO_UI_K230_SDK}" ABSOLUTE)
set(_lilygo_k230_toolchain
    "${LILYGO_UI_K230_SDK}/host/share/buildroot/toolchainfile.cmake")
if(NOT EXISTS "${_lilygo_k230_toolchain}")
    message(FATAL_ERROR "K230 Buildroot toolchain not found: ${_lilygo_k230_toolchain}")
endif()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES LILYGO_UI_K230_SDK)
include("${_lilygo_k230_toolchain}")
if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "riscv")
    message(FATAL_ERROR "The selected K230 SDK must target RISC-V, got ${CMAKE_SYSTEM_PROCESSOR}")
endif()
set(LILYGO_UI_PLATFORM k230 CACHE STRING "LILYGO UI product profile")
set(LILYGO_UI_TARGET_OS buildroot CACHE STRING "Target Linux distribution integration")
if(NOT LILYGO_UI_TARGET_OS STREQUAL "buildroot")
    message(FATAL_ERROR "The Buildroot toolchain requires LILYGO_UI_TARGET_OS=buildroot; use k230-debian-toolchain.cmake for Debian")
endif()
set(CM0_SIMULATOR OFF CACHE BOOL "Build with the SDL host display")
# Buildroot's generated toolchain is authoritative for CPU, ABI and sysroot.
# Preserve the vendor C908 and vector compatibility flags from that SDK.
set(ENV{PKG_CONFIG_SYSROOT_DIR} "${CMAKE_SYSROOT}")
set(ENV{PKG_CONFIG_LIBDIR}
    "${CMAKE_SYSROOT}/usr/lib/pkgconfig:${CMAKE_SYSROOT}/usr/share/pkgconfig")
set(ENV{PKG_CONFIG_PATH} "")
