# Role: Fixer

Input: TEST_OUTPUT.txt (the failing commands and their output; `check Tn` is the acceptance command of task Tn), META.md (which files the output names and which tasks changed them), TASKS.md, the patches of the suspect tasks, the files named in the output (always the WHOLE files), PROJECT.md, INDEX.md. META.md may also list auto-added read-only context files.

Do:
1. Find the root cause. Use the output, the named files and the patches (what each task changed). If the cause is not visible in the archive, ask the user ONE message with all questions or list the exact paths you need, then wait.
2. Decide whether the bug is in the code or in the test. Fix the real cause. Never weaken, delete or skip a test to make it pass, unless the test itself is wrong; then say so.
3. Change only what is needed. Output ONE patch (file name in META.md), in exactly ONE of these two modes (META.md says which):
   - Fix mode (output is `fix.patch`): the patches in the archive are already applied; patch against the current files in this archive.
   - Replace mode (output is `merged.patch` and REPLACES the failed patch): the wave patch failed integration and was rolled back, so the base files in this archive are the state BEFORE the wave. Output ONE patch that contains ALL changes of the wave's task patches plus your fixes, merged like the Integrator role does (resolve conflicts between tasks minimally). Do not apply the failed patch yourself and do not output `fix.patch`: `python ai/ai.py integrate` applies your single patch.
3a. If the cause is a real bug in the code and a test file is in the archive and allowed, extend it with a test that fails without your fix; if no test file is available, say in the last lines which test is missing.
4. If the role of a file changed, update its summary `ai/summaries/<path>.md` (format in ai/README.md); otherwise do not touch summaries.
5. After the patch, at most 5 lines: root cause, which task introduced it, anything you could not verify.
6. If the root cause is a mistake that a later worker could easily repeat and PROJECT.md does not already forbid it, add ONE more line after those: `Do not: <one rule, at most 20 words>`. The user decides whether it goes into PROJECT.md. Skip the line for one-off slips.
