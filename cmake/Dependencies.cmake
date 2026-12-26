# Finds the required libraries. When DFF_AUTO_INSTALL_DEPS is ON, missing
# system packages are installed first by EnsureDependencies.cmake.

execute_process(
    COMMAND "${CMAKE_COMMAND}"
        "-DDFF_AUTO_INSTALL_DEPS=${DFF_AUTO_INSTALL_DEPS}"
        "-DDFF_GTKMM_PREFERENCE=${DFF_GTKMM_PREFERENCE}"
        "-DDFF_SYSTEM_NAME=${CMAKE_SYSTEM_NAME}"
        "-DDFF_CMAKE_PREFIX_PATH=${CMAKE_PREFIX_PATH}"
        -P "${CMAKE_CURRENT_LIST_DIR}/EnsureDependencies.cmake"
    RESULT_VARIABLE DFF_DEPS_RESULT
)
if(NOT DFF_DEPS_RESULT EQUAL 0)
    message(FATAL_ERROR
        "Dependency setup failed. See the messages above, install the missing "
        "packages manually, or run CMake again with -DDFF_AUTO_INSTALL_DEPS=ON."
    )
endif()

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
find_package(Boost 1.65 REQUIRED)

if(TARGET Boost::headers)
    set(DFF_BOOST_TARGET Boost::headers)
elseif(TARGET Boost::boost)
    set(DFF_BOOST_TARGET Boost::boost)
else()
    # Very old CMake/Boost combinations may not define imported targets.
    add_library(dff_boost_headers INTERFACE)
    target_include_directories(dff_boost_headers SYSTEM INTERFACE ${Boost_INCLUDE_DIRS})
    set(DFF_BOOST_TARGET dff_boost_headers)
endif()

# Folder drag-and-drop on gtkmm 4 uses Gtk::DropTarget with GDK_TYPE_FILE_LIST,
# which needs GTK 4.6 or newer.
if(DFF_GTKMM_PREFERENCE STREQUAL "4")
    pkg_check_modules(GTKMM4 REQUIRED IMPORTED_TARGET "gtkmm-4.0>=4.6")
    set(DFF_GTKMM_MAJOR 4)
    set(DFF_GTKMM_TARGET PkgConfig::GTKMM4)
    set(DFF_GTKMM_VERSION "${GTKMM4_VERSION}")
elseif(DFF_GTKMM_PREFERENCE STREQUAL "3")
    pkg_check_modules(GTKMM3 REQUIRED IMPORTED_TARGET gtkmm-3.0)
    set(DFF_GTKMM_MAJOR 3)
    set(DFF_GTKMM_TARGET PkgConfig::GTKMM3)
    set(DFF_GTKMM_VERSION "${GTKMM3_VERSION}")
else()
    pkg_check_modules(GTKMM4 QUIET IMPORTED_TARGET "gtkmm-4.0>=4.6")
    if(GTKMM4_FOUND)
        set(DFF_GTKMM_MAJOR 4)
        set(DFF_GTKMM_TARGET PkgConfig::GTKMM4)
        set(DFF_GTKMM_VERSION "${GTKMM4_VERSION}")
    else()
        pkg_check_modules(GTKMM3 REQUIRED IMPORTED_TARGET gtkmm-3.0)
        set(DFF_GTKMM_MAJOR 3)
        set(DFF_GTKMM_TARGET PkgConfig::GTKMM3)
        set(DFF_GTKMM_VERSION "${GTKMM3_VERSION}")
    endif()
endif()

message(STATUS "Using gtkmm ${DFF_GTKMM_VERSION} (gtkmm-${DFF_GTKMM_MAJOR}.0)")

# OpenCV provides image and video decoding for preview images.
find_package(OpenCV 4 QUIET COMPONENTS core imgproc imgcodecs videoio img_hash dnn text)
if(OpenCV_FOUND AND TARGET opencv_core AND TARGET opencv_img_hash)
    set(DFF_OPENCV_TARGETS opencv_core opencv_imgproc opencv_imgcodecs opencv_videoio opencv_img_hash)
    if(TARGET opencv_dnn)
        list(APPEND DFF_OPENCV_TARGETS opencv_dnn)
    endif()
    if(TARGET opencv_text)
        list(APPEND DFF_OPENCV_TARGETS opencv_text)
    endif()
    set(DFF_OPENCV_INCLUDE_DIRS "")
    set(DFF_OPENCV_VERSION "${OpenCV_VERSION}")
    message(STATUS "Using OpenCV ${DFF_OPENCV_VERSION} (CMake config)")
elseif(OpenCV_FOUND AND OpenCV_LIBS AND (OpenCV_LIBS MATCHES "img_hash" OR OpenCV_LIBS MATCHES "opencv_img_hash" OR NOT TARGET opencv_core))
    set(DFF_OPENCV_TARGETS ${OpenCV_LIBS})
    set(DFF_OPENCV_INCLUDE_DIRS ${OpenCV_INCLUDE_DIRS})
    set(DFF_OPENCV_VERSION "${OpenCV_VERSION}")
    message(STATUS "Using OpenCV ${DFF_OPENCV_VERSION} (CMake module)")
else()
    pkg_check_modules(OPENCV4 REQUIRED IMPORTED_TARGET opencv4)
    set(DFF_OPENCV_TARGETS PkgConfig::OPENCV4)
    set(DFF_OPENCV_INCLUDE_DIRS "")
    set(DFF_OPENCV_VERSION "${OPENCV4_VERSION}")
    message(STATUS "Using OpenCV ${DFF_OPENCV_VERSION} (pkg-config)")
endif()
