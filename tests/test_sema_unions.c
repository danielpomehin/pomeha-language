/* test_sema_unions.c — host unit tests for the union rules of
   docs/syntax.md §4.7 (addition A2, the exact rule set pinned in sema.h):
   literals naming one member, member access, pointer discipline and the
   exact spans and messages of every rejection (own main, no test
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

int main(void)
{
    test_unions();
    return g_fail ? 1 : 0;
}
