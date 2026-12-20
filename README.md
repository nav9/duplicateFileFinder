# Duplicate File Finder

A cross-platform C++17 desktop application scaffold with a gtkmm GUI. It is
designed for Linux first, and the source and CMake files also support other
platforms where gtkmm, Boost and a C++17 compiler are available.

The application contains the project foundation and the folder selection step
for duplicate-file search:

- A resizable main window with three choices on the home page:
  - **Find duplicate files**
  - **Find unique sentences**
  - **Settings**
- The **Find duplicate files** page lets the user choose one or more folders by
  browsing or by dragging folders onto the drop area. Selected folders are
  listed with a **Remove** button, and the selection is kept when moving
  between pages. These are the folders the duplicate search will use.
- Placeholder pages for **Find unique sentences** and **Settings**, each with a
  **Back** button.
- Reusable components shared across the application: the folder selection
  model, folder picker widget, safe callback runner, and gtkmm compatibility
  helpers.
- Exception handling, a thread-safe rotating file logger, a CMake build with
  automatic dependency installation, tests, memory-leak checks, and `menu.py`.

Duplicate-file detection and unique-sentence handling are **not implemented
yet**. The duplicate-files page currently stops after folder selection.

## Quick start

```bash
python3 menu.py
```

The menu has these options:

| Option | What it does |
| --- | --- |
| Build | Configures, compiles, then runs all tests and memory-leak checks for the current build type |
| Clean | Removes `build/<type>` for the current build type only |
| Run | Starts `dupli-gui`; builds and checks it first when the executable is missing |
| Install | Installs `dupli-gui` to an install prefix; builds and checks it first when needed |
| Switch build type | Switches between `debug` and `release` and saves the choice |
| Exit | Leaves the menu |

The build type is saved in `.dff-menu.json` (ignored by Git). Debug is the
default. The same actions are available without the interactive menu:

```bash
python3 menu.py --build
python3 menu.py --clean
python3 menu.py --run
python3 menu.py --run --smoke-test     # open the window, then close it automatically
python3 menu.py --install              # prefix: build/<type>/install
python3 menu.py --install --prefix "$HOME/.local"
python3 menu.py --switch
python3 menu.py --config release --build
python3 menu.py --status
```

`Build` in the menu runs CMake configure, the compiler, and CTest. It succeeds
only when all tests and leak checks pass.

## Automatic dependency installation

CMake runs `cmake/EnsureDependencies.cmake` during configuration. It checks for:

- `pkg-config`
- gtkmm 4 development files (preferred, version 4.6 or newer), with gtkmm 3
  as a fallback
- Boost headers (Boost.Test header-only variant)
- a C++17 compiler and CMake (CMake is already running)

When `DFF_AUTO_INSTALL_DEPS=ON` (the default) and something is missing, CMake
uses the platform package manager:

| Platform | Package manager | Packages |
| --- | --- | --- |
| Debian, Ubuntu, Linux Mint | `apt-get` | `build-essential pkg-config libboost-dev libgtkmm-4.0-dev` (or `libgtkmm-3.0-dev` when gtkmm 4 is not in the repositories) |
| Fedora | `dnf` | `gcc-c++ make pkgconf-pkg-config boost-devel gtkmm4.0-devel` (or `gtkmm3.0-devel`) |
| Arch Linux | `pacman` | `base-devel pkgconf boost gtkmm-4.0` (or `gtkmm3`) |
| openSUSE | `zypper` | `gcc-c++ make pkg-config boost-devel gtkmm4-devel` (or `gtkmm3-devel`) |
| Alpine Linux | `apk` | `build-base pkgconf boost-dev gtkmm4-dev` (or `gtkmm3-dev`) |
| macOS | Homebrew | `pkg-config boost gtkmm4` (or `gtkmm3`) |

Notes:

- On Linux, installing packages needs administrator rights. CMake first tries
  passwordless `sudo -n`. If that is not available, it tries `pkexec`, which
  shows the normal desktop password prompt. If neither works, CMake stops and
  prints the exact command to run manually.
- On Windows, install gtkmm and Boost with MSYS2 or vcpkg first, then pass that
  prefix to CMake with `-DCMAKE_PREFIX_PATH=...`. Automatic package
  installation is not provided for Windows.
- `DFF_GTKMM_PREFERENCE` can be `auto` (default), `4` or `3`. Use `3` to force
  gtkmm 3, for example on a system that only offers gtkmm 3.
- To disable automatic installation and only check for the libraries:

  ```bash
  cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug -DDFF_AUTO_INSTALL_DEPS=OFF
  ```

- CMake selects gtkmm 4.6+ when available. The GUI source has a shared
  compatibility helper (`src/gui/gtk_helpers.*`) for the gtkmm 3 and gtkmm 4
  APIs. The project was compiled and tested with gtkmm 3.24.5 because gtkmm 4
  was not available in the test distribution's repositories; the gtkmm 4 code
  path has not been compiled or tested.

## Manual build, test and install

The commands below match what `menu.py` runs.

```bash
# Configure (installs missing packages first)
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug \
  -DDFF_AUTO_INSTALL_DEPS=ON -DDFF_ENABLE_LEAK_CHECKS=ON

# Compile
cmake --build build/debug --config Debug --parallel

# Run all tests and leak checks
ctest --test-dir build/debug --output-on-failure -C Debug

# Or compile and run all checks in one command
cmake --build build/debug --target check --parallel

# Run the application
./build/debug/bin/dupli-gui

# Install to a prefix
cmake --install build/debug --config Debug --prefix "$PWD/build/debug/install"
```

The executable is always placed in `build/<type>/bin/dupli-gui`
(`dupli-gui.exe` on Windows).

The application supports `--help`, `--version`, and `--smoke-test`. Logs are
written to the user's state directory on Linux
(`$XDG_STATE_HOME/dupli-finder/logs` or `~/.local/state/dupli-finder/logs`),
`~/Library/Logs/DupliFinder` on macOS, and `%LOCALAPPDATA%/DupliFinder/logs` on
Windows. If that folder cannot be used, the application falls back to the
system temporary directory. The active log rotates at 1 MiB and keeps five
older files by default.

## Tests and memory-leak checks

All tests are registered with CTest:

| Test | What it covers |
| --- | --- |
| `dupli_core_tests` | Page state, all navigation paths, Back behaviour, observers, invalid pages, folder selection validation, de-duplication, removal and clearing, safe action exception handling, logger validation, log levels, newline sanitising, rotation, retention limits, oversized lines, append mode, concurrent writes |
| `dupli_gui_tests` | The real gtkmm window and buttons: the three required labels, each page opening, Back returning home, the Back button visibility, placeholder text, the folder picker layout, browse dialog creation and cancel/empty accept, adding and removing folders through the shared path, empty-state and feedback updates, drag-and-drop URI conversion, selection kept across pages, logger writes on navigation, theme loading |
| `dupli_app_smoke_test` | Starts the real `dupli-gui --smoke-test` executable, opens the main window and closes it again; covers option parsing, application startup and theme setup |
| `menu_cli_tests` | `menu.py` state handling, clean/build/run/install/switch actions, build-before-run/install, invalid input, option validation and command construction |

The GUI tests are run through `xvfb-run` when it is available on Linux, so they
do not need an open desktop session.

Leak checking is integrated into the normal test run:

- `DFF_ENABLE_LEAK_CHECKS=ON` by default. On Linux with GCC or Clang, the test
  executables and checked copies of the libraries are compiled with
  **AddressSanitizer, LeakSanitizer and UndefinedBehaviorSanitizer**
  (`-fsanitize=address,undefined`, `-fno-sanitize-recover=all`).
- This applies to both Debug and Release test builds. The application targets
  installed by CMake are **not** instrumented, so normal binaries do not need
  sanitizer runtimes.
- CTest sets `ASAN_OPTIONS=detect_leaks=1:halt_on_error=1` and
  `UBSAN_OPTIONS=halt_on_error=1` for the tests. A leak or undefined behaviour
  makes the test fail, and therefore makes `menu.py --build` fail.
- On non-Linux platforms or non-GCC/Clang compilers, the sanitizer flags are
  skipped; the tests still run normally.

`tests/lsan.supp` contains one narrow suppression for the fontconfig cache
(`leak:libfontconfig.so`), which GTK creates during startup and keeps for the
process lifetime. Add another suppression only for a confirmed one-time
allocation inside a system library; leaks in project code should never be
suppressed.

## Project layout

```text
CMakeLists.txt                    top-level build
cmake/
  Dependencies.cmake              finds packages after dependency setup
  EnsureDependencies.cmake        checks and installs missing packages
  RunGuiTest.cmake                runs the GUI test (uses xvfb-run on Linux)
menu.py                           interactive/CLI project menu
src/
  core/
    app/app_controller.*          page state, navigation, observers
    app/safe_action.*             shared exception-safe callback runner
    filesystem/folder_selection.* reusable validated folder list model
    logging/rotating_file_logger.* rotating, thread-safe file logger
  gui/
    folder_drop.*                 converts dropped URI lists to local paths
    gtk_helpers.*                 shared gtkmm 3 / gtkmm 4 compatibility helpers
    main.cpp                      application entry point and CLI options
    main_window.*                 Gtk::ApplicationWindow and Gtk::Stack pages
    theme.*                       GTK CSS provider
    widgets/folder_picker.*       reusable browse / drag-and-drop folder widget
tests/
  test_app_controller.cpp
  test_folder_selection.cpp
  test_rotating_file_logger.cpp
  test_safe_action.cpp
  test_gui.cpp
  test_menu.py
  test_support/temp_directory.hpp
  lsan.supp
```

## Design and C++ practices

- **Reusable components:** `FolderSelection` validates and de-duplicates
  folder input without any GUI dependency. `gui::FolderPicker` turns that model
  into a browse/drag-and-drop screen and is used by `MainWindow` as the
  duplicate-files page. `gui::pathsFromUriList()` converts drag-and-drop URI
  lists, `gui/gtk_helpers.*` holds the shared gtkmm compatibility and layout
  helpers, and `dupli::runSafely()` wraps callbacks for both the window and the
  picker.
- **State pattern:** `AppController` owns the current `Page` and the rules for
  moving between pages. `MainWindow` only reacts to the state.
- **Observer pattern:** `MainWindow` registers a callback with `AppController`.
  The controller notifies it after a page change, and the window updates the
  `Gtk::Stack`. Removing an observer during a callback is safe.
- **Facade:** `MainWindow` hides the GTK widget structure behind simple
  navigation events. `menu.py` hides the CMake/CTest details behind six
  operations.
- **Dependency injection and RAII:** the logger and controller are passed into
  the window by reference. The logger owns its file through `std::ofstream`;
  tests use an RAII temporary directory. No owning raw pointers are used.
- **Memory-safe containers:** `std::array`, `std::vector`, `std::string`,
  `std::string_view`, `std::filesystem::path`, `std::unique_ptr`, and scoped
  locks. GTK widget ownership stays inside gtkmm containers and C++ members.
- **Exception handling:** invalid logger options throw `std::invalid_argument`;
  file and directory failures throw `std::runtime_error`. `log()` is `noexcept`
  and reports failures to `std::cerr` and `lastError()` instead of terminating
  the GUI. GUI callbacks and drag-and-drop handlers run through the shared
  `runSafely()` helper or catch their errors, and `main()` catches all startup
  errors.
- **Logging:** one line per event, local timestamp, level and message. Carriage
  returns and newlines in messages are written as visible `\r` and `\n` escapes
  so a message cannot forge a second log entry. Writes are mutex-protected and
  flushed immediately.
- **Tests:** Boost.Test (header-only included variant) for C++ tests and
  `unittest` for `menu.py`. Tests cover success paths, invalid input, boundary
  sizes, and rotation limits.

## Current limits

- Duplicate-file detection and removal are not implemented; the duplicate-files
  page currently only collects the folders to search.
- Unique-sentence search is not implemented.
- The Settings page only contains a placeholder.
- Drag-and-drop is wired to real GTK drop events, but the tests exercise the
  URI conversion and shared add path directly; a real drag gesture from a
  desktop file manager was not tested.
- The gtkmm 4 code path has not been compiled or tested. Folder drag-and-drop
  on gtkmm 4 requires GTK 4.6 or newer.
- The GUI test needs an X11 or XWayland display; on Linux CI, install `xvfb` if
  no desktop is available.
