# Wave 1

## T56 Codegen unit tests for stack arguments and composite alignment
Files: tests/test_codegen.c
Read: docs/backend.md, tests/selfhost/corpus/a4_call_args.pomeha, tests/selfhost/corpus/a6_composite_align.pomeha
Do: Add byte-pattern unit tests in the existing harness style: a call with 5+ arguments on both targets, asserting outgoing stack arguments are written at the frame bottom and the callee reads them at frame + stack_arg_base per docs/backend.md; byte patterns for the composite-field alignment to 8 rule (syntax.md 4.6/4.7) matching the offsets a6_composite_align checks. Acceptance: all unit tests pass.
Check: -

## T57 UEFI sample: stack-argument and alignment cases
Files: tests/uefi_main.pomeha, tools/uefi_check.sh
Read: docs/testing.md
Do: Extend tests/uefi_main.pomeha with a call of 5+ arguments (UEFI passes only 4 in registers, the rest on the stack) and a composite-field alignment case, storing each result at its own documented result address; extend tools/uefi_check.sh to pmemsave and compare every new address. Acceptance: the image compiles and tools/uefi_check.sh passes when QEMU+OVMF is available.
Check: -

## T58 Composite size overflow checks in sema
Files: src/sema.c, docs/syntax.md, tests/test_sema.c
Read: src/sema.h
Do: In ty_of_ast, add an overflow/limit check to struct offset accumulation and to the union size cast so oversized composites fail with a positioned error instead of wrapping u32 offsets; document the new rejection in docs/syntax.md following its existing rejection format; add accept and reject cases with exact spans and messages to tests/test_sema.c. Acceptance: all sema unit tests pass.
Check: -

## T59 Parser: stop rescanning token ranges
Files: src/parser.c
Read: src/parser.h
Do: Replace per-list token rescans (count_list, count_stmts over nested ranges) with precomputed ranges so parser time stops growing O(n^2) on large inputs; no grammar, node-shape or error-message change. Acceptance: all parser unit tests pass unchanged.
Check: -

# Wave 2

## T60 Codegen consumes sema layout facts
Files: src/codegen.c, docs/backend.md, tools/check_layout.sh (new)
Read: src/sema.h, tests/selfhost/corpus/a1_struct_layout.pomeha
Do: Make stage 4 take struct layout facts from the sema.h rows instead of recomputing them (drop cg_member_layout / ty_of_ast duplicated struct rule); record the choice in docs/backend.md. Relies on wave 1 only as a prior applied state: wave 1 changed no codegen or sema.h code. Add tools/check_layout.sh that compiles a1_struct_layout.pomeha for Linux and runs it expecting exit 0.
Check: sh tools/check_layout.sh

## T61 Harden test harnesses
Files: tests/test_codegen.c, tests/test_elf.c
Read: -
Do: Bounds-check the static node pools before use, and make soff / pos_of fail an assertion instead of returning offset 0 or dereferencing a NULL strstr result. Acceptance: all unit tests in both files pass.
Check: -

# Wave 3

## T62 Assignment evaluation order
Files: docs/syntax.md, src/codegen.c, tests/test_codegen.c
Read: docs/backend.md
Do: Document in syntax.md 8.3 that a assignment evaluates its target address first, then the right side; make ST_ASSIGN emission follow that order, or only document if emission already does. Relies on waves 1-2: the byte patterns pinned by T56 and the harness hardening in tests/test_codegen.c; if the reorder changes pinned patterns, update them in this task.
Check: -

## T63 Sema: stop linear name lookups
Files: src/sema.c, src/sema.h
Read: -
Do: Replace linear name lookups with sorted (binary search) or hashed tables over the existing sema-owned rows so sema time stops growing O(n^2) on large inputs; no behavior or error-message change; update sema.h only if a row or field must change. Relies on wave 1: T58's overflow checks in sema.c stay intact. Acceptance: all sema unit tests pass unchanged.
Check: -

## Backlog
Generate tests/selfhost/reference/ stderr texts and image bytes over the full corpus per docs/testing.md (plan needs docs/testing.md, not in this archive).
Clean the 33 -Wconversion warnings in src/codegen.c, then add -Wconversion to build.sh (after T62).
Add a --dump-ast regression for very deep type texts and an ASan+UBSan run of build.sh test to tools/check.sh.
PROJECT.md: record the sanctioned host-driver exception for main.c and the v1.0.0 release milestone (ai file, not a worker task).
Design task for post-self-hosting UEFI runtime facilities (console output, memory services via the system table).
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
