# Runs after all install rules (including bundled libraries and helper programs)
# have populated the CPack staging tree, before the DEB generator reads Depends.
if(NOT CPACK_GENERATOR STREQUAL "DEB")
    return()
endif()

if(CPACK_DEB_COMPONENT_INSTALL)
    if(CPACK_COMPONENTS_GROUPING STREQUAL "ALL_COMPONENTS_IN_ONE")
        message(FATAL_ERROR
            "LILYGO Debian dependency analysis requires separate component packages; "
            "set CPACK_COMPONENTS_GROUPING=IGNORE.")
    endif()
    set(_lilygo_components "${CPACK_COMPONENTS_ALL}")
else()
    set(_lilygo_components __package__)
endif()

foreach(_lilygo_component IN LISTS _lilygo_components)
    set(_lilygo_architecture "${CPACK_DEBIAN_PACKAGE_ARCHITECTURE}")
    if(NOT _lilygo_architecture)
        set(_lilygo_architecture "${CPACK_LILYGO_ARCHITECTURE}")
    endif()
    set(_lilygo_package "${CPACK_DEBIAN_PACKAGE_NAME}")
    if(NOT _lilygo_package)
        string(TOLOWER "${CPACK_PACKAGE_NAME}" _lilygo_package)
    endif()
    set(_lilygo_depends "${CPACK_DEBIAN_PACKAGE_DEPENDS}")
    set(_lilygo_root "${CPACK_TEMPORARY_DIRECTORY}")
    set(_lilygo_prefix CPACK_DEBIAN)
    set(_lilygo_report package)

    if(CPACK_DEB_COMPONENT_INSTALL)
        string(TOUPPER "${_lilygo_component}" _lilygo_upper)
        if(CPACK_COMPONENT_${_lilygo_upper}_GROUP AND
           NOT CPACK_COMPONENTS_GROUPING STREQUAL "IGNORE")
            message(FATAL_ERROR
                "LILYGO Debian dependency analysis requires separate component packages; "
                "set CPACK_COMPONENTS_GROUPING=IGNORE.")
        endif()
        set(_lilygo_prefix "CPACK_DEBIAN_${_lilygo_upper}")
        foreach(_lilygo_field IN ITEMS ARCHITECTURE NAME DEPENDS)
            if(DEFINED ${_lilygo_prefix}_PACKAGE_${_lilygo_field})
                if(_lilygo_field STREQUAL "ARCHITECTURE")
                    set(_lilygo_architecture "${${_lilygo_prefix}_PACKAGE_ARCHITECTURE}")
                elseif(_lilygo_field STREQUAL "NAME")
                    set(_lilygo_package "${${_lilygo_prefix}_PACKAGE_NAME}")
                else()
                    set(_lilygo_depends "${${_lilygo_prefix}_PACKAGE_DEPENDS}")
                endif()
            elseif(_lilygo_field STREQUAL "NAME")
                string(APPEND _lilygo_package "-${_lilygo_component}")
            endif()
        endforeach()
        set(_lilygo_root "${CPACK_TEMPORARY_DIRECTORY}/${_lilygo_component}")
        set(_lilygo_report "${_lilygo_component}")
    endif()

    # Architecture-independent source/font packages do not contain target ELF.
    set(${_lilygo_prefix}_PACKAGE_SHLIBDEPS OFF)
    if(_lilygo_architecture STREQUAL "all")
        continue()
    endif()
    if(NOT CPACK_LILYGO_TARGET_SYSTEM STREQUAL "Linux" OR
       CPACK_LILYGO_TARGET_OS STREQUAL "buildroot")
        message(FATAL_ERROR
            "Debian application packages require a Linux Debian target. "
            "Select the cm0-cross or k230-debian preset before packaging.")
    endif()
    if(NOT _lilygo_architecture)
        message(FATAL_ERROR "Cannot determine the target Debian package architecture.")
    endif()
    if(NOT CPACK_LILYGO_DEBIAN_SYSROOT OR
       NOT IS_DIRECTORY "${CPACK_LILYGO_DEBIAN_SYSROOT}")
        message(FATAL_ERROR
            "Debian dependency analysis needs the target development sysroot: "
            "${CPACK_LILYGO_DEBIAN_SYSROOT}")
    endif()
    foreach(_lilygo_tool IN ITEMS PYTHON_EXECUTABLE DPKG_SHLIBDEPS OBJDUMP)
        if(NOT CPACK_LILYGO_${_lilygo_tool} OR
           NOT EXISTS "${CPACK_LILYGO_${_lilygo_tool}}")
            message(FATAL_ERROR
                "Missing host dependency-analysis tool CPACK_LILYGO_${_lilygo_tool}. "
                "Install Python 3, dpkg-dev (dpkg on macOS), and LLVM or target binutils; "
                "then configure the application again.")
        endif()
    endforeach()
    if(NOT EXISTS "${CPACK_LILYGO_DEPENDENCY_SCRIPT}")
        message(FATAL_ERROR
            "The selected AppKit is missing its Debian dependency analyzer: "
            "${CPACK_LILYGO_DEPENDENCY_SCRIPT}")
    endif()
    if(NOT IS_DIRECTORY "${_lilygo_root}")
        message(FATAL_ERROR "Missing CPack component staging directory: ${_lilygo_root}")
    endif()

    file(MAKE_DIRECTORY "${CPACK_LILYGO_DEPENDENCY_REPORT_DIR}")
    set(_lilygo_report
        "${CPACK_LILYGO_DEPENDENCY_REPORT_DIR}/${_lilygo_report}.json")
    execute_process(
        COMMAND "${CPACK_LILYGO_PYTHON_EXECUTABLE}"
            "${CPACK_LILYGO_DEPENDENCY_SCRIPT}"
            --root "${_lilygo_root}"
            --sysroot "${CPACK_LILYGO_DEBIAN_SYSROOT}"
            --architecture "${_lilygo_architecture}"
            --package "${_lilygo_package}"
            --depends "${_lilygo_depends}"
            --objdump "${CPACK_LILYGO_OBJDUMP}"
            --dpkg-shlibdeps "${CPACK_LILYGO_DPKG_SHLIBDEPS}"
            --output "${_lilygo_report}"
        RESULT_VARIABLE _lilygo_result
        OUTPUT_VARIABLE _lilygo_generated_depends
        ERROR_VARIABLE _lilygo_diagnostics
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT _lilygo_result EQUAL 0)
        message(FATAL_ERROR
            "Debian dependency analysis failed for ${_lilygo_package}:\n"
            "${_lilygo_diagnostics}${_lilygo_generated_depends}")
    endif()
    if(_lilygo_diagnostics)
        message(STATUS "${_lilygo_diagnostics}")
    endif()
    set(${_lilygo_prefix}_PACKAGE_DEPENDS "${_lilygo_generated_depends}")
    message(STATUS "${_lilygo_package} dependencies: ${_lilygo_generated_depends}")
    message(STATUS "Debian dependency report: ${_lilygo_report}")
endforeach()
