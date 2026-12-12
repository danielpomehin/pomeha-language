/* test_sema: test_operators, test_casts, test_arrays. */

#include "suite.h"

/* ---- operator typing (syntax.md §8.2) ---- */
void test_operators(void)
{
    err_at("fn main() -> i32 { let a: bool = true; let b: bool = false; "
           "let x: u8 = a + b; return 0; }", "a + b",
           "operator '+' requires integer operands", "op: add two bools");
    err_at("fn main() -> i32 { let p: *u8 = 0 as *u8; "
           "let q: *u8 = 0 as *u8; let x: u8 = p + q; return 0; }", "p + q",
           "operator '+' requires integer operands", "op: add a pointer");
    err_at("fn main() -> i32 { let x: u32 = 0; let y: u64 = 0; "
           "let z: u64 = x + y; return 0; }", "x + y",
           "operator '+' requires two operands of the same type",
           "op: mixed widths");
    err_at("fn main() -> i32 { let a: bool = true; let b: bool = false; "
           "let x: bool = a < b; return 0; }", "a < b",
           "operator '<' requires integer operands", "op: less on bools");
    err_at("fn main() -> i32 { let x: u8 = 0; let b: bool = true; "
           "let y: bool = x == b; return 0; }", "x == b",
           "operator '==' requires two operands of the same type",
           "op: equality across kinds");
    err_at("fn main() -> i32 { let p: *u8 = 0 as *u8; "
           "let q: *u16 = 0 as *u16; let y: bool = p == q; return 0; }",
           "p == q", "operator '==' requires two operands of the same type",
           "op: equality of different pointees");
    ok_src("fn main() -> i32 { let p: *u8 = 0 as *u8; "
           "let q: *u8 = 0 as *u8; let y: bool = p == q; return 0; }",
           "op: pointer equality, same pointee");
    ok_src("fn main() -> i32 { let a: bool = true; let b: bool = false; "
           "let y: bool = a == b; return 0; }", "op: bool equality");
    ok_src("fn main() -> i32 { let x: u8 = 0; let y: bool = x == 0; "
           "return 0; }", "op: integer equality with a literal");
    err_at("fn main() -> i32 { let p: *u8 = 0 as *u8; "
           "let q: *u8 = 0 as *u8; let x: u8 = p & q; return 0; }", "p & q",
           "operator '&' requires integer or bool operands",
           "op: bitwise on pointers");
    err_at("fn main() -> i32 { let x: u64 = 0; let y: u64 = -x; "
           "return 0; }", "-x",
           "unary '-' requires a signed integer", "op: neg on unsigned");
    err_at("fn main() -> i32 { let b: bool = true; let x: u8 = ~b; "
           "return 0; }", "~b",
           "unary '~' requires an integer", "op: complement of a bool");
    err_at("fn main() -> i32 { let x: u8 = 0; let y: u8 = !x; return 0; }",
           "!x", "unary '!' requires bool", "op: not on an integer");
    err_at("fn main() -> i32 { let x: u8 = 0; let y: u8 = *x; return 0; }",
           "*x", "unary '*' requires a pointer", "op: deref of an integer");
    err_at("fn main() -> i32 { let x: u8 = 0; let y: u8 = **x; return 0; }",
           "*x", "unary '*' requires a pointer", "op: deref of a deref");
    err_at("fn f() -> u8 { return 0; }\n"
           "fn main() -> i32 { let p: *u8 = &f(); return 0; }", "&f()",
           "operand of '&' must be an lvalue", "op: address of a call");
    err_at("fn main() -> i32 { let x: u8 = 0; let y: u8 = 1; "
           "let p: *u8 = &(x + y); return 0; }", "&(x",
           "operand of '&' must be an lvalue", "op: address of an expression");
    err_at("fn main() -> i32 { let p: *u8 = &1; return 0; }", "&1",
           "operand of '&' must be an lvalue", "op: address of a literal");
    ok_src("fn main() -> i32 { let a: [2]u8 = [0, 0]; "
           "let p: *[2]u8 = &a; let q: *u8 = &a[0]; return 0; }",
           "op: address of an array and of an element");
    ok_src("fn main() -> i32 { let p: *u8 = 0 as *u8; "
           "let q: **u8 = &p; return 0; }",
           "op: address of a pointer");
    ok_src("fn main() -> i32 { let x: i16 = 0; "
           "let y: i16 = -x + ~x; return 0; }",
           "op: signed neg and complement");
    ok_src("fn main() -> i32 { let x: i32 = -5; "
           "let y: bool = x <= -10 | x >= 10; return 0; }",
           "op: comparisons against negative constants");
    err_at("fn main() -> i32 { let x: u8 = 0; let y: u8 = x + 300; "
           "return 0; }", "300", "literal does not fit u8",
           "op: literal operand does not fit the neighbor");
    ok_src("fn main() -> i32 { let x: u8 = 0; let y: u8 = x + 1 + 2; "
           "return 0; }", "op: constant chain takes the neighbor's type");
    ok_src("fn main() -> i32 { let x: u64 = 0; let y: u64 = 1 + 2 + x; "
           "return 0; }", "op: constant group on the left");
}

/* ---- casts (syntax.md §8.7) ---- */
void test_casts(void)
{
    err_at("fn main() -> i32 { let b: bool = true; "
           "let x: u8 = b as u8; return 0; }", "b as u8",
           "cannot cast a bool", "cast: bool operand");
    err_at("fn main() -> i32 { let x: u8 = 0 as bool; return 0; }",
           "0 as bool", "cast target must be an integer or pointer",
           "cast: to bool");
    err_at("fn main() -> i32 { let x: u8 = 0 as [2]u8; return 0; }",
           "0 as [2]u8", "cast target must be an integer or pointer",
           "cast: to an array");
    err_at("fn main() -> i32 { let a: [2]u8 = [0, 0]; "
           "let x: u64 = a as u64; return 0; }", "a as u64",
           "cast operand must be an integer or pointer",
           "cast: array operand");
    ok_src("fn main() -> i32 { let p: *u8 = 0 as *u8; "
           "let x: u64 = p as u64; let q: *u16 = p as u64 as *u16; "
           "return 0; }",
           "cast: chains left to right");
    ok_src("fn main() -> i32 { let x: u8 = 300 as u8; return 0; }",
           "cast: narrowing constant");
    ok_src("fn f(p: *u8) { return; }\n"
           "fn main() -> i32 { f(0xB8000 as *u8); return 0; }",
           "cast: integer to pointer argument");
    err_at("fn main() -> i32 { let y: u32 = 0; "
           "let x: u8 = y as u64; return 0; }", "y as u64",
           "expected u8, found u64", "cast: result type must match");
    ok_src("fn main() -> i32 { let p: *u8 = 0 as *u8; "
           "let x: u64 = p as u64; let y: u16 = p as u16; return 0; }",
           "cast: pointer to integer widths");
    err_at("let X: u8 = 300 as u16;\nfn main() -> i32 { return 0; }",
           "300 as u16", "expected u8, found u16",
           "cast: constant cast type must match");
}

/* ---- arrays (syntax.md §4.4, §10) ---- */
void test_arrays(void)
{
    err_at("let A: [3]u8 = [1, 2];\nfn main() -> i32 { return 0; }",
           "[1, 2]", "array literal has 2 elements, expected 3",
           "array: global count low");
    err_at("let A: [2]u8 = [1, 2, 3];\nfn main() -> i32 { return 0; }",
           "[1, 2, 3]", "array literal has 3 elements, expected 2",
           "array: global count high");
    err_at("fn main() -> i32 { let a: [2]u8 = [1]; return 0; }", "[1]",
           "array literal has 1 elements, expected 2",
           "array: local count low");
    err_at("let GRID: [2][3]u8 = [[1, 2], [3, 4]];\n"
           "fn main() -> i32 { return 0; }", "[1, 2]",
           "array literal has 2 elements, expected 3",
           "array: nested count");
    ok_src("let GRID: [2][3]u8 = [[1, 2, 3], [4, 5, 6]];\n"
           "fn main() -> i32 { let g: u8 = GRID[1][2]; return 0; }",
           "array: nested literal valid");
    err_at("fn main() -> i32 { let a: [2]u8 = [[1], [2]]; return 0; }",
           "[1]", "array literal is only allowed as an initializer",
           "array: nested literal in a scalar element");
    err_at("fn g(a: [2]u8) { return; }\n"
           "fn main() -> i32 { g([0, 0]); return 0; }", "fn g",
           "array type not allowed for a parameter", "array: parameter type");
    err_at("fn g() -> [2]u8 { return [0, 0]; }\n"
           "fn main() -> i32 { return 0; }", "fn g",
           "array type not allowed for a return type", "array: return type");
    err_at("let A: [0]u8 = [0];\nfn main() -> i32 { return 0; }", "let A",
           "array length must be at least 1", "array: zero length");
    err_at("let A: [18446744073709551616]u8 = [0];\n"
           "fn main() -> i32 { return 0; }", "let A",
           "array length exceeds u64", "array: overflowing length");
    err_at("fn main() -> i32 { let mut a: [2]u8 = [0, 0]; let i: u32 = 0; "
           "a[i] = 1; return 0; }", "i] = 1",
           "expected u64, found u32", "array: element assign index");
    err_at("fn main() -> i32 { let x: u8 = [0, 1]; return 0; }", "[0, 1]",
           "array literal is only allowed as an initializer",
           "array: literal in a scalar initializer");
    err_at("fn g(x: u8) { return; }\n"
           "fn main() -> i32 { g([0, 1]); return 0; }", "[0, 1]",
           "array literal is only allowed as an initializer",
           "array: literal as an argument");
    err_at("fn main() -> i32 { let mut a: [2]u8 = [0, 0]; a = [1, 2]; "
           "return 0; }", "a =",
           "arrays cannot be assigned", "array: literal as assign value");
    err_at("fn main() -> i32 { let x: u32 = 0; "
           "let a: [2]u8 = [0, x]; return 0; }", "x]",
           "expected u8, found u32", "array: element type mismatch");
    ok_src("let mut A: [2]u8 = [0, 0];\nfn main() -> i32 { A[1] = 2; "
           "return 0; }",
           "array: mutable global element assign");
    ok_src("fn f(row: *[4]u8) -> u8 { return (*row)[0]; }\n"
           "fn main() -> i32 { let a: [4]u8 = [1, 2, 3, 4]; "
           "return f(&a) as i32; }",
           "array: pointer to array parameter");
}
