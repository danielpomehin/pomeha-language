/* test_codegen_align: e_ident, e_bin, e_cast, e_size_of, e_field, e_array, finit, e_struct, fld, d_struct, d_union, st_let, st_assign, st_ret, blk, d_fn, d_let, prog, re.... */

#include "suite.h"

Expr *e_ident(const char *pat, u32 rel, u32 len)
{
    Expr *e = ex(EX_IDENT);
    e->u.name = sl(pat, rel, len);
    return e;
}

Expr *e_bin(int op, Expr *l, Expr *r)
{
    Expr *e = ex(EX_BINARY);
    e->op = (u8)op;
    e->u.bin.lhs = l;
    e->u.bin.rhs = r;
    return e;
}

Expr *e_cast(Type *t, Expr *x)
{
    Expr *e = ex(EX_CAST);
    e->u.cast.ty = t;
    e->u.cast.operand = x;
    return e;
}

/* size_of(T): no runtime code, one folded u64 constant (syntax.md §8.8) */
Expr *e_size_of(Type *t)
{
    Expr *e = ex(EX_SIZE_OF);
    e->u.size_of.ty = t;
    return e;
}

Expr *e_field(Expr *base, const char *pat, u32 rel, u32 len)
{
    Expr *e = ex(EX_FIELD);
    e->u.fld.base = base;
    e->u.fld.name = sl(pat, rel, len);
    return e;
}

Expr *e_array(Expr **elems, u32 n)
{
    Expr *e = ex(EX_ARRAY_LIT);
    u32 i;
    e->u.arr.nelems = n;
    if (n) {
        for (i = 0; i < n; i++) exprs[n_exprs++] = *elems[i];
        e->u.arr.elems = &exprs[n_exprs - n];
    } else {
        e->u.arr.elems = NULL;
    }
    return e;
}

FieldInit *finit(const char *pat, u32 rel, u32 len, Expr *val)
{
    FieldInit *f = &finits[n_finits++];
    f->name = sl(pat, rel, len);
    f->val = val;
    return f;
}

Expr *e_struct(FieldInit *list, u32 n)
{
    Expr *e = ex(EX_STRUCT_LIT);
    u32 i;
    e->u.slit.ninits = n;
    if (n) {
        for (i = 0; i < n; i++) finits[n_finits++] = list[i];
        e->u.slit.inits = &finits[n_finits - n];
    } else {
        e->u.slit.inits = NULL;
    }
    return e;
}

Field *fld(const char *pat, u32 rel, u32 len, Type *t)
{
    Field *f = &fields[n_fields++];
    f->name = sl(pat, rel, len);
    f->ty = t;
    return f;
}

Decl *d_struct(const char *pat, u32 rel, u32 len, Field *flist, u32 nf)
{
    Decl *d = &decls[n_decls++];
    memset(d, 0, sizeof *d);
    d->kind = DE_STRUCT;
    d->u.strct.name = sl(pat, rel, len);
    d->u.strct.fields = nf ? flist : NULL;
    d->u.strct.nfields = nf;
    return d;
}

/* union declaration: DE_STRUCT with is_union = 1 (ast.md §7.1) */
Decl *d_union(const char *pat, u32 rel, u32 len, Field *flist, u32 nf)
{
    Decl *d = d_struct(pat, rel, len, flist, nf);
    d->is_union = 1;
    return d;
}

Stmt *st_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init,
                    int mut)
{
    Stmt *s = &stmts[n_stmts++];
    memset(s, 0, sizeof *s);
    s->kind = ST_LET;
    s->mut = (u8)mut;
    s->u.let.name = sl(pat, rel, len);
    s->u.let.ty = t;
    s->u.let.init = init;
    return s;
}

Stmt *st_assign(Expr *target, Expr *value)
{
    Stmt *s = &stmts[n_stmts++];
    memset(s, 0, sizeof *s);
    s->kind = ST_ASSIGN;
    s->u.assign.target = target;
    s->u.assign.value = value;
    return s;
}

Stmt *st_ret(Expr *v)
{
    Stmt *s = &stmts[n_stmts++];
    memset(s, 0, sizeof *s);
    s->kind = ST_RETURN;
    s->u.ret.value = v;
    return s;
}

Block *blk(Stmt **list, u32 n)
{
    Block *b = &blocks[n_blocks++];
    u32 i;
    b->nstmts = n;
    if (n) {
        for (i = 0; i < n; i++) stmts[n_stmts++] = *list[i];
        b->stmts = &stmts[n_stmts - n];
    } else {
        b->stmts = NULL;
    }
    return b;
}

Decl *d_fn(const char *pat, u32 rel, u32 len, Type *ret,
                  Param *plist, u32 np, Block *body)
{
    Decl *d = &decls[n_decls++];
    memset(d, 0, sizeof *d);
    d->kind = DE_FN;
    d->u.fn.name = sl(pat, rel, len);
    d->u.fn.ret = ret;
    d->u.fn.params = np ? plist : NULL;
    d->u.fn.nparams = np;
    d->u.fn.body = body;
    return d;
}

Decl *d_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init,
                   int mut)
{
    Decl *d = &decls[n_decls++];
    memset(d, 0, sizeof *d);
    d->kind = DE_LET;
    d->mut = (u8)mut;
    d->u.let.name = sl(pat, rel, len);
    d->u.let.ty = t;
    d->u.let.init = init;
    return d;
}

const Program *prog(Decl **list, u32 n)
{
    static Program p;
    static Decl pd[POOL];
    u32 i;
    for (i = 0; i < n; i++) pd[i] = *list[i];
    p.decls = n ? pd : NULL;
    p.ndecls = n;
    return &p;
}

void reset_pool(void)
{
    n_exprs = n_stmts = n_blocks = n_fields = n_finits = 0;
    n_decls = n_types = 0;
}
