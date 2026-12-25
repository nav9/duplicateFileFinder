# Duplicate File Finder

A C++17 desktop application with a gtkmm GUI for Linux (with source support
for other platforms where gtkmm, Boost and OpenCV are available). It stores its
working state in workspaces in the user data folder of the operating system.

Current features:

- **Dark theme by default.** Settings has a **Dark theme / Light theme** switch.
  The choice is saved and applied again on the next start.
- **Main screen** shows:
  - saved workspaces with name, type, creation time, last-used time, status and
    scan counts, each with **Continue**, **Rename**, **Delete**
  - **Find duplicate files** (duplicate finding workspace)
  - **Find unique sentences** (unique sentence workspace; search placeholder)
  - **Image perceptual duplicate finding** (image duplicate workspace; search
    placeholder with an OpenCV image/video preview)
  - **Settings**
  - The top bar has small **Home** and **Back** icon buttons and the window
    close button.
- **Compact interface:** small text, buttons, margins and icons.
- **Bounded resizable window:** the window stays inside the monitor workarea.
  A draggable handle at the lower right resizes the window. Any page that is
  larger than the window gets horizontal and vertical scrollbars.
- **Duplicate results screen:** when a search finishes, the app opens the
  results screen automatically. Each chosen folder has its own column of
  nested folder accordions. A folder shows its own duplicate and unique file
  counts and the totals in its subfolders. Drag a column separator sideways
  to change column widths. Click a folder to switch its column to the files in
  that folder, then use **Folders** to return to the accordions. Clicking a
  duplicate file or folder highlights and scrolls its copies in other columns
  into line. The active separator shows copy and move icon buttons that copy
  or move the selected item to the other column. Each copy or move hashes"
  the source before the operation and the destination afterwards. A transfer
  succeeds only when both hashes match. If a copy or move fails, a modal lists
  each failed item and the reason, with icon buttons that open the source or
  destination folder in the operating system file manager. Columns and pages
  have horizontal and vertical scrollbars when content overflows.
- **Duplicate search with BLAKE3 (multi-threaded):**
  - folder screen: choose one or more folders by browsing or by drag-and-drop
  - **Start search** opens the separate search screen. **Back** returns to the
    folder screen while the search keeps running or stays paused. The button
    on the folder screen changes to **Next** and returns to the search screen.
  - while a search runs or is paused, adding or removing folders on the folder
    screen updates the scan: removed folders stop at once and new folders are
    searched. The results contain only the current folder list.
  - the search finds all folders and files, then hashes files in
    parallel with a pool of worker threads. The thread count comes from the
    number of usable CPUs (`std::thread::hardware_concurrency`).
  - the scan checks the usable CPUs and the GPU devices known to OpenCV. BLAKE3
    hashing runs on CPU threads in this build, so GPUs are detected and shown
    but do not run hash code.
  - each file is hashed with BLAKE3 of its contents. Folders are hashed
    bottom-up with BLAKE3 of their sorted tree entries and child hashes.
    Independent folder subtrees hash in parallel.
  - each worker thread keeps its own progress (items done and current path).
    The scan panel shows the worker threads, CPU cores, GPU count and the
    items done by each thread.
  - **Pause** makes every worker stop at the next checkpoint (inside large
    files too). **Resume** continues the same hash state without errors.
    **Stop** wakes paused workers and joins all threads before the results are
    saved.
  - stores every hash, the folder tree, duplicate flags and folder properties in
    the workspace (`scan.tsv`)
  - live progress bar, files and folders found per searched folder, items
    hashed, remaining-time estimate, duplicate file and duplicate folder counts
  - duplicate flags are assigned in stable node order, so the saved result is
    the same for any worker thread count
  - folder property detection marks folders that must stay together: Git/VCS
    folders, HTML folders with resource folders, macOS application bundles,
    software projects, game projects, creative and media projects, build trees
    and package trees
- **OpenCV** (core, imgproc, imgcodecs, videoio) is linked for image and video
  previews. The image page can show an image or the first frame of a video.
- **Standalone Linux build:** all project code and BLAKE3 are static archives
  inside the executable, `libstdc++` and `libgcc` are linked statically, and
  `cmake --install` copies the needed GTK/OpenCV shared libraries next to the
  installed executable with an `$ORIGIN` runtime path.
- Exception handling, a thread-safe rotating file logger, a CMake build with
  automatic dependency installation, tests, memory-leak checks, and `menu.py`.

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
| Install | Installs `dupli-gui` to an install prefix and bundles its runtime libraries; builds and checks it first when needed |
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

## Workspaces and stored state

Workspaces are stored in the user data folder of the operating system:

| Platform | Workspace folder |
| --- | --- |
| Linux | `$XDG_DATA_HOME/dupli-finder/workspaces` or `~/.local/share/dupli-finder/workspaces` |
| macOS | `~/Library/Application Support/DupliFinder/workspaces` |
| Windows | `%LOCALAPPDATA%/DupliFinder/workspaces` |

Each workspace has its own folder:

- `workspace.meta` — name, type, created time, last-used time, status, selected
  folders and final scan counts.
- `scan.tsv` — one line per file and folder: kind, path, BLAKE3 hash, size,
  duplicate flag, folder property tags and atomic flag.

The theme setting is saved in `settings.conf` next to the `workspaces` folder.
Starting a search option creates a new workspace immediately. Continuing a
workspace restores its folders and scan results. Deleting or renaming a
workspace changes the folder on disk right away.

## Automatic dependency installation

CMake runs `cmake/EnsureDependencies.cmake` during configuration. It checks for:

- `pkg-config`
- gtkmm 4 development files (preferred, version 4.6 or newer), with gtkmm 3
  as a fallback
- Boost headers (Boost.Test header-only variant)
- OpenCV 4 development files (`opencv4`)
- a C++17 compiler and CMake (CMake is already running)

When `DFF_AUTO_INSTALL_DEPS=ON` (the default) and something is missing, CMake
uses the platform package manager:

| Platform | Package manager | Packages |
| --- | --- | --- |
| Debian, Ubuntu, Linux Mint | `apt-get` | `build-essential pkg-config libboost-dev libopencv-dev libgtkmm-4.0-dev` (or `libgtkmm-3.0-dev` when gtkmm 4 is not in the repositories) |
| Fedora | `dnf` | `gcc-c++ make pkgconf-pkg-config boost-devel opencv-devel gtkmm4.0-devel` (or `gtkmm3.0-devel`) |
| Arch Linux | `pacman` | `base-devel pkgconf boost opencv gtkmm-4.0` (or `gtkmm3`) |
| openSUSE | `zypper` | `gcc-c++ make pkg-config boost-devel opencv-devel gtkmm4-devel` (or `gtkmm3-devel`) |
| Alpine Linux | `apk` | `build-base pkgconf boost-dev opencv-dev gtkmm4-dev` (or `gtkmm3-dev`) |
| macOS | Homebrew | `pkg-config boost opencv gtkmm4` (or `gtkmm3`) |

Notes:

- On Linux, installing packages needs administrator rights. CMake first tries
  passwordless `sudo -n`. If that is not available, it tries `pkexec`, which
  shows the normal desktop password prompt. If neither works, CMake stops and
  prints the exact command to run manually.
- On Windows, install gtkmm, Boost and OpenCV with MSYS2 or vcpkg first, then
  pass that prefix to CMake with `-DCMAKE_PREFIX_PATH=...`. Automatic package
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

# Install to a prefix and bundle runtime libraries
cmake --install build/debug --config Debug --prefix "$PWD/build/debug/install"
```

The executable is always placed in `build/<type>/bin/dupli-gui`
(`dupli-gui.exe` on Windows).

### Standalone Linux build

- Project libraries (`dupli_core`, `dupli_gui`, `dupli_blake3`) are static
  archives linked into `dupli-gui`. BLAKE3 is the official portable C source in
  `third_party/blake3`, compiled with the portable code path.
- `libstdc++` and `libgcc` are linked statically with
  `-static-libstdc++ -static-libgcc`.
- `cmake --install` runs `cmake/BundleRuntime.cmake`. On Linux it copies the
  shared libraries needed by the executable (GTK, gtkmm, OpenCV, GStreamer,
  cairo, pango and helpers) into `<prefix>/lib/dupli-finder`. The installed
  executable has the runtime path `$ORIGIN:$ORIGIN/../lib/dupli-finder`, so the
  installed folder runs without system GTK/OpenCV packages. Set
  `-DDFF_BUNDLE_RUNTIME_LIBS=OFF` to skip the copy.
- The C library and dynamic loader are not copied. GTK's own system modules
  (for example input methods or GStreamer codec plugins) still come from the
  system.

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
| `dupli_core_tests` | Page state and all navigation paths (including results page and Back), file copy/move transfer with hash verification, folder selection validation, safe action exception handling, logger validation/rotation/concurrency, BLAKE3 known vectors and incremental hashing, workspace create/save/load/list/rename/delete/touch and OS default folder, settings default dark and persistence, duplicate scanner hashing/tree/duplicates/progress/stop/pause, hardware detection, multi-threaded scan results equal to single-thread results, worker thread progress, pause/resume and stop of all worker threads, folder property detection (Git, HTML resources, `.app`, projects, games), scan record file round trip, OpenCV image preview loading and scaling |
| `dupli_gui_tests` | The real gtkmm window and buttons: required labels, dark theme default, light/dark Settings toggle and saving, Header Home button on every page, close buttons, workspace list with type/created/last-used, Continue restoring folders after a restart, Rename and Delete, duplicate scan end-to-end with progress panel and saved hashes, pause/resume/stop, results screen columns, folder counts, file view, duplicate highlight, copy/move buttons, hash verification, failure modal with folder-open icon buttons, resize grip, scrollbars and window screen limits, image page preview option, folder picker browse/drag-and-drop/remove, logger writes, theme loading |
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

`tests/lsan.supp` contains narrow suppressions for one-time allocations inside
external libraries: the fontconfig cache and a 16 KiB GLib/GStreamer type table
allocated in a library constructor when OpenCV videoio loads GStreamer. Add a
suppression only for a confirmed one-time allocation inside a system library;
leaks in project code must never be suppressed.

## Project layout

```text
CMakeLists.txt                    top-level build, static links, OpenCV and bundling
cmake/
  Dependencies.cmake              finds gtkmm, Boost and OpenCV
  EnsureDependencies.cmake        checks and installs missing packages (incl. OpenCV)
  BundleRuntime.cmake             copies GTK/OpenCV libraries next to installed exe
  RunGuiTest.cmake                runs GUI tests (uses xvfb-run on Linux)
menu.py                           interactive/CLI project menu
third_party/blake3/               vendored official BLAKE3 C sources
src/
  core/
    app/app_controller.*          page state, navigation, observers
    app/safe_action.*             shared exception-safe callback runner
    crypto/blake3_hash.*          BLAKE3 hashing wrapper and hex helpers
    filesystem/folder_selection.* validated folder list model
    logging/rotating_file_logger.* rotating, thread-safe file logger
    media/media_preview.*         OpenCV image/video first-frame loader
    scan/duplicate_scanner.*      discovery, multi-threaded BLAKE3 tree hashes,
                                  duplicate counts, folder properties, hardware
                                  detection, per-thread progress, pause/stop,
                                  scan file I/O
    settings/app_settings.*       dark/light theme setting
    workspace/workspace.*         workspace storage in the OS user data folder
  gui/
    folder_drop.*                 converts dropped URI lists to local paths
    gtk_helpers.*                 shared gtkmm 3 / gtkmm 4 compatibility helpers
    main.cpp                      application entry point and CLI options
    main_window.*                 window, home workspace list, pages, scan thread
    theme.*                       dark/light GTK CSS provider
    widgets/folder_picker.*       reusable browse / drag-and-drop folder widget
    widgets/scan_panel.*          reusable progress, ETA, duplicate and pause/stop panel
tests/
  test_app_controller.cpp
  test_blake3.cpp
  test_folder_selection.cpp
  test_media.cpp
  test_rotating_file_logger.cpp
  test_safe_action.cpp
  test_scanner.cpp
  test_settings.cpp
  test_workspace.cpp
  test_gui.cpp
  test_menu.py
  test_support/temp_directory.hpp
  lsan.supp
```

## Design and C++ practices

- **Reusable components:** `FolderSelection`, `gui::FolderPicker`,
  `gui::ScanPanel`, `Blake3Hasher`, `DuplicateScanner`, `WorkspaceStore`,
  `AppSettings`, `loadMediaPreview`, `runSafely()` and `gui/gtk_helpers.*` are
  shared pieces used by `MainWindow` and tests.
- **State pattern:** `AppController` owns the current `Page` and the rules for
  moving between pages. `MainWindow` only reacts to the state.
- **Observer pattern:** `MainWindow` registers a callback with `AppController`.
  The controller notifies it after a page change, and the window updates the
  `Gtk::Stack`. Removing an observer during a callback is safe.
- **Facade:** `MainWindow` hides the GTK widget structure, workspace list and
  background scan thread. `menu.py` hides the CMake/CTest details.
- **Dependency injection and RAII:** the logger, controller, workspace store
  and settings are passed into the window by reference. Workspace and settings
  folders can be injected for tests. No owning raw pointers are used; the scan
  thread and timers are stopped and joined in the destructor.
- **Memory-safe containers:** `std::array`, `std::vector`, `std::string`,
  `std::string_view`, `std::filesystem::path`, `std::unique_ptr`,
  `std::optional`, and scoped locks. Worker threads always join before a scan
  returns or throws, and the GUI stops and joins the scan thread in its
  destructor. The scanner test suite is also clean under ThreadSanitizer.
- **Exception handling:** file and workspace failures throw `std::runtime_error`
  or `std::invalid_argument`. GUI callbacks run through `runSafely()`, and the
  scan thread catches all exceptions and reports them to the panel and logger.
- **Tests:** Boost.Test (header-only included variant) for C++ tests and
  `unittest` for `menu.py`.

## Current limits

- Unique-sentence search is not implemented yet.
- Image perceptual duplicate search is not implemented yet; the page creates an
  image workspace and provides an OpenCV image/video preview.
- Duplicate detection only finds and records duplicate hashes; moving or
  deleting duplicate files is not implemented yet.
- Drag-and-drop is wired to real GTK drop events, but the tests exercise the
  URI conversion and shared add path directly; a real drag gesture from a
  desktop file manager was not tested.
- The gtkmm 4 code path has not been compiled or tested. Folder drag-and-drop
  on gtkmm 4 requires GTK 4.6 or newer.
- The standalone install copies shared libraries into the install folder; it is
  not a single-file executable because system GTK/gtkmm static archives are not
  available in the test distribution. The installed program was smoke-tested
  from its install prefix.
- The GUI test needs an X11 or XWayland display; on Linux CI, install `xvfb` if
  no desktop is available.
