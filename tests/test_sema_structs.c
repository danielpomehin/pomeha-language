/* test_sema_structs.c — host unit tests for the struct rules of
   docs/syntax.md §4.6 (addition A1): layout facts, storage-only
   composites, full explicit initializers, field access and the exact
   spans and messages of every rejection (own main, no test framework). */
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

int main(void)
{
    test_structs();
    return g_fail ? 1 : 0;
}
