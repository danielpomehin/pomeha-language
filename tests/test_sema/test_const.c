/* test_sema: test_const, test_termination, test_sticky. */

#include "suite.h"

/* ---- constant initializers (syntax.md §6.3, §8.6) ---- */
void test_const(void)
{
    err_at("let X: u8 = 300;\nfn main() -> i32 { return 0; }", "300",
           "literal does not fit u8", "const: literal fit");
    err_at("let X: u8 = 100 * 3;\nfn main() -> i32 { return 0; }",
           "100 * 3", "constant does not fit u8", "const: folded fit");
    ok_src("let X: u8 = 300 / 2;\nfn main() -> i32 { return 0; }",
           "const: unbounded intermediate fits");
    ok_src("let X: u64 = 18446744073709551615 * 18446744073709551615 "
           "/ 18446744073709551615;\nfn main() -> i32 { return 0; }",
           "const: u64-maximum product folds exactly");
    ok_src("let X: u8 = (1 << 100) / (1 << 96);\n"
           "fn main() -> i32 { return 0; }",
           "const: wide shift then divide");
    err_at("let X: u8 = -1;\nfn main() -> i32 { return 0; }", "-1",
           "constant does not fit u8", "const: negative to unsigned");
    ok_src("let MIN: i8 = -128;\nfn main() -> i32 { return 0; }",
           "const: i8 minimum");
    err_at("let X: i8 = -129;\nfn main() -> i32 { return 0; }", "-129",
           "constant does not fit i8", "const: below the i8 minimum");
    ok_src("let MIN: i64 = -9223372036854775808;\n"
           "fn main() -> i32 { return 0; }", "const: i64 minimum");
    err_at("let X: i64 = -9223372036854775809;\n"
           "fn main() -> i32 { return 0; }", "-9223372036854775809",
           "constant does not fit i64", "const: below the i64 minimum");
    ok_src("let MAX: u64 = 18446744073709551615;\n"
           "fn main() -> i32 { return 0; }", "const: u64 maximum");
    err_at("let X: u64 = 18446744073709551616;\n"
           "fn main() -> i32 { return 0; }", "18446744073709551616",
           "literal does not fit u64", "const: literal above u64");
    /* intermediates are exact up to the 512-bit two's-complement range of
       stage 4's folder; the final fit decides, and anything beyond the
       range is a positioned diagnostic, never a wrap or a stage-4 failure */
    ok_src("let X: i64 = (1 << 500) + (1 << 500) - (1 << 501) + 5;\n"
           "fn main() -> i32 { return 0; }",
           "const: add/sub near 2^500 cancel exactly");
    ok_src("let X: i64 = 0 - (1 << 500) - (1 << 500) + (1 << 501);\n"
           "fn main() -> i32 { return 0; }",
           "const: negative operands near -2^500 cancel exactly");
    err_at("let X: i64 = (1 << 500) + (1 << 500);\n"
           "fn main() -> i32 { return 0; }", "1 << 500) + (1 << 500)",
           "constant does not fit i64", "const: huge sum is rejected, not wrapped");
    err_at("let X: i64 = 0 - (1 << 509) - (1 << 509);\n"
           "fn main() -> i32 { return 0; }", "0 - (1 << 509) - (1 << 509)",
           "constant does not fit i64", "const: huge negative difference is rejected");
    err_at("let X: i64 = (1 << 600) + (1 << 600) - (1 << 601) + 5;\n"
           "fn main() -> i32 { return 0; }", "1 << 600",
           "constant expression exceeds 512 bits",
           "const: a 601-bit intermediate is rejected at its own expression");
    err_at("let X: i64 = 0 - (1 << 510) - (1 << 510);\n"
           "fn main() -> i32 { return 0; }", "0 - (1 << 510) - (1 << 510)",
           "constant expression exceeds 512 bits",
           "const: a sum reaching 2^511 in magnitude is rejected");
    err_at("let X: i64 = 9223372036854775807 + 1;\n"
           "fn main() -> i32 { return 0; }", "9223372036854775807 + 1",
           "constant does not fit i64", "const: i64 maximum plus one");
    err_at("let X: i64 = 0 - 9223372036854775808 - 1;\n"
           "fn main() -> i32 { return 0; }", "0 - 9223372036854775808 - 1",
           "constant does not fit i64", "const: i64 minimum minus one");
    ok_src("let N: i16 = ~7;\nfn main() -> i32 { return 0; }",
           "const: complement is negative");
    err_at("let X: u8 = ~0;\nfn main() -> i32 { return 0; }", "~0",
           "constant does not fit u8", "const: complement to unsigned");
    ok_src("let X: u8 = 300 as u8;\nfn main() -> i32 { return 0; }",
           "const: cast narrows");
    ok_src("let X: u8 = 300 as u8 + 200;\nfn main() -> i32 { return 0; }",
           "const: cast then fold");
    ok_src("let X: u8 = 300 as u8 + 300 as u8;\n"
           "fn main() -> i32 { return 0; }",
           "const: two narrowed casts fold");
    err_at("let X: u64 = 1 / 0;\nfn main() -> i32 { return 0; }", "1 / 0",
           "division by zero", "const: division by zero");
    err_at("let X: u64 = 1 % 0;\nfn main() -> i32 { return 0; }", "1 % 0",
           "modulo by zero", "const: modulo by zero");
    err_at("fn main() -> i32 { let x: u8 = 1 / 0; return 0; }", "1 / 0",
           "division by zero", "const: division by zero in a local");
    err_at("let X: u64 = 1 << (0 - 1);\nfn main() -> i32 { return 0; }",
           "1 << (0 - 1)", "negative shift count", "const: negative shift");
    err_at("let X: u8 = 1 << 4294967296;\n"
           "fn main() -> i32 { return 0; }", "1 << 4294967296",
           "constant expression too large",
           "const: shift beyond the stage bound");
    err_at("let B: bool = 1;\nfn main() -> i32 { return 0; }", "1;",
           "expected bool, found integer literal",
           "const: integer to a bool global");
    ok_src("let B: bool = true & false;\nfn main() -> i32 { return 0; }",
           "const: bool operators fold");
    ok_src("let B: bool = true;\nfn main() -> i32 { return 0; }",
           "const: bool literal");
    err_at("let P: *u8 = 0;\nfn main() -> i32 { return 0; }", "0;",
           "expected *u8, found integer literal",
           "const: literal to a pointer global");
    ok_src("let P: *u8 = 0xB8000 as *u8;\nfn main() -> i32 { return 0; }",
           "const: pointer cast global");
    err_at("let P: *u8 = 0 as *u16;\nfn main() -> i32 { return 0; }",
           "0 as *u16", "expected *u8, found *u16",
           "const: pointer cast type mismatch");
    err_at("let A: [2]u8 = 5;\nfn main() -> i32 { return 0; }", "5;",
           "expected [2]u8, found integer literal",
           "const: scalar into an array global");
    ok_src("let A: [2]u8 = [1 + 2, 300 as u8];\n"
           "fn main() -> i32 { return 0; }",
           "const: array of folded elements");
}

/* ---- body termination (syntax.md §6.2) ---- */
void test_termination(void)
{
    err_at("fn f() { }\nfn main() -> i32 { f(); return 0; }", "fn f",
           "function body is not terminated", "term: empty void body");
    err_at("fn f() { while true { return; } }\n"
           "fn main() -> i32 { f(); return 0; }", "fn f",
           "function body is not terminated",
           "term: while never terminates");
    err_at("fn f() { if true { return; } }\n"
           "fn main() -> i32 { f(); return 0; }", "fn f",
           "function body is not terminated", "term: if without else");
    err_at("fn f() { if true { return; } else { } }\n"
           "fn main() -> i32 { f(); return 0; }", "fn f",
           "function body is not terminated", "term: empty else block");
    ok_src("fn f() { if true { return; } else { return; } }\n"
           "fn main() -> i32 { f(); return 0; }",
           "term: if with else, both terminated");
    ok_src("fn f() { if true { return; } else { if true { return; } "
           "else { return; } } }\nfn main() -> i32 { f(); return 0; }",
           "term: nested if inside the else block");
    ok_src("fn main() -> i32 { return 0; return 1; }",
           "term: unreachable code after return");
    ok_src("fn main() -> i32 { while true { } return 0; }",
           "term: while before the final return");
    err_at("fn main() -> i32 { while true { } }", "fn main",
           "function body is not terminated", "term: main must terminate");
    err_at("fn main() -> i32 { break; return 0; }", "break",
           "break outside a loop", "term: break outside a loop");
    err_at("fn main() -> i32 { continue; return 0; }", "continue",
           "continue outside a loop", "term: continue outside a loop");
    err_at("fn main() -> i32 { if true { break; } return 0; }", "break",
           "break outside a loop", "term: break inside an if, not a loop");
    ok_src("fn main() -> i32 { while true { break; continue; } return 0; }",
           "term: break and continue inside a loop");
    ok_src("fn main() -> i32 { while true { if true { break; } "
           "else { continue; } } return 0; }",
           "term: break and continue nested in an if inside a loop");
}

/* ---- sticky first error ---- */
void test_sticky(void)
{
    u32 f, l, c;
    const char *m;
    ck(run("let X: u8 = 300;\nfn main() -> i32 { return 0; }") == 1,
       "sticky: the first error stops the run");
    f = SM.err_file;
    l = SM.err_line;
    c = SM.err_col;
    m = SM.err_msg;
    ck(sema_run(&SM, PR) == 1, "sticky: a later sema_run returns 1");
    ck(SM.err == 1 && SM.err_file == f && SM.err_line == l &&
       SM.err_col == c && SM.err_msg == m,
       "sticky: fields unchanged after later calls");
    ck(sema_run(&SM, PR) == 1 && SM.err_msg == m,
       "sticky: third call still returns 1, message stable");
    ck(run("fn main() -> i32 { return 0; }") == 0,
       "sticky: a fresh run checks again");
    /* the first of two errors wins, in source order */
    err_at("let X: u8 = 300;\nlet Y: u8 = 400;\n"
           "fn main() -> i32 { return 0; }", "300",
           "literal does not fit u8", "sticky: first of two errors");
    /* a valid first half does not suppress a later error */
    err_at("let A: u8 = 0;\nlet B: u8 = 400;\n"
           "fn main() -> i32 { return 0; }", "400",
           "literal does not fit u8", "sticky: error after a valid global");
}
