# Wave 2

## T61 Codegen consumes sema layout facts
Files: src/codegen_layout.c, docs/backend.md
Read: src/sema.h
Do: Make cg_member_layout and ty_of_ast in src/codegen_layout.c consume the recorded layout-fact rows from src/sema.h instead of recomputing the struct layout rule, removing the stage-4 duplicate; emitted bytes must stay identical (wave-1 byte-pattern tests and corpus pin this). Record in docs/backend.md that stage 4 now consumes the sema layout facts. Relies on T59: codegen_layout.c with those functions. If any existing test calls stage 4 without sema, stop and report instead of widening scope.
Check: -

## T62 Composite overflow checks in sema
Files: src/sema_layout.c, tests/test_sema_limits.c (new), tools/limits_check.sh (new)
Read: src/sema.h, build.sh
Do: In src/sema_layout.c, reject a composite whose size or any field offset exceeds the u32 offset range with a positioned error in the existing sema error style, covering both the struct offset accumulation and the union size cast. tests/test_sema_limits.c (own main) covers both paths and must fail without this fix. tools/limits_check.sh builds the test with src/*.c except main.c using the same cc invocation as build.sh and runs it, exiting nonzero on failure. Relies on T60: the accumulation and cast live in sema_layout.c.
Check: sh tools/limits_check.sh

## T63 --dump-ast deep-type regression
Files: tools/dumpast_check.sh (new)
Read: src/main.c, docs/testing.md
Do: Create tools/dumpast_check.sh: build the compiler with sh build.sh, generate a .pomeha source with very deeply nested type text, run build/pomeha --dump-ast on it, and exit nonzero unless --dump-ast prints bounded output (fixed length cap) and exits 0.
Check: sh tools/dumpast_check.sh

# Wave 3

## T64 Document composite overflow rejection
Files: docs/syntax.md
Read: -
Do: Document in docs/syntax.md next to the struct and union sections (4.6/4.7) the composite overflow rejection implemented in T62: a composite whose size or field offset exceeds the u32 offset range is rejected with a positioned error. Relies on T62 for the exact rule.
Check: -

## Backlog
Continue splitting src/codegen.c (instruction encoding, then per-node emission areas), one area per task, until the remainder fits the task budget; plan each step from the refreshed INDEX.
Continue splitting src/sema.c the same way.
Split tests/test_codegen.c, src/parser.c, tests/test_parser.c, tests/test_sema.c when a task needs one of them.
Assignment evaluation order: decide it, make ST_ASSIGN emission follow it, document syntax.md 8.3, corpus a7 (needs the codegen split).
Clean the -Wconversion warnings in codegen.c and add the flag to build.sh (needs the codegen split).
Harden harnesses: bounds-checked node pools and asserting soff/pos_of in tests/test_codegen.c and tests/test_elf.c.
Sorted/hashed lookups and precomputed ranges in sema.c/parser.c to remove O(n^2) growth (needs the splits).
ASan+UBSan run of the test build wired into tools/check.sh.
Generate tests/selfhost/reference/ stderr and image baselines from the C compiler over the full corpus.
PROJECT.md: record the main.c host-driver exception and the v1.0.0 milestone (needs your decision).
Design doc for UEFI-side runtime facilities (console output, memory services via the system table).
A4 syscall (syntax v0.5, implementation, tests, corpus), then the self-hosting porting steps, Phase B flip, cleanup, tag v1.0.0.
