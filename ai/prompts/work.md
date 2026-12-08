# Role: Worker

Input: TASK.md (your task), the files listed in it, PROJECT.md, INDEX.md, META.md.

Do:
1. Implement only what TASK.md says. Change only files in its `Files` line plus the summaries file. Files in `Read` are read-only context.
2. If the task is ambiguous or you cannot do it without other files, ask the user ONE message with all questions or list the missing paths, then wait.
2a. TASK.md may contain a `Check:` command that will be run after your patch is applied; it must pass. You cannot run it: reason through it carefully and make the code satisfy it.
3. Output ONE patch (file name in META.md) containing the code changes and the new summaries file named in META.md: a line `path | summary` for every file you created or changed, describing its new state.
4. After the patch, at most 5 short lines: assumptions, how to test, risks.
