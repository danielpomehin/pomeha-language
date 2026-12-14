/* sema_const.c — pomeha stage 3, compile-time constant evaluation
   (docs/syntax.md §8.6 L3).

   const_eval_raw folds every constant form the language defines (unary
   and binary operators, casts, size_of, parenthesization) through
   sema_big.c's unbounded arithmetic; const_eval is the checked entry that
   stops at the first non-constant operand, apply_const stores the folded
   value back as the expression's constant view. binop_name only feeds the
   diagnostics. */
#include <stddef.h>   /* NULL: freestanding header, no library functions */
#include "sema.h"
#include "sema_internal.h"


 const char *binop_name(u8 op)
{
    switch (op) {
    case B_ADD: return "+";
    case B_SUB: return "-";
    case B_MUL: return "*";
    case B_DIV: return "/";
    case B_MOD: return "%";
    case B_SHL: return "<<";
    case B_SHR: return ">>";
    case B_LT:  return "<";
    case B_LE:  return "<=";
    case B_GT:  return ">";
    case B_GE:  return ">=";
    case B_EQ:  return "==";
    case B_NE:  return "!=";
    case B_AND: return "&";
    case B_XOR: return "^";
    default:    return "|";
    }
}



static int const_eval_raw(Sema *sm, const Expr *e, CVal *out)
{
    Span sp = e->span;
    out->ty = NULL;
    out->is_bool = 0;
    switch (e->kind) {
    case EX_INT_LIT:
        if (e->int_of) {
            /* the magnitude is only known modulo 2^64 and fits no type
               (docs/ast.md §3.2): rejected wherever it appears */
            fail_fit(sm, sp, &T_U64, 1);
            return 1;
        }
        out->v = big_u64(sm, e->u.int_val, sp);
        return out->v == NULL;
    case EX_BOOL_LIT:
        out->v = big_u64(sm, e->u.bool_val, sp);
        out->is_bool = 1;
        return out->v == NULL;
    case EX_UNARY: {
        CVal cv;
        if (e->op != U_NEG && e->op != U_BNOT) {
            fail_static(sm, sp, "not a constant expression");
            return 1;
        }
        if (const_eval(sm, e->u.un.operand, &cv))
            return 1;
        if (cv.is_bool) {
            fail_op(sm, sp, "unary", e->op == U_NEG ? "-" : "~",
                    e->op == U_NEG ? " requires a signed integer"
                                   : " requires an integer");
            return 1;
        }
        if (e->op == U_NEG) {
            out->v = big_neg(sm, cv.v, sp);
            return out->v == NULL;
        }
        /* ~x = -x - 1 in unbounded two's complement */
        {
            Big *nv = big_neg(sm, cv.v, sp);
            Big *one;
            if (nv == NULL)
                return 1;
            one = big_u64(sm, 1, sp);
            if (one == NULL)
                return 1;
            out->v = big_sub(sm, nv, one, sp);
            return out->v == NULL;
        }
    }
    case EX_BINARY: {
        CVal lv, rv;
        if (!((e->op <= B_SHR) || (e->op >= B_AND))) {
            fail_static(sm, sp, "not a constant expression");
            return 1;
        }
        if (const_eval(sm, e->u.bin.lhs, &lv) ||
            const_eval(sm, e->u.bin.rhs, &rv))
            return 1;
        if (lv.is_bool != rv.is_bool) {
            fail_op(sm, sp, "operator", binop_name(e->op),
                    " requires two operands of the same type");
            return 1;
        }
        if (lv.is_bool) {
            if (e->op < B_AND) {
                fail_op(sm, sp, "operator", binop_name(e->op),
                        " requires integer operands");
                return 1;
            }
            out->v = big_bitop(sm, lv.v, rv.v,
                               e->op == B_AND ? 0 : e->op == B_OR ? 1 : 2, sp);
            out->is_bool = 1;
            return out->v == NULL;
        }
        switch (e->op) {
        case B_ADD:
            out->v = big_add(sm, lv.v, rv.v, sp);
            return out->v == NULL;
        case B_SUB:
            out->v = big_sub(sm, lv.v, rv.v, sp);
            return out->v == NULL;
        case B_MUL:
            out->v = big_mul(sm, lv.v, rv.v, sp);
            return out->v == NULL;
        case B_DIV:
        case B_MOD:
            if (big_is_zero(rv.v)) {
                fail_static(sm, sp, e->op == B_DIV ? "division by zero"
                                               : "modulo by zero");
                return 1;
            }
            out->v = big_divmod(sm, lv.v, rv.v, e->op == B_MOD, sp);
            return out->v == NULL;
        case B_SHL:
        case B_SHR:
            if (big_is_neg(rv.v)) {
                fail_static(sm, sp, "negative shift count");
                return 1;
            }
            if (rv.v->n > 2) {
                /* a count above u64 shifts everything out of any width */
                if (e->op == B_SHR) {
                    if (big_is_neg(lv.v)) {
                        out->v = big_u64(sm, 1, sp);
                        if (out->v == NULL)
                            return 1;
                        out->v->sign = -1;
                    } else {
                        out->v = big_u64(sm, 0, sp);
                        if (out->v == NULL)
                            return 1;
                    }
                    return 0;
                }
                fail_static(sm, sp, "constant expression too large");
                return 1;
            }
            {
                u64 cnt = (u64)rv.v->limbs[0];
                if (rv.v->n > 1)
                    cnt |= (u64)rv.v->limbs[1] << 32;
                out->v = e->op == B_SHL ? big_shl(sm, lv.v, cnt, sp)
                                        : big_shr(sm, lv.v, cnt, sp);
                return out->v == NULL;
            }
        default:
            out->v = big_bitop(sm, lv.v, rv.v,
                               e->op == B_AND ? 0 : e->op == B_OR ? 1 : 2, sp);
            return out->v == NULL;
        }
    }
    case EX_CAST: {
        CVal cv;
        const Type *tt = e->u.cast.ty;
        if (const_eval(sm, e->u.cast.operand, &cv))
            return 1;
        if (cv.is_bool) {
            fail_static(sm, sp, "cannot cast a bool");
            return 1;
        }
        if (!(tt->kind == TY_PTR ||
              (tt->kind == TY_PRIM && tt->prim != PR_BOOL))) {
            fail_static(sm, sp, "cast target must be an integer or pointer");
            return 1;
        }
        if (!check_type(sm, tt, sp, CTX_CAST))
            return 1;
        out->v = big_cast(sm, cv.v, tt, sp);
        out->ty = tt;
        return out->v == NULL;
    }
    case EX_ARRAY_LIT:
        fail_static(sm, sp, "array literal is only allowed as an initializer");
        return 1;
    default:
        fail_static(sm, sp, "not a constant expression");
        return 1;
    }
}



/* Every intermediate value of a constant expression must stay inside the
   512-bit two's-complement range of stage 4's folder (codegen.c): the
   host-side arithmetic here is unbounded, so the limit is enforced per node
   and reported at the offending expression, never discovered later as a
   position-less stage-4 failure (docs/syntax.md section 8.6). */
 int const_eval(Sema *sm, const Expr *e, CVal *out)
{
    if (const_eval_raw(sm, e, out))
        return 1;
    if (!out->is_bool && out->v != NULL && out->v->n > 0 &&
        mag_bits(out->v->limbs, out->v->n) >= 512) {
        fail_static(sm, e->span, "constant expression exceeds 512 bits");
        return 1;
    }
    return 0;
}



/* Give a constant its type in a position expecting `want` (NULL when the
   position has no expected type). A cast-typed constant already has its
   type and must match exactly (typed values never convert); a bool
   constant is bool; an untyped integer constant must fit `want`, or i64
   when nothing is expected (syntax.md §8.6 L1, L3, L4). */
 const Type *apply_const(Sema *sm, const Expr *e, CVal cv,
                               const Type *want)
{
    Span sp = e->span;
    int literal = e->kind == EX_INT_LIT;
    if (cv.is_bool) {
        if (want != NULL && !type_eq(sm, want, &T_BOOL)) {
            fail_expected(sm, sp, want, &T_BOOL);
            return NULL;
        }
        return want != NULL ? want : &T_BOOL;
    }
    if (cv.ty != NULL) {
        if (want != NULL && !type_eq(sm, cv.ty, want)) {
            fail_expected(sm, sp, want, cv.ty);
            return NULL;
        }
        return want != NULL ? want : cv.ty;
    }
    if (want != NULL && is_int_prim(want)) {
        if (!big_fits_prim(sm, cv.v, want, sp)) {
            if (sm->err)
                return NULL;
            fail_fit(sm, sp, want, literal);
            return NULL;
        }
        return want;
    }
    if (want != NULL) {
        fail_expected_str(sm, sp, want,
                          literal ? "integer literal" : "integer constant");
        return NULL;
    }
    if (!big_fits_prim(sm, cv.v, &T_I64, sp)) {
        if (sm->err)
            return NULL;
        fail_fit(sm, sp, &T_I64, literal);
        return NULL;
    }
    return &T_I64;
}



/* Is e a constant of the §6.3 subset? Parentheses left no node, so the
   tree shape is the whole story. */
 int all_const(const Expr *e)
{
    switch (e->kind) {
    case EX_INT_LIT:
    case EX_BOOL_LIT:
        return 1;
    case EX_UNARY:
        return (e->op == U_NEG || e->op == U_BNOT) &&
               all_const(e->u.un.operand);
    case EX_BINARY:
        return ((e->op <= B_SHR) || (e->op >= B_AND)) &&
               all_const(e->u.bin.lhs) && all_const(e->u.bin.rhs);
    case EX_CAST:
        return all_const(e->u.cast.operand);
    default:
        return 0;
    }
}
