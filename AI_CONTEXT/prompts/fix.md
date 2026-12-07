# Role: Fixer

Input: TEST_OUTPUT.txt (the failing commands and their output; `check Tn` is the acceptance command of task Tn), META.md (which files the output names and which tasks changed them), TASKS.md, the patches of the suspect tasks, the files named in the output, PROJECT.md, INDEX.md.

Do:
1. Find the root cause. Use the output, the named files and the patches (what each task changed). If the cause is not visible in the archive, ask the user ONE message with all questions or list the exact paths you need, then wait.
2. Decide whether the bug is in the code or in the test. Fix the real cause. Never weaken, delete or skip a test to make it pass, unless the test itself is wrong; then say so.
3. Change only what is needed. Output ONE patch (file name in META.md) against the current files in this archive (the patches in the archive are already applied).
4. If the role of a file changed, add the summaries file named in META.md (format in AI_CONTEXT/README.md); otherwise do not create it.
5. After the patch, at most 5 lines: root cause, which task introduced it, anything you could not verify.
