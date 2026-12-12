/* codegen_stmt: gen_stmt, gen_block, emit_fn. */

#include "codegen_stmt_priv.h"

/* 1 when the expression subtree contains a call. Only a call can order
   its effects against the assignment's store (docs/syntax.md §8.3), so
   only a call under the target's address can make the emission order
   observable. Literal nodes cannot appear in an lvalue and size_of
   folds at compile time, so the walk covers the node kinds an lvalue
   can contain. */
static int expr_has_call(const Expr *e)
{
    if (!e) return 0;
    switch (e->kind) {
    case EX_CALL: return 1;
    case EX_FIELD: return expr_has_call(e->u.fld.base);
    case EX_INDEX: return expr_has_call(e->u.idx.base) ||
                          expr_has_call(e->u.idx.index);
    case EX_UNARY: return expr_has_call(e->u.un.operand);
    case EX_CAST: return expr_has_call(e->u.cast.operand);
    default: return 0;
    }
}

int gen_stmt(Codegen *g, const Stmt *st)
{
    switch (st->kind) {
    case ST_LET: {
        CGVar *v = var_lookup(g, st->u.let.name);
        if (!v) return fail(g, "internal: unknown local");
        if (v->ty->t.kind == 2) {
            /* array literal into the binding's storage (syntax.md §10):
               one value per element; struct elements recurse
               member-by-member into the element's own bytes */
            const Expr *init = st->u.let.init;
            if (!init || init->kind != EX_ARRAY_LIT)
                return fail(g, "internal: array binding without array literal");
            if (init->u.arr.nelems != v->ty->t.alen)
                return fail(g, "internal: array literal length mismatch");
            if (gen_member_init(g, init, v->ty, v->off)) return 1;
        } else if (v->ty->t.kind == 3) {
            /* struct literal into the binding's storage: one store per
               scalar field, at the field's own width and offset (syntax.md
               §4.6); nested struct literals and array-of-struct literals
               recurse member-by-member into the member's own bytes */
            const Expr *init = st->u.let.init;
            if (!init || init->kind != EX_STRUCT_LIT)
                return fail(g, "internal: struct binding without struct literal");
            if (v->ty->t.is_union ?
                    init->u.slit.ninits != 1 :
                    init->u.slit.ninits != v->ty->t.nfields)
                return fail(g, v->ty->t.is_union
                            ? "internal: union literal member count mismatch"
                            : "internal: struct literal field count mismatch");
            if (gen_member_init(g, init, v->ty, v->off)) return 1;
        } else {
            if (gen_value_reg(g, st->u.let.init, v->ty, RG_RAX, 0)) return 1;
            mov_mr(g, RG_RSP, (s32)v->off, RG_RAX, 8);
        }
        return 0;
    }
    case ST_ASSIGN: {
        const CGTyS *t = expr_type(g, st->u.assign.target, NULL);
        CGVar *v;
        CGGlob *gl;
        if (!t) return 1;
        /* pinned order: target address first, then the right side, then
           the store. Only a call under the target's address can make the
           order observable, so only such a target takes the early path;
           every other target keeps the previous sequence below — the
           right side first, then the store (syntax.md §8.3) — which is
           the byte-identical output the task pins for programs without
           side effects in the target or the right-hand side, and the
           expectation test_codegen_align puts on its byte patterns
           (o.i.x = 4, m.b = 6, d.t.x = 7). The address register stays
           untouched from its lea to the store. */
        if (st->u.assign.target->kind != EX_IDENT &&
            expr_has_call(st->u.assign.target)) {
            if (gen_addr(g, st->u.assign.target, RG_RCX, 0)) return 1;
            if (gen_value_reg(g, st->u.assign.value, t, RG_RAX, 0)) return 1;
            mov_mr(g, RG_RCX, 0, RG_RAX, t->t.width);
            return 0;
        }
        /* the right side first, then the store (syntax.md §8.3) */
        if (gen_value_reg(g, st->u.assign.value, t, RG_RAX, 0)) return 1;
        if (st->u.assign.target->kind == EX_IDENT) {
            v = var_lookup(g, st->u.assign.target->u.name);
            if (v) { mov_mr(g, RG_RSP, (s32)v->off, RG_RAX, t->t.width); return 0; }
            gl = glob_by_name(g, st->u.assign.target->u.name);
            if (gl) {
                rip_access(g, RG_RAX, gl->label, t->t.width, EXT_NONE, 1);
                return 0;
            }
            return fail(g, "internal: unknown name in checked program");
        }
        if (gen_addr(g, st->u.assign.target, RG_RCX, 0)) return 1;
        mov_mr(g, RG_RCX, 0, RG_RAX, t->t.width);
        return 0;
    }
    case ST_IF: {
        u32 l_else = new_label(g);
        u32 l_end = new_label(g);
        if (gen_value_reg(g, st->u.ifsel.cond, NULL, RG_RAX, 0)) return 1;
        test_rr(g, RG_RAX, RG_RAX);
        jcc32(g, CC_E, st->u.ifsel.else_blk ? l_else : l_end);
        if (gen_block(g, st->u.ifsel.then_blk)) return 1;
        if (st->u.ifsel.else_blk) {
            jmp32(g, l_end);
            def_label(g, l_else, SEC_TEXT, TOFF(g));
            if (gen_block(g, st->u.ifsel.else_blk)) return 1;
        }
        def_label(g, l_end, SEC_TEXT, TOFF(g));
        return 0;
    }
    case ST_WHILE: {
        u32 l_cond = new_label(g);
        u32 l_end = new_label(g);
        def_label(g, l_cond, SEC_TEXT, TOFF(g));
        if (cg.nloops >= CG_MAX_LOOPS) return fail(g, "loop nesting too deep");
        cg.loop_break[cg.nloops] = l_end;
        cg.loop_cont[cg.nloops] = l_cond;
        cg.nloops++;
        if (gen_value_reg(g, st->u.wh.cond, NULL, RG_RAX, 0)) return 1;
        test_rr(g, RG_RAX, RG_RAX);
        jcc32(g, CC_E, l_end);
        if (gen_block(g, st->u.wh.body)) return 1;
        cg.nloops--;
        jmp32(g, l_cond);
        def_label(g, l_end, SEC_TEXT, TOFF(g));
        return 0;
    }
    case ST_RETURN:
        if (st->u.ret.value) {
            if (gen_value_reg(g, st->u.ret.value, cg.fns[cg.cur_fn].ret,
                              RG_RAX, 0)) return 1;
        }
        add_rsp(g, cg.frame);
        ret_instr(g);
        return 0;
    case ST_BREAK:
        if (cg.nloops == 0) return fail(g, "internal: break outside a loop");
        jmp32(g, cg.loop_break[cg.nloops - 1]);
        return 0;
    case ST_CONTINUE:
        if (cg.nloops == 0) return fail(g, "internal: continue outside a loop");
        jmp32(g, cg.loop_cont[cg.nloops - 1]);
        return 0;
    case ST_CALL: {
        CGFn *f = fn_by_name(g, st->u.call.name);
        if (!f) return fail(g, "internal: call of unknown function");
        return emit_call(g, f->label, st->u.call.args, st->u.call.nargs,
                         st->u.call.name, 0);
    }
    }
    return fail(g, "internal: invalid statement node");
}

int gen_block(Codegen *g, const Block *b)
{
    u32 i;
    for (i = 0; i < b->nstmts; i++)
        if (gen_stmt(g, &b->stmts[i])) return 1;
    return 0;
}

/* ---- functions (prologue per backend.md §4; no nonvolatile register is
   ever allocated, so the prologue only reserves the frame) ---- */
int emit_fn(Codegen *g, u32 index)
{
    const CGFn *f = &cg.fns[index];
    const Decl *d = f->decl;
    u32 temps = 0, i;
    cg.cur_fn = index;
    cg.nvars = 0;
    cg.varbytes = 0;
    cg.ntemps = 0;
    cg.outbytes = 0;
    cg.nloops = 0;
    for (i = 0; i < f->nparams; i++) {
        const CGTyS *pt = f->ptys[i];
        CGVar *v;
        if (g->err) return 1;
        if (cg.nvars >= CG_MAX_VARS) return fail(g, "too many locals");
        cg.varbytes = align_to(cg.varbytes, pt->t.align);
        v = &cg.vars[cg.nvars++];
        v->name = f->params[i].name;
        v->ty = pt;
        v->off = cg.varbytes;
        v->size = align_to(pt->t.width, 8);
        cg.varbytes += v->size;
    }
    if (scan_block(g, d->u.fn.body, &temps)) return 1;
    if (g->err) return 1;
    if (temps > CG_MAX_TEMPS) return fail(g, "expression too deep for the frame");
    cg.ntemps = temps;
    /* frame F: rsp is 16-byte aligned inside the frame; entry rsp is 8 mod
       16 (return address pushed), so F is 8 mod 16 (backend.md §4) */
    for (i = 0; i < cg.nvars; i++) cg.vars[i].off += cg.outbytes;
    cg.frame = align_to(cg.outbytes + cg.varbytes + 8u * cg.ntemps, 8);
    if ((cg.frame & 15u) == 0) cg.frame += 8;
    def_label(g, f->label, SEC_TEXT, TOFF(g));
    sub_rsp(g, cg.frame);
    for (i = 0; i < f->nparams; i++) {
        CGVar *v = var_lookup(g, f->params[i].name);
        if (!v) return fail(g, "internal: missing parameter slot");
        if (i < g->tgt->n_int_arg_regs) {
            mov_mr(g, RG_RSP, (s32)v->off, g->tgt->int_arg_regs[i], 8);
        } else {
            /* entry rsp + stack_arg_base + 8k, seen from the reserved frame */
            mov_rm(g, RG_RAX, RG_RSP,
                   (s32)(cg.frame + g->tgt->stack_arg_base +
                         8u * (i - g->tgt->n_int_arg_regs)), 8, EXT_NONE);
            mov_mr(g, RG_RSP, (s32)v->off, RG_RAX, 8);
        }
    }
    if (gen_block(g, d->u.fn.body)) return 1;
    /* every body is terminated (syntax.md §6.2); guard bytes for the
       impossible fall-through path */
    add_rsp(g, cg.frame);
    ret_instr(g);
    return 0;
}
