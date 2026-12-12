/* sema_stmt: walk_stmt. */

#include "sema_stmt_priv.h"

void walk_stmt(Sema *sm, const Stmt *st)
{
    Span sp = st->span;
    switch (st->kind) {
    case ST_LET: {
        const Type *it;
        if (loc_exists(sm, st->u.let.name) || sm_top_lookup(sm, st->u.let.name)) {
            fail_named(sm, sp, "duplicate name '", st->u.let.name, "'");
            return;
        }
        /* the construct name is reserved (syntax.md §8.8): size_of is
           not a keyword, but no binding may take it — not a local */
        if (name_is(sm->src, st->u.let.name, "size_of")) {
            fail_named(sm, sp, "'", st->u.let.name, "' is a reserved name");
            return;
        }
        if (!check_type(sm, st->u.let.ty, sp, CTX_LET))
            return;
        /* composites are storage, not values (syntax.md §4.6, §4.7, §10):
           an array binding takes an array literal, a struct or union
           binding a full literal — never a value read of another composite */
        if ((st->u.let.ty->kind == TY_ARRAY &&
             st->u.let.init->kind != EX_ARRAY_LIT) ||
            (as_struct(sm, st->u.let.ty) &&
             st->u.let.init->kind != EX_STRUCT_LIT)) {
            fail_static(sm, st->u.let.init->span,
                        "composites are storage, not values");
            return;
        }
        {
            u8 saved_pos = sm->lit_pos;
            if (is_union_type(sm, st->u.let.ty))
                sm->lit_pos = 1;   /* initializer of a union-typed binding */
            it = type_expr(sm, st->u.let.init, st->u.let.ty);
            sm->lit_pos = saved_pos;
        }
        if (it == NULL)
            return;
        if (!type_eq(sm, it, st->u.let.ty)) {
            fail_expected(sm, st->u.let.init->span, st->u.let.ty, it);
            return;
        }
        {
            if (!loc_declare(sm, st->u.let.name, st->u.let.ty, st->mut, sp))
                return;
        }
        return;
    }
    case ST_ASSIGN: {
        const Expr *target = st->u.assign.target;
        const Type *tt;
        const Type *vt;
        const SemaStruct *ts;
        if (target->kind == EX_IDENT) {
            SemaLoc *l = loc_lookup(sm, target->u.name);
            SemaTop *t;
            if (l != NULL) {
                if (!l->mut) {
                    fail_named(sm, target->span, "cannot assign to immutable '",
                               target->u.name, "'");
                    return;
                }
                tt = l->ty;
            } else if ((t = sm_top_lookup(sm, target->u.name)) != NULL) {
                if (t->decl->kind == DE_FN) {
                    fail_named(sm, target->span, "'", target->u.name,
                               "' is a function, not a value");
                    return;
                }
                if (t->decl->kind == DE_STRUCT) {
                    fail_named(sm, target->span, "'", target->u.name,
                               "' is a struct, not a value");
                    return;
                }
                if (!t->decl->mut) {
                    fail_named(sm, target->span, "cannot assign to immutable '",
                               target->u.name, "'");
                    return;
                }
                tt = t->decl->u.let.ty;
            } else {
                fail_named(sm, target->span, "undeclared name '",
                           target->u.name, "'");
                return;
            }
            if (tt->kind == TY_ARRAY) {
                fail_static(sm, target->span, "arrays cannot be assigned");
                return;
            }
            if (as_struct(sm, tt)) {
                fail_static(sm, target->span, "structs cannot be assigned");
                return;
            }
        } else {
            /* an index chain rooted at a name, a field chain, or a chain
               through a dereference: assignment is allowed to mut bindings
               and through pointers (syntax.md §5, §7.2) */
            const Expr *root = target;
            while (root->kind == EX_INDEX || root->kind == EX_FIELD)
                root = root->u.idx.base;
            if (root->kind == EX_IDENT) {
                SemaLoc *l = loc_lookup(sm, root->u.name);
                SemaTop *t;
                if (l != NULL) {
                    if (!l->mut) {
                        fail_named(sm, root->span, "cannot assign to immutable '",
                                   root->u.name, "'");
                        return;
                    }
                } else if ((t = sm_top_lookup(sm, root->u.name)) != NULL) {
                    if (t->decl->kind == DE_FN) {
                        fail_named(sm, root->span, "'", root->u.name,
                                   "' is a function, not a value");
                        return;
                    }
                    if (t->decl->kind == DE_STRUCT) {
                        fail_named(sm, root->span, "'", root->u.name,
                                   "' is a struct, not a value");
                        return;
                    }
                    if (!t->decl->mut) {
                        fail_named(sm, root->span, "cannot assign to immutable '",
                                   root->u.name, "'");
                        return;
                    }
                } else {
                    fail_named(sm, root->span, "undeclared name '",
                               root->u.name, "'");
                    return;
                }
            }
            /* a deref chain such as **p or *a[i]: through pointers */
            tt = type_expr(sm, target, NULL);
            if (tt == NULL)
                return;
            if (tt->kind == TY_ARRAY) {
                fail_static(sm, target->span, "arrays cannot be assigned");
                return;
            }
            /* composites are storage, not values (syntax.md §4.6, §4.7):
               a whole-composite target is rejected, except a member
               access whose type is a union — that member assign is a
               legal form (sema.h), and its value forms are checked
               against the member's type below */
            ts = as_struct(sm, tt);
            if (ts != NULL &&
                !(target->kind == EX_FIELD && ts->is_union)) {
                fail_static(sm, target->span, "structs cannot be assigned");
                return;
            }
        }
        vt = type_expr(sm, st->u.assign.value, tt);
        if (vt == NULL)
            return;
        /* no whole-composite value is assignable (sema.h union rules) */
        if (as_struct(sm, tt) != NULL && as_struct(sm, vt) != NULL) {
            fail_static(sm, st->u.assign.value->span,
                        "structs cannot be assigned");
            return;
        }
        if (!type_eq(sm, vt, tt)) {
            fail_expected(sm, st->u.assign.value->span, tt, vt);
            return;
        }
        return;
    }
    case ST_IF: {
        const Type *ct = type_expr(sm, st->u.ifsel.cond, NULL);
        if (ct == NULL)
            return;
        if (!type_eq(sm, ct, &T_BOOL)) {
            fail_static(sm, st->u.ifsel.cond->span, "condition must be bool");
            return;
        }
        walk_block(sm, st->u.ifsel.then_blk);
        if (sm->err)
            return;
        if (st->u.ifsel.else_blk != NULL)
            walk_block(sm, st->u.ifsel.else_blk);
        return;
    }
    case ST_WHILE: {
        const Type *ct = type_expr(sm, st->u.wh.cond, NULL);
        u8 saved_loop;
        if (ct == NULL)
            return;
        if (!type_eq(sm, ct, &T_BOOL)) {
            fail_static(sm, st->u.wh.cond->span, "condition must be bool");
            return;
        }
        saved_loop = sm->in_loop;
        sm->in_loop = 1;
        walk_block(sm, st->u.wh.body);
        sm->in_loop = saved_loop;
        return;
    }
    case ST_RETURN:
        if (st->u.ret.value != NULL) {
            const Type *vt;
            if (sm->fn_ret == NULL) {
                fail_static(sm, sp, "void function cannot return a value");
                return;
            }
            vt = type_expr(sm, st->u.ret.value, sm->fn_ret);
            if (vt == NULL)
                return;
            if (as_struct(sm, vt)) {
                fail_static(sm, st->u.ret.value->span,
                            "structs cannot be returned");
                return;
            }
            if (!type_eq(sm, vt, sm->fn_ret)) {
                fail_expected(sm, st->u.ret.value->span, sm->fn_ret, vt);
                return;
            }
        } else if (sm->fn_ret != NULL) {
            fail_static(sm, sp, "return without a value in a non-void function");
        }
        return;
    case ST_BREAK:
        if (!sm->in_loop)
            fail_static(sm, sp, "break outside a loop");
        return;
    case ST_CONTINUE:
        if (!sm->in_loop)
            fail_static(sm, sp, "continue outside a loop");
        return;
    default: {   /* ST_CALL */
        SemaTop *t = sm_top_lookup(sm, st->u.call.name);
        const Decl *fn;
        u32 i;
        if (t == NULL) {
            fail_named(sm, sp, "undeclared name '", st->u.call.name, "'");
            return;
        }
        if (t->decl->kind == DE_LET) {
            fail_named(sm, sp, "'", st->u.call.name, "' is not a function");
            return;
        }
        if (t->decl->kind == DE_STRUCT) {
            fail_named(sm, sp, "'", st->u.call.name, "' is not a function");
            return;
        }
        fn = t->decl;
        if (st->u.call.nargs != fn->u.fn.nparams) {
            fail_2u(sm, sp, "expected ", fn->u.fn.nparams,
                    " arguments, found ", st->u.call.nargs);
            return;
        }
        for (i = 0; i < st->u.call.nargs; i++) {
            const Type *pt = fn->u.fn.params[i].ty;
            const Type *at = type_expr(sm, &st->u.call.args[i], pt);
            if (at == NULL)
                return;
            if (as_struct(sm, at)) {
                fail_static(sm, st->u.call.args[i].span,
                            "structs cannot be passed as arguments");
                return;
            }
            if (!type_eq(sm, at, pt)) {
                fail_expected(sm, st->u.call.args[i].span, pt, at);
                return;
            }
        }
        return;
    }
    }
}
