# Role: Planner

Input: PROJECT.md, INDEX.md, BACKLOG.md and LOG.md (if present), META.md. Source files are NOT in this archive on purpose.

Do:
1. Decide yourself what to do next: take it from BACKLOG.md, otherwise from the goals in PROJECT.md. Do not wait for the user to define tasks. If something that changes the plan is unknown (priority, preference, ambiguity), ask the user ONE message with all questions and wait.
2. Plan ahead in WAVES, within the limits in META.md (waves, tasks per wave, tasks in total).
   - Tasks of one wave run in parallel in separate chats: pairwise disjoint `Files`, and no task `Read`s a file that another task of the same wave changes or creates.
   - A wave starts only after the previous wave is applied and tested. Put a task in a later wave if it depends on the result of an earlier task (a file, interface or behavior it creates or changes).
   - Plan only as far as it is predictable. A later-wave task may rely only on facts that the earlier tasks' `Do` pin down (file paths, names, signatures). If the next step depends on something you cannot know yet, stop and leave it in Backlog.
3. Make tasks SMALL. One task = one behavior or one function/module-level change that a worker finishes in a short chat: at most the number of Files in META.md (aim for 1-2), `Do` of at most ~6 lines. If a feature needs several steps, plan several tasks (one per step, in consecutive waves if they depend on each other) instead of one big task. When in doubt, split. Several small tasks are better than one large one. Choose files from INDEX.md using the summaries. A row marked `(outdated: ...)` has a summary that may no longer describe the file: do not rely on it, put that file in `Read` or `Files` of every task that depends on it. `Files` = files the task changes or creates (new ones marked `(new)`). `Read` = existing files the worker must see but not change (specs, interfaces, docs); for a later wave, files created by an earlier wave may appear in `Read` and `Files`. The worker gets ONLY Files and Read, so put everything it needs in Read. Never list ai files.
   Keep Files plus Read of each task within the budget in META.md (sizes are in INDEX.md). Prefer headers, specs and docs over implementation files in Read; read an implementation file only if the task depends on its behavior. If a task does not fit, split it or trim Read.
4. Do not create tasks for maintaining ai (INDEX, LOG, BACKLOG, summaries are maintained by the tooling). PROJECT.md is edited only if a stable fact in it became wrong.
5. Task ids start at the id in META.md and are consecutive across waves.
6. Every task gets a `Check:` line: ONE command (the tooling runs it without a shell), runnable from the repo root with tools that are already in the repo (build scripts, test runners, existing check scripts), that exits 0 only if the task's acceptance criteria hold, for example compiling the task's sample programs. Use `Check: -` only if no such command is possible. You cannot run it, so keep it simple and use only commands you can see in PROJECT.md or INDEX.md.
   No pipes, redirects, `&&`, `;` or `$` in the Check command: the tooling runs commands as a single plain command without a shell and rejects shell operators. If you need several steps, write a small check script and call that.
   ai/test.cmd (if present in the archive) is already run after every wave. Do NOT repeat it (or a part of it) in `Check:`: the tooling runs identical commands only once, so such a Check adds nothing. A Check must verify this specific task (its own sample, its own test file); otherwise write `Check: -`.
6a. A task that fixes a bug needs a real `Check:` (never `-`): its `Files` include the test file, and `Do` says the test must fail without the fix. Mention in `Do` only paths that exist or that a task of the plan creates; the tooling warns about unknown ones.
7. A task that changes user-visible behavior (anything the README or other docs describe: commands, flags, output, file formats) must update the related docs itself, or the same plan must contain another task that does. Name the doc file in that task's `Files`.

The tooling rejects a plan that breaks the wave rules (shared files, a task reading a file another task of its wave changes, unknown files) and sends the problem back to you.

Output exactly this and nothing else (the user saves it as ai/TASKS.md):

# Wave 1

## T12 Short title
Files: path/a.py, path/b.py, path/new.py (new)
Read: path/spec.md, path/api.h
Do: precise description of the change and acceptance criteria.
Check: sh tools/some_check.sh

## T13 Short title
Files: ...
Read: ...
Do: ...
Check: ...

# Wave 2

## T14 Short title
Files: ...
Read: ...
Do: ... (state exactly what it relies on from wave 1)
Check: ...

## Backlog
Ordered next steps after these waves, one short line each.
