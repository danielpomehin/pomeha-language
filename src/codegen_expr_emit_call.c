/* codegen_expr: emit_call. */

#include "codegen_expr_priv.h"

/* call: capture every argument into its slot (left to right, §8.3), load
   the ABI argument registers, place stack arguments above the shadow
   space, and emit the call; the result lands in RAX */
int emit_call(Codegen *g, u32 fn_label, const Expr *args, u32 nargs,
                     Slice callee_name, u32 base)
{
    const Target *t = g->tgt;
    u32 i, run = 1;
    CGFn *f = fn_by_name(g, callee_name);
    if (!f) return fail(g, "internal: call of unknown function");
    for (i = 0; i < nargs; i++) {
        const CGTyS *pt = NULL;
        u32 slot = base + run;
        u32 span;
        if (i < f->nparams) pt = f->ptys[i];
        if (gen_value_reg(g, &args[i], pt, RG_RAX, slot)) return 1;
        mov_mr(g, RG_RSP, (s32)TMP_OFF(slot), RG_RAX, 8);
        span = is_foldable(&args[i]) ? 1 : expr_size(g, &args[i]);
        run += span;
    }
    for (i = 0; i < nargs && i < t->n_int_arg_regs; i++) {
        u32 slot = base + 1;
        u32 j;
        for (j = 0; j < i; j++)
            slot += is_foldable(&args[j]) ? 1 : expr_size(g, &args[j]);
        mov_rm(g, t->int_arg_regs[i], RG_RSP, (s32)TMP_OFF(slot), 8, EXT_NONE);
    }
    for (i = t->n_int_arg_regs; i < nargs; i++) {
        u32 slot = base + 1;
        u32 j;
        for (j = 0; j < i; j++)
            slot += is_foldable(&args[j]) ? 1 : expr_size(g, &args[j]);
        mov_rm(g, RG_RAX, RG_RSP, (s32)TMP_OFF(slot), 8, EXT_NONE);
        /* the callee reads stack argument k at its [rsp + stack_arg_base + 8k],
           which is the caller's [rsp + shadow + 8k]: the outgoing area is the
           lowest part of the frame */
        mov_mr(g, RG_RSP,
               (s32)(t->shadow_space_bytes + 8u * (i - t->n_int_arg_regs)),
               RG_RAX, 8);
    }
    call32(g, fn_label);
    return 0;
}
