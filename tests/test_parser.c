/* test_parser.c — host unit tests for the stage 2 declarations and
   statements (own main, explicit assertions, no test framework, C11
   standard headers only, zero dependencies). Covers the declaration and
   statement grammar of docs/syntax.md v0.4: top-level forms, types,
   structs (shapes and literals), statements and blocks, the lvalue rule;
   AST shape per docs/ast.md, node spans, arena use. The expression
   ladder lives in test_parser_expr.c, error reporting and limits in
   test_parser_errors.c. */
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


static const char *SRC;

   /* source of the current run, for slice checks */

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

int main(void)
{
    test_decls();
    test_types();
    test_structs();
    test_statements();
    test_lvalues();
    return g_fail ? 1 : 0;
}
