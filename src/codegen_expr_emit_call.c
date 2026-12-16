/* codegen_expr: emit_call. */

#include "codegen_expr_priv.h"

/* Kernel argument registers for the builtin lowering (backend.md §3.1):
   argument 0, the syscall number, goes to RAX; arguments 1..6 to this
   list in order — the fourth argument goes to R10, NOT RCX (kernel
   convention), so the target descriptor's SysV list is not reused here.
   Sema pins the builtin arity at seven u64 parameters (syntax.md §6.4). */
enum { KERN_NARGS = 7 };
static const u8 kern_arg_regs[KERN_NARGS - 1] = {
    RG_RDI, RG_RSI, RG_RDX, RG_R10, RG_R8, RG_R9
};

/* call: capture every argument into its slot (left to right, §8.3). A
   callee whose declaration carries the builtin flag (syntax.md §6.4) is
   lowered to the raw `syscall` instruction (backend.md §3.1): the seven
   u64 arguments go to the kernel registers and the encoder emits 0F 05 —
   result in RAX, no stack work around the sequence. Any other call loads
   the ABI argument registers, places stack arguments above the shadow
   space, and emits the call. The result lands in RAX either way. */
int emit_call(Codegen *g, u32 fn_label, const Expr *args, u32 nargs,
                     Slice callee_name, u32 base)
{
    const Target *t = g->tgt;
    u32 i, run = 1;
    CGFn *f = fn_by_name(g, callee_name);
    if (!f) return fail(g, "internal: call of unknown function");
    const u8 builtin = f->decl->is_builtin;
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
    if (builtin) {
        /* raw kernel call (backend.md §3.1): load the seven captured
           arguments into the kernel registers and emit the two bytes
           0F 05 through the encoder primitive the entry stub uses for
           exit_group (backend/02.md §7.2). RAX keeps the result; the
           instruction clobbers only RCX and R11, volatile in both ABIs,
           so no callee-saved saves, no home space, no alignment work and
           no stack arguments surround the sequence. */
        for (i = 0; i < nargs && i < KERN_NARGS; i++) {
            u32 slot = base + 1;
            u32 j;
            for (j = 0; j < i; j++)
                slot += is_foldable(&args[j]) ? 1 : expr_size(g, &args[j]);
            mov_rm(g, i == 0 ? RG_RAX : kern_arg_regs[i - 1], RG_RSP,
                   (s32)TMP_OFF(slot), 8, EXT_NONE);
        }
        syscall_instr(g);
        return 0;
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
