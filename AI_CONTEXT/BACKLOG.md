Add `sh tools/linux_check.sh` to AI_CONTEXT/test.cmd after T22 passes.
Codegen: nested struct literals and array-of-struct literals (src/codegen.c, tests/test_codegen.c), then compile tests/selfhost/corpus/a1_struct_decl.pomeha and a1_struct_layout.pomeha for both targets.
A2 union: ast.md if touched, C implementation per syntax.md v0.3, unit tests, corpus programs (split parser/sema and codegen into separate steps if over budget).
A3 `size_of(T)`: spec (syntax.md v0.4), C implementation, unit tests, corpus programs.
A4 `builtin fn syscall`: spec (syntax.md v0.5), C implementation, unit tests, corpus programs; Linux-only lowering per selfhosting.md section 2.
Generate tests/selfhost/reference/ stderr texts and images from the C compiler over the full corpus (start of Phase A; after both codegen fixes).
Port runtime.pomeha (section 4 step 1) with its harness: syscalls, mmap arenas, file read/write, argv parse.
Port lexer.pomeha with common/diag/source (step 2): ported test_lexer cases plus lexical-error corpus, stderr parity with the C compiler.
Port ast.pomeha + parser.pomeha (step 3): ported test_parser cases, AST-shape digest plus stderr parity.
Port sema.pomeha (step 4): ported test_sema cases plus semantic-error corpus; decide D5 (u128 vs wide helpers) here after reading src/sema.c.
Port codegen.pomeha (step 5): ported test_codegen cases, byte-equal instruction/fixup/fold/narrow output.
Port target_uefi.pomeha (step 6): PE writer plus stub, byte-identical .efi, pmemsave check on uefi_main.pomeha.
Port target_linux.pomeha (step 7): ELF writer plus stub, byte-identical ELF, exit-42 check on linux_main.pomeha.
Port main.pomeha (step 8): CLI, wiring, target registry; full-corpus parity on both targets incl. IO-error cases.
Phase B flip: switch build.sh to the self-hosted builder, pass the fixed-point gate (reproduce references; compile its own sources to identical bytes), cc goes to legacy mode.
Cleanup: remove the C compiler after the transition window.
Cut tag v1.0.0 and publish the GitHub release with notes — user-set milestone, after self-hosting completes; no OS items in this repo.
