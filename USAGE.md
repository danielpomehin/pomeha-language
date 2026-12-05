# Usage (for the human)

Setup once: copy `AI_CONTEXT/` and `tools/` into the project root (git repo recommended).

Loop: run `python tools/ai.py next`. It prints what to do. Every time it is the same:
1. Upload the printed zip(s) from `_packs/` to a free chat, send the printed one-line message.
2. Answer the AI's questions if it asks any (it asks all at once).
3. Save its patch/plan to the printed path, run `next` again.

The AI decides everything: it fills PROJECT.md first (from the archive plus your answers), then plans tasks, workers do them (one chat per task, in parallel), an integrator merges them.
When `next` asks you to apply a patch: `git apply --recount <path>`, run your tests, commit, then run `python tools/ai.py done`.

If a patch does not apply: send the `next` output and the patch to a chat with the relevant files and ask it to fix the failing hunks.
