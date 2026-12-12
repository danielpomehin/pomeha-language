/* test_codegen: ck, byte_at, rd32, rd16, rd64, soff, sl, test_codegen_ty_prim, test_codegen_ty_ptr, ty_array, ty_named, ex, e_int, e_ident, e_bin, e_un, e_cast, e_.... */

#include "suite.h"

int g_fail = 0;

void ck(int ok, const char *name)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fail++;
    }
}

int byte_at(const u8 *buf, u32 off, u8 v)
{
    return buf && buf[off] == v;
}

u32 rd32(const u8 *p)
{
    return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}

u16 rd16(const u8 *p)
{
    return (u16)((u16)p[0] | (u16)p[1] << 8);
}

u64 rd64(const u8 *p)
{
    return rd32(p) | (u64)rd32(p + 4) << 32;
}

Expr  exprs[POOL];

u32 n_exprs;

Stmt  stmts[POOL];

u32 n_stmts;

Block blocks[POOL];

u32 n_blocks;

Param params[POOL];

u32 n_params;

Field fields[POOL];

u32 n_fields;

FieldInit finits[POOL];

u32 n_finits;

Decl  decls[POOL];

u32 n_decls;

Type  types[POOL];

u32 n_types;

const u8 *t_src;  /* current program source */

u32 soff(const char *pat, u32 rel)   /* name slice from the source */
{
    const char *p = strstr((const char *)t_src, pat);
    if (!p) return 0;
    return (u32)(p - (const char *)t_src) + rel;
}

Slice sl(const char *pat, u32 rel, u32 len)
{
    Slice s;
    s.off = soff(pat, rel);
    s.len = len;
    return s;
}

Type *test_codegen_ty_prim(int prim)
{
    Type *t = &types[n_types++];
    memset(t, 0, sizeof *t);
    t->kind = TY_PRIM;
    t->prim = (u8)prim;
    return t;
}

Type *test_codegen_ty_ptr(Type *inner)
{
    Type *t = &types[n_types++];
    memset(t, 0, sizeof *t);
    t->kind = TY_PTR;
    t->u.inner = inner;
    return t;
}

Type *ty_array(u64 len, Type *elem)
{
    Type *t = &types[n_types++];
    memset(t, 0, sizeof *t);
    t->kind = TY_ARRAY;
    t->u.arr.len = len;
    t->u.arr.elem = elem;
    return t;
}

Type *ty_named(const char *pat, u32 rel, u32 len)
{
    Type *t = &types[n_types++];
    memset(t, 0, sizeof *t);
    t->kind = TY_NAMED;
    t->u.name = sl(pat, rel, len);
    return t;
}

Expr *ex(int kind)
{
    Expr *e = &exprs[n_exprs++];
    memset(e, 0, sizeof *e);
    e->kind = (u8)kind;
    return e;
}

Expr *e_int(u64 v)
{
    Expr *e = ex(EX_INT_LIT);
    e->u.int_val = v;
    return e;
}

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

Expr *e_un(int op, Expr *x)
{
    Expr *e = ex(EX_UNARY);
    e->op = (u8)op;
    e->u.un.operand = x;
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

Expr *e_call(const char *pat, u32 rel, u32 len, Expr **args, u32 n)
{
    Expr *e = ex(EX_CALL);
    u32 i;
    e->u.call.callee = ex(EX_IDENT);
    e->u.call.callee->u.name = sl(pat, rel, len);
    e->u.call.nargs = n;
    if (n) {
        for (i = 0; i < n; i++) exprs[n_exprs++] = *args[i];
        e->u.call.args = &exprs[n_exprs - n];
    } else {
        e->u.call.args = NULL;
    }
    return e;
}

Expr *e_index(Expr *b, Expr *i)
{
    Expr *e = ex(EX_INDEX);
    e->u.idx.base = b;
    e->u.idx.index = i;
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
