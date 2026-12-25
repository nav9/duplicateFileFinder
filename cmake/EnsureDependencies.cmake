# Checks for pkg-config, gtkmm development files and Boost headers.
# If something is missing and auto-install is enabled, this script uses the
# platform package manager to install the packages.
#
# Normal use (started by Dependencies.cmake):
#   cmake -DDFF_AUTO_INSTALL_DEPS=ON -DDFF_GTKMM_PREFERENCE=auto \
#         -DDFF_SYSTEM_NAME=Linux -P EnsureDependencies.cmake
#
# Verification hooks (do not install anything):
#   cmake -DDFF_DEPS_FORCE_MISSING=ON -DDFF_DEPS_DRY_RUN=ON \
#         -DDFF_GTKMM_PREFERENCE=auto -P EnsureDependencies.cmake

cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED DFF_AUTO_INSTALL_DEPS)
    set(DFF_AUTO_INSTALL_DEPS ON)
endif()
if(NOT DEFINED DFF_GTKMM_PREFERENCE)
    set(DFF_GTKMM_PREFERENCE "auto")
endif()
if(NOT DEFINED DFF_SYSTEM_NAME)
    set(DFF_SYSTEM_NAME "${CMAKE_HOST_SYSTEM_NAME}")
endif()
if(NOT DEFINED DFF_CMAKE_PREFIX_PATH)
    set(DFF_CMAKE_PREFIX_PATH "")
endif()
if(NOT DEFINED DFF_DEPS_FORCE_MISSING)
    set(DFF_DEPS_FORCE_MISSING OFF)
endif()
if(NOT DEFINED DFF_DEPS_DRY_RUN)
    set(DFF_DEPS_DRY_RUN OFF)
endif()

if(NOT DFF_GTKMM_PREFERENCE MATCHES "^(auto|4|3)$")
    message(FATAL_ERROR "DFF_GTKMM_PREFERENCE must be auto, 4 or 3")
endif()

function(dff_find_pkg_config)
    unset(PKG_CONFIG_EXECUTABLE CACHE)
    find_program(PKG_CONFIG_EXECUTABLE NAMES pkg-config pkgconf)
endfunction()

function(dff_detect_gtkmm out_found out_pc out_version)
    set(_found FALSE)
    set(_pc "")
    set(_version "")

    if(PKG_CONFIG_EXECUTABLE)
        if(DFF_GTKMM_PREFERENCE STREQUAL "4")
            set(_candidates gtkmm-4.0)
        elseif(DFF_GTKMM_PREFERENCE STREQUAL "3")
            set(_candidates gtkmm-3.0)
        else()
            set(_candidates gtkmm-4.0 gtkmm-3.0)
        endif()

        foreach(_candidate IN LISTS _candidates)
            # Folder drag-and-drop on gtkmm 4 needs GTK 4.6 or newer.
            set(_version_args "")
            if(_candidate STREQUAL "gtkmm-4.0")
                set(_version_args "--atleast-version=4.6")
            endif()
            execute_process(
                COMMAND "${PKG_CONFIG_EXECUTABLE}" ${_version_args} --exists "${_candidate}"
                RESULT_VARIABLE _result
                OUTPUT_QUIET
                ERROR_QUIET
            )
            if(_result EQUAL 0)
                execute_process(
                    COMMAND "${PKG_CONFIG_EXECUTABLE}" --modversion "${_candidate}"
                    RESULT_VARIABLE _version_result
                    OUTPUT_VARIABLE _detected_version
                    OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET
                )
                if(_version_result EQUAL 0)
                    set(_found TRUE)
                    set(_pc "${_candidate}")
                    set(_version "${_detected_version}")
                    break()
                endif()
            endif()
        endforeach()
    endif()

    set(${out_found} "${_found}" PARENT_SCOPE)
    set(${out_pc} "${_pc}" PARENT_SCOPE)
    set(${out_version} "${_version}" PARENT_SCOPE)
endfunction()

function(dff_detect_opencv out_found out_pc out_version)
    set(_found FALSE)
    set(_pc "")
    set(_version "")

    if(PKG_CONFIG_EXECUTABLE)
        foreach(_candidate IN ITEMS opencv4 opencv)
            execute_process(
                COMMAND "${PKG_CONFIG_EXECUTABLE}" --exists "${_candidate}"
                RESULT_VARIABLE _result
                OUTPUT_QUIET
                ERROR_QUIET
            )
            if(_result EQUAL 0)
                execute_process(
                    COMMAND "${PKG_CONFIG_EXECUTABLE}" --modversion "${_candidate}"
                    RESULT_VARIABLE _version_result
                    OUTPUT_VARIABLE _detected_version
                    OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET
                )
                if(_version_result EQUAL 0)
                    set(_found TRUE)
                    set(_pc "${_candidate}")
                    set(_version "${_detected_version}")
                    break()
                endif()
            endif()
        endforeach()
    endif()

    set(${out_found} "${_found}" PARENT_SCOPE)
    set(${out_pc} "${_pc}" PARENT_SCOPE)
    set(${out_version} "${_version}" PARENT_SCOPE)
endfunction()

function(dff_detect_boost out_found)
    unset(DFF_BOOST_INCLUDE_DIR CACHE)
    # In script mode CMake has no project() and does not search the usual
    # system prefixes by default, so list the common locations explicitly.
    find_path(DFF_BOOST_INCLUDE_DIR
        NAMES boost/version.hpp
        HINTS ${DFF_CMAKE_PREFIX_PATH}
              /usr
              /usr/local
              /opt/homebrew
              /opt/local
              ENV BOOST_ROOT
              ENV BOOST_INCLUDEDIR
        PATH_SUFFIXES include
    )
    if(DFF_BOOST_INCLUDE_DIR)
        set(${out_found} TRUE PARENT_SCOPE)
    else()
        set(${out_found} FALSE PARENT_SCOPE)
    endif()
endfunction()

# Runs one install command, or only prints it during a dry run.
function(dff_run_checked)
    string(JOIN " " _pretty ${ARGN})
    if(DFF_DEPS_DRY_RUN)
        message(STATUS "Would run: ${_pretty}")
        return()
    endif()

    execute_process(COMMAND ${ARGN} RESULT_VARIABLE _result)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR
            "Command failed with exit code ${_result}: ${_pretty}\n"
            "Install the missing packages manually, then run CMake again."
        )
    endif()
endfunction()

# Returns out_kind = root, sudo, pkexec or none, and out_prefix = the command
# words needed before the package manager. sudo is used without a password
# only; pkexec shows the desktop policy prompt.
function(dff_privilege_prefix out_kind out_prefix)
    set(_kind "root")
    set(_prefix "")

    if(NOT DFF_SYSTEM_NAME STREQUAL "Windows")
        execute_process(
            COMMAND id -u
            RESULT_VARIABLE _id_result
            OUTPUT_VARIABLE _uid
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
        )
        if(_id_result EQUAL 0 AND NOT _uid STREQUAL "0")
            find_program(_sudo_candidate sudo)
            find_program(_pkexec_candidate pkexec)

            if(DFF_DEPS_DRY_RUN)
                # A dry run must never call sudo or pkexec.
                if(_sudo_candidate)
                    set(_kind "sudo")
                    set(_prefix "${_sudo_candidate};-n")
                elseif(_pkexec_candidate)
                    set(_kind "pkexec")
                    set(_prefix "${_pkexec_candidate}")
                else()
                    set(_kind "none")
                endif()
            else()
                set(_sudo_ok FALSE)
                if(_sudo_candidate)
                    execute_process(
                        COMMAND "${_sudo_candidate}" -n true
                        RESULT_VARIABLE _sudo_result
                        OUTPUT_QUIET
                        ERROR_QUIET
                    )
                    if(_sudo_result EQUAL 0)
                        set(_sudo_ok TRUE)
                    endif()
                endif()

                if(_sudo_ok)
                    set(_kind "sudo")
                    set(_prefix "${_sudo_candidate};-n")
                elseif(_pkexec_candidate AND
                       (DEFINED ENV{DISPLAY} OR DEFINED ENV{WAYLAND_DISPLAY}))
                    set(_kind "pkexec")
                    set(_prefix "${_pkexec_candidate}")
                else()
                    set(_kind "none")
                endif()
            endif()
        endif()
    endif()

    set(${out_kind} "${_kind}" PARENT_SCOPE)
    set(${out_prefix} "${_prefix}" PARENT_SCOPE)
endfunction()

function(dff_require_privilege out_kind out_prefix manual_command)
    dff_privilege_prefix(_kind _prefix)
    if(_kind STREQUAL "none")
        message(FATAL_ERROR
            "Administrator access is needed to install the missing packages, "
            "and neither passwordless sudo nor pkexec is available.\n"
            "Run this command manually, then configure again:\n  ${manual_command}"
        )
    endif()
    set(${out_kind} "${_kind}" PARENT_SCOPE)
    set(${out_prefix} "${_prefix}" PARENT_SCOPE)
endfunction()

# ---------------------------------------------------------------------------
# 1. Check current state
# ---------------------------------------------------------------------------

dff_find_pkg_config()
dff_detect_gtkmm(GTKMM_FOUND GTKMM_PC GTKMM_VERSION)
dff_detect_boost(BOOST_FOUND)
dff_detect_opencv(OPENCV_FOUND OPENCV_PC OPENCV_VERSION)

if(DFF_DEPS_FORCE_MISSING)
    set(GTKMM_FOUND FALSE)
    set(BOOST_FOUND FALSE)
    set(OPENCV_FOUND FALSE)
endif()

set(MISSING "")
if(NOT PKG_CONFIG_EXECUTABLE)
    list(APPEND MISSING "pkg-config")
endif()
if(NOT GTKMM_FOUND)
    if(DFF_GTKMM_PREFERENCE STREQUAL "auto")
        list(APPEND MISSING "gtkmm development files (gtkmm-4.0 or gtkmm-3.0)")
    else()
        list(APPEND MISSING "gtkmm-${DFF_GTKMM_PREFERENCE}.0 development files")
    endif()
endif()
if(NOT BOOST_FOUND)
    list(APPEND MISSING "Boost headers (boost/version.hpp)")
endif()
if(NOT OPENCV_FOUND)
    list(APPEND MISSING "OpenCV 4 development files (opencv4)")
endif()

if(MISSING STREQUAL "")
    message(STATUS "Dependencies ready: ${GTKMM_PC} ${GTKMM_VERSION}; Boost headers; ${OPENCV_PC} ${OPENCV_VERSION}")
    return()
endif()

string(JOIN ", " MISSING_TEXT ${MISSING})
message(STATUS "Missing dependencies: ${MISSING_TEXT}")

if(NOT DFF_AUTO_INSTALL_DEPS)
    message(FATAL_ERROR
        "Automatic dependency installation is disabled.\n"
        "Install the missing packages (${MISSING_TEXT}), then configure again. "
        "You can also run CMake with -DDFF_AUTO_INSTALL_DEPS=ON."
    )
endif()

# ---------------------------------------------------------------------------
# 2. Choose the package manager and install
# ---------------------------------------------------------------------------

find_program(APT_GET_EXECUTABLE apt-get)
find_program(BREW_EXECUTABLE brew)
find_program(DNF_EXECUTABLE dnf)
find_program(PACMAN_EXECUTABLE pacman)
find_program(ZYPPER_EXECUTABLE zypper)
find_program(APK_EXECUTABLE apk)

if(APT_GET_EXECUTABLE)
    set(_gtkmm_pkg "libgtkmm-3.0-dev")
    if(DFF_GTKMM_PREFERENCE STREQUAL "4")
        set(_gtkmm_pkg "libgtkmm-4.0-dev")
    elseif(DFF_GTKMM_PREFERENCE STREQUAL "auto")
        find_program(APT_CACHE_EXECUTABLE apt-cache)
        if(APT_CACHE_EXECUTABLE)
            execute_process(
                COMMAND "${APT_CACHE_EXECUTABLE}" show libgtkmm-4.0-dev
                RESULT_VARIABLE _available
                OUTPUT_QUIET
                ERROR_QUIET
            )
            if(_available EQUAL 0)
                set(_gtkmm_pkg "libgtkmm-4.0-dev")
            endif()
        endif()
    endif()

    set(_manual "sudo apt-get update && sudo apt-get install -y --no-install-recommends build-essential pkg-config libboost-dev libopencv-dev ${_gtkmm_pkg}")
    dff_require_privilege(_priv_kind _priv_prefix "${_manual}")

    # pkexec and sudo run cmake -E env so apt never waits for an interactive prompt.
    if(_priv_kind STREQUAL "root")
        set(_apt_prefix "${CMAKE_COMMAND};-E;env;DEBIAN_FRONTEND=noninteractive")
    else()
        set(_apt_prefix ${_priv_prefix} "${CMAKE_COMMAND}" -E env DEBIAN_FRONTEND=noninteractive)
    endif()

    dff_run_checked(${_apt_prefix} "${APT_GET_EXECUTABLE}" update)
    dff_run_checked(${_apt_prefix} "${APT_GET_EXECUTABLE}" install -y --no-install-recommends
        build-essential pkg-config libboost-dev libopencv-dev ${_gtkmm_pkg}
    )

elseif(BREW_EXECUTABLE)
    set(_gtkmm_formula "gtkmm3")
    if(DFF_GTKMM_PREFERENCE STREQUAL "4")
        set(_gtkmm_formula "gtkmm4")
    elseif(DFF_GTKMM_PREFERENCE STREQUAL "auto")
        execute_process(
            COMMAND "${BREW_EXECUTABLE}" info --json=v2 gtkmm4
            RESULT_VARIABLE _available
            OUTPUT_QUIET
            ERROR_QUIET
        )
        if(_available EQUAL 0)
            set(_gtkmm_formula "gtkmm4")
        endif()
    endif()
    dff_run_checked("${BREW_EXECUTABLE}" install pkg-config boost opencv ${_gtkmm_formula})

elseif(DNF_EXECUTABLE)
    set(_gtkmm_pkg "gtkmm3.0-devel")
    if(DFF_GTKMM_PREFERENCE STREQUAL "4")
        set(_gtkmm_pkg "gtkmm4.0-devel")
    elseif(DFF_GTKMM_PREFERENCE STREQUAL "auto")
        execute_process(
            COMMAND "${DNF_EXECUTABLE}" info --quiet gtkmm4.0-devel
            RESULT_VARIABLE _available
            OUTPUT_QUIET
            ERROR_QUIET
        )
        if(_available EQUAL 0)
            set(_gtkmm_pkg "gtkmm4.0-devel")
        endif()
    endif()

    set(_manual "sudo dnf install -y gcc-c++ make pkgconf-pkg-config boost-devel opencv-devel ${_gtkmm_pkg}")
    dff_require_privilege(_priv_kind _priv_prefix "${_manual}")
    dff_run_checked(${_priv_prefix} "${DNF_EXECUTABLE}" install -y
        gcc-c++ make pkgconf-pkg-config boost-devel opencv-devel ${_gtkmm_pkg}
    )

elseif(PACMAN_EXECUTABLE)
    set(_gtkmm_pkg "gtkmm3")
    if(DFF_GTKMM_PREFERENCE STREQUAL "4")
        set(_gtkmm_pkg "gtkmm-4.0")
    elseif(DFF_GTKMM_PREFERENCE STREQUAL "auto")
        execute_process(
            COMMAND "${PACMAN_EXECUTABLE}" -Si gtkmm-4.0
            RESULT_VARIABLE _available
            OUTPUT_QUIET
            ERROR_QUIET
        )
        if(_available EQUAL 0)
            set(_gtkmm_pkg "gtkmm-4.0")
        endif()
    endif()

    set(_manual "sudo pacman -S --needed --noconfirm base-devel pkgconf boost opencv ${_gtkmm_pkg}")
    dff_require_privilege(_priv_kind _priv_prefix "${_manual}")
    dff_run_checked(${_priv_prefix} "${PACMAN_EXECUTABLE}" -S --needed --noconfirm
        base-devel pkgconf boost opencv ${_gtkmm_pkg}
    )

elseif(ZYPPER_EXECUTABLE)
    set(_gtkmm_pkg "gtkmm3-devel")
    if(DFF_GTKMM_PREFERENCE STREQUAL "4")
        set(_gtkmm_pkg "gtkmm4-devel")
    elseif(DFF_GTKMM_PREFERENCE STREQUAL "auto")
        execute_process(
            COMMAND "${ZYPPER_EXECUTABLE}" --non-interactive info gtkmm4-devel
            RESULT_VARIABLE _available
            OUTPUT_QUIET
            ERROR_QUIET
        )
        if(_available EQUAL 0)
            set(_gtkmm_pkg "gtkmm4-devel")
        endif()
    endif()

    set(_manual "sudo zypper --non-interactive install gcc-c++ make pkg-config boost-devel opencv-devel ${_gtkmm_pkg}")
    dff_require_privilege(_priv_kind _priv_prefix "${_manual}")
    dff_run_checked(${_priv_prefix} "${ZYPPER_EXECUTABLE}" --non-interactive install
        gcc-c++ make pkg-config boost-devel opencv-devel ${_gtkmm_pkg}
    )

elseif(APK_EXECUTABLE)
    set(_gtkmm_pkg "gtkmm4-dev")
    if(DFF_GTKMM_PREFERENCE STREQUAL "3")
        set(_gtkmm_pkg "gtkmm3-dev")
    elseif(DFF_GTKMM_PREFERENCE STREQUAL "auto")
        execute_process(
            COMMAND "${APK_EXECUTABLE}" search -x gtkmm4-dev
            RESULT_VARIABLE _available
            OUTPUT_VARIABLE _apk_output
            ERROR_QUIET
        )
        if(NOT _available EQUAL 0 OR _apk_output STREQUAL "")
            set(_gtkmm_pkg "gtkmm3-dev")
        endif()
    endif()

    set(_manual "sudo apk add --no-cache build-base pkgconf boost-dev opencv-dev ${_gtkmm_pkg}")
    dff_require_privilege(_priv_kind _priv_prefix "${_manual}")
    dff_run_checked(${_priv_prefix} "${APK_EXECUTABLE}" add --no-cache
        build-base pkgconf boost-dev opencv-dev ${_gtkmm_pkg}
    )

else()
    message(FATAL_ERROR
        "No supported package manager was found (apt-get, brew, dnf, pacman, "
        "zypper or apk).\n"
        "Install these dependencies manually, then configure again:\n"
        "  - pkg-config\n"
        "  - gtkmm 4 development files (preferred) or gtkmm 3 development files\n"
        "  - Boost development headers (Boost.Test included variant)\n"
        "  - OpenCV 4 development files (core, imgproc, imgcodecs, videoio)\n"
        "  - a C++17 compiler and CMake\n"
        "On Windows, use MSYS2 or vcpkg and pass their prefix with CMAKE_PREFIX_PATH."
    )
endif()

if(DFF_DEPS_DRY_RUN)
    message(STATUS "Dry run complete: no packages were installed.")
    return()
endif()

# ---------------------------------------------------------------------------
# 3. Verify the installation
# ---------------------------------------------------------------------------

message(STATUS "Package installation finished. Verifying dependencies...")
dff_find_pkg_config()
dff_detect_gtkmm(GTKMM_FOUND GTKMM_PC GTKMM_VERSION)
dff_detect_boost(BOOST_FOUND)
dff_detect_opencv(OPENCV_FOUND OPENCV_PC OPENCV_VERSION)

if(NOT GTKMM_FOUND OR NOT BOOST_FOUND OR NOT OPENCV_FOUND)
    message(FATAL_ERROR
        "The package manager finished, but gtkmm, Boost or OpenCV is still missing.\n"
        "Retry with -DDFF_GTKMM_PREFERENCE=3 if gtkmm 4 is not available for "
        "this distribution, or install the packages manually."
    )
endif()

message(STATUS "Dependencies ready: ${GTKMM_PC} ${GTKMM_VERSION}; Boost headers; ${OPENCV_PC} ${OPENCV_VERSION}")
