# Usage (for the human)

Setup once: copy `AI_CONTEXT/` and `tools/` into the project root (git repo recommended).

Loop: run `python tools/ai.py next`. It prints what to do. Every time it is the same:
1. Upload the printed zip(s) from `_packs/` to a free chat, send the printed one-line message.
2. Answer the AI's questions if it asks any (it asks all at once).
3. Save its patch/plan to the printed path, run `next` again.

The AI decides everything: it fills PROJECT.md first (from the archive plus your answers), then plans tasks, workers do them (one chat per task, in parallel), an integrator merges them.
When `next` asks you to apply a patch: `git apply --recount <path>`, commit, then run `python tools/ai.py done`. It runs the command in `AI_CONTEXT/test.cmd` (if present) and archives the cycle only when the tests pass.
Tasks that touch different files are merged by the script; the integrator chat is used only if that fails.

If a patch does not apply: send the `next` output and the patch to a chat with the relevant files and ask it to fix the failing hunks.

If `done` reports failing tests, it prints which files the failure names and which tasks changed them, and builds `_packs/fix.zip`. Upload it to a new chat ("Follow PROMPT.md"), save the patch as `AI_CONTEXT/patches/fix.patch`, apply it, run `done` again.
