# Usage (for the human)

Setup once: copy `AI_CONTEXT/` and `tools/` into the project root (git repo recommended).

Loop: run `python tools/ai.py next`. It prints what to do. Every time it is the same:
1. Upload the printed zip(s) from `_packs/` to a free chat, send the printed one-line message.
2. Answer the AI's questions if it asks any (it asks all at once).
3. Save its patch/plan to the printed path, run `next` again.

The AI decides everything: it fills PROJECT.md first (from the archive plus your answers), then plans tasks, workers do them (one chat per task, in parallel), an integrator merges them.
When `next` asks you to apply a patch: `git apply --recount <path>`, then run `python tools/ai.py done`. It runs the command in `AI_CONTEXT/test.cmd` (if present) and archives the cycle only when the tests pass, then makes the git commit itself (`done --no-commit` to skip it). The same command is never run twice in one `done`.
Tasks that touch different files are merged by the script; the integrator chat is used only if that fails.

If a patch does not apply: send the `next` output and the patch to a chat with the relevant files and ask it to fix the failing hunks.

If `done` reports failing tests, it prints which files the failure names and which tasks changed them, and builds `_packs/fix.zip`. Upload it to a new chat ("Follow PROMPT.md"), save the patch as `AI_CONTEXT/patches/fix.patch`, apply it, run `done` again.

The planner plans up to 3 waves ahead. Tasks of one wave run in parallel; the next wave starts only after the previous one is applied and `done` has run. After `done`, `next` goes straight to the next wave, no new planning chat. `next` prints the whole plan (which wave is now, what comes later). If an earlier wave changed the situation and the rest of the plan no longer fits (`next` warns about missing or already existing files), run `python tools/ai.py replan`: the unfinished tasks go back to the backlog and the planner plans again.

Tasks have a `Check:` line (a shell command that must pass). `done` runs `AI_CONTEXT/test.cmd` and every Check of the wave; any failure builds `_packs/fix.zip`. `next` also validates the plan (parallel tasks must not share files) and each saved patch (only the task's own files, applies cleanly) and tells you what to send back to which chat. Worker archives carry summaries only for their own files. The commit that `done` makes is named after the wave's tasks and stages only paths changed by that wave. Tasks are kept small (up to 3 files, 40 KB of context); `next` warns about bigger ones.


## Safety and Git safeguards

- `done` refuses to archive until every current-wave task patch is verified as applied.
- Patch state is checked independently, including partially applied patch sets.
- `done` stages only paths changed by current-wave patches; it never uses `git add -A`.
- Configured test/check commands run without a shell and require interactive approval.
  Pipes, redirection, chaining and shell expansion are rejected. Run complex checks manually
  or split them into simple commands.
- Use a dedicated Git branch for AI work for an additional rollback boundary. The tool does
  not switch branches automatically, avoiding unexpected checkout changes.
- Staging is scoped, but this is not full process isolation: avoid running competing workers
  against the same working tree and keep a clean tree before starting a wave.


## Transactional integration and automatic rollback

After `next` reports that the wave patch is ready, use:

```bash
python tools/ai.py integrate
```

The command selects the current wave's `merged.patch` (or the sole task patch), checks
that it applies, applies it, and runs `AI_CONTEXT/test.cmd` plus the task `Check:` commands.
If every check passes, the changes remain applied; finish with:

```bash
python tools/ai.py done --skip-tests
```

If a check fails, the tool saves its output to `AI_CONTEXT/INTEGRATION_FAILURE.txt`,
checks that the reverse patch is safe, and automatically applies the reverse patch.
The task patches and plan remain untouched. Send the diagnostics and failed integration
patch to the Integrator chat, then replace `AI_CONTEXT/patches/merged.patch` with the
corrected patch and run `integrate` again.

If the reverse pre-check fails, automatic rollback is deliberately not attempted: this
usually means something changed after integration, and forcibly reversing could destroy
those later edits. Inspect `git diff` and resolve the state manually first.

`integrate` runs the configured checks, so after success use `done --skip-tests` to avoid
running them a second time. The ordinary `done` command remains available for users who
apply patches manually.
