## T10 Semantic analysis stage with unit tests
Files: src/sema.h (new), src/sema.c (new), tests/test_sema.c (new)
Read: docs/syntax.md, docs/ast.md, docs/architecture.md, src/lexer.h, src/parser.h, tests/test_parser.c, build.sh
Do: Create the semantic-check stage that consumes the T9 parser AST. src/sema.h and src/sema.c: implement every check docs/syntax.md requires that the parser does not already perform — declaration resolution (undeclared use, duplicate names), explicit operand, assignment and call type rules, no implicit conversions or implicit initialization, const rules; sticky first-error reporting with exact spans like the parser; arena memory model per docs/ast.md; do not change AST node layouts; no third-party dependencies; if a needed rule is not settled by the locked docs, stop and report instead of guessing. tests/test_sema.c in the style of tests/test_parser.c (own main): valid v0.1 programs produce no diagnostics, each error case asserts the error span and message, sticky stop asserted. Acceptance: sh build.sh test compiles all src (except src/main.c) and passes all tests including test_sema.c; only the three listed files are touched; no locked doc changes.

## Backlog
Context upkeep after the batch: append the T9 and T10 outcomes to LOG.md, remove done items from BACKLOG.md, refresh the stale Pending line in PROJECT.md status.
Wire the sema stage into src/main.c in the pipeline order of docs/architecture.md.
Codegen for the UEFI target; first runnable .efi in QEMU with the pmemsave check per docs/testing.md.
Add the Linux x86_64 target (ELF64 SysV writer).
