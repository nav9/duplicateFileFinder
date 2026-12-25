# Test executables are built from checked copies of the libraries. This keeps
# the installed application free of sanitizer runtimes while every test run
# (Debug and Release) checks for leaks and undefined behaviour on Linux.

dff_configure_core(dupli_core_checked)
dff_enable_sanitizers(dupli_core_checked)

add_executable(dupli_core_tests
    test_app_controller.cpp
    test_blake3.cpp
    test_deduplicator.cpp
    test_file_preview.cpp
    test_image_hash.cpp
    test_image_scan.cpp
    test_webp_conversion.cpp
    test_file_transfer.cpp
    test_folder_selection.cpp
    test_media.cpp
    test_rotating_file_logger.cpp
    test_safe_action.cpp
    test_scanner.cpp
    test_sentence_processor.cpp
    test_settings.cpp
    test_workspace.cpp
)
target_link_libraries(dupli_core_tests PRIVATE dupli_core_checked)
target_include_directories(dupli_core_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
dff_set_warnings(dupli_core_tests)
dff_enable_sanitizers(dupli_core_tests)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # Boost.Test headers are large. Without this flag GCC prints a
    # variable-tracking size note and compiles the file a second time.
    target_compile_options(dupli_core_tests PRIVATE -fno-var-tracking-assignments)
endif()

dff_configure_core(dupli_core_gui_checked)
dff_enable_sanitizers(dupli_core_gui_checked)
dff_configure_gui(dupli_gui_checked dupli_core_gui_checked)
dff_enable_sanitizers(dupli_gui_checked)

add_executable(dupli_gui_tests test_gui.cpp)
target_link_libraries(dupli_gui_tests PRIVATE dupli_gui_checked)
target_include_directories(dupli_gui_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
dff_set_warnings(dupli_gui_tests)
dff_enable_sanitizers(dupli_gui_tests)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # The Boost.Test header is large. In Debug builds GCC otherwise prints a
    # variable-tracking size note and recompiles the whole file without it.
    target_compile_options(dupli_gui_tests PRIVATE -fno-var-tracking-assignments)
endif()

add_test(NAME dupli_core_tests COMMAND dupli_core_tests)
add_test(NAME dupli_gui_tests
    COMMAND "${CMAKE_COMMAND}"
        "-DDFF_TEST_EXECUTABLE=$<TARGET_FILE:dupli_gui_tests>"
        -P "${PROJECT_SOURCE_DIR}/cmake/RunGuiTest.cmake"
)

set(DFF_SANITIZER_ENV
    "ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:abort_on_error=0:strict_string_checks=1"
    "LSAN_OPTIONS=suppressions=${PROJECT_SOURCE_DIR}/tests/lsan.supp"
    "UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1"
)
set_tests_properties(dupli_core_tests dupli_gui_tests PROPERTIES
    LABELS "unit;leak"
    ENVIRONMENT "${DFF_SANITIZER_ENV}"
)

# Starts the real application target, lets it open its window, then closes it.
# This catches option parsing, application startup and theme setup errors that
# the widget-level GUI test cannot see.
add_test(NAME dupli_app_smoke_test
    COMMAND "${CMAKE_COMMAND}"
        "-DDFF_TEST_EXECUTABLE=$<TARGET_FILE:dupli-gui>"
        "-DDFF_TEST_ARGS=--smoke-test"
        -P "${PROJECT_SOURCE_DIR}/cmake/RunGuiTest.cmake"
)
set_tests_properties(dupli_app_smoke_test PROPERTIES
    LABELS "gui;smoke"
    ENVIRONMENT
        "XDG_STATE_HOME=${CMAKE_BINARY_DIR}/test-state"
        "XDG_DATA_HOME=${CMAKE_BINARY_DIR}/test-state/data"
        "XDG_CONFIG_HOME=${CMAKE_BINARY_DIR}/test-state/config"
    TIMEOUT 30
)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME menu_cli_tests
        COMMAND "${Python3_EXECUTABLE}" -m unittest discover
            -s "${CMAKE_CURRENT_SOURCE_DIR}"
            -p "test_menu.py"
            -v
    )
    set_tests_properties(menu_cli_tests PROPERTIES
        LABELS "unit;cli"
        ENVIRONMENT "PYTHONPATH=${PROJECT_SOURCE_DIR};PYTHONDONTWRITEBYTECODE=1"
    )
endif()

set(DFF_CHECK_DEPENDS dupli_core_tests dupli_gui_tests dupli-gui)
add_custom_target(check
    COMMAND "${CMAKE_CTEST_COMMAND}" --output-on-failure -C $<CONFIG>
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
    DEPENDS ${DFF_CHECK_DEPENDS}
    USES_TERMINAL
    VERBATIM
)
