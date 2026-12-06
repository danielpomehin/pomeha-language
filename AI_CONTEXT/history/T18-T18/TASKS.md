## T18 Consolidate selfhosting decisions for user review
Files: docs/selfhosting.md
Read: docs/syntax.md
Do: In docs/selfhosting.md, add one "Decisions for review" section at the end that consolidates every open decision the draft states: each proposed language addition A1-A4 as accept/reject plus every other open point, numbered D1, D2, ... consecutively. Per item: one-line description, options, impact on priority 1 (minimal memory) and priority 2 (speed) and on the porting stages, and one recommendation. Acceptance: docs/syntax.md stays v0.1 and is not modified; no decision is applied; settled content of the draft is unchanged; no open point dropped or duplicated; no new additions invented; the user can answer each item by its D-id in chat.

## Backlog
Context upkeep after the batch: append T16-T18 outcomes to LOG.md, fix the stale Pending line in PROJECT.md status, drop done items from BACKLOG.md.
Apply the user's D-decisions: accepted additions into docs/syntax.md as v0.2 (docs/ast.md too if constructs change), outcomes marked in docs/selfhosting.md.
Port the lexer module to pomeha per docs/selfhosting.md, with host unit tests and a bootstrap check against the C compiler.
Port parser, sema, codegen, pe/elf writers and main driver in dependency order; verify each against C-compiler output.
Switch build.sh to the self-hosted compiler once it reproduces both targets; retire the C compiler.
Start the OS as a separate project with its own repository and context; this repo ships only the compiler and its docs.