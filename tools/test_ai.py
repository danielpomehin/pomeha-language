#!/usr/bin/env python3
"""Tests for tools/ai.py — standard library only, no dependencies.

Run from anywhere: python tools/test_ai.py

Every test builds its own throwaway git repository (temp dir), installs the
workflow system (tools/ai.py + AI_CONTEXT/) into it and drives the real
command line. Interactive [y/N] prompts are answered through a pty.
"""
import json, os, pty, shutil, subprocess, sys, tempfile, termios, unittest, zipfile
from pathlib import Path

TEMPLATE = Path(__file__).resolve().parent.parent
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
        (self.repo / "tools").mkdir()
        shutil.copy(TEMPLATE / "tools" / "ai.py", self.repo / "tools" / "ai.py")
        shutil.copytree(TEMPLATE / "AI_CONTEXT", self.repo / "AI_CONTEXT")
        (self.repo / ".gitignore").write_text("_packs/\n")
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
        """Run tools/ai.py in the throwaway repo; `answers` feed a pty for [y/N] prompts."""
        if answers is None:
            return subprocess.run([sys.executable, "tools/ai.py", *args], cwd=self.repo,
                                  capture_output=True, text=True)
        m, s = pty.openpty()
        attrs = termios.tcgetattr(s)
        attrs[3] &= ~termios.ECHO
        termios.tcsetattr(s, termios.TCSANOW, attrs)
        p = subprocess.Popen([sys.executable, "tools/ai.py", *args], cwd=self.repo,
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
        p = self.repo / "AI_CONTEXT" / "state.json"
        return json.loads(p.read_text(encoding="utf-8")) if p.exists() else None

    def setup_project(self, test_cmd=OK, task_check=OK, waves=1, backlog=True):
        self.write("AI_CONTEXT/PROJECT.md", "# Project\n\n## Goals and priorities\n- demo\n\n## Stack\n- python\n")
        self.write("README.md", "# Demo\n\nRun: python src/app.py\n")
        self.write("src/app.py", "def main():\n    print('v1')\n")
        self.write("check_ok.py", "import sys\nsys.exit(0)\n")
        self.write("check_fail.py", "import sys\nsys.exit(3)\n")
        self.write("AI_CONTEXT/summaries/base.txt",
                   "src/app.py | demo entry\nREADME.md | docs\ncheck_ok.py | ok check\n"
                   "check_fail.py | failing check\ntools/ai.py | workflow tool\n")
        self.write("AI_CONTEXT/test.cmd", test_cmd + "\n")
        self.git("add", "-A")
        self.git("commit", "-qm", "base")
        lines = ["# Wave 1", "", "## T1 change app", "Files: src/app.py", "Read:", "Do: change greeting.",
                 f"Check: {task_check}", ""]
        if waves > 1:
            lines += ["# Wave 2", "", "## T2 later work", "Files: src/app.py", "Read:",
                      "Do: depends on T1.", "Check: -", ""]
        if backlog:
            lines += ["## Backlog", "- later stuff", ""]
        self.write("AI_CONTEXT/TASKS.md", "\n".join(lines))

    def t1_text(self, plus="+    print('v2')", sums="AI_CONTEXT/summaries/T1.txt"):
        return self.change_line_patch("    print('v1')", plus[1:], sums)

    def change_line_patch(self, old, new, sums="AI_CONTEXT/summaries/T1.txt",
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
        self.write("AI_CONTEXT/patches/T1.patch", self.t1_text(**kw))
        r = self.git("apply", "--recount", "AI_CONTEXT/patches/T1.patch")
        self.assertEqual(r.returncode, 0, r.stderr)

    def run_next_until_applied(self, apply=True):
        r = self.tool("next")
        self.assertEqual(r.returncode, 0, r.stdout)
        self.write("AI_CONTEXT/patches/T1.patch", self.t1_text())
        if apply:
            r = self.git("apply", "--recount", "AI_CONTEXT/patches/T1.patch")
            self.assertEqual(r.returncode, 0, r.stderr)
        r = self.tool("next")
        self.assertEqual(r.returncode, 0, r.stdout)
        return r

    # ---- P0-1: the fix flow is a dead end -----------------------------------

    def test_fix_flow_not_dead_end(self):
        self.setup_project(test_cmd=FAIL, waves=2)
        self.run_next_until_applied()
        self.git("apply", "--recount", "AI_CONTEXT/patches/T1.patch")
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
                                      sums="AI_CONTEXT/summaries/T1-fix1.txt")
               + "diff --git a/AI_CONTEXT/test.cmd b/AI_CONTEXT/test.cmd\n"
                 "--- a/AI_CONTEXT/test.cmd\n+++ b/AI_CONTEXT/test.cmd\n"
                 "@@ -1 +1 @@\n-python check_fail.py\n+python check_ok.py\n")
        self.write("AI_CONTEXT/patches/fix.patch", fix)
        r = self.git("apply", "--recount", "AI_CONTEXT/patches/fix.patch")
        self.assertEqual(r.returncode, 0, r.stderr)
        # done #2: trusts the recorded wave verification, confirms the test.cmd change,
        # runs the checks again (fix.patch changed the hashes) and archives
        r = self.tool("done", answers=["y", "y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("Wave archived", r.stdout)
        self.assertIsNone(self.state())  # the record is cleared when the wave is archived
        names = self.commit_names()
        for expected in ("src/app.py", "AI_CONTEXT/LOG.md", "AI_CONTEXT/INDEX.md", "AI_CONTEXT/counter.txt",
                         "AI_CONTEXT/TASKS.md", "AI_CONTEXT/history/T1-T1/TASKS.md", "AI_CONTEXT/test.cmd",
                         "AI_CONTEXT/summaries/T1.txt", "AI_CONTEXT/summaries/T1-fix1.txt"):
            self.assertIn(expected, names, "commit misses " + expected)
        self.assertEqual(self.git("status", "--porcelain").stdout.strip(), "")

    def test_state_record_invalidated_by_replaced_patch(self):
        self.setup_project()
        self.run_next_until_applied(apply=False)
        self.assertEqual(self.tool("integrate", answers=["y", "y"]).returncode, 0)
        self.assertEqual(self.state()["tasks"], ["T1"])
        # the recorded patch file itself is replaced by content that is not applied
        self.write("AI_CONTEXT/patches/T1.patch", self.t1_text(plus="+    print('v9')"))
        r = self.tool("done")
        self.assertEqual(r.returncode, 1)
        self.assertIn("T1.patch is not applied", r.stdout)

    # ---- P0-2: task file restriction bypass ----------------------------------

    def test_hidden_unified_section_rejected(self):
        self.setup_project()
        self.run_next_until_applied()
        hidden = ("--- a/README.md\n+++ b/README.md\n@@ -1,3 +1,4 @@\n"
                  " # Demo\n \n+HIDDEN CHANGE\n Run: python src/app.py\n") + self.t1_text()
        self.write("AI_CONTEXT/patches/T1.patch", hidden)
        r = self.tool("next")
        self.assertIn("README.md", r.stdout)
        self.assertIn("outside its allowed set", r.stdout)

    def test_hard_denied_paths(self):
        self.setup_project()
        self.run_next_until_applied()
        cases = {
            "tools/evil.py": self.new_file_section("tools/evil.py", "evil\n"),
            "AI_CONTEXT/prompts/new.md": self.new_file_section("AI_CONTEXT/prompts/new.md", "hi\n"),
            ".gitignore": ("diff --git a/.gitignore b/.gitignore\n--- a/.gitignore\n+++ b/.gitignore\n"
                           "@@ -1 +1,2 @@\n _packs/\n+secret\n"),
        }
        for path, section in cases.items():
            with self.subTest(path=path):
                self.write("AI_CONTEXT/patches/T1.patch", section + self.t1_text())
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
        start = (self.new_file_section("AI_CONTEXT/PROJECT.md", "# Project\n")
                 + self.new_file_section("AI_CONTEXT/test.cmd", "python check.py\n")
                 + self.new_file_section("AI_CONTEXT/summaries/T0-1.txt", "src/app.py | demo\nREADME.md | docs\n"))
        self.write("AI_CONTEXT/patches/start-1.patch", start)
        r = self.tool("next")  # not interactive: must refuse
        self.assertIn("needs your confirmation", r.stdout)
        r = self.tool("next", answers=["n"])
        self.assertIn("not approved", r.stdout)
        r = self.tool("next", answers=["y", "y", "y"])
        self.assertNotIn("not approved", r.stdout)
        self.assertIn("git apply --recount AI_CONTEXT/patches/start-1.patch", r.stdout)
        self.assertIn("start-1.patch", self.state()["approved"])

    def test_merged_patch_allowed_set(self):
        self.setup_project()
        self.write("AI_CONTEXT/TASKS.md",
                   "# Wave 1\n\n## T1 change app\nFiles: src/app.py\nRead:\nDo: change greeting.\nCheck: -\n\n"
                   "## T2 update docs\nFiles: README.md\nRead:\nDo: document the greeting.\nCheck: -\n\n"
                   "## Backlog\n- later\n")
        self.write("AI_CONTEXT/patches/T1.patch", self.t1_text())
        t2 = ("diff --git a/README.md b/README.md\n--- a/README.md\n+++ b/README.md\n"
              "@@ -1,3 +1,4 @@\n # Demo\n \n Run: python src/app.py\n+Use the tool.\n"
              ) + self.new_file_section("AI_CONTEXT/summaries/T2.txt", "README.md | docs with usage\n")
        self.write("AI_CONTEXT/patches/T2.patch", t2)
        r = self.tool("next")
        self.assertIn("merged by the script", r.stdout)
        poisoned = self.read("AI_CONTEXT/patches/merged.patch") + self.new_file_section("notes.md", "extra\n")
        self.write("AI_CONTEXT/patches/merged.patch", poisoned)
        r = self.tool("next")
        self.assertIn("notes.md", r.stdout)
        self.assertIn("outside its allowed set", r.stdout)

    def test_summarize_patch_allowed_set(self):
        self.setup_project()
        (self.repo / "AI_CONTEXT" / "summaries" / "base.txt").unlink()
        r = self.tool("next")
        self.assertIn("have no summary", r.stdout)
        bad = ("diff --git a/src/app.py b/src/app.py\n--- a/src/app.py\n+++ b/src/app.py\n"
               "@@ -1,2 +1,2 @@\n def main():\n-    print('v1')\n+    print('S')\n"
               ) + self.new_file_section("AI_CONTEXT/summaries/T0-s1.txt", "src/app.py | x\n")
        self.write("AI_CONTEXT/patches/summarize.patch", bad)
        r = self.tool("next")
        self.assertIn("outside its allowed set", r.stdout)
        self.assertIn("src/app.py", r.stdout)
        self.write("AI_CONTEXT/patches/summarize.patch",
                   self.new_file_section("AI_CONTEXT/summaries/T0-s1.txt", "src/app.py | demo entry\nREADME.md | docs\n"))
        r = self.tool("next")
        self.assertIn("git apply --recount AI_CONTEXT/patches/summarize.patch", r.stdout)

    # ---- P0-3: test.cmd chaining ---------------------------------------------

    def test_test_cmd_lines_all_run(self):
        self.setup_project(test_cmd="python mk1.py\npython mk2.py", task_check="-")
        self.write("mk1.py", "open('AI_CONTEXT/marker1', 'w').write('1')\n")
        self.write("mk2.py", "open('AI_CONTEXT/marker2', 'w').write('2')\n")
        self.save_t1_and_apply()
        r = self.tool("done", answers=["y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertTrue((self.repo / "AI_CONTEXT" / "marker1").exists())
        self.assertTrue((self.repo / "AI_CONTEXT" / "marker2").exists())

    def test_test_cmd_stops_at_first_failure(self):
        self.setup_project(test_cmd=f"python mk1.py\n{FAIL}\npython mk2.py", task_check="-")
        self.write("mk1.py", "open('AI_CONTEXT/marker1', 'w').write('1')\n")
        self.write("mk2.py", "open('AI_CONTEXT/marker2', 'w').write('2')\n")
        self.save_t1_and_apply()
        r = self.tool("done", answers=["y", "y"])
        self.assertEqual(r.returncode, 1, r.stdout)
        self.assertIn("Cycle not archived", r.stdout)
        self.assertTrue((self.repo / "AI_CONTEXT" / "marker1").exists())
        self.assertFalse((self.repo / "AI_CONTEXT" / "marker2").exists())
        self.assertIn("Not running tests", r.stdout)
        self.assertIn("python mk2.py", r.stdout)

    def test_shell_operators_still_rejected(self):
        self.setup_project(test_cmd="python mk1.py && python mk2.py", task_check="-")
        self.write("mk1.py", "open('AI_CONTEXT/marker1', 'w').write('1')\n")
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
        self.assertFalse((self.repo / "AI_CONTEXT" / "TASKS.md").exists())
        names = self.commit_names()
        for expected in ("src/app.py", "AI_CONTEXT/LOG.md", "AI_CONTEXT/TASKS.md", "AI_CONTEXT/INDEX.md",
                         "AI_CONTEXT/counter.txt", "AI_CONTEXT/BACKLOG.md", "AI_CONTEXT/history/T1-T1/TASKS.md",
                         "AI_CONTEXT/summaries/T1.txt"):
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
        rep = self.read("AI_CONTEXT/INTEGRATION_FAILURE.txt")
        self.assertNotIn("\\n", rep)
        self.assertIn("\n", rep)
        self.assertIn("## tests — exit 3", rep)
        self.assertIn("$ python check_fail.py", rep)

    def test_integrate_refusal_stderr_has_real_newlines(self):
        self.setup_project()
        self.run_next_until_applied(apply=False)
        # patch that does not match the worktree: refused before anything changes
        self.write("AI_CONTEXT/patches/T1.patch", self.t1_text(plus="+    print('nope')")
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
        self.assertFalse((self.repo / "AI_CONTEXT" / "summaries" / "T1.txt").exists())
        self.assertIsNone(self.state())  # the applied record was cleared after the rollback
        # task patches and plan are preserved; the failed patch goes into the archive
        self.assertTrue((self.repo / "AI_CONTEXT" / "patches" / "T1.patch").exists())
        z = zipfile.ZipFile(self.repo / "_packs" / "fix.zip")
        names = z.namelist()
        self.assertIn("AI_CONTEXT/patches/T1.patch", names)
        meta = z.read("META.md").decode()
        self.assertIn("REPLACES the failed", meta)
        self.assertIn("merged.patch", meta)
        self.assertIn("NOT applied", meta)
        self.assertIn("Replace mode", z.read("PROMPT.md").decode())
        self.assertIn("python check_fail.py", z.read("TEST_OUTPUT.txt").decode())
        side = json.loads(self.read("AI_CONTEXT/patch_allowed.json"))
        self.assertIn("merged.patch", side)
        self.assertIn("src/app.py", side["merged.patch"])
        self.assertIn("AI_CONTEXT/summaries/T1.txt", side["merged.patch"])

    def test_replace_flow_roundtrip(self):
        self.setup_project(test_cmd=FAIL)
        self.run_next_until_applied(apply=False)
        self.assertEqual(self.tool("integrate", answers=["y", "y"]).returncode, 1)
        # the fixer reply replaces the failed patch: one patch = wave changes + fix
        self.write("AI_CONTEXT/patches/merged.patch", self.t1_text(plus="+    print('v2 fixed')"))
        self.write("AI_CONTEXT/test.cmd", OK + "\n")  # the wrong test script is corrected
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

    def test_done_runs_checks_without_record(self):
        self.setup_project()
        self.run_next_until_applied()
        self.git("apply", "--recount", "AI_CONTEXT/patches/T1.patch")
        r = self.tool("done", answers=["y", "y"])
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("Running tests", r.stdout)
        self.assertNotIn("skipping them", r.stdout)

    def test_done_reruns_checks_when_hashes_change(self):
        self.setup_project()
        self.run_next_until_applied(apply=False)
        self.assertEqual(self.tool("integrate", answers=["y", "y"]).returncode, 0)
        fix = self.change_line_patch("    print('v2')", "    print('v2 fixed')",
                                     sums="AI_CONTEXT/summaries/T1-fix1.txt")
        self.write("AI_CONTEXT/patches/fix.patch", fix)
        r = self.tool("done", answers=["y", "y"])
        self.assertEqual(r.returncode, 1)
        self.assertIn("Running tests", r.stdout)  # hashes differ -> checks must run again
        self.assertIn("outside its allowed set", r.stdout)  # fix.patch was never packed as a fix
        self.assertIn("src/app.py", r.stdout)

    def test_usage_describes_single_main_flow(self):
        usage = (TEMPLATE / "USAGE.md").read_text(encoding="utf-8")
        self.assertIn("The one main flow", usage)
        self.assertIn("python tools/ai.py integrate", usage)
        self.assertIn("python tools/ai.py done", usage)
        self.assertIn("skips the checks", usage)
        self.assertIn("exactly those patch hashes", usage)
        self.assertIn("never uses `git add -A`", usage)
        self.assertIn("python tools/ai.py audit", usage)
        self.assertIn("ONE command per line", usage)
        self.assertIn("after every 5 archived waves", usage)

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
        (self.repo / "AI_CONTEXT" / "TASKS.md").unlink()
        r = self.tool("audit")
        self.assertEqual(r.returncode, 0, r.stdout)
        zp = self.repo / "_packs" / "audit-1.zip"
        self.assertTrue(zp.exists())
        z = zipfile.ZipFile(zp)
        names = z.namelist()
        for expected in ("PROMPT.md", "META.md", "src/app.py", "README.md", "check_ok.py",
                         "AI_CONTEXT/PROJECT.md", "AI_CONTEXT/INDEX.md", "AI_CONTEXT/BACKLOG.md"):
            self.assertIn(expected, names)
        self.assertIn("Part 1 of 1", z.read("META.md").decode())
        self.assertIn("NO patch", z.read("META.md").decode())
        self.assertIn("# Role: Auditor", z.read("PROMPT.md").decode())

    def test_audit_prompt_required_sections(self):
        text = (TEMPLATE / "AI_CONTEXT" / "prompts" / "audit.md").read_text(encoding="utf-8")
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
        (self.repo / "AI_CONTEXT" / "TASKS.md").unlink()
        for i in range(1, 5):
            (self.repo / "AI_CONTEXT" / "history" / f"T{i}-T{i}").mkdir(parents=True)
        r = self.tool("next")
        self.assertNotIn("consider an audit", r.stdout)
        (self.repo / "AI_CONTEXT" / "history" / "T5-T5").mkdir()
        r = self.tool("next")
        self.assertIn("consider an audit", r.stdout)
        self.assertIn("python tools/ai.py audit", r.stdout)

    # ---- prompt rule changes -----------------------------------------------------

    def test_plan_doc_sync_rule(self):
        text = (TEMPLATE / "AI_CONTEXT" / "prompts" / "plan.md").read_text(encoding="utf-8")
        self.assertIn("user-visible behavior", text)
        self.assertIn("must update the related docs", text)
        self.assertIn("the same plan must contain another task that does", text)

    def test_command_format_rules_in_prompts(self):
        start = (TEMPLATE / "AI_CONTEXT" / "prompts" / "start.md").read_text(encoding="utf-8")
        self.assertIn("ONE command per line", start)
        self.assertIn("No pipes, redirects, `&&`, `;` or `$`", start)
        self.assertIn("stopping at the first failure", start)
        plan = (TEMPLATE / "AI_CONTEXT" / "prompts" / "plan.md").read_text(encoding="utf-8")
        self.assertIn("No pipes, redirects, `&&`, `;` or `$`", plan)


if __name__ == "__main__":
    unittest.main()
