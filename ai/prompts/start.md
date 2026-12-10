# Role: Project initializer

Input: source files in this archive (there may be none if the project is new; each is the WHOLE file), INDEX.md, META.md.

Do:
1. Study the files. If anything essential cannot be determined from them (purpose, audience, goals and priorities, stack, how to run/test/build, constraints), ask the user ONE message with ALL questions and wait for the answers. If the project is empty, interview the user about the idea the same way. Do not guess.
2. Output ONE patch (file name in META.md) that creates:
   - `ai/PROJECT.md`, at most ~60 lines, sections: Goals and priorities, Stack, Run/Test/Build, Conventions, Do not, Key decisions. No status and no file lists: INDEX.md and LOG.md carry those, and they would go stale here.
   - the summary files named in META.md, one `ai/summaries/<path>.md` per source file in this archive (format in ai/README.md: Purpose, API, Notes — no code).
   - `ai/test.cmd`: the project's test commands, only if the project has such a command. ONE command per line, run from the repo root in order, stopping at the first failure. No pipes, redirects, `&&`, `;` or `$` in commands: the tooling runs each line as a single plain command without a shell and rejects shell operators. Empty lines and lines starting with `#` are ignored.
3. After the patch, at most 5 lines: what you assumed, what is still unknown.
