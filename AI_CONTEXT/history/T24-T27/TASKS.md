## T24 Codegen: nested struct literals and array-of-struct literals
Files: src/codegen.c, tests/selfhost/corpus/a1_struct_nested.pomeha (new)
Read: src/codegen.h, build.sh, tests/selfhost/corpus/a1_struct_decl.pomeha, tests/selfhost/corpus/a1_struct_layout.pomeha
Do: Extend struct-literal emission to the nested case (a struct literal as a field initializer inside another struct literal) and to arrays of structs initialized with struct literals, reusing the existing EX_STRUCT_LIT path, its constant folding and the .rodata/.data padding conventions already in the file; target descriptors and the entry stub stay unchanged. Acceptance: build.sh test mode green with the existing tests; a1_struct_decl.pomeha and a1_struct_layout.pomeha compile with --target uefi and --target linux and produce the results stated in their comments; the new corpus program exercises both literal forms and documents its expected results in a header comment in the style of the existing corpus files.

## T25 Union keyword in the lexer
Files: src/lexer.h, src/lexer.c, tests/test_lexer.c
Read: docs/syntax.md
Do: Add TK_UNION for the `union` keyword following the TK_STRUCT pattern and the lexical rules of syntax.md section 4.7: 23 reserved words, TokenKind count 56, TK_EOF static assert updated. Update tests/test_lexer.c in the same style: reserved-word count, smoke source covering all token kinds, EOF span. Parser and sema are not touched. Acceptance: build.sh test mode green; existing parser and lexer tests pass unchanged apart from the count updates.

## T26 Union AST design in ast.md
Files: docs/ast.md
Read: docs/syntax.md, src/lexer.h
Do: Write the union section of docs/ast.md as v0.3 from syntax.md section 4.7: declaration node shape (reuse DE_STRUCT with a union flag or add a node kind — choose per the existing style and record the decision), type-reference and initializer representation, and the layout facts sema must record. Make the section self-contained so union parser and sema work can be implemented from it without re-reading syntax.md. If the ast.md token section enumerates keyword tokens, add TK_UNION there (added to src/lexer.h in this batch). Doc-only change. Acceptance: the section covers every section 4.7 construct with the same precision as the existing struct entries.

## T27 size_of(T) spec, syntax v0.4
Files: docs/syntax.md
Read: docs/selfhosting.md
Do: Add size_of(T) to docs/syntax.md as v0.4 per addition A3 in docs/selfhosting.md: exact syntax form, result type and evaluation semantics, where it may be used, worked examples in the existing style, a section 13 record entry and the version bump. Doc-only change; no implementation. Acceptance: the new section is complete and consistent with the v0.3 style; apart from the record and version, no existing section is altered.

## Backlog
Add `sh tools/linux_check.sh` to AI_CONTEXT/test.cmd (user action; T22 passed).
Union parser: node kinds in parser.h, union declarations, literals and field access in parser.c with exact errors, implemented from the ast.md union section; trim Read to fit budget.
tests/test_codegen.c: byte-pattern cases for nested and array-of-struct literals.
Union sema: layout facts and checks per the ast.md union section plus tests/test_sema.c; split header design, implementation and tests if over budget.
Union codegen: literal and field-access emission per the ast.md union section, then union cases in tests/test_codegen.c.
Union corpus programs a2_*.pomeha, compiled for both targets.
A3 size_of(T): C implementation, unit tests, corpus programs (spec is T27).
A4 builtin fn syscall: spec as syntax v0.5, then C implementation, unit tests, corpus programs; Linux-only lowering per selfhosting.md section 2.
Generate tests/selfhost/reference/ stderr texts and images from the C compiler over the full corpus (after union codegen and nested-literal codegen are both in).
Port runtime.pomeha (section 4 step 1) with its harness: syscalls, mmap arenas, file read/write, argv parse.
Port lexer.pomeha (step 2) with common/diag/source: ported test_lexer cases plus lexical-error corpus, stderr parity with the C compiler.
Port ast.pomeha + parser.pomeha (step 3): ported test_parser cases, AST-shape digest plus stderr parity.
Port sema.pomeha (step 4): ported test_sema cases plus semantic-error corpus; decide D5 (u128 vs wide helpers) after reading src/sema.c.
Port codegen.pomeha (step 5): ported test_codegen cases, byte-equal instruction/fixup/fold/narrow output.
Port target_uefi.pomeha (step 6): PE writer plus stub, byte-identical .efi, pmemsave check on uefi_main.pomeha.
Port target_linux.pomeha (step 7): ELF writer plus stub, byte-identical ELF, exit-42 check on linux_main.pomeha.
Port main.pomeha (step 8): CLI, wiring, target registry; full-corpus parity on both targets incl. IO-error cases.
Phase B flip: switch build.sh to the self-hosted builder, pass the fixed-point gate (reproduce references; compile its own sources to identical bytes), cc goes to legacy mode.
Cleanup: remove the C compiler after the transition window.
Cut tag v1.0.0 and publish the GitHub release with notes — user-set milestone, after self-hosting completes; no OS items in this repo.