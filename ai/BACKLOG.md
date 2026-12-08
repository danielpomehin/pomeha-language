Unit tests in tests/test_codegen.c with byte patterns for stack-argument placement (outgoing area at the frame bottom, callee read at frame + stack_arg_base) on both targets, and for the composite-field alignment rule (docs/syntax.md 4.6/4.7); today they are covered only by the runnable corpus a4_call_args and a6_composite_align on Linux.
Extend tests/uefi_main.pomeha with a call of 5+ arguments (UEFI has only 4 register arguments) and a composite-alignment case, checked through pmemsave; tools/uefi_check.sh needs QEMU+OVMF and was not run when the stack-argument fix landed (UEFI output was only compiled).
Make codegen consume sema's recorded layout facts (sema.h rows) instead of recomputing layout in stage 4 (cg_member_layout and ty_of_ast keep two copies of the struct rule), and record the choice in docs/backend.md.
Decide and document the evaluation order of assignment-target address computation vs the right side in syntax.md 8.3, and make ST_ASSIGN emission follow it.
Add an overflow/limit check to ty_of_ast's struct offset accumulation and the union size cast so oversized composites fail fast instead of wrapping u32 offsets.
sema.c/parser.c: replace linear name lookups and per-list token rescans (count_list, count_stmts rescan nested ranges) with sorted or hashed tables and precomputed ranges to remove O(n^2) compile-time growth on large inputs.
Generate tests/selfhost/reference/ stderr texts and images from the C compiler over the full corpus so the promised stderr/image byte-compare exists for all corpus programs.
Harden the test harnesses: bounds-check the static node pools in test_codegen.c and test_elf.c and make soff/pos_of fail an assertion instead of returning offset 0 or dereferencing a NULL strstr result.
Clean the 33 -Wconversion warnings in codegen.c (signedness and width conversions) and add -Wconversion to build.sh once clean.
Add a --dump-ast regression for very deep type texts (print_type is bounded now; no test pins it) and a sanitizer run (ASan+UBSan) of build.sh test to tools/check.sh.
PROJECT.md: record the sanctioned host-driver exception for main.c (file IO and formatting until source.c/diag.c land) and record the v1.0.0 release milestone in goals as an explicit user milestone.
Add a post-self-hosting design task for UEFI-side runtime facilities (console output, memory services via the system table) so the first target has a path to the PROJECT.md end goal.
A4 syscall: syntax v0.5 spec in docs/syntax.md, then C implementation, unit tests, corpus; Linux-only lowering per selfhosting.md section 2.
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
