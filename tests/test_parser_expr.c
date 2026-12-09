/* test_parser_expr.c — host unit tests for the stage 2 expression
   grammar (own main, no test framework). Covers the §8.1 precedence
   ladder, primary forms, unary and casts, calls and arguments, array and
   struct literals, size_of (§8.8) forms and positions, the
   const-initializer subset: AST shape, spans and the sticky stop. */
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



static int e_field(const Expr *e)
{
    return e && e->kind == EX_FIELD;
}



static int fld_named(const Expr *e, const char *s)
{
    return e_field(e) && e->u.fld.name.len == strlen(s) &&
           memcmp(SRC + e->u.fld.name.off, s, strlen(s)) == 0;
}



/* ---- size_of (docs/syntax.md v0.4 §8.8) ---- */

static int e_size_of(const Expr *e)
{
    return e && e->kind == EX_SIZE_OF;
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

int main(void)
{
    test_expressions_primary();
    test_size_of();
    test_unary_cast();
    test_precedence();
    test_const_init();
    return g_fail ? 1 : 0;
}
