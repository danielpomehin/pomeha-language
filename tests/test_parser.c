/* test_parser.c — host unit tests for the stage 2 parser (docs/testing.md
   layer 1). Own main(), explicit assertions, no test framework, C11
   standard headers only, zero dependencies. Covers every construct of
   docs/syntax.md v0.4 (v0.1 core, struct, union, size_of), the §8.1 precedence ladder, AST shape per
   docs/ast.md, node spans, arena use, error positions and messages, and
   the sticky first-error stop. */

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

static int e_bin(const Expr *e, int op)
{
    return e && e->kind == EX_BINARY && e->op == (u8)op;
}

static int e_cast(const Expr *e)
{
    return e && e->kind == EX_CAST;
}

static int e_call(const Expr *e, u32 n)
{
    return e && e->kind == EX_CALL && e->u.call.nargs == n;
}

static int e_index(const Expr *e)
{
    return e && e->kind == EX_INDEX;
}

static int e_arr(const Expr *e, u32 n)
{
    return e && e->kind == EX_ARRAY_LIT && e->u.arr.nelems == n;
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

static int ssp(const Stmt *s, u32 line, u32 col)
{
    return s && s->span.file == 0 && s->span.line == line && s->span.col == col;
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

/* ---- declarations ---- */

static void test_decls(void)
{
    ck(parse("") == 0 && PR->ndecls == 0 && PR->decls == NULL,
       "decls: empty file, empty flat list");
    ck(parse("// only a comment\n") == 0 && PR->ndecls == 0,
       "decls: comment-only file");
    ck(parse("   \n\t\r  ") == 0 && PR->ndecls == 0,
       "decls: whitespace-only file");

    ck(parse("fn f() { }") == 0 && PR->ndecls == 1, "decls: one void fn");
    ck(decl(0)->kind == DE_FN && decl(0)->mut == 0, "decls: DE_FN kind, mut 0");
    ck(decl(0)->u.fn.name.len == 1 && SRC[decl(0)->u.fn.name.off] == 'f',
       "decls: fn name slice");
    ck(decl(0)->u.fn.ret == NULL && decl(0)->u.fn.nparams == 0,
       "decls: void fn has no ret and no params");
    ck(decl(0)->u.fn.body != NULL && decl(0)->u.fn.body->nstmts == 0,
       "decls: empty body block");
    ck(decl(0)->span.line == 1 && decl(0)->span.col == 1,
       "decls: fn span is the fn token");

    ck(parse("fn add(a: u64, b: u64) -> u64 { return a; }") == 0,
       "decls: fn with params and return type");
    ck(decl(0)->u.fn.nparams == 2, "decls: two params");
    ck(decl(0)->u.fn.params[0].name.len == 1 && ty_prim(decl(0)->u.fn.params[0].ty, PR_U64),
       "decls: param a: u64");
    ck(decl(0)->u.fn.params[1].name.len == 1 && ty_prim(decl(0)->u.fn.params[1].ty, PR_U64),
       "decls: param b: u64");
    ck(ty_prim(decl(0)->u.fn.ret, PR_U64), "decls: ret u64");
    ck(body_of(decl(0))->nstmts == 1 && stmt(body_of(decl(0)), 0)->kind == ST_RETURN,
       "decls: body has the return");

    ck(parse("let X: u64 = 1;\nlet mut Y: u64 = 2;\n") == 0 && PR->ndecls == 2,
       "decls: two global lets in source order");
    ck(decl(0)->kind == DE_LET && decl(0)->mut == 0, "decls: global let immutable");
    ck(decl(1)->kind == DE_LET && decl(1)->mut == 1, "decls: let mut global");
    ck(ty_prim(decl(0)->u.let.ty, PR_U64) && e_int(decl(0)->u.let.init, 1, 0),
       "decls: global let payload");
    ck(decl(0)->span.line == 1 && decl(0)->span.col == 1 &&
       decl(1)->span.line == 2 && decl(1)->span.col == 1,
       "decls: global spans are the let tokens");

    ck(parse("fn f() {} let G: u8 = 0; fn g() {}") == 0 && PR->ndecls == 3 &&
       decl(0)->kind == DE_FN && decl(1)->kind == DE_LET && decl(2)->kind == DE_FN,
       "decls: mixed items keep source order");

    ck(parse("fn if() {}") == 1, "decls: reserved word is not a name");
}

/* ---- types ---- */

static void test_types(void)
{
    static const int prims[9] = { PR_BOOL, PR_I8, PR_I16, PR_I32, PR_I64,
        PR_U8, PR_U16, PR_U32, PR_U64 };
    static const char *names[9] = { "bool", "i8", "i16", "i32", "i64",
        "u8", "u16", "u32", "u64" };
    char src[256];
    char inner[32];
    int i, ok = 1;

    for (i = 0; i < 9; i++) {
        sprintf(src, "fn f(p%d: %s) {}", i, names[i]);
        sprintf(inner, "types: %s parsed", names[i]);
        if (parse(src) != 0 || !ty_prim(decl(0)->u.fn.params[0].ty, prims[i]))
            ok = 0;
    }
    ck(ok, "types: all nine primitive type names");

    ck(ty_ptr(type_of("*u8")) && ty_prim(type_of("*u8")->u.inner, PR_U8),
       "types: *u8");
    ck(ty_ptr(type_of("**u8")) && ty_ptr(type_of("**u8")->u.inner) &&
       ty_prim(type_of("**u8")->u.inner->u.inner, PR_U8),
       "types: **u8 nests two TY_PTR");
    ck(ty_arr(type_of("[4]u8"), 4, 0) && ty_prim(type_of("[4]u8")->u.arr.elem, PR_U8),
       "types: [4]u8");
    ck(ty_arr(type_of("[2][3]u8"), 2, 0) &&
       ty_arr(type_of("[2][3]u8")->u.arr.elem, 3, 0) &&
       ty_prim(type_of("[2][3]u8")->u.arr.elem->u.arr.elem, PR_U8),
       "types: [2][3]u8 composes");
    ck(ty_ptr(type_of("*[4]u8")) && ty_arr(type_of("*[4]u8")->u.inner, 4, 0),
       "types: *[4]u8 is a pointer to array");
    ck(ty_arr(type_of("[4]*u8"), 4, 0) && ty_ptr(type_of("[4]*u8")->u.arr.elem),
       "types: [4]*u8 is an array of pointers");
    ck(ty_arr(type_of("[0]u8"), 0, 0),
       "types: [0]u8 parses (N >= 1 is a checker rule)");
    ck(ty_arr(type_of("[18446744073709551615]u8"), 18446744073709551615ULL, 0),
       "types: u64-maximum array length");
    ck(ty_arr(type_of("[18446744073709551616]u8"), 0, 1),
       "types: overflowing length keeps int_of and wraps");

    ck(parse("let P: *bool = 0 as *bool;") == 0 && ty_ptr(decl(0)->u.let.ty) &&
       ty_prim(decl(0)->u.let.ty->u.inner, PR_BOOL),
       "types: pointer to bool in a global");

    /* named (struct) types parse wherever a type is written (§4.6);
       resolution is a checker rule (test_sema.c) */
    ck(parse("fn f(p: Point) {}") == 0 && decl(0)->u.fn.params[0].ty->kind == TY_NAMED &&
       decl(0)->u.fn.params[0].ty->u.name.len == 5 &&
       memcmp(SRC + decl(0)->u.fn.params[0].ty->u.name.off, "Point", 5) == 0,
       "types: named type keeps its slice");
    ck(ty_ptr(type_of("*Point")) && type_of("*Point")->u.inner->kind == TY_NAMED,
       "types: *Point is a pointer to a named type");
    ck(ty_arr(type_of("[4]Point"), 4, 0) &&
       type_of("[4]Point")->u.arr.elem->kind == TY_NAMED,
       "types: [4]Point is an array of a named type");
    ck(parse("struct S { p: *S, pair: [2]u8 }") == 0 && PR->ndecls == 1 &&
       decl(0)->kind == DE_STRUCT && decl(0)->u.strct.nfields == 2 &&
       decl(0)->u.strct.fields[0].ty->kind == TY_PTR &&
       decl(0)->u.strct.fields[0].ty->u.inner->kind == TY_NAMED &&
       decl(0)->u.strct.fields[1].ty->kind == TY_ARRAY,
       "types: struct fields take pointer, array and named types");
}

/* ---- struct declarations and literals (docs/syntax.md v0.2 §4.6, §12.2) ---- */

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

static void test_structs(void)
{
    const Decl *d;
    const Stmt *s;
    const Expr *e;

    /* struct declarations */
    ck(parse("struct Point { x: u32, y: u32 }") == 0 && PR->ndecls == 1,
       "struct decl: one item");
    d = decl(0);
    ck(d->kind == DE_STRUCT && d->mut == 0 && d->u.strct.nfields == 2,
       "struct decl: DE_STRUCT kind, two fields");
    ck(d->u.strct.name.len == 5 && memcmp(SRC + d->u.strct.name.off, "Point", 5) == 0,
       "struct decl: name slice");
    ck(d->u.strct.fields[0].name.len == 1 &&
       d->u.strct.fields[0].ty->kind == TY_PRIM &&
       d->u.strct.fields[0].ty->prim == PR_U32 &&
       d->u.strct.fields[1].name.len == 1 &&
       d->u.strct.fields[1].ty->prim == PR_U32,
       "struct decl: field names and types in order");
    ck(d->span.line == 1 && d->span.col == 1,
       "struct decl: span is the struct token");

    ck(parse("struct One { a: u8 }") == 0 && decl(0)->u.strct.nfields == 1,
       "struct decl: single field");
    ck(parse("fn f() {} struct S { a: u8 } let G: u8 = 0;") == 0 &&
       PR->ndecls == 3 && decl(0)->kind == DE_FN && decl(1)->kind == DE_STRUCT &&
       decl(2)->kind == DE_LET,
       "struct decl: mixed items keep source order");
    ck(parse("struct S { a: u8 }\nstruct T { b: S }") == 0 && PR->ndecls == 2 &&
       decl(1)->u.strct.fields[0].ty->kind == TY_NAMED,
       "struct decl: a field may name another struct");
    ck(parse("struct S { p: *S }") == 0 && PR->ndecls == 1,
       "struct decl: self-reference through a pointer parses");

    /* struct literals */
    e = NULL;
    {
        static char buf[256];
        sprintf(buf, "fn f() { let p: Point = { x: 1, y: 2 }; }");
        ck(parse(buf) == 0, "struct lit: initializer parses");
        s = stmt(body_of(decl(0)), 0);
        ck(s->kind == ST_LET && e_struct(s->u.let.init, 2),
           "struct lit: EX_STRUCT_LIT with two entries");
        ck(s->u.let.init->u.slit.inits[0].name.len == 1 &&
           memcmp(SRC + s->u.let.init->u.slit.inits[0].name.off, "x", 1) == 0 &&
           e_int(s->u.let.init->u.slit.inits[0].val, 1, 0) &&
           s->u.let.init->u.slit.inits[1].name.len == 1 &&
           memcmp(SRC + s->u.let.init->u.slit.inits[1].name.off, "y", 1) == 0 &&
           e_int(s->u.let.init->u.slit.inits[1].val, 2, 0),
           "struct lit: entry selectors and values");
        ck(s->u.let.init->span.col == 25,
           "struct lit: span is the '{' token");
    }
    ck(parse("fn f() { let p: Point = { x: { y: { z: 1 } } }; }") == 0 &&
       e_struct(stmt(body_of(decl(0)), 0)->u.let.init, 1),
       "struct lit: nested struct literals parse");
    ck(parse("fn f() { let a: [2]Point = [{ x: 1, y: 2 }, { x: 3, y: 4 }]; }") == 0 &&
       e_arr(stmt(body_of(decl(0)), 0)->u.let.init, 2),
       "struct lit: array literal of struct literals");
    ck(parse("fn f() { let p: Point = { }; }") == 0 &&
       stmt(body_of(decl(0)), 0)->u.let.init->u.slit.ninits == 0 &&
       stmt(body_of(decl(0)), 0)->u.let.init->u.slit.inits == NULL,
       "struct lit: empty literal parses, 0 entries (checker rejects)");
    ck(parse("let P: Point = { x: 1, y: 2 };") == 0 &&
       e_struct(decl(0)->u.let.init, 2),
       "struct lit: global constant initializer parses");

    /* field access */
    e = expr_of("p.x");
    ck(fld_named(e, "x") && e_ident(e->u.fld.base, "p"),
       "field: x.f with an identifier base");
    e = expr_of("a.b.c.d");
    ck(fld_named(e, "d") && fld_named(e->u.fld.base, "c") &&
       fld_named(e->u.fld.base->u.fld.base, "b") &&
       e_ident(e->u.fld.base->u.fld.base->u.fld.base, "a"),
       "field: chains nest left-associative");
    e = expr_of("(*p).x");
    ck(fld_named(e, "x") && e_un(e->u.fld.base, U_DEREF) &&
       e_ident(e->u.fld.base->u.un.operand, "p"),
       "field: (*p).x keeps the explicit dereference");
    e = expr_of("a[i].x");
    ck(fld_named(e, "x") && e_index(e->u.fld.base) &&
       e_ident(e->u.fld.base->u.idx.base, "a"),
       "field: index then field");
    e = expr_of("s.rows[i].v");
    ck(fld_named(e, "v") && e_index(e->u.fld.base) &&
       fld_named(e->u.fld.base->u.idx.base, "rows"),
       "field: field, index, field interleave");
    e = expr_of("p.x.y[i]");
    ck(e_index(e) && fld_named(e->u.idx.base, "y"),
       "field: index over a field chain");
    ck(esp(expr_of("p.x"), 1, 24), "field: span is the base's span");

    /* field access as assignment target */
    e = stmt_of("p.x = 1;")->u.assign.target;
    ck(fld_named(e, "x") && e_ident(e->u.fld.base, "p"), "lvalue: p.x");
    e = stmt_of("(*p).x = 1;")->u.assign.target;
    ck(fld_named(e, "x") && e_un(e->u.fld.base, U_DEREF), "lvalue: (*p).x");
    e = stmt_of("a[i].x = 1;")->u.assign.target;
    ck(fld_named(e, "x") && e_index(e->u.fld.base), "lvalue: a[i].x");
    e = stmt_of("s.f[0] = 1;")->u.assign.target;
    ck(e_index(e) && fld_named(e->u.idx.base, "f"), "lvalue: s.f[0]");
    e = stmt_of("*s.p = 1;")->u.assign.target;
    ck(e_un(e, U_DEREF) && fld_named(e->u.un.operand, "p"),
       "lvalue: *s.p derefs the field");

    /* errors: positions and messages */
    err_at("struct", NULL, "expected identifier after 'struct', found end of file",
           "struct error: bare struct");
    err_at("struct S", NULL, "expected '{', found end of file",
           "struct error: missing body");
    err_at("struct S { }", "}", "expected field name, found '}'",
           "struct error: empty field list");
    err_at("struct S { x }", "}", "expected ':', found '}'",
           "struct error: field without type");
    err_at("struct S { x: }", "}", "expected type, found '}'",
           "struct error: field without a type name");
    err_at("struct S { x: u8, }", "}", "expected field name, found '}'",
           "struct error: trailing comma");
    err_at("fn f() { struct S { x: u8 } }", "struct S",
           "expected statement, found 'struct'",
           "struct error: declaration inside a function");
    err_at("fn f() { p. = 1; }", "= 1;",
           "expected field name, found '='",
           "struct error: field access without a selector");
    err_at("fn f() { p.x. = 1; }", "= 1;",
           "expected field name, found '='",
           "struct error: chained selector missing");
    err_at("fn f() { let x: u8 = { a: 1, }; }", "};",
           "expected field name, found '}'",
           "struct error: literal trailing comma");
    err_at("fn f() { let x: u8 = { a: }; }", "}",
           "expected expression, found '}'",
           "struct error: entry without a value");
    err_at("fn f() { let x: u8 = { a: 1 } return; }", "return",
           "expected ';', found 'return'",
           "struct error: literal without semicolon");
}

/* ---- statements ---- */

static void test_statements(void)
{
    const Stmt *s;

    s = stmt_of("let x: u8 = 1;");
    ck(s && s->kind == ST_LET && s->mut == 0, "stmt let: immutable");
    ck(s->u.let.name.len == 1 && ty_prim(s->u.let.ty, PR_U8) &&
       e_int(s->u.let.init, 1, 0), "stmt let: payload");

    s = stmt_of("let mut x: u8 = 1;");
    ck(s && s->kind == ST_LET && s->mut == 1, "stmt let mut: mut flag");

    s = stmt_of("x = 1;");
    ck(s && s->kind == ST_ASSIGN, "stmt assign: kind");
    ck(e_ident(s->u.assign.target, "x") && e_int(s->u.assign.value, 1, 0),
       "stmt assign: target and value");

    s = stmt_of("if x { y = 1; }");
    ck(s && s->kind == ST_IF && s->u.ifsel.else_blk == NULL,
       "stmt if: no else, else_blk NULL");
    ck(e_ident(s->u.ifsel.cond, "x") && s->u.ifsel.then_blk->nstmts == 1,
       "stmt if: cond and then block");

    s = stmt_of("if x { y = 1; } else { y = 2; }");
    ck(s && s->kind == ST_IF && s->u.ifsel.else_blk != NULL &&
       s->u.ifsel.else_blk->nstmts == 1, "stmt if else: both blocks");

    s = stmt_of("if x { y = 1; } else { if y { y = 2; } }");
    ck(s && s->u.ifsel.else_blk->nstmts == 1 &&
       stmt(s->u.ifsel.else_blk, 0)->kind == ST_IF,
       "stmt if: else-if is a nested ST_IF inside the else block");

    s = stmt_of("while x { break; continue; }");
    ck(s && s->kind == ST_WHILE && s->u.wh.body->nstmts == 2,
       "stmt while: cond and body");
    ck(stmt(s->u.wh.body, 0)->kind == ST_BREAK &&
       stmt(s->u.wh.body, 1)->kind == ST_CONTINUE,
       "stmt while: break and continue have no payload");

    s = stmt_of("return;");
    ck(s && s->kind == ST_RETURN && s->u.ret.value == NULL,
       "stmt return: bare return has no value");
    s = stmt_of("return 1 + 2;");
    ck(s && s->kind == ST_RETURN && e_bin(s->u.ret.value, B_ADD),
       "stmt return: value expression");

    s = stmt_of("poke(1, 2);");
    ck(s && s->kind == ST_CALL && s->u.call.name.len == 4 &&
       memcmp(SRC + s->u.call.name.off, "poke", 4) == 0 && s->u.call.nargs == 2 &&
       e_int(&s->u.call.args[0], 1, 0) && e_int(&s->u.call.args[1], 2, 0),
       "stmt call: bare identifier callee and args");
    s = stmt_of("tick();");
    ck(s && s->kind == ST_CALL && s->u.call.nargs == 0 && s->u.call.args == NULL,
       "stmt call: no args, args NULL");

    ck(parse("fn f() { let a: u8 = 1; x = 2; if a { } while a { } return; "
             "break; continue; g(); }") == 0 &&
       body_of(decl(0))->nstmts == 8,
       "stmt: the complete statement set parses in one block");

    /* block statement counting across nested if/else and while blocks */
    ck(parse("fn f() { if a { x = 1; } else { y = 2; } z = 3; }") == 0 &&
       body_of(decl(0))->nstmts == 2,
       "stmt: block counting skips else-block statements");
    ck(parse("fn f() { while a { x = 1; } y = 2; }") == 0 &&
       body_of(decl(0))->nstmts == 2,
       "stmt: block counting resumes after a while body");
    ck(parse("fn f() { if a { if b { } } c = 1; }") == 0 &&
       body_of(decl(0))->nstmts == 2,
       "stmt: nested empty if blocks");
    ck(parse("fn f() { if a { x = 1; } else { if b { y = 2; } } z = 3; }") == 0 &&
       body_of(decl(0))->nstmts == 2,
       "stmt: else with a nested if");
    ck(parse("fn f() { }") == 0 && body_of(decl(0))->nstmts == 0 &&
       body_of(decl(0))->stmts == NULL,
       "stmt: empty block has no list");
}

/* ---- lvalues ---- */

static void test_lvalues(void)
{
    const Expr *t;

    t = stmt_of("x = 1;")->u.assign.target;
    ck(e_ident(t, "x"), "lvalue: bare identifier");

    t = stmt_of("*p = 1;")->u.assign.target;
    ck(e_un(t, U_DEREF) && e_ident(t->u.un.operand, "p"), "lvalue: *p");

    t = stmt_of("**p = 1;")->u.assign.target;
    ck(e_un(t, U_DEREF) && e_un(t->u.un.operand, U_DEREF), "lvalue: **p");

    t = stmt_of("a[i] = 1;")->u.assign.target;
    ck(e_index(t) && e_ident(t->u.idx.base, "a") && e_ident(t->u.idx.index, "i"),
       "lvalue: a[i]");

    t = stmt_of("a[i][j] = 1;")->u.assign.target;
    ck(e_index(t) && e_index(t->u.idx.base) && e_ident(t->u.idx.base->u.idx.base, "a"),
       "lvalue: a[i][j]");

    t = stmt_of("(*p)[i] = 1;")->u.assign.target;
    ck(e_index(t) && e_un(t->u.idx.base, U_DEREF) && e_ident(t->u.idx.index, "i"),
       "lvalue: (*p)[i], parens leave no node");

    t = stmt_of("*a[i] = 1;")->u.assign.target;
    ck(e_un(t, U_DEREF) && e_index(t->u.un.operand),
       "lvalue: *a[i] derefs the element");

    t = stmt_of("(p) = 1;")->u.assign.target;
    ck(e_ident(t, "p"), "lvalue: (p) is the identifier");

    ck(parse("fn f() { f() = 1; }") == 1, "lvalue: call result is not a target");
    ck(parse("fn f() { &a = 1; }") == 1,
       "lvalue: address-of cannot start a statement");
}

/* ---- primary expressions ---- */

static void test_expressions_primary(void)
{
    const Expr *e;

    ck(e_int(expr_of("42"), 42, 0), "expr: decimal literal");
    ck(e_int(expr_of("0xFF"), 255, 0), "expr: hex literal");
    ck(e_int(expr_of("0b1011"), 11, 0), "expr: binary literal");
    ck(e_int(expr_of("18446744073709551616"), 0, 1),
       "expr: overflowing literal keeps int_of and wraps");
    ck(e_bool(expr_of("true"), 1) && e_bool(expr_of("false"), 0),
       "expr: boolean literals are keyword nodes");
    ck(e_ident(expr_of("abc_1"), "abc_1"), "expr: identifier keeps its slice");

    e = expr_of("[1, 2, 3]");
    ck(e_arr(e, 3) && e_int(&e->u.arr.elems[0], 1, 0) &&
       e_int(&e->u.arr.elems[1], 2, 0) && e_int(&e->u.arr.elems[2], 3, 0),
       "expr: array literal with three elements");
    e = expr_of("[[1], [2, 3]]");
    ck(e_arr(e, 2) && e_arr(&e->u.arr.elems[0], 1) && e_arr(&e->u.arr.elems[1], 2),
       "expr: nested array literals");

    e = expr_of("(1)");
    ck(e_int(e, 1, 0), "expr: parenthesized leaves no node");

    e = expr_of("f()");
    ck(e_call(e, 0) && e->u.call.args == NULL && e_ident(e->u.call.callee, "f"),
       "expr: call with no args");
    e = expr_of("f(1, 2, 3)");
    ck(e_call(e, 3) && e_int(&e->u.call.args[0], 1, 0) &&
       e_int(&e->u.call.args[2], 3, 0), "expr: call with three args");
    e = expr_of("f([1, 2], g(3))");
    ck(e_call(e, 2) && e_arr(&e->u.call.args[0], 2) &&
       e_call(&e->u.call.args[1], 1),
       "expr: array literal and nested call as arguments");

    e = expr_of("a[i]");
    ck(e_index(e) && e_ident(e->u.idx.base, "a") && e_ident(e->u.idx.index, "i"),
       "expr: index");
    e = expr_of("a[i][j]");
    ck(e_index(e) && e_index(e->u.idx.base), "expr: chained indexes");
    e = expr_of("f(x)(y)");
    ck(e_call(e, 1) && e_call(e->u.call.callee, 1) &&
       e_ident(e->u.call.callee->u.call.callee, "f"),
       "expr: call on call result");
    e = expr_of("f(x)[i]");
    ck(e_index(e) && e_call(e->u.idx.base, 1), "expr: index on call result");
    e = expr_of("a[i](x)");
    ck(e_call(e, 1) && e_index(e->u.call.callee),
       "expr: grammar accepts a call on an indexed base");
}

/* ---- size_of (docs/syntax.md v0.4 §8.8) ---- */

static int e_size_of(const Expr *e)
{
    return e && e->kind == EX_SIZE_OF;
}

static void test_size_of(void)
{
    static const int prims[9] = { PR_BOOL, PR_I8, PR_I16, PR_I32, PR_I64,
        PR_U8, PR_U16, PR_U32, PR_U64 };
    static const char *names[9] = { "bool", "i8", "i16", "i32", "i64",
        "u8", "u16", "u32", "u64" };
    char buf[64];
    const Expr *e;
    int i, ok = 1;

    /* every §8.8 operand form parses to the T38 node: u.size_of.ty is built
       by the same type rule as after ':', '->' and 'as' (§12.3) */
    for (i = 0; i < 9; i++) {
        sprintf(buf, "size_of(%s)", names[i]);
        e = expr_of(buf);
        if (!e_size_of(e) || !ty_prim(e->u.size_of.ty, prims[i]))
            ok = 0;
    }
    ck(ok, "size_of: all nine primitive type names as operands");

    e = expr_of("size_of(*u8)");
    ck(e_size_of(e) && ty_ptr(e->u.size_of.ty) &&
       ty_prim(e->u.size_of.ty->u.inner, PR_U8), "size_of: *u8 operand");
    e = expr_of("size_of(**u8)");
    ck(e_size_of(e) && ty_ptr(e->u.size_of.ty) &&
       ty_ptr(e->u.size_of.ty->u.inner) &&
       ty_prim(e->u.size_of.ty->u.inner->u.inner, PR_U8),
       "size_of: **u8 nests two TY_PTR");
    e = expr_of("size_of(*Point)");
    ck(e_size_of(e) && ty_ptr(e->u.size_of.ty) &&
       e->u.size_of.ty->u.inner->kind == TY_NAMED,
       "size_of: *Point is a pointer to a named type");
    e = expr_of("size_of(*[4]u8)");
    ck(e_size_of(e) && ty_ptr(e->u.size_of.ty) &&
       ty_arr(e->u.size_of.ty->u.inner, 4, 0),
       "size_of: *[4]u8 is a pointer to an array");
    e = expr_of("size_of([4]*u8)");
    ck(e_size_of(e) && ty_arr(e->u.size_of.ty, 4, 0) &&
       ty_ptr(e->u.size_of.ty->u.arr.elem),
       "size_of: [4]*u8 is an array of pointers");

    e = expr_of("size_of([4]u8)");
    ck(e_size_of(e) && ty_arr(e->u.size_of.ty, 4, 0) &&
       ty_prim(e->u.size_of.ty->u.arr.elem, PR_U8), "size_of: [4]u8 operand");
    e = expr_of("size_of([2][3]u8)");
    ck(e_size_of(e) && ty_arr(e->u.size_of.ty, 2, 0) &&
       ty_arr(e->u.size_of.ty->u.arr.elem, 3, 0) &&
       ty_prim(e->u.size_of.ty->u.arr.elem->u.arr.elem, PR_U8),
       "size_of: [2][3]u8 composes");
    e = expr_of("size_of([10]Point)");
    ck(e_size_of(e) && ty_arr(e->u.size_of.ty, 10, 0) &&
       e->u.size_of.ty->u.arr.elem->kind == TY_NAMED,
       "size_of: [10]Point is an array of a named type");

    e = expr_of("size_of(Nosuch)");
    ck(e_size_of(e) && e->u.size_of.ty->kind == TY_NAMED &&
       e->u.size_of.ty->u.name.len == 6 &&
       memcmp(SRC + e->u.size_of.ty->u.name.off, "Nosuch", 6) == 0,
       "size_of: unknown name parses as a named type (checker rejects)");
    {
        const Stmt *s;
        ck(parse("fn f() { let n: u64 = 1; let m: u64 = size_of(n); }") == 0,
           "size_of: a local name as operand parses");
        s = stmt(body_of(decl(0)), 1);
        ck(e_size_of(s->u.let.init) &&
           s->u.let.init->u.size_of.ty->kind == TY_NAMED &&
           s->u.let.init->u.size_of.ty->u.name.len == 1 &&
           SRC[s->u.let.init->u.size_of.ty->u.name.off] == 'n',
           "size_of: a local name is never read as a value (checker rejects)");
    }
    {
        const Decl *d;
        const Stmt *s;
        const Expr *v;
        ck(parse("struct S { a: u8, b: u32, c: u16 }\n"
                 "union V { a: [3]u8, b: u16 }\n"
                 "fn f() -> u64 { return size_of(S) + size_of(V); }") == 0 &&
           PR->ndecls == 3, "size_of: struct and union operands parse");
        d = decl(2);
        s = stmt(body_of(d), 0);
        v = s->u.ret.value;
        ck(e_bin(v, B_ADD) && e_size_of(v->u.bin.lhs) &&
           v->u.bin.lhs->u.size_of.ty->kind == TY_NAMED &&
           v->u.bin.lhs->u.size_of.ty->u.name.len == 1 &&
           SRC[v->u.bin.lhs->u.size_of.ty->u.name.off] == 'S' &&
           e_size_of(v->u.bin.rhs) &&
           v->u.bin.rhs->u.size_of.ty->kind == TY_NAMED &&
           v->u.bin.rhs->u.size_of.ty->u.name.len == 1 &&
           SRC[v->u.bin.rhs->u.size_of.ty->u.name.off] == 'V',
           "size_of: struct and union operands keep their named types");
    }

    /* §8.8: anywhere in a function body an expression may be written */
    e = stmt_of("let n: u64 = size_of(Point);")->u.let.init;
    ck(e_size_of(e) && e->u.size_of.ty->kind == TY_NAMED,
       "size_of: local initializer");
    e = stmt_of("n = size_of(u64);")->u.assign.value;
    ck(e_size_of(e) && ty_prim(e->u.size_of.ty, PR_U64),
       "size_of: assignment right side");
    e = expr_of("g(size_of(u8), 2)");
    ck(e_call(e, 2) && e_size_of(&e->u.call.args[0]) &&
       ty_prim(e->u.call.args[0].u.size_of.ty, PR_U8),
       "size_of: call argument");
    e = expr_of("a[size_of(u8)]");
    ck(e_index(e) && e_size_of(e->u.idx.index) &&
       ty_prim(e->u.idx.index->u.size_of.ty, PR_U8),
       "size_of: array index");
    e = expr_of("[size_of(u8), 2]");
    ck(e_arr(e, 2) && e_size_of(&e->u.arr.elems[0]),
       "size_of: array-literal element");
    e = expr_of("n * size_of(Entry)");
    ck(e_bin(e, B_MUL) && e_size_of(e->u.bin.rhs),
       "size_of: operand of * (the §8.8 stride form)");
    e = stmt_of("if size_of(u8) == 1 { }")->u.ifsel.cond;
    ck(e_bin(e, B_EQ) && e_size_of(e->u.bin.lhs),
       "size_of: condition through a comparison");
    e = expr_of("size_of(Point) as u32");
    ck(e_cast(e) && e_size_of(e->u.cast.operand),
       "size_of: cast operand");

    /* a primary of §8.1 level 1: no new operator, no new precedence */
    e = expr_of("size_of(u8) * 2 + 3");
    ck(e_bin(e, B_ADD) && e_bin(e->u.bin.lhs, B_MUL) &&
       e_size_of(e->u.bin.lhs->u.bin.lhs),
       "size_of: sits in the §8.1 ladder as a primary");
    e = expr_of("size_of(Point).x");
    ck(e_field(e) && e_size_of(e->u.fld.base),
       "size_of: postfix suffix chains over it (checker rejects)");

    ck(esp(expr_of("size_of(u8)"), 1, 24),
       "size_of: span is the size_of token");

    /* the reserved name outside the construct parses as ordinary identifier
       material; every such use is rejected by the checker (§8.8 Name class) */
    ck(parse("fn size_of() {}\n"
             "let size_of: u64 = 1;\n"
             "struct T { size_of: u8 }\n"
             "union U { size_of: u8 }") == 0 && PR->ndecls == 4 &&
       decl(0)->kind == DE_FN &&
       decl(0)->u.fn.name.len == 7 &&
       memcmp(SRC + decl(0)->u.fn.name.off, "size_of", 7) == 0 &&
       decl(1)->kind == DE_LET &&
       decl(2)->kind == DE_STRUCT && decl(2)->is_union == 0 &&
       decl(2)->u.strct.fields[0].name.len == 7 &&
       memcmp(SRC + decl(2)->u.strct.fields[0].name.off, "size_of", 7) == 0 &&
       decl(3)->kind == DE_STRUCT && decl(3)->is_union == 1,
       "size_of name: declaration names stay ordinary identifiers (checker rejects)");
    ck(e_ident(expr_of("size_of"), "size_of"),
       "size_of name: a bare read is an EX_IDENT (checker rejects)");
    ck(fld_named(expr_of("s.size_of"), "size_of"),
       "size_of name: a field selector keeps its slice (checker rejects)");
    {
        const Stmt *s = stmt_of("size_of(S);");
        ck(s && s->kind == ST_CALL && s->u.call.name.len == 7 &&
           memcmp(SRC + s->u.call.name.off, "size_of", 7) == 0 &&
           s->u.call.nargs == 1 && e_ident(&s->u.call.args[0], "S"),
           "size_of name: statement dispatch reads a call (checker rejects)");
    }

    /* errors: the one-type argument list and the type rule (§8.8 Parsing) */
    err_at("fn f() -> u64 { return size_of(); }", ");",
           "expected type, found ')'", "size_of reject: zero arguments");
    err_at("fn f() -> u64 { return size_of(0); }", "0)",
           "expected type, found integer literal",
           "size_of reject: literal operand");
    err_at("fn f() -> u64 { return size_of(true); }", "true",
           "expected type, found 'true'",
           "size_of reject: bool literal operand");
    err_at("fn f() -> u64 { return size_of(Point, Cell); }", ",",
           "expected ')', found ','", "size_of reject: two arguments");
    err_at("fn f() -> u64 { return size_of(u8,); }", ",",
           "expected ')', found ','", "size_of reject: trailing comma");
    err_at("fn f() -> u64 { return size_of(", NULL,
           "expected type, found end of file", "size_of reject: eof after (");
    err_at("fn f() -> u64 { return size_of(u8", NULL,
           "expected ')', found end of file", "size_of reject: eof after type");
    err_at("fn f() -> u64 { return size_of([x]u8); }", "x]",
           "expected integer literal as array length, found identifier",
           "size_of reject: array length must be a literal");
    err_at("fn f() -> u64 { return size_of([4 u8); }", "u8",
           "expected ']', found 'u8'",
           "size_of reject: array length without ]");
    err_at("fn f() -> u64 { return size_of(size_of(u8)); }", "(u8))",
           "expected ')', found '('",
           "size_of reject: nested form reads as a named type");
    err_at("fn f() { let a: [size_of(u8)]u8 = [0]; }", "size_of",
           "expected integer literal as array length, found identifier",
           "size_of reject: array bound stays a literal");

    /* position: the closed constant initializer list excludes size_of (§6.3) */
    err_at("let A: u64 = size_of(u8);", "size_of",
           "size_of in constant initializer",
           "size_of reject: constant initializer");
    err_at("let A: u64 = 1 + size_of(u8);", "size_of",
           "size_of in constant initializer",
           "size_of reject: nested in a constant initializer");
    err_at("fn f() {\n    return size_of(\n}", "}",
           "expected type, found '}'", "size_of reject: position on line 3");
}

/* ---- unary, casts, precedence, associativity ---- */

static void test_unary_cast(void)
{
    const Expr *e;

    e = expr_of("-x");
    ck(e_un(e, U_NEG) && e_ident(e->u.un.operand, "x"), "unary: -");
    e = expr_of("~x");
    ck(e_un(e, U_BNOT), "unary: ~");
    e = expr_of("!b");
    ck(e_un(e, U_NOT), "unary: !");
    e = expr_of("*p");
    ck(e_un(e, U_DEREF), "unary: * deref");
    e = expr_of("&a");
    ck(e_un(e, U_ADDR), "unary: & address-of");

    e = expr_of("- -1");
    ck(e_un(e, U_NEG) && e_un(e->u.un.operand, U_NEG) &&
       e_int(e->u.un.operand->u.un.operand, 1, 0),
       "unary: prefix chains nest right-recursive");
    e = expr_of("**p");
    ck(e_un(e, U_DEREF) && e_un(e->u.un.operand, U_DEREF), "unary: **p as read");
    e = expr_of("&*p");
    ck(e_un(e, U_ADDR) && e_un(e->u.un.operand, U_DEREF), "unary: &*p");
    e = expr_of("&a[i]");
    ck(e_un(e, U_ADDR) && e_index(e->u.un.operand), "unary: &a[i]");

    e = expr_of("x as u64");
    ck(e_cast(e) && ty_prim(e->u.cast.ty, PR_U64) && e_ident(e->u.cast.operand, "x"),
       "cast: target type node");
    e = expr_of("x as u64 as *u8");
    ck(e_cast(e) && ty_ptr(e->u.cast.ty) && e_cast(e->u.cast.operand) &&
       ty_prim(e->u.cast.operand->u.cast.ty, PR_U64),
       "cast: chains left to right");
    e = expr_of("-x as u8");
    ck(e_cast(e) && e_un(e->u.cast.operand, U_NEG),
       "cast: prefix unary binds tighter than as");
    e = expr_of("0xB8000 as *u8");
    ck(e_cast(e) && ty_ptr(e->u.cast.ty) &&
       ty_prim(e->u.cast.ty->u.inner, PR_U8),
       "cast: pointer target");
    e = expr_of("x as [4]u8");
    ck(e_cast(e) && ty_arr(e->u.cast.ty, 4, 0),
       "cast: grammar accepts an array target (checker rejects)");
}

static void test_precedence(void)
{
    const Expr *e;

    e = expr_of("a + b * c");
    ck(e_bin(e, B_ADD) && e_bin(e->u.bin.rhs, B_MUL),
       "prec: * binds tighter than +");
    e = expr_of("a * b + c");
    ck(e_bin(e, B_ADD) && e_bin(e->u.bin.lhs, B_MUL),
       "prec: multiplicative first operand groups");
    e = expr_of("(a + b) * c");
    ck(e_bin(e, B_MUL) && e_bin(e->u.bin.lhs, B_ADD),
       "prec: parens group the addition");

    e = expr_of("a - b - c");
    ck(e_bin(e, B_SUB) && e_bin(e->u.bin.lhs, B_SUB) &&
       e_ident(e->u.bin.lhs->u.bin.lhs, "a"),
       "assoc: binary operators are left-associative");
    e = expr_of("a - (b - c)");
    ck(e_bin(e, B_SUB) && e_bin(e->u.bin.rhs, B_SUB),
       "assoc: parens move the grouping right");

    e = expr_of("a << b + c");
    ck(e_bin(e, B_SHL) && e_bin(e->u.bin.rhs, B_ADD),
       "prec: additive binds tighter than shift");
    e = expr_of("a + b << c");
    ck(e_bin(e, B_SHL) && e_bin(e->u.bin.lhs, B_ADD),
       "prec: shift above additive");

    e = expr_of("a < b == c < d");
    ck(e_bin(e, B_EQ) && e_bin(e->u.bin.lhs, B_LT) && e_bin(e->u.bin.rhs, B_LT),
       "prec: relational binds tighter than equality");
    e = expr_of("a == b < c");
    ck(e_bin(e, B_EQ) && e_bin(e->u.bin.rhs, B_LT),
       "prec: comparison inside equality right operand");

    e = expr_of("a & b == c");
    ck(e_bin(e, B_AND) && e_bin(e->u.bin.rhs, B_EQ),
       "prec: equality binds tighter than &");
    e = expr_of("a ^ b & c");
    ck(e_bin(e, B_XOR) && e_bin(e->u.bin.rhs, B_AND),
       "prec: & binds tighter than ^");
    e = expr_of("a | b ^ c");
    ck(e_bin(e, B_OR) && e_bin(e->u.bin.rhs, B_XOR),
       "prec: ^ binds tighter than |");

    e = expr_of("a | b ^ c & d == e < f << g + h * i");
    ck(e_bin(e, B_OR) &&
       e_bin(e->u.bin.rhs, B_XOR) &&
       e_bin(e->u.bin.rhs->u.bin.rhs, B_AND) &&
       e_bin(e->u.bin.rhs->u.bin.rhs->u.bin.rhs, B_EQ) &&
       e_bin(e->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs, B_LT) &&
       e_bin(e->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs, B_SHL) &&
       e_bin(e->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs,
             B_ADD) &&
       e_bin(e->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs
             ->u.bin.rhs, B_MUL),
       "prec: the complete §8.1 ladder nests in one shape");

    e = expr_of("a * b as u8");
    ck(e_bin(e, B_MUL) && e_cast(e->u.bin.rhs),
       "prec: cast binds tighter than *");
    e = expr_of("a as u8 * b");
    ck(e_bin(e, B_MUL) && e_cast(e->u.bin.lhs),
       "prec: cast on the left of *");
    e = expr_of("(a < b) & (c < d)");
    ck(e_bin(e, B_AND) && e_bin(e->u.bin.lhs, B_LT) && e_bin(e->u.bin.rhs, B_LT),
       "prec: combined conditions need parens per §8.1");

    e = expr_of("a / b % c");
    ck(e_bin(e, B_MOD) && e_bin(e->u.bin.lhs, B_DIV),
       "prec: * / % one level, left-associative");
    e = expr_of("a >> b >> c");
    ck(e_bin(e, B_SHR) && e_bin(e->u.bin.lhs, B_SHR),
       "assoc: shifts are left-associative");
}

/* ---- constant initializer subset ---- */

static void test_const_init(void)
{
    ck(parse("let A: u64 = 1 + 2 * 3;") == 0, "const: arithmetic allowed");
    ck(parse("let A: i64 = -5;") == 0 && e_un(decl(0)->u.let.init, U_NEG),
       "const: unary minus allowed");
    ck(parse("let A: u64 = ~7;") == 0 && e_un(decl(0)->u.let.init, U_BNOT),
       "const: unary ~ allowed");
    ck(parse("let A: bool = true;") == 0 && e_bool(decl(0)->u.let.init, 1),
       "const: boolean literal allowed");
    ck(parse("let A: u8 = 300 as u8;") == 0 && e_cast(decl(0)->u.let.init),
       "const: as cast allowed");
    ck(parse("let A: u64 = (1 + 2) * 3;") == 0, "const: parens allowed");
    ck(parse("let A: u64 = 1 << 2 | 4 & 3 ^ 1;") == 0,
       "const: shifts and bitwise operators allowed");
    ck(parse("let A: [4]u8 = [1, 2, 3, 4];") == 0 &&
       e_arr(decl(0)->u.let.init, 4), "const: array literal allowed");
    ck(parse("let A: [2][3]u8 = [[1, 2, 3], [4, 5, 6]];") == 0 &&
       e_arr(decl(0)->u.let.init, 2) &&
       e_arr(&decl(0)->u.let.init->u.arr.elems[1], 3),
       "const: nested array literals");

    err_at("let A: u64 = B;", "B", "identifier in constant initializer",
           "const reject: identifier");
    err_at("let A: u64 = f();", "f(", "call in constant initializer",
           "const reject: call");
    err_at("let A: u64 = V[0];", "V[", "index in constant initializer",
           "const reject: index");
    err_at("let A: u64 = *P;", "*", "operator '*' in constant initializer",
           "const reject: deref");
    err_at("let A: u64 = &B;", "&", "operator '&' in constant initializer",
           "const reject: address-of");
    err_at("let A: u64 = !B;", "!", "operator '!' in constant initializer",
           "const reject: not");
    err_at("let A: u64 = 1 < 2;", "1 < 2", "operator '<' in constant initializer",
           "const reject: less");
    err_at("let A: u64 = 1 == 2;", "1 ==",
           "operator '==' in constant initializer", "const reject: equal");
    err_at("let A: u64 = 1 != 2;", "1 !=",
           "operator '!=' in constant initializer", "const reject: not-equal");
    err_at("let A: u64 = [B];", "B", "identifier in constant initializer",
           "const reject: inside array literal");
    err_at("let A: u64 = f() as u64;", "f(", "call in constant initializer",
           "const reject: inside cast operand");
    err_at("let A: u64 = 1 + 2 < 3;", "1 + 2 < 3",
           "operator '<' in constant initializer",
           "const reject: nested under allowed operators");

    ck(parse("fn f() { let y: u64 = x; }") == 0,
       "const: local let initializers are unrestricted");
}

/* ---- spans ---- */

static void test_spans(void)
{
    /* Every expected position is derived from the source itself, so the
       assertions cannot drift from the columns. */
    static const char *SRC_SPANS =
        "let A: u64 = 1 + 2;\n"                   /* line 1 */
        "fn f() {\n"                              /* line 2 */
        "    let x: u8 = -a;\n"                   /* line 3 */
        "    y = g(1)[0];\n"                      /* line 4 */
        "    if x { y = 1; } else { y = 2; }\n"   /* line 5 */
        "    while x { break; continue; }\n"      /* line 6 */
        "    return x;\n"                         /* line 7 */
        "}\n";                                    /* line 8 */

    const Decl *d;
    const Block *b;
    const char *src = SRC_SPANS;

    ck(parse(src) == 0 && PR->ndecls == 2, "spans: example parses");

    d = decl(0);
    ck(d->span.line == sl(src, "let A") && d->span.col == sc(src, "let A"),
       "spans: global let at its let token");
    ck(e_bin(d->u.let.init, B_ADD) &&
       esp(d->u.let.init, sl(src, "1 + 2"), sc(src, "1 + 2")),
       "spans: binary starts at its left operand");
    ck(esp(d->u.let.init->u.bin.lhs, sl(src, "1 + 2"), sc(src, "1 + 2")) &&
       esp(d->u.let.init->u.bin.rhs, sl(src, "2;"), sc(src, "2;")),
       "spans: literal operands");

    d = decl(1);
    ck(d->span.line == sl(src, "fn f() {") && d->span.col == sc(src, "fn f() {"),
       "spans: fn at its fn token");
    b = body_of(d);

    ck(ssp(stmt(b, 0), sl(src, "let x"), sc(src, "let x")) &&
       stmt(b, 0)->kind == ST_LET,
       "spans: let statement at its let token");
    ck(e_un(stmt(b, 0)->u.let.init, U_NEG) &&
       esp(stmt(b, 0)->u.let.init, sl(src, "-a"), sc(src, "-a")),
       "spans: unary starts at its operator token");
    ck(esp(stmt(b, 0)->u.let.init->u.un.operand, sl(src, "a;"), sc(src, "a;")),
       "spans: unary operand");

    ck(ssp(stmt(b, 1), sl(src, "y ="), sc(src, "y =")) &&
       stmt(b, 1)->kind == ST_ASSIGN,
       "spans: assign at its target's first token");
    ck(esp(stmt(b, 1)->u.assign.value, sl(src, "g(1)"), sc(src, "g(1)")),
       "spans: index starts at its base");
    ck(e_call(stmt(b, 1)->u.assign.value->u.idx.base, 1) &&
       esp(stmt(b, 1)->u.assign.value->u.idx.base, sl(src, "g(1)"), sc(src, "g(1)")),
       "spans: call starts at its callee");

    ck(ssp(stmt(b, 2), sl(src, "if x"), sc(src, "if x")) &&
       stmt(b, 2)->kind == ST_IF,
       "spans: if at its if token");
    ck(esp(stmt(b, 2)->u.ifsel.cond, sl(src, "x {"), sc(src, "x {")),
       "spans: if condition");
    ck(ssp(stmt(stmt(b, 2)->u.ifsel.then_blk, 0), sl(src, "y = 1"), sc(src, "y = 1")) &&
       ssp(stmt(stmt(b, 2)->u.ifsel.else_blk, 0), sl(src, "y = 2"), sc(src, "y = 2")),
       "spans: statements inside if and else blocks");

    ck(ssp(stmt(b, 3), sl(src, "while x"), sc(src, "while x")) &&
       stmt(b, 3)->kind == ST_WHILE,
       "spans: while at its while token");
    ck(ssp(stmt(stmt(b, 3)->u.wh.body, 0), sl(src, "break"), sc(src, "break")) &&
       ssp(stmt(stmt(b, 3)->u.wh.body, 1), sl(src, "continue"), sc(src, "continue")),
       "spans: break and continue at their keywords");

    ck(ssp(stmt(b, 4), sl(src, "return x"), sc(src, "return x")) &&
       stmt(b, 4)->kind == ST_RETURN,
       "spans: return at its return token");
    ck(esp(stmt(b, 4)->u.ret.value, sl(src, "x;"), sc(src, "x;")),
       "spans: return value");

    /* a parenthesized expression keeps the inner expression's first token
       as its span (parens leave no node, docs/ast.md §1) */
    {
        const Expr *e = expr_of("( 1 + 2 )");
        ck(e && esp(e, sl(SRC, "1 + 2"), sc(SRC, "1 + 2")),
           "spans: parenthesized keeps the inner span");
    }
}

/* ---- errors: position and message, sticky stop ---- */

static void test_errors(void)
{
    /* top level */
    err_at("fn", NULL, "expected identifier after 'fn', found end of file",
           "error: fn without name");
    err_at("fn f(", NULL, "expected identifier, found end of file",
           "error: unclosed parameter list");
    err_at("fn f(a)", ")", "expected ':', found ')'",
           "error: parameter without type");
    err_at("fn f(a:)", ")", "expected type, found ')'",
           "error: parameter without a type name");
    err_at("fn f() ->", NULL, "expected type, found end of file",
           "error: return clause without type");
    err_at("let", NULL, "expected identifier, found end of file",
           "error: bare let");
    err_at("}", "}", "expected 'fn', 'let', 'struct' or 'union', found '}'",
           "error: stray brace at top level");
    err_at("fn f() {} x", "x", "expected 'fn', 'let', 'struct' or 'union', found identifier",
           "error: identifier at top level");

    /* types */
    err_at("fn f(a: 5) {}", "5", "expected type, found integer literal",
           "error: literal is not a type");
    err_at("fn f(a: [x]u8) {}", "x]",
           "expected integer literal as array length, found identifier",
           "error: array length must be a literal");
    err_at("fn f(a: [4 u8) {}", "u8", "expected ']', found 'u8'",
           "error: array length without ]");

    /* statements */
    err_at("fn f() { 123 }", "123", "expected statement, found integer literal",
           "error: literal cannot start a statement");
    err_at("fn f() { let x = 1; }", "=", "expected ':', found '='",
           "error: let without type annotation");
    err_at("fn f() { let x: u8; }", ";", "expected '=', found ';'",
           "error: let without initializer");
    err_at("fn f() { let x: u8 = ; }", ";", "expected expression, found ';'",
           "error: let with empty initializer");
    err_at("fn f() { x = ; }", ";", "expected expression, found ';'",
           "error: assign with empty value");
    err_at("fn f() { if x return; }", "return", "expected '{', found 'return'",
           "error: if without braces");
    err_at("fn f() { else }", "else", "expected '}', found 'else'",
           "error: else without if");
    err_at("fn f() { return }", "}", "expected expression, found '}'",
           "error: return without semicolon");
    err_at("fn f() { f(1) = 2; }", "=", "expected ';', found '='",
           "error: call statement followed by assignment");
    err_at("fn f() { (a + b) = 1; }", "+", "expected ')', found '+'",
           "error: parenthesized non-lvalue target");
    err_at("fn f() { x[; }", ";", "expected expression, found ';'",
           "error: index without expression");
    err_at("fn f() { let x: u8 = 1 }", "}", "expected ';', found '}'",
           "error: statement without semicolon");
    err_at("fn f() {", NULL, "expected '}', found end of file",
           "error: unclosed block");

    /* expressions */
    err_at("fn f() { x = (1, 2); }", ",", "expected ')', found ','",
           "error: comma is not an operator");
    err_at("fn f() { x = [1,]; }", "]", "expected expression, found ']'",
           "error: array literal trailing comma");
    err_at("fn f() { x = []; }", "]", "expected expression, found ']'",
           "error: empty array literal");
    err_at("fn f() { x = 1 +; }", ";", "expected expression, found ';'",
           "error: dangling operator");
    err_at("fn f() { x = f(1,); }", ");", "expected expression, found ')'",
           "error: argument list trailing comma");
    err_at("fn f() { x = 1 as; }", ";", "expected type, found ';'",
           "error: cast without target type");

    /* lexical errors surface through the parser with the lexer's report */
    err_at("fn @", "@", "unexpected character '@'", "error: lexical @");
    err_at("fn f() { return 0x; }", "0x",
           "invalid hexadecimal literal: no digit after 0x",
           "error: lexical hex prefix");

    /* multi-line position */
    err_at("fn f() {\n\n    let x: u8 = ;\n}", ";",
           "expected expression, found ';'", "error: position on line 3");
}

static void test_sticky(void)
{
    const char *m;
    u32 l, c;

    ck(parse("fn f() { let }") == 1, "sticky: syntax error stops the run");
    l = P.err_line; c = P.err_col; m = P.err_msg;
    ck(l == 1 && c == 14 && strcmp(m, "expected identifier, found '}'") == 0,
       "sticky: first error recorded");
    ck(parser_run(&P) == NULL, "sticky: later parser_run returns NULL");
    ck(P.err == 1 && P.err_line == l && P.err_col == c && P.err_msg == m,
       "sticky: error fields unchanged after later calls");
    ck(parser_run(&P) == NULL && P.err_msg == m,
       "sticky: third call still returns NULL, message stable");

    ck(parse("fn f() { return @; }") == 1, "sticky: lexical error stops the run");
    l = P.err_line; c = P.err_col; m = P.err_msg;
    ck(parser_run(&P) == NULL && P.err == 1 && P.err_line == l &&
       P.err_col == c && P.err_msg == m,
       "sticky: lexical error is sticky the same way");

    /* a fresh parser_init clears the sticky state */
    ck(parse("fn ok() {}") == 0 && PR->ndecls == 1,
       "sticky: new run parses again");
}

/* ---- arena use ---- */

/* ---- depth limits, per-block statement counting, parameter lists ---- */

static char LIM[1 << 16];

static void rep_str(char *dst, const char *unit, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        strcpy(dst, unit);
        dst += strlen(unit);
    }
    *dst = 0;
}

static void test_limits(void)
{
    char *p;
    int i;

    /* nesting: parentheses */
    p = LIM;
    p += sprintf(p, "fn main() -> i32 { return ");
    rep_str(p, "(", 100); p += 100;
    p += sprintf(p, "1");
    rep_str(p, ")", 100); p += 100;
    sprintf(p, "; }");
    ck(parse(LIM) == 0, "limits: 100 nested parentheses parse");

    p = LIM;
    p += sprintf(p, "fn main() -> i32 { return ");
    rep_str(p, "(", 200); p += 200;
    p += sprintf(p, "1");
    rep_str(p, ")", 200); p += 200;
    sprintf(p, "; }");
    ck(parse(LIM) == 1 && P.err_msg != NULL &&
       strcmp(P.err_msg, "nesting too deep (limit 128)") == 0,
       "limits: 200 nested parentheses are a clean error");

    /* nesting: prefix operators, lvalue derefs, array types, pointer types, blocks */
    p = LIM;
    p += sprintf(p, "fn main() -> i32 { return ");
    rep_str(p, "-", 5000); p += 5000;
    sprintf(p, "1; }");
    ck(parse(LIM) == 1 && strcmp(P.err_msg, "nesting too deep (limit 128)") == 0,
       "limits: 5000 prefix operators are a clean error");

    p = LIM;
    p += sprintf(p, "fn main() -> i32 { let mut x: i32 = 0; ");
    rep_str(p, "*", 5000); p += 5000;
    sprintf(p, "x = 1; return 0; }");
    ck(parse(LIM) == 1 && strcmp(P.err_msg, "nesting too deep (limit 128)") == 0,
       "limits: 5000 deref targets are a clean error");

    p = LIM;
    p += sprintf(p, "fn main() -> i32 { let x: ");
    rep_str(p, "[1]", 5000); p += 15000;
    sprintf(p, "i32 = 0; return 0; }");
    ck(parse(LIM) == 1 && strcmp(P.err_msg, "nesting too deep (limit 128)") == 0,
       "limits: 5000 nested array types are a clean error");

    p = LIM;
    p += sprintf(p, "fn main() -> i32 { let x: ");
    rep_str(p, "*", 5000); p += 5000;
    sprintf(p, "i32 = 0; return 0; }");
    ck(parse(LIM) == 1 && strcmp(P.err_msg, "nesting too deep (limit 128)") == 0,
       "limits: 5000 pointer stars are a clean error");

    p = LIM;
    p += sprintf(p, "fn main() -> i32 { ");
    rep_str(p, "if true { ", 5000); p += 10 * 5000;
    rep_str(p, "} ", 5000); p += 2 * 5000;
    sprintf(p, "return 0; }");
    ck(parse(LIM) == 1 && strcmp(P.err_msg, "nesting too deep (limit 128)") == 0,
       "limits: 5000 nested blocks are a clean error");

    /* chains: exactly 128 links are accepted, 129 are not */
    for (i = 128; i <= 129; i++) {
        p = LIM;
        p += sprintf(p, "fn main() -> i32 { let x: i64 = 1; let y: i64 = x");
        rep_str(p, " + x", i); p += 4 * i;
        sprintf(p, "; return 0; }");
        if (i == 128)
            ck(parse(LIM) == 0, "limits: a chain of 128 binary operators parses");
        else
            ck(parse(LIM) == 1 && strcmp(P.err_msg, "expression chain too long (limit 128)") == 0,
               "limits: a chain of 129 binary operators is a clean error");
    }
    p = LIM;
    p += sprintf(p, "fn main() -> i32 { let x: i64 = 1; let y: i64 = x");
    rep_str(p, " as i64", 300); p += 7 * 300;
    sprintf(p, "; return 0; }");
    ck(parse(LIM) == 1 && strcmp(P.err_msg, "expression chain too long (limit 128)") == 0,
       "limits: 300 chained casts are a clean error");
    p = LIM;
    p += sprintf(p, "fn main() -> i32 { let x: i64 = 1; let y: i64 = (x)");
    rep_str(p, "[0]", 300); p += 3 * 300;
    sprintf(p, "; return 0; }");
    ck(parse(LIM) == 1 && strcmp(P.err_msg, "expression chain too long (limit 128)") == 0,
       "limits: 300 chained index suffixes are a clean error");

    /* statement counting stops at the block's own closing brace: AST memory
       grows linearly with the number of functions, not quadratically */
    p = LIM;
    for (i = 0; i < 1500; i++)
        p += sprintf(p, "fn f%d() -> i32 { return 1; }\n", i);
    ck(parse(LIM) == 0, "limits: 1500 small functions parse");
    ck(P.ast_arena.used < (1u << 20), "limits: AST size is linear in the number of functions");

    /* parameter lists reject a trailing comma like every other list */
    err_at("fn f(a: i32,) -> i32 { return a; }", ")",
           "expected identifier, found ')'", "params: trailing comma");
    err_at("let x: i32 = 1; 5", "5",
           "expected 'fn', 'let', 'struct' or 'union', found integer literal",
           "program: dispatch error lists all four item kinds");
}

static void test_arena(void)
{
    static _Alignas(8) u8 buf[64];
    Arena a;

    a.base = buf;
    a.cap = 64;
    a.used = 0;
    ck(arena_alloc(&a, 0) == buf && a.used == 0,
       "arena: size 0 returns the current position, no bump");
    ck(arena_alloc(&a, 1) == buf && a.used == 8,
       "arena: size 1 rounds up to 8");
    ck(((unsigned long)(buf + 8) & 7) == 0, "arena: positions stay 8-aligned");
    ck(arena_alloc(&a, 9) == buf + 8 && a.used == 24,
       "arena: size 9 rounds up to 16, bump is contiguous");
    ck(arena_alloc(&a, 41) == NULL && a.used == 24,
       "arena: exhaustion returns NULL without a partial bump");
    ck(arena_alloc(&a, 40) == buf + 24 && a.used == 64,
       "arena: exact fit reaches the cap");
    arena_reset(&a);
    ck(a.used == 0, "arena: reset is a bulk free");
    ck(arena_alloc(&a, 64) == buf && a.used == 64,
       "arena: allocation after reset starts at the base");

    ck(parse("fn f() { return 1; }") == 0, "arena: clean parse");
    ck(P.ast_arena.used > 0, "arena: AST arena holds the tree after a run");
    ck(P.tok_arena.used == 0, "arena: token arena reset after a successful run");
    ck(parse("fn f() { return }") == 1, "arena: failing parse");
    ck(P.tok_arena.used > 0, "arena: token arena kept after an error (no reset)");
    ck(parse("") == 0 && P.ast_arena.used > 0 && P.tok_arena.used == 0,
       "arena: a new run starts from reset arenas");
}

/* ---- smoke: the annotated example of docs/syntax.md §15 ---- */

static const char *EXAMPLE =
    "// ============================================================\n"
    "// pomeha v0.1 - annotated example: every construct, one file.\n"
    "// ============================================================\n"
    "\n"
    "// ---- globals: \"let\" at top level, constant initializer only ----\n"
    "\n"
    "// Immutable global pointer: hex literal, explicit int -> pointer cast.\n"
    "let FB: *u8 = 0xB8000 as *u8;\n"
    "\n"
    "// Mutable global: initializer mandatory, no zero-fill.\n"
    "let mut POKED: u64 = 0;\n"
    "\n"
    "// Immutable global array: array literal, exactly 4 elements of u8.\n"
    "let MASK: [4]u8 = [1, 2, 4, 8];\n"
    "\n"
    "// Array of arrays with nested array literals.\n"
    "let GRID: [2][3]u8 = [[1, 2, 3], [4, 5, 6]];\n"
    "\n"
    "// ---- functions ----\n"
    "\n"
    "// Void function: no \"->\" clause; body ends with a bare \"return;\".\n"
    "// Parameters are immutable and always annotated.\n"
    "fn poke(addr: u64, byte: u8) {\n"
    "    let p: *u8 = addr as *u8;   // int -> pointer cast (value mod 2^64)\n"
    "    *p = byte;                  // deref as assignment target\n"
    "    return;\n"
    "}\n"
    "\n"
    "// Pointer to pointer: a \"**u8\" parameter, double deref writes the u8.\n"
    "fn clear_slot(slot: **u8) {\n"
    "    **slot = 0;\n"
    "    return;\n"
    "}\n"
    "\n"
    "// Counts set bits.\n"
    "fn bit_count(x: u32) -> u32 {\n"
    "    let mut n: u32 = 0;\n"
    "    let mut v: u32 = x;\n"
    "    while v != 0 {              // condition must be bool\n"
    "        n = n + (v & 1);        // & on integers: bitwise AND\n"
    "        v = v >> 1;             // shift right, count mod 32\n"
    "    }\n"
    "    return n;\n"
    "}\n"
    "\n"
    "// Signed ops: ~ ^ << on i16, eager | on bool, parens around comparisons.\n"
    "fn scramble(x: i16) -> i16 {\n"
    "    let a: i16 = ~x;                    // bitwise NOT, same width\n"
    "    let b: i16 = x ^ 0x00FF;            // xor with a hex literal\n"
    "    let c: i16 = x << 2;                // shift left, count mod 16\n"
    "    let d: bool = (a < 0) | (b > 0);    // eager |, no short-circuit\n"
    "    if d {\n"
    "        return c;\n"
    "    }\n"
    "    return a - b + c;                   // binary - and +, left-associative\n"
    "}\n"
    "\n"
    "// Truncating signed division: % takes the sign of the dividend.\n"
    "fn divmod(x: i32, y: i32) -> i32 {\n"
    "    let q: i32 = x / y;         // divisor 0 raises #DE (defined, x86_64)\n"
    "    let r: i32 = x % y;\n"
    "    return q + r;\n"
    "}\n"
    "\n"
    "// Relational operators with negative literal constants.\n"
    "fn clamp(x: i32) -> i32 {\n"
    "    if x <= -10 {\n"
    "        return -10;\n"
    "    }\n"
    "    if x >= 10 {\n"
    "        return 10;\n"
    "    }\n"
    "    return x;\n"
    "}\n"
    "\n"
    "// Narrowing and widening casts; all wrapping is mod 2^width.\n"
    "fn cast_demo(w: u32) -> u8 {\n"
    "    let small: u8 = w as u8;    // 70000 becomes 112 (mod 256)\n"
    "    let wide: i64 = w as i64;   // widening keeps the value\n"
    "    let back: u8 = wide as u8;  // narrowing keeps the low 8 bits\n"
    "    let mid: u16 = w as u16;    // mod 65536\n"
    "    let neg: i64 = -1;          // unary minus on a literal\n"
    "    let tiny: i8 = -128;        // minimum of i8\n"
    "    let lo: u8 = 0b11110000;    // binary literal\n"
    "    return small + back + neg as u8 + mid as u8 + tiny as u8 + lo;\n"
    "}\n"
    "\n"
    "// Loop with break and continue; indexing through a pointer to array.\n"
    "fn sum_row(row: *[4]u8) -> u32 {\n"
    "    let mut total: u32 = 0;\n"
    "    let mut i: u64 = 0;\n"
    "    while i < 4 {\n"
    "        if i == 1 {\n"
    "            i = i + 1;\n"
    "            continue;                    // skip element 1\n"
    "        }\n"
    "        if i == 3 {\n"
    "            break;                       // leave the loop\n"
    "        }\n"
    "        total = total + ((*row)[i] as u32);   // (*p)[i]: explicit deref\n"
    "        i = i + 1;\n"
    "    }\n"
    "    return total;\n"
    "}\n"
    "\n"
    "// ---- entry point ----\n"
    "\n"
    "// Exactly one main, exactly this signature; the i32 result is the exit code.\n"
    "fn main() -> i32 {\n"
    "    let mut cursor: *u8 = 0 as *u8;     // no null literal: cast from 0\n"
    "    if cursor == (0 as *u8) {           // pointer equality, same pointee\n"
    "        cursor = FB;                    // read an immutable global\n"
    "    }\n"
    "    *cursor = 0x2A;                     // raw store through the pointer\n"
    "\n"
    "    poke(FB as u64 + 1, 0x41);          // call statement: result discarded\n"
    "    POKED = POKED + 1;                  // mutable global assignment\n"
    "\n"
    "    let cell: u8 = 9;\n"
    "    let p: *u8 = &cell;                 // address-of a local\n"
    "    clear_slot(&p);                     // &p is **u8; cell is 0 afterwards\n"
    "\n"
    "    let n: u32 = bit_count(0xF0F0);     // 8 set bits; literal fits u32\n"
    "    let s: u32 = sum_row(&MASK);        // &MASK is *[4]u8\n"
    "    let g: u8 = GRID[0][2];             // indexes are u64 (literals fit)\n"
    "    let c: i32 = clamp(-25);            // -10\n"
    "    let cd: u8 = cast_demo(70000);\n"
    "\n"
    "    let mut ok: bool = true;\n"
    "    while ok {                          // while over a bool binding\n"
    "        ok = false;                     // runs exactly once\n"
    "    }\n"
    "\n"
    "    // Eager &, ! on bool; parentheses are mandatory around comparisons.\n"
    "    let flags_ok: bool = (n == 8) & (s == 5) & (c == -10) & !(g != 3);\n"
    "\n"
    "    if flags_ok {\n"
    "        return 0;\n"
    "    } else {\n"
    "        return 1;\n"
    "    }\n"
    "}\n";

static void test_example(void)
{
    const Decl *d;
    const Block *main_body;
    const Stmt *st;
    const Expr *e;

    ck(parse(EXAMPLE) == 0, "example: the annotated §15 program parses");
    ck(PR->ndecls == 13, "example: 13 top-level items in source order");
    ck(PR->decls != NULL, "example: flat declaration list allocated");

    d = decl(0);   /* let FB: *u8 = 0xB8000 as *u8; */
    ck(d->kind == DE_LET && d->mut == 0 && d->span.line == 8 && d->span.col == 1,
       "example: FB span on line 8");
    ck(ty_ptr(d->u.let.ty) && ty_prim(d->u.let.ty->u.inner, PR_U8),
       "example: FB type *u8");
    ck(e_cast(d->u.let.init) && esp(d->u.let.init, 8, 15) &&
       e_int(d->u.let.init->u.cast.operand, 0xB8000, 0),
       "example: FB init is a cast from the hex literal");

    d = decl(1);
    ck(d->kind == DE_LET && d->mut == 1 && ty_prim(d->u.let.ty, PR_U64) &&
       e_int(d->u.let.init, 0, 0), "example: POKED is a mutable u64 global");

    d = decl(2);
    ck(ty_arr(d->u.let.ty, 4, 0) && ty_prim(d->u.let.ty->u.arr.elem, PR_U8) &&
       e_arr(d->u.let.init, 4) && e_int(&d->u.let.init->u.arr.elems[3], 8, 0),
       "example: MASK is [4]u8 with four elements");

    d = decl(3);
    ck(ty_arr(d->u.let.ty, 2, 0) && ty_arr(d->u.let.ty->u.arr.elem, 3, 0) &&
       e_arr(d->u.let.init, 2) && e_arr(&d->u.let.init->u.arr.elems[1], 3),
       "example: GRID is [2][3]u8 with nested array literals");

    d = decl(4);   /* fn poke */
    ck(d->kind == DE_FN && d->u.fn.nparams == 2 && d->u.fn.ret == NULL &&
       body_of(d)->nstmts == 3, "example: poke is void with two params");
    ck(ty_prim(d->u.fn.params[0].ty, PR_U64) && ty_prim(d->u.fn.params[1].ty, PR_U8),
       "example: poke param types");
    st = stmt(body_of(d), 0);
    ck(st->kind == ST_LET && ty_ptr(st->u.let.ty) && e_cast(st->u.let.init),
       "example: poke let p is a cast");
    st = stmt(body_of(d), 1);
    ck(st->kind == ST_ASSIGN && e_un(st->u.assign.target, U_DEREF) &&
       e_ident(st->u.assign.target->u.un.operand, "p"),
       "example: *p = byte derefs the target");
    ck(stmt(body_of(d), 2)->kind == ST_RETURN &&
       stmt(body_of(d), 2)->u.ret.value == NULL,
       "example: poke ends with a bare return");

    d = decl(5);   /* fn clear_slot(slot: **u8) */
    ck(ty_ptr(d->u.fn.params[0].ty) && ty_ptr(d->u.fn.params[0].ty->u.inner),
       "example: clear_slot takes **u8");
    st = stmt(body_of(d), 0);
    ck(e_un(st->u.assign.target, U_DEREF) &&
       e_un(st->u.assign.target->u.un.operand, U_DEREF),
       "example: **slot = 0 is a double deref target");

    d = decl(6);   /* fn bit_count */
    ck(d->u.fn.ret != NULL && ty_prim(d->u.fn.ret, PR_U32),
       "example: bit_count returns u32");
    st = stmt(body_of(d), 2);
    ck(st->kind == ST_WHILE && e_bin(st->u.wh.cond, B_NE) &&
       e_int(st->u.wh.cond->u.bin.rhs, 0, 0),
       "example: while v != 0 condition");
    ck(stmt(st->u.wh.body, 0)->kind == ST_ASSIGN &&
       e_bin(stmt(st->u.wh.body, 0)->u.assign.value, B_ADD) &&
       e_bin(stmt(st->u.wh.body, 0)->u.assign.value->u.bin.rhs, B_AND),
       "example: n = n + (v & 1) shape");

    d = decl(7);   /* fn scramble */
    st = stmt(body_of(d), 3);
    ck(st->kind == ST_LET && e_bin(st->u.let.init, B_OR) &&
       e_bin(st->u.let.init->u.bin.lhs, B_LT) &&
       e_bin(st->u.let.init->u.bin.rhs, B_GT),
       "example: (a < 0) | (b > 0) eager or");
    st = stmt(body_of(d), 4);
    ck(st->kind == ST_IF && st->u.ifsel.else_blk == NULL,
       "example: scramble's if has no else");
    st = stmt(body_of(d), 5);
    ck(e_bin(st->u.ret.value, B_ADD) && e_bin(st->u.ret.value->u.bin.lhs, B_SUB),
       "example: a - b + c is left-associative");

    d = decl(9);   /* fn clamp */
    st = stmt(body_of(d), 0);
    ck(st->kind == ST_IF && e_bin(st->u.ifsel.cond, B_LE) &&
       e_un(st->u.ifsel.cond->u.bin.rhs, U_NEG) &&
       e_int(st->u.ifsel.cond->u.bin.rhs->u.un.operand, 10, 0),
       "example: if x <= -10 has a negative constant");

    d = decl(11);  /* fn sum_row */
    ck(ty_ptr(d->u.fn.params[0].ty) &&
       ty_arr(d->u.fn.params[0].ty->u.inner, 4, 0),
       "example: sum_row takes *[4]u8");
    st = stmt(stmt(body_of(d), 2)->u.wh.body, 2);
    ck(st->kind == ST_ASSIGN && e_bin(st->u.assign.value, B_ADD) &&
       e_cast(st->u.assign.value->u.bin.rhs) &&
       e_index(st->u.assign.value->u.bin.rhs->u.cast.operand) &&
       e_un(st->u.assign.value->u.bin.rhs->u.cast.operand->u.idx.base, U_DEREF),
       "example: total = total + ((*row)[i] as u32) shape");

    d = decl(12);  /* fn main */
    main_body = body_of(d);
    ck(d->u.fn.ret != NULL && ty_prim(d->u.fn.ret, PR_I32) &&
       d->u.fn.nparams == 0 && main_body->nstmts == 17,
       "example: main has signature () -> i32 and 17 statements");

    st = stmt(main_body, 0);
    ck(st->kind == ST_LET && st->mut == 1 && ty_ptr(st->u.let.ty) &&
       e_cast(st->u.let.init), "example: let mut cursor with a cast init");

    st = stmt(main_body, 1);
    ck(st->kind == ST_IF && st->u.ifsel.else_blk == NULL &&
       e_bin(st->u.ifsel.cond, B_EQ) && e_cast(st->u.ifsel.cond->u.bin.rhs) &&
       ty_ptr(st->u.ifsel.cond->u.bin.rhs->u.cast.ty),
       "example: if cursor == (0 as *u8) has no else");

    e = stmt(main_body, 7)->u.call.args;   /* clear_slot(&p); */
    ck(stmt(main_body, 7)->kind == ST_CALL &&
       stmt(main_body, 7)->u.call.nargs == 1 && e_un(&e[0], U_ADDR),
       "example: clear_slot(&p) passes the address-of");

    e = stmt(main_body, 10)->u.let.init;   /* let g: u8 = GRID[0][2]; */
    ck(e_index(e) && e_index(e->u.idx.base) && e_ident(e->u.idx.base->u.idx.base, "GRID"),
       "example: GRID[0][2] is a chained index read");

    st = stmt(main_body, 14);
    ck(st->kind == ST_WHILE && stmt(st->u.wh.body, 0)->kind == ST_ASSIGN &&
       e_bool(stmt(st->u.wh.body, 0)->u.assign.value, 0),
       "example: while ok { ok = false; }");

    e = stmt(main_body, 15)->u.let.init;   /* let flags_ok: bool = ... */
    ck(e_bin(e, B_AND) && e_bin(e->u.bin.lhs, B_AND) &&
       e_un(e->u.bin.rhs, U_NOT) && e_bin(e->u.bin.rhs->u.un.operand, B_NE),
       "example: flags_ok chain ends in !(g != 3)");
    ck(e_bin(e->u.bin.lhs->u.bin.lhs, B_AND) &&
       e_bin(e->u.bin.lhs->u.bin.rhs, B_EQ) &&
       e_un(e->u.bin.lhs->u.bin.rhs->u.bin.rhs, U_NEG),
       "example: (n == 8) & (s == 5) & (c == -10) grouping");
}

int main(void)
{
    test_decls();
    test_types();
    test_structs();
    test_statements();
    test_lvalues();
    test_expressions_primary();
    test_size_of();
    test_unary_cast();
    test_precedence();
    test_const_init();
    test_spans();
    test_errors();
    test_sticky();
    test_limits();
    test_arena();
    test_example();
    return g_fail ? 1 : 0;
}
