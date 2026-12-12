/* sema_expr: type_call, type_cast. */

#include "sema_expr_priv.h"

const Type *type_call(Sema *sm, const Expr *e)
{
    Span sp = e->span;
    const Expr *callee = e->u.call.callee;
    SemaTop *t;
    const Decl *fn;
    u32 i;
    if (callee->kind != EX_IDENT) {
        fail_static(sm, sp, "only a function name can be called");
        return NULL;
    }
    if (loc_lookup(sm, callee->u.name) != NULL) {
        fail_named(sm, callee->span, "'", callee->u.name,
                   "' is not a function");
        return NULL;
    }
    t = sm_top_lookup(sm, callee->u.name);
    if (t == NULL) {
        fail_named(sm, callee->span, "undeclared name '",
                   callee->u.name, "'");
        return NULL;
    }
    if (t->decl->kind == DE_LET) {
        fail_named(sm, callee->span, "'", callee->u.name,
                   "' is not a function");
        return NULL;
    }
    if (t->decl->kind == DE_STRUCT) {
        fail_named(sm, callee->span, "'", callee->u.name,
                   "' is not a function");
        return NULL;
    }
    fn = t->decl;
    if (fn->u.fn.ret == NULL) {
        fail_static(sm, sp, "void function used in an expression");
        return NULL;
    }
    if (e->u.call.nargs != fn->u.fn.nparams) {
        fail_2u(sm, sp, "expected ", fn->u.fn.nparams,
                " arguments, found ", e->u.call.nargs);
        return NULL;
    }
    for (i = 0; i < e->u.call.nargs; i++) {
        const Type *pt = fn->u.fn.params[i].ty;
        const Type *at = type_expr(sm, &e->u.call.args[i], pt);
        if (at == NULL)
            return NULL;
        if (as_struct(sm, at)) {
            fail_static(sm, e->u.call.args[i].span,
                        "structs cannot be passed as arguments");
            return NULL;
        }
        if (!type_eq(sm, at, pt)) {
            fail_expected(sm, e->u.call.args[i].span, pt, at);
            return NULL;
        }
    }
    return fn->u.fn.ret;
}

const Type *type_cast(Sema *sm, const Expr *e)
{
    Span sp = e->span;
    const Type *tt = e->u.cast.ty;
    const Type *ot;
    if (!(tt->kind == TY_PTR ||
          (tt->kind == TY_PRIM && tt->prim != PR_BOOL))) {
        fail_static(sm, sp, "cast target must be an integer or pointer");
        return NULL;
    }
    if (!check_type(sm, tt, sp, CTX_CAST))
        return NULL;
    ot = type_expr(sm, e->u.cast.operand, NULL);
    if (ot == NULL)
        return NULL;
    if (type_eq(sm, ot, &T_BOOL)) {
        fail_static(sm, sp, "cannot cast a bool");
        return NULL;
    }
    if (ot->kind == TY_ARRAY || ot->kind == TY_NAMED) {
        fail_static(sm, sp, "cast operand must be an integer or pointer");
        return NULL;
    }
    return tt;
}
