/* sema_stmt.c — pomeha stage 3, statement walking (docs/syntax.md §6:
   statements, §7: termination).

   walk_stmt dispatches one statement, walk_block one block; term_stmt/
   term_block implement the termination rules every function body must
   satisfy; check_global_init checks a global initializer against its
   declared type; walk_decl walks one declaration (locals with their
   initializers, globals, functions) and is the stage's pass-2 driver from
   sema_run. */
#include <stddef.h>   /* NULL: freestanding header, no library functions */
#include "sema.h"
#include "sema_internal.h"


/* ---------------- statements ---------------- */

static void walk_block(Sema *sm, const Block *b);



static void walk_stmt(Sema *sm, const Stmt *st)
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



static void walk_block(Sema *sm, const Block *b)
{
    u32 saved = sm->nloc;   /* names of this block end with the block */
    u32 i;
    for (i = 0; i < b->nstmts; i++) {
        if (sm->err)
            break;
        walk_stmt(sm, &b->stmts[i]);
    }
    sm->nloc = saved;
}



/* ---------------- declarations ---------------- */

/* Structural termination (syntax.md §6.2): a block is terminated when
   its last statement is a return, or an if with an else whose blocks
   are both terminated. A while never terminates. No reachability
   analysis; unreachable code is allowed. */
static int term_block(const Block *b);



static int term_stmt(const Stmt *s)
{
    if (s->kind == ST_RETURN)
        return 1;
    if (s->kind == ST_IF && s->u.ifsel.else_blk != NULL)
        return term_block(s->u.ifsel.then_blk) &&
               term_block(s->u.ifsel.else_blk);
    return 0;
}



static int term_block(const Block *b)
{
    return b->nstmts > 0 && term_stmt(&b->stmts[b->nstmts - 1]);
}



/* Global initializer: the declared type and the constant initializer
   must agree exactly (syntax.md §5, §6.3): an array global takes
   exactly N constant elements of its element type, a scalar global
   takes one constant that fits, a pointer global's constant must
   be a cast to that pointer type, and a struct or union global takes
   a full literal whose leaf values are constants (docs/ast.md §8). */
static void check_global_init(Sema *sm, const Type *ty, const Expr *init,
                              Span sp)
{
    u32 i;
    if (sm->err)
        return;
    if (as_struct(sm, ty)) {
        const SemaStruct *st = as_struct(sm, ty);
        u32 k;
        if (init->kind != EX_STRUCT_LIT) {
            /* route a non-literal initializer through the constant rules:
               the mismatch reads "expected Point, found integer literal" */
            CVal cv;
            if (const_eval(sm, init, &cv))
                return;
            apply_const(sm, init, cv, ty);
            return;
        }
        if (st->is_union) {
            /* a union global takes the one-entry literal (sema.h); the
               entry value is a constant initializer of the member's type */
            const SemaMember *m = union_lit_member(sm, st, init);
            u8 saved_pos;
            if (m == NULL)
                return;
            saved_pos = sm->lit_pos;
            if (is_union_type(sm, m->ty))
                sm->lit_pos = 3;
            check_global_init(sm, m->ty, init->u.slit.inits[0].val,
                              init->u.slit.inits[0].val->span);
            sm->lit_pos = saved_pos;
            return;
        }
        if (!struct_lit_names(sm, st, init))
            return;
        for (k = 0; k < init->u.slit.ninits; k++) {
            u8 saved_pos = sm->lit_pos;
            if (is_union_type(sm, st->decl->u.strct.fields[k].ty))
                sm->lit_pos = 3;
            check_global_init(sm, st->decl->u.strct.fields[k].ty,
                              init->u.slit.inits[k].val,
                              init->u.slit.inits[k].val->span);
            sm->lit_pos = saved_pos;
        }
        return;
    }
    if (ty->kind == TY_ARRAY) {
        if (init->kind != EX_ARRAY_LIT) {
            CVal cv;
            if (const_eval(sm, init, &cv))
                return;
            apply_const(sm, init, cv, ty);
            return;
        }
        if (init->u.arr.nelems != ty->u.arr.len) {
            fail_2u(sm, init->span, "array literal has ", init->u.arr.nelems,
                    " elements, expected ", ty->u.arr.len);
            return;
        }
        for (i = 0; i < init->u.arr.nelems; i++) {
            u8 saved_pos = sm->lit_pos;
            if (is_union_type(sm, ty->u.arr.elem))
                sm->lit_pos = 2;
            check_global_init(sm, ty->u.arr.elem, &init->u.arr.elems[i],
                              init->u.arr.elems[i].span);
            sm->lit_pos = saved_pos;
        }
        return;
    }
    if (init->kind == EX_ARRAY_LIT) {
        fail_static(sm, sp, "array literal is only allowed as an initializer");
        return;
    }
    {
        CVal cv;
        if (const_eval(sm, init, &cv))
            return;
        apply_const(sm, init, cv, ty);
    }
}



 void walk_decl(Sema *sm, const Decl *d)
{
    Span sp = d->span;
    if (sm->err)
        return;
    if (d->kind == DE_STRUCT) {
        SemaStruct *st = struct_lookup(sm, d->u.strct.name);
        if (st == NULL)
            return;   /* unreachable: pass 1 registered every top name */
        if (st->is_union)
            sema_check_union_decl(sm, st);
        else
            struct_layout(sm, st, sp);
        return;
    }
    if (d->kind == DE_LET) {
        u8 saved_pos;
        if (!check_type(sm, d->u.let.ty, sp, CTX_LET))
            return;
        saved_pos = sm->lit_pos;
        if (is_union_type(sm, d->u.let.ty))
            sm->lit_pos = 1;   /* initializer of a union-typed binding */
        check_global_init(sm, d->u.let.ty, d->u.let.init, sp);
        sm->lit_pos = saved_pos;
        return;
    }
    /* fn: parameters first, then the result type, then the body */
    {
        u32 i;
        sm->nloc = sm->loc_base;
        sm->nloc_all = sm->loc_base;
        for (i = 0; i < d->u.fn.nparams; i++) {
            const Param *p = &d->u.fn.params[i];
            if (loc_exists(sm, p->name) || sm_top_lookup(sm, p->name)) {
                /* parameters carry no span of their own: the report is
                   at the fn token (docs/ast.md §4) */
                fail_named(sm, sp, "duplicate name '", p->name, "'");
                return;
            }
            /* reserved construct name (syntax.md §8.8), same span rule */
            if (name_is(sm->src, p->name, "size_of")) {
                fail_named(sm, sp, "'", p->name, "' is a reserved name");
                return;
            }
            if (!check_type(sm, p->ty, sp, CTX_PARAM))
                return;
            if (!loc_declare(sm, p->name, p->ty, 0, sp))
                return;   /* parameters are immutable (syntax.md §5) */
        }
        if (d->u.fn.ret != NULL && !check_type(sm, d->u.fn.ret, sp, CTX_RET))
            return;
        sm->fn_ret = d->u.fn.ret;
        walk_block(sm, d->u.fn.body);
        if (sm->err)
            return;
        if (!term_block(d->u.fn.body))
            fail_static(sm, sp, "function body is not terminated");
    }
}
