/* sema_expr: type_ident, type_field, type_index. */

#include "sema_expr_priv.h"

const Type *type_ident(Sema *sm, const Expr *e)
{
    Span sp = e->span;
    SemaLoc *l = loc_lookup(sm, e->u.name);
    SemaTop *t;
    if (l != NULL)
        return l->ty;
    t = sm_top_lookup(sm, e->u.name);
    if (t == NULL) {
        fail_named(sm, sp, "undeclared name '", e->u.name, "'");
        return NULL;
    }
    if (t->decl->kind == DE_FN) {
        fail_named(sm, sp, "'", e->u.name,
                   "' is a function, not a value");
        return NULL;
    }
    if (t->decl->kind == DE_STRUCT) {
        fail_named(sm, sp, "'", e->u.name,
                   "' is a struct, not a value");
        return NULL;
    }
    return t->decl->u.let.ty;
}

const Type *type_field(Sema *sm, const Expr *e)
{
    Span sp = e->span;
    const Type *bt = type_expr(sm, e->u.fld.base, NULL);
    const SemaStruct *st;
    const Decl *d;
    u32 i;
    if (bt == NULL)
        return NULL;
    st = as_struct(sm, bt);
    if (st == NULL) {
        /* pointers are not implicitly dereferenced (syntax.md §4.6,
           §9): write (*p).f */
        fail_static(sm, sp, "field access requires a struct");
        return NULL;
    }
    if (st->is_union) {
        const SemaMember *m = sema_check_union_member(sm, e, st);
        return m != NULL ? m->ty : NULL;
    }
    d = st->decl;
    for (i = 0; i < d->u.strct.nfields; i++)
        if (slice_eq(sm->src, d->u.strct.fields[i].name, e->u.fld.name))
            return d->u.strct.fields[i].ty;
    fail_named(sm, sp, "unknown field '", e->u.fld.name, "'");
    return NULL;
}

const Type *type_index(Sema *sm, const Expr *e)
{
    Span sp = e->span;
    const Type *bt = type_expr(sm, e->u.idx.base, NULL);
    const Type *it;
    if (bt == NULL)
        return NULL;
    if (bt->kind != TY_ARRAY) {
        fail_static(sm, sp, "indexing requires an array");
        return NULL;
    }
    it = type_expr(sm, e->u.idx.index, &T_U64);
    if (it == NULL)
        return NULL;
    if (!type_eq(sm, it, &T_U64)) {
        fail_expected(sm, e->u.idx.index->span, &T_U64, it);
        return NULL;
    }
    return bt->u.arr.elem;
}
