## T11 Wire the sema stage into src/main.c
Files: src/main.c
Read: src/lexer.h, src/parser.h, src/sema.h, docs/architecture.md
Do: In src/main.c, run the sema stage after parsing in the pipeline order of docs/architecture.md (lexer, parser, sema), reporting errors in the same sticky first-error style as the existing stages: one error with its span, nonzero exit. Keep --dump-ast working with unchanged output format for valid programs. Change only src/main.c; no new files, no header edits. Acceptance: build.sh builds; build.sh test mode passes all existing tests unchanged; on a valid .pomeha file the tool exits 0 and the dump prints as before; on a program with a semantic error it exits nonzero printing only the first sema error.

## T12 Backend: x86_64 codegen and PE32+ writer for UEFI
Files: src/codegen.c (new), src/codegen.h (new), src/pe.c (new), tests/test_codegen.c (new)
Read: docs/backend.md, docs/architecture.md, docs/syntax.md, docs/ast.md, src/lexer.h, src/parser.h, src/sema.h, tests/test_lexer.c
Do: Implement the backend for the UEFI target per docs/backend.md section 6 and docs/architecture.md: direct x86_64 machine-code emission from the sema-checked AST, one fixup pass, and a PE32+ MS x64 writer producing a .efi image; no .bss; entry from fn main() -> i32; no assembler, no third-party dependencies; static-arena memory model per docs/ast.md; C11 in the style of existing src files. Codegen consumes AST and type information only through the src/parser.h and src/sema.h interfaces. tests/test_codegen.c (own main, style of tests/test_lexer.c) checks emitted instruction bytes for a minimal program, PE32+ header and section layout, and that all fixups are resolved; QEMU is out of scope for this task. Module file names must match the module layout in docs/architecture.md; if it prescribes paths different from the ones listed above, stop and report before writing code. Acceptance: build.sh test mode picks up the new files automatically and all existing plus new tests pass; unit tests yield a structurally valid PE32+ image for a minimal program with all fixups applied.

## Backlog
Context upkeep after this batch: append the T11 and T12 outcomes to LOG.md, remove done items from BACKLOG.md, refresh the stale Pending line in PROJECT.md status (still says "Pending: AST design and lexer").
Wire codegen and the PE writer into src/main.c; first runnable .efi verified in QEMU+OVMF with the pmemsave result-address check per docs/testing.md.
ELF64 SysV writer for the Linux target with host unit tests (docs/backend.md section 7).
Wire the Linux target into src/main.c; end-to-end host run checked by exit code per docs/testing.md.
