/* codegen_scan: ty_new, ty_prim, ty_ptr, field_view, slice_is, collect_tops, top_lookup, var_lookup, fn_by_name, glob_by_name. */

#include "codegen_scan_priv.h"

/* ---- derived type views (backend.md consumes types through the
   annotated AST of parser.h; no type information is written back) ---- */
CGTyS *ty_new(Codegen *g)
{
    if (cg.ntys >= CG_MAX_TYS) {
        fail(g, "type table exhausted");
        return NULL;
    }
    return &cg.tys[cg.ntys++];
}

const CGTyS *ty_prim(Codegen *g, int prim)
{
    static const struct { u32 w, a; u8 sign, is_bool; } pt[9] = {
        { 1, 1, 0, 1 },   /* PR_BOOL */
        { 1, 1, 1, 0 },   /* PR_I8   */
        { 2, 2, 1, 0 },   /* PR_I16  */
        { 4, 4, 1, 0 },   /* PR_I32  */
        { 8, 8, 1, 0 },   /* PR_I64  */
        { 1, 1, 0, 0 },   /* PR_U8   */
        { 2, 2, 0, 0 },   /* PR_U16  */
        { 4, 4, 0, 0 },   /* PR_U32  */
        { 8, 8, 0, 0 },   /* PR_U64  */
    };
    CGTyS *t = ty_new(g);
    if (!t) return NULL;
    t->t.kind = 0;
    t->t.prim = (u8)prim;
    t->t.sign = pt[prim].sign;
    t->t.is_bool = pt[prim].is_bool;
    t->t.is_union = 0;
    t->t.width = pt[prim].w;
    t->t.align = pt[prim].a;
    t->t.elem_size = 0;
    t->t.alen = 0;
    t->t.ast = NULL;
    t->t.sub = NULL;
    t->t.fields = NULL;
    t->t.nfields = 0;
    return t;
}

const CGTyS *ty_ptr(Codegen *g, const CGTyS *pointee)
{
    CGTyS *t = ty_new(g);
    if (!t) return NULL;
    t->t.kind = 1;
    t->t.prim = 0;
    t->t.sign = 0;
    t->t.is_bool = 0;
    t->t.is_union = 0;
    t->t.width = 8;
    t->t.align = 8;
    t->t.elem_size = 0;
    t->t.alen = 0;
    t->t.ast = NULL;
    t->t.sub = pointee;
    t->t.fields = NULL;
    t->t.nfields = 0;
    return t;
}

/* Field view of a struct by selector, or NULL. */
const CGField *field_view(Codegen *g, const CGTyS *st, Slice name)
{
    u32 i, j;
    for (i = 0; i < st->t.nfields; i++) {
        const CGField *f = &st->t.fields[i];
        if (f->name.len != name.len) continue;
        for (j = 0; j < name.len; j++)
            if (g->src[f->name.off + j] != g->src[name.off + j]) break;
        if (j == name.len) return f;
    }
    return NULL;
}

/* ---- name tables: two passes over Program (syntax.md §2), the same
   flat namespace sema validated; lookup is linear, deterministic ---- */
int slice_is(Codegen *g, Slice s, const char *lit)
{
    u32 n = 0, i;
    while (lit[n]) n++;
    if (s.len != n) return 0;
    for (i = 0; i < n; i++)
        if (g->src[s.off + i] != (u8)lit[i]) return 0;
    return 1;
}

int collect_tops(Codegen *g)
{
    const Program *p = g->prog;
    u32 i;
    cg.nfns = 0;
    cg.nglobs = 0;
    cg.nnames = 0;
    cg.nstructs = 0;
    cg.nfields = 0;
    /* pass 1a: struct memo rows first, so a struct type used before its
       declaration resolves (the namespace is order-independent, §2; the
       views themselves are built lazily by ty_of_ast) */
    for (i = 0; i < p->ndecls; i++) {
        const Decl *d = &p->decls[i];
        if (d->kind != DE_STRUCT)
            continue;
        if (cg.nnames >= CG_MAX_TOPS)
            return fail(g, "too many top-level declarations");
        cg.names[cg.nnames].name = d->u.strct.name;
        cg.names[cg.nnames].index = cg.nstructs;
        cg.names[cg.nnames].kind = 2;
        cg.nnames++;
        cg.structs[cg.nstructs].name = d->u.strct.name;
        cg.structs[cg.nstructs].decl = d;
        cg.structs[cg.nstructs].view = NULL;
        cg.structs[cg.nstructs].state = 0;
        cg.nstructs++;
    }
    /* pass 1b: functions and globals in source order */
    for (i = 0; i < p->ndecls; i++) {
        const Decl *d = &p->decls[i];
        if (d->kind == DE_STRUCT)
            continue;
        if (cg.nfns + cg.nglobs >= CG_MAX_TOPS)
            return fail(g, "too many top-level declarations");
        if (d->kind == DE_FN) {
            CGFn *f = &cg.fns[cg.nfns];
            f->name = d->u.fn.name;
            f->ret = d->u.fn.ret ? ty_of_ast(g, d->u.fn.ret) : NULL;
            if (g->err) return 1;
            f->params = d->u.fn.params;
            f->nparams = d->u.fn.nparams;
            if (cg_nptys + f->nparams > CG_MAX_PARAMS ||
                cg_nptys + f->nparams < cg_nptys)
                return fail(g, "too many parameters");
            f->ptys = &cg_pty_tbl[cg_nptys];
            {
                u32 pi;
                for (pi = 0; pi < f->nparams; pi++) {
                    f->ptys[pi] = ty_of_ast(g, f->params[pi].ty);
                    if (g->err) return 1;
                    cg_nptys++;
                }
            }
            /* labels 1..NF+NG are reserved in declaration order (see
               codegen_run); a global declared before this fn has already
               taken its slot, so the fn formula counts globals too */
            f->label = 1 + cg.nfns + cg.nglobs;
            f->decl = d;
            if (cg.nnames >= CG_MAX_TOPS)
                return fail(g, "too many top-level declarations");
            cg.names[cg.nnames].name = d->u.fn.name;
            cg.names[cg.nnames].index = cg.nfns;
            cg.names[cg.nnames].kind = 1;
            cg.nnames++;
            cg.nfns++;
        } else {
            CGGlob *gl = &cg.globs[cg.nglobs];
            gl->name = d->u.let.name;
            gl->ty = ty_of_ast(g, d->u.let.ty);
            if (g->err) return 1;
            gl->mut = d->mut;
            gl->label = 1 + cg.nfns + cg.nglobs;
            gl->size = gl->ty->t.width;
            gl->init = d->u.let.init;
            if (cg.nnames >= CG_MAX_TOPS)
                return fail(g, "too many top-level declarations");
            cg.names[cg.nnames].name = d->u.let.name;
            cg.names[cg.nnames].index = cg.nglobs;
            cg.names[cg.nnames].kind = 0;
            cg.nnames++;
            cg.nglobs++;
        }
    }
    return 0;
}

CGName *top_lookup(Codegen *g, Slice name)
{
    u32 i, j;
    for (i = 0; i < cg.nnames; i++) {
        CGName *n = &cg.names[i];
        if (n->name.len != name.len) continue;
        for (j = 0; j < name.len; j++)
            if (g->src[n->name.off + j] != g->src[name.off + j]) break;
        if (j == name.len) return n;
    }
    return NULL;
}

CGVar *var_lookup(Codegen *g, Slice name)
{
    u32 i, j;
    for (i = 0; i < cg.nvars; i++) {
        CGVar *v = &cg.vars[i];
        if (v->name.len != name.len) continue;
        for (j = 0; j < name.len; j++)
            if (g->src[v->name.off + j] != g->src[name.off + j]) break;
        if (j == name.len) return v;
    }
    return NULL;
}

CGFn *fn_by_name(Codegen *g, Slice name)
{
    CGName *n = top_lookup(g, name);
    if (!n || n->kind != 1) return NULL;
    return &cg.fns[n->index];
}

CGGlob *glob_by_name(Codegen *g, Slice name)
{
    CGName *n = top_lookup(g, name);
    if (!n || n->kind != 0) return NULL;
    return &cg.globs[n->index];
}
