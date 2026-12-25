#!/usr/bin/env python3
"""Build menu for Duplicate File Finder.

Interactive use:
    python3 menu.py

Non-interactive use:
    python3 menu.py --build
    python3 menu.py --clean
    python3 menu.py --run [--smoke-test]
    python3 menu.py --install [--prefix PATH]
    python3 menu.py --switch
    python3 menu.py --config debug|release
    python3 menu.py --status

The selected build type is stored in .dff-menu.json in the project folder.
"""

from __future__ import annotations

import argparse
import json
import os
import shlex
import shutil
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Optional, Sequence

ROOT = Path(__file__).resolve().parent
STATE_FILE_NAME = ".dff-menu.json"
BUILD_TYPES = {"debug": "Debug", "release": "Release"}


class MenuError(RuntimeError):
    """A user-visible failure while running a menu action."""


@dataclass
class MenuState:
    build_type: str = "debug"


def normalize_build_type(value: object) -> str:
    """Return a valid build type. Unknown values fall back to debug."""
    if isinstance(value, str):
        lowered = value.strip().lower()
        if lowered in BUILD_TYPES:
            return lowered
    return "debug"


def load_state(path: Path) -> MenuState:
    """Load the saved state. A missing or damaged file gives the default state."""
    try:
        raw = json.loads(Path(path).read_text(encoding="utf-8"))
    except (FileNotFoundError, OSError, ValueError, TypeError):
        return MenuState()
    if not isinstance(raw, dict):
        return MenuState()
    return MenuState(normalize_build_type(raw.get("build_type")))


def save_state(state: MenuState, path: Path) -> None:
    """Write the state atomically so an interrupted write cannot corrupt it."""
    path = Path(path)
    temp_path = path.with_name(path.name + ".tmp")
    payload = json.dumps({"build_type": normalize_build_type(state.build_type)}, indent=2) + "\n"
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        temp_path.write_text(payload, encoding="utf-8")
        os.replace(temp_path, path)
    except OSError as exc:
        try:
            temp_path.unlink(missing_ok=True)
        except OSError:
            pass
        raise MenuError(f"Cannot save menu state to '{path}': {exc}") from exc


def toggle_build_type(build_type: str) -> str:
    return "release" if normalize_build_type(build_type) == "debug" else "debug"


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="menu.py",
        description="Build, test, run and install Duplicate File Finder.",
    )
    actions = parser.add_mutually_exclusive_group()
    actions.add_argument(
        "--build",
        action="store_true",
        help="configure, build, run all tests and memory-leak checks, then start the application",
    )
    actions.add_argument(
        "--clean",
        action="store_true",
        help="remove the build folder of the current build type",
    )
    actions.add_argument(
        "--run",
        action="store_true",
        help="run the application (build it first when it is missing)",
    )
    actions.add_argument(
        "--install",
        action="store_true",
        help="install the application (build it first when it is missing)",
    )
    actions.add_argument(
        "--switch",
        action="store_true",
        help="switch between debug and release build types",
    )
    actions.add_argument(
        "--status",
        action="store_true",
        help="show the current build type and paths",
    )
    parser.add_argument(
        "--config",
        choices=("debug", "release"),
        help="select the build type, then optionally run the chosen action",
    )
    parser.add_argument(
        "--prefix",
        help="install prefix for --install (default: build/<type>/install)",
    )
    parser.add_argument(
        "--smoke-test",
        action="store_true",
        help="with --run: open the window and close it automatically",
    )
    return parser


class Menu:
    """All menu actions. The command runner can be replaced in tests."""

    def __init__(
        self,
        root: Optional[Path] = None,
        state_path: Optional[Path] = None,
        state: Optional[MenuState] = None,
        runner: Optional[Callable[[Sequence[str]], None]] = None,
        output: Optional[Callable[[str], None]] = None,
    ) -> None:
        self.root = Path(root).resolve() if root is not None else ROOT
        self.state_path = Path(state_path) if state_path is not None else self.root / STATE_FILE_NAME
        self.state = state if state is not None else load_state(self.state_path)
        self._custom_runner = runner is not None
        self._runner = runner if runner is not None else self._default_runner
        self._output = output if output is not None else print

    # ------------------------------------------------------------------
    # Paths and commands
    # ------------------------------------------------------------------

    def say(self, message: str) -> None:
        self._output(message)

    def build_type(self) -> str:
        return normalize_build_type(self.state.build_type)

    def cmake_build_type(self) -> str:
        return BUILD_TYPES[self.build_type()]

    def build_dir(self) -> Path:
        return self.root / "build" / self.build_type()

    def executable_path(self) -> Path:
        name = "dupli-gui.exe" if os.name == "nt" else "dupli-gui"
        return self.build_dir() / "bin" / name

    def default_install_prefix(self) -> Path:
        return self.build_dir() / "install"

    def resolve_prefix(self, prefix: Optional[str] = None) -> Path:
        if prefix is None:
            return self.default_install_prefix().resolve()
        path = Path(prefix).expanduser()
        if not path.is_absolute():
            path = self.root / path
        return path.resolve()

    def configure_command(self) -> list[str]:
        return [
            "cmake",
            "-S",
            str(self.root),
            "-B",
            str(self.build_dir()),
            f"-DCMAKE_BUILD_TYPE={self.cmake_build_type()}",
            "-DDFF_AUTO_INSTALL_DEPS=ON",
            "-DDFF_ENABLE_LEAK_CHECKS=ON",
        ]

    def build_command(self) -> list[str]:
        return [
            "cmake",
            "--build",
            str(self.build_dir()),
            "--config",
            self.cmake_build_type(),
            "--parallel",
        ]

    def test_command(self) -> list[str]:
        return [
            "ctest",
            "--test-dir",
            str(self.build_dir()),
            "--output-on-failure",
            "-C",
            self.cmake_build_type(),
        ]

    def install_command(self, prefix: Optional[str] = None) -> list[str]:
        return [
            "cmake",
            "--install",
            str(self.build_dir()),
            "--config",
            self.cmake_build_type(),
            "--prefix",
            str(self.resolve_prefix(prefix)),
        ]

    # ------------------------------------------------------------------
    # Running commands
    # ------------------------------------------------------------------

    def _default_runner(self, command: Sequence[str]) -> None:
        try:
            completed = subprocess.run(command, cwd=str(self.root), check=False)
        except OSError as exc:
            raise MenuError(f"Cannot run '{command[0]}': {exc}") from exc
        if completed.returncode != 0:
            raise MenuError(
                f"Command failed with exit code {completed.returncode}: {shlex.join(command)}"
            )

    def _run(self, command: Sequence[str]) -> None:
        try:
            self._runner(command)
        except MenuError:
            raise
        except OSError as exc:
            raise MenuError(f"Cannot run '{command[0]}': {exc}") from exc

    def _require_tool(self, name: str) -> None:
        if self._custom_runner:
            return
        if shutil.which(name) is None:
            raise MenuError(f"Required program '{name}' was not found in PATH.")

    # ------------------------------------------------------------------
    # Actions
    # ------------------------------------------------------------------

    def build(self, run_after_build: bool = True) -> None:
        """Configure, build, run tests plus memory-leak checks, then run the app."""
        self._require_tool("cmake")
        self._require_tool("ctest")

        self.say(
            f"Building the {self.build_type()} configuration "
            f"({self.cmake_build_type()})..."
        )
        self._run(self.configure_command())
        self._run(self.build_command())

        self.say("Running tests and memory-leak checks...")
        try:
            self._run(self.test_command())
        except MenuError as exc:
            raise MenuError(f"Build finished, but tests failed. {exc}") from exc

        self.say(
            f"Build, tests and memory-leak checks passed ({self.build_type()}, "
            f"{self.cmake_build_type()})."
        )
        if run_after_build:
            if not self.executable_path().exists():
                raise MenuError(
                    f"Build finished, but the executable was not found: '{self.executable_path()}'"
                )
            self.run()

    def clean(self) -> bool:
        """Remove the selected build folder. Returns True when something was removed."""
        target = self.build_dir()
        build_root = (self.root / "build").resolve()
        try:
            resolved = target.resolve()
        except OSError as exc:
            raise MenuError(f"Cannot resolve build folder '{target}': {exc}") from exc

        # Safety check: only a direct child of this project's build folder may be removed.
        if resolved.parent != build_root or resolved.name not in BUILD_TYPES:
            raise MenuError(f"Refusing to clean unexpected path: '{resolved}'")

        if not target.exists():
            self.say(f"The {self.build_type()} build folder is already clean.")
            return False

        try:
            if target.is_symlink() or target.is_file():
                target.unlink()
            else:
                shutil.rmtree(target)
        except OSError as exc:
            raise MenuError(f"Cannot clean '{target}': {exc}") from exc

        self.say(f"Cleaned the {self.build_type()} build folder: {target}")
        return True

    def run(self, extra_args: Optional[Sequence[str]] = None) -> None:
        """Run the application. Build it first when the executable is missing."""
        executable = self.executable_path()
        if not executable.exists():
            self.say(f"Executable not found. Building {self.build_type()} first...")
            self.build(run_after_build=False)

        command = [str(executable), *(extra_args or ())]
        self.say(f"Running {cmd_text(command)}")
        self._run(command)

    def install(self, prefix: Optional[str] = None) -> Path:
        """Install the application. Build it first when the executable is missing."""
        if not self.executable_path().exists():
            self.say(f"Executable not found. Building {self.build_type()} first...")
            self.build(run_after_build=False)

        command = self.install_command(prefix)
        self._run(command)
        destination = self.resolve_prefix(prefix)
        self.say(f"Installed dupli-gui to: {destination}")
        return destination

    def switch_build_type(self) -> str:
        self.state.build_type = toggle_build_type(self.build_type())
        save_state(self.state, self.state_path)
        new_type = self.build_type()
        self.say(f"Build type switched to {new_type} ({self.cmake_build_type()}).")
        return new_type

    def set_build_type(self, build_type: str) -> str:
        self.state.build_type = normalize_build_type(build_type)
        save_state(self.state, self.state_path)
        self.say(f"Build type set to {self.build_type()} ({self.cmake_build_type()}).")
        return self.build_type()

    def print_status(self) -> None:
        executable = self.executable_path()
        state_text = "built" if executable.exists() else "not built"
        self.say(f"Build type:   {self.build_type()} ({self.cmake_build_type()})")
        self.say(f"Build folder: {self.build_dir()}")
        self.say(f"Executable:   {executable} ({state_text})")
        self.say(f"Install path: {self.default_install_prefix()}")
        self.say(f"State file:   {self.state_path}")

    # ------------------------------------------------------------------
    # Interactive menu
    # ------------------------------------------------------------------

    def interactive(self) -> int:
        self.say("Duplicate File Finder - Project menu")
        while True:
            self.say("")
            self.say(
                f"Current build type: {self.build_type()} ({self.cmake_build_type()})"
            )
            self.say("  1. Build    (compile, run tests, then start dupli-gui)")
            self.say(f"  2. Clean    (remove the {self.build_type()} build folder)")
            self.say(f"  3. Run      (start dupli-gui in {self.build_type()} mode)")
            self.say("  4. Install  (copy dupli-gui to an install prefix)")
            self.say(
                "  5. Switch build type (debug <-> release) "
                f"- current: {self.cmake_build_type()}"
            )
            self.say("  6. Exit")

            try:
                choice = input("Choose an option: ").strip().lower()
            except (EOFError, KeyboardInterrupt):
                self.say("")
                return 130

            try:
                if choice in ("1", "b", "build"):
                    self.build()
                elif choice in ("2", "c", "clean"):
                    self.clean()
                elif choice in ("3", "r", "run"):
                    self.run()
                elif choice in ("4", "i", "install"):
                    default_prefix = str(self.default_install_prefix())
                    try:
                        entered = input(f"Install prefix [{default_prefix}]: ").strip()
                    except (EOFError, KeyboardInterrupt):
                        self.say("")
                        return 130
                    self.install(entered or None)
                elif choice in ("5", "s", "switch"):
                    self.switch_build_type()
                elif choice in ("6", "q", "exit", "0"):
                    self.say("Goodbye.")
                    return 0
                else:
                    self.say("Invalid choice. Enter a number from 1 to 6.")
            except MenuError as exc:
                self.say(f"Error: {exc}")


def cmd_text(command: Sequence[str]) -> str:
    return shlex.join(str(part) for part in command)


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)

    if args.prefix is not None and not args.install:
        parser.error("--prefix can only be used with --install")
    if args.smoke_test and not args.run:
        parser.error("--smoke-test can only be used with --run")
    if args.config is not None and args.switch:
        parser.error("--config cannot be combined with --switch")

    menu = Menu()
    try:
        if args.switch:
            menu.switch_build_type()
            return 0
        if args.status:
            menu.print_status()
            return 0
        if args.config is not None:
            menu.set_build_type(args.config)
        if args.build:
            menu.build()
        elif args.clean:
            menu.clean()
        elif args.run:
            menu.run(["--smoke-test"] if args.smoke_test else [])
        elif args.install:
            menu.install(args.prefix)
        elif args.config is None:
            return menu.interactive()
        return 0
    except MenuError as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("\nCancelled.", file=sys.stderr)
        return 130


if __name__ == "__main__":
    sys.exit(main())
