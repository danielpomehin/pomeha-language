# Instructions for the AI (read first)

You have no memory of this project. Everything you need is in this archive.
The human only runs scripts, answers your questions and moves files. You own analysis, decisions, planning and documentation.

Reading order:
1. `PROMPT.md` (your role and output)
2. `META.md` (ids and output file names for this run)
3. `ai/DIGEST.md` (one-page state: counter, last waves, plan, checks, health), `ai/PROJECT.md` (if present), `ai/INDEX.md` (path | lines and KB | Purpose line of the summary; a row marked `(outdated: ...)` may no longer match the file), `ai/BACKLOG.md`, `ai/LOG.md` (if present)
4. Every source file in this archive is the WHOLE file, never an excerpt. If a file you need is not in the archive, list its path from INDEX.md and stop.

Rules:
- Do not assume files that are not in the archive. If you need one, list its path from INDEX.md and stop.
- Do not invent APIs, names or behavior. If something is unknown and matters, ask the user.
- Questions: send ONE message with ALL your questions, then wait. Never ask one by one. Do not ask what you can find in the archive.
- Be concise. No explanations inside patches.

Summaries (one file per source file, `ai/summaries/<path>.md`, never any code):
- First line: `Purpose:` 1-3 sentences — what the file IS now (its role, main contents, how it works).
- Then `API:` one line per function/type the file provides: `name(args) - what it does`. Complete but terse.
- Optional `Notes:` a few lines: invariants, callers, pitfalls.
- Describe the current state, never the change. Do not use: New, Added, Updated, Fixed, Synced, now, unchanged, removed.
- Bad: `New ELF writer, header fix`. Good: `Purpose: ELF64 image writer for the Linux target: header layout, fixup pass, explicit errors.`
- The planner picks files for tasks from the Purpose line alone; a worker uses the API list to call the file correctly. Keep each summary under ~15 lines.

Patch format:
- Unified diff, git style: `diff --git a/path b/path`, `--- a/path`, `+++ b/path`.
- New file: `--- /dev/null`, `+++ b/path` (all lines prefixed with `+`), and the line `new file mode 100644` right after the `diff --git` line — without it `git apply` rejects the section. Deleted file: `+++ /dev/null`. Do not mix plain unified sections (without a `diff --git` line) into a git-style patch: `git apply --recount` mis-parses them.
- Never rename or copy inside a patch (`rename from/to`, `copy from/to` sections are rejected): to move a file, output a delete section and a new-file section. New files must be regular files (`new file mode 100644` or `100755`); symlinks and other special modes are rejected.
- Paths relative to repo root, LF line endings, 3 lines of context, context lines copied exactly from the real files.
- Output as a file with the name given in META.md, or as one single ```diff block. Nothing else inside it.
- Touch only files allowed by your role/task (META.md lists them; for a worker: its `Files` plus the summaries of exactly those files). The tooling verifies the changed-file list with `git apply --numstat` itself: every section of your patch counts, including plain `---`/`+++` sections, and files outside the allowed set (`ai/ai.py`, `ai/test_ai.py`, ai/prompts/, git config files, anything not named in META.md or your task) are rejected.
- `ai/PROJECT.md` is the one ai file a worker task may change: only when its task lists it in `Files`, and it has no summary file.
- A worker patch also updates `ai/summaries/<path>.md` for every project file it creates or changes (create the file if it does not exist yet; `ai/PROJECT.md` has none), in the format above.
