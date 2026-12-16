cmake_minimum_required(VERSION 3.21)

include(cmake/LpmMetadata.cmake)
project(LilyGoUI VERSION "${LILYGO_UI_VERSION}" LANGUAGES C CXX)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)

include("${CMAKE_CURRENT_SOURCE_DIR}/CM0AppKit.cmake")
_cm0_ensure_app_runtime()

option(LILYGO_UI_BUILD_GRAPHICS_BENCHMARK
    "Build the bounded LVGL graphics benchmark for device validation" OFF)
if(LILYGO_UI_BUILD_GRAPHICS_BENCHMARK)
    add_executable(lilygo-ui-graphics-benchmark tools/graphics-benchmark.cpp)
    target_compile_features(lilygo-ui-graphics-benchmark PRIVATE cxx_std_17)
    target_compile_options(lilygo-ui-graphics-benchmark PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(lilygo-ui-graphics-benchmark PRIVATE
        LilyGoUI::LVGL LilyGoUI::UIFonts)
endif()

if(BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING)
    add_executable(lilygo-ui-control-tests tests/test_control.cpp src/control_capture.cpp)
    target_compile_features(lilygo-ui-control-tests PRIVATE cxx_std_17)
    target_compile_options(lilygo-ui-control-tests PRIVATE -UNDEBUG)
    target_include_directories(lilygo-ui-control-tests PRIVATE include)
    target_link_libraries(lilygo-ui-control-tests PRIVATE LilyGoUI::LVGL)
    add_test(NAME lilygo-ui-control COMMAND lilygo-ui-control-tests)
    # These tests compile the patched driver functions with device mocks, so
    # both production and experimental backends remain covered on the host.
    foreach(_driver_test IN ITEMS
            drm_handoff evdev_sync drm_egl_lifecycle drm_software_buffer drm_staging
            nanovg_lifecycle nanovg_glyph_cache nanovg_pending)
        string(REPLACE "_" "-" _driver_test_name "${_driver_test}")
        add_test(NAME "lilygo-ui-${_driver_test_name}"
            COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_${_driver_test}.sh"
                "${_cm0_lvgl_source_dir}" "${CMAKE_C_COMPILER}")
    endforeach()
    add_test(NAME lilygo-ui-platform
        COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_platform.sh"
            "${CMAKE_C_COMPILER}")
    add_executable(lilygo-ui-pointer-detection-tests tests/test_pointer_detection.cpp)
    target_compile_features(lilygo-ui-pointer-detection-tests PRIVATE cxx_std_17)
    target_compile_options(lilygo-ui-pointer-detection-tests PRIVATE
        -Wall -Wextra -Wpedantic -UNDEBUG)
    add_test(NAME lilygo-ui-pointer-detection COMMAND lilygo-ui-pointer-detection-tests)
    add_executable(cm0-appkit-system-status-tests
        tests/test_system_status.cpp)
    target_compile_features(cm0-appkit-system-status-tests PRIVATE cxx_std_17)
    target_compile_options(cm0-appkit-system-status-tests PRIVATE
        -Wall -Wextra -Wpedantic -UNDEBUG)
    target_link_libraries(cm0-appkit-system-status-tests PRIVATE
        LilyGoUI::SystemStatus)
    add_test(NAME cm0-appkit-system-status
        COMMAND cm0-appkit-system-status-tests)

    add_executable(lilygo-ui-hardware-tests
        tests/test_hardware.cpp)
    target_compile_features(lilygo-ui-hardware-tests PRIVATE cxx_std_17)
    target_compile_options(lilygo-ui-hardware-tests PRIVATE
        -Wall -Wextra -Wpedantic -UNDEBUG)
    target_compile_definitions(lilygo-ui-hardware-tests PRIVATE
        LILYGO_UI_TEST_EXPECT_K230=$<STREQUAL:${LILYGO_UI_PLATFORM},k230>)
    target_link_libraries(lilygo-ui-hardware-tests PRIVATE
        LilyGoUI::Hardware)
    add_test(NAME lilygo-ui-hardware
        COMMAND lilygo-ui-hardware-tests)
    add_test(NAME lilygo-ui-hardware-alsa
        COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_hardware_alsa.sh"
            "${CMAKE_CXX_COMPILER}")

    add_executable(lilygo-ui-status-bar-battery-tests
        tests/test_status_bar_battery.cpp)
    target_compile_features(lilygo-ui-status-bar-battery-tests PRIVATE cxx_std_17)
    target_compile_options(lilygo-ui-status-bar-battery-tests PRIVATE
        -Wall -Wextra -Wpedantic -UNDEBUG)
    target_link_libraries(lilygo-ui-status-bar-battery-tests PRIVATE
        LilyGoUI::StatusBar)
    add_test(NAME lilygo-ui-status-bar-battery
        COMMAND lilygo-ui-status-bar-battery-tests)

    add_executable(lilygo-ui-keyboard-detection-tests
        tests/test_keyboard_detection.cpp)
    target_compile_features(lilygo-ui-keyboard-detection-tests PRIVATE cxx_std_17)
    target_compile_options(lilygo-ui-keyboard-detection-tests PRIVATE
        -Wall -Wextra -Wpedantic -UNDEBUG)
    add_test(NAME lilygo-ui-keyboard-detection
        COMMAND lilygo-ui-keyboard-detection-tests)

    add_executable(cm0-appkit-typography-tests
        tests/test_typography.cpp)
    target_compile_features(cm0-appkit-typography-tests PRIVATE cxx_std_17)
    target_compile_options(cm0-appkit-typography-tests PRIVATE
        -Wall -Wextra -Wpedantic -UNDEBUG)
    target_link_libraries(cm0-appkit-typography-tests PRIVATE
        LilyGoUI::UIFonts)
    add_test(NAME cm0-appkit-typography
        COMMAND cm0-appkit-typography-tests)

    add_executable(lilygo-ui-refresh-cadence-tests
        tests/test_refresh_cadence.cpp)
    target_compile_features(lilygo-ui-refresh-cadence-tests PRIVATE cxx_std_17)
    target_compile_options(lilygo-ui-refresh-cadence-tests PRIVATE
        -Wall -Wextra -Wpedantic -UNDEBUG)
    target_link_libraries(lilygo-ui-refresh-cadence-tests PRIVATE
        LilyGoUI::LVGL LilyGoUI::UIFonts)
    add_test(NAME lilygo-ui-refresh-cadence
        COMMAND lilygo-ui-refresh-cadence-tests)

    add_executable(lilygo-ui-runtime-input-tests
        tests/test_runtime_input.cpp)
    target_compile_features(lilygo-ui-runtime-input-tests PRIVATE cxx_std_17)
    target_compile_options(lilygo-ui-runtime-input-tests PRIVATE
        -Wall -Wextra -Wpedantic -UNDEBUG)
    target_link_libraries(lilygo-ui-runtime-input-tests PRIVATE
        LilyGoUI::Runtime)
    foreach(_input_test IN ITEMS controls focus focus-cleanup scan-completion keyboard scroll enter hotplug navigation browse-region scope focus-ring native-focus-outline pinyin pinyin-touch pinyin-fallback pinyin-switch pinyin-shift)
        add_test(NAME "lilygo-ui-runtime-input-${_input_test}"
            COMMAND lilygo-ui-runtime-input-tests "${_input_test}")
        set_tests_properties("lilygo-ui-runtime-input-${_input_test}"
            PROPERTIES TIMEOUT 15 ENVIRONMENT "XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/unconfigured-input")
    endforeach()
    add_test(NAME lilygo-ui-keyboard-mapping
        COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_keyboard_mapping.sh"
            "${_cm0_lvgl_source_dir}" "${CMAKE_C_COMPILER}")
    set_tests_properties(lilygo-ui-keyboard-mapping PROPERTIES TIMEOUT 15)
endif()

set(_appkit_cmake_dir
    "${CMAKE_INSTALL_LIBDIR}/cmake/LilyGoUI")
set(_legacy_appkit_cmake_dir
    "${CMAKE_INSTALL_LIBDIR}/cmake/LilyGoCM0AppKit")

write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/LilyGoUIConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion)

install(FILES
        CM0AppKit.cmake
        LilyGoUIConfig.cmake
        "${CMAKE_CURRENT_BINARY_DIR}/LilyGoUIConfigVersion.cmake"
        DESTINATION "${_appkit_cmake_dir}"
        COMPONENT appkit_dev)
install(DIRECTORY cmake config include patches third_party
        DESTINATION "${_appkit_cmake_dir}"
        COMPONENT appkit_dev)
install(PROGRAMS tools/prepare-riscv64-sysroot.py
        DESTINATION "${_appkit_cmake_dir}/tools"
        COMPONENT appkit_dev)
install(PROGRAMS tools/check-k230-target.sh
                 tools/graphics-diagnostics.sh
                 tools/run-graphics-comparison.py
        DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/lilygo-ui-appkit"
        COMPONENT appkit_dev)
install(DIRECTORY docs/
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/doc/lilygo-ui-appkit-dev"
        COMPONENT appkit_dev)
install(DIRECTORY assets
        DESTINATION "${_appkit_cmake_dir}"
        COMPONENT appkit_dev
        PATTERN "fonts" EXCLUDE)
install(DIRECTORY assets/fonts/licenses
        DESTINATION "${_appkit_cmake_dir}/assets/fonts"
        COMPONENT appkit_dev)
install(DIRECTORY src
        DESTINATION "${_appkit_cmake_dir}"
        COMPONENT appkit_dev
        PATTERN "fonts" EXCLUDE)
install(FILES
        LilyGoCM0AppKitConfig.cmake
        DESTINATION "${_legacy_appkit_cmake_dir}"
        COMPONENT appkit_dev)
install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/LilyGoUIConfigVersion.cmake"
        DESTINATION "${_legacy_appkit_cmake_dir}"
        RENAME LilyGoCM0AppKitConfigVersion.cmake
        COMPONENT appkit_dev)

install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Inter[opsz,wght].ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/SourceHanSansSC-Normal.otf"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/FontAwesome5-Solid+Brands+Regular.woff"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/lilygo-ui/fonts"
        COMPONENT appkit_dev)
install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/licenses/NOTICE.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/licenses/OFL-1.1.txt"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/doc/lilygo-ui-appkit-dev"
        COMPONENT appkit_dev)

if(LILYGO_UI_TARGET_OS STREQUAL "buildroot")
    set(CPACK_GENERATOR TGZ)
    set(CPACK_PACKAGE_FILE_NAME "lilygo-ui-appkit-dev-${LILYGO_UI_VERSION}-all")
    set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY OFF)
    set(CPACK_SET_DESTDIR ON)
else()
    set(CPACK_GENERATOR DEB)
endif()
set(CPACK_PACKAGE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/dist")
set(CPACK_PACKAGE_NAME "lilygo-ui-appkit-dev")
set(CPACK_PACKAGE_VERSION "${LILYGO_UI_VERSION}")
set(CPACK_PACKAGE_CONTACT "LilyGo")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "LILYGO UI static source SDK and shared fonts")
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL appkit_dev)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS OFF)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE all)
set(CPACK_DEBIAN_APPKIT_DEV_PACKAGE_NAME "lilygo-ui-appkit-dev")
set(CPACK_DEBIAN_APPKIT_DEV_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_APPKIT_DEV_PACKAGE_ARCHITECTURE all)
set(CPACK_DEBIAN_APPKIT_DEV_PACKAGE_DEPENDS
    "cmake, pkg-config, libdrm-dev, libfreetype6-dev, libasound2-dev")
set(CPACK_DEBIAN_APPKIT_DEV_PACKAGE_RECOMMENDS
    "libgbm-dev, libegl-dev, libgles-dev")
set(CPACK_DEBIAN_APPKIT_DEV_PACKAGE_PROVIDES
    "lilygo-cm0-appkit-dev (= ${LILYGO_UI_VERSION}), lilygo-ui-fonts (= ${LILYGO_UI_VERSION}), lilygo-ui-appkit-runtime (= ${LILYGO_UI_VERSION})")
# The source SDK now owns the common font files as well. Preserve package
# migration relationships without providing the withdrawn dynamic ABI.
set(CPACK_DEBIAN_APPKIT_DEV_PACKAGE_CONFLICTS
    "lilygo-cm0-appkit-dev, lilygo-ui-fonts, lilygo-ui-appkit-runtime")
set(CPACK_DEBIAN_APPKIT_DEV_PACKAGE_REPLACES
    "lilygo-cm0-appkit-dev, lilygo-ui-fonts, lilygo-ui-appkit-runtime")
include(CPack)
