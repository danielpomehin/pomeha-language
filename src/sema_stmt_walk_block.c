/* sema_stmt: walk_block, term_stmt, term_block, check_global_init, walk_decl. */

#include "sema_stmt_priv.h"

void walk_block(Sema *sm, const Block *b)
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

int term_stmt(const Stmt *s)
{
    if (s->kind == ST_RETURN)
        return 1;
    if (s->kind == ST_IF && s->u.ifsel.else_blk != NULL)
        return term_block(s->u.ifsel.then_blk) &&
               term_block(s->u.ifsel.else_blk);
    return 0;
}

int term_block(const Block *b)
{
    return b->nstmts > 0 && term_stmt(&b->stmts[b->nstmts - 1]);
}

/* Global initializer: the declared type and the constant initializer
   must agree exactly (syntax.md §5, §6.3): an array global takes
   exactly N constant elements of its element type, a scalar global
   takes one constant that fits, a pointer global's constant must
   be a cast to that pointer type, and a struct or union global takes
   a full literal whose leaf values are constants (docs/ast.md §8). */
void check_global_init(Sema *sm, const Type *ty, const Expr *init,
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
