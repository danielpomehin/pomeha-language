# Usage (for the human)

Setup once: copy the single folder `ai/` into the project root (git repo recommended). Nothing else is needed: the whole system lives in `ai/` (code `ai/ai.py`, tests `ai/test_ai.py`, prompts, state and archives in `ai/_packs/`), so it never collides with the project's own files, including its own `ai.py` or `tools/`. All commands are run from the project root as `python ai/ai.py <command>`. To remove the system, delete the folder.

## The one main flow

Run `python ai/ai.py next`. It prints what to do. Every round is the same:

1. Upload the printed zip(s) from `ai/_packs/` to a free chat, send the printed one-line message.
2. Answer the AI's questions if it asks any (it asks all at once).
3. Save its patch/plan to the printed path, run `next` again.

When all patches of the wave are saved, `next` prints the patch status and the one command to run:

```bash
python ai/ai.py integrate    # applies the wave patch itself (no manual git apply needed), runs the checks,
                             # rolls back automatically on failure
python ai/ai.py done         # archives the wave and makes the git commit
```

If you applied the patches by hand anyway (git apply), nothing changes: `next` and `integrate` notice and continue where you are. `integrate` applies `merged.patch` (or the sole task patch), runs `ai/test.cmd` plus every task `Check:` command, and automatically rolls the patch back if any check fails. If everything passed, it records the pass in `ai/state.json` (the patch hashes, the files the wave changed before and after, and a signature of `ai/test.cmd` plus the tasks' `Check:` lines); `done` then skips the checks — but only for exactly those patch hashes and the same checks. If anything changed afterwards (a new or replaced patch file, an edited `ai/test.cmd` or `Check:` line), `done` runs the checks again. If you undid the wave by hand after `integrate` (its files are back in the pre-wave state), `done` notices, says so and refuses to archive; later hand edits of the same files are fine. `done` without a recorded integrate pass always runs the checks. (`done --skip-tests` still exists but can no longer bypass this: without a matching record it runs the checks anyway.)

The first rounds initialize and plan: the AI fills `PROJECT.md` first (from the archive plus your answers), then plans tasks. For a large project the sources are chunked into several start archives: the initializer sees the full file list (`INDEX.md`) but only the first chunk's contents, so it asks you about anything essential that lives in the other parts. Workers do them (one chat per task, in parallel); tasks that touch different files are merged by the script, and the integrator chat is used only if that fails. The planner plans up to 3 waves ahead. Tasks of one wave run in parallel; the next wave starts only after the previous one is applied, integrated and done. After `done`, `next` goes straight to the next wave, no new planning chat. If an earlier wave changed the situation and the rest of the plan no longer fits (`next` warns about missing or already existing files), run `python ai/ai.py replan`: the unfinished tasks go back to the backlog (each with its full `Do`, `Files`, `Read` and `Check`) and the planner plans again.

`done` commits the wave: the files changed by the wave patches and by `fix.patch` (if any), plus the bookkeeping files it touched (`ai/LOG.md`, `ai/TASKS.md` or its deletion, `ai/INDEX.md`, `ai/counter.txt`, `ai/history/<wave>/`, and `ai/BACKLOG.md` when the plan finished). It never uses `git add -A`; anything else you have in the working tree stays unstaged. If the git commit itself fails, the wave patches are kept in `ai/history/<wave>/patches/` until you have committed manually.

`python ai/ai.py status` prints a short overview without building anything: archived waves, the current plan and its tasks with patch states, files without summaries, any pending failure or fix state, and a health check. `status` only reads: it never rewrites `INDEX.md` (it tells you when the file is out of date; `index` or `next` rebuilds it). The health check reports: `counter.txt` behind `LOG.md` or `ai/history`, summaries for files that no longer exist, summaries older than their file (see below), paths named in project docs (`*.md`) that do not exist, flags (`--flag`), functions (`name()`) and snake_case names that docs put in backticks but that occur in no source file (names that are intentionally planned or only examples go, one per line, into `ai/drift_ignore.txt`; lines starting with `#` are comments), patches or `state.json` left without a plan, Python caches in `ai/`, and a log that has grown long. It prints `Health: OK` when none apply.

The first run after an upgrade converts the old one-line summaries (`ai/summaries/*.txt`, `path | summary`) into the per-file `ai/summaries/<path>.md` format automatically; each old line becomes the `Purpose:` line of the new summary file.

## Whole files, summaries and Split tasks

Every worker pack carries WHOLE files — never fragments, never excerpts. Three mechanisms keep a pack small and correct:

- Every file has a brief summary in `ai/summaries/<path>.md`: a `Purpose:` line (what the file is and how it works), an `API:` list (one line per function/type, no code) and optional `Notes:`. INDEX.md shows the Purpose line for every file, so the planner sees the whole project without reading any code. Worker packs include the full summaries of the task's files; missing or outdated summaries are packed for a summarizer chat automatically.
- Tasks are minimal: one task = add one function, fix one bug, write one test, or move one group of functions. A worker pack is Files + Read whole files (aim: well under the `PACK_KB` budget in `ai/ai.py`), so nothing needs trimming by hand.
- Code files larger than `MAX_FILE_KB` (30 KB) are TOO BIG: no chat can receive them whole. `next` does not pack any task that touches one. Instead it rewrites `ai/TASKS.md` itself: a new first wave appears with one `Split <file>: ...` task per oversized file (or an existing Split task for that file moves to wave 1), all later waves shift by one. A Split task carries the big file ALONE (up to `MAX_BYTES`); its worker moves one cohesive group of functions into a new small file, pure code motion. After enough Split tasks the file is under the limit and the waiting tasks pack normally. Files above `MAX_BYTES` (~200 KB) cannot be packed at all: split them by hand, then `replan`.

Local headers (`#include "..."`) and local Python imports of a task's `Files` are added to its archive automatically as read-only context — unless another task of the same wave changes them (then `next` prints a note) and while the total stays within about 20 KB. They are listed in META.md and marked in the archive's INDEX.md; the worker may read them but not change them.

## Preview, undo, tidy

- `python ai/ai.py integrate --dry-run` and `done --dry-run` show what would be applied, run, archived and committed, and change nothing.
- `python ai/ai.py rollback [--dry-run]` undoes the applied patches of the current wave (`fix.patch` first) before `done`. It refuses, and changes nothing, if later edits touch the same lines. The patch files stay in `ai/patches`, so you can send a corrected one and run `integrate` again. After `done` the wave is committed: undo it with `git revert`.
- `python ai/ai.py clean` deletes `ai/_packs` and Python caches in `ai/`. `done` does this automatically.
- `python ai/ai.py compact` (only with no active plan) folds old `LOG.md` task lines into one line per ten tasks (the newest 40 stay as they are). Per-file summaries replace themselves in place, so they need no folding. Commit the result yourself.
- Summaries stay current by themselves: a wave changes a file and its summary together. A file you edit by hand (uncommitted, or in a commit that touches no `ai/` file) after its summary was written is reported as outdated by `status` and `next`, and its `INDEX.md` row says so, so the planner does not trust that summary. `python ai/ai.py next --resummarize` packs such files for a summarizer chat (save the replies as `ai/patches/summarize-<n>.patch`, then run `next` as usual). A hand edit committed together with `ai/` files is not noticed.
- Every archive for the AI contains `ai/DIGEST.md`, a one-page state generated on the spot, so a worker does not need the whole log.

## Checks that cannot run here

A command in `ai/test.cmd` or a `Check:` line that exits with code 77 is reported as SKIPPED, not as a failure and not as a pass: the output says `NOT VERIFIED`, `status` keeps saying it, and `done` writes a `! wave N: NOT VERIFIED ...` line into `LOG.md`. Use it in check scripts for a missing tool (for example no QEMU). A command that does not exist at all is an ordinary failure (`command not found`).

`integrate` only reports skipped checks. `done` is the gate: when any check was skipped it prints what was not verified and asks `Archive the wave anyway? [y/N]` (without a terminal it refuses; `done --allow-skipped` goes ahead). A skipped `Check:` of a task gets an extra warning, because Check lines are written by the AI and a script that always exits 77 would otherwise pass unnoticed. The commit message gets a `NOT VERIFIED` paragraph too.

## Fixing a failed integration

If a check fails during `integrate`, the output is saved to `ai/INTEGRATION_FAILURE.txt`, the wave patch is rolled back automatically, and `ai/_packs/fix.zip` is built. It contains the failure output, the failed patch and the task patches. Upload it to a new chat ("Follow PROMPT.md"): the fixer produces ONE patch that REPLACES the failed patch. Save it over `ai/patches/merged.patch` and run `python ai/ai.py integrate` again. The task patches and the plan remain untouched. If the fixer ends with a line `Do not: ...`, it names a mistake that a later worker could repeat: copy it into the `Do not` section of `ai/PROJECT.md` yourself if you agree (keep the file within about 60 lines, drop the least useful rule if needed), and every later archive will carry it.

If you applied patches by hand and ran `done` instead, a failing check also builds `ai/_packs/fix.zip` — in that mode the reply is `fix.patch` against the applied state. Save it as `ai/patches/fix.patch`, apply it (`git apply --recount ai/patches/fix.patch`), and run `done` again; the checks run again because the patch hashes changed.

If a patch does not apply at all: send the `next` output and the patch to a chat with the relevant files and ask it to fix the failing hunks.

## Audit

After a few waves, step back and audit: `python ai/ai.py audit` works only when no `ai/TASKS.md` is active (plan finished or replanned). It packs the whole project into one or more `audit-<n>.zip` archives (same chunking as initialization). The auditor changes no code and sends no patch. It compares README and docs with the code, looks for crashes, unhandled limits and missing tests, finds tests and check scripts that skip existing cases, and compares `BACKLOG.md` with the goals in `PROJECT.md`. Its findings come ordered by severity, each with file, evidence and a one-line backlog entry, marked "verified by reading" or "suspected". You decide which entries go into `BACKLOG.md`: copy the approved lines in yourself. `next` suggests an audit after every 5 archived waves.

## Plan staleness warnings

`next` and `status` warn (they do not block) when a plan looks stale: a task id that is not above `counter.txt`, a file of the first wave that changed after `TASKS.md` was written (compared by git commit time, so clone and pull do not cause false alarms; uncommitted files count by their modification time), a path named in `Do` that does not exist and is not created by the plan, and a bug-fix task (title starting with Fix/Bug/Repair/Regression) without a `Check:`. When a warning means the task no longer fits, run `replan`.

One staleness case fixes itself: once a wave's patches are applied, the files they created exist, so the plan's `(new)` marks for them are stale. `next` removes those marks from `ai/TASKS.md` itself (one note line) instead of sending you to the planner chat, and the end of a wave reports no plan errors. A `(new)` mark whose file exists without an applied patch is still reported as a real plan problem.

## What the tooling enforces

- Every AI patch (task, merged, fix, start, summarize) is validated: the changed-file list comes from `git apply --numstat` itself, so a hidden `---`/`+++`-only section cannot change an unlisted file. Each patch is checked against an allowed set (the task's `Files` plus its summaries file; the union of the wave's tasks for `merged.patch`; the files named in the fix archive for fix patches).
- No AI patch may change `ai/ai.py`, `ai/test_ai.py`, `ai/prompts/`, git config files (`.gitignore`, `.gitattributes`, `.gitmodules`), `.github` or anything inside a `.git` directory (compared case-insensitively). Such patches are rejected before anything is applied or committed. The one exception: a task's `Files` line may list `ai/PROJECT.md`, and its patch may change it — this keeps goals, conventions and `Do not` rules current when a wave makes a stable fact wrong. Every other `ai/` file stays out of tasks (a plan that lists one is rejected).
- Patches may not rename or copy files and may not create symlinks or gitlinks (non-regular file modes like 120000/160000): rename sections hide the old path from the validation. Such patches are rejected, and already-applied patches are re-validated on every `next` too.
- Files too large for the archives (over ~200 KB) and non-UTF-8 files are not packed, but INDEX.md lists them at the end, so the AI can ask for them by path.
- Before each `[y/N]` question about a command, the tool lists files that are changed in the working tree and may be run by that command (the command's own file arguments, shell/batch scripts, anything under `tools/` or `scripts/`). The prompt shows only the command line, so this tells you when the script behind it was just changed by the wave.
- A patch that changes `ai/test.cmd` is shown to you and needs an interactive `[y/N]` confirmation before it is accepted.
- `ai/test.cmd` holds ONE command per line; the lines run in order and stop at the first failure. No pipes, redirects, `&&`, `;` or `$` in commands: configured commands run without a shell and require interactive approval (the same rule for every task `Check:` line). Run complex checks manually or put them in a check script and call that.
- `done` refuses to archive until every current-wave task patch is verified as applied. The verification is recorded in `ai/state.json` (task ids and patch hashes) on the first successful check, so later `done` runs — including after a `fix.patch` touched the same lines — still trust it. The record is cleared when the wave is archived or the integration is rolled back. Patch state is otherwise checked independently, including partially applied patch sets.
- Use a dedicated Git branch for AI work for an additional rollback boundary. The tool does not switch branches automatically, avoiding unexpected checkout changes.
- Staging is scoped, but this is not full process isolation: avoid running competing workers against the same working tree and keep a clean tree before starting a wave.

Tasks have a `Check:` line (a command that must pass). `next` also validates the plan (parallel tasks must not share files, normal tasks must not touch TOO BIG files) and each saved patch, and tells you what to send back to which chat. Worker archives carry the summaries of their own files. Tasks are kept minimal (up to 3 files, whole files, `PACK_KB` budget in `ai/ai.py`; oversized code files go out as Split tasks, see "Whole files, summaries and Split tasks" above). A task that changes user-visible behavior must update the related docs itself, or the plan must contain a task that does (see `ai/prompts/plan.md`).
