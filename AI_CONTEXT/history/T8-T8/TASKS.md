## T8 Lexer implementation with unit tests
Files: src/lexer.h (new), src/lexer.c (new), tests/test_lexer.c (new), build.sh
Read: docs/syntax.md, docs/ast.md, docs/architecture.md, docs/testing.md
Do: Implement the lexer module per the locked docs. If docs/architecture.md fixes module file names, use them; otherwise src/lexer.h + src/lexer.c. src/lexer.h: token kind enum and token struct exactly per the T6 layout in docs/ast.md; explicit lexer state, no globals. src/lexer.c: recognize every token form defined in docs/syntax.md v0.1 (keywords, identifiers, operators/punctuation, literals, comments, whitespace); on the first lexical error report position and message and stop; no implicit conversions, no hidden recovery. tests/test_lexer.c: host unit tests with their own main(), covering every token kind, boundary cases from docs/syntax.md, and error cases; no test framework, C11 standard headers only, zero dependencies. build.sh: keep the default build unchanged; add a test mode (./build.sh test) that compiles each tests/test_*.c together with all src/*.c except src/main.c into build/ and runs each binary; any non-zero exit fails the run; stay POSIX sh with cc -std=c11 -O2. Acceptance: ./build.sh still produces build/pomeha; ./build.sh test builds and passes all lexer tests; no files outside the Files list are touched.

## Backlog
- Parser producing the T6 AST per docs/ast.md and docs/syntax.md, with an AST dump command for inspection and C unit tests.
- Semantic checks per the locked docs.
- Codegen for the UEFI target; first runnable .efi in QEMU (pmemsave check per docs/testing.md).
- Add the Linux x86_64 target (ELF64 SysV writer).
- Context upkeep after the batch: append the T8 outcome to LOG.md and remove done items from BACKLOG.md.