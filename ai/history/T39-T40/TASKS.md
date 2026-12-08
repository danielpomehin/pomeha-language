## T39 size_of sema checks
Files: src/sema.c, src/sema.h
Read: docs/syntax.md, src/parser.h, docs/ast.md
Do: Resolve and validate the size_of operand per §8.8 and the ast.md v0.4 contract: named types resolve via the existing type table; reject every case §8.8 forbids with exact span and message in the existing sema style; add the size_of entry point to sema.h. No layout-fact or codegen-facing API changes, no AST changes. Relies on the T38 node in parser.h and ast.md v0.4.
Check: -

## T40 size_of codegen fold
Files: src/codegen.c, src/codegen.h
Read: docs/syntax.md, src/parser.h, docs/ast.md
Do: Fold size_of to the u64 byte constant using the existing cg layout helpers, per §8.8 and ast.md v0.4, on both targets (PE32+ UEFI, ELF64 Linux), following existing fold/narrow emission conventions. No codegen.h interface changes. Relies only on the T38 node contract in parser.h and ast.md v0.4; no dependency on sema internals.
Check: -

