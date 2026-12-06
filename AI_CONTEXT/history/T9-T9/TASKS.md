## T9 Parser with AST dump and unit tests
Files: src/parser.h (new), src/parser.c (new), tests/test_parser.c (new), src/main.c
Read: docs/ast.md, docs/syntax.md, docs/architecture.md, src/lexer.h, src/lexer.c, tests/test_lexer.c, build.sh
Do: Implement the parser for syntax v0.1 per docs/ast.md and docs/syntax.md. src/parser.h (new): parser API over the src/lexer.h token interface (lexer_init/lexer_next), explicit parser state, no hidden behavior. src/parser.c (new): full v0.1 grammar with the documented operator precedence, every AST node kind with its C11 layout from docs/ast.md, all nodes in the static arena per the ast.md memory model, spans kept, first error stops (sticky, consistent with the lexer) with file:line:col and a precise message. tests/test_parser.c (new): host unit tests in the tests/test_lexer.c style (own main, no framework) covering every syntax v0.1 construct, precedence and associativity, AST shape, spans, arena use, error positions and messages, sticky stop. src/main.c: replace the placeholder with a minimal AST dump command for inspection (lex+parse a given .pomeha file, print a readable dump; flag name and dump format are implementer's choice, documented in a comment). Acceptance: build.sh compiles all src/*.c; build.sh test runs test_parser green next to test_lexer; dump prints the full AST of a representative file; nonzero exit on first error; zero third-party dependencies; only the listed Files touched.

## Backlog
Context upkeep after the batch: append the T9 outcome to LOG.md, remove done items from BACKLOG.md, refresh the stale "Pending" line in PROJECT.md status.
Semantic checks per the locked docs (they consume the T9 AST).
Codegen for the UEFI target; first runnable .efi in QEMU with the pmemsave check per docs/testing.md.
Add the Linux x86_64 target (ELF64 SysV writer).
