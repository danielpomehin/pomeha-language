## T30 Union parser unit tests
Files: tests/test_parser_union.c (new)
Read: docs/ast.md, src/parser.h, src/lexer.h, docs/testing.md
Do: Create tests/test_parser_union.c with its own main (built by the build.sh test mode like the other tests/test_*.c files) covering the union cases per the union section of docs/ast.md: union declarations with primitive, pointer, array and nested members, union literals, field suffixes in postfix and lvalue position, and every union parser error case with exact spans and message texts; token expectations use TK_UNION from src/lexer.h. The parser itself (T28, applied) must not change; acceptance is that all new cases pass against it.
Check: sh build.sh test

## T31 Union sema design in sema.h
Files: src/sema.h
Read: docs/ast.md
Do: Extend src/sema.h for unions per the union section of docs/ast.md: add the union fields the section requires to the SemaStruct layout-facts table and Sema, declare the union check entry points, and record in comments the exact union rule set — layout facts and every acceptance and rejection with spans and message texts — so that T33 and T34 rely only on this header. Additive change only; struct behavior and all existing tests unchanged.
Check: sh build.sh test

## T32 Union codegen design in codegen.h
Files: src/codegen.h
Read: docs/ast.md
Do: Extend src/codegen.h for unions per the union section of docs/ast.md: declare the helpers for union literal and field-access emission and record in comments the exact emission rules — member offset use, storage overlap, literal lowering, register policy — so that T35 relies only on this header and T36 on this header plus docs/ast.md. Additive change only; struct emission and all existing tests unchanged.
Check: sh build.sh test

