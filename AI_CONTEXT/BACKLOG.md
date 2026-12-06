Context upkeep: append T19-T21 outcomes to LOG.md, fix the stale Pending status in PROJECT.md, drop T16-T18 from BACKLOG.md.
A2 `union`: spec (syntax.md v0.3, ast.md if touched), C implementation, unit tests, corpus programs — §13, one construct at a time.
A3 `size_of(T)`: spec (syntax.md v0.4), C implementation, unit tests, corpus programs.
A4 `builtin fn syscall`: spec (syntax.md v0.5), C implementation, unit tests, corpus programs; Linux-only lowering per selfhosting.md §2.
Generate tests/selfhost/reference/ stderr texts and images from the C compiler over the full corpus (start of Phase A).
Port runtime.pomeha (§4 step 1) with its harness: syscalls, mmap arenas, file read/write, argv parse.
Port lexer.pomeha with common/diag/source (step 2): ported test_lexer cases + lexical-error corpus, stderr parity with the C compiler.
Port ast.pomeha + parser.pomeha (step 3): ported test_parser cases, AST-shape digest + stderr parity.
Port sema.pomeha (step 4): ported test_sema cases + semantic-error corpus; decide D5 (u128 vs wide helpers) here after reading src/sema.c.
Port codegen.pomeha (step 5): ported test_codegen cases, byte-equal instruction/fixup/fold/narrow output.
Port target_uefi.pomeha (step 6): PE writer + stub, byte-identical .efi, pmemsave check on uefi_main.pomeha.
Port target_linux.pomeha (step 7): ELF writer + stub, byte-identical ELF, exit-42 check on linux_main.pomeha.
Port main.pomeha (step 8): CLI, wiring, target registry; full-corpus parity on both targets incl. IO-error cases.
Phase B flip: switch build.sh to the self-hosted builder, pass the fixed-point gate (reproduce references; compile its own sources to identical bytes), cc goes to legacy mode.
Cleanup: remove the C compiler after the transition window.
Cut tag v1.0.0 and publish the GitHub release with notes — user-set milestone, after self-hosting completes; no OS items in this repo.
