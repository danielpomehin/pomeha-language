/* test_parser_union.c — host unit tests for the stage 2 parser: the union
   material of docs/ast.md §7.1 (T26) as implemented by the applied parser
   (T28). Own main(), explicit assertions, no test framework, C11 standard
   headers only, zero dependencies. Covers union declarations with primitive,
   pointer, array and nested members, union type references (TY_NAMED), union
   literals (EX_STRUCT_LIT + FieldInit, stored as written), member suffixes
   in postfix and lvalue position, every union parser error case with its
   exact position and message, the TK_UNION token of src/lexer.h, and the
   sticky first-error stop. The parser itself is not changed by this task. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/parser.h"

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
static const Program *PR;
static const char *SRC;   /* source of the current run, for slice checks */

/* Parse the whole string: 0 = clean run, 1 = first error recorded. */
static int parse(const char *src)
{
    SRC = src;
    parser_init(&P, 0, (const u8 *)src, (u32)strlen(src));
    PR = parser_run(&P);
    return PR ? 0 : 1;
}

static const Decl *decl(int i)
{
    return &PR->decls[i];
}

static const Block *body_of(const Decl *d)
{
    return d->u.fn.body;
}

static const Stmt *stmt(const Block *b, int i)
{
    return &b->stmts[i];
}

/* Parse "fn f() -> u64 { return EXPR; }" and return the return value. */
static const Expr *expr_of(const char *inner)
{
    static char buf[4096];
    sprintf(buf, "fn f() -> u64 { return %s; }", inner);
    if (parse(buf) != 0)
        return NULL;
    return stmt(body_of(decl(0)), 0)->u.ret.value;
}

/* Parse "fn f() { STMT }" and return the statement. */
static const Stmt *stmt_of(const char *inner)
{
    static char buf[4096];
    sprintf(buf, "fn f() { %s }", inner);
    if (parse(buf) != 0)
        return NULL;
    return stmt(body_of(decl(0)), 0);
}

/* Parse "fn f(p: TYPE) {}" and return the parameter type. */
static const Type *type_of(const char *ty)
{
    static char buf[4096];
    sprintf(buf, "fn f(p: %s) {}", ty);
    if (parse(buf) != 0)
        return NULL;
    return decl(0)->u.fn.params[0].ty;
}

/* ---- expression / type inspection helpers ---- */

static int e_int(const Expr *e, u64 v, int of)
{
    return e && e->kind == EX_INT_LIT && e->u.int_val == v && e->int_of == (u8)of;
}

static int e_bool(const Expr *e, int v)
{
    return e && e->kind == EX_BOOL_LIT && e->u.bool_val == (u8)v;
}

static int e_ident(const Expr *e, const char *s)
{
    return e && e->kind == EX_IDENT && e->u.name.len == strlen(s) &&
           memcmp(SRC + e->u.name.off, s, strlen(s)) == 0;
}

static int e_un(const Expr *e, int op)
{
    return e && e->kind == EX_UNARY && e->op == (u8)op;
}

static int e_index(const Expr *e)
{
    return e && e->kind == EX_INDEX;
}

static int e_arr(const Expr *e, u32 n)
{
    return e && e->kind == EX_ARRAY_LIT && e->u.arr.nelems == n;
}

static int e_struct(const Expr *e, u32 n)
{
    return e && e->kind == EX_STRUCT_LIT && e->u.slit.ninits == n;
}

static int e_field(const Expr *e)
{
    return e && e->kind == EX_FIELD;
}

static int fld_named(const Expr *e, const char *s)
{
    return e_field(e) && e->u.fld.name.len == strlen(s) &&
           memcmp(SRC + e->u.fld.name.off, s, strlen(s)) == 0;
}

static int esp(const Expr *e, u32 line, u32 col)
{
    return e && e->span.file == 0 && e->span.line == line && e->span.col == col;
}

static int ty_prim(const Type *t, int prim)
{
    return t && t->kind == TY_PRIM && t->prim == (u8)prim;
}

static int ty_ptr(const Type *t)
{
    return t && t->kind == TY_PTR;
}

static int ty_arr(const Type *t, u64 len, int of)
{
    return t && t->kind == TY_ARRAY && t->u.arr.len == len && t->int_of == (u8)of;
}

static int ty_named(const Type *t)
{
    return t && t->kind == TY_NAMED;
}

/* Compare a source slice with a string. */
static int sl_eq(Slice s, const char *t)
{
    return s.len == strlen(t) && memcmp(SRC + s.off, t, s.len) == 0;
}

/* Locate needle in src (NULL needle = the end-of-file position) and report
   its 1-based line and byte column, the way the lexer tracks positions. */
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

static u32 sl(const char *src, const char *needle)
{
    u32 l, c;
    pos_of(src, needle, &l, &c);
    return l;
}

static u32 sc(const char *src, const char *needle)
{
    u32 l, c;
    pos_of(src, needle, &l, &c);
    return c;
}

static void err_at(const char *src, const char *needle, const char *msg,
                   const char *name)
{
    char buf[256];
    u32 line, col;
    if (parse(src) != 1) {
        sprintf(buf, "%s (error reported)", name);
        check(0, buf);
        return;
    }
    pos_of(src, needle, &line, &col);
    sprintf(buf, "%s (position)", name);
    check(P.err == 1 && P.err_line == line && P.err_col == col, buf);
    sprintf(buf, "%s (message)", name);
    check(P.err_msg != NULL && strcmp(P.err_msg, msg) == 0, buf);
}

/* ---- the union keyword: TK_UNION per src/lexer.h ---- */

static void test_union_tokens(void)
{
    static const char *US = "union U { a: u8 }";
    static const char *SS = "struct S { a: u8 }";
    Lexer lx;
    Token tk;

    lexer_init(&lx, 0, (const u8 *)US, (u32)strlen(US));
    ck(lexer_next(&lx, &tk) == 0 && tk.kind == TK_UNION,
       "tokens: 'union' is TK_UNION");
    ck(lexer_next(&lx, &tk) == 0 && tk.kind == TK_IDENT &&
       tk.v.name.len == 1 && US[tk.v.name.off] == 'U',
       "tokens: the union name is an identifier");

    lexer_init(&lx, 0, (const u8 *)SS, (u32)strlen(SS));
    ck(lexer_next(&lx, &tk) == 0 && tk.kind == TK_STRUCT,
       "tokens: 'struct' stays TK_STRUCT");
}

/* ---- union declarations (docs/ast.md §7.1: DE_STRUCT with is_union) ---- */

static void test_union_decls(void)
{
    const Decl *d;

    ck(parse("union Cell { v: u8, p: *u8 }") == 0 && PR->ndecls == 1,
       "union decl: one item");
    d = decl(0);
    ck(d->kind == DE_STRUCT && d->mut == 0 && d->is_union == 1,
       "union decl: DE_STRUCT kind with is_union set");
    ck(sl_eq(d->u.strct.name, "Cell"), "union decl: name slice");
    ck(d->u.strct.nfields == 2 &&
       sl_eq(d->u.strct.fields[0].name, "v") &&
       ty_prim(d->u.strct.fields[0].ty, PR_U8) &&
       sl_eq(d->u.strct.fields[1].name, "p") &&
       ty_ptr(d->u.strct.fields[1].ty) &&
       ty_prim(d->u.strct.fields[1].ty->u.inner, PR_U8),
       "union decl: member names and types in order");
    ck(d->span.line == 1 && d->span.col == 1,
       "union decl: span is the union token");

    ck(parse("union One { a: bool }") == 0 &&
       decl(0)->u.strct.nfields == 1 &&
       ty_prim(decl(0)->u.strct.fields[0].ty, PR_BOOL),
       "union decl: single bool member");

    ck(parse("union Cell {\n    v: u8,\n    p: *u8\n}") == 0 &&
       decl(0)->u.strct.nfields == 2,
       "union decl: members across lines");

    /* struct and union share DE_STRUCT; the flag records the keyword */
    ck(parse("struct S { a: u8 }\nunion U { b: u8 }") == 0 && PR->ndecls == 2 &&
       decl(0)->kind == DE_STRUCT && decl(0)->is_union == 0 &&
       decl(1)->kind == DE_STRUCT && decl(1)->is_union == 1,
       "union decl: is_union separates the struct and union readings");
    ck(decl(1)->span.line == sl(SRC, "union U") &&
       decl(1)->span.col == sc(SRC, "union U"),
       "union decl: second item spans its union token");

    ck(parse("fn f() {} union U { a: u8 } let G: u8 = 0;") == 0 &&
       PR->ndecls == 3 && decl(0)->kind == DE_FN && decl(0)->is_union == 0 &&
       decl(1)->kind == DE_STRUCT && decl(1)->is_union == 1 &&
       decl(2)->kind == DE_LET && decl(2)->is_union == 0,
       "union decl: mixed items keep source order, flag only on DE_STRUCT");

    ck(parse("union A { x: u8 }\nunion B { y: *A }") == 0 && PR->ndecls == 2 &&
       decl(0)->is_union == 1 && decl(1)->is_union == 1 &&
       sl_eq(decl(0)->u.strct.name, "A") && sl_eq(decl(1)->u.strct.name, "B"),
       "union decl: two unions in source order");
}

/* ---- union member types: primitive, pointer, array, nested (§7.1) ---- */

static void test_union_members(void)
{
    const Decl *d;

    ck(parse("struct Pair { lo: u8, hi: u8 }\n"
             "union Cell { raw: u8, ptr: *Pair, self: *Cell, "
             "bytes: [3]u8, pair: Pair }") == 0 && PR->ndecls == 2,
       "union members: all type shapes parse");
    d = decl(1);
    ck(d->is_union == 1 && d->u.strct.nfields == 5,
       "union members: five members in order");
    ck(ty_prim(d->u.strct.fields[0].ty, PR_U8),
       "union members: primitive member");
    ck(ty_ptr(d->u.strct.fields[1].ty) &&
       ty_named(d->u.strct.fields[1].ty->u.inner),
       "union members: pointer to struct member");
    ck(ty_ptr(d->u.strct.fields[2].ty) &&
       ty_named(d->u.strct.fields[2].ty->u.inner),
       "union members: pointer to the union itself");
    ck(ty_arr(d->u.strct.fields[3].ty, 3, 0) &&
       ty_prim(d->u.strct.fields[3].ty->u.arr.elem, PR_U8),
       "union members: array member");
    ck(ty_named(d->u.strct.fields[4].ty),
       "union members: nested struct member");

    ck(parse("union A { x: u8 }\nunion B { a: A, arr: [4]A }") == 0 &&
       PR->ndecls == 2 && ty_named(decl(1)->u.strct.fields[0].ty) &&
       ty_arr(decl(1)->u.strct.fields[1].ty, 4, 0) &&
       ty_named(decl(1)->u.strct.fields[1].ty->u.arr.elem),
       "union members: nested union member and array of union members");

    ck(parse("union U { p: *U }") == 0 && decl(0)->u.strct.nfields == 1 &&
       ty_ptr(decl(0)->u.strct.fields[0].ty),
       "union members: self-reference through a pointer parses");
}

/* ---- union type references: TY_NAMED wherever a type is written (§7.1) ---- */

static void test_union_type_refs(void)
{
    ck(parse("fn f(c: Cell) {}") == 0 &&
       ty_named(decl(0)->u.fn.params[0].ty) &&
       sl_eq(decl(0)->u.fn.params[0].ty->u.name, "Cell"),
       "union type: parameter position");

    ck(ty_ptr(type_of("*Cell")) && ty_named(type_of("*Cell")->u.inner),
       "union type: pointer to a union");
    ck(ty_arr(type_of("[4]Cell"), 4, 0) &&
       ty_named(type_of("[4]Cell")->u.arr.elem),
       "union type: array of unions");

    ck(parse("let c: Cell = { v: 1 };") == 0 &&
       ty_named(decl(0)->u.let.ty) && e_struct(decl(0)->u.let.init, 1),
       "union type: global binding position");

    ck(parse("struct S { c: Cell, cs: [2]Cell }") == 0 &&
       ty_named(decl(0)->u.strct.fields[0].ty) &&
       ty_arr(decl(0)->u.strct.fields[1].ty, 2, 0) &&
       ty_named(decl(0)->u.strct.fields[1].ty->u.arr.elem),
       "union type: struct field positions");

    ck(parse("union Outer { in: Cell }") == 0 &&
       ty_named(decl(0)->u.strct.fields[0].ty),
       "union type: union member position");

    /* the node records the written identifier only; which declaration it
       binds to is a checker fact (docs/ast.md §7.1) */
    ck(parse("fn f(x: NoSuch) {}") == 0 &&
       sl_eq(decl(0)->u.fn.params[0].ty->u.name, "NoSuch"),
       "union type: unresolved name parses the same way");
}

/* ---- union literals: EX_STRUCT_LIT + FieldInit, stored as written (§7.1) ---- */

static void test_union_literals(void)
{
    const Stmt *s;

    {
        static char buf[256];
        sprintf(buf, "fn f() { let c: Cell = { v: 1 }; }");
        ck(parse(buf) == 0, "union lit: initializer parses");
        s = stmt(body_of(decl(0)), 0);
        ck(s->kind == ST_LET && e_struct(s->u.let.init, 1),
           "union lit: EX_STRUCT_LIT with one entry");
        ck(sl_eq(s->u.let.init->u.slit.inits[0].name, "v") &&
           e_int(s->u.let.init->u.slit.inits[0].val, 1, 0),
           "union lit: member selector and value");
        ck(s->u.let.init->span.line == sl(SRC, "{ v: 1 }") &&
           s->u.let.init->span.col == sc(SRC, "{ v: 1 }"),
           "union lit: span is the '{' token");
    }

    /* the counts are checker rules: 0 and above 1 parse and are stored */
    ck(parse("fn f() { let c: Cell = { }; }") == 0 &&
       stmt(body_of(decl(0)), 0)->u.let.init->u.slit.ninits == 0 &&
       stmt(body_of(decl(0)), 0)->u.let.init->u.slit.inits == NULL,
       "union lit: empty form parses with 0 entries (checker rejects)");
    ck(parse("fn f() { let c: Cell = { a: 1, b: 2 }; }") == 0 &&
       stmt(body_of(decl(0)), 0)->u.let.init->u.slit.ninits == 2,
       "union lit: two entries parse (checker rejects)");

    ck(parse("let C: Cell = { v: 1 };") == 0 &&
       e_struct(decl(0)->u.let.init, 1),
       "union lit: global constant initializer parses");
    ck(parse("let A: [2]Cell = [{ v: 1 }, { v: 2 }];") == 0 &&
       e_arr(decl(0)->u.let.init, 2) &&
       e_struct(&decl(0)->u.let.init->u.arr.elems[1], 1),
       "union lit: array of unions as a constant initializer");
    ck(parse("let G: S = { c: { v: 1 } };") == 0 &&
       e_struct(decl(0)->u.let.init, 1) &&
       e_struct(decl(0)->u.let.init->u.slit.inits[0].val, 1),
       "union lit: nested constant initializer parses");

    ck(parse("fn f() { let c: Cell = { b: true }; }") == 0 &&
       e_bool(stmt(body_of(decl(0)), 0)->u.let.init->u.slit.inits[0].val, 1),
       "union lit: bool member value");

    ck(parse("fn f() { let a: [2]Cell = [{ v: 1 }, { v: 2 }]; }") == 0 &&
       e_arr(stmt(body_of(decl(0)), 0)->u.let.init, 2) &&
       e_struct(&stmt(body_of(decl(0)), 0)->u.let.init->u.arr.elems[1], 1),
       "union lit: array literal of union literals");

    ck(parse("fn f() { let s: S = { c: { v: 1 } }; }") == 0 &&
       e_struct(stmt(body_of(decl(0)), 0)->u.let.init, 1) &&
       e_struct(stmt(body_of(decl(0)), 0)->u.let.init->u.slit.inits[0].val, 1),
       "union lit: nested inside a struct literal");

    ck(parse("fn f() { let u: U = { s: { x: 1 } }; }") == 0 &&
       e_struct(stmt(body_of(decl(0)), 0)->u.let.init, 1),
       "union lit: struct-typed member value parses");

    /* entry names are stored as written: an unknown member name is a
       checker error, the grammar accepts it (docs/ast.md §7.1) */
    ck(parse("fn f() { let c: Cell = { zz: 1 }; }") == 0 &&
       sl_eq(stmt(body_of(decl(0)), 0)->u.let.init->u.slit.inits[0].name, "zz"),
       "union lit: unknown member name parses (checker rejects)");
}

/* ---- member suffix in postfix position: EX_FIELD chains (§7.1, §5) ---- */

static void test_union_field_read(void)
{
    const Expr *e;

    e = expr_of("c.v");
    ck(fld_named(e, "v") && e_ident(e->u.fld.base, "c"),
       "union read: c.v with an identifier base");
    ck(esp(e, 1, 24), "union read: span is the base's span");

    e = expr_of("(*p).v");
    ck(fld_named(e, "v") && e_un(e->u.fld.base, U_DEREF) &&
       e_ident(e->u.fld.base->u.un.operand, "p"),
       "union read: (*p).v keeps the explicit dereference");

    e = expr_of("n.u.num");
    ck(fld_named(e, "num") && fld_named(e->u.fld.base, "u") &&
       e_ident(e->u.fld.base->u.fld.base, "n"),
       "union read: field, member, member chain");

    e = expr_of("c.halves[i]");
    ck(e_index(e) && fld_named(e->u.idx.base, "halves") &&
       e_ident(e->u.idx.index, "i"),
       "union read: index over a member");

    e = expr_of("u.s.f");
    ck(fld_named(e, "f") && fld_named(e->u.fld.base, "s") &&
       e_ident(e->u.fld.base->u.fld.base, "u"),
       "union read: member, field, member chain");

    e = expr_of("s.c.v");
    ck(fld_named(e, "v") && fld_named(e->u.fld.base, "c") &&
       e_ident(e->u.fld.base->u.fld.base, "s"),
       "union read: struct field to union member chain");

    e = expr_of("u.bytes[i]");
    ck(e_index(e) && fld_named(e->u.idx.base, "bytes"),
       "union read: index over an array member");

    /* checker rejections the grammar accepts (docs/ast.md §7.1) */
    ck(fld_named(expr_of("c.zz"), "zz"),
       "union read: unknown member name parses (checker rejects)");
    ck(fld_named(expr_of("p.v"), "v"),
       "union read: '.member' on a pointer without deref parses");
}

/* ---- member suffix in lvalue position: ST_ASSIGN targets (§7.1, §6) ---- */

static void test_union_field_write(void)
{
    const Expr *t;

    t = stmt_of("c.v = 1;")->u.assign.target;
    ck(fld_named(t, "v") && e_ident(t->u.fld.base, "c"),
       "union lvalue: c.v");

    t = stmt_of("(*p).v = 1;")->u.assign.target;
    ck(fld_named(t, "v") && e_un(t->u.fld.base, U_DEREF),
       "union lvalue: (*p).v");

    t = stmt_of("n.u.num = 1;")->u.assign.target;
    ck(fld_named(t, "num") && fld_named(t->u.fld.base, "u"),
       "union lvalue: n.u.num");

    t = stmt_of("c.halves[i] = 1;")->u.assign.target;
    ck(e_index(t) && fld_named(t->u.idx.base, "halves"),
       "union lvalue: c.halves[i]");

    t = stmt_of("u.s.f = 1;")->u.assign.target;
    ck(fld_named(t, "f") && fld_named(t->u.fld.base, "s"),
       "union lvalue: u.s.f");

    t = stmt_of("*c.ptr = 1;")->u.assign.target;
    ck(e_un(t, U_DEREF) && fld_named(t->u.un.operand, "ptr"),
       "union lvalue: *c.ptr derefs the member");
}

/* ---- errors: every union parser case, exact position and message ---- */

static void test_union_errors(void)
{
    /* declaration shapes: the parser rejects them exactly as for structs
       (docs/ast.md §7.1) */
    err_at("union", NULL,
           "expected identifier after 'union', found end of file",
           "union error: bare union");
    err_at("union Cell", NULL,
           "expected '{', found end of file",
           "union error: missing body");
    err_at("union Cell { }", "}",
           "expected field name, found '}'",
           "union error: empty member list");
    err_at("union Cell { v }", "}",
           "expected ':', found '}'",
           "union error: member without a type");
    err_at("union Cell { v: }", "}",
           "expected type, found '}'",
           "union error: member without a type name");
    err_at("union Cell { v: u8, }", "}",
           "expected field name, found '}'",
           "union error: trailing comma");
    err_at("union Cell { v: u8 w: u16 }", "w",
           "expected '}', found identifier",
           "union error: missing comma between members");
    err_at("union Cell { v: u8", NULL,
           "expected '}', found end of file",
           "union error: unclosed body");
    err_at("union Cell { v: 5 }", "5",
           "expected type, found integer literal",
           "union error: literal is not a member type");
    err_at("union Cell { union: u8 }", "union:",
           "expected field name, found 'union'",
           "union error: reserved word is not a member name");
    err_at("union if { v: u8 }", "if",
           "expected identifier after 'union', found 'if'",
           "union error: reserved word is not a name");

    /* placement: unions are top level only, and the keyword is not a type */
    err_at("fn f() { union Cell { v: u8 } }", "union Cell {",
           "expected statement, found 'union'",
           "union error: declaration inside a function");
    err_at("fn f(p: union) {}", "union",
           "expected type, found 'union'",
           "union error: keyword is not a type name");
    err_at("union U { a: u8 } x", "x",
           "expected 'fn', 'let', 'struct' or 'union', found identifier",
           "union error: stray token after a union");

    /* literals and access: the shared rules, on union-typed positions */
    err_at("fn f() { let c: Cell = { v: 1, }; }", "};",
           "expected field name, found '}'",
           "union lit error: trailing comma");
    err_at("fn f() { let c: Cell = { v: }; }", "}",
           "expected expression, found '}'",
           "union lit error: entry without a value");
    err_at("fn f() { let c: Cell = { v: 1 } return; }", "return",
           "expected ';', found 'return'",
           "union lit error: literal without semicolon");
    err_at("fn f() { let c: Cell = { v: 1;", ";",
           "expected '}', found ';'",
           "union lit error: unclosed literal");
    err_at("fn f() { return c.; }", ";",
           "expected field name, found ';'",
           "union read error: selector missing");
    err_at("fn f() { c. = 1; }", "= 1;",
           "expected field name, found '='",
           "union lvalue error: selector missing");
    err_at("fn f() { c.v. = 1; }", "= 1;",
           "expected field name, found '='",
           "union lvalue error: chained selector missing");

    /* global union initializers sit in the const subset: one entry whose
       value is a constant initializer (docs/ast.md §8, §7.1) */
    err_at("let C: Cell = { v: B };", "B",
           "identifier in constant initializer",
           "union const reject: identifier");
    err_at("let C: Cell = { v: f() };", "f(",
           "call in constant initializer",
           "union const reject: call");
    err_at("let C: Cell = { v: *P };", "*",
           "operator '*' in constant initializer",
           "union const reject: deref");
    err_at("let C: Cell = { v: c.m };", "c.",
           "field access in constant initializer",
           "union const reject: field access");
    err_at("let C: Cell = { v: 1 < 2 };", "1 <",
           "operator '<' in constant initializer",
           "union const reject: less");
}

/* ---- sticky first-error stop ---- */

static void test_sticky(void)
{
    const char *m;
    u32 l, c;
    const char *src = "union Cell { v: u8, }";

    ck(parse(src) == 1, "sticky: a union error stops the run");
    l = P.err_line; c = P.err_col; m = P.err_msg;
    ck(l == 1 && c == sc(src, "}") &&
       strcmp(m, "expected field name, found '}'") == 0,
       "sticky: first error recorded");
    ck(parser_run(&P) == NULL, "sticky: later parser_run returns NULL");
    ck(P.err == 1 && P.err_line == l && P.err_col == c && P.err_msg == m,
       "sticky: error fields unchanged after later calls");
    ck(parser_run(&P) == NULL && P.err_msg == m,
       "sticky: third call still returns NULL, message stable");

    ck(parse("union Cell { v: u8 }") == 0 && decl(0)->is_union == 1,
       "sticky: a fresh run parses again");
}

int main(void)
{
    test_union_tokens();
    test_union_decls();
    test_union_members();
    test_union_type_refs();
    test_union_literals();
    test_union_field_read();
    test_union_field_write();
    test_union_errors();
    test_sticky();
    return g_fail ? 1 : 0;
}
