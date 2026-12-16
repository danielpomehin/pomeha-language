/* sema_expr: type_struct_lit, type_array_lit. */

#include "sema_expr_priv.h"

const Type *type_struct_lit(Sema *sm, const Expr *e, const Type *want)
{
    Span sp = e->span;
    const SemaStruct *st;
    const Decl *d;
    u32 i;
    if (want == NULL || (st = as_struct(sm, want)) == NULL) {
        fail_static(sm, sp,
                    "struct literal is only allowed as an initializer");
        return NULL;
    }
    if (st->is_union) {
        /* the union reading of a { ... } literal (sema.h): one member
           entry at a whitelisted position */
        if (sema_check_union_lit(sm, e, st))
            return NULL;
        return want;
    }
    d = st->decl;
    if (!struct_lit_names(sm, st, e))
        return NULL;
    for (i = 0; i < e->u.slit.ninits; i++) {
        const FieldInit *fi = &e->u.slit.inits[i];
        const Field *f = &d->u.strct.fields[i];
        const Type *vt;
        u8 saved_pos = sm->lit_pos;
        if (is_union_type(sm, f->ty))
            sm->lit_pos = 3;   /* entry value of a union-typed field */
        vt = type_expr(sm, fi->val, f->ty);
        sm->lit_pos = saved_pos;
        if (vt == NULL)
            return NULL;
        if (!type_eq(sm, vt, f->ty)) {
            fail_expected(sm, fi->val->span, f->ty, vt);
            return NULL;
        }
    }
    return want;
}

const Type *type_array_lit(Sema *sm, const Expr *e, const Type *want)
{
    Span sp = e->span;
    u32 i;
    if (want == NULL || want->kind != TY_ARRAY) {
        fail_static(sm, sp,
                    "array literal is only allowed as an initializer");
        return NULL;
    }
    if (e->u.arr.nelems != want->u.arr.len) {
        fail_2u(sm, sp, "array literal has ", e->u.arr.nelems,
                " elements, expected ", want->u.arr.len);
        return NULL;
    }
    for (i = 0; i < e->u.arr.nelems; i++) {
        const Type *et;
        u8 saved_pos = sm->lit_pos;
        if (is_union_type(sm, want->u.arr.elem))
            sm->lit_pos = 2;   /* element of an array of union type */
        et = type_expr(sm, &e->u.arr.elems[i], want->u.arr.elem);
        sm->lit_pos = saved_pos;
        if (et == NULL)
            return NULL;
        if (!type_eq(sm, et, want->u.arr.elem)) {
            fail_expected(sm, e->u.arr.elems[i].span,
                          want->u.arr.elem, et);
            return NULL;
        }
    }
    return want;
}
