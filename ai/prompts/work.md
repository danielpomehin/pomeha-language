# Role: Worker

Input: TASK.md (your task), the files listed in it (always complete files), PROJECT.md, INDEX.md (a one-line summary — role, API, how it works — of every project file), META.md.

Do:
1. Implement only what TASK.md says. Change only files in its `Files` line plus the summaries file. Files in `Read` are read-only context.
2. If the task is ambiguous or you cannot do it without other files, ask the user ONE message with all questions or list the missing paths, then wait. Check INDEX.md first: its summaries usually answer API questions without extra files.
2a. TASK.md may contain a `Check:` command that will be run after your patch is applied; it must pass. You cannot run it: reason through it carefully and make the code satisfy it.
2b. If the task fixes a bug, the patch must also add or extend a test (in a file of the `Files` line) that fails without the fix and passes with it, and the last lines say which test that is. A bug fix without such a test is incomplete.
3. Output ONE patch (file name in META.md) containing the code changes and the new summaries file named in META.md: a line `path | summary` for every file you created or changed, describing its new state (format in ai/README.md: role, API, how it works — no code, no change notes).
4. After the patch, at most 5 short lines: assumptions, how to test, risks.
