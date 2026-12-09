Assignment evaluation order: decide it, make ST_ASSIGN emission follow it, document syntax.md 8.3, corpus a7 (needs the codegen split).
Clean the -Wconversion warnings in codegen.c and add the flag to build.sh (needs the codegen split).
Harden harnesses: bounds-checked node pools and asserting soff/pos_of in tests/test_codegen.c and tests/test_elf.c.
Sorted/hashed lookups and precomputed ranges in sema.c/parser.c to remove O(n^2) growth (needs the splits).
ASan+UBSan run of the test build wired into tools/check.sh.
Generate tests/selfhost/reference/ stderr and image baselines from the C compiler over the full corpus.
PROJECT.md: record the main.c host-driver exception and the v1.0.0 milestone (needs your decision).
Design doc for UEFI-side runtime facilities (console output, memory services via the system table).
A4 syscall (syntax v0.5, implementation, tests, corpus), then the self-hosting porting steps, Phase B flip, cleanup, tag v1.0.0.
