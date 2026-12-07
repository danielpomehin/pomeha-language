## T28 Union parser
Files: src/parser.h, src/parser.c
Read: docs/ast.md, src/lexer.h
Do: Implement the union front-end in the parser from the ast.md v0.3 union section. In src/parser.h add the is_union flag to DE_STRUCT if it is not already there; node kinds TY_NAMED, EX_STRUCT_LIT, EX_FIELD are reused as designed. In src/parser.c parse union declarations (TK_UNION is already in the lexer) into DE_STRUCT with is_union set, named union types into TY_NAMED, union brace literals through the existing EX_STRUCT_LIT path, and member access through the existing EX_FIELD postfix and lvalue paths; produce the exact error cases and messages of the union section. Acceptance: build.sh compiles clean (cc -std=c11 -O2), sh build.sh test passes with the existing tests unchanged, and the union forms and error cases of the union section behave exactly as specified; unit tests are a separate follow-up task.

## T29 Codegen tests for nested struct literals
Files: tests/test_codegen.c
Read: src/codegen.h, src/parser.h, docs/backend.md
Do: Extend tests/test_codegen.c with byte-pattern cases for nested struct literals and array-of-struct literals, which the codegen already emits (T24). Hand-build the ASTs in the style of the existing test_struct cases and assert the emitted field-addressing bytes plus the folded literal image bytes in .rodata/.data, computed from docs/backend.md and the literal values. Acceptance: sh build.sh test passes with the new cases green and all existing cases unchanged.

## Backlog
Union parser unit tests: tests/test_parser.c cases for declarations, literals, field access and exact errors per the ast.md union section; new tests/test_parser_union.c if over budget.
Union sema: layout facts and checks per the ast.md union section plus tests/test_sema.c; split header design, implementation and tests if over budget.
Union codegen: literal and field-access emission per the ast.md union section, then union cases in tests/test_codegen.c.
Union corpus programs a2_*.pomeha, compiled for both targets.
A3 size_of(T): C implementation, unit tests, corpus programs (spec: syntax.md 8.8).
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
Add `sh tools/linux_check.sh` to AI_CONTEXT/test.cmd (user action).