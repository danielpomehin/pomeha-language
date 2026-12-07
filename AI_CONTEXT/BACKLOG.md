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
