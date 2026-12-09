/* sema_expr.c — pomeha stage 3, the expression typing rules
   (docs/syntax.md §8: bindings, casts, calls, member access, array
   indexing, assignment compatibility).

   type_expr is the single entry: it checks one expression against an
   optional expected type, records lvalue forms, resolves composites
   through check_type's layout rows, folds constants through
   sema_const.c and reports the span of the construct that failed
   (docs/ast.md §4). The sticky first-error model applies: after err is
   set, later checks keep the first diagnostic. */
#include <stddef.h>   /* NULL: freestanding header, no library functions */
#include "sema.h"
#include "sema_internal.h"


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
    case EX_IDENT: {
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
    case EX_FIELD: {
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
    case EX_STRUCT_LIT: {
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
    case EX_ARRAY_LIT: {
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
    case EX_INDEX: {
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
    case EX_CALL: {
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
    case EX_UNARY: {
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
    case EX_CAST: {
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
    case EX_BINARY: {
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
