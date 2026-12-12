/* sema_expr.c — pomeha stage 3, the expression typing rules
   (docs/syntax.md §8: bindings, casts, calls, member access, array
   indexing, assignment compatibility).

   type_expr is the single entry: it checks one expression against an
   optional expected type, records lvalue forms, resolves composites
   through check_type's layout rows, folds constants through
   sema_const.c and reports the span of the construct that failed
   (docs/ast.md §4). The sticky first-error model applies: after err is
   set, later checks keep the first diagnostic. */

#ifndef POMEHA_SEMA_EXPR_PRIV_H
#define POMEHA_SEMA_EXPR_PRIV_H

#include <stddef.h>   /* NULL: freestanding header, no library functions */

#include "sema.h"

#include "sema_internal.h"

const Type *type_expr(Sema *sm, const Expr *e, const Type *want);

const Type *type_ident(Sema *sm, const Expr *e);
const Type *type_field(Sema *sm, const Expr *e);
const Type *type_struct_lit(Sema *sm, const Expr *e, const Type *want);
const Type *type_array_lit(Sema *sm, const Expr *e, const Type *want);
const Type *type_index(Sema *sm, const Expr *e);
const Type *type_call(Sema *sm, const Expr *e);
const Type *type_unary(Sema *sm, const Expr *e);
const Type *type_cast(Sema *sm, const Expr *e);
const Type *type_binary(Sema *sm, const Expr *e);

#endif
