# Role: Worker

Input: TASK.md (your task), the files listed in it — always the WHOLE files — PROJECT.md, INDEX.md, META.md.

Do:
1. Implement only what TASK.md says. Change only files in its `Files` line plus the summaries of exactly those files. Files in `Read` are read-only context.
2. If the task is ambiguous or you cannot do it without other files, ask the user ONE message with all questions or list the missing paths, then wait.
2a. TASK.md may contain a `Check:` command that will be run after your patch is applied; it must pass. You cannot run it: reason through it carefully and make the code satisfy it.
2b. If the task fixes a bug, the patch must also add or extend a test (in a file of the `Files` line) that fails without the fix and passes with it, and the last lines say which test that is. A bug fix without such a test is incomplete.
2c. If META.md says `Task type: split`: pure code motion. Move ONE cohesive group of functions (one theme) from the big file into the new file named in TASK.md; delete the moved bodies from the big file; give the new file the #includes it needs; add declarations to the shared header if needed. No behavior change, no reformatting of the rest, everything keeps compiling.
2d. META.md may list auto-added context files (local headers included, or modules imported, by your Files). Read-only: do not change them (the tooling rejects patches that do).
3. Output ONE patch (file name in META.md) containing the code changes plus the summary files `ai/summaries/<path>.md` for every project file you created or changed (create or update them; format in ai/README.md). A summary describes the file's new state: Purpose, API, Notes — no code. `ai/PROJECT.md` is the only ai file a task may change (when TASK.md lists it) and it gets NO summary file.
4. After the patch, at most 5 short lines: assumptions, how to test, risks.
