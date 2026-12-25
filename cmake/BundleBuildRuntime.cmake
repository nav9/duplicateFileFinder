# Runs after the build of dupli-gui on Linux. Copies the shared libraries that
# the executable needs (GTK, gtkmm, OpenCV and their helpers) into the build
# tree next to the executable, so build/<type>/bin/dupli-gui runs without
# system GTK or OpenCV packages. Core system libraries (C library and loader)
# are never copied.
#
# The executable uses RPATH "$ORIGIN:$ORIGIN/../lib/dupli-finder".

if(NOT CMAKE_HOST_UNIX OR CMAKE_HOST_APPLE)
    return()
endif()

if(NOT DEFINED DFF_EXE OR NOT DEFINED DFF_DEST)
    message(FATAL_ERROR "BundleBuildRuntime: DFF_EXE and DFF_DEST are required")
endif()
if(NOT EXISTS "${DFF_EXE}")
    return()
endif()

find_program(DFF_LDD_EXECUTABLE ldd)
if(NOT DFF_LDD_EXECUTABLE)
    message(STATUS "BundleBuildRuntime: ldd was not found; skipping library copy")
    return()
endif()

execute_process(
    COMMAND "${DFF_LDD_EXECUTABLE}" "${DFF_EXE}"
    OUTPUT_VARIABLE _ldd_output
    RESULT_VARIABLE _ldd_result
    ERROR_QUIET
)
if(NOT _ldd_result EQUAL 0)
    message(STATUS "BundleBuildRuntime: ldd failed; skipping library copy")
    return()
endif()

file(MAKE_DIRECTORY "${DFF_DEST}")

string(REPLACE "\n" ";" _lines "${_ldd_output}")
set(_copied 0)
foreach(_line IN LISTS _lines)
    if(_line MATCHES "^[ \t]*([^ \t]+) => (/[^ \t]+)")
        set(_name "${CMAKE_MATCH_1}")
        set(_path "${CMAKE_MATCH_2}")
        if(_name MATCHES "^(libc|libdl|libm|libpthread|librt|libresolv|libutil|ld-linux|libnsl|libanl|libBrokenLocale|libthread_db)\\.so")
            continue()
        endif()
        if(NOT EXISTS "${DFF_DEST}/${_name}")
            execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_path}" "${DFF_DEST}/${_name}")
            math(EXPR _copied "${_copied} + 1")
        endif()
    endif()
endforeach()

message(STATUS "Bundled ${_copied} runtime libraries into ${DFF_DEST}")
