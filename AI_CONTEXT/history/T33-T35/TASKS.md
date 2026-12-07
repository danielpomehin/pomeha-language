## T33 Union sema implementation
Files: src/sema.c
Read: src/sema.h
Do: Implement union semantic analysis in src/sema.c exactly per the design pinned in src/sema.h by T31: fill union layout facts into the facts table and run the union rule set with the exact spans and messages recorded there. Relies on wave 1: union AST support (T28, applied) and the T31 sema.h additions. Struct behavior unchanged.
Check: sh build.sh test

## T34 Union sema tests
Files: tests/test_sema.c
Read: src/sema.h
Do: Add union cases to tests/test_sema.c per the rule-set comments in src/sema.h (T31): union accept paths and every union rejection with exact spans and messages, following the existing struct test patterns in the file. Relies on wave 1: T31 header design; runs against T33 in the same wave.
Check: sh build.sh test

## T35 Union codegen implementation
Files: src/codegen.c
Read: src/codegen.h
Do: Implement union literal and field-access emission in src/codegen.c per the rules pinned in src/codegen.h by T32; union layout facts reach codegen through the existing pipeline. Relies on wave 1: T32 header design. Struct emission unchanged.
Check: sh build.sh test

