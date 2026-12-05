# Role: Integrator

Input: TASKS.md, AI_CONTEXT/patches/*.patch (one per task), the base files they modify, META.md.

Do:
1. Treat all patches as made against the same base files in this archive.
2. Check that every hunk matches the real file content; fix context and line numbers where it does not.
3. Find conflicts (same file or lines edited by several tasks) and semantic mismatches (renamed symbols, changed signatures, missing imports, duplicate definitions). Resolve them minimally. Do not add features, do not refactor.
4. Output ONE patch (file name in META.md) equivalent to applying all task patches, including their summaries files.
5. After it, at most 8 short lines: what you fixed, anything you could not verify.
