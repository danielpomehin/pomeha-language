/* test_parser_union: check, ck, parse, decl, body_of, stmt, expr_of, stmt_of, type_of, e_int, e_bool, e_ident, e_un, e_index, e_arr, e_struct, e_field, fld_named, esp, .... */

#include "suite.h"

int g_fail = 0;

void check(int ok, const char *name)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fail++;
    }
}

void ck(int ok, const char *name)
{
    check(ok, name);
}

Parser P;

const Program *PR;

const char *SRC;  /* source of the current run, for slice checks */

/* Parse the whole string: 0 = clean run, 1 = first error recorded. */
int parse(const char *src)
{
    SRC = src;
    parser_init(&P, 0, (const u8 *)src, (u32)strlen(src));
    PR = parser_run(&P);
    return PR ? 0 : 1;
}

const Decl *decl(int i)
{
    return &PR->decls[i];
}

const Block *body_of(const Decl *d)
{
    return d->u.fn.body;
}

const Stmt *stmt(const Block *b, int i)
{
    return &b->stmts[i];
}

/* Parse "fn f() -> u64 { return EXPR; }" and return the return value. */
const Expr *expr_of(const char *inner)
{
    static char buf[4096];
    sprintf(buf, "fn f() -> u64 { return %s; }", inner);
    if (parse(buf) != 0)
        return NULL;
    return stmt(body_of(decl(0)), 0)->u.ret.value;
}

/* Parse "fn f() { STMT }" and return the statement. */
const Stmt *stmt_of(const char *inner)
{
    static char buf[4096];
    sprintf(buf, "fn f() { %s }", inner);
    if (parse(buf) != 0)
        return NULL;
    return stmt(body_of(decl(0)), 0);
}

/* Parse "fn f(p: TYPE) {}" and return the parameter type. */
const Type *type_of(const char *ty)
{
    static char buf[4096];
    sprintf(buf, "fn f(p: %s) {}", ty);
    if (parse(buf) != 0)
        return NULL;
    return decl(0)->u.fn.params[0].ty;
}

/* ---- expression / type inspection helpers ---- */
int e_int(const Expr *e, u64 v, int of)
{
    return e && e->kind == EX_INT_LIT && e->u.int_val == v && e->int_of == (u8)of;
}

int e_bool(const Expr *e, int v)
{
    return e && e->kind == EX_BOOL_LIT && e->u.bool_val == (u8)v;
}

int e_ident(const Expr *e, const char *s)
{
    return e && e->kind == EX_IDENT && e->u.name.len == strlen(s) &&
           memcmp(SRC + e->u.name.off, s, strlen(s)) == 0;
}

int e_un(const Expr *e, int op)
{
    return e && e->kind == EX_UNARY && e->op == (u8)op;
}

int e_index(const Expr *e)
{
    return e && e->kind == EX_INDEX;
}

int e_arr(const Expr *e, u32 n)
{
    return e && e->kind == EX_ARRAY_LIT && e->u.arr.nelems == n;
}

int e_struct(const Expr *e, u32 n)
{
    return e && e->kind == EX_STRUCT_LIT && e->u.slit.ninits == n;
}

int e_field(const Expr *e)
{
    return e && e->kind == EX_FIELD;
}

int fld_named(const Expr *e, const char *s)
{
    return e_field(e) && e->u.fld.name.len == strlen(s) &&
           memcmp(SRC + e->u.fld.name.off, s, strlen(s)) == 0;
}

int esp(const Expr *e, u32 line, u32 col)
{
    return e && e->span.file == 0 && e->span.line == line && e->span.col == col;
}

int test_parser_union_ty_prim(const Type *t, int prim)
{
    return t && t->kind == TY_PRIM && t->prim == (u8)prim;
}

int test_parser_union_ty_ptr(const Type *t)
{
    return t && t->kind == TY_PTR;
}

int ty_arr(const Type *t, u64 len, int of)
{
    return t && t->kind == TY_ARRAY && t->u.arr.len == len && t->int_of == (u8)of;
}

int ty_named(const Type *t)
{
    return t && t->kind == TY_NAMED;
}

/* Compare a source slice with a string. */
int sl_eq(Slice s, const char *t)
{
    return s.len == strlen(t) && memcmp(SRC + s.off, t, s.len) == 0;
}

/* Locate needle in src (NULL needle = the end-of-file position) and report
   its 1-based line and byte column, the way the lexer tracks positions. */
void pos_of(const char *src, const char *needle, u32 *line, u32 *col)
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

u32 sl(const char *src, const char *needle)
{
    u32 l, c;
    pos_of(src, needle, &l, &c);
    return l;
}

u32 sc(const char *src, const char *needle)
{
    u32 l, c;
    pos_of(src, needle, &l, &c);
    return c;
}

void err_at(const char *src, const char *needle, const char *msg,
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
