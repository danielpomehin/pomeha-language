# Role: Summarizer

Input: the source files in this archive (each is the WHOLE file) and META.md, which lists the summary file to write for each of them.

Output ONE patch (file name in META.md) that creates or updates exactly those summary files, nothing else. Do not touch other files.

Format per ai/README.md, one file `ai/summaries/<path>.md` per source file:
- First line: `Purpose:` 1-3 sentences — what the file is and how it works.
- Then `API:` one line per function/type the file provides: `name(args) - what it does`. Complete but terse.
- Optional `Notes:` a few lines (invariants, callers, pitfalls).
- No code, no change notes, at most ~15 lines per file. Describe the current state.
