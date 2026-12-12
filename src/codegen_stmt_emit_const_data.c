/* codegen_stmt: emit_const_data, emit_globals, emit_entry_stub. */

#include "codegen_stmt_priv.h"

/* ---- globals: compile-time initialized data, no .bss (backend.md §2) ----

   base is the section offset where the object's bytes start; composite
   cases pad the section forward to each member position and to the end of
   the object, so interior and trailing padding bytes exist in the image
   (written as 0, never read — the same rule as node padding, ast.md §1). */
int emit_const_data(Codegen *g, const Expr *e, const CGTyS *t, SecId s,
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
