"""Tests of the launcher's Windows game mode and of its notice about an old program. No window is shown.

    python -I launcher/test_launcher.py

The launcher keeps its settings beside its own checkout, so each test runs a copy of it in a temporary checkout: the
real settings are neither read nor written.
"""
import importlib.util
import json
import os
from pathlib import Path
import shutil
import sys
from tempfile import TemporaryDirectory
import tkinter as tk
import unittest
from unittest import mock

SOURCE = Path(__file__).resolve().parent
PROJECT = 'BASE_LIB_NAME = "libsanangeles.so"\nBASE_LIB_SHA256 = "0" * 64\n'


class LauncherTest(unittest.TestCase):
    def setUp(self):
        directory = TemporaryDirectory(prefix="opengangstar-launcher-test-")
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name).resolve()
        (self.root / "launcher").mkdir()
        for file in SOURCE.glob("*.py"):
            shutil.copy(file, self.root / "launcher")
        tools = self.root / "games/gangstar-wch/tools"
        tools.mkdir(parents=True)
        (tools / "project.py").write_text(PROJECT, encoding="utf-8")
        self.data = self.root / "data"
        self.data.mkdir()
        (self.data / "Version_pycst.bin").write_bytes(b"")

        path, modules = list(sys.path), set(sys.modules)

        def restore():
            sys.path[:] = path
            for name in set(sys.modules) - modules:
                if name.split(".")[0] in ("launcher", "tools", "launcher_under_test"):
                    del sys.modules[name]
        self.addCleanup(restore)
        spec = importlib.util.spec_from_file_location("launcher_under_test", self.root / "launcher/__main__.py")
        self.module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.module)
        self.assertEqual(self.module.SETTINGS, self.root / ".launcher-settings.json")
        self.module.WINDOWS_EXE.parent.mkdir(parents=True)
        self.module.WINDOWS_EXE.write_bytes(b"")
        # An hour or more in the past, so that a source newer than the program is not from the future.
        os.utime(self.module.WINDOWS_EXE, ns=(self.module.time_ns() - 10 * 3600 * 10**9,) * 2)

    def settings(self):
        return json.loads(self.module.SETTINGS.read_text(encoding="utf-8"))

    def open(self):
        try:
            window = tk.Tk()
        except tk.TclError as error:
            self.skipTest(f"no display: {error}")
        window.withdraw()
        launcher = self.module.Launcher(window)

        def close():
            for pending in window.tk.splitlist(window.tk.call("after", "info")):
                window.after_cancel(pending)
            window.destroy()
        self.addCleanup(close)
        self.assertEqual(window.state(), "withdrawn")
        return launcher

    def play(self, mode):
        """What run_windows_play starts, with the process itself replaced."""
        launcher = self.open()
        started = []
        launcher.run_command = lambda *arguments: started.append(arguments) or 0
        launcher.run_windows_play(str(self.data), mode)
        self.assertEqual(len(started), 1)
        return started[0]

    def test_default_is_one_constant(self):
        self.assertEqual(self.module.DEFAULT_WINDOWS_MODE, "complete")
        self.assertEqual(self.module.windows_mode({}), "complete")
        self.assertEqual(self.open().windows_mode.get(), "complete")
        with mock.patch.object(self.module, "DEFAULT_WINDOWS_MODE", "city"):
            self.assertEqual(self.module.windows_mode({}), "city")
            self.assertEqual(self.open().windows_mode.get(), "city")
            self.assertEqual(self.module.windows_mode({"windows_mode": "complete"}), "complete")

    def test_unknown_mode_is_the_default(self):
        self.module.SETTINGS.write_text('{"windows_mode": "prison"}', encoding="utf-8")
        self.assertEqual(self.open().windows_mode.get(), "complete")

    def test_choice_is_remembered_beside_the_paths(self):
        self.module.save_settings(windows_assets="C:/data")
        launcher = self.open()
        self.assertEqual(len(launcher.mode_buttons), 2)
        launcher.mode_buttons[0].invoke()
        self.assertEqual(self.settings(), {"windows_assets": "C:/data", "windows_mode": "complete"})
        self.assertEqual(self.open().windows_mode.get(), "complete")
        launcher.mode_buttons[1].invoke()
        self.assertEqual(self.settings()["windows_mode"], "city")

    def test_the_choice_names_its_save_file(self):
        launcher = self.open()
        for button, save, other in ((0, "Gangstar2.sav", "OpenGangstar.sav"), (1, "OpenGangstar.sav", "Gangstar2.sav")):
            launcher.mode_buttons[button].invoke()
            text = launcher.windows_mode_text.get()
            self.assertIn(save, text)
            self.assertNotIn(other, text)
            self.assertIn("own save file", text)

    def test_the_program_gets_the_mode(self):
        program = str(self.module.WINDOWS_EXE)
        self.assertEqual(self.play("city")[0], [program, str(self.data)])
        self.assertEqual(self.play("complete")[0], [program, str(self.data), "--retail-session"])

    def test_play_passes_the_chosen_mode(self):
        launcher = self.open()
        launcher.windows_assets.set(str(self.data))
        launcher.mode_buttons[0].invoke()
        with mock.patch.object(launcher, "start_job") as start:
            launcher.start_play()
        self.assertEqual(start.call_args.args[2:], (launcher.run_windows_play, str(self.data), "complete"))

    def test_a_shell_variable_does_not_change_the_mode(self):
        with mock.patch.dict(os.environ, {"OPENGANGSTAR_RETAIL_SESSION": "1", "OPENGANGSTAR_OTHER": "kept"}):
            environment = self.play("city")[2]
        self.assertNotIn("OPENGANGSTAR_RETAIL_SESSION", environment)
        self.assertEqual(environment["OPENGANGSTAR_OTHER"], "kept")

    def test_the_mode_cannot_change_during_a_job(self):
        launcher = self.open()
        with mock.patch.object(self.module, "Thread"):
            launcher.start_job("Windows launch", "", None)
        self.assertTrue(all(button.instate(["disabled"]) for button in launcher.mode_buttons))
        launcher.events.put(("done", 0))
        launcher.poll_build()
        self.assertTrue(all(button.instate(["!disabled"]) for button in launcher.mode_buttons))

    def source(self, name, seconds, text=""):
        """A source file that is `seconds` newer than the program."""
        path = self.root / "port" / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        when = self.module.WINDOWS_EXE.stat().st_mtime_ns + int(seconds * 1e9)
        os.utime(path, ns=(when, when))
        return path

    def test_a_program_newer_than_its_source_is_not_mentioned(self):
        self.source("CMakeLists.txt", -60)
        self.source("main.cpp", -60)
        self.source("menu.h", 1)  # within the time step of a ZIP archive
        launcher = self.open()
        self.assertEqual(launcher.windows_age_text.get(), "")
        self.assertFalse(launcher.windows_age.grid_info())

    def test_an_old_program_is_mentioned_and_still_plays(self):
        self.source("CMakeLists.txt", -60)
        self.source("main.cpp", 3600)
        launcher = self.open()
        text = launcher.windows_age_text.get()
        self.assertIn("older than its source", text)
        self.assertIn("main.cpp", text)
        self.assertIn(launcher.build_button.cget("text"), text)
        self.assertIn(launcher.play_button.cget("text"), text)
        self.assertTrue(launcher.windows_age.grid_info())
        self.assertTrue(launcher.play_button.instate(["!disabled"]))
        launcher.windows_assets.set(str(self.data))
        with mock.patch.object(launcher, "start_job") as start:
            launcher.start_play()
        self.assertEqual(start.call_args.args[2], launcher.run_windows_play)
        # The program itself starts, and nothing is built.
        self.assertEqual(self.play("city")[0], [str(self.module.WINDOWS_EXE), str(self.data)])

    def test_shaders_and_build_files_count(self):
        for name in ("CMakeLists.txt", "main.cpp", "shaders/city.frag", "cmake/Box2D.cmake"):
            self.source(name, -60)
        self.assertEqual(self.module.windows_program_age(), "")
        for name in ("CMakeLists.txt", "shaders/city.frag", "cmake/Box2D.cmake"):
            self.source(name, 60)
            self.assertIn(Path(name).name, self.module.windows_program_age())
            self.source(name, -60)

    def test_tests_tools_documents_and_build_results_do_not_count(self):
        self.source("CMakeLists.txt", -60)
        self.source("main.cpp", -60)
        for name in ("tests/menu.cpp", "tools/host_inventory.py", "README.md", "build/x64/generated.cpp"):
            self.source(name, 3600)
        self.assertEqual(self.open().windows_age_text.get(), "")

    def test_a_folder_without_sources_is_not_mentioned(self):
        self.assertEqual(self.open().windows_age_text.get(), "")
        self.source("README.md", 3600)
        self.assertEqual(self.open().windows_age_text.get(), "")
        self.source("CMakeLists.txt", 3600)  # a build file without a single source file
        self.assertEqual(self.open().windows_age_text.get(), "")

    def test_no_program_is_not_an_old_program(self):
        self.source("CMakeLists.txt", 3600)
        self.source("main.cpp", 3600)
        self.module.WINDOWS_EXE.unlink()
        launcher = self.open()
        self.assertEqual(launcher.windows_age_text.get(), "")
        self.assertIn("builds the Windows game", launcher.status.get())

    def build(self, launcher, during=lambda: None):
        def run(command, *_arguments):
            if "--build" in command:
                during()
            return 0
        launcher.run_command = run
        with mock.patch.object(self.module, "which", return_value="cmake"):
            launcher.run_windows_build("")
        launcher.poll_build()

    def test_a_build_that_links_nothing_ends_the_notice(self):
        self.source("CMakeLists.txt", -3600)
        self.source("main.cpp", 3600, "one")
        launcher = self.open()
        self.assertTrue(launcher.windows_age_text.get())
        self.build(launcher)
        self.assertEqual(launcher.windows_age_text.get(), "")
        self.assertEqual(self.open().windows_age_text.get(), "")
        self.source("main.cpp", 7200, "two")  # changed after that build
        self.assertTrue(self.open().windows_age_text.get())
        self.source("main.cpp", 7200, "one")
        built = self.module.WINDOWS_EXE.stat().st_mtime_ns - 60 * 10**9
        os.utime(self.module.WINDOWS_EXE, ns=(built, built))  # another program: the remembered build says nothing about it
        self.assertTrue(self.open().windows_age_text.get())

    def test_a_branch_left_and_entered_again_is_not_mentioned(self):
        self.source("CMakeLists.txt", -60)
        self.source("main.cpp", -60, "one")
        self.build(self.open())
        self.source("main.cpp", 3600, "other branch")
        self.source("added.cpp", 3600)
        self.assertTrue(self.open().windows_age_text.get())
        self.source("added.cpp", 3600).unlink()
        self.source("main.cpp", 7200, "one")
        self.assertEqual(self.open().windows_age_text.get(), "")
        self.source("main.cpp", 7200, "one").rename(self.root / "port/renamed.cpp")
        self.assertTrue(self.open().windows_age_text.get())

    def test_a_source_changed_during_the_build_is_mentioned(self):
        self.source("CMakeLists.txt", -60)
        self.source("main.cpp", -60, "one")
        launcher = self.open()
        self.build(launcher, lambda: self.source("main.cpp", 60, "two"))
        self.assertIn("main.cpp", launcher.windows_age_text.get())

    def test_a_time_still_to_come_says_nothing(self):
        self.source("CMakeLists.txt", -60)
        self.source("main.cpp", 20 * 3600)
        self.assertEqual(self.open().windows_age_text.get(), "")
        self.source("menu.cpp", 60)  # but it does not hide a file that is newer indeed
        self.assertIn("menu.cpp", self.open().windows_age_text.get())

    def test_a_failed_comparison_does_not_stop_the_launcher(self):
        with mock.patch.object(self.module, "windows_source_files", side_effect=PermissionError("locked")):
            launcher = self.open()
        self.assertEqual(launcher.windows_age_text.get(), "")
        self.assertTrue(launcher.play_button.instate(["!disabled"]))
        self.assertIn("locked", launcher.events.get_nowait()[1])


if __name__ == "__main__":
    unittest.main()
