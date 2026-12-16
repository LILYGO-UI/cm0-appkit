include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/cmake/LilyGoUIDebianDependencies.cmake")

set(CM0_VENDOR_SLUG "lilygo")
set(CM0_APP_ID_PREFIX "cc.lilygo.cm0")
set(LILYGO_UI_VENDOR_SLUG "lilygo")
set(LILYGO_UI_APP_ID_PREFIX "cc.lilygo.ui")

set(LILYGO_UI_PLATFORM "cm0" CACHE STRING "LILYGO UI product profile: cm0 or k230")
set_property(CACHE LILYGO_UI_PLATFORM PROPERTY STRINGS cm0 k230)
if(NOT LILYGO_UI_PLATFORM MATCHES "^(cm0|k230)$")
    message(FATAL_ERROR "LILYGO_UI_PLATFORM must be cm0 or k230")
endif()
# A hardware profile does not determine its distribution or login stack. Keep
# stock K230 Buildroot builds compatible while allowing the same board on Debian.
if(LILYGO_UI_PLATFORM STREQUAL "k230")
    set(_lilygo_ui_target_os_default "buildroot")
else()
    set(_lilygo_ui_target_os_default "debian")
endif()
set(LILYGO_UI_TARGET_OS "${_lilygo_ui_target_os_default}" CACHE STRING
    "Target Linux distribution integration: debian or buildroot")
set_property(CACHE LILYGO_UI_TARGET_OS PROPERTY STRINGS debian buildroot)
if(NOT LILYGO_UI_TARGET_OS MATCHES "^(debian|buildroot)$")
    message(FATAL_ERROR "LILYGO_UI_TARGET_OS must be debian or buildroot")
endif()
# Derive a compiled application's Debian architecture from its compiler target,
# not the developer host or the historical default in application metadata.
set(LILYGO_UI_DEBIAN_ARCHITECTURE "")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
    set(LILYGO_UI_DEBIAN_ARCHITECTURE "arm64")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^riscv64")
    set(LILYGO_UI_DEBIAN_ARCHITECTURE "riscv64")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64)$")
    set(LILYGO_UI_DEBIAN_ARCHITECTURE "amd64")
endif()
set(LILYGO_UI_DISPLAY_BACKEND "drm" CACHE STRING
    "Linux display backend: drm (with fbdev fallback) or fbdev")
set_property(CACHE LILYGO_UI_DISPLAY_BACKEND PROPERTY STRINGS drm fbdev)
if(NOT LILYGO_UI_DISPLAY_BACKEND MATCHES "^(drm|fbdev)$")
    message(FATAL_ERROR "LILYGO_UI_DISPLAY_BACKEND must be drm or fbdev")
endif()
if(LILYGO_UI_PLATFORM STREQUAL "k230")
    set(_lilygo_ui_color_depth_default 16)
else()
    set(_lilygo_ui_color_depth_default 32)
endif()
set(LILYGO_UI_COLOR_DEPTH "${_lilygo_ui_color_depth_default}" CACHE STRING
    "LVGL color depth: 16 (RGB565) or 32 (XRGB8888)")
set_property(CACHE LILYGO_UI_COLOR_DEPTH PROPERTY STRINGS 16 32)
if(NOT LILYGO_UI_COLOR_DEPTH MATCHES "^(16|32)$")
    message(FATAL_ERROR "LILYGO_UI_COLOR_DEPTH must be 16 or 32")
endif()

if(CMAKE_CROSSCOMPILING)
    set(_cm0_simulator_default OFF)
else()
    set(_cm0_simulator_default ON)
endif()
option(CM0_SIMULATOR "Build with the SDL host display" ${_cm0_simulator_default})
set(LILYGO_UI_RENDERER "software" CACHE STRING
    "LVGL device renderer: software, opengles, or nanovg (experimental)")
set_property(CACHE LILYGO_UI_RENDERER PROPERTY STRINGS software opengles nanovg)
if(NOT LILYGO_UI_RENDERER MATCHES "^(software|opengles|nanovg)$")
    message(FATAL_ERROR "LILYGO_UI_RENDERER must be software, opengles, or nanovg")
endif()
set(_lilygo_ui_gpu OFF)
if(NOT LILYGO_UI_RENDERER STREQUAL "software")
    set(_lilygo_ui_gpu ON)
endif()
if(CM0_SIMULATOR AND _lilygo_ui_gpu)
    message(FATAL_ERROR
        "The ${LILYGO_UI_RENDERER} renderer requires a Linux DRM device build (CM0_SIMULATOR=OFF)")
endif()
if(_lilygo_ui_gpu AND NOT LILYGO_UI_DISPLAY_BACKEND STREQUAL "drm")
    message(FATAL_ERROR "The ${LILYGO_UI_RENDERER} renderer requires LILYGO_UI_DISPLAY_BACKEND=drm")
endif()
if(_lilygo_ui_gpu AND NOT LILYGO_UI_COLOR_DEPTH STREQUAL "32")
    message(FATAL_ERROR "The ${LILYGO_UI_RENDERER} renderer requires LILYGO_UI_COLOR_DEPTH=32")
endif()
if(LILYGO_UI_PLATFORM STREQUAL "k230" AND _lilygo_ui_gpu)
    message(FATAL_ERROR "The K230 Linux BSP supports LILYGO_UI_RENDERER=software; it does not expose a supported EGL/GLES stack")
endif()
set(LILYGO_UI_GRAPHICS_DEBIAN_DEPENDS "")
if(_lilygo_ui_gpu)
    set(LILYGO_UI_GRAPHICS_DEBIAN_DEPENDS "libgbm1, libegl1, libgles2")
endif()
option(CM0_FETCH_LVGL
    "Download pinned LVGL only when neither an override nor the bundled source is available"
    OFF)
set(CM0_LVGL_SOURCE_DIR "" CACHE PATH
    "Optional LVGL 9.5.0 source override for AppKit development")

if(DEFINED LVGL_SOURCE_DIR AND NOT CM0_LVGL_SOURCE_DIR)
    set(CM0_LVGL_SOURCE_DIR "${LVGL_SOURCE_DIR}" CACHE PATH
        "Optional LVGL 9.5.0 source override for AppKit development" FORCE)
endif()
set(_cm0_appkit_dir "${CMAKE_CURRENT_LIST_DIR}")
set(_cm0_lvgl_version "9.5.0")
set(_cm0_bundled_lvgl_archive
    "${_cm0_appkit_dir}/third_party/lvgl-${_cm0_lvgl_version}.tar.gz")
set(LV_BUILD_CONF_PATH "${_cm0_appkit_dir}/config/lv_conf.h" CACHE FILEPATH "CM0 LVGL configuration" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "Build LVGL demos" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "Build LVGL examples" FORCE)
set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "Build LVGL ThorVG" FORCE)
set(CONFIG_LV_USE_PRIVATE_API OFF CACHE BOOL "Do not expose LVGL private APIs" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Statically link LVGL into each application" FORCE)

if(NOT TARGET lvgl)
    find_package(PkgConfig REQUIRED)
    find_package(Freetype REQUIRED)
    set(_cm0_freetype_link_libraries Freetype::Freetype)
    set(_cm0_freetype_library "${FREETYPE_LIBRARY_RELEASE}")
    if(NOT _cm0_freetype_library)
        set(_cm0_freetype_library "${FREETYPE_LIBRARIES}")
    endif()
    if(_cm0_freetype_library MATCHES "\\.a$")
        # FindFreetype does not expose the private dependencies needed by a
        # static libfreetype. Some BSPs contain only that archive (or a broken
        # shared-library symlink), so resolve the dependencies explicitly.
        find_library(_cm0_freetype_zlib NAMES z libz.so.1 REQUIRED)
        find_library(_cm0_freetype_bzip2 NAMES bz2 libbz2.so.1.0 REQUIRED)
        find_library(_cm0_freetype_png NAMES png16 png libpng16.so.16 REQUIRED)
        find_library(_cm0_freetype_brotlidec
            NAMES brotlidec libbrotlidec.so.1 REQUIRED)
        find_library(_cm0_freetype_brotlicommon
            NAMES brotlicommon libbrotlicommon.so.1 REQUIRED)
        list(APPEND _cm0_freetype_link_libraries
            "${_cm0_freetype_png}"
            "${_cm0_freetype_zlib}"
            "${_cm0_freetype_bzip2}"
            "${_cm0_freetype_brotlidec}"
            "${_cm0_freetype_brotlicommon}")
    endif()
    if(CM0_SIMULATOR)
        pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
    elseif(LILYGO_UI_DISPLAY_BACKEND STREQUAL "drm")
        pkg_check_modules(DRM REQUIRED IMPORTED_TARGET libdrm)
        if(_lilygo_ui_gpu)
            pkg_check_modules(GRAPHICS QUIET IMPORTED_TARGET gbm egl glesv2)
            if(NOT GRAPHICS_FOUND)
                message(FATAL_ERROR
                    "The ${LILYGO_UI_RENDERER} renderer requires gbm, egl and glesv2 in the target SDK. "
                    "Install libgbm-dev, libegl-dev and libgles-dev on the target "
                    "or include them in the cross-compilation sysroot. "
                    "The pinned BSP 0.1.0 does not include these development files. "
                    "Use LILYGO_UI_RENDERER=software for that SDK.")
            endif()
        endif()
    endif()

    if(CM0_LVGL_SOURCE_DIR)
        add_subdirectory("${CM0_LVGL_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/lvgl")
        set(_cm0_lvgl_source_dir "${CM0_LVGL_SOURCE_DIR}")
        set(_cm0_lvgl_provider "source override")
    elseif(EXISTS "${_cm0_bundled_lvgl_archive}")
        include(FetchContent)
        FetchContent_Declare(cm0_lvgl
            URL "${_cm0_bundled_lvgl_archive}"
            URL_HASH SHA256=280253ea1dbb9dab9aa2cdab56fb8d646c98b04c171ad52956784d1ffde8152e
            DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
        FetchContent_MakeAvailable(cm0_lvgl)
        set(_cm0_lvgl_source_dir "${cm0_lvgl_SOURCE_DIR}")
        set(_cm0_lvgl_provider "AppKit bundled source")
    elseif(CM0_FETCH_LVGL)
        include(FetchContent)
        FetchContent_Declare(cm0_lvgl
            URL https://github.com/lvgl/lvgl/archive/refs/tags/v9.5.0.tar.gz
            URL_HASH SHA256=34a955cdf3a2d005507b704e87357af669a114523b6d3f77b5344fdc68717bc6
            DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
        FetchContent_MakeAvailable(cm0_lvgl)
        set(_cm0_lvgl_source_dir "${cm0_lvgl_SOURCE_DIR}")
        set(_cm0_lvgl_provider "network fallback")
    else()
        message(FATAL_ERROR
            "AppKit's bundled LVGL ${_cm0_lvgl_version} source is missing: "
            "${_cm0_bundled_lvgl_archive}. Reinstall LilyGoUI, set "
            "CM0_LVGL_SOURCE_DIR, or explicitly enable CM0_FETCH_LVGL.")
    endif()

    # LVGL is an implementation dependency compiled into each consumer. Its
    # upstream install rules must not leak liblvgl.a, headers or CMake exports
    # into application archives or the architecture-independent source SDK.
    # Linked targets are still built normally despite this directory property.
    set_property(DIRECTORY "${_cm0_lvgl_source_dir}" PROPERTY EXCLUDE_FROM_ALL TRUE)

    file(READ "${_cm0_lvgl_source_dir}/lv_version.h" _cm0_lvgl_version_header)
    foreach(_cm0_expected_definition IN ITEMS
            "LVGL_VERSION_MAJOR 9"
            "LVGL_VERSION_MINOR 5"
            "LVGL_VERSION_PATCH 0")
        string(FIND "${_cm0_lvgl_version_header}"
            "${_cm0_expected_definition}" _cm0_version_position)
        if(_cm0_version_position EQUAL -1)
            message(FATAL_ERROR
                "${_cm0_lvgl_provider} does not contain LVGL ${_cm0_lvgl_version}: "
                "missing '${_cm0_expected_definition}' in lv_version.h")
        endif()
    endforeach()
    message(STATUS
        "LilyGoUI: using LVGL ${_cm0_lvgl_version} from ${_cm0_lvgl_provider}")
    message(STATUS "LilyGoUI: platform ${LILYGO_UI_PLATFORM}, distribution ${LILYGO_UI_TARGET_OS}, backend ${LILYGO_UI_DISPLAY_BACKEND}, renderer ${LILYGO_UI_RENDERER}, color depth ${LILYGO_UI_COLOR_DEPTH}")
    target_include_directories(lvgl PUBLIC "${_cm0_appkit_dir}/include" PRIVATE "${_cm0_appkit_dir}/src")
    target_compile_definitions(lvgl PUBLIC
        LILYGO_UI_PLATFORM_K230=$<STREQUAL:${LILYGO_UI_PLATFORM},k230>
        LILYGO_UI_USE_DRM=$<STREQUAL:${LILYGO_UI_DISPLAY_BACKEND},drm>
        LILYGO_UI_USE_FBDEV=1
        LILYGO_UI_COLOR_DEPTH=${LILYGO_UI_COLOR_DEPTH}
        LILYGO_UI_USE_OPENGLES=$<STREQUAL:${LILYGO_UI_RENDERER},opengles>
        LILYGO_UI_USE_NANOVG=$<STREQUAL:${LILYGO_UI_RENDERER},nanovg>)

    find_program(_cm0_patch_executable patch REQUIRED)
    set(_cm0_patches
        "${_cm0_appkit_dir}/patches/lvgl-9.5.0-keypad-consume.patch"
        "${_cm0_appkit_dir}/patches/lvgl-9.5.0-ime-shortcut.patch"
        "${_cm0_appkit_dir}/patches/lvgl-9.5.0-shift-sdl.patch")
    if(NOT CM0_SIMULATOR)
        list(APPEND _cm0_patches
            "${_cm0_appkit_dir}/patches/lvgl-9.5.0-evdev-sync.patch"
            "${_cm0_appkit_dir}/patches/lvgl-9.5.0-keyboard.patch"
            "${_cm0_appkit_dir}/patches/lvgl-9.5.0-ime-evdev.patch"
            "${_cm0_appkit_dir}/patches/lvgl-9.5.0-shift-evdev.patch")
        if(LILYGO_UI_DISPLAY_BACKEND STREQUAL "drm")
            list(APPEND _cm0_patches
                "${_cm0_appkit_dir}/patches/lvgl-9.5.0-drm-recovery.patch"
                "${_cm0_appkit_dir}/patches/lvgl-9.5.0-drm-software-rotation.patch")
            set(_lilygo_ui_staging_patch
                "${_cm0_appkit_dir}/patches/lvgl-9.5.0-drm-staging.patch")
            set(_lilygo_ui_plane_reset_patch
                "${_cm0_appkit_dir}/patches/lvgl-9.5.0-drm-plane-rotation-reset.patch")
            set(_lilygo_ui_scanout_patch
                "${_cm0_appkit_dir}/patches/lvgl-9.5.0-drm-scanout.patch")
            # Profile patches extend the software DRM hunks. Remove these
            # known top patches in reverse order before validating their
            # prerequisites so repeated configuration remains supported.
            foreach(_lilygo_ui_profile_patch IN ITEMS
                    "${_lilygo_ui_plane_reset_patch}" "${_lilygo_ui_staging_patch}" "${_lilygo_ui_scanout_patch}")
                execute_process(
                    COMMAND "${_cm0_patch_executable}" -p1 --reverse --force
                            --dry-run --silent -i "${_lilygo_ui_profile_patch}"
                    WORKING_DIRECTORY "${_cm0_lvgl_source_dir}"
                    RESULT_VARIABLE _lilygo_ui_profile_applied
                    OUTPUT_QUIET ERROR_QUIET)
                if(_lilygo_ui_profile_applied EQUAL 0)
                    execute_process(
                        COMMAND "${_cm0_patch_executable}" -p1 --reverse --force
                                --silent -i "${_lilygo_ui_profile_patch}"
                        WORKING_DIRECTORY "${_cm0_lvgl_source_dir}"
                        RESULT_VARIABLE _lilygo_ui_profile_removed
                        OUTPUT_QUIET ERROR_QUIET)
                    if(NOT _lilygo_ui_profile_removed EQUAL 0)
                        message(FATAL_ERROR "Cannot refresh the K230 LVGL patch: ${_lilygo_ui_profile_patch}")
                    endif()
                endif()
            endforeach()
            list(APPEND _cm0_patches "${_lilygo_ui_scanout_patch}")
            if(LILYGO_UI_PLATFORM STREQUAL "k230")
                list(APPEND _cm0_patches "${_lilygo_ui_staging_patch}"
                    "${_lilygo_ui_plane_reset_patch}")
            endif()
        endif()
        if(_lilygo_ui_gpu)
            list(APPEND _cm0_patches
                "${_cm0_appkit_dir}/patches/lvgl-9.5.0-drm-egl.patch"
                "${_cm0_appkit_dir}/patches/lvgl-9.5.0-gles2-shaders.patch"
                "${_cm0_appkit_dir}/patches/lvgl-9.5.0-drm-handoff.patch")
            target_compile_definitions(lvgl PUBLIC LILYGO_UI_HAS_DRM_HANDOFF=1)
        endif()
        if(LILYGO_UI_RENDERER STREQUAL "nanovg")
            list(APPEND _cm0_patches
                "${_cm0_appkit_dir}/patches/lvgl-9.5.0-nanovg-drm.patch")
        endif()
    endif()
    foreach(_cm0_patch IN LISTS _cm0_patches)
        execute_process(
            COMMAND "${_cm0_patch_executable}" -p1 --forward --batch --dry-run
                    --silent -i "${_cm0_patch}"
            WORKING_DIRECTORY "${_cm0_lvgl_source_dir}"
            RESULT_VARIABLE _cm0_patch_dry_run_result
            OUTPUT_QUIET
            ERROR_QUIET)
        if(_cm0_patch_dry_run_result EQUAL 0)
            execute_process(
                COMMAND "${_cm0_patch_executable}" -p1 --forward --batch
                        --silent -i "${_cm0_patch}"
                WORKING_DIRECTORY "${_cm0_lvgl_source_dir}"
                RESULT_VARIABLE _cm0_patch_result
                ERROR_VARIABLE _cm0_patch_error)
            if(NOT _cm0_patch_result EQUAL 0)
                message(FATAL_ERROR
                    "Cannot apply LVGL patch: ${_cm0_patch_error}")
            endif()
        else()
            execute_process(
                COMMAND "${_cm0_patch_executable}" -p1 --reverse --force --dry-run
                        --silent -i "${_cm0_patch}"
                WORKING_DIRECTORY "${_cm0_lvgl_source_dir}"
                RESULT_VARIABLE _cm0_patch_reverse_result
                OUTPUT_QUIET ERROR_QUIET)
            if(NOT _cm0_patch_reverse_result EQUAL 0)
                message(FATAL_ERROR
                    "LVGL source is incompatible with ${_cm0_patch}. "
                    "Use a clean LVGL 9.5.0 source tree.")
            endif()
        endif()
    endforeach()

    if(NOT CM0_SIMULATOR)

        if(LILYGO_UI_DISPLAY_BACKEND STREQUAL "drm")
            set(_cm0_drm_source
                "${_cm0_lvgl_source_dir}/src/drivers/display/drm/lv_linux_drm.c")
            file(READ "${_cm0_drm_source}" _cm0_drm_source_contents)
            foreach(_cm0_required_marker IN ITEMS
                    "bool needs_modeset;"
                    "ret = drmSetMaster(fd);"
                    "drm_dev->needs_modeset = true;"
                    "uint8_t * render_buf;"
                    "lv_draw_sw_rotate(px_map, drm_dev->act_buf->map")
                string(FIND "${_cm0_drm_source_contents}"
                    "${_cm0_required_marker}" _cm0_marker_position)
                if(_cm0_marker_position EQUAL -1)
                    message(FATAL_ERROR
                        "LILYGO UI LVGL DRM patches are not applied: missing '${_cm0_required_marker}'")
                endif()
            endforeach()
        endif()
    endif()

    if(CM0_SIMULATOR)
        target_compile_definitions(lvgl PUBLIC CM0_APP_SIMULATOR=1)
        set(_cm0_lv_sdl_window_source
            "${_cm0_lvgl_source_dir}/src/drivers/sdl/lv_sdl_window.c")
        if(MSVC)
            set_property(SOURCE "${_cm0_lv_sdl_window_source}"
                TARGET_DIRECTORY lvgl APPEND PROPERTY COMPILE_OPTIONS
                "/FI${_cm0_appkit_dir}/config/lv_sdl_high_dpi.h")
        else()
            set_property(SOURCE "${_cm0_lv_sdl_window_source}"
                TARGET_DIRECTORY lvgl APPEND PROPERTY COMPILE_OPTIONS
                "-include${_cm0_appkit_dir}/config/lv_sdl_high_dpi.h")
        endif()
        target_link_libraries(lvgl PUBLIC
            PkgConfig::SDL2 ${_cm0_freetype_link_libraries})
    else()
        target_link_libraries(lvgl PUBLIC
            ${_cm0_freetype_link_libraries})
        if(LILYGO_UI_DISPLAY_BACKEND STREQUAL "drm")
            target_link_libraries(lvgl PUBLIC PkgConfig::DRM)
        endif()
        if(_lilygo_ui_gpu)
            target_link_libraries(lvgl PUBLIC PkgConfig::GRAPHICS ${CMAKE_DL_LIBS})
        endif()
    endif()
endif()

if(NOT TARGET LilyGoUI::LVGL)
    add_library(LilyGoUI::LVGL ALIAS lvgl)
endif()
if(NOT TARGET LilyGoCM0AppKit::LVGL)
    add_library(LilyGoCM0AppKit::LVGL ALIAS lvgl)
endif()

enable_language(CXX)

function(_cm0_ensure_ui_fonts)
    if(TARGET cm0_ui_fonts)
        return()
    endif()
    target_sources(lvgl PRIVATE "${_cm0_appkit_dir}/src/typography.cpp")
    target_include_directories(lvgl PRIVATE "${_cm0_appkit_dir}/include")
    target_compile_features(lvgl PRIVATE cxx_std_17)
    target_compile_definitions(lvgl PRIVATE
        LILYGO_UI_FONT_INSTALL_DIR="${CMAKE_INSTALL_FULL_DATAROOTDIR}/lilygo-ui/fonts"
        LILYGO_UI_FONT_SOURCE_DIR="${_cm0_appkit_dir}/assets/fonts")
    add_library(cm0_ui_fonts INTERFACE)
    target_include_directories(cm0_ui_fonts INTERFACE
        "${_cm0_appkit_dir}/include")
    target_link_libraries(cm0_ui_fonts INTERFACE lvgl)
    add_library(LilyGoCM0AppKit::UIFonts ALIAS cm0_ui_fonts)
    add_library(LilyGoUI::UIFonts ALIAS cm0_ui_fonts)
endfunction()

_cm0_ensure_ui_fonts()

function(_cm0_ensure_system_status)
    if(TARGET cm0_system_status)
        return()
    endif()
    add_library(cm0_system_status STATIC
        "${_cm0_appkit_dir}/src/system_status.cpp")
    target_include_directories(cm0_system_status PUBLIC
        "${_cm0_appkit_dir}/include")
    target_compile_features(cm0_system_status PUBLIC cxx_std_17)
    target_compile_options(cm0_system_status PRIVATE -Wall -Wextra -Wpedantic)
    add_library(LilyGoCM0AppKit::SystemStatus ALIAS cm0_system_status)
    add_library(LilyGoUI::SystemStatus ALIAS cm0_system_status)
endfunction()

_cm0_ensure_system_status()

function(_cm0_ensure_hardware)
    if(TARGET cm0_hardware)
        return()
    endif()
    # Hardware is statically compiled into each consumer, but native ALSA
    # remains a shared runtime dependency of the resulting executable. Keep
    # the package dependency conditional so command-adapter-only builds do not
    # acquire an unnecessary audio package.
    set(LILYGO_UI_HARDWARE_RUNTIME_DEBIAN_DEPENDS "" PARENT_SCOPE)
    add_library(cm0_hardware STATIC
        "${_cm0_appkit_dir}/src/hardware.cpp")
    target_include_directories(cm0_hardware PUBLIC
        "${_cm0_appkit_dir}/include")
    target_compile_features(cm0_hardware PUBLIC cxx_std_17)
    # Non-UI backends consume platform.h through Hardware without linking LVGL.
    target_compile_definitions(cm0_hardware PUBLIC
        LILYGO_UI_PLATFORM_K230=$<STREQUAL:${LILYGO_UI_PLATFORM},k230>)
    target_compile_options(cm0_hardware PRIVATE -Wall -Wextra -Wpedantic)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        find_path(LILYGO_UI_ALSA_INCLUDE_DIR NAMES alsa/asoundlib.h)
        find_library(LILYGO_UI_ALSA_LIBRARY NAMES asound)
        if(LILYGO_UI_ALSA_INCLUDE_DIR AND LILYGO_UI_ALSA_LIBRARY)
            target_compile_definitions(cm0_hardware PRIVATE LILYGO_UI_HARDWARE_HAS_ALSA=1)
            target_include_directories(cm0_hardware PRIVATE "${LILYGO_UI_ALSA_INCLUDE_DIR}")
            target_link_libraries(cm0_hardware PRIVATE "${LILYGO_UI_ALSA_LIBRARY}")
            set(LILYGO_UI_HARDWARE_RUNTIME_DEBIAN_DEPENDS
                "libasound2t64 | libasound2" PARENT_SCOPE)
        endif()
    endif()
    add_library(LilyGoCM0AppKit::Hardware ALIAS cm0_hardware)
    add_library(LilyGoUI::Hardware ALIAS cm0_hardware)
endfunction()

_cm0_ensure_hardware()

function(_cm0_ensure_status_bar)
    if(TARGET cm0_status_bar)
        return()
    endif()
    add_library(cm0_status_bar STATIC
        "${_cm0_appkit_dir}/src/status_bar.cpp"
        "${_cm0_appkit_dir}/src/icons/status_icon_ethernet.c"
        "${_cm0_appkit_dir}/src/icons/status_icon_keyboard.c"
        "${_cm0_appkit_dir}/src/icons/status_icon_wifi_high.c"
        "${_cm0_appkit_dir}/src/icons/status_icon_wifi_mid.c"
        "${_cm0_appkit_dir}/src/icons/status_icon_wifi_low.c"
        "${_cm0_appkit_dir}/src/icons/status_icon_wifi_zero.c"
        "${_cm0_appkit_dir}/src/icons/status_icon_wifi_no.c")
    target_include_directories(cm0_status_bar PUBLIC
        "${_cm0_appkit_dir}/include")
    target_compile_features(cm0_status_bar PUBLIC cxx_std_17)
    target_compile_options(cm0_status_bar PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(cm0_status_bar PUBLIC
        cm0_ui_fonts cm0_system_status)
    add_library(LilyGoCM0AppKit::StatusBar ALIAS cm0_status_bar)
    add_library(LilyGoUI::StatusBar ALIAS cm0_status_bar)
endfunction()

_cm0_ensure_status_bar()

function(_cm0_ensure_app_runtime)
    if(TARGET cm0_app_runtime)
        return()
    endif()
    add_library(cm0_input STATIC "${_cm0_appkit_dir}/src/input.cpp")
    target_include_directories(cm0_input PUBLIC
        "${_cm0_appkit_dir}/include")
    target_compile_features(cm0_input PUBLIC cxx_std_17)
    target_compile_options(cm0_input PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(cm0_input PUBLIC lvgl)
    if(CM0_SIMULATOR)
        target_compile_definitions(cm0_input PRIVATE CM0_APP_SIMULATOR=1)
    endif()
    add_library(LilyGoCM0AppKit::Input ALIAS cm0_input)
    add_library(LilyGoUI::Input ALIAS cm0_input)

    add_library(lilygo_ui_control STATIC "${_cm0_appkit_dir}/src/control.cpp" "${_cm0_appkit_dir}/src/control_capture.cpp")
    target_compile_features(lilygo_ui_control PUBLIC cxx_std_17)
    target_include_directories(lilygo_ui_control PUBLIC "${_cm0_appkit_dir}/include")
    target_link_libraries(lilygo_ui_control PUBLIC lvgl)
    add_library(LilyGoUI::Control ALIAS lilygo_ui_control)

    add_library(cm0_app_runtime STATIC
        "${_cm0_appkit_dir}/src/runtime.cpp"
        "${_cm0_appkit_dir}/src/pinyin_dictionary.cpp"
        "${_cm0_appkit_dir}/src/pinyin_input.cpp")
    target_include_directories(cm0_app_runtime PUBLIC
        "${_cm0_appkit_dir}/include")
    target_compile_features(cm0_app_runtime PUBLIC cxx_std_17)
    target_compile_options(cm0_app_runtime PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(cm0_app_runtime PUBLIC cm0_status_bar cm0_input lilygo_ui_control)
    if(CM0_SIMULATOR)
        target_compile_definitions(cm0_app_runtime PRIVATE CM0_APP_SIMULATOR=1)
    endif()
    add_library(LilyGoCM0AppKit::Runtime ALIAS cm0_app_runtime)
    add_library(LilyGoUI::Runtime ALIAS cm0_app_runtime)
endfunction()

_cm0_ensure_app_runtime()

function(lilygo_ui_configure_app_target target)
    if(NOT TARGET ${target})
        message(FATAL_ERROR "lilygo_ui_configure_app_target: unknown target ${target}")
    endif()
    _cm0_ensure_app_runtime()
    set(_app_main "${CMAKE_CURRENT_BINARY_DIR}/${target}_main.c")
    file(GENERATE OUTPUT "${_app_main}" CONTENT
"#include <cm0/app.h>\nextern const cm0_app_descriptor_t *cm0_app_get_descriptor(void);\nint main(int argc, char **argv)\n{\n    return cm0_app_run(argc, argv, cm0_app_get_descriptor());\n}\n")
    target_sources(${target} PRIVATE "${_app_main}")
    target_link_libraries(${target} PRIVATE LilyGoUI::Runtime)
endfunction()

function(cm0_configure_app_target target)
    lilygo_ui_configure_app_target(${target})
endfunction()

function(lilygo_ui_install_launcher_icon app_id icon_file)
    if("${app_id}" STREQUAL "" OR "${icon_file}" STREQUAL "")
        message(FATAL_ERROR
            "lilygo_ui_install_launcher_icon requires an application ID and PNG file")
    endif()
    get_filename_component(_cm0_launcher_icon "${icon_file}"
        ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    if(NOT EXISTS "${_cm0_launcher_icon}")
        message(FATAL_ERROR "Launcher icon does not exist: ${_cm0_launcher_icon}")
    endif()
    install(FILES "${_cm0_launcher_icon}"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/128x128/apps"
        RENAME "${app_id}.png"
        COMPONENT app)
endfunction()

function(cm0_install_launcher_icon app_id icon_file)
    lilygo_ui_install_launcher_icon("${app_id}" "${icon_file}")
endfunction()

function(lilygo_ui_install_font_licenses destination component)
    if("${destination}" STREQUAL "" OR "${component}" STREQUAL "")
        message(FATAL_ERROR
            "lilygo_ui_install_font_licenses requires a destination and component")
    endif()
    install(FILES
        "${_cm0_appkit_dir}/assets/fonts/licenses/NOTICE.md"
        "${_cm0_appkit_dir}/assets/fonts/licenses/OFL-1.1.txt"
        DESTINATION "${destination}"
        COMPONENT "${component}")
endfunction()

function(cm0_install_font_licenses destination component)
    lilygo_ui_install_font_licenses("${destination}" "${component}")
endfunction()

macro(lilygo_ui_enable_standalone_package app_slug)
    if("${app_slug}" STREQUAL "")
        message(FATAL_ERROR "lilygo_ui_enable_standalone_package requires an app slug")
    endif()
    set(_cm0_package_slug "${app_slug}")
    lilygo_ui_install_font_licenses(
        "${CMAKE_INSTALL_DATAROOTDIR}/doc/${LILYGO_UI_VENDOR_SLUG}-ui-${_cm0_package_slug}"
        app)
    set(CPACK_GENERATOR DEB)
    set(CPACK_PACKAGE_NAME "${LILYGO_UI_VENDOR_SLUG}-ui-${_cm0_package_slug}")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGE_CONTACT "LilyGo")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
        "LILYGO UI ${_cm0_package_slug} application")
    set(CPACK_DEB_COMPONENT_INSTALL ON)
    set(CPACK_COMPONENTS_ALL app)
    set(CPACK_DEBIAN_APP_PACKAGE_NAME
        "${LILYGO_UI_VENDOR_SLUG}-ui-${_cm0_package_slug}")
    set(CPACK_DEBIAN_APP_FILE_NAME DEB-DEFAULT)
    set(CPACK_DEBIAN_APP_PACKAGE_DEPENDS
        "libc6, libstdc++6, libdrm2, libfreetype6, lilygo-ui-appkit-dev (>= 0.1.0)")
    if(LILYGO_UI_HARDWARE_RUNTIME_DEBIAN_DEPENDS)
        string(APPEND CPACK_DEBIAN_APP_PACKAGE_DEPENDS
            ", ${LILYGO_UI_HARDWARE_RUNTIME_DEBIAN_DEPENDS}")
    endif()
    if(LILYGO_UI_GRAPHICS_DEBIAN_DEPENDS)
        string(APPEND CPACK_DEBIAN_APP_PACKAGE_DEPENDS
            ", ${LILYGO_UI_GRAPHICS_DEBIAN_DEPENDS}")
    endif()
    set(CPACK_DEBIAN_APP_PACKAGE_PROVIDES
        "${CM0_VENDOR_SLUG}-cm0-${_cm0_package_slug} (= ${PROJECT_VERSION})")
    set(CPACK_DEBIAN_APP_PACKAGE_CONFLICTS
        "${CM0_VENDOR_SLUG}-cm0-${_cm0_package_slug}")
    set(CPACK_DEBIAN_APP_PACKAGE_REPLACES
        "${CM0_VENDOR_SLUG}-cm0-${_cm0_package_slug}")
    if(CMAKE_CROSSCOMPILING AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
        set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
    endif()
    lilygo_ui_enable_debian_dependencies()
    include(CPack)
endmacro()

macro(cm0_enable_standalone_package app_slug)
    if("${app_slug}" STREQUAL "")
        message(FATAL_ERROR "cm0_enable_standalone_package requires an app slug")
    endif()
    set(_cm0_package_slug "${app_slug}")
    cm0_install_font_licenses(
        "${CMAKE_INSTALL_DATAROOTDIR}/doc/${CM0_VENDOR_SLUG}-cm0-${_cm0_package_slug}"
        app)
    set(CPACK_GENERATOR DEB)
    set(CPACK_PACKAGE_NAME "${CM0_VENDOR_SLUG}-cm0-${_cm0_package_slug}")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGE_CONTACT "LilyGo")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
        "Independent CM0 ${_cm0_package_slug} application")
    set(CPACK_DEB_COMPONENT_INSTALL ON)
    set(CPACK_COMPONENTS_ALL app)
    set(CPACK_DEBIAN_APP_PACKAGE_NAME
        "${CM0_VENDOR_SLUG}-cm0-${_cm0_package_slug}")
    set(CPACK_DEBIAN_APP_FILE_NAME DEB-DEFAULT)
    set(CPACK_DEBIAN_APP_PACKAGE_DEPENDS
        "libc6, libstdc++6, libdrm2, libfreetype6, lilygo-ui-appkit-dev (>= 0.1.0)")
    if(LILYGO_UI_HARDWARE_RUNTIME_DEBIAN_DEPENDS)
        string(APPEND CPACK_DEBIAN_APP_PACKAGE_DEPENDS
            ", ${LILYGO_UI_HARDWARE_RUNTIME_DEBIAN_DEPENDS}")
    endif()
    if(LILYGO_UI_GRAPHICS_DEBIAN_DEPENDS)
        string(APPEND CPACK_DEBIAN_APP_PACKAGE_DEPENDS
            ", ${LILYGO_UI_GRAPHICS_DEBIAN_DEPENDS}")
    endif()
    if(CMAKE_CROSSCOMPILING AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
        set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
    endif()
    lilygo_ui_enable_debian_dependencies()
    include(CPack)
endmacro()
