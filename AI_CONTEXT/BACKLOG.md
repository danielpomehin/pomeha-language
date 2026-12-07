A3 size_of(T): C implementation, unit tests, corpus programs (spec: syntax.md 8.8).
A4 builtin fn syscall: syntax v0.5 spec, then C implementation, unit tests, corpus; Linux-only lowering per selfhosting.md section 2.
Generate tests/selfhost/reference/ stderr texts and images from the C compiler over the full corpus.
Port runtime.pomeha (section 4 step 1) with its harness: syscalls, mmap arenas, file read/write, argv parse.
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
