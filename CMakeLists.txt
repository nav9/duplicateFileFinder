cmake_minimum_required(VERSION 3.16)
project(DuplicateManager VERSION 0.1.0 LANGUAGES C CXX)

# The core/CLI/tests must build without wxWidgets; the GUI is an optional
# add-on that is only configured when wxWidgets is actually discoverable.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

enable_testing()

find_package(Threads REQUIRED)

# Warnings are applied per project target (never globally) so that the vendored
# BLAKE3 C/assembly sources are not forced through our C++ warning policy.
function(dupli_enable_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
endfunction()

# BLAKE3 is vendored in-tree (pinned 1.5.0) so builds are reproducible and work
# offline. It must be added before any target links against it.
add_subdirectory(third_party/blake3)

add_subdirectory(src)
add_subdirectory(tests)

# GUI is optional and isolated: nothing outside src/gui may depend on wxWidgets.
find_package(wxWidgets QUIET COMPONENTS core base)
if(wxWidgets_FOUND)
    # OpenCV supplies image decoding (including WebP), resizing, PNG encoding,
    # and video frame decoding for the GUI. Prefer a system install; fall back
    # to the vendored unpacked Linux libraries in third_party/opencv when
    # OpenCV is not installed system wide (so the application still builds on
    # machines without root access).
    find_package(OpenCV QUIET COMPONENTS core imgproc imgcodecs videoio)
    set(DUPLI_OPENCV_TARGETS "")
    if(NOT OpenCV_FOUND)
        find_path(DUPLI_OPENCV_INCLUDE_DIR opencv2/core.hpp
                  PATHS ${CMAKE_SOURCE_DIR}/third_party/opencv/include NO_DEFAULT_PATH)
        find_library(DUPLI_OPENCV_CORE_LIB NAMES libopencv_core.so.4.5d opencv_core
                     PATHS ${CMAKE_SOURCE_DIR}/third_party/opencv/lib NO_DEFAULT_PATH)
        find_library(DUPLI_OPENCV_IMGPROC_LIB NAMES libopencv_imgproc.so.4.5d opencv_imgproc
                     PATHS ${CMAKE_SOURCE_DIR}/third_party/opencv/lib NO_DEFAULT_PATH)
        find_library(DUPLI_OPENCV_IMGCODECS_LIB NAMES libopencv_imgcodecs.so.4.5d opencv_imgcodecs
                     PATHS ${CMAKE_SOURCE_DIR}/third_party/opencv/lib NO_DEFAULT_PATH)
        find_library(DUPLI_OPENCV_VIDEOIO_LIB NAMES libopencv_videoio.so.4.5d opencv_videoio
                     PATHS ${CMAKE_SOURCE_DIR}/third_party/opencv/lib NO_DEFAULT_PATH)
        if(DUPLI_OPENCV_INCLUDE_DIR AND DUPLI_OPENCV_CORE_LIB AND
           DUPLI_OPENCV_IMGPROC_LIB AND DUPLI_OPENCV_IMGCODECS_LIB AND
           DUPLI_OPENCV_VIDEOIO_LIB)
            add_library(dupli_opencv_core SHARED IMPORTED)
            set_target_properties(dupli_opencv_core PROPERTIES
                IMPORTED_LOCATION "${DUPLI_OPENCV_CORE_LIB}"
                INTERFACE_INCLUDE_DIRECTORIES "${DUPLI_OPENCV_INCLUDE_DIR}")
            add_library(dupli_opencv_imgproc SHARED IMPORTED)
            set_target_properties(dupli_opencv_imgproc PROPERTIES
                IMPORTED_LOCATION "${DUPLI_OPENCV_IMGPROC_LIB}"
                INTERFACE_LINK_LIBRARIES dupli_opencv_core
                INTERFACE_INCLUDE_DIRECTORIES "${DUPLI_OPENCV_INCLUDE_DIR}")
            add_library(dupli_opencv_imgcodecs SHARED IMPORTED)
            set_target_properties(dupli_opencv_imgcodecs PROPERTIES
                IMPORTED_LOCATION "${DUPLI_OPENCV_IMGCODECS_LIB}"
                INTERFACE_LINK_LIBRARIES "dupli_opencv_imgproc;dupli_opencv_core"
                INTERFACE_INCLUDE_DIRECTORIES "${DUPLI_OPENCV_INCLUDE_DIR}")
            add_library(dupli_opencv_videoio SHARED IMPORTED)
            set_target_properties(dupli_opencv_videoio PROPERTIES
                IMPORTED_LOCATION "${DUPLI_OPENCV_VIDEOIO_LIB}"
                INTERFACE_LINK_LIBRARIES "dupli_opencv_imgcodecs;dupli_opencv_imgproc;dupli_opencv_core"
                INTERFACE_INCLUDE_DIRECTORIES "${DUPLI_OPENCV_INCLUDE_DIR}")
            set(DUPLI_OPENCV_TARGETS dupli_opencv_videoio dupli_opencv_imgcodecs
                dupli_opencv_imgproc dupli_opencv_core)
            set(OpenCV_FOUND TRUE)
            message(STATUS "OpenCV found in third_party/opencv")
        endif()
    endif()
    include(${wxWidgets_USE_FILE})
    add_subdirectory(src/gui)
    message(STATUS "wxWidgets found: GUI target dupli_gui will be built")
else()
    message(STATUS "wxWidgets not found: GUI target dupli_gui is skipped")
endif()

# --- Install rules (used by `menu.py` option 6) -----------------------------
include(GNUInstallDirs)
install(TARGETS dupli_cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(wxWidgets_FOUND)
    install(TARGETS dupli_gui RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

# --- Application icon and Linux launcher ------------------------------------
# A taskbar panel takes the running window's icon from the window itself (set in
# the frame from the embedded XPM), but a *pinned* launcher and the application
# menu use the desktop entry and the installed SVG. Installing both is what makes
# the icon appear consistently on Linux panels rather than as a generic square.
if(UNIX AND NOT APPLE)
    install(FILES ${CMAKE_SOURCE_DIR}/data/dupli.svg
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
    install(FILES ${CMAKE_SOURCE_DIR}/data/dupli_gui.desktop
            DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
endif()

# CPack produces an OS-appropriate archive without requiring elevation.
set(CPACK_PACKAGE_NAME "dupli")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Cross-platform duplicate and unique file manager")
set(CPACK_PACKAGE_CONTACT "dupli maintainers <dupli@localhost>")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "dupli maintainers <dupli@localhost>")
if(WIN32)
    set(CPACK_GENERATOR "ZIP")
elseif(APPLE)
    set(CPACK_GENERATOR "TGZ")
else()
    set(CPACK_GENERATOR "TGZ;DEB")
    set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
endif()
include(CPack)
