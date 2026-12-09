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
