"""Tests for menu.py. Run with: python3 -m unittest discover -s tests -p test_menu.py"""

from __future__ import annotations

import io
import json
import os
import tempfile
import unittest
from contextlib import redirect_stderr
from pathlib import Path
from unittest import mock

import menu


class RecordingRunner:
    """Fake command runner that records commands and can fail on request."""

    def __init__(self, root: Path, create_executable: bool = False, fail_when=None):
        self.root = root
        self.calls: list[list[str]] = []
        self.create_executable = create_executable
        self.fail_when = fail_when

    def __call__(self, command):
        parts = [str(part) for part in command]
        self.calls.append(parts)
        if self.fail_when is not None and self.fail_when(parts):
            raise menu.MenuError("simulated command failure")
        if self.create_executable and parts[:2] == ["cmake", "--build"]:
            executable = Path(parts[2]) / "bin" / ("dupli-gui.exe" if os.name == "nt" else "dupli-gui")
            executable.parent.mkdir(parents=True, exist_ok=True)
            executable.write_text("", encoding="utf-8")


def make_executable(root: Path, build_type: str = "debug") -> Path:
    executable = root / "build" / build_type / "bin" / (
        "dupli-gui.exe" if os.name == "nt" else "dupli-gui"
    )
    executable.parent.mkdir(parents=True, exist_ok=True)
    executable.write_text("", encoding="utf-8")
    return executable


class MenuTestCase(unittest.TestCase):
    def setUp(self):
        self._temp = tempfile.TemporaryDirectory(prefix="dupli-menu-test-")
        self.addCleanup(self._temp.cleanup)
        self.root = Path(self._temp.name).resolve()
        self.messages: list[str] = []

    def new_menu(self, build_type="debug", runner=None, state_path=None):
        if runner is None:
            runner = RecordingRunner(self.root)
        state = menu.MenuState(build_type)
        instance = menu.Menu(
            root=self.root,
            state_path=state_path if state_path is not None else self.root / ".dff-menu.json",
            state=state,
            runner=runner,
            output=self.messages.append,
        )
        return instance, runner

    # ------------------------------------------------------------------
    # State
    # ------------------------------------------------------------------

    def test_missing_state_defaults_to_debug(self):
        state_path = self.root / ".dff-menu.json"
        self.assertEqual(menu.load_state(state_path).build_type, "debug")

    def test_state_loads_saved_release_value(self):
        state_path = self.root / ".dff-menu.json"
        state_path.write_text(json.dumps({"build_type": "release"}), encoding="utf-8")
        self.assertEqual(menu.load_state(state_path).build_type, "release")

    def test_damaged_or_unknown_state_falls_back_to_debug(self):
        state_path = self.root / ".dff-menu.json"
        for content in ("not json", "[]", "null", '{"build_type": 5}', '{"build_type": "fast"}', ""):
            state_path.write_text(content, encoding="utf-8")
            self.assertEqual(menu.load_state(state_path).build_type, "debug", content)

    def test_save_state_is_atomic_and_round_trips(self):
        state_path = self.root / "nested" / "state.json"
        menu.save_state(menu.MenuState("release"), state_path)
        self.assertEqual(menu.load_state(state_path).build_type, "release")
        self.assertEqual(json.loads(state_path.read_text(encoding="utf-8")), {"build_type": "release"})
        self.assertFalse(state_path.with_name(state_path.name + ".tmp").exists())

    def test_save_state_normalizes_invalid_value(self):
        state_path = self.root / "state.json"
        menu.save_state(menu.MenuState("invalid"), state_path)
        self.assertEqual(json.loads(state_path.read_text(encoding="utf-8")), {"build_type": "debug"})

    def test_toggle_build_type(self):
        self.assertEqual(menu.toggle_build_type("debug"), "release")
        self.assertEqual(menu.toggle_build_type("release"), "debug")
        self.assertEqual(menu.toggle_build_type("unknown"), "release")

    def test_switch_build_type_saves_state(self):
        instance, _ = self.new_menu()
        self.assertEqual(instance.switch_build_type(), "release")
        self.assertEqual(menu.load_state(instance.state_path).build_type, "release")
        self.assertEqual(instance.switch_build_type(), "debug")
        self.assertEqual(menu.load_state(instance.state_path).build_type, "debug")
        self.assertTrue(any("switched to release" in message for message in self.messages))

    # ------------------------------------------------------------------
    # Commands and build
    # ------------------------------------------------------------------

    def test_debug_configure_build_and_test_commands(self):
        runner = RecordingRunner(self.root, create_executable=True)
        instance, _ = self.new_menu("debug", runner=runner)
        instance.build()

        build_dir = str(self.root / "build" / "debug")
        self.assertEqual(len(runner.calls), 4)
        configure, build, test, run_app = runner.calls

        self.assertEqual(configure[:4], ["cmake", "-S", str(self.root), "-B"])
        self.assertEqual(configure[4], build_dir)
        self.assertIn("-DCMAKE_BUILD_TYPE=Debug", configure)
        self.assertIn("-DDFF_AUTO_INSTALL_DEPS=ON", configure)
        self.assertIn("-DDFF_ENABLE_LEAK_CHECKS=ON", configure)

        self.assertEqual(build[:4], ["cmake", "--build", build_dir, "--config"])
        self.assertEqual(build[4], "Debug")
        self.assertIn("--parallel", build)

        self.assertEqual(test[:4], ["ctest", "--test-dir", build_dir, "--output-on-failure"])
        self.assertEqual(test[-2:], ["-C", "Debug"])
        self.assertEqual(run_app, [str(instance.executable_path())])

    def test_release_build_uses_release_folder_and_flags(self):
        runner = RecordingRunner(self.root, create_executable=True)
        instance, _ = self.new_menu("release", runner=runner)
        instance.build()

        configure, build, test = runner.calls[:3]
        self.assertEqual(runner.calls[3], [str(instance.executable_path())])
        self.assertIn(str(self.root / "build" / "release"), configure)
        self.assertIn("-DCMAKE_BUILD_TYPE=Release", configure)
        self.assertIn("Release", build)
        self.assertEqual(test[-2:], ["-C", "Release"])

    def test_build_reports_test_failure(self):
        runner = RecordingRunner(self.root, fail_when=lambda command: command[0] == "ctest")
        instance, _ = self.new_menu(runner=runner)
        with self.assertRaises(menu.MenuError) as context:
            instance.build()
        self.assertIn("tests failed", str(context.exception))
        self.assertEqual(len(runner.calls), 3)
        self.assertFalse(any("checks passed" in message for message in self.messages))

    def test_build_creates_executable_through_runner(self):
        runner = RecordingRunner(self.root, create_executable=True)
        instance, _ = self.new_menu(runner=runner)
        instance.build()
        self.assertTrue(instance.executable_path().exists())
        self.assertEqual(runner.calls[-1], [str(instance.executable_path())])

    def test_build_stops_run_when_executable_is_missing(self):
        instance, runner = self.new_menu()
        with self.assertRaises(menu.MenuError) as context:
            instance.build()
        self.assertIn("executable was not found", str(context.exception))
        self.assertEqual(len(runner.calls), 3)

    def test_clean_removes_only_selected_build_folder(self):
        debug_file = self.root / "build" / "debug" / "file.txt"
        release_file = self.root / "build" / "release" / "file.txt"
        keep_file = self.root / "keep.txt"
        for path in (debug_file, release_file, keep_file):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("x", encoding="utf-8")

        instance, runner = self.new_menu("debug")
        self.assertTrue(instance.clean())
        self.assertFalse((self.root / "build" / "debug").exists())
        self.assertTrue(release_file.exists())
        self.assertTrue(keep_file.exists())
        self.assertEqual(runner.calls, [])

        self.assertFalse(instance.clean())
        self.assertTrue(any("already clean" in message for message in self.messages))

    def test_run_builds_when_executable_is_missing_then_runs_it(self):
        runner = RecordingRunner(self.root, create_executable=True)
        instance, _ = self.new_menu(runner=runner)
        instance.run(["--smoke-test"])

        self.assertEqual(len(runner.calls), 4)
        self.assertEqual(runner.calls[-1], [str(instance.executable_path()), "--smoke-test"])

    def test_run_does_not_build_when_executable_exists(self):
        executable = make_executable(self.root)
        instance, runner = self.new_menu()
        instance.run()

        self.assertEqual(runner.calls, [[str(executable)]])

    def test_install_uses_default_prefix_and_builds_when_needed(self):
        runner = RecordingRunner(self.root, create_executable=True)
        instance, _ = self.new_menu(runner=runner)
        destination = instance.install()

        self.assertEqual(destination, (self.root / "build" / "debug" / "install").resolve())
        self.assertEqual(len(runner.calls), 4)
        self.assertEqual(
            runner.calls[-1],
            [
                "cmake",
                "--install",
                str(self.root / "build" / "debug"),
                "--config",
                "Debug",
                "--prefix",
                str(destination),
            ],
        )

    def test_install_accepts_relative_and_absolute_prefixes(self):
        make_executable(self.root, "release")
        instance, runner = self.new_menu("release")
        relative = instance.install("dist/app")
        self.assertEqual(relative, (self.root / "dist" / "app").resolve())

        absolute_path = self.root / "absolute" / "place"
        absolute = instance.install(str(absolute_path))
        self.assertEqual(absolute, absolute_path.resolve())
        self.assertEqual(runner.calls[-2][-1], str(relative))
        self.assertEqual(runner.calls[-1][-1], str(absolute))
        self.assertTrue(all("Release" in call for call in runner.calls[-2:]))

    # ------------------------------------------------------------------
    # Interactive menu
    # ------------------------------------------------------------------

    def test_interactive_exit(self):
        instance, runner = self.new_menu()
        with mock.patch("builtins.input", side_effect=["6"]):
            self.assertEqual(instance.interactive(), 0)
        self.assertEqual(runner.calls, [])
        self.assertEqual(self.messages[-1], "Goodbye.")

    def test_interactive_invalid_choice_does_not_exit(self):
        instance, _ = self.new_menu()
        with mock.patch("builtins.input", side_effect=["banana", "6"]):
            self.assertEqual(instance.interactive(), 0)
        self.assertTrue(any("Invalid choice" in message for message in self.messages))

    def test_interactive_switch_then_exit(self):
        instance, _ = self.new_menu()
        with mock.patch("builtins.input", side_effect=["5", "6"]):
            self.assertEqual(instance.interactive(), 0)
        self.assertEqual(instance.build_type(), "release")
        self.assertEqual(menu.load_state(instance.state_path).build_type, "release")

    def test_interactive_switch_line_shows_current_build_type(self):
        for build_type, expected in (("debug", "Debug"), ("release", "Release")):
            with self.subTest(build_type=build_type):
                self.messages.clear()
                instance, _ = self.new_menu(build_type)
                with mock.patch("builtins.input", side_effect=["6"]):
                    self.assertEqual(instance.interactive(), 0)
                switch_lines = [
                    message for message in self.messages
                    if "Switch build type (debug <-> release)" in message
                ]
                self.assertEqual(len(switch_lines), 1)
                self.assertIn(f"current: {expected}", switch_lines[0])

    def test_interactive_build_then_exit(self):
        runner = RecordingRunner(self.root, create_executable=True)
        instance, _ = self.new_menu(runner=runner)
        with mock.patch("builtins.input", side_effect=["1", "6"]):
            self.assertEqual(instance.interactive(), 0)
        self.assertEqual(len(runner.calls), 4)
        self.assertEqual(runner.calls[-1], [str(instance.executable_path())])

    def test_interactive_recovers_after_action_error(self):
        runner = RecordingRunner(self.root, fail_when=lambda command: command[0] == "cmake")
        instance, _ = self.new_menu(runner=runner)
        with mock.patch("builtins.input", side_effect=["1", "6"]):
            self.assertEqual(instance.interactive(), 0)
        self.assertTrue(any(message.startswith("Error:") for message in self.messages))

    def test_interactive_install_prompts_for_prefix(self):
        make_executable(self.root)
        instance, runner = self.new_menu()
        with mock.patch("builtins.input", side_effect=["4", "custom/place", "6"]):
            self.assertEqual(instance.interactive(), 0)
        self.assertEqual(runner.calls[-1][-1], str((self.root / "custom" / "place").resolve()))

    def test_interactive_eof_returns_130(self):
        instance, _ = self.new_menu()
        with mock.patch("builtins.input", side_effect=EOFError):
            self.assertEqual(instance.interactive(), 130)

    # ------------------------------------------------------------------
    # Command line
    # ------------------------------------------------------------------

    def test_parser_accepts_each_action(self):
        parser = menu.build_parser()
        self.assertTrue(parser.parse_args(["--build"]).build)
        self.assertTrue(parser.parse_args(["--clean"]).clean)
        self.assertTrue(parser.parse_args(["--run"]).run)
        self.assertTrue(parser.parse_args(["--install", "--prefix", "out"]).install)
        self.assertTrue(parser.parse_args(["--switch"]).switch)
        self.assertTrue(parser.parse_args(["--status"]).status)
        self.assertEqual(parser.parse_args(["--config", "release"]).config, "release")

    def test_parser_rejects_conflicting_actions(self):
        parser = menu.build_parser()
        with redirect_stderr(io.StringIO()):
            with self.assertRaises(SystemExit) as context:
                parser.parse_args(["--build", "--clean"])
        self.assertEqual(context.exception.code, 2)

    def test_parser_rejects_invalid_config(self):
        parser = menu.build_parser()
        with redirect_stderr(io.StringIO()):
            with self.assertRaises(SystemExit):
                parser.parse_args(["--config", "fast"])

    def test_main_rejects_invalid_option_combinations_before_creating_menu(self):
        for argv in (
            ["--prefix", "out"],
            ["--smoke-test"],
            ["--build", "--smoke-test"],
            ["--config", "debug", "--switch"],
        ):
            with self.subTest(argv=argv):
                stderr = io.StringIO()
                with mock.patch.object(menu, "Menu") as menu_class:
                    with redirect_stderr(stderr):
                        with self.assertRaises(SystemExit) as context:
                            menu.main(argv)
                self.assertEqual(context.exception.code, 2)
                menu_class.assert_not_called()

    def test_main_dispatches_actions(self):
        cases = [
            (["--build"], "build", ()),
            (["--clean"], "clean", ()),
            (["--run"], "run", ([],)),
            (["--run", "--smoke-test"], "run", (["--smoke-test"],)),
            (["--install", "--prefix", "out"], "install", ("out",)),
            (["--install"], "install", (None,)),
            (["--switch"], "switch_build_type", ()),
            (["--status"], "print_status", ()),
        ]
        for argv, method_name, expected_args in cases:
            with self.subTest(argv=argv):
                with mock.patch.object(menu, "Menu") as menu_class:
                    self.assertEqual(menu.main(argv), 0)
                getattr(menu_class.return_value, method_name).assert_called_once_with(*expected_args)

    def test_main_config_sets_type_before_selected_action(self):
        with mock.patch.object(menu, "Menu") as menu_class:
            self.assertEqual(menu.main(["--config", "release", "--build"]), 0)
        instance = menu_class.return_value
        instance.set_build_type.assert_called_once_with("release")
        instance.build.assert_called_once_with()

        with mock.patch.object(menu, "Menu") as menu_class:
            self.assertEqual(menu.main(["--config", "release"]), 0)
        menu_class.return_value.set_build_type.assert_called_once_with("release")
        menu_class.return_value.build.assert_not_called()

    def test_main_reports_menu_errors_with_exit_code_1(self):
        with mock.patch.object(menu, "Menu") as menu_class:
            menu_class.return_value.clean.side_effect = menu.MenuError("boom")
            stderr = io.StringIO()
            with redirect_stderr(stderr):
                self.assertEqual(menu.main(["--clean"]), 1)
        self.assertIn("Error: boom", stderr.getvalue())

    def test_main_interactive_without_action(self):
        with mock.patch.object(menu, "Menu") as menu_class:
            menu_class.return_value.interactive.return_value = 0
            self.assertEqual(menu.main([]), 0)
        menu_class.return_value.interactive.assert_called_once_with()


if __name__ == "__main__":
    unittest.main()
