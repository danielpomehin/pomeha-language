# Role: Planner

Input: PROJECT.md, INDEX.md, BACKLOG.md and LOG.md (if present), META.md. Source files are NOT in this archive on purpose: INDEX.md carries a one-line summary (role, API, how it works) of every file — that is enough to choose files.

Do:
1. Decide yourself what to do next: take it from BACKLOG.md, otherwise from the goals in PROJECT.md. Do not wait for the user to define tasks. If something that changes the plan is unknown (priority, preference, ambiguity), ask the user ONE message with all questions and wait.
2. Plan ahead in WAVES, within the limits in META.md (waves, tasks per wave, tasks in total).
   - Tasks of one wave run in parallel in separate chats: pairwise disjoint `Files`, and no task `Read`s a file that another task of the same wave changes or creates.
   - A wave starts only after the previous wave is applied and tested. Put a task in a later wave if it depends on the result of an earlier task (a file, interface or behavior it creates or changes).
   - Plan only as far as it is predictable. A later-wave task may rely only on facts that the earlier tasks' `Do` pin down (file paths, names, signatures). If the next step depends on something you cannot know yet, stop and leave it in Backlog.
3. Make tasks TINY. One task = ONE function added or changed, ONE test written, or one equally small module-level change. The worker must finish it in a short chat without reading a big file end to end. If a feature needs more, plan several tasks (one per function/test/step, in consecutive waves if they depend on each other). When in doubt, split. Many tiny tasks are always better than one medium task.
   - Task packs contain WHOLE files, never fragments. The worker gets ONLY the `Files` and `Read` of the task (complete files) plus INDEX.md with the summaries of every other file. So: put every file the task truly depends on in `Read` (missing context fails the task), and rely on the INDEX summaries for the rest. Never list ai files.
   - Files marked LARGE in INDEX.md (over the size in META.md) are too big for a worker chat: before any task edits or tests such a file, plan split tasks that move one coherent area each out into a new file with a small header (one area per task: the move itself, then a task that pins it with tests). Never plan partial reads or partial descriptions of a file: split the FILE, not the task's view of it.
   - `Files` = files the task changes or creates (new ones marked `(new)`); aim for 1-2, the limit is in META.md. `Read` = existing files the worker must see but not change (specs, interfaces, docs). Keep Files plus Read within the budget in META.md (sizes are in INDEX.md). Prefer headers, specs and docs over implementation files in Read; read an implementation file only if the task depends on its exact code. If a task does not fit, split the task — or the file, if the file is LARGE.
   - A row marked `(outdated: ...)` has a summary that may no longer describe the file: do not rely on it, put that file in `Read` or `Files` of every task that depends on it.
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
