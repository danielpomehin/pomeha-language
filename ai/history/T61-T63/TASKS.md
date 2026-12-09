## T61 Codegen consumes sema layout facts
Files: src/codegen_layout.c, docs/backend.md, src/codegen.h, src/main.c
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
Read: docs/testing.md
Do: Create tools/dumpast_check.sh: build the compiler with sh build.sh, generate a .pomeha source with very deeply nested type text, run build/pomeha --dump-ast on it, and exit nonzero unless --dump-ast prints bounded output (fixed length cap) and exits 0.
Check: sh tools/dumpast_check.sh

