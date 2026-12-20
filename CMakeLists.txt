cmake_minimum_required(VERSION 3.20)

# Boost 1.74 (Ubuntu 22.04) does not ship BoostConfig.cmake. Keep the module
# mode available so such systems can still find the Boost headers.
if(POLICY CMP0167)
    cmake_policy(SET CMP0167 OLD)
endif()

project(dupli_finder
    VERSION 0.1.0
    DESCRIPTION "Cross-platform duplicate file finder with a gtkmm GUI"
    LANGUAGES CXX
)

include(GNUInstallDirs)
include(CTest)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
set(DFF_ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Put every executable in <build>/bin, including for multi-config generators.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
foreach(_dff_config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_dff_config} "${CMAKE_BINARY_DIR}/bin")
endforeach()

option(DFF_AUTO_INSTALL_DEPS
    "Install missing gtkmm, Boost and build packages during CMake configure"
    ON
)
option(DFF_ENABLE_LEAK_CHECKS
    "Build test targets with AddressSanitizer, LeakSanitizer and UBSan (Linux, GCC/Clang)"
    ON
)
set(DFF_GTKMM_PREFERENCE "auto" CACHE STRING
    "gtkmm API version to use: auto (prefer 4, then 3), 4 or 3"
)
set_property(CACHE DFF_GTKMM_PREFERENCE PROPERTY STRINGS auto 4 3)

# Runs the dependency check/install script, then locates gtkmm and Boost.
include(Dependencies)

# ---------------------------------------------------------------------------
# Build helpers
# ---------------------------------------------------------------------------

function(dff_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
    endif()
endfunction()

function(dff_enable_sanitizers target)
    if(NOT DFF_ENABLE_LEAK_CHECKS)
        return()
    endif()
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        return()
    endif()
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(STATUS "Leak checks need GCC or Clang on Linux; ${target} is built without sanitizers")
        return()
    endif()

    # PRIVATE compile options instrument this target. PRIVATE link options are
    # used when the target is an executable. INTERFACE link options pass the
    # sanitizer runtime to an executable that links a checked static library.
    target_compile_options(${target} PRIVATE
        -fsanitize=address,undefined
        -fno-omit-frame-pointer
        -fno-sanitize-recover=all
        -g
    )
    target_link_options(${target} PRIVATE -fsanitize=address,undefined)
    target_link_options(${target} INTERFACE -fsanitize=address,undefined)
    target_compile_definitions(${target} PRIVATE DFF_SANITIZERS_ENABLED=1)
endfunction()

# ---------------------------------------------------------------------------
# Core library: navigation state and rotating file logger (no GTK dependency)
# ---------------------------------------------------------------------------

set(DFF_CORE_SOURCES
    "${DFF_ROOT_DIR}/src/core/app/app_controller.cpp"
    "${DFF_ROOT_DIR}/src/core/app/safe_action.cpp"
    "${DFF_ROOT_DIR}/src/core/filesystem/folder_selection.cpp"
    "${DFF_ROOT_DIR}/src/core/logging/rotating_file_logger.cpp"
)
set(DFF_CORE_HEADERS
    "${DFF_ROOT_DIR}/src/core/app/app_controller.hpp"
    "${DFF_ROOT_DIR}/src/core/app/safe_action.hpp"
    "${DFF_ROOT_DIR}/src/core/filesystem/folder_selection.hpp"
    "${DFF_ROOT_DIR}/src/core/logging/rotating_file_logger.hpp"
)

function(dff_configure_core target)
    add_library(${target} STATIC ${DFF_CORE_SOURCES} ${DFF_CORE_HEADERS})
    target_include_directories(${target} PUBLIC
        "$<BUILD_INTERFACE:${DFF_ROOT_DIR}/src>"
    )
    target_compile_features(${target} PUBLIC cxx_std_17)
    target_compile_definitions(${target} PUBLIC DFF_VERSION="${PROJECT_VERSION}")
    target_link_libraries(${target} PUBLIC Threads::Threads ${DFF_BOOST_TARGET})
    dff_set_warnings(${target})
endfunction()

# ---------------------------------------------------------------------------
# GUI library: reusable window and theme (also linked by the GUI tests)
# ---------------------------------------------------------------------------

set(DFF_GUI_SOURCES
    "${DFF_ROOT_DIR}/src/gui/folder_drop.cpp"
    "${DFF_ROOT_DIR}/src/gui/gtk_helpers.cpp"
    "${DFF_ROOT_DIR}/src/gui/main_window.cpp"
    "${DFF_ROOT_DIR}/src/gui/theme.cpp"
    "${DFF_ROOT_DIR}/src/gui/widgets/folder_picker.cpp"
)
set(DFF_GUI_HEADERS
    "${DFF_ROOT_DIR}/src/gui/folder_drop.hpp"
    "${DFF_ROOT_DIR}/src/gui/gtk_helpers.hpp"
    "${DFF_ROOT_DIR}/src/gui/main_window.hpp"
    "${DFF_ROOT_DIR}/src/gui/theme.hpp"
    "${DFF_ROOT_DIR}/src/gui/widgets/folder_picker.hpp"
)

function(dff_configure_gui target core_target)
    add_library(${target} STATIC ${DFF_GUI_SOURCES} ${DFF_GUI_HEADERS})
    target_include_directories(${target} PUBLIC
        "$<BUILD_INTERFACE:${DFF_ROOT_DIR}/src>"
    )
    target_compile_features(${target} PUBLIC cxx_std_17)
    target_compile_definitions(${target} PUBLIC DUPLI_GTKMM_MAJOR=${DFF_GTKMM_MAJOR})
    target_link_libraries(${target} PUBLIC ${core_target} ${DFF_GTKMM_TARGET})
    dff_set_warnings(${target})
endfunction()

# Application targets are never instrumented, so installed binaries are normal
# release/debug executables. The test targets use checked copies of the libraries.
dff_configure_core(dupli_core)
dff_configure_gui(dupli_gui dupli_core)

add_executable(dupli-gui "${DFF_ROOT_DIR}/src/gui/main.cpp")
target_link_libraries(dupli-gui PRIVATE dupli_gui)
dff_set_warnings(dupli-gui)

install(TARGETS dupli-gui
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    BUNDLE DESTINATION "."
)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
