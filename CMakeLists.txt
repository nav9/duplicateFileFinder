cmake_minimum_required(VERSION 3.20)

# Boost 1.74 (Ubuntu 22.04) does not ship BoostConfig.cmake. Keep the module
# mode available so such systems can still find the Boost headers.
if(POLICY CMP0167)
    cmake_policy(SET CMP0167 OLD)
endif()

project(dupli_finder
    VERSION 0.2.0
    DESCRIPTION "Cross-platform duplicate file finder with a gtkmm GUI"
    LANGUAGES C CXX
)

include(GNUInstallDirs)
include(CTest)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
set(DFF_ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Put every executable in <build>/bin, including for multi-config generators.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
foreach(_dff_config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_dff_config} "${CMAKE_BINARY_DIR}/bin")
endforeach()

option(DFF_AUTO_INSTALL_DEPS
    "Install missing gtkmm, Boost, OpenCV and build packages during CMake configure"
    ON
)
option(DFF_ENABLE_LEAK_CHECKS
    "Build test targets with AddressSanitizer, LeakSanitizer and UBSan (Linux, GCC/Clang)"
    ON
)
option(DFF_BUNDLE_RUNTIME_LIBS
    "Copy GTK and OpenCV shared libraries next to the installed executable (Linux)"
    ON
)
set(DFF_GTKMM_PREFERENCE "auto" CACHE STRING
    "gtkmm API version to use: auto (prefer 4, then 3), 4 or 3"
)
set_property(CACHE DFF_GTKMM_PREFERENCE PROPERTY STRINGS auto 4 3)

# Runs the dependency check/install script, then locates gtkmm, Boost and OpenCV.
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
# Vendored BLAKE3 (official portable C sources, linked statically)
# ---------------------------------------------------------------------------

set(DFF_BLAKE3_DIR "${DFF_ROOT_DIR}/third_party/blake3")
add_library(dupli_blake3 STATIC
    "${DFF_BLAKE3_DIR}/blake3.c"
    "${DFF_BLAKE3_DIR}/blake3_dispatch.c"
    "${DFF_BLAKE3_DIR}/blake3_portable.c"
    "${DFF_BLAKE3_DIR}/blake3.h"
    "${DFF_BLAKE3_DIR}/blake3_impl.h"
)
target_include_directories(dupli_blake3 PUBLIC "${DFF_BLAKE3_DIR}")
# Always use the portable code path. This avoids platform-specific assembly
# and makes the hash output identical on every machine.
target_compile_definitions(dupli_blake3 PUBLIC
    BLAKE3_NO_SSE2
    BLAKE3_NO_SSE41
    BLAKE3_NO_AVX2
    BLAKE3_NO_AVX512
    BLAKE3_NO_NEON
    BLAKE3_USE_NEON=0
)

# ---------------------------------------------------------------------------
# Core library: navigation, workspace storage, BLAKE3 scan, settings, OpenCV
# ---------------------------------------------------------------------------

set(DFF_CORE_SOURCES
    "${DFF_ROOT_DIR}/src/core/app/app_controller.cpp"
    "${DFF_ROOT_DIR}/src/core/app/safe_action.cpp"
    "${DFF_ROOT_DIR}/src/core/crypto/blake3_hash.cpp"
    "${DFF_ROOT_DIR}/src/core/dedup/deduplicator.cpp"
    "${DFF_ROOT_DIR}/src/core/image_hash/image_hash.cpp"
    "${DFF_ROOT_DIR}/src/core/image_hash/webp_conversion.cpp"
    "${DFF_ROOT_DIR}/src/core/filesystem/file_preview.cpp"
    "${DFF_ROOT_DIR}/src/core/filesystem/file_transfer.cpp"
    "${DFF_ROOT_DIR}/src/core/filesystem/folder_selection.cpp"
    "${DFF_ROOT_DIR}/src/core/logging/rotating_file_logger.cpp"
    "${DFF_ROOT_DIR}/src/core/sentences/sentence_processor.cpp"
    "${DFF_ROOT_DIR}/src/core/media/media_preview.cpp"
    "${DFF_ROOT_DIR}/src/core/scan/duplicate_scanner.cpp"
    "${DFF_ROOT_DIR}/src/core/settings/app_settings.cpp"
    "${DFF_ROOT_DIR}/src/core/workspace/workspace.cpp"
)
set(DFF_CORE_HEADERS
    "${DFF_ROOT_DIR}/src/core/app/app_controller.hpp"
    "${DFF_ROOT_DIR}/src/core/app/safe_action.hpp"
    "${DFF_ROOT_DIR}/src/core/crypto/blake3_hash.hpp"
    "${DFF_ROOT_DIR}/src/core/dedup/deduplicator.hpp"
    "${DFF_ROOT_DIR}/src/core/image_hash/image_hash.hpp"
    "${DFF_ROOT_DIR}/src/core/image_hash/webp_conversion.hpp"
    "${DFF_ROOT_DIR}/src/core/filesystem/file_preview.hpp"
    "${DFF_ROOT_DIR}/src/core/filesystem/file_transfer.hpp"
    "${DFF_ROOT_DIR}/src/core/filesystem/folder_selection.hpp"
    "${DFF_ROOT_DIR}/src/core/logging/rotating_file_logger.hpp"
    "${DFF_ROOT_DIR}/src/core/sentences/sentence_processor.hpp"
    "${DFF_ROOT_DIR}/src/core/media/media_preview.hpp"
    "${DFF_ROOT_DIR}/src/core/scan/duplicate_scanner.hpp"
    "${DFF_ROOT_DIR}/src/core/settings/app_settings.hpp"
    "${DFF_ROOT_DIR}/src/core/workspace/workspace.hpp"
)

function(dff_configure_core target)
    add_library(${target} STATIC ${DFF_CORE_SOURCES} ${DFF_CORE_HEADERS})
    target_include_directories(${target} PUBLIC
        "$<BUILD_INTERFACE:${DFF_ROOT_DIR}/src>"
    )
    if(DFF_OPENCV_INCLUDE_DIRS)
        target_include_directories(${target} SYSTEM PUBLIC ${DFF_OPENCV_INCLUDE_DIRS})
    endif()
    target_compile_features(${target} PUBLIC cxx_std_17)
    target_compile_definitions(${target} PUBLIC DFF_VERSION="${PROJECT_VERSION}")
    target_link_libraries(${target} PUBLIC
        Threads::Threads
        ${DFF_BOOST_TARGET}
        dupli_blake3
        ${DFF_OPENCV_TARGETS}
    )
    dff_set_warnings(${target})
endfunction()

# ---------------------------------------------------------------------------
# Application icon asset (embedded into the binary, also installed)
# ---------------------------------------------------------------------------

set(DFF_APP_ICON_NAME "org.duplifinder.DuplicateFileFinder")
set(DFF_APP_ICON_SVG "${DFF_ROOT_DIR}/assets/icons/${DFF_APP_ICON_NAME}.svg")
set(DFF_APP_ICON_HEADER "${CMAKE_BINARY_DIR}/generated/app_icon_svg.hpp")
add_custom_command(
    OUTPUT "${DFF_APP_ICON_HEADER}"
    COMMAND "${CMAKE_COMMAND}"
        "-DDFF_ASSET_FILE=${DFF_APP_ICON_SVG}"
        "-DDFF_ASSET_HEADER=${DFF_APP_ICON_HEADER}"
        -DDFF_ASSET_SYMBOL=appIconSvg_data
        -P "${DFF_ROOT_DIR}/cmake/EmbedAsset.cmake"
    DEPENDS "${DFF_APP_ICON_SVG}" "${DFF_ROOT_DIR}/cmake/EmbedAsset.cmake"
    COMMENT "Embedding application icon"
    VERBATIM
)
add_custom_target(dupli_icon_asset DEPENDS "${DFF_APP_ICON_HEADER}")

# ---------------------------------------------------------------------------
# GUI library: reusable window and theme (also linked by the GUI tests)
# ---------------------------------------------------------------------------

set(DFF_GUI_SOURCES
    "${DFF_ROOT_DIR}/src/gui/app_icon.cpp"
    "${DFF_ROOT_DIR}/src/gui/folder_drop.cpp"
    "${DFF_ROOT_DIR}/src/gui/gtk_helpers.cpp"
    "${DFF_ROOT_DIR}/src/gui/main_window.cpp"
    "${DFF_ROOT_DIR}/src/gui/theme.cpp"
    "${DFF_ROOT_DIR}/src/gui/widgets/folder_picker.cpp"
    "${DFF_ROOT_DIR}/src/gui/widgets/resize_grip.cpp"
    "${DFF_ROOT_DIR}/src/gui/widgets/results_view.cpp"
    "${DFF_ROOT_DIR}/src/gui/widgets/image_results_view.cpp"
    "${DFF_ROOT_DIR}/src/gui/widgets/scan_panel.cpp"
    "${DFF_ROOT_DIR}/src/gui/widgets/sentence_input.cpp"
)
set(DFF_GUI_HEADERS
    "${DFF_ROOT_DIR}/src/gui/app_icon.hpp"
    "${DFF_ROOT_DIR}/src/gui/folder_drop.hpp"
    "${DFF_ROOT_DIR}/src/gui/gtk_helpers.hpp"
    "${DFF_ROOT_DIR}/src/gui/main_window.hpp"
    "${DFF_ROOT_DIR}/src/gui/theme.hpp"
    "${DFF_ROOT_DIR}/src/gui/widgets/folder_picker.hpp"
    "${DFF_ROOT_DIR}/src/gui/widgets/resize_grip.hpp"
    "${DFF_ROOT_DIR}/src/gui/widgets/results_view.hpp"
    "${DFF_ROOT_DIR}/src/gui/widgets/image_results_view.hpp"
    "${DFF_ROOT_DIR}/src/gui/widgets/scan_panel.hpp"
    "${DFF_ROOT_DIR}/src/gui/widgets/sentence_input.hpp"
)

function(dff_configure_gui target core_target)
    add_library(${target} STATIC ${DFF_GUI_SOURCES} ${DFF_GUI_HEADERS})
    target_include_directories(${target} PUBLIC
        "$<BUILD_INTERFACE:${DFF_ROOT_DIR}/src>"
    )
    target_include_directories(${target} PRIVATE "${CMAKE_BINARY_DIR}/generated")
    add_dependencies(${target} dupli_icon_asset)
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

# Standalone packaging on Linux: all project code and BLAKE3 are static
# archives inside the executable, the C++ runtime is linked statically when
# the compiler supports it, and the installed executable looks for bundled
# GTK/OpenCV libraries next to itself.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    # --disable-new-dtags writes DT_RPATH (not DT_RUNPATH), so the $ORIGIN
    # library folder is also searched for transitive dependencies of the
    # bundled GTK/OpenCV libraries.
    target_link_options(dupli-gui PRIVATE
        -static-libgcc -static-libstdc++ -Wl,--disable-new-dtags)
    # Bundle the runtime libraries next to the built executable too, so
    # build/<type>/bin/dupli-gui runs without system GTK or OpenCV packages.
    add_custom_command(TARGET dupli-gui POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
            -DDFF_EXE=$<TARGET_FILE:dupli-gui>
            -DDFF_DEST=${CMAKE_BINARY_DIR}/lib/dupli-finder
            -P "${DFF_ROOT_DIR}/cmake/BundleBuildRuntime.cmake"
        COMMENT "Bundling runtime libraries next to dupli-gui"
        VERBATIM
    )
endif()
set_target_properties(dupli-gui PROPERTIES
    BUILD_RPATH "$ORIGIN;$ORIGIN/../${CMAKE_INSTALL_LIBDIR}/dupli-finder"
    INSTALL_RPATH "$ORIGIN;$ORIGIN/../${CMAKE_INSTALL_LIBDIR}/dupli-finder"
)

install(TARGETS dupli-gui
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    BUNDLE DESTINATION "."
)
# Desktop entry and icon theme file, so Linux panels show the app icon.
install(FILES "${DFF_APP_ICON_SVG}"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
)
install(FILES "${DFF_ROOT_DIR}/assets/${DFF_APP_ICON_NAME}.desktop"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/applications"
)
if(UNIX AND NOT APPLE AND DFF_BUNDLE_RUNTIME_LIBS)
    install(SCRIPT "${DFF_ROOT_DIR}/cmake/BundleRuntime.cmake")
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
