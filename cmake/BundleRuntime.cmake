# Runs during "cmake --install" on Linux. Copies the shared libraries that the
# installed executable needs (GTK, gtkmm, OpenCV and their helpers) into the
# install prefix, so the installed folder is self-contained. Core system
# libraries (C library and loader) are never copied.
#
# The executable uses RPATH "$ORIGIN/../lib/dupli-finder" to find these files.

if(NOT CMAKE_HOST_UNIX OR CMAKE_HOST_APPLE)
    return()
endif()

set(_root "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}")
set(_exe "${_root}/bin/dupli-gui")
if(NOT EXISTS "${_exe}")
    message(STATUS "BundleRuntime: ${_exe} not found; skipping library copy")
    return()
endif()

find_program(DFF_LDD_EXECUTABLE ldd)
if(NOT DFF_LDD_EXECUTABLE)
    message(STATUS "BundleRuntime: ldd was not found; skipping library copy")
    return()
endif()

execute_process(
    COMMAND "${DFF_LDD_EXECUTABLE}" "${_exe}"
    OUTPUT_VARIABLE _ldd_output
    RESULT_VARIABLE _ldd_result
    ERROR_QUIET
)
if(NOT _ldd_result EQUAL 0)
    message(STATUS "BundleRuntime: ldd failed; skipping library copy")
    return()
endif()

set(_dest "${_root}/lib/dupli-finder")
file(MAKE_DIRECTORY "${_dest}")

string(REPLACE "\n" ";" _lines "${_ldd_output}")
set(_copied 0)
foreach(_line IN LISTS _lines)
    if(_line MATCHES "^[ \t]*([^ \t]+) => (/[^ \t]+)")
        set(_name "${CMAKE_MATCH_1}")
        set(_path "${CMAKE_MATCH_2}")
        if(_name MATCHES "^(libc|libdl|libm|libpthread|librt|libresolv|libutil|ld-linux|libnsl|libanl|libBrokenLocale|libthread_db)\\.so")
            continue()
        endif()
        if(NOT EXISTS "${_dest}/${_name}")
            execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_path}" "${_dest}/${_name}")
            math(EXPR _copied "${_copied} + 1")
        endif()
    endif()
endforeach()

message(STATUS "Bundled ${_copied} runtime libraries into ${_dest}")
