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

Tasks have a `Check:` line (a shell command that must pass). `done` runs `AI_CONTEXT/test.cmd` and every Check of the wave; any failure builds `_packs/fix.zip`. `next` also validates the plan (parallel tasks must not share files) and each saved patch (only the task's own files, applies cleanly) and tells you what to send back to which chat. Worker archives carry summaries only for their own files. The commit that `done` makes is named after the wave's tasks. Tasks are kept small (up to 3 files, 40 KB of context); `next` warns about bigger ones.
