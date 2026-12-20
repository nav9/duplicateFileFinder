# Runs a GUI test executable. On Linux, xvfb-run is used when available so
# the test also works on machines without an active desktop session.
#
# Invoked by CTest:
#   cmake -DDFF_TEST_EXECUTABLE=/path/to/test [-DDFF_TEST_ARGS="--smoke-test"] \
#         -P RunGuiTest.cmake

if(NOT DEFINED DFF_TEST_EXECUTABLE)
    message(FATAL_ERROR "DFF_TEST_EXECUTABLE is not set")
endif()

set(_test_args "")
if(DEFINED DFF_TEST_ARGS AND NOT DFF_TEST_ARGS STREQUAL "")
    separate_arguments(_test_args UNIX_COMMAND "${DFF_TEST_ARGS}")
endif()

set(_command "${DFF_TEST_EXECUTABLE}" ${_test_args})
if(CMAKE_HOST_UNIX AND NOT CMAKE_HOST_APPLE)
    find_program(DFF_XVFB_RUN xvfb-run)
    if(DFF_XVFB_RUN)
        set(_command "${DFF_XVFB_RUN}" -a "${DFF_TEST_EXECUTABLE}" ${_test_args})
    endif()
endif()

execute_process(COMMAND ${_command} RESULT_VARIABLE _result)
if(NOT _result EQUAL 0)
    message(FATAL_ERROR "GUI test failed with exit code ${_result}")
endif()
