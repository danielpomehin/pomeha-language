/* codegen_scan: scan_call, init_budget, scan_block, scan_stmt. */

#include "codegen_scan_priv.h"

void scan_call(Codegen *g, const Expr *e)
{
    u32 i;
    if (e->kind != EX_CALL) {
        if (e->kind == EX_UNARY) { scan_call(g, e->u.un.operand); return; }
        if (e->kind == EX_CAST) { scan_call(g, e->u.cast.operand); return; }
        if (e->kind == EX_FIELD) { scan_call(g, e->u.fld.base); return; }
        if (e->kind == EX_BINARY) {
            scan_call(g, e->u.bin.lhs);
            scan_call(g, e->u.bin.rhs);
            return;
        }
        if (e->kind == EX_INDEX) {
            scan_call(g, e->u.idx.base);
            scan_call(g, e->u.idx.index);
            return;
        }
        if (e->kind == EX_ARRAY_LIT) {
            for (i = 0; i < e->u.arr.nelems; i++) scan_call(g, &e->u.arr.elems[i]);
            return;
        }
        if (e->kind == EX_STRUCT_LIT) {
            for (i = 0; i < e->u.slit.ninits; i++) scan_call(g, e->u.slit.inits[i].val);
            return;
        }
        return;
    }
    {
        /* A callee declared 'fn builtin' (Decl.is_builtin, T75) is a
           register-only call: all seven u64 arguments land in registers
           (docs/backend.md §3.1), so it plans no stack slot, no home
           space and no stack-adjustment budget — the outgoing-call
           contribution is 0 at any argument count. The syscall number
           (argument 0) is just another argument to the scan; which
           register each argument takes is the emission's concern (T77).
           Non-builtin callees keep the existing classification. */
        CGFn *f = e->u.call.callee->kind == EX_IDENT
                      ? fn_by_name(g, e->u.call.callee->u.name) : NULL;
        u32 ob = (f && f->decl->is_builtin)
                     ? 0 : call_out_bytes(g->tgt, e->u.call.nargs);
        if (ob > cg.outbytes) cg.outbytes = ob;
        if (e->u.call.nargs > CG_MAX_ARGS) {
            fail(g, "too many call arguments");
            return;
        }
        for (i = 0; i < e->u.call.nargs; i++) scan_call(g, &e->u.call.args[i]);
    }
}

/* slot budget of one initializer member: members are emitted sequentially
   into the binding's storage, so the budget is the max of one member
   emission; a nested struct literal or array-of-struct literal recurses
   into its own members (the same rule the emission applies), a scalar
   counts its gen_expr_slot span as usual */
u32 init_budget(Codegen *g, const Expr *e, const CGTyS *t)
{
    u32 n = 0, i;
    if (t->t.kind == 3) {
        if (t->t.is_union) {
            /* union literal: the checker guarantees exactly one FieldInit
               entry (codegen.h §union emission); the budget is the member
               value's own emission, recursing into nested composite
               literals the same way the struct path does */
            const CGField *m;
            if (!e || e->kind != EX_STRUCT_LIT)
                return fail(g, "internal: union binding without union literal"), 0;
            if (e->u.slit.ninits != 1)
                return fail(g, "internal: union literal member count mismatch"), 0;
            m = field_view(g, t, e->u.slit.inits[0].name);
            if (!m)
                return fail(g, "internal: unknown field in checked program"), 0;
            return init_budget(g, e->u.slit.inits[0].val, m->ty);
        }
        if (!e || e->kind != EX_STRUCT_LIT)
            return fail(g, "internal: struct binding without struct literal"), 0;
        if (e->u.slit.ninits != t->t.nfields)
            return fail(g, "internal: struct literal field count mismatch"), 0;
        for (i = 0; i < t->t.nfields; i++) {
            u32 es = init_budget(g, e->u.slit.inits[i].val, t->t.fields[i].ty);
            if (es > n) n = es;
        }
        return n;
    }
    if (t->t.kind == 2) {
        if (!e || e->kind != EX_ARRAY_LIT)
            return fail(g, "internal: array binding without array literal"), 0;
        if (e->u.arr.nelems != t->t.alen)
            return fail(g, "internal: array literal length mismatch"), 0;
        for (i = 0; i < e->u.arr.nelems; i++) {
            u32 es = init_budget(g, &e->u.arr.elems[i], t->t.sub);
            if (es > n) n = es;
        }
        return n;
    }
    return is_foldable(e) ? 0 : expr_size(g, e);
}

int scan_block(Codegen *g, const Block *b, u32 *temps)
{
    u32 i;
    for (i = 0; i < b->nstmts; i++)
        if (scan_stmt(g, &b->stmts[i], temps)) return 1;
    return 0;
}

int scan_stmt(Codegen *g, const Stmt *st, u32 *temps)
{
    u32 t, i;
    switch (st->kind) {
    case ST_LET: {
        const CGTyS *ty = ty_of_ast(g, st->u.let.ty);
        CGVar *v;
        u32 sz;
        if (g->err) return 1;
        if (cg.nvars >= CG_MAX_VARS) return fail(g, "too many locals");
        if (cg.varbytes + ty->t.width < cg.varbytes ||
            align_to(cg.varbytes, ty->t.align) + ty->t.width > CG_VAR_BYTES)
            return fail(g, "frame too large");
        cg.varbytes = align_to(cg.varbytes, ty->t.align);
        v = &cg.vars[cg.nvars++];
        v->name = st->u.let.name;
        v->ty = ty;
        v->off = cg.varbytes;
        sz = align_to(ty->t.width, 8);
        v->size = sz;
        cg.varbytes += sz;
        if (ty->t.kind == 2 && (!st->u.let.init || st->u.let.init->kind != EX_ARRAY_LIT))
            return fail(g, "internal: array binding without array literal");
        if (ty->t.kind == 3 && (!st->u.let.init || st->u.let.init->kind != EX_STRUCT_LIT))
            return fail(g, "internal: struct binding without struct literal");
        if (ty->t.kind == 3 && ty->t.is_union) {
            /* union literal: exactly one member (codegen.h §union
               emission); the member expression may contain calls, so it
               takes the ordinary call scan like a scalar initializer, and
               the slot budget is the member value's own */
            scan_call(g, st->u.let.init->u.slit.inits[0].val);
            t = init_budget(g, st->u.let.init, ty);
            if (t > *temps) *temps = t;
            return 0;
        }
        if (ty->t.kind == 3) {
            /* field values are emitted sequentially into the binding's
               storage; the slot budget is the max of one member emission,
               recursing into nested struct literals and array-of-struct
               literals (like array elements) */
            if (st->u.let.init->u.slit.ninits != ty->t.nfields)
                return fail(g, "internal: struct literal field count mismatch");
            scan_call(g, st->u.let.init);   /* calls inside member values */
            for (i = 0; i < ty->t.nfields; i++) {
                u32 es = init_budget(g, st->u.let.init->u.slit.inits[i].val,
                                     ty->t.fields[i].ty);
                if (es > *temps) *temps = es;
            }
            return 0;
        }
        if (st->u.let.init && st->u.let.init->kind == EX_ARRAY_LIT) {
            scan_call(g, st->u.let.init);   /* calls inside element values */
            for (i = 0; i < st->u.let.init->u.arr.nelems; i++) {
                u32 es = init_budget(g, &st->u.let.init->u.arr.elems[i],
                                     ty->t.sub);
                if (es > *temps) *temps = es;   /* elements are sequential */
            }
        } else if (st->u.let.init) {
            scan_call(g, st->u.let.init);
            t = is_foldable(st->u.let.init) ? 0 : expr_size(g, st->u.let.init);
            if (t > *temps) *temps = t;
        }
        return 0;
    }
    case ST_ASSIGN:
        scan_call(g, st->u.assign.target);
        scan_call(g, st->u.assign.value);
        t = expr_size(g, st->u.assign.value) + lvalue_size(g, st->u.assign.target) + 2;
        if (t > *temps) *temps = t;
        return 0;
    case ST_IF: {
        u32 bt = 0, et = 0;
        scan_call(g, st->u.ifsel.cond);
        t = expr_size(g, st->u.ifsel.cond) + 1;
        if (scan_block(g, st->u.ifsel.then_blk, &bt)) return 1;
        if (st->u.ifsel.else_blk && scan_block(g, st->u.ifsel.else_blk, &et)) return 1;
        if (bt > t) t = bt;
        if (et > t) t = et;
        if (t > *temps) *temps = t;
        return 0;
    }
    case ST_WHILE: {
        u32 bt = 0;
        scan_call(g, st->u.wh.cond);
        t = expr_size(g, st->u.wh.cond) + 1;
        if (scan_block(g, st->u.wh.body, &bt)) return 1;
        if (bt > t) t = bt;
        if (t > *temps) *temps = t;
        return 0;
    }
    case ST_RETURN:
        if (st->u.ret.value) {
            scan_call(g, st->u.ret.value);
            t = expr_size(g, st->u.ret.value) + 1;
            if (t > *temps) *temps = t;
        }
        return 0;
    case ST_CALL: {
        CGFn *f = fn_by_name(g, st->u.call.name);
        u32 ob;
        if (!f) return fail(g, "internal: call of unknown function");
        if (st->u.call.nargs > CG_MAX_ARGS) return fail(g, "too many call arguments");
        /* builtin callee (Decl.is_builtin, T75): register-only, outgoing
           call contribution 0 — no stack slot, no home space, no
           stack-adjustment budget, the rule scan_call applies; non-builtin
           calls keep the existing classification */
        ob = f->decl->is_builtin ? 0 : call_out_bytes(g->tgt, st->u.call.nargs);
        if (ob > cg.outbytes) cg.outbytes = ob;
        t = 1;
        for (i = 0; i < st->u.call.nargs; i++) {
            scan_call(g, &st->u.call.args[i]);
            t += is_foldable(&st->u.call.args[i]) ? 1
                 : expr_size(g, &st->u.call.args[i]);
        }
        if (t > *temps) *temps = t;
        return 0;
    }
    case ST_BREAK:
    case ST_CONTINUE:
        return 0;
    }
    return fail(g, "internal: invalid statement node");
}
