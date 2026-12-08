## T36 Union codegen tests
Files: tests/test_codegen.c
Read: src/codegen.h, docs/ast.md
Do: Add union cases to tests/test_codegen.c: union literals and field access with expected byte patterns per the emission rules recorded in src/codegen.h (T32) and the union section of docs/ast.md, on both target descriptors, following the existing struct-literal case patterns. Relies on wave 2: T35 implementation applied.
Check: sh build.sh test

## T37 Union corpus programs and check script
Files: tests/selfhost/corpus/a2_union_basic.pomeha (new), tests/selfhost/corpus/a2_union_access.pomeha (new), tools/corpus_check.sh (new)
Read: docs/syntax.md, tools/linux_check.sh, docs/testing.md
Do: Create two union corpus programs per docs/syntax.md 4.7: declarations, literals, field reads and writes with run-time values and expected Linux exit codes in comments; create tools/corpus_check.sh mirroring tools/linux_check.sh: build the compiler, compile every a2_*.pomeha with --target uefi and --target linux, run the Linux executables and require their expected exit codes. Relies on waves 1-2: union parser (applied), T33 sema, T35 codegen.
Check: sh tools/corpus_check.sh

