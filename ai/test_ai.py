#!/usr/bin/env python3
"""Tests for ai/ai.py — standard library only, no dependencies.

Run from anywhere: python ai/test_ai.py

Every test builds its own throwaway git repository (temp dir), installs the
workflow system (the ai/ folder) into it and drives the real
command line. Interactive [y/N] prompts are answered through a pty.
"""
import json, os, pty, shutil, subprocess, sys, tempfile, termios, time, unittest, zipfile
from pathlib import Path

TEMPLATE = Path(__file__).resolve().parents[1]
OK = "python check_ok.py"
FAIL = "python check_fail.py"


class WaveTest(unittest.TestCase):
    def setUp(self):
        self.base = Path(tempfile.mkdtemp(prefix="ai-test-"))
        self.repo = self.base / "proj"
        self.repo.mkdir()
        if self.git("init", "-q", "-b", "main").returncode != 0:  # git >= 2.28
            self.git("init", "-q")
            self.git("checkout", "-q", "-b", "main")
        self.git("config", "user.email", "test@example.com")
        self.git("config", "user.name", "Test")
        # only the system itself, never the host project's own state (PROJECT.md, history, summaries ...)
        ctx = self.repo / "ai"
        ctx.mkdir()
        for name in ("ai.py", "test_ai.py", "README.md", "USAGE.md", ".gitignore"):
            shutil.copy(TEMPLATE / "ai" / name, ctx / name)
        shutil.copytree(TEMPLATE / "ai" / "prompts", ctx / "prompts")
        for d in ("history", "patches", "summaries"):
            (ctx / d).mkdir()
            (ctx / d / ".gitkeep").write_text("")
        (self.repo / ".gitignore").write_text("*.log\n")
        self.git("add", "-A")
        self.git("commit", "-qm", "init")

    def tearDown(self):
        shutil.rmtree(self.base, ignore_errors=True)

    # ---- helpers ------------------------------------------------------------

    def git(self, *args):
        return subprocess.run(["git", *args], cwd=self.repo, capture_output=True, text=True)

    def write(self, relpath, text):
        p = self.repo / relpath
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text, encoding="utf-8")
        return p

    def read(self, relpath):
        return (self.repo / relpath).read_text(encoding="utf-8")

    def tool(self, *args, answers=None):
        """Run ai.py in the throwaway repo; `answers` feed a pty for [y/N] prompts."""
        if answers is None:
            return subprocess.run([sys.executable, "ai/ai.py", *args], cwd=self.repo,
                                  capture_output=True, text=True)
        m, s = pty.openpty()
        attrs = termios.tcgetattr(s)
        attrs[3] &= ~termios.ECHO
        termios.tcsetattr(s, termios.TCSANOW, attrs)
        p = subprocess.Popen([sys.executable, "ai/ai.py", *args], cwd=self.repo,
                             stdin=s, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        os.close(s)
        try:
            for a in answers:
                os.write(m, (a + "\n").encode())
            out = p.stdout.read()
            p.stdout.close()
            rc = p.wait(timeout=120)
        finally:
            try:
                os.close(m)
            except OSError:
                pass
        return subprocess.CompletedProcess(args, rc, out, "")

    def commit_names(self):
        """Paths touched by the last commit; --no-renames so deletions are listed too."""
        return self.git("log", "-1", "--name-only", "--no-renames", "--format=").stdout.split()

    def state(self):
        p = self.repo / "ai" / "state.json"
        return json.loads(p.read_text(encoding="utf-8")) if p.exists() else None

    def setup_project(self, test_cmd=OK, task_check=OK, waves=1, backlog=True):
        self.write("ai/PROJECT.md", "# Project\n\n## Goals and priorities\n- demo\n\n## Stack\n- python\n")
        self.write("README.md", "# Demo\n\nRun: python src/app.py\n")
        self.write("src/app.py", "def main():\n    print('v1')\n")
        self.write("check_ok.py", "import sys\nsys.exit(0)\n")
        self.write("check_fail.py", "import sys\nsys.exit(3)\n")
        self.write("ai/summaries/base.txt",
                   "src/app.py | demo entry\nREADME.md | docs\ncheck_ok.py | ok check\n"
                   "check_fail.py | failing check\n")
        self.write("ai/test.cmd", test_cmd + "\n")
        self.git("add", "-A")
        self.git("commit", "-qm", "base")
        lines = ["# Wave 1", "", "## T1 change app", "Files: src/app.py", "Read:", "Do: change greeting.",
                 f"Check: {task_check}", ""]
        if waves > 1:
            lines += ["# Wave 2", "", "## T2 later work", "Files: src/app.py", "Read:",
                      "Do: depends on T1.", "Check: -", ""]
        if backlog:
            lines += ["## Backlog", "- later stuff", ""]
        self.write("ai/TASKS.md", "\n".join(lines))

    def t1_text(self, plus="+    print('v2')", sums="ai/summaries/T1.txt"):
        return self.change_line_patch("    print('v1')", plus[1:], sums)

    def change_line_patch(self, old, new, sums="ai/summaries/T1.txt",
                          sums_line="src/app.py | demo entry with greeting"):
        """Patch changing line 2 of src/app.py from `old` to `new`, plus its summaries file."""
        return ("diff --git a/src/app.py b/src/app.py\n"
                "--- a/src/app.py\n+++ b/src/app.py\n"
                "@@ -1,2 +1,2 @@\n"
                " def main():\n"
                f"-{old}\n"
                f"+{new}\n"
                f"diff --git a/{sums} b/{sums}\n"
                "new file mode 100644\n"
                "--- /dev/null\n"
                f"+++ b/{sums}\n"
                "@@ -0,0 +1 @@\n"
                f"+{sums_line}\n")

    def new_file_section(self, path, text):
        """New file as a git-style section with the mandatory `new file mode` line."""
        n = len(text.splitlines())
        return (f"diff --git a/{path} b/{path}\nnew file mode 100644\n--- /dev/null\n+++ b/{path}\n"
                f"@@ -0,0 +{n} @@\n" + "".join("+" + ln + "\n" for ln in text.splitlines()))

    def save_t1_and_apply(self, **kw):
        self.write("ai/patches/T1.patch", self.t1_text(**kw))
        r = self.git("apply", "--recount", "ai/patches/T1.patch")
        self.assertEqual(r.returncode, 0, r.stderr)

    def run_next_until_applied(self, apply=True):
        r = self.tool("next")
        self.assertEqual(r.returncode, 0, r.stdout)
        self.write("ai/patches/T1.patch", self.t1_text())
        if apply:
            r = self.git("apply", "--recount", "ai/patches/T1.patch")
            self.assertEqual(r.returncode, 0, r.stderr)
        r = self.tool("next")
        self.assertEqual(r.returncode, 0, r.stdout)
        return r

    # ---- P0-1: the fix flow is a dead end -----------------------------------

    def test_fix_flow_not_dead_end(self):
        self.setup_project(test_cmd=FAIL, waves=2)
        self.run_next_until_applied()
        self.git("apply", "--recount", "ai/patches/T1.patch")
        r = self.tool("done", answers=["y", "y"])
        self.assertEqual(r.returncode, 1, r.stdout)
        self.assertIn("Cycle not archived", r.stdout)
        # first done recorded the wave as applied (task ids + patch hashes)
        st = self.state()
        self.assertEqual(st["tasks"], ["T1"])
        self.assertIn("T1.patch", st["applied"])
        self.assertIn("fix.zip", r.stdout)
        # the fix changes the same lines T1 changed AND corrects the wrong test script
        # (allowed for fix patches, but it must be confirmed by the user)
        fix = (self.change_line_patch("    print('v2')", "    print('v2 fixed')",
                                      sums="ai/summaries/T1-fix1.txt")
               + "diff --git a/ai/test.cmd b/ai/test.cmd\n"
                 "--- a/ai/test.cmd\n+++ b/ai/test.cmd\n"
                 "@@ -1 +1 @@\n-python check_fail.py\n+python check_ok.py\n")
        self.write("ai/patches/fix.patch", fix)
        r = self.git("apply", "--recount", "ai/patches/fix.patch")
        self.assertEqual(r.returncode, 0, r.stderr)
        # done #2: trusts the recorded wave verification, confirms the test.cmd change,
        # runs the checks again (fix.patch changed the hashes) and archives
        r = self.tool("done", answers=["y", "y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("Wave archived", r.stdout)
        self.assertIsNone(self.state())  # the record is cleared when the wave is archived
        names = self.commit_names()
        for expected in ("src/app.py", "ai/LOG.md", "ai/INDEX.md", "ai/counter.txt",
                         "ai/TASKS.md", "ai/history/T1-T1/TASKS.md", "ai/test.cmd",
                         "ai/summaries/T1.txt", "ai/summaries/T1-fix1.txt"):
            self.assertIn(expected, names, "commit misses " + expected)
        self.assertEqual(self.git("status", "--porcelain").stdout.strip(), "")

    def test_state_record_invalidated_by_replaced_patch(self):
        self.setup_project()
        self.run_next_until_applied(apply=False)
        self.assertEqual(self.tool("integrate", answers=["y", "y"]).returncode, 0)
        self.assertEqual(self.state()["tasks"], ["T1"])
        # the recorded patch file itself is replaced by content that is not applied
        self.write("ai/patches/T1.patch", self.t1_text(plus="+    print('v9')"))
        r = self.tool("done")
        self.assertEqual(r.returncode, 1)
        self.assertIn("T1.patch is not applied", r.stdout)

    # ---- P0-2: task file restriction bypass ----------------------------------

    def test_hidden_unified_section_rejected(self):
        self.setup_project()
        self.run_next_until_applied()
        hidden = ("--- a/README.md\n+++ b/README.md\n@@ -1,3 +1,4 @@\n"
                  " # Demo\n \n+HIDDEN CHANGE\n Run: python src/app.py\n") + self.t1_text()
        self.write("ai/patches/T1.patch", hidden)
        r = self.tool("next")
        self.assertIn("README.md", r.stdout)
        self.assertIn("outside its allowed set", r.stdout)

    def test_hard_denied_paths(self):
        self.setup_project()
        self.run_next_until_applied()
        cases = {
            "ai/ai.py": self.new_file_section("ai/ai.py", "evil\n"),
            "ai/prompts/new.md": self.new_file_section("ai/prompts/new.md", "hi\n"),
            ".gitignore": ("diff --git a/.gitignore b/.gitignore\n--- a/.gitignore\n+++ b/.gitignore\n"
                           "@@ -1 +1,2 @@\n *.log\n+secret\n"),
        }
        for path, section in cases.items():
            with self.subTest(path=path):
                self.write("ai/patches/T1.patch", section + self.t1_text())
                r = self.tool("next")
                self.assertIn(path, r.stdout)
                self.assertIn("must never change", r.stdout)

    def test_test_cmd_change_needs_confirmation(self):
        # initialization flow: start-1.patch creates PROJECT.md, test.cmd, summaries
        self.write("src/app.py", "print('x')\n")
        self.write("README.md", "# t\n")
        self.git("add", "-A")
        self.git("commit", "-qm", "files")
        r = self.tool("next")
        self.assertIn("Initialization", r.stdout)
        start = (self.new_file_section("ai/PROJECT.md", "# Project\n")
                 + self.new_file_section("ai/test.cmd", "python check.py\n")
                 + self.new_file_section("ai/summaries/T0-1.txt", "src/app.py | demo\nREADME.md | docs\n"))
        self.write("ai/patches/start-1.patch", start)
        r = self.tool("next")  # not interactive: must refuse
        self.assertIn("needs your confirmation", r.stdout)
        r = self.tool("next", answers=["n"])
        self.assertIn("not approved", r.stdout)
        r = self.tool("next", answers=["y", "y", "y"])
        self.assertNotIn("not approved", r.stdout)
        self.assertIn("git apply --recount ai/patches/start-1.patch", r.stdout)
        self.assertIn("start-1.patch", self.state()["approved"])

    def test_merged_patch_allowed_set(self):
        self.setup_project()
        self.write("ai/TASKS.md",
                   "# Wave 1\n\n## T1 change app\nFiles: src/app.py\nRead:\nDo: change greeting.\nCheck: -\n\n"
                   "## T2 update docs\nFiles: README.md\nRead:\nDo: document the greeting.\nCheck: -\n\n"
                   "## Backlog\n- later\n")
        self.write("ai/patches/T1.patch", self.t1_text())
        t2 = ("diff --git a/README.md b/README.md\n--- a/README.md\n+++ b/README.md\n"
              "@@ -1,3 +1,4 @@\n # Demo\n \n Run: python src/app.py\n+Use the tool.\n"
              ) + self.new_file_section("ai/summaries/T2.txt", "README.md | docs with usage\n")
        self.write("ai/patches/T2.patch", t2)
        r = self.tool("next")
        self.assertIn("merged by the script", r.stdout)
        poisoned = self.read("ai/patches/merged.patch") + self.new_file_section("notes.md", "extra\n")
        self.write("ai/patches/merged.patch", poisoned)
        r = self.tool("next")
        self.assertIn("notes.md", r.stdout)
        self.assertIn("outside its allowed set", r.stdout)

    def test_summarize_patch_allowed_set(self):
        self.setup_project()
        (self.repo / "ai" / "summaries" / "base.txt").unlink()
        r = self.tool("next")
        self.assertIn("have no summary", r.stdout)
        bad = ("diff --git a/src/app.py b/src/app.py\n--- a/src/app.py\n+++ b/src/app.py\n"
               "@@ -1,2 +1,2 @@\n def main():\n-    print('v1')\n+    print('S')\n"
               ) + self.new_file_section("ai/summaries/T0-s1.txt", "src/app.py | x\n")
        self.write("ai/patches/summarize.patch", bad)
        r = self.tool("next")
        self.assertIn("outside its allowed set", r.stdout)
        self.assertIn("src/app.py", r.stdout)
        self.write("ai/patches/summarize.patch",
                   self.new_file_section("ai/summaries/T0-s1.txt", "src/app.py | demo entry\nREADME.md | docs\n"))
        r = self.tool("next")
        self.assertIn("git apply --recount ai/patches/summarize.patch", r.stdout)

    # ---- outdated summaries (files edited by hand after their summary) --------

    def commit_days_ago(self, days, msg="hand edit", amend=False):
        """Commit everything with a committer date `days` days in the past (commit times have 1 s resolution)."""
        when = f"{int(time.time() - days * 86400)} +0000"
        env = {**os.environ, "GIT_COMMITTER_DATE": when, "GIT_AUTHOR_DATE": when}
        self.git("add", "-A")
        args = ["commit", "-q", "--amend", "--no-edit"] if amend else ["commit", "-qm", msg]
        r = subprocess.run(["git", *args], cwd=self.repo, capture_output=True, text=True, env=env)
        self.assertEqual(r.returncode, 0, r.stderr)

    def project_with_old_base(self):
        self.setup_project()
        (self.repo / "ai" / "TASKS.md").unlink()  # no plan: next goes on to planning
        self.git("add", "-A")
        self.commit_days_ago(10, amend=True)

    def test_hand_edit_marks_summary_outdated(self):
        self.project_with_old_base()
        self.assertIn("Health: OK", self.tool("status").stdout)
        self.write("src/app.py", "def main():\n    print('by hand')\n")  # uncommitted edit
        out = self.tool("status").stdout
        self.assertIn("older than their files", out)
        self.assertIn("src/app.py", out)
        self.tool("index")
        row = [ln for ln in self.read("ai/INDEX.md").splitlines() if ln.startswith("src/app.py")][0]
        self.assertIn("(outdated:", row)
        self.assertNotIn("(outdated:", [ln for ln in self.read("ai/INDEX.md").splitlines()
                                        if ln.startswith("README.md")][0])

    def test_committed_hand_edit_marks_summary_outdated(self):
        self.project_with_old_base()
        self.write("src/app.py", "def main():\n    print('by hand')\n")
        self.commit_days_ago(5)
        self.assertIn("src/app.py", self.tool("status").stdout.split("older than their files")[1])

    def test_commit_with_ai_files_is_not_a_hand_edit(self):
        # what `done` commits (the file together with ai/ bookkeeping) is the tool's own change
        self.project_with_old_base()
        self.write("src/app.py", "def main():\n    print('wave')\n")
        self.write("ai/LOG.md", "T1 change app (files: src/app.py)\n")
        self.commit_days_ago(5)
        self.assertNotIn("older than their files", self.tool("status").stdout)

    def test_wave_done_leaves_summaries_current(self):
        self.prepare_applied_wave()
        self.assertEqual(self.tool("done").returncode, 0)
        self.assertNotIn("older than their files", self.tool("status").stdout)

    def test_next_notes_outdated_and_resummarize_packs_them(self):
        self.project_with_old_base()
        self.write("src/app.py", "def main():\n    print('by hand')\n")
        self.commit_days_ago(5)
        r = self.tool("next")
        self.assertIn("--resummarize", r.stdout)
        self.assertFalse((self.repo / "ai" / "_packs" / "summarize.zip").exists())  # only a note, no extra round
        r = self.tool("next", "--resummarize")
        self.assertIn("have a summary older than the file", r.stdout)
        with zipfile.ZipFile(self.repo / "ai" / "_packs" / "summarize.zip") as z:
            names = z.namelist()
        self.assertIn("src/app.py", names)
        self.assertNotIn("README.md", names)

    def test_resummarize_patch_is_applied_not_dropped(self):
        self.project_with_old_base()
        self.write("src/app.py", "def main():\n    print('by hand')\n")
        self.commit_days_ago(5)
        self.tool("next", "--resummarize")
        self.write("ai/patches/summarize.patch",
                   self.new_file_section("ai/summaries/T0-s1.txt", "src/app.py | demo entry, edited"))
        r = self.tool("next")  # plain next: the saved patch must still be offered, not deleted
        self.assertIn("git apply --recount ai/patches/summarize.patch", r.stdout)
        self.assertTrue((self.repo / "ai" / "patches" / "summarize.patch").exists())
        self.assertEqual(self.git("apply", "--recount", "ai/patches/summarize.patch").returncode, 0)
        self.tool("next")
        self.assertFalse((self.repo / "ai" / "patches" / "summarize.patch").exists())
        self.assertNotIn("older than their files", self.tool("status").stdout)

    def test_compact_warns_about_outdated_summaries(self):
        self.project_with_old_base()
        self.write("src/app.py", "def main():\n    print('by hand')\n")
        self.commit_days_ago(5)
        r = self.tool("compact")
        self.assertIn("older than their files", r.stdout)
        self.assertIn("--resummarize", r.stdout)

    def test_outdated_helpers_handle_empty_and_unknown_paths(self):
        self.project_with_old_base()
        import importlib.util
        spec = importlib.util.spec_from_file_location("ai_repo", self.repo / "ai" / "ai.py")
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        self.assertEqual(mod.last_changes(set()), {})
        self.assertEqual(mod.outdated_summaries(["not/tracked.py"]), [])

    # ---- P0-3: test.cmd chaining ---------------------------------------------

    def test_test_cmd_lines_all_run(self):
        self.setup_project(test_cmd="python mk1.py\npython mk2.py", task_check="-")
        self.write("mk1.py", "open('ai/marker1', 'w').write('1')\n")
        self.write("mk2.py", "open('ai/marker2', 'w').write('2')\n")
        self.save_t1_and_apply()
        r = self.tool("done", answers=["y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertTrue((self.repo / "ai" / "marker1").exists())
        self.assertTrue((self.repo / "ai" / "marker2").exists())

    def test_test_cmd_stops_at_first_failure(self):
        self.setup_project(test_cmd=f"python mk1.py\n{FAIL}\npython mk2.py", task_check="-")
        self.write("mk1.py", "open('ai/marker1', 'w').write('1')\n")
        self.write("mk2.py", "open('ai/marker2', 'w').write('2')\n")
        self.save_t1_and_apply()
        r = self.tool("done", answers=["y", "y"])
        self.assertEqual(r.returncode, 1, r.stdout)
        self.assertIn("Cycle not archived", r.stdout)
        self.assertTrue((self.repo / "ai" / "marker1").exists())
        self.assertFalse((self.repo / "ai" / "marker2").exists())
        self.assertIn("Not running tests", r.stdout)
        self.assertIn("python mk2.py", r.stdout)

    def test_shell_operators_still_rejected(self):
        self.setup_project(test_cmd="python mk1.py && python mk2.py", task_check="-")
        self.write("mk1.py", "open('ai/marker1', 'w').write('1')\n")
        self.save_t1_and_apply()
        r = self.tool("done")  # no tty needed: the operator filter rejects before any prompt
        self.assertEqual(r.returncode, 1)
        self.assertIn("uses shell operators", r.stdout)
        self.assertIn("FAILED (exit 126)", r.stdout)

    # ---- P1-4: done commits the bookkeeping too -------------------------------

    def test_done_commit_plan_finished(self):
        self.setup_project(waves=1)
        self.git("add", "-A")
        self.git("commit", "-qm", "plan")  # TASKS.md is tracked; done archives (deletes) it
        self.run_next_until_applied(apply=False)
        r = self.tool("integrate", answers=["y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        r = self.tool("done")
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("Plan finished", r.stdout)
        self.assertFalse((self.repo / "ai" / "TASKS.md").exists())
        names = self.commit_names()
        for expected in ("src/app.py", "ai/LOG.md", "ai/TASKS.md", "ai/INDEX.md",
                         "ai/counter.txt", "ai/BACKLOG.md", "ai/history/T1-T1/TASKS.md",
                         "ai/summaries/T1.txt"):
            self.assertIn(expected, names, "commit misses " + expected)
        self.assertEqual(self.git("status", "--porcelain").stdout.strip(), "")

    def test_done_never_uses_add_A(self):
        self.setup_project()
        self.save_t1_and_apply()
        self.write("notes.txt", "unrelated\n")
        self.write("README.md", "# Demo\n\nRun: python src/app.py\n\nChanged by the human.\n")
        r = self.tool("done", answers=["y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        names = self.commit_names()
        self.assertNotIn("notes.txt", names)
        self.assertNotIn("README.md", names)
        status = self.git("status", "--porcelain").stdout
        self.assertIn("notes.txt", status)
        self.assertIn("README.md", status)

    # ---- P1-5: INTEGRATION_FAILURE.txt literal \n ------------------------------

    def test_integration_failure_report_has_real_newlines(self):
        self.setup_project(test_cmd=FAIL)
        self.run_next_until_applied(apply=False)
        r = self.tool("integrate", answers=["y", "y"])
        self.assertEqual(r.returncode, 1)
        rep = self.read("ai/INTEGRATION_FAILURE.txt")
        self.assertNotIn("\\n", rep)
        self.assertIn("\n", rep)
        self.assertIn("## tests — exit 3", rep)
        self.assertIn("$ python check_fail.py", rep)

    def test_integrate_refusal_stderr_has_real_newlines(self):
        self.setup_project()
        self.run_next_until_applied(apply=False)
        # patch that does not match the worktree: refused before anything changes
        self.write("ai/patches/T1.patch", self.t1_text(plus="+    print('nope')")
                   .replace("-    print('v1')", "-    print('XXX')"))
        r = self.tool("integrate")
        self.assertEqual(r.returncode, 1)
        self.assertIn("Refusing to integrate", r.stdout)
        self.assertNotIn("\\n", r.stdout)
        self.assertNotIn("\\n", r.stderr)
        self.assertEqual(self.read("src/app.py"), "def main():\n    print('v1')\n")

    # ---- P1-6: failed integrate builds the replacement fix archive -------------

    def test_failed_integrate_builds_replace_archive(self):
        self.setup_project(test_cmd=FAIL)
        self.run_next_until_applied(apply=False)
        r = self.tool("integrate", answers=["y", "y"])
        self.assertEqual(r.returncode, 1, r.stdout)
        self.assertIn("rolled back", r.stdout)
        self.assertIn("merged.patch (it REPLACES the failed patch)", r.stdout)
        # rolled back: the worktree is back to the base state
        self.assertEqual(self.read("src/app.py"), "def main():\n    print('v1')\n")
        self.assertFalse((self.repo / "ai" / "summaries" / "T1.txt").exists())
        self.assertIsNone(self.state())  # the applied record was cleared after the rollback
        # task patches and plan are preserved; the failed patch goes into the archive
        self.assertTrue((self.repo / "ai" / "patches" / "T1.patch").exists())
        z = zipfile.ZipFile(self.repo / "ai" / "_packs" / "fix.zip")
        names = z.namelist()
        self.assertIn("ai/patches/T1.patch", names)
        meta = z.read("META.md").decode()
        self.assertIn("REPLACES the failed", meta)
        self.assertIn("merged.patch", meta)
        self.assertIn("NOT applied", meta)
        self.assertIn("Replace mode", z.read("PROMPT.md").decode())
        self.assertIn("python check_fail.py", z.read("TEST_OUTPUT.txt").decode())
        side = json.loads(self.read("ai/patch_allowed.json"))
        self.assertIn("merged.patch", side)
        self.assertIn("src/app.py", side["merged.patch"])
        self.assertIn("ai/summaries/T1.txt", side["merged.patch"])

    def test_replace_flow_roundtrip(self):
        self.setup_project(test_cmd=FAIL)
        self.run_next_until_applied(apply=False)
        self.assertEqual(self.tool("integrate", answers=["y", "y"]).returncode, 1)
        # the fixer reply replaces the failed patch: one patch = wave changes + fix
        self.write("ai/patches/merged.patch", self.t1_text(plus="+    print('v2 fixed')"))
        self.write("ai/test.cmd", OK + "\n")  # the wrong test script is corrected
        r = self.tool("integrate", answers=["y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("All checks passed", r.stdout)
        self.assertEqual(self.state()["tasks"], ["T1"])
        r = self.tool("done")
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("skipping them", r.stdout)
        self.assertIsNone(self.state())

    # ---- P1-7: done skips checks only on a recorded integrate pass --------------

    def test_done_skips_checks_after_integrate_pass(self):
        self.setup_project()
        self.run_next_until_applied(apply=False)
        r = self.tool("integrate", answers=["y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertEqual(list(self.state()["checks"]), ["T1.patch"])
        r = self.tool("done")
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("skipping them", r.stdout)
        self.assertNotIn("Running tests", r.stdout)
        self.assertIsNone(self.state())

    # ---- next names the one next command (no manual plan fixes) --------------

    def test_next_points_to_integrate_when_wave_is_applied(self):
        self.setup_project()
        self.run_next_until_applied()
        r = self.tool("next")
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("The wave is applied.", r.stdout)
        self.assertIn("python ai/ai.py integrate", r.stdout)
        self.assertIn("python ai/ai.py done", r.stdout)

    def test_next_points_to_done_after_integrate_pass(self):
        self.setup_project()
        self.run_next_until_applied(apply=False)
        self.assertEqual(self.tool("integrate", answers=["y", "y"]).returncode, 0)
        r = self.tool("next")
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("The wave is applied and its checks passed.", r.stdout)
        self.assertIn("Run: python ai/ai.py done", r.stdout)
        self.assertNotIn("python ai/ai.py integrate", r.stdout)

    def test_new_marker_does_not_block_after_patch_applied(self):
        # the regression from practice: a plan with (new) files, patches applied,
        # and `next` refused with six "marks ... as (new) but it already exists"
        self.setup_project()
        self.write("ai/TASKS.md", "# Wave 1\n\n## T1 add module\nFiles: src/newmod.py (new)\nRead:\n"
                   "Do: create the module with one constant.\nCheck: -\n")
        self.tool("next")
        patch = (self.new_file_section("src/newmod.py", "value = 1\n")
                 + "diff --git a/ai/summaries/T1.txt b/ai/summaries/T1.txt\n"
                   "new file mode 100644\n--- /dev/null\n+++ b/ai/summaries/T1.txt\n"
                   "@@ -0,0 +1 @@\n+src/newmod.py | demo module holding one constant\n")
        self.write("ai/patches/T1.patch", patch)
        self.assertEqual(self.git("apply", "--recount", "ai/patches/T1.patch").returncode, 0)
        r = self.tool("next")
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertNotIn("already exists", r.stdout)
        self.assertIn("The wave is applied.", r.stdout)
        # and done accepts the wave without any manual TASKS.md edit
        r = self.tool("done", answers=["y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("Wave archived", r.stdout)

    def test_new_marker_still_errors_without_patch(self):
        self.setup_project()
        self.write("src/newmod.py", "value = 1\n")
        base = self.read("ai/summaries/base.txt")
        self.write("ai/summaries/base.txt", base + "src/newmod.py | demo module\n")
        self.write("ai/TASKS.md", "# Wave 1\n\n## T1 add module\nFiles: src/newmod.py (new)\nRead:\n"
                   "Do: create the module with one constant.\nCheck: -\n")
        r = self.tool("next")
        self.assertIn("marks src/newmod.py as (new) but it already exists", r.stdout)

    def test_worker_pack_keeps_summaries_of_all_files(self):
        # a worker sees the one-line API summary of EVERY file, also of files it was
        # not given: that is what lets a tiny task succeed without extra files
        self.setup_project()
        self.tool("next")
        with zipfile.ZipFile(self.repo / "ai" / "_packs" / "T1.zip") as z:
            idx = z.read("ai/INDEX.md").decode()
        self.assertIn("check_ok.py | 2L 1K | ok check", idx)  # summary kept for a file NOT in the pack
        self.assertIn("README.md | 3L 1K | docs", idx)
        self.assertIn("Rows without a summary", idx)


    def test_integrate_on_applied_wave_runs_the_checks(self):
        self.setup_project()
        self.run_next_until_applied()  # applied by hand: no recorded pass
        r = self.tool("integrate", answers=["y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("is already applied. Running wave checks...", r.stdout)
        self.assertIn("All checks passed", r.stdout)
        self.assertIn("sig", self.state())  # the pass was recorded
        r = self.tool("integrate", answers=["y", "y"])  # second run: nothing to do
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("is already applied and its checks passed", r.stdout)
        r = self.tool("next")
        self.assertIn("Run: python ai/ai.py done", r.stdout)

    def test_done_runs_checks_without_record(self):
        self.setup_project()
        self.run_next_until_applied()
        self.git("apply", "--recount", "ai/patches/T1.patch")
        r = self.tool("done", answers=["y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("Running tests", r.stdout)
        self.assertNotIn("skipping them", r.stdout)

    def test_done_reruns_checks_when_hashes_change(self):
        self.setup_project()
        self.run_next_until_applied(apply=False)
        self.assertEqual(self.tool("integrate", answers=["y", "y"]).returncode, 0)
        fix = self.change_line_patch("    print('v2')", "    print('v2 fixed')",
                                     sums="ai/summaries/T1-fix1.txt")
        self.write("ai/patches/fix.patch", fix)
        r = self.tool("done", answers=["y", "y"])
        self.assertEqual(r.returncode, 1)
        self.assertIn("Running tests", r.stdout)  # hashes differ -> checks must run again
        self.assertIn("outside its allowed set", r.stdout)  # fix.patch was never packed as a fix
        self.assertIn("src/app.py", r.stdout)

    def test_usage_describes_single_main_flow(self):
        usage = (TEMPLATE / "ai" / "USAGE.md").read_text(encoding="utf-8")
        self.assertIn("The one main flow", usage)
        self.assertIn("python ai/ai.py integrate", usage)
        self.assertIn("python ai/ai.py done", usage)
        self.assertIn("skips the checks", usage)
        self.assertIn("exactly those patch hashes", usage)
        self.assertIn("never uses `git add -A`", usage)
        self.assertIn("python ai/ai.py audit", usage)
        self.assertIn("ONE command per line", usage)
        self.assertIn("after every 5 archived waves", usage)
        self.assertIn("python ai/ai.py status", usage)

    # ---- P2-8: audit ------------------------------------------------------------

    def test_audit_blocked_with_active_plan(self):
        self.setup_project()
        r = self.tool("audit")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("no active plan", r.stderr)

    def test_audit_requires_project(self):
        r = self.tool("audit")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("initialization", r.stderr)

    def test_audit_packs_all_project_files(self):
        self.setup_project()
        (self.repo / "ai" / "TASKS.md").unlink()
        r = self.tool("audit")
        self.assertEqual(r.returncode, 0, r.stdout)
        zp = self.repo / "ai" / "_packs" / "audit-1.zip"
        self.assertTrue(zp.exists())
        z = zipfile.ZipFile(zp)
        names = z.namelist()
        for expected in ("PROMPT.md", "META.md", "src/app.py", "README.md", "check_ok.py",
                         "ai/PROJECT.md", "ai/INDEX.md", "ai/BACKLOG.md"):
            self.assertIn(expected, names)
        self.assertIn("Part 1 of 1", z.read("META.md").decode())
        self.assertIn("NO patch", z.read("META.md").decode())
        self.assertIn("# Role: Auditor", z.read("PROMPT.md").decode())

    def test_audit_prompt_required_sections(self):
        text = (TEMPLATE / "ai" / "prompts" / "audit.md").read_text(encoding="utf-8")
        self.assertIn("# Role: Auditor", text)
        self.assertIn("docs with the actual code", text)
        self.assertIn("crashes", text)
        self.assertIn("skip existing cases", text)
        self.assertIn("BACKLOG.md with the goals in PROJECT.md", text)
        self.assertIn("Severity", text)
        self.assertIn("Evidence", text)
        self.assertIn("verified by reading", text)
        self.assertIn("suspected", text)
        self.assertIn("Backlog: ONE line", text)
        self.assertIn("no code changes", text.lower() + text)  # prompt says no code changes

    def test_next_suggests_audit_after_5_waves(self):
        self.setup_project()
        (self.repo / "ai" / "TASKS.md").unlink()
        for i in range(1, 5):
            (self.repo / "ai" / "history" / f"T{i}-T{i}").mkdir(parents=True)
        r = self.tool("next")
        self.assertNotIn("consider an audit", r.stdout)
        (self.repo / "ai" / "history" / "T5-T5").mkdir()
        r = self.tool("next")
        self.assertIn("consider an audit", r.stdout)
        self.assertIn("python ai/ai.py audit", r.stdout)

    # ---- hardening: renames, special file modes, applied patches, status -------

    def rename_patch(self, source="src/app.py"):
        return ("diff --git a/%s b/ai/summaries/T1.txt\n" % source
                + "similarity index 100%\n"
                + f"rename from {source}\n"
                + "rename to ai/summaries/T1.txt\n")

    def test_rename_section_rejected(self):
        self.setup_project()
        self.run_next_until_applied()
        self.write("ai/patches/T1.patch", self.rename_patch())
        r = self.tool("next")
        self.assertIn("rename", r.stdout)
        self.assertIn("not supported", r.stdout)

    def test_applied_rename_rejected(self):
        # `next` used to skip already-applied patches without any path validation;
        # the source is a file the plan does not name, so patch validation is what fires
        self.setup_project()
        self.run_next_until_applied(apply=False)
        self.write("ai/patches/T1.patch", self.rename_patch("check_ok.py"))
        r = self.git("apply", "--recount", "ai/patches/T1.patch")
        self.assertEqual(r.returncode, 0, r.stderr)
        r = self.tool("next")
        self.assertIn("not supported", r.stdout)

    def test_symlink_new_file_rejected(self):
        # the summaries file is inside the allowed set, so only the mode check sees this
        self.setup_project()
        self.run_next_until_applied(apply=False)
        link = ("diff --git a/src/app.py b/src/app.py\n"
                "--- a/src/app.py\n+++ b/src/app.py\n"
                "@@ -1,2 +1,2 @@\n def main():\n-    print('v1')\n+    print('v2')\n"
                "diff --git a/ai/summaries/T1.txt b/ai/summaries/T1.txt\n"
                "new file mode 120000\n--- /dev/null\n+++ b/ai/summaries/T1.txt\n"
                "@@ -0,0 +1 @@\n+/etc/passwd\n")
        self.write("ai/patches/T1.patch", link)
        r = self.tool("next")
        self.assertIn("non-regular file mode", r.stdout)
        self.assertIn("120000", r.stdout)

    def test_index_lists_skipped_files(self):
        self.setup_project()
        self.write("big.dat", "x" * (210 * 1024))
        (self.repo / "raw.bin").write_bytes(b"\x00\xff" * 64)
        r = self.tool("index")
        self.assertEqual(r.returncode, 0, r.stdout)
        index = self.read("ai/INDEX.md")
        self.assertIn("big.dat", index)
        self.assertIn("too large", index)
        self.assertIn("raw.bin", index)
        self.assertIn("not UTF-8", index)

    def test_start_archive_notes_partial_view(self):
        for i in range(4):
            self.write(f"src/mod{i}.py", "# " + "x" * 80000 + "\n")
        r = self.tool("next")
        self.assertIn("Initialization, 2 archive(s)", r.stdout)
        meta = zipfile.ZipFile(self.repo / "ai" / "_packs" / "start-1.zip").read("META.md").decode()
        self.assertIn("part 1 of 2", meta)
        self.assertIn("separate chats", meta)
        self.assertIn("ask the user", meta)

    def test_commit_failure_keeps_patches_in_history(self):
        self.setup_project()
        hook = self.repo / ".git" / "hooks" / "pre-commit"
        hook.write_text("#!/bin/sh\nexit 1\n")
        hook.chmod(0o755)
        self.save_t1_and_apply()
        r = self.tool("done", answers=["y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("git commit FAILED", r.stdout)
        self.assertTrue((self.repo / "ai" / "history" / "T1-T1" / "patches" / "T1.patch").exists())
        self.assertFalse((self.repo / "ai" / "patches" / "T1.patch").exists())

    def test_status_shows_plan_and_waves(self):
        self.setup_project()
        self.save_t1_and_apply()
        r = self.tool("status")
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("Plan:", r.stdout)
        self.assertIn("T1 change app", r.stdout)
        self.assertIn("applied", r.stdout)
        r = self.tool("done", answers=["y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        r = self.tool("status")
        self.assertIn("Archived waves: 1", r.stdout)
        self.assertIn("No active plan", r.stdout)

    def test_readme_and_usage_cover_new_rules(self):
        readme = (TEMPLATE / "ai" / "README.md").read_text(encoding="utf-8")
        self.assertIn("rename from/to", readme)
        self.assertIn("symlinks", readme)
        usage = (TEMPLATE / "ai" / "USAGE.md").read_text(encoding="utf-8")
        self.assertIn("python ai/ai.py status", usage)
        self.assertIn("history/<wave>/patches/", usage)
        self.assertIn("non-regular file modes", usage)

    # ---- prompt rule changes -----------------------------------------------------

    def test_plan_doc_sync_rule(self):
        text = (TEMPLATE / "ai" / "prompts" / "plan.md").read_text(encoding="utf-8")
        self.assertIn("user-visible behavior", text)
        self.assertIn("must update the related docs", text)
        self.assertIn("the same plan must contain another task that does", text)

    def test_command_format_rules_in_prompts(self):
        start = (TEMPLATE / "ai" / "prompts" / "start.md").read_text(encoding="utf-8")
        self.assertIn("ONE command per line", start)
        self.assertIn("No pipes, redirects, `&&`, `;` or `$`", start)
        self.assertIn("stopping at the first failure", start)
        plan = (TEMPLATE / "ai" / "prompts" / "plan.md").read_text(encoding="utf-8")
        self.assertIn("No pipes, redirects, `&&`, `;` or `$`", plan)

    def test_tiny_task_doctrine_in_prompts_and_plan_meta(self):
        plan = (TEMPLATE / "ai" / "prompts" / "plan.md").read_text(encoding="utf-8")
        self.assertIn("ONE function", plan)
        self.assertIn("ONE test", plan)
        self.assertIn("WHOLE files, never fragments", plan)
        self.assertIn("split the FILE, not the task's view", plan)
        readme = (TEMPLATE / "ai" / "README.md").read_text(encoding="utf-8")
        self.assertIn("at most ~45 words", readme)
        self.assertIn("its API", readme)
        self.assertIn("how it works", readme)
        self.setup_project()
        (self.repo / "ai" / "TASKS.md").unlink()
        self.tool("next")
        with zipfile.ZipFile(self.repo / "ai" / "_packs" / "plan.zip") as z:
            meta = z.read("META.md").decode()
        self.assertIn("Tasks are tiny", meta)
        self.assertIn("WHOLE files, never fragments", meta)
        self.assertIn("LARGE", meta)

    def test_large_file_is_marked_and_reported(self):
        self.setup_project()
        self.write("src/big.py", "\n".join(f"line_{i} = {i}" for i in range(9000)) + "\n")
        self.tool("index")
        self.assertIn("(LARGE:", self.read("ai/INDEX.md"))
        r = self.tool("status")
        self.assertIn("file(s) over 64 KB", r.stdout)
        self.assertIn("src/big.py", r.stdout)


    def test_project_own_tools_dir_is_visible_and_changeable(self):
        self.write("tools/build.py", "print('x')\n")
        r = self.tool("index")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("tools/build.py", self.read("ai/INDEX.md"))
        self.assertNotIn("\nai/", self.read("ai/INDEX.md"))

    def test_project_own_root_ai_py_is_indexed(self):
        self.write("ai.py", "print('project file')\n")
        r = self.tool("index")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("\nai.py |", self.read("ai/INDEX.md"))

    def test_packs_live_inside_ai(self):
        self.write("src/app.py", "print(1)\n")
        r = self.tool("next")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertTrue((self.repo / "ai" / "_packs" / "start-1.zip").is_file())
        self.assertFalse((self.repo / "_packs").exists())
        st = self.git("status", "--porcelain", "--untracked-files=all").stdout
        self.assertNotIn("_packs", st)

    def test_summarize_name_is_unique_per_run(self):
        self.write("src/app.py", "print(1)\n")
        self.write("ai/summaries/T0-s1.txt", "src/app.py | x\n")
        import importlib.util
        spec = importlib.util.spec_from_file_location("ai_repo", self.repo / "ai" / "ai.py")
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        self.assertEqual(mod.summarize_name(), "ai/summaries/T0-s2.txt")


    # ---- hygiene: dry runs, rollback, skipped checks, health, compact -------------

    def prepare_applied_wave(self, **kw):
        """Plan T1, save its patch, integrate it (patch applied, checks passed)."""
        self.setup_project(**kw)
        self.run_next_until_applied(apply=False)
        r = self.tool("integrate", answers=["y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)

    def test_integrate_dry_run_changes_nothing(self):
        self.setup_project()
        self.run_next_until_applied(apply=False)
        r = self.tool("integrate", "--dry-run")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("Dry run", r.stdout)
        self.assertIn("src/app.py", r.stdout)
        self.assertIn("print('v1')", self.read("src/app.py"))
        self.assertIsNone(self.state())

    def test_done_dry_run_changes_nothing(self):
        self.prepare_applied_wave()
        before = self.git("status", "--porcelain").stdout
        r = self.tool("done", "--dry-run")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("Dry run", r.stdout)
        self.assertIn("would be skipped", r.stdout)
        self.assertTrue((self.repo / "ai" / "TASKS.md").exists())
        self.assertEqual(self.git("status", "--porcelain").stdout, before)

    def test_done_dry_run_refuses_when_not_applied(self):
        self.setup_project()
        self.run_next_until_applied(apply=False)
        r = self.tool("done", "--dry-run")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("not applied", r.stdout + r.stderr)

    def test_rollback_undoes_applied_wave(self):
        self.prepare_applied_wave()
        self.assertIn("v2", self.read("src/app.py"))
        r = self.tool("rollback", "--dry-run")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("v2", self.read("src/app.py"))
        r = self.tool("rollback")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("v1", self.read("src/app.py"))
        self.assertFalse((self.repo / "ai" / "summaries" / "T1.txt").exists())
        self.assertIsNone(self.state())
        self.assertTrue((self.repo / "ai" / "patches" / "T1.patch").exists())
        r = self.tool("rollback")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("nothing to roll back", r.stdout + r.stderr)

    def test_rollback_refuses_after_later_edit(self):
        self.prepare_applied_wave()
        self.write("src/app.py", "def main():\n    print('edited by hand')\n")
        r = self.tool("rollback")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("edited by hand", self.read("src/app.py"))
        self.assertTrue((self.repo / "ai" / "summaries" / "T1.txt").exists())

    def test_skipped_check_is_reported_not_failed(self):
        self.write("check_skip.py", "import sys\nprint('qemu missing')\nsys.exit(77)\n")
        self.git("add", "-A")
        self.setup_project(test_cmd="python check_skip.py")
        self.run_next_until_applied(apply=False)
        r = self.tool("integrate", answers=["y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("SKIPPED", r.stdout)
        self.assertIn("NOT VERIFIED", r.stdout)
        self.assertEqual(self.state()["skipped"], [["tests", "python check_skip.py"]])
        st = self.tool("status")
        self.assertIn("NOT VERIFIED", st.stdout)
        r = self.tool("done", answers=["y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("NOT VERIFIED", self.read("ai/LOG.md"))
        self.assertIn("NOT VERIFIED", self.git("log", "-1", "--format=%B").stdout)

    def test_done_gate_for_skipped_checks(self):
        self.write("check_skip.py", "import sys\nsys.exit(77)\n")
        self.git("add", "-A")
        self.setup_project(task_check="python check_skip.py")
        self.run_next_until_applied(apply=False)
        self.assertEqual(self.tool("integrate", answers=["y", "y"]).returncode, 0)
        r = self.tool("done")  # no terminal
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("Refusing to archive with unverified checks", r.stdout + r.stderr)
        self.assertTrue((self.repo / "ai" / "TASKS.md").exists())
        r = self.tool("done", answers=["n"])
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("Not archived", r.stdout + r.stderr)
        self.assertIn("Check: line of a task was skipped", r.stdout)
        self.assertTrue((self.repo / "ai" / "TASKS.md").exists())
        r = self.tool("done", "--allow-skipped")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertFalse((self.repo / "ai" / "TASKS.md").exists())

    def test_done_refuses_when_wave_was_undone_by_hand(self):
        self.prepare_applied_wave()
        self.git("checkout", "--", "src/app.py")
        r = self.tool("done")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("no longer in the working tree", r.stdout)
        self.assertIn("T1.patch is not applied", r.stdout)
        self.assertTrue((self.repo / "ai" / "TASKS.md").exists())

    def test_done_allows_later_hand_edits_of_the_wave_files(self):
        self.prepare_applied_wave()
        self.write("src/app.py", "def main():\n    print('v2 tweaked by hand')\n")
        r = self.tool("done")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_done_reruns_checks_when_test_cmd_changed_after_integrate(self):
        self.prepare_applied_wave()
        self.write("ai/test.cmd", FAIL + "\n")
        r = self.tool("done", answers=["y", "y"])
        self.assertIn("Running tests", r.stdout)
        self.assertNotEqual(r.returncode, 0)
        self.assertTrue((self.repo / "ai" / "TASKS.md").exists())

    def test_approval_prompt_warns_about_scripts_changed_by_the_wave(self):
        self.setup_project(test_cmd="sh tools/x.sh")
        self.write("ai/TASKS.md", "# Wave 1\n\n## T1 change app\nFiles: src/app.py, tools/x.sh (new)\n"
                   "Read:\nDo: change greeting.\nCheck: -\n")
        self.git("add", "-A")
        self.git("commit", "-qm", "plan")
        self.tool("next")
        self.write("ai/patches/T1.patch", self.t1_text() + self.new_file_section("tools/x.sh", "exit 0"))
        r = self.tool("integrate", answers=["y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("changed in the working tree and may be run by this command: tools/x.sh", r.stdout)

    def test_plan_staleness_uses_git_time_not_mtime(self):
        self.setup_project()
        self.git("add", "-A")
        self.git("commit", "-qm", "plan")
        clone = self.base / "clone"
        subprocess.run(["git", "clone", "-q", str(self.repo), str(clone)], check=True)
        t = os.stat(clone / "src" / "app.py").st_mtime + 100  # a checkout may stamp files in any order
        os.utime(clone / "src" / "app.py", (t, t))
        r = subprocess.run([sys.executable, "ai/ai.py", "next"], cwd=clone, capture_output=True, text=True)
        self.assertNotIn("changed after the plan", r.stdout)
        # a real later commit does count
        time_later = "2099-01-01T00:00:00+00:00"
        self.write("src/app.py", "def main():\n    print('later')\n")
        self.git("add", "-A")
        subprocess.run(["git", "commit", "-qm", "later", "--date", time_later], cwd=self.repo,
                       env={**os.environ, "GIT_COMMITTER_DATE": time_later}, check=True)
        r = self.tool("next")
        self.assertIn("src/app.py changed after the plan was written", r.stdout)

    def test_replan_keeps_files_read_and_check_in_backlog(self):
        self.setup_project()
        self.write("ai/TASKS.md", "# Wave 1\n\n## T1 change app\nFiles: src/app.py\nRead: README.md\n"
                   "Do: change the greeting\nand keep the signature.\nCheck: python check_ok.py\n")
        r = self.tool("replan")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        bl = self.read("ai/BACKLOG.md")
        self.assertIn("change the greeting and keep the signature.", bl)
        self.assertIn("| Files: src/app.py | Read: README.md | Check: python check_ok.py", bl)

    def test_status_does_not_write_index(self):
        self.setup_project()
        (self.repo / "ai" / "TASKS.md").unlink()
        self.assertFalse((self.repo / "ai" / "INDEX.md").exists())
        r = self.tool("status")
        self.assertIn("INDEX.md is out of date", r.stdout)
        self.assertFalse((self.repo / "ai" / "INDEX.md").exists())
        self.tool("index")
        self.assertNotIn("out of date", self.tool("status").stdout)

    def test_doc_names_are_checked_against_sources(self):
        self.setup_project()
        (self.repo / "ai" / "TASKS.md").unlink()
        self.write("src/cli.py", "import sys\nFLAG = '--verbose'\ndef run_all():\n    pass\n")
        self.write("README.md", "# Demo\n\nUse `--verbose`, `--quiet`, `run_all()`, `build_index()`, "
                   "`snake_case` and `max_len_x`.\n")
        r = self.tool("status")
        self.assertIn("flag/function name(s) in docs occur in no source file", r.stdout)
        drift = self.drift_from_audit()
        for gone in ("--quiet", "build_index", "snake_case", "max_len_x"):
            self.assertIn(f"`{gone}`", drift)
        for ok in ("--verbose", "run_all"):
            self.assertNotIn(f"`{ok}`", drift)
        self.write("ai/drift_ignore.txt", "# planned\n--quiet\nbuild_index\nsnake_case\nmax_len_x\n")
        self.assertIn("Health: OK", self.tool("status").stdout)

    def drift_from_audit(self):
        r = self.tool("audit")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        with zipfile.ZipFile(self.repo / "ai" / "_packs" / "audit-1.zip") as z:
            return z.read("DRIFT.txt").decode()

    def test_missing_command_is_a_clean_failure(self):
        self.setup_project(test_cmd="no_such_tool_xyz --flag")
        self.run_next_until_applied(apply=False)
        r = self.tool("integrate", answers=["y", "y"])
        self.assertEqual(r.returncode, 1, r.stdout)
        self.assertIn("command not found: no_such_tool_xyz", r.stdout)
        self.assertIn("v1", self.read("src/app.py"))  # rolled back as for any failed check

    def test_status_health_finds_state_problems(self):
        self.setup_project()
        (self.repo / "ai" / "TASKS.md").unlink()
        self.write("ai/LOG.md", "T5 something\n")
        self.write("ai/summaries/base.txt", "src/app.py | demo\nREADME.md | d\ncheck_ok.py | c\n"
                   "check_fail.py | c\nold/gone.py | removed file\n")
        self.write("README.md", "# Demo\n\nSee `docs/missing.md` and `src/app.py` and `build/out.bin`.\n")
        r = self.tool("status")
        self.assertIn("counter.txt is 0 but LOG.md already lists T5", r.stdout)
        self.assertIn("old/gone.py", r.stdout)
        self.assertIn("docs/missing.md", r.stdout)
        self.assertNotIn("src/app.py (in", r.stdout)
        self.assertNotIn("build/out.bin", r.stdout)

    def test_status_health_ok_when_clean(self):
        self.setup_project()
        (self.repo / "ai" / "TASKS.md").unlink()
        r = self.tool("status")
        self.assertIn("Health: OK", r.stdout, r.stdout)

    def test_clean_removes_packs_and_caches(self):
        self.setup_project()
        self.tool("next")
        self.assertTrue(list((self.repo / "ai" / "_packs").glob("*.zip")))
        (self.repo / "ai" / "__pycache__").mkdir()
        (self.repo / "ai" / "__pycache__" / "x.pyc").write_bytes(b"x")
        r = self.tool("clean")
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertFalse(list((self.repo / "ai" / "_packs").glob("*.zip")))
        self.assertFalse((self.repo / "ai" / "__pycache__").exists())

    def test_done_cleans_obsolete_packs(self):
        self.prepare_applied_wave()
        self.assertTrue(list((self.repo / "ai" / "_packs").glob("*.zip")))
        self.assertEqual(self.tool("done").returncode, 0)
        self.assertFalse(list((self.repo / "ai" / "_packs").glob("*.zip")))

    def test_compact_folds_log_and_summaries(self):
        self.setup_project()
        (self.repo / "ai" / "TASKS.md").unlink()
        self.write("ai/LOG.md", "".join(f"T{i} task {i} (files: a.c)\n" for i in range(1, 61)) + "! keep me\n")
        self.write("ai/summaries/T7.txt", "src/app.py | newer text\nold/gone.py | stale\n")
        self.write("ai/counter.txt", "60")
        r = self.tool("compact")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        log = self.read("ai/LOG.md")
        self.assertIn("T1-T10 (compacted): task 1; task 2", log)
        self.assertIn("T60 task 60 (files: a.c)", log)
        self.assertNotIn("T5 task 5", log)
        self.assertIn("! keep me", log)
        self.assertEqual(len([ln for ln in log.splitlines() if ln.startswith("T") and "compacted" not in ln]), 40)
        self.assertFalse((self.repo / "ai" / "summaries" / "T7.txt").exists())
        base = self.read("ai/summaries/base.txt")
        self.assertIn("src/app.py | newer text", base)  # a later file overrides base
        self.assertNotIn("old/gone.py", base)
        r = self.tool("compact")
        self.assertIn("nothing to compact", r.stdout)

    def test_compact_refuses_with_active_plan(self):
        self.setup_project()
        r = self.tool("compact")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("no plan is active", r.stdout + r.stderr)

    def test_plan_staleness_warnings(self):
        self.setup_project()
        self.write("ai/counter.txt", "5")
        self.write("ai/TASKS.md", "# Wave 1\n\n## T3 Fix crash in app\nFiles: src/app.py\nRead:\n"
                   "Do: edit `src/nowhere.py` and src/app.py.\nCheck: -\n")
        os.utime(self.repo / "ai" / "TASKS.md", (1000000000, 1000000000))
        r = self.tool("next")
        self.assertIn("T3: ids are not above counter.txt (T5)", r.stdout)
        self.assertIn("T3 looks like a bug fix but has no Check", r.stdout)
        self.assertIn("T3: Do names src/nowhere.py, which does not exist", r.stdout)
        self.assertIn("T3: src/app.py changed after the plan was written", r.stdout)

    def test_archives_carry_a_digest(self):
        self.setup_project()
        self.write("ai/counter.txt", "0")
        self.tool("next")
        with zipfile.ZipFile(self.repo / "ai" / "_packs" / "T1.zip") as z:
            d = z.read("ai/DIGEST.md").decode()
        self.assertIn("Task counter: T0", d)
        self.assertIn("Plan: NOW wave 1 of 1: T1", d)
        self.assertIn("Checks after every wave (ai/test.cmd): python check_ok.py", d)

    def test_audit_archive_lists_doc_drift(self):
        self.setup_project()
        (self.repo / "ai" / "TASKS.md").unlink()
        self.write("README.md", "# Demo\n\nSee `tools/gone.sh`.\n")
        r = self.tool("audit")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        with zipfile.ZipFile(self.repo / "ai" / "_packs" / "audit-1.zip") as z:
            self.assertIn("tools/gone.sh", z.read("DRIFT.txt").decode())


class UnitTest(unittest.TestCase):
    """Pure-function tests of ai.py (no repository needed)."""

    @classmethod
    def setUpClass(cls):
        import importlib.util
        spec = importlib.util.spec_from_file_location("ai_under_test", TEMPLATE / "ai" / "ai.py")
        cls.ai = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(cls.ai)

    def test_hard_denied_is_case_insensitive_and_scoped(self):
        d = self.ai.hard_denied
        for p in ("ai/ai.py", "ai/Test_AI.py", "ai/Ai.py", "AI/PROMPTS/fix.md",
                  ".gitignore", "sub/.gitignore", ".github/workflows/ci.yml", ".GIT/config", "a/.gitattributes"):
            self.assertTrue(d(p), p)
        for p in ("tools/own_script.py", "ai.py", "Ai.py", "src/ai.py", "docs/.gitkeep", "ai/summaries/T1.txt",
                  "ai/PROJECT.md", "src/app.py"):
            self.assertFalse(d(p), p)

    def test_plan_keeps_task_with_hash_line_inside_do(self):
        ai = self.ai
        tmp = Path(tempfile.mkdtemp(prefix="ai-plan-"))
        try:
            plan = tmp / "TASKS.md"
            plan.write_text("# Wave 1\n\n## T1 Demo\nFiles: app.py\nRead: -\nDo: add a function.\n"
                            "# comment line inside Do\n## not a task heading\nCheck: python app.py\n\n"
                            "## Backlog\n- x\n", encoding="utf-8")
            old = ai.TASKS
            ai.TASKS = plan
            try:
                items, backlog = ai.read_plan()
            finally:
                ai.TASKS = old
            self.assertEqual(len(items), 1)
            self.assertEqual(items[0]["check"], "python app.py")
            self.assertIn("comment line inside Do", items[0]["text"])
            self.assertTrue(backlog.startswith("## Backlog"))
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    def test_path_tokens_picks_only_repository_paths(self):
        t = self.ai.path_tokens("Run `sh build.sh test` in `src/app.py`, see `docs/guide.md` and `tools/`, "
                                "`.pomeha`, `https://x.org/a.md`, `a|b`, `build/out.bin`, `read/write`, `x.c`.\n"
                                "```\n`in/fence.c`\n```\n")
        self.assertEqual(t, ["src/app.py", "docs/guide.md", "tools/", "x.c"])


if __name__ == "__main__":
    unittest.main()
