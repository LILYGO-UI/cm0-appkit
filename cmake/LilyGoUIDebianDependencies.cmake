include_guard(GLOBAL)

# Call after setting the package/component metadata and before include(CPack).
# Keep configure/build usable on development hosts that do not package Debian
# applications; the hook validates its host tools when a DEB is actually built.
function(lilygo_ui_enable_debian_dependencies)
    if(CPACK_LILYGO_DEPENDENCIES_ENABLED)
        return()
    endif()

    set(_sysroot "${CMAKE_SYSROOT}")
    if(NOT _sysroot)
        set(_sysroot "${LILYGO_UI_DEBIAN_SYSROOT}")
    endif()
    if(NOT _sysroot)
        set(_sysroot "${CM0_SDK_ROOT}")
    endif()
    if(NOT _sysroot AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING)
        set(_sysroot "/")
    endif()
    if(_sysroot)
        get_filename_component(_sysroot "${_sysroot}" ABSOLUTE)
    endif()

    set(_architecture "${LILYGO_UI_DEBIAN_ARCHITECTURE}")
    if(NOT _architecture)
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
            set(_architecture arm64)
        elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^riscv64")
            set(_architecture riscv64)
        elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64)$")
            set(_architecture amd64)
        endif()
    endif()

    find_program(LILYGO_UI_DEBIAN_PYTHON NAMES python3
        DOC "Host Python interpreter for Debian package dependency analysis"
        NO_CMAKE_FIND_ROOT_PATH)
    find_program(LILYGO_UI_DPKG_SHLIBDEPS NAMES dpkg-shlibdeps
        DOC "Host dpkg-shlibdeps for Debian package dependency analysis"
        NO_CMAKE_FIND_ROOT_PATH)
    if(NOT LILYGO_UI_DEBIAN_OBJDUMP)
        if(CMAKE_OBJDUMP AND EXISTS "${CMAKE_OBJDUMP}")
            set(LILYGO_UI_DEBIAN_OBJDUMP "${CMAKE_OBJDUMP}" CACHE FILEPATH
                "Host objdump capable of inspecting the target ELF architecture" FORCE)
        else()
            if(_architecture STREQUAL "arm64")
                set(_target_objdump aarch64-linux-gnu-objdump)
            elseif(_architecture STREQUAL "riscv64")
                set(_target_objdump riscv64-linux-gnu-objdump)
            else()
                set(_target_objdump "${CMAKE_C_COMPILER_TARGET}-objdump")
            endif()
            find_program(LILYGO_UI_DEBIAN_OBJDUMP
                NAMES llvm-objdump "${_target_objdump}" objdump
                HINTS /opt/homebrew/opt/llvm/bin /usr/local/opt/llvm/bin
                DOC "Host objdump capable of inspecting the target ELF architecture"
                NO_CMAKE_FIND_ROOT_PATH)
        endif()
    endif()

    set(CPACK_LILYGO_DEPENDENCIES_ENABLED TRUE PARENT_SCOPE)
    set(CPACK_LILYGO_DEBIAN_SYSROOT "${_sysroot}" PARENT_SCOPE)
    set(CPACK_LILYGO_ARCHITECTURE "${_architecture}" PARENT_SCOPE)
    set(CPACK_LILYGO_TARGET_SYSTEM "${CMAKE_SYSTEM_NAME}" PARENT_SCOPE)
    set(CPACK_LILYGO_TARGET_OS "${LILYGO_UI_TARGET_OS}" PARENT_SCOPE)
    set(CPACK_LILYGO_PYTHON_EXECUTABLE "${LILYGO_UI_DEBIAN_PYTHON}" PARENT_SCOPE)
    set(CPACK_LILYGO_DPKG_SHLIBDEPS "${LILYGO_UI_DPKG_SHLIBDEPS}" PARENT_SCOPE)
    set(CPACK_LILYGO_OBJDUMP "${LILYGO_UI_DEBIAN_OBJDUMP}" PARENT_SCOPE)
    set(CPACK_LILYGO_DEPENDENCY_SCRIPT
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/debian_dependencies.py" PARENT_SCOPE)
    set(CPACK_LILYGO_DEPENDENCY_REPORT_DIR
        "${CMAKE_CURRENT_BINARY_DIR}/debian-dependencies" PARENT_SCOPE)

    set(_hooks "${CPACK_PRE_BUILD_SCRIPTS}")
    list(APPEND _hooks
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/LilyGoUIDebianDependenciesHook.cmake")
    list(REMOVE_DUPLICATES _hooks)
    set(CPACK_PRE_BUILD_SCRIPTS "${_hooks}" PARENT_SCOPE)
    # CPack's built-in analysis uses the host dpkg database and permits missing
    # metadata. The strict hook below replaces it with target-sysroot analysis.
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS OFF PARENT_SCOPE)
    set(CPACK_VERBATIM_VARIABLES TRUE PARENT_SCOPE)
endfunction()
