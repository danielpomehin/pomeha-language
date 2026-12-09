/* test_sema_sizeof.c — host unit tests for the size_of rules of
   docs/syntax.md §8.8 (addition A3, the rule set pinned in sema.h):
   accepted forms over primitives, pointers, arrays, structs and unions,
   and the exact spans and messages of every rejection (own main, no test
   framework). */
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



static Parser P;


static Sema SM;


static const Program *PR;


static const char *SRC;

   /* source of the current run, for slice checks */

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
    test_size_of();
    return g_fail ? 1 : 0;
}
