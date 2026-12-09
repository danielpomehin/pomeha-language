/* codegen_stmt.c — pomeha stage 4, statement and function emission
   (docs/backend.md §4–§5): statements and blocks, the per-function
   prologue/epilogue with the frame of backend.md §4, global initializers
   into .rodata/.data with their padding bytes present, and the entry stub
   that calls main. Composite initializers emit member-by-member into the
   binding's own bytes, locals and globals alike. */
#include "codegen.h"
#include "codegen_internal.h"


/* ---- statements ---- */

static int gen_block(Codegen *g, const Block *b);



static int gen_stmt(Codegen *g, const Stmt *st)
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



static int gen_block(Codegen *g, const Block *b)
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



/* ---- globals: compile-time initialized data, no .bss (backend.md §2) ----

   base is the section offset where the object's bytes start; composite
   cases pad the section forward to each member position and to the end of
   the object, so interior and trailing padding bytes exist in the image
   (written as 0, never read — the same rule as node padding, ast.md §1). */
static int emit_const_data(Codegen *g, const Expr *e, const CGTyS *t, SecId s,
                           u32 base)
{
    if (t->t.kind == 3) {
        u32 i;
        if (t->t.is_union) {
            /* union global (codegen.h §union emission): no runtime init
               pass — the member's constant bytes at offset 0, then 0 for
               every remaining byte of the union size; the section was
               chosen per the existing global rule by emit_globals */
            const CGField *m;
            if (!e || e->kind != EX_STRUCT_LIT || e->u.slit.ninits != 1)
                return fail(g, "internal: bad union initializer");
            m = field_view(g, t, e->u.slit.inits[0].name);
            if (!m)
                return fail(g, "internal: unknown field in checked program");
            if (emit_const_data(g, e->u.slit.inits[0].val, m->ty, s, base))
                return 1;
            while (g->sec[s].used < base + t->t.width)
                e8(g, s, 0);
            return 0;
        }
        if (!e || e->kind != EX_STRUCT_LIT || e->u.slit.ninits != t->t.nfields)
            return fail(g, "internal: bad struct initializer");
        for (i = 0; i < t->t.nfields; i++) {
            const CGField *f = &t->t.fields[i];
            u32 want = base + f->off;
            Arena *a = &g->sec[s];
            while (a->used < want)
                e8(g, s, 0);
            if (emit_const_data(g, e->u.slit.inits[i].val, f->ty, s, want))
                return 1;
        }
        while (g->sec[s].used < base + t->t.width)
            e8(g, s, 0);
        return 0;
    }
    if (t->t.kind == 2) {
        u32 i;
        if (!e || e->kind != EX_ARRAY_LIT || e->u.arr.nelems != t->t.alen)
            return fail(g, "internal: bad array initializer");
        for (i = 0; i < e->u.arr.nelems; i++)
            if (emit_const_data(g, &e->u.arr.elems[i], t->t.sub, s,
                                base + i * t->t.elem_size)) return 1;
        return 0;
    }
    {
        u64 imm;
        if (e->kind == EX_BOOL_LIT) imm = e->u.bool_val;
        else if (fold_imm(g, e, t, &imm)) return 1;
        if (t->t.width == 1) e8(g, s, (u8)imm);
        else if (t->t.width == 2) e16(g, s, (u16)imm);
        else if (t->t.width == 4) e32(g, s, (u32)imm);
        else e64(g, s, imm);
    }
    return 0;
}



 int emit_globals(Codegen *g)
{
    u32 i;
    for (i = 0; i < cg.nglobs; i++) {
        CGGlob *gl = &cg.globs[i];
        SecId s = gl->mut ? SEC_DATA : SEC_RODATA;
        Arena *a = &g->sec[s];
        u32 off = align_to(a->used, gl->ty->t.align);
        u32 start;
        while (a->used < off) e8(g, s, 0);
        start = a->used;
        def_label(g, gl->label, s, a->used);
        if (emit_const_data(g, gl->init, gl->ty, s, start)) return 1;
    }
    return 0;
}



/* ---- entry stub (backend.md §6.2 / §7.2): label 0 = _Start; it calls
   fn main() -> i32 with no arguments and then either returns the i32
   result in RAX to the firmware (UEFI) or hands it to the exit_group
   syscall (Linux); the Linux stub never returns ---- */

 int emit_entry_stub(Codegen *g, u32 main_label)
{
    const Target *t = g->tgt;
    u32 f = t->shadow_space_bytes;
    if (f == 0) {
        /* SysV descriptor (backend.md §5: shadow space is 0 only on
           Linux): the kernel enters _Start with rsp 16-byte aligned and no
           return address (the words at rsp are argc and friends, never
           read), so rsp is already 16-byte aligned immediately before the
           call. main returns its i32 result sign-extended in RAX;
           exit_group takes the status in RDI (SysV argument register 1)
           and the number 231 in RAX. The syscall ends the process, so no
           ret is emitted and _Start never returns. */
        def_label(g, 0, SEC_TEXT, TOFF(g));
        call32(g, main_label);
        mov_rr(g, RG_RDI, RG_RAX, 8);
        mov_ri(g, RG_RAX, 231);              /* 231 = exit_group */
        syscall_instr(g);
        return 0;
    }
    /* firmware calls _Start per MS x64: rsp is 8 mod 16 at entry (return
       address); pad so rsp is 16-byte aligned around the call */
    while ((8u + f) % 16u) f += 8u;
    def_label(g, 0, SEC_TEXT, TOFF(g));
    sub_rsp(g, f);
    call32(g, main_label);
    add_rsp(g, f);
    ret_instr(g);
    return 0;
}
