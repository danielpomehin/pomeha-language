/* test_sema: test_assign, test_calls. */

#include "suite.h"

/* ---- assignment rules (syntax.md §5, §7.2, §10) ---- */
void test_assign(void)
{
    err_at("fn main() -> i32 { let x: u8 = 0; x = 1; return 0; }", "x =",
           "cannot assign to immutable 'x'", "assign: immutable local");
    err_at("fn f(x: u8) { x = 1; }\n"
           "fn main() -> i32 { return 0; }", "x =",
           "cannot assign to immutable 'x'", "assign: parameter");
    err_at("let K: u8 = 0;\nfn main() -> i32 { K = 1; return 0; }", "K =",
           "cannot assign to immutable 'K'", "assign: immutable global");
    ok_src("let mut M: u8 = 0;\nfn main() -> i32 { M = 1; return 0; }",
           "assign: mutable global");
    err_at("fn main() -> i32 { let mut a: [2]u8 = [0, 0]; a = a; return 0; }",
           "a = a", "arrays cannot be assigned", "assign: array binding");
    err_at("fn main() -> i32 { let a: [2]u8 = [0, 0]; a = a; return 0; }",
           "a = a", "cannot assign to immutable 'a'",
           "assign: immutable array first");
    ok_src("fn main() -> i32 { let mut a: [2]u8 = [0, 0]; a[0] = 1; "
           "return 0; }",
           "assign: element of a mut array");
    err_at("fn main() -> i32 { let a: [2]u8 = [0, 0]; a[0] = 1; return 0; }",
           "a[0]", "cannot assign to immutable 'a'",
           "assign: element of an immutable array");
    ok_src("fn main() -> i32 { let p: *u8 = 0 as *u8; *p = 1; return 0; }",
           "assign: through a pointer");
    ok_src("fn main() -> i32 { let mut a: [2]u8 = [0, 0]; "
           "let p: *u8 = &a[0]; *p = 1; return 0; }",
           "assign: through an element pointer");
    ok_src("fn f(pa: *[2]u8) { (*pa)[0] = 1; return; }\n"
           "fn main() -> i32 { let a: [2]u8 = [0, 0]; f(&a); return 0; }",
           "assign: (*p)[i] through a pointer to array");
    ok_src("fn main() -> i32 { let A: [2]*u8 = [0 as *u8, 0 as *u8]; "
           "*A[0] = 1; return 0; }",
           "assign: *a[i] through an immutable array of pointers");
    err_at("fn main() -> i32 { let mut x: u8 = 0; x = 300; return 0; }", "300",
           "literal does not fit u8", "assign: literal too large");
    err_at("fn main() -> i32 { let mut x: u8 = 0; let y: u32 = 0; x = y; "
           "return 0; }", "y;",
           "expected u8, found u32", "assign: type mismatch");
    ok_src("fn main() -> i32 { let mut x: i32 = 0; x = -5; return 0; }",
           "assign: negative constant");
    ok_src("fn main() -> i32 { let mut x: u8 = 0; x = 300 / 2; return 0; }",
           "assign: folded constant fits");
    err_at("fn main() -> i32 { let mut x: u8 = 0; x = 100 * 3; return 0; }",
           "100 * 3", "constant does not fit u8",
           "assign: folded constant too large");
    ok_src("fn main() -> i32 { let mut a: [2]u64 = [0, 0]; "
           "let i: u64 = 0; a[i] = 1; return 0; }",
           "assign: variable index of a mut array");
}

/* ---- call, return, condition and index typing (syntax.md §6.2, §6.4,
   §6.5, §7.1, §8.2) ---- */
void test_calls(void)
{
    ok_src("fn g(x: u8) { return; }\nfn main() -> i32 { g(1); return 0; }",
           "call: literal fits the parameter");
    err_at("fn g(x: u8) { return; }\nfn main() -> i32 { g(1, 2); return 0; }",
           "g(1, 2)", "expected 1 arguments, found 2",
           "call: too many arguments");
    err_at("fn g(x: u8) { return; }\nfn main() -> i32 { g(); return 0; }",
           "g()", "expected 1 arguments, found 0",
           "call: too few arguments");
    err_at("fn g(x: u8) { return; }\nfn main() -> i32 { g(300); return 0; }",
           "300", "literal does not fit u8",
           "call: argument literal too large");
    err_at("fn g(x: u8) { return; }\n"
           "fn main() -> i32 { let y: u32 = 0; g(y); return 0; }", "y)",
           "expected u8, found u32", "call: argument type mismatch");
    err_at("fn main() -> i32 { let v: u8 = 0; return v(); }", "v()",
           "'v' is not a function", "call: calling a variable");
    err_at("fn f(x: u8) -> u8 { return x; }\n"
           "fn main() -> i32 { return f(1)(); }", "f(1)()",
           "only a function name can be called", "call: calling a result");
    err_at("fn main() -> i32 { let a: [1]u8 = [0]; return a[0](); }",
           "a[0]()", "only a function name can be called",
           "call: calling an index");
    err_at("fn f() { return; }\n"
           "fn main() -> i32 { let x: u8 = f(); return 0; }", "f(); return 0;",
           "void function used in an expression",
           "call: void function in an expression");
    err_at("fn f() { return; }\nfn main() -> i32 { if f() { return 0; } "
           "return 0; }", "f() { return 0;",
           "void function used in an expression",
           "call: void function as a condition");
    ok_src("fn f() -> u8 { return 1; }\n"
           "fn main() -> i32 { f(); return 0; }",
           "call: value function as a statement");
    ok_src("fn g(x: u8) { return; }\nfn f() { g(1); return; }\n"
           "fn main() -> i32 { f(); return 0; }",
           "call: void function calling void function");
    err_at("fn main() -> i32 { return; }", "return",
           "return without a value in a non-void function",
           "return: bare return in a value function");
    err_at("fn f() { return 1; }\nfn main() -> i32 { f(); return 0; }",
           "return 1", "void function cannot return a value",
           "return: value in a void function");
    err_at("fn f() -> u8 { return; }\nfn main() -> i32 { f(); return 0; }",
           "return;", "return without a value in a non-void function",
           "return: bare return in a value function");
    err_at("fn main() -> i32 { let m: u64 = 0; return m; }", "m;",
           "expected i32, found u64", "return: type mismatch");
    ok_src("fn f() -> u8 { return 300 / 2; }\n"
           "fn main() -> i32 { f(); return 0; }",
           "return: folded constant fits");
    err_at("fn f() -> u8 { return 300; }\nfn main() -> i32 { f(); return 0; }",
           "300", "literal does not fit u8", "return: literal too large");
    ok_src("fn f() -> u8 { return 0; }\n"
           "fn main() -> i32 { let x: u64 = f() as u64; return 0; }",
           "return: cast widens explicitly");
    err_at("fn f() -> u8 { return 0; }\n"
           "fn main() -> i32 { let x: u64 = f(); return 0; }", "f(); return 0;",
           "expected u64, found u8", "return: no implicit widening");
    err_at("fn main() -> i32 { if 1 { return 0; } return 0; }", "1 {",
           "condition must be bool", "condition: integer");
    err_at("fn main() -> i32 { let x: u8 = 0; while x { break; } "
           "return 0; }", "x {",
           "condition must be bool", "condition: while over an integer");
    ok_src("fn main() -> i32 { if true { return 0; } return 0; }",
           "condition: bool literal");
    ok_src("fn main() -> i32 { if true & false { return 0; } return 0; }",
           "condition: folded bool expression");
    err_at("fn main() -> i32 { let a: [2]u8 = [0, 0]; let i: u32 = 0; "
           "let x: u8 = a[i]; return 0; }", "i];",
           "expected u64, found u32", "index: must be u64");
    err_at("fn main() -> i32 { let p: *u8 = 0 as *u8; "
           "let x: u8 = p[0]; return 0; }", "p[0]",
           "indexing requires an array", "index: on a pointer");
    err_at("fn main() -> i32 { let b: bool = true; "
           "let x: u8 = b[0]; return 0; }", "b[0]",
           "indexing requires an array", "index: on a bool");
    ok_src("fn main() -> i32 { let a: [2]u8 = [0, 0]; "
           "let x: u8 = a[18446744073709551615]; return 0; }",
           "index: u64-maximum literal");
    ok_src("fn main() -> i32 { let a: [2][2]u8 = [[0, 0], [0, 0]]; "
           "let x: u8 = a[0][1]; return 0; }",
           "index: chained over an array of arrays");
}
