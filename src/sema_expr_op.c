/* sema_expr: type_unary, type_binary. */

#include "sema_expr_priv.h"

const Type *type_unary(Sema *sm, const Expr *e)
{
    Span sp = e->span;
    const Type *t;
    switch (e->op) {
    case U_NEG:
        t = type_expr(sm, e->u.un.operand, NULL);
        if (t == NULL)
            return NULL;
        if (!is_int_prim(t) || !is_signed_prim(t)) {
            fail_op(sm, sp, "unary", "-",
                    " requires a signed integer");
            return NULL;
        }
        return t;
    case U_BNOT:
        t = type_expr(sm, e->u.un.operand, NULL);
        if (t == NULL)
            return NULL;
        if (!is_int_prim(t)) {
            fail_op(sm, sp, "unary", "~", " requires an integer");
            return NULL;
        }
        return t;
    case U_NOT:
        t = type_expr(sm, e->u.un.operand, NULL);
        if (t == NULL)
            return NULL;
        if (!type_eq(sm, t, &T_BOOL)) {
            fail_op(sm, sp, "unary", "!", " requires bool");
            return NULL;
        }
        return &T_BOOL;
    case U_DEREF:
        t = type_expr(sm, e->u.un.operand, NULL);
        if (t == NULL)
            return NULL;
        if (t->kind != TY_PTR) {
            fail_static(sm, sp, "unary '*' requires a pointer");
            return NULL;
        }
        return t->u.inner;
    default:   /* U_ADDR */
        if (!lvalue_form(e->u.un.operand)) {
            fail_static(sm, sp, "operand of '&' must be an lvalue");
            return NULL;
        }
        t = type_expr(sm, e->u.un.operand, NULL);
        if (t == NULL)
            return NULL;
        return mk_ptr(sm, t, sp);
    }
}

const Type *type_binary(Sema *sm, const Expr *e)
{
    Span sp = e->span;
    int lc = all_const(e->u.bin.lhs);
    int rc = all_const(e->u.bin.rhs);
    const Type *lt;
    const Type *rt;
    if (rc) {
        /* the typed neighbor fixes a constant operand's type (L2) */
        CVal cv;
        lt = type_expr(sm, e->u.bin.lhs, NULL);
        if (lt == NULL)
            return NULL;
        if (const_eval(sm, e->u.bin.rhs, &cv))
            return NULL;
        rt = apply_const(sm, e->u.bin.rhs, cv, lt);
    } else if (lc) {
        CVal cv;
        rt = type_expr(sm, e->u.bin.rhs, NULL);
        if (rt == NULL)
            return NULL;
        if (const_eval(sm, e->u.bin.lhs, &cv))
            return NULL;
        lt = apply_const(sm, e->u.bin.lhs, cv, rt);
    } else {
        lt = type_expr(sm, e->u.bin.lhs, NULL);
        if (lt == NULL)
            return NULL;
        rt = type_expr(sm, e->u.bin.rhs, NULL);
        if (rt == NULL)
            return NULL;
    }
    if (lt == NULL || rt == NULL)
        return NULL;
    /* operator typing, syntax.md §8.2 */
    if (e->op <= B_SHR) {
        if (!is_int_prim(lt) || !is_int_prim(rt)) {
            fail_op(sm, sp, "operator", binop_name(e->op),
                    " requires integer operands");
            return NULL;
        }
        if (!type_eq(sm, lt, rt)) {
            fail_op(sm, sp, "operator", binop_name(e->op),
                    " requires two operands of the same type");
            return NULL;
        }
        return lt;
    }
    if (e->op <= B_GE) {
        /* < <= > >=: two integer operands of the same type */
        if (!is_int_prim(lt) || !is_int_prim(rt)) {
            fail_op(sm, sp, "operator", binop_name(e->op),
                    " requires integer operands");
            return NULL;
        }
        if (!type_eq(sm, lt, rt)) {
            fail_op(sm, sp, "operator", binop_name(e->op),
                    " requires two operands of the same type");
            return NULL;
        }
        return &T_BOOL;
    }
    /* == !=: both integer, both bool, or both pointer with the same
       pointee type — in every case the same type on both sides */
    if (e->op <= B_NE) {
        if (!type_eq(sm, lt, rt)) {
            fail_op(sm, sp, "operator", binop_name(e->op),
                    " requires two operands of the same type");
            return NULL;
        }
        return &T_BOOL;
    }
    /* & ^ |: same type, integer or bool */
    if ((!is_int_prim(lt) && !type_eq(sm, lt, &T_BOOL)) ||
        (!is_int_prim(rt) && !type_eq(sm, rt, &T_BOOL))) {
        fail_op(sm, sp, "operator", binop_name(e->op),
                " requires integer or bool operands");
        return NULL;
    }
    if (!type_eq(sm, lt, rt)) {
        fail_op(sm, sp, "operator", binop_name(e->op),
                " requires two operands of the same type");
        return NULL;
    }
    return lt;
}
