/* sema_expr: type_expr. */

#include "sema_expr_priv.h"

/* Type one expression; returns its type, or NULL after recording the
   first error. `want` is the expected type of literal positions
   (syntax.md §8.6 L1: initializer, assignment right side, argument,
   return value, array index, array element) and is NULL elsewhere;
   typed values never take it (L1 applies to literal constants only). */
const Type *type_expr(Sema *sm, const Expr *e, const Type *want)
{
    Span sp = e->span;
    if (sm->err)
        return NULL;
    /* a constant subexpression folds unbounded first and then takes its
       type from the expected type of its position (syntax.md §8.6 L3);
       array literals are typed against their expected element shapes */
    if (all_const(e)) {
        CVal cv;
        if (const_eval(sm, e, &cv))
            return NULL;
        return apply_const(sm, e, cv, want);
    }
    switch (e->kind) {
    case EX_IDENT:
        return type_ident(sm, e);
    case EX_FIELD:
        return type_field(sm, e);
    case EX_STRUCT_LIT:
        return type_struct_lit(sm, e, want);
    case EX_ARRAY_LIT:
        return type_array_lit(sm, e, want);
    case EX_INDEX:
        return type_index(sm, e);
    case EX_CALL:
        return type_call(sm, e);
    case EX_UNARY:
        return type_unary(sm, e);
    case EX_CAST:
        return type_cast(sm, e);
    case EX_BINARY:
        return type_binary(sm, e);
    case EX_SIZE_OF: {
        if (sema_check_size_of(sm, e))
            return NULL;
        return &T_U64;
    }
    default:
        fail_static(sm, sp, "not an expression");
        return NULL;
    }
}
