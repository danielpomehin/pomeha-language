# Wave 2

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

# Wave 3

## T41 size_of parser tests
Files: tests/test_parser.c
Read: docs/syntax.md, src/parser.h
Do: Add parser unit tests for size_of per §8.8: every operand form §8.8 allows parses to the T38 node; every parser rejection with exact message and span, following the existing test style and helpers.
Check: -

## T42 size_of sema tests
Files: tests/test_sema.c
Read: docs/syntax.md, src/parser.h, src/sema.h
Do: Add sema unit tests for size_of per §8.8: accept paths for every valid operand kind and rejection paths for every §8.8-forbidden case with exact span and message, following the existing test_structs/test_unions style.
Check: -

## T43 size_of codegen tests
Files: tests/test_codegen.c
Read: docs/syntax.md, src/parser.h, src/codegen.h
Do: Add codegen unit tests for size_of on both targets: folded byte patterns for primitive, pointer, array, struct, union and nested operand sizes per §4.6, §4.7 and §8.8, following the existing fold/narrow test style.
Check: -

## T44 size_of corpus and check
Files: tools/corpus_check.sh, tests/selfhost/corpus/a3_sizeof.pomeha (new)
Read: docs/syntax.md, docs/testing.md, tests/selfhost/corpus/a1_struct_layout.pomeha
Do: Add a3_sizeof.pomeha: compute sizes with size_of for primitives, pointers, arrays, structs and unions per §8.8 and exit 0 only when every value matches the expected comment (a1_struct_layout style). Extend tools/corpus_check.sh to compile a3_* files for uefi and linux and run the Linux one like a2_*.
Check: sh tools/corpus_check.sh

## Backlog
A4 syscall: syntax v0.5 spec in docs/syntax.md, then C implementation, unit tests, corpus; Linux-only lowering per selfhosting.md section 2.
Generate tests/selfhost/reference/ stderr texts and images from the C compiler over the full corpus.
Port runtime.pomeha (step 1) with its harness: syscalls, mmap arenas, file read/write, argv parse.
Port lexer.pomeha (step 2) with common/diag/source: ported lexer tests plus lexical-error corpus, stderr parity with the C compiler.
Port ast.pomeha + parser.pomeha (step 3): ported parser tests, AST-shape digest plus stderr parity.
Port sema.pomeha (step 4): ported sema tests plus semantic-error corpus; decide D5 (u128 vs wide helpers) after reading src/sema.c.
Port codegen.pomeha (step 5): ported codegen tests, byte-equal instruction/fixup/fold/narrow output.
Port target_uefi.pomeha (step 6): PE writer plus stub, byte-identical .efi, pmemsave check on uefi_main.pomeha.
Port target_linux.pomeha (step 7): ELF writer plus stub, byte-identical ELF, exit-42 check on linux_main.pomeha.
Port main.pomeha (step 8): CLI, wiring, target registry; full-corpus parity on both targets incl. IO-error cases.
Phase B flip: switch build.sh to the self-hosted builder, pass the fixed-point gate, cc goes to legacy mode.
Cleanup: remove the C compiler after the transition window.
Cut tag v1.0.0 and publish the GitHub release with notes — user-set milestone, after self-hosting completes.
