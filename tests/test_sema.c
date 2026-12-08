/* test_sema.c — host unit tests for the stage 3 semantic checks
   (docs/testing.md layer 1). Own main(), explicit assertions, no test
   framework, C11 standard headers only, zero dependencies. Valid
   programs (syntax.md v0.4) produce no diagnostics; every error case asserts the span
   and the message of the first diagnostic; the sticky stop is asserted.
   The rule set is docs/syntax.md v0.1 §2–§11. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/sema.h"

static int g_fail = 0;

static void check(int ok, const char *name)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fail++;
    }
}

static void ck(int ok, const char *name)
{
    check(ok, name);
}

static Parser P;
static Sema SM;
static const Program *PR;
static const char *SRC;   /* source of the current run, for slice checks */

/* Parse and check one program: 0 = clean, 1 = first semantic error,
   -1 = the source does not parse (every source here must parse: parse
   errors belong to test_parser.c). */
static int run(const char *src)
{
    SRC = src;
    parser_init(&P, 0, (const u8 *)src, (u32)strlen(src));
    PR = parser_run(&P);
    if (PR == NULL)
        return -1;
    sema_init(&SM, (const u8 *)src);
    return sema_run(&SM, PR);
}

static void ok_src(const char *src, const char *name)
{
    char buf[256];
    int r = run(src);
    if (r == -1) {
        sprintf(buf, "%s (parses)", name);
        check(0, buf);
        return;
    }
    sprintf(buf, "%s (no diagnostics)", name);
    check(r == 0, buf);
}

/* Locate needle in src (NULL needle = the end-of-file position) and
   report its 1-based line and byte column, the way the lexer tracks
   positions. */
static void pos_of(const char *src, const char *needle, u32 *line, u32 *col)
{
    const char *p = needle ? strstr(src, needle) : src + strlen(src);
    const char *ls = p;
    const char *q = src;
    u32 l = 1;
    while (ls > src && ls[-1] != '\n')
        ls--;
    while (q < ls) {
        if (*q++ == '\n')
            l++;
    }
    *line = l;
    *col = (u32)(p - ls) + 1;
}

static void err_at(const char *src, const char *needle, const char *msg,
                   const char *name)
{
    char buf[256];
    u32 line, col;
    int r = run(src);
    if (r == -1) {
        sprintf(buf, "%s (parses)", name);
        check(0, buf);
        return;
    }
    if (r != 1) {
        sprintf(buf, "%s (error reported)", name);
        check(0, buf);
        return;
    }
    pos_of(src, needle, &line, &col);
    sprintf(buf, "%s (position)", name);
    check(SM.err == 1 && SM.err_file == 0 && SM.err_line == line &&
          SM.err_col == col, buf);
    sprintf(buf, "%s (message)", name);
    check(SM.err_msg != NULL && strcmp(SM.err_msg, msg) == 0, buf);
}

/* ---- entry point (syntax.md §2) ---- */

static void test_entry(void)
{
    ok_src("fn main() -> i32 { return 0; }", "entry: minimal program");
    ck(run("fn f() { return; }") == 1 && SM.err_file == 0 &&
       SM.err_line == 1 && SM.err_col == 1 &&
       strcmp(SM.err_msg, "no 'main' function") == 0,
       "entry: no main reports at 1:1");
    ck(run("") == 1 && SM.err_line == 1 && SM.err_col == 1 &&
       strcmp(SM.err_msg, "no 'main' function") == 0,
       "entry: empty program has no main");
    err_at("fn main() -> i32 { return 0; }\nfn main() -> i32 { return 1; }",
           "fn main() -> i32 { return 1", "duplicate name 'main'",
           "entry: duplicate main");
    err_at("fn main(x: u8) -> i32 { return 0; }", "fn main",
           "main must be 'fn main() -> i32'", "entry: main with a parameter");
    err_at("fn main() -> u64 { return 0; }", "fn main",
           "main must be 'fn main() -> i32'",
           "entry: main with another return type");
    err_at("fn main() { return; }", "fn main",
           "main must be 'fn main() -> i32'", "entry: void main");
}

/* ---- duplicate names (syntax.md §2 flat namespace, §5 no shadowing) ---- */

static void test_duplicates(void)
{
    err_at("fn f() { return; }\nfn f() { return 1; }", "fn f() { return 1",
           "duplicate name 'f'", "dup: fn and fn");
    err_at("let A: u8 = 0;\nlet A: u8 = 1;", "let A: u8 = 1;",
           "duplicate name 'A'", "dup: global and global");
    err_at("let A: u8 = 0;\nfn A() { return; }", "fn A(",
           "duplicate name 'A'", "dup: global then fn");
    err_at("fn A() { return; }\nlet A: u8 = 0;", "let A:",
           "duplicate name 'A'", "dup: fn then global");
    err_at("fn f(a: u8, a: u8) { return; }\nfn main() -> i32 { return 0; }", "fn f",
           "duplicate name 'a'", "dup: param and param");
    err_at("fn f(a: u8) { let a: u8 = 0; }\n           fn main() -> i32 { return 0; }", "let a:",
           "duplicate name 'a'", "dup: param then local");
    err_at("fn f() { let x: u8 = 0; let x: u8 = 1; }\n           fn main() -> i32 { return 0; }", "let x: u8 = 1;",
           "duplicate name 'x'", "dup: local and local");
    err_at("fn f() { if true { let x: u8 = 0; } else { let x: u8 = 1; } }\n           fn main() -> i32 { return 0; }",
           "let x: u8 = 1;", "duplicate name 'x'", "dup: sibling blocks");
    err_at("let G: u8 = 0;\nfn f() { let G: u8 = 0; }\n           fn main() -> i32 { return 0; }", "let G: u8 = 0; }",
           "duplicate name 'G'", "dup: local shadows global");
    err_at("fn f() { return; }\nfn main() -> i32 { let f: u8 = 0; return 0; }",
           "let f:", "duplicate name 'f'", "dup: local shadows fn");
    err_at("let P: u8 = 0;\nfn f(P: u8) { return; }\n           fn main() -> i32 { return 0; }", "fn f(P:",
           "duplicate name 'P'", "dup: param shadows global");
    /* a name free in one function is free in another */
    ok_src("fn f() { let x: u8 = 0; return; }\n"
           "fn g() { let x: u8 = 0; return; }\n"
           "fn main() -> i32 { return 0; }",
           "dup: locals of different functions");
}

/* ---- declaration resolution (syntax.md §2, §5 scope) ---- */

static void test_undeclared(void)
{
    err_at("fn main() -> i32 { return x; }", "x;",
           "undeclared name 'x'", "undecl: return value");
    err_at("fn main() -> i32 { x = 1; return 0; }", "x =",
           "undeclared name 'x'", "undecl: assign target");
    err_at("fn main() -> i32 { return f(); }", "f(",
           "undeclared name 'f'", "undecl: call");
    err_at("fn main() -> i32 { f(1); return 0; }", "f(1)",
           "undeclared name 'f'", "undecl: call statement");
    err_at("fn main() -> i32 { let y: u8 = x; return 0; }", "x;",
           "undeclared name 'x'", "undecl: initializer");
    err_at("fn main() -> i32 { let x: u8 = x; return 0; }", "x;",
           "undeclared name 'x'", "undecl: own initializer");
    err_at("fn main() -> i32 { if true { let x: u8 = 0; } x = 1; return 0; }",
           "x = 1", "undeclared name 'x'", "undecl: scope ended");
    err_at("fn main() -> i32 { x = 1; let x: u8 = 0; return 0; }", "x = 1",
           "undeclared name 'x'", "undecl: use before declaration");
    err_at("fn g() { return; }\nfn main() -> i32 { g = 1; return 0; }",
           "g =", "'g' is a function, not a value",
           "undecl: fn as assign target");
    err_at("fn g() { return; }\nfn main() -> i32 { let y: u8 = g; return 0; }",
           "g;", "'g' is a function, not a value",
           "undecl: fn as a value");
    ok_src("fn main() -> i32 { let x: u8 = 1; if true { let y: u8 = x; } "
           "return 0; }",
           "scope: inner block sees the outer binding");
    err_at("fn main() -> i32 { if true { let y: u8 = 1; } "
           "let z: u8 = y; return 0; }", "y;",
           "undeclared name 'y'", "scope: inner binding ends with the block");
    ok_src("fn main() -> i32 { if true { let a: u8 = 1; } "
           "else { let b: u8 = 2; } return 0; }",
           "scope: sibling blocks with distinct names");
}

/* ---- assignment rules (syntax.md §5, §7.2, §10) ---- */

static void test_assign(void)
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

static void test_calls(void)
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

/* ---- operator typing (syntax.md §8.2) ---- */

static void test_operators(void)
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

static void test_casts(void)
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

static void test_arrays(void)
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

/* ---- constant initializers (syntax.md §6.3, §8.6) ---- */

static void test_const(void)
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

static void test_termination(void)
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

static void test_sticky(void)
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

/* ---- smoke: valid programs over the whole rule set ---- */

static const char *EXAMPLE =
    "let FB: *u8 = 0xB8000 as *u8;\n"
    "let mut POKED: u64 = 0;\n"
    "let MASK: [4]u8 = [1, 2, 4, 8];\n"
    "let GRID: [2][3]u8 = [[1, 2, 3], [4, 5, 6]];\n"
    "fn poke(addr: u64, byte: u8) {\n"
    "    let p: *u8 = addr as *u8;\n"
    "    *p = byte;\n"
    "    return;\n"
    "}\n"
    "fn clear_slot(slot: **u8) {\n"
    "    **slot = 0;\n"
    "    return;\n"
    "}\n"
    "fn bit_count(x: u32) -> u32 {\n"
    "    let mut n: u32 = 0;\n"
    "    let mut v: u32 = x;\n"
    "    while v != 0 {\n"
    "        n = n + (v & 1);\n"
    "        v = v >> 1;\n"
    "    }\n"
    "    return n;\n"
    "}\n"
    "fn scramble(x: i16) -> i16 {\n"
    "    let a: i16 = ~x;\n"
    "    let b: i16 = x ^ 0x00FF;\n"
    "    let c: i16 = x << 2;\n"
    "    let d: bool = (a < 0) | (b > 0);\n"
    "    if d {\n"
    "        return c;\n"
    "    }\n"
    "    return a - b + c;\n"
    "}\n"
    "fn divmod(x: i32, y: i32) -> i32 {\n"
    "    let q: i32 = x / y;\n"
    "    let r: i32 = x % y;\n"
    "    return q + r;\n"
    "}\n"
    "fn clamp(x: i32) -> i32 {\n"
    "    if x <= -10 {\n"
    "        return -10;\n"
    "    }\n"
    "    if x >= 10 {\n"
    "        return 10;\n"
    "    }\n"
    "    return x;\n"
    "}\n"
    "fn cast_demo(w: u32) -> u8 {\n"
    "    let small: u8 = w as u8;\n"
    "    let wide: i64 = w as i64;\n"
    "    let back: u8 = wide as u8;\n"
    "    let mid: u16 = w as u16;\n"
    "    let neg: i64 = -1;\n"
    "    let tiny: i8 = -128;\n"
    "    let lo: u8 = 0b11110000;\n"
    "    return small + back + neg as u8 + mid as u8 + tiny as u8 + lo;\n"
    "}\n"
    "fn sum_row(row: *[4]u8) -> u32 {\n"
    "    let mut total: u32 = 0;\n"
    "    let mut i: u64 = 0;\n"
    "    while i < 4 {\n"
    "        if i == 1 {\n"
    "            i = i + 1;\n"
    "            continue;\n"
    "        }\n"
    "        if i == 3 {\n"
    "            break;\n"
    "        }\n"
    "        total = total + ((*row)[i] as u32);\n"
    "        i = i + 1;\n"
    "    }\n"
    "    return total;\n"
    "}\n"
    "fn main() -> i32 {\n"
    "    let mut cursor: *u8 = 0 as *u8;\n"
    "    if cursor == (0 as *u8) {\n"
    "        cursor = FB;\n"
    "    }\n"
    "    *cursor = 0x2A;\n"
    "    poke(FB as u64 + 1, 0x41);\n"
    "    POKED = POKED + 1;\n"
    "    let cell: u8 = 9;\n"
    "    let p: *u8 = &cell;\n"
    "    clear_slot(&p);\n"
    "    let n: u32 = bit_count(0xF0F0);\n"
    "    let s: u32 = sum_row(&MASK);\n"
    "    let g: u8 = GRID[0][2];\n"
    "    let c: i32 = clamp(-25);\n"
    "    let cd: u8 = cast_demo(70000);\n"
    "    let mut ok: bool = true;\n"
    "    while ok {\n"
    "        ok = false;\n"
    "    }\n"
    "    let flags_ok: bool = (n == 8) & (s == 5) & (c == -10) & !(g != 3);\n"
    "    if flags_ok {\n"
    "        return 0;\n"
    "    } else {\n"
    "        return 1;\n"
    "    }\n"
    "}\n";

static void test_valid_programs(void)
{
    ok_src("fn main() -> i32 { return 0; }", "valid: minimal");
    ok_src("fn is_even(n: u64) -> bool {\n"
           "    if n == 0 {\n"
           "        return true;\n"
           "    }\n"
           "    return is_odd(n - 1);\n"
           "}\n"
           "fn is_odd(n: u64) -> bool {\n"
           "    if n == 0 {\n"
           "        return false;\n"
           "    }\n"
           "    return is_even(n - 1);\n"
           "}\n"
           "fn fact(n: u64) -> u64 {\n"
           "    if n <= 1 {\n"
           "        return 1;\n"
           "    }\n"
           "    return n * fact(n - 1);\n"
           "}\n"
           "fn main() -> i32 {\n"
           "    if is_even(10) {\n"
           "        return 0;\n"
           "    }\n"
           "    return 1;\n"
           "}\n",
           "valid: recursion and mutual recursion, two passes");
    ok_src("let MASK: u8 = 0x0F;\n"
           "fn main() -> i32 {\n"
           "    let mut x: i32 = -5;\n"
           "    let mut b: bool = false;\n"
           "    b = (x < 0) & (x > -10);\n"
           "    b = !b | (x == -5);\n"
           "    x = (x << 2) + (x >> 1);\n"
           "    x = x ^ 0xFF & 0x0F;\n"
           "    let y: i64 = x as i64;\n"
           "    let z: u64 = y as u64;\n"
           "    let w: u8 = z as u8;\n"
           "    let p: *u8 = 0xB8000 as *u8;\n"
           "    if p == (0 as *u8) {\n"
           "        return 1;\n"
           "    }\n"
           "    if MASK == (0x0F & 0xFF) {\n"
           "        return 0;\n"
           "    }\n"
           "    return 1;\n"
           "}\n",
           "valid: operators, casts, eager bool logic");
    ok_src("let mut BASE: u64 = 0;\n"
           "let FB: *u8 = 0xB8000 as *u8;\n"
           "let GRID: [2][2]u64 = [[1, 2], [3, 4]];\n"
           "fn poke(addr: u64, byte: u8) {\n"
           "    let p: *u8 = addr as *u8;\n"
           "    *p = byte;\n"
           "    return;\n"
           "}\n"
           "fn sum_row(row: *[3]u64) -> u64 {\n"
           "    let mut total: u64 = 0;\n"
           "    let mut i: u64 = 0;\n"
           "    while i < 3 {\n"
           "        total = total + (*row)[i];\n"
           "        i = i + 1;\n"
           "    }\n"
           "    return total;\n"
           "}\n"
           "fn main() -> i32 {\n"
           "    let mut a: [3]u64 = [1, 2, 3];\n"
           "    a[1] = GRID[0][1];\n"
           "    BASE = a[2] + sum_row(&a);\n"
           "    poke(FB as u64, 0x2A);\n"
           "    return 0;\n"
           "}\n",
           "valid: arrays, pointers, globals, call statements");
    ok_src(EXAMPLE, "valid: the annotated §15 example program");
}

/* ---- structs (syntax.md v0.2 §4.6: layout facts, storage semantics,
   full explicit initializers, field access) ---- */

static void test_structs(void)
{
    /* accept paths */
    ok_src("struct Point { x: u32, y: u32 }\n"
           "fn main() -> i32 {\n"
           "    let p: Point = { x: 1, y: 2 };\n"
           "    let a: u32 = p.x;\n"
           "    return a as i32;\n"
           "}\n",
           "struct: literal init and field read");
    ok_src("struct Point { x: u32, y: u32 }\n"
           "fn main() -> i32 {\n"
           "    let mut p: Point = { x: 1, y: 2 };\n"
           "    p.y = 5;\n"
           "    let q: *Point = &p;\n"
           "    (*q).x = 7;\n"
           "    return ((*q).y + p.x) as i32;\n"
           "}\n",
           "struct: field assign, pointer field access");
    ok_src("struct Point { x: u32, y: u32 }\n"
           "let ORIGIN: Point = { x: 0, y: 0 };\n"
           "fn main() -> i32 { return ORIGIN.x as i32; }\n",
           "struct: immutable global with constant fields");
    ok_src("struct Point { x: u32, y: u32 }\n"
           "let mut CURSOR: Point = { x: 1, y: 2 };\n"
           "fn main() -> i32 { CURSOR.x = 3; return CURSOR.y as i32; }\n",
           "struct: mutable global field assign");
    ok_src("struct Pad { a: u8, b: u32, c: u16 }\n"
           "fn main() -> i32 { let p: Pad = { a: 1, b: 2, c: 3 }; "
           "return (p.a as u32 + p.b + p.c as u32) as i32; }\n",
           "struct: three fields with padding layout");
    ok_src("struct Inner { v: u64 }\n"
           "struct Outer { tag: u8, in: Inner, rows: [2]Inner, next: *Outer }\n"
           "fn main() -> i32 {\n"
           "    let mut o: Outer = { tag: 1, in: { v: 2 }, "
           "rows: [{ v: 3 }, { v: 4 }], next: 0 as *Outer };\n"
           "    o.next = &o;\n"
           "    o.rows[0].v = o.in.v;\n"
           "    return o.tag as i32;\n"
           "}\n",
           "struct: nesting, array field, self-pointer, chained targets");
    ok_src("struct Point { x: u32, y: u32 }\n"
           "fn sum(p: *Point) -> u64 { return (*p).x as u64 + (*p).y as u64; }\n"
           "fn main() -> i32 {\n"
           "    let p: Point = { x: 1, y: 2 };\n"
           "    return sum(&p) as i32;\n"
           "}\n",
           "struct: pointer-to-struct parameter, &p argument");
    ok_src("struct Point { x: u32, y: u32 }\n"
           "fn main() -> i32 {\n"
           "    let a: [2]Point = [{ x: 1, y: 2 }, { x: 3, y: 4 }];\n"
           "    let mut b: [2]Point = [{ x: 0, y: 0 }, { x: 0, y: 0 }];\n"
           "    b[1].y = a[0].y;\n"
           "    return a[1].x as i32;\n"
           "}\n",
           "struct: arrays of structs, element field access");
    ok_src("struct Point { x: u32, y: u32 }\n"
           "fn main() -> i32 {\n"
           "    let p: Point = { x: 1, y: 2 };\n"
           "    let q: *Point = &p;\n"
           "    let r: *u32 = &p.x;\n"
           "    let same: bool = q == q;\n"
           "    let z: u64 = q as u64;\n"
           "    if same {\n"
           "        return (*r) as i32 + z as i32;\n"
           "    }\n"
           "    return 1;\n"
           "}\n",
           "struct: &field, pointer equality, pointer cast");
    ok_src("struct P { x: u8 }\n"
           "fn f(p: *P) { return; }\n"
           "fn main() -> i32 {\n"
           "    let mut p: P = { x: 1 };\n"
           "    f(&p);\n"
           "    return 0;\n"
           "}\n",
           "struct: pointer parameter without a value copy");

    /* declaration errors */
    err_at("struct S { x: u32, x: u64 }\nfn main() -> i32 { return 0; }",
           "struct S", "duplicate name 'x'", "struct decl: duplicate field");
    err_at("struct S { f: Foo }\nfn main() -> i32 { return 0; }",
           "struct S", "unknown type 'Foo'", "struct decl: unknown field type");
    err_at("struct A { a: A }\nfn main() -> i32 { return 0; }",
           "struct A", "recursive struct 'A'", "struct decl: direct recursion");
    err_at("struct A { b: B }\nstruct B { a: A }\n"
           "fn main() -> i32 { return 0; }",
           "struct A", "recursive struct 'A'", "struct decl: mutual recursion");
    err_at("struct S { f: [0]u8 }\nfn main() -> i32 { return 0; }",
           "struct S", "array length must be at least 1",
           "struct decl: zero-length array field");

    /* named type resolution */
    err_at("fn main() -> i32 { let p: Point = { x: 1 }; return 0; }",
           "let p", "unknown type 'Point'", "named type: undeclared");
    err_at("fn f() -> u8 { return 0; }\n"
           "fn main() -> i32 { let x: f = 0; return 0; }",
           "let x", "'f' is not a struct type", "named type: a fn name");
    err_at("let G: u8 = 0;\nfn main() -> i32 { let x: G = 0; return 0; }",
           "let x", "'G' is not a struct type", "named type: a global name");
    err_at("struct S { x: u32 }\n"
           "fn g(p: S) { return; }\nfn main() -> i32 { return 0; }",
           "fn g", "struct type not allowed for a parameter",
           "named type: struct parameter");
    err_at("struct S { x: u32 }\n"
           "fn g() -> S { }\nfn main() -> i32 { return 0; }",
           "fn g", "struct type not allowed for a return type",
           "named type: struct return type");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { let x: u8 = 5 as S; return 0; }",
           "5 as S", "cast target must be an integer or pointer",
           "named type: cast to struct");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { let p: S = { x: 1 }; let y: u64 = p as u64; "
           "return 0; }",
           "p as u64", "cast operand must be an integer or pointer",
           "named type: cast of a struct value");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { return S; }",
           "S;", "'S' is a struct, not a value",
           "named type: struct name as a value");
    err_at("struct S { x: u32 }\nfn main() -> i32 { S(); return 0; }",
           "S();", "'S' is not a function", "named type: struct name called");

    /* field access errors */
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { let p: S = { x: 1 }; let y: u32 = p.z; "
           "return 0; }",
           "p.z", "unknown field 'z'", "field: unknown selector");
    err_at("fn main() -> i32 { let x: u8 = 0; let y: u8 = x.f; return 0; }",
           "x.f", "field access requires a struct",
           "field: base is an integer");
    err_at("fn main() -> i32 { let p: *u8 = 0 as *u8; let y: u8 = p.f; "
           "return 0; }",
           "p.f", "field access requires a struct",
           "field: pointer base needs an explicit deref");
    err_at("fn main() -> i32 { let a: [2]u8 = [0, 0]; let y: u8 = a.f; "
           "return 0; }",
           "a.f", "field access requires a struct",
           "field: base is an array");
    err_at("struct S { a: u8 }\nstruct T { b: u8 }\n"
           "fn main() -> i32 { let p: S = { a: 1 }; let y: u8 = p.b; "
           "return 0; }",
           "p.b", "unknown field 'b'", "field: selector of another struct");

    /* whole-struct copies are rejected */
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { let p: S = { x: 1 }; let mut q: S = { x: 0 }; "
           "q = p; return 0; }",
           "q = p", "structs cannot be assigned", "copy: binding assignment");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { let p: S = { x: 1 }; let q: *S = &p; "
           "*q = p; return 0; }",
           "*q = p", "structs cannot be assigned", "copy: through a pointer");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { let mut a: [2]S = [{ x: 1 }, { x: 2 }]; "
           "let p: S = { x: 3 }; a[0] = p; return 0; }",
           "a[0] = p", "structs cannot be assigned", "copy: element assign");
    err_at("struct S { x: u32 }\n"
           "fn g(p: *S) { return; }\n"
           "fn main() -> i32 { let p: S = { x: 1 }; g(p); return 0; }",
           "p)", "structs cannot be passed as arguments", "copy: argument");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { let p: S = { x: 1 }; return p; }",
           "p;", "structs cannot be returned",
           "copy: returned as the result");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { let p: S = { x: 1 }; let q: S = p; return 0; }",
           "p;", "composites are storage, not values",
           "copy: composite initializer from a value");
    err_at("struct A { m: [2]u8 }\n"
           "fn main() -> i32 { let a: A = { m: [1, 2] }; "
           "let b: [2]u8 = a.m; return 0; }",
           "a.m;", "composites are storage, not values",
           "copy: array field read into a binding");

    /* struct literal errors: full explicit field lists */
    err_at("struct S { x: u32, y: u32 }\n"
           "fn main() -> i32 { let p: S = { x: 1 }; return 0; }",
           "{ x: 1 }", "struct literal has 1 fields, expected 2",
           "lit: partial initialization");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { let p: S = { }; return 0; }",
           "{ }", "struct literal has 0 fields, expected 1",
           "lit: empty initializer");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { let p: S = { x: 1, y: 2 }; return 0; }",
           "{ x: 1, y: 2 }", "struct literal has 2 fields, expected 1",
           "lit: extra field");
    err_at("struct S { x: u32, y: u32 }\n"
           "fn main() -> i32 { let p: S = { x: 1, z: 22 }; return 0; }",
           "22 }", "unknown field 'z'", "lit: unknown field");
    err_at("struct S { x: u32, y: u32 }\n"
           "fn main() -> i32 { let p: S = { y: 1, x: 2 }; return 0; }",
           "1, x", "struct literal fields must be in declaration order",
           "lit: fields out of order");
    err_at("struct S { x: u8 }\n"
           "fn main() -> i32 { let p: S = { x: 300 }; return 0; }",
           "300", "literal does not fit u8", "lit: field value does not fit");
    err_at("struct S { x: u32, y: u32 }\n"
           "fn main() -> i32 { let p: S = { x: 1, y: true }; return 0; }",
           "true", "expected u32, found bool", "lit: field type mismatch");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { let x: u8 = { x: 1 }; return 0; }",
           "{ x: 1 }", "struct literal is only allowed as an initializer",
           "lit: scalar binding");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { let mut p: S = { x: 1 }; p = { x: 2 }; return 0; }",
           "p =", "structs cannot be assigned", "lit: as an assign value");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { return 0; }\n"
           "let P: S = 5;",
           "5;", "expected S, found integer literal",
           "lit: global scalar into a struct");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { return 0; }\n"
           "let P: S = { x: 1, y: 2 };",
           "{ x: 1, y: 2 }", "struct literal has 2 fields, expected 1",
           "lit: global field count");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { return 0; }\n"
           "let P: S = { y: 1 };",
           "1 };", "unknown field 'y'", "lit: global unknown field");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { return 0; }\n"
           "let P: S = { x: 1 / 0 };",
           "1 / 0", "division by zero", "lit: global field const rules");
}

/* ---- unions (syntax.md v0.3 §4.7: every member overlaps at offset 0, no
   tag, storage semantics, single-entry initializers; the exact rule set is in
   src/sema.h) ---- */

static void test_unions(void)
{
    /* accept paths */
    ok_src("union Cell { num: u32, half: u16 }\n"
           "fn main() -> i32 {\n"
           "    let c: Cell = { num: 1 };\n"
           "    let a: u32 = c.num;\n"
           "    let b: u16 = c.half;\n"
           "    return (a + b as u32) as i32;\n"
           "}\n",
           "union: literal init and both member reads");
    ok_src("union Cell { num: u32, half: u16 }\n"
           "fn main() -> i32 {\n"
           "    let mut c: Cell = { num: 1 };\n"
           "    c.half = 5;\n"
           "    let p: *Cell = &c;\n"
           "    (*p).num = 7;\n"
           "    let x: u32 = (*p).num;\n"
           "    let y: u16 = c.half;\n"
           "    return (x + y as u32) as i32;\n"
           "}\n",
           "union: member assign, deref member access and assign");
    ok_src("union Cell { a: u16, b: u16 }\n"
           "fn main() -> i32 {\n"
           "    let c: Cell = { a: 1 };\n"
           "    let pa: *u16 = &c.a;\n"
           "    let pb: *u16 = &c.b;\n"
           "    let eq: bool = pa == pb;\n"
           "    *pb = 7;\n"
           "    if eq {\n"
           "        return *pa as i32;\n"
           "    }\n"
           "    return 2;\n"
           "}\n",
           "union: &member at the union address, write through it");
    ok_src("union Cell { num: u32, half: u16 }\n"
           "let G: Cell = { num: 1 };\n"
           "let mut M: Cell = { num: 0 };\n"
           "let mut PAIR: [2]Cell = [{ num: 0 }, { half: 0 }];\n"
           "fn main() -> i32 {\n"
           "    M.half = 2;\n"
           "    PAIR[1].num = 3;\n"
           "    return (G.num + M.half as u32 + PAIR[1].num + PAIR[0].half "
           "as u32) as i32;\n"
           "}\n",
           "union: globals, mutable member and element member assign");
    ok_src("union V { a: [3]u8, b: u16 }\n"
           "fn main() -> i32 {\n"
           "    let mut v: V = { a: [1, 2, 3] };\n"
           "    v.a[1] = 7;\n"
           "    let y: u16 = v.b;\n"
           "    return (v.a[1] + y as u8) as i32;\n"
           "}\n",
           "union: the syntax example union, array member indexed");
    ok_src("union Cell { num: u32, half: u16 }\n"
           "fn main() -> i32 {\n"
           "    let a: [2]Cell = [{ num: 1 }, { half: 2 }];\n"
           "    let mut b: [2]Cell = [{ num: 0 }, { half: 0 }];\n"
           "    b[1].num = 5;\n"
           "    let x: u32 = a[0].num;\n"
           "    let y: u16 = a[1].half;\n"
           "    return (b[1].num + x + y as u32) as i32;\n"
           "}\n",
           "union: arrays of unions, per-element member choice");
    ok_src("struct S { f: u32 }\n"
           "union U { num: u32, half: u16 }\n"
           "struct N { u: U }\n"
           "union Pair { halves: [2]u16, whole: u32 }\n"
           "union W { s: S, t: u64 }\n"
           "fn main() -> i32 {\n"
           "    let mut n: N = { u: { num: 1 } };\n"
           "    let mut c: Pair = { halves: [1, 2] };\n"
           "    let mut w: W = { s: { f: 3 } };\n"
           "    n.u.half = 4;\n"
           "    c.halves[1] = 5;\n"
           "    w.s.f = 6;\n"
           "    let x: u32 = n.u.num;\n"
           "    let y: u16 = c.halves[0];\n"
           "    let z: u32 = w.s.f;\n"
           "    return (x + z + y as u32 + c.whole as u32) as i32;\n"
           "}\n",
           "union: chains through structs, unions and arrays");
    ok_src("union Inner { y: u16 }\n"
           "union Outer { n: Inner, raw: u8 }\n"
           "struct Hold { n: Inner }\n"
           "fn main() -> i32 {\n"
           "    let o: Outer = { n: { y: 2 } };\n"
           "    let h: Hold = { n: { y: 3 } };\n"
           "    let x: u16 = o.n.y;\n"
           "    let z: u16 = h.n.y;\n"
           "    return (x + z) as i32;\n"
           "}\n",
           "union: nested union entry inside an enclosing literal");
    ok_src("union Cell { num: u32 }\n"
           "fn bump(c: *Cell) { (*c).num = (*c).num + 1; return; }\n"
           "fn main() -> i32 {\n"
           "    let mut c: Cell = { num: 1 };\n"
           "    bump(&c);\n"
           "    return c.num as i32;\n"
           "}\n",
           "union: pointer parameter, deref member assign in callee");
    ok_src("union Node { next: *Node, v: u64 }\n"
           "union Ref { p: *u8, tag: u64 }\n"
           "fn main() -> i32 {\n"
           "    let mut n: Node = { v: 1 };\n"
           "    n.next = &n;\n"
           "    let d: u8 = 0;\n"
           "    let r: Ref = { p: &d };\n"
           "    *r.p = 5;\n"
           "    let x: u8 = *r.p;\n"
           "    let y: u64 = n.v + (*n.next).v;\n"
           "    return (x as u64 + y) as i32;\n"
           "}\n",
           "union: self-pointer member and pointer member read");
    ok_src("union Flags { flag: bool, bits: u8 }\n"
           "fn main() -> i32 {\n"
           "    let f: Flags = { bits: 300 / 2 };\n"
           "    if f.flag {\n"
           "        return 1;\n"
           "    }\n"
           "    return f.bits as i32;\n"
           "}\n",
           "union: bool member read, folded entry constant fits");
    ok_src("union Cell { num: u32 }\n"
           "let G: Cell = { num: 2 + 3 };\n"
           "fn main() -> i32 {\n"
           "    let n: u32 = 5;\n"
           "    let c: Cell = { num: n };\n"
           "    return (G.num + c.num) as i32;\n"
           "}\n",
           "union: local entry from a variable, global entry constant");

    /* declaration errors */
    err_at("union U { x: u32 }\n"
           "union U { y: u16 }\n"
           "fn main() -> i32 { return 0; }\n",
           "union U { y", "duplicate name 'U'",
           "union decl: duplicate name");
    err_at("struct S { x: u32 }\n"
           "union S { y: u16 }\n"
           "fn main() -> i32 { return 0; }\n",
           "union S", "duplicate name 'S'",
           "union decl: name after a struct");
    err_at("union U { x: u32, x: u64 }\n"
           "fn main() -> i32 { return 0; }\n",
           "union U", "duplicate member 'x'",
           "union decl: duplicate member");
    err_at("union U { u: U }\n"
           "fn main() -> i32 { return 0; }\n",
           "union U", "recursive struct 'U'",
           "union decl: direct recursion");
    err_at("union A { b: B }\n"
           "union B { a: A }\n"
           "fn main() -> i32 { return 0; }\n",
           "union A", "recursive struct 'A'",
           "union decl: mutual recursion");
    err_at("struct S { u: U }\n"
           "union U { s: S }\n"
           "fn main() -> i32 { return 0; }\n",
           "struct S", "recursive struct 'S'",
           "union decl: cycle through a union");
    err_at("union U { f: Foo }\n"
           "fn main() -> i32 { return 0; }\n",
           "union U", "unknown type 'Foo'",
           "union decl: unknown member type");
    err_at("let G: u8 = 0;\n"
           "union U { f: G }\n"
           "fn main() -> i32 { return 0; }\n",
           "union U", "'G' is not a struct type",
           "union decl: member type is a global");
    err_at("union U { a: [0]u8 }\n"
           "fn main() -> i32 { return 0; }\n",
           "union U", "array length must be at least 1",
           "union decl: zero-length array member");

    /* named type resolution */
    err_at("fn main() -> i32 { let c: Cell = { x: 1 }; return 0; }\n",
           "let c", "unknown type 'Cell'", "union type: undeclared");

    /* member access errors */
    err_at("union U { x: u32 }\n"
           "fn main() -> i32 { let u: U = { x: 1 }; let y: u32 = u.z; "
           "return 0; }\n",
           "u.z", "unknown member 'z'", "union member: unknown selector");
    err_at("union A { x: u32 }\n"
           "union B { y: u32 }\n"
           "fn main() -> i32 { let a: A = { x: 1 }; let v: u32 = a.y; "
           "return 0; }\n",
           "a.y", "unknown member 'y'",
           "union member: selector of another union");
    err_at("union U { x: u32 }\n"
           "fn main() -> i32 { let p: *U = 0 as *U; let y: u32 = p.x; "
           "return 0; }\n",
           "p.x", "field access requires a struct",
           "union member: pointer base needs a deref");
    err_at("union U { x: u32 }\n"
           "fn main() -> i32 { let u: U = { x: 1 }; u.x = 5; return 0; }\n",
           "u.x", "cannot assign to immutable 'u'",
           "union member: assign through immutable binding");
    err_at("union U { x: u32 }\n"
           "fn main() -> i32 { let mut u: U = { x: 1 }; u.x = true; return "
           "0; }\n",
           "true", "expected u32, found bool",
           "union member: assign type mismatch");
    err_at("union U { x: u8 }\n"
           "fn main() -> i32 { let mut u: U = { x: 1 }; u.x = 300; return "
           "0; }\n",
           "300", "literal does not fit u8",
           "union member: assign value does not fit");

    /* whole-union copies are rejected */
    err_at("union U { x: u32 }\n"
           "fn main() -> i32 { let u: U = { x: 1 }; let mut v: U = { x: 2 "
           "}; v = u; return 0; }\n",
           "v = u", "structs cannot be assigned",
           "union copy: binding assignment");
    err_at("union U { x: u32 }\n"
           "fn main() -> i32 { let u: U = { x: 1 }; let q: *U = &u; *q = u; "
           "return 0; }\n",
           "*q = u", "structs cannot be assigned",
           "union copy: through a pointer");
    err_at("union U { x: u32 }\n"
           "fn main() -> i32 { let mut a: [2]U = [{ x: 1 }, { x: 2 }]; let "
           "u: U = { x: 3 }; a[0] = u; return 0; }\n",
           "a[0] = u", "structs cannot be assigned",
           "union copy: element assign");
    err_at("union U { x: u32 }\n"
           "fn g(p: *U) { return; }\n"
           "fn main() -> i32 { let u: U = { x: 1 }; g(u); return 0; }\n",
           "u)", "structs cannot be passed as arguments",
           "union copy: argument");
    err_at("union U { x: u32 }\n"
           "fn main() -> i32 { let u: U = { x: 1 }; return u; }\n",
           "u;", "structs cannot be returned",
           "union copy: returned as the result");
    err_at("union U { x: u32 }\n"
           "fn main() -> i32 { let u: U = { x: 1 }; let v: U = u; return 0; "
           "}\n",
           "u;", "composites are storage, not values",
           "union copy: composite initializer from a value");
    err_at("union A { m: [2]u8 }\n"
           "fn main() -> i32 { let a: A = { m: [1, 2] }; let b: [2]u8 = "
           "a.m; return 0; }\n",
           "a.m;", "composites are storage, not values",
           "union copy: array member read into a binding");

    /* union literal errors: exactly one member entry, whitelisted positions */
    err_at("union Inner { y: u16 }\n"
           "union Outer { n: Inner }\n"
           "fn main() -> i32 {\n"
           "    let mut o: Outer = { n: { y: 1 } };\n"
           "    o.n = { y: 2 };\n"
           "    return 0;\n"
           "}\n",
           "{ y: 2 }", "union literal outside a union-typed initializer",
           "union lit: outside a union-typed initializer");
    err_at("union U { x: u32 }\n"
           "fn g(p: *U) { return; }\n"
           "fn main() -> i32 { g({ x: 1 }); return 0; }\n",
           "{ x: 1 }", "struct literal is only allowed as an initializer",
           "union lit: as an argument");
    err_at("union U { x: u32 }\n"
           "fn main() -> i32 { let u: U = { }; return 0; }\n",
           "{ }", "struct literal has 0 fields, expected 1",
           "union lit: empty initializer");
    err_at("union U { x: u32, half: u16 }\n"
           "fn main() -> i32 { let u: U = { x: 1, half: 2 }; return 0; }\n",
           "{ x: 1, half: 2 }", "struct literal has 2 fields, expected 1",
           "union lit: two entries");
    err_at("union U { x: u32 }\n"
           "fn main() -> i32 { let u: U = { z: 1 }; return 0; }\n",
           "{ z: 1 }", "unknown member 'z'", "union lit: unknown member");
    err_at("union U { x: u32 }\n"
           "fn main() -> i32 { let u: U = { x: true }; return 0; }\n",
           "true", "expected u32, found bool",
           "union lit: value type mismatch");
    err_at("union U { x: u8 }\n"
           "fn main() -> i32 { let u: U = { x: 300 }; return 0; }\n",
           "300", "literal does not fit u8",
           "union lit: value does not fit");
    err_at("union U { x: u32 }\n"
           "let G: U = { x: 1 / 0 };\n"
           "fn main() -> i32 { return 0; }\n",
           "1 / 0", "division by zero",
           "union lit: global entry const rules");
}

/* ---- size_of (syntax.md v0.4 §8.8: one type operand resolved like every
   type position, a u64 result everywhere, the name reserved; the exact rule
   set is in src/sema.h). The parser's own classes (wrong argument count, an
   operand that cannot start a type, const position, array bounds) do not
   parse and belong to test_parser.c. ---- */

static void test_size_of(void)
{
    /* accept paths: one per valid operand kind (§8.8 result table) */
    ok_src("fn main() -> i32 {\n"
           "    let a: u64 = size_of(bool);\n"
           "    let b: u64 = size_of(u8);\n"
           "    let c: u64 = size_of(i8);\n"
           "    let d: u64 = size_of(u16);\n"
           "    let e: u64 = size_of(i16);\n"
           "    let f: u64 = size_of(u32);\n"
           "    let g: u64 = size_of(i32);\n"
           "    let h: u64 = size_of(u64);\n"
           "    let i: u64 = size_of(i64);\n"
           "    return a as i32;\n"
           "}\n",
           "size_of: every primitive operand");
    ok_src("struct Point { x: u32, y: u32 }\n"
           "union Cell { whole: u64, byte: u8 }\n"
           "fn main() -> i32 {\n"
           "    let a: u64 = size_of(*u8);\n"
           "    let b: u64 = size_of(**u8);\n"
           "    let c: u64 = size_of(*Point);\n"
           "    let d: u64 = size_of(*Cell);\n"
           "    let e: u64 = size_of(*[3]u8);\n"
           "    return a as i32;\n"
           "}\n",
           "size_of: every pointer operand");
    ok_src("struct Point { x: u32, y: u32 }\n"
           "union Cell { whole: u64, byte: u8, halves: [2]u32 }\n"
           "fn main() -> i32 {\n"
           "    let a: u64 = size_of([4]u8);\n"
           "    let b: u64 = size_of([2][3]u8);\n"
           "    let c: u64 = size_of([10]Point);\n"
           "    let d: u64 = size_of([2]Cell);\n"
           "    let e: u64 = size_of([2]*u8);\n"
           "    let f: u64 = size_of([1]bool);\n"
           "    return a as i32;\n"
           "}\n",
           "size_of: every array operand");
    ok_src("struct Point { x: u32, y: u32 }\n"
           "struct S { a: u8, b: u32, c: u16 }\n"
           "struct Inner { v: u64 }\n"
           "struct Outer { tag: u8, in: Inner, rows: [2]Inner, next: *Outer }\n"
           "fn main() -> i32 {\n"
           "    let a: u64 = size_of(Point);\n"
           "    let b: u64 = size_of(S);\n"
           "    let c: u64 = size_of(Outer);\n"
           "    return a as i32;\n"
           "}\n",
           "size_of: struct operands compute the layout row on first use");
    ok_src("union V { a: [3]u8, b: u16 }\n"
           "union Cell { whole: u64, byte: u8, halves: [2]u32 }\n"
           "fn main() -> i32 {\n"
           "    let a: u64 = size_of(V);\n"
           "    let b: u64 = size_of(Cell);\n"
           "    return a as i32;\n"
           "}\n",
           "size_of: union operands compute the layout row on first use");
    ok_src("fn take(x: u64) { return; }\n"
           "fn ret() -> u64 { return size_of(u16); }\n"
           "fn main() -> i32 {\n"
           "    let a: u64 = size_of(u32);\n"
           "    let mut m: u64 = 0;\n"
           "    m = size_of(i32);\n"
           "    take(size_of(u8));\n"
           "    let arr: [2]u64 = [size_of(u8), size_of(u16)];\n"
           "    let i: u64 = arr[size_of(u8) - 1];\n"
           "    let prod: u64 = 4 * size_of(u32);\n"
           "    let cast: u32 = size_of(u64) as u32;\n"
           "    if size_of(u8) == 1 {\n"
           "        return ret() as i32;\n"
           "    }\n"
           "    return 1;\n"
           "}\n",
           "size_of: initializer, assign, argument, return, index, element, "
           "operator, cast, condition");

    /* name errors: an unknown name in type position, at the form's span
       (the size_of token; sema.h, spans) */
    err_at("struct Point { x: u32, y: u32 }\n"
           "fn main() -> i32 { let x: u64 = size_of(Nosuch); return 0; }\n",
           "size_of(Nosuch)", "unknown type 'Nosuch'",
           "size_of name: unknown type");
    err_at("fn main() -> i32 { let n: u8 = 0; let x: u64 = size_of(n); "
           "return 0; }",
           "size_of(n)", "unknown type 'n'",
           "size_of name: a local is not a type");
    err_at("fn f(p: u8) { let x: u64 = size_of(p); return; }\n"
           "fn main() -> i32 { return 0; }",
           "size_of(p)", "unknown type 'p'",
           "size_of name: a parameter is not a type");
    err_at("fn f() { return; }\n"
           "fn main() -> i32 { let x: u64 = size_of(f); return 0; }",
           "size_of(f)", "'f' is not a struct type",
           "size_of name: a fn name");
    err_at("let G: u8 = 0;\n"
           "fn main() -> i32 { let x: u64 = size_of(G); return 0; }",
           "size_of(G)", "'G' is not a struct type",
           "size_of name: a global name");
    err_at("fn main() -> i32 { let x: u64 = size_of(*Foo); return 0; }",
           "size_of(*Foo)", "unknown type 'Foo'",
           "size_of name: unknown pointee");
    err_at("fn main() -> i32 { let x: u64 = size_of([2]Nosuch); return 0; }",
           "size_of([2]Nosuch)", "unknown type 'Nosuch'",
           "size_of name: unknown array element type");

    /* array operand errors: the §4.4 length rules at the form's span */
    err_at("fn main() -> i32 { let x: u64 = size_of([0]u8); return 0; }",
           "size_of([0]u8)", "array length must be at least 1",
           "size_of array: zero length");
    err_at("fn main() -> i32 { "
           "let x: u64 = size_of([18446744073709551616]u8); return 0; }",
           "size_of([18446744073709551616]u8)", "array length exceeds u64",
           "size_of array: overflowing length");

    /* identifier uses outside the form fail the existing lookup (sema.h,
       name class): a form in statement position parses as a call statement,
       a bare read, field selectors, an identifier in a type position */
    err_at("struct Point { x: u32, y: u32 }\n"
           "fn main() -> i32 { size_of(Point); return 0; }",
           "size_of(Point)", "undeclared name 'size_of'",
           "size_of position: statement form");
    err_at("fn main() -> i32 { let x: u64 = size_of; return 0; }",
           "size_of;", "undeclared name 'size_of'",
           "size_of name: bare read");
    err_at("struct S { x: u32 }\n"
           "fn main() -> i32 { let p: S = { x: 1 }; let y: u32 = p.size_of; "
           "return 0; }",
           "p.size_of", "unknown field 'size_of'",
           "size_of name: struct field selector");
    err_at("union U { x: u32 }\n"
           "fn main() -> i32 { let u: U = { x: 1 }; let y: u32 = u.size_of; "
           "return 0; }",
           "u.size_of", "unknown member 'size_of'",
           "size_of name: union member selector");
    err_at("fn main() -> i32 { let x: size_of = 0; return 0; }",
           "let x", "unknown type 'size_of'",
           "size_of name: identifier in a type position");

    /* typing errors: the result is u64 exactly, no fit rule retypes it
       (§8.8: the ordinary "expected X, found Y" at the form's span) */
    err_at("fn main() -> i32 { let m: u32 = size_of(u8); return 0; }",
           "size_of(u8)", "expected u32, found u64",
           "size_of type: non-u64 initializer");
    err_at("fn main() -> i32 { let mut m: u32 = 0; m = size_of(u8); "
           "return 0; }",
           "size_of(u8)", "expected u32, found u64",
           "size_of type: non-u64 assign value");
    err_at("fn g(x: u8) { return; }\n"
           "fn main() -> i32 { g(size_of(u8)); return 0; }",
           "size_of(u8)", "expected u8, found u64",
           "size_of type: non-u64 argument");
    err_at("fn f() -> u8 { return size_of(u8); }\n"
           "fn main() -> i32 { f(); return 0; }",
           "size_of(u8)", "expected u8, found u64",
           "size_of type: non-u64 return value");
    err_at("fn main() -> i32 { let n: u8 = 0; "
           "let b: bool = size_of(u8) == n; return 0; }",
           "size_of(u8) == n",
           "operator '==' requires two operands of the same type",
           "size_of type: non-u64 comparison operand");
    err_at("fn main() -> i32 { if size_of(u8) { return 0; } return 0; }",
           "size_of(u8) {", "condition must be bool",
           "size_of type: u64 condition");
}

int main(void)
{
    test_entry();
    test_duplicates();
    test_undeclared();
    test_assign();
    test_calls();
    test_operators();
    test_casts();
    test_arrays();
    test_structs();
    test_unions();
    test_size_of();
    test_const();
    test_termination();
    test_sticky();
    test_valid_programs();
    return g_fail ? 1 : 0;
}
