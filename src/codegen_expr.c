/* codegen_expr.c — pomeha stage 4, expression emission (docs/backend.md
   §4–§5): value and address generation for every expression node, calls,
   and the member-by-member stores of composite literals.

   Struct fields (syntax.md §4.6, addition A1) are pure base+offset
   addressing: a field view carries one constant displacement, loads and
   stores keep the field's own width. Union members (ast.md §7.1) reuse
   the same machinery with the member offset pinned to 0: a union literal
   lowers zero-then-store. Narrow values are re-extended to the canonical
   64-bit form after every narrow operation. No ABI change: a struct never
   crosses a call boundary (storage, not a value). */
#include "codegen.h"
#include "codegen_internal.h"

/* re-establish the canonical 64-bit form after a narrow operation */
static void reext(Codegen *g, int r, const CGTyS *t)
{
    if (!t || t->t.kind != 0) return;
    if (t->t.width == 8) return;
    if (t->t.width == 4 && !t->t.sign) return;   /* 32-bit ops zero the top */
    mov_rr_narrow(g, r, t->t.width, t->t.sign ? EXT_S : EXT_Z);
}



static int jcc_of(int op, int sign)
{
    switch (op) {
    case B_EQ: return CC_E;
    case B_NE: return CC_NE;
    case B_LT: return sign ? CC_L : CC_B;
    case B_LE: return sign ? CC_LE : CC_BE;
    case B_GT: return sign ? CC_G : CC_A;
    case B_GE: return sign ? CC_GE : CC_AE;
    }
    return CC_E;
}



static int load_ext(const CGTyS *t)
{
    /* 8-byte values (u64/i64 and pointers) need no extension: the plain mov
       reads all 8 bytes; a narrow type extends per its sign. */
    if ((t->t.kind == 0 || t->t.kind == 1) && t->t.width == 8) return EXT_NONE;
    if (t->t.kind == 0 && t->t.width == 4 && !t->t.sign) return EXT_NONE;
    return t->t.sign ? EXT_S : EXT_Z;
}



/* load width bytes of [base+disp] canonically into r */
static void load_mem(Codegen *g, int r, int base, s32 disp, const CGTyS *t)
{
    if ((t->t.kind == 0 || t->t.kind == 1) && t->t.width == 8) {
        mov_rm(g, r, base, disp, 8, EXT_NONE);
        return;
    }
    if (t->t.kind == 0 && t->t.width == 4 && !t->t.sign) {
        mov_rm(g, r, base, disp, 4, EXT_NONE);
        return;
    }
    if (t->t.kind != 0 || t->t.width > 8) {
        fail(g, "internal: composite used as a value");
        return;
    }
    mov_rm(g, r, base, disp, t->t.width, t->t.sign ? EXT_S : EXT_Z);
}


static int gen_expr_slot(Codegen *g, const Expr *e, const CGTyS *hint, u32 base);


static int gen_elem_base(Codegen *g, const Expr *e, int r, u32 base);



/* imul r64, r/m64, imm32 (dst = rm * imm) */
static void imul_ri(Codegen *g, int dst, int rm, s32 imm)
{
    rex(g, SEC_TEXT, 1, dst, 0, rm);
    e8(g, SEC_TEXT, 0x69);
    e8(g, SEC_TEXT, (u8)(0xC0 | ((dst & 7) << 3) | (rm & 7)));
    e32(g, SEC_TEXT, (u32)imm);
}



/* value of e into register r (canonical 64-bit form) */
 int gen_value_reg(Codegen *g, const Expr *e, const CGTyS *hint, int r, u32 base)
{
    u64 imm;
    if (is_foldable(e)) {
        const CGTyS *t = expr_type(g, e, hint);
        if (!t) return 1;
        if (e->kind == EX_BOOL_LIT) imm = e->u.bool_val;
        else if (fold_imm(g, e, t, &imm)) return 1;
        mov_ri(g, r, imm);
        return 0;
    }
    if (e->kind == EX_IDENT) {
        const CGTyS *t = expr_type(g, e, NULL);
        CGVar *v;
        CGGlob *gl;
        if (!t) return 1;
        if (t->t.kind == 2 || t->t.kind == 3)
            return fail(g, "internal: composite used as a value");
        v = var_lookup(g, e->u.name);
        if (v) { load_mem(g, r, RG_RSP, (s32)v->off, t); return 0; }
        gl = glob_by_name(g, e->u.name);
        if (gl) { rip_access(g, r, gl->label, t->t.width, load_ext(t), 0); return 0; }
        return fail(g, "internal: unknown name in checked program");
    }
    if (e->kind == EX_UNARY && e->op == U_ADDR) {
        return gen_addr(g, e->u.un.operand, r, base);
    }
    if (gen_expr_slot(g, e, hint, base)) return 1;
    mov_rm(g, r, RG_RSP, (s32)TMP_OFF(base), 8, EXT_NONE);
    return 0;
}



/* address of the array element 0 of an indexable expression */
static int gen_elem_base(Codegen *g, const Expr *e, int r, u32 base)
{
    CGVar *v;
    CGGlob *gl;
    switch (e->kind) {
    case EX_IDENT:
        v = var_lookup(g, e->u.name);
        if (v) { lea_rm(g, r, RG_RSP, (s32)v->off); return 0; }
        gl = glob_by_name(g, e->u.name);
        if (gl) { lea_rip(g, r, gl->label, 0); return 0; }
        return fail(g, "internal: unknown name in checked program");
    case EX_UNARY:
        if (e->op == U_DEREF)
            return gen_value_reg(g, e->u.un.operand, NULL, r, base);
        return fail(g, "internal: invalid index base");
    case EX_FIELD:
        return gen_addr(g, e, r, base);
    case EX_INDEX:
        return gen_addr(g, e, r, base);
    default:
        return fail(g, "internal: invalid index base");
    }
}



/* address of an lvalue into r */
 int gen_addr(Codegen *g, const Expr *e, int r, u32 base)
{
    CGVar *v;
    CGGlob *gl;
    switch (e->kind) {
    case EX_IDENT:
        v = var_lookup(g, e->u.name);
        if (v) { lea_rm(g, r, RG_RSP, (s32)v->off); return 0; }
        gl = glob_by_name(g, e->u.name);
        if (gl) { lea_rip(g, r, gl->label, 0); return 0; }
        return fail(g, "internal: unknown name in checked program");
    case EX_UNARY:
        if (e->op == U_DEREF)
            return gen_value_reg(g, e->u.un.operand, NULL, r, base);
        return fail(g, "internal: invalid assignment target");
    case EX_FIELD: {
        /* base+offset field addressing (syntax.md §4.6): the base is an
           lvalue chain, the field offset is a constant displacement */
        const CGTyS *bt = expr_type(g, e->u.fld.base, NULL);
        const CGField *f;
        if (!bt) return 1;
        if (bt->t.kind != 3)
            return fail(g, "internal: field access on a non-struct");
        f = field_view(g, bt, e->u.fld.name);
        if (!f)
            return fail(g, "internal: unknown field in checked program");
        if (gen_addr(g, e->u.fld.base, r, base)) return 1;
        if (f->off)
            lea_rm(g, r, r, (s32)f->off);
        return 0;
    }
    case EX_INDEX: {
        const CGTyS *bt = expr_type(g, e->u.idx.base, NULL);
        u32 esz;
        if (!bt) return 1;
        if (bt->t.kind != 2) return fail(g, "internal: indexing a non-array");
        esz = bt->t.elem_size;
        /* base address first (its addressing slots start at `base`), then
           the index (disjoint, after lvalue_size(base) slots); the scaled
           step is applied in the target register itself, the same running
           base the field steps of gen_addr walk */
        if (gen_elem_base(g, e->u.idx.base, r, base)) return 1;
        if (is_foldable(e->u.idx.index)) {
            u64 imm;
            if (fold_imm(g, e->u.idx.index, cg.ty_u64, &imm)) return 1;
            if (esz > 1) {
                if (imm > 0xFFFFFFFFull / esz)
                    return fail(g, "index displacement too large");
                imm *= esz;
            }
            if (imm == 0)
                return 0;
            if (imm <= 0x7FFFFFFFull) {
                lea_rm(g, r, r, (s32)imm);
            } else {
                mov_ri(g, RG_RCX, imm);
                lea_ri(g, r, r, RG_RCX, 0, 0);
            }
        } else {
            u32 ib = base + lvalue_size(g, e->u.idx.base);
            if (gen_value_reg(g, e->u.idx.index, cg.ty_u64, RG_RCX, ib)) return 1;
            if (esz > 1) imul_ri(g, RG_RCX, RG_RCX, (s32)esz);
            lea_ri(g, r, r, RG_RCX, 0, 0);
        }
        return 0;
    }
    default:
        return fail(g, "internal: invalid assignment target");
    }
}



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



/* full emission of e with its value stored at temp slot `base` */
static int gen_expr_slot(Codegen *g, const Expr *e, const CGTyS *hint, u32 base)
{
    switch (e->kind) {
    case EX_INT_LIT:
    case EX_BOOL_LIT: {
        const CGTyS *t = expr_type(g, e, hint);
        u64 imm;
        if (!t) return 1;
        if (e->kind == EX_BOOL_LIT) imm = e->u.bool_val;
        else if (fold_imm(g, e, t, &imm)) return 1;
        mov_ri(g, RG_RAX, imm);
        mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
        return 0;
    }
    case EX_IDENT: {
        const CGTyS *t = expr_type(g, e, NULL);
        CGVar *v;
        CGGlob *gl;
        if (!t) return 1;
        v = var_lookup(g, e->u.name);
        if (v) {
            load_mem(g, RG_RAX, RG_RSP, (s32)v->off, t);
            mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
            return 0;
        }
        gl = glob_by_name(g, e->u.name);
        if (gl) {
            rip_access(g, RG_RAX, gl->label, t->t.width, load_ext(t), 0);
            mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
            return 0;
        }
        return fail(g, "internal: unknown name in checked program");
    }
    case EX_UNARY: {
        const CGTyS *t = expr_type(g, e, hint);
        const CGTyS *ot;
        if (!t) return 1;
        switch (e->op) {
        case U_NEG:
        case U_BNOT:
            ot = is_foldable(e) ? t : expr_type(g, e->u.un.operand, NULL);
            if (!ot) return 1;
            if (gen_value_reg(g, e->u.un.operand, is_foldable(e) ? t : NULL,
                              RG_RAX, base)) return 1;
            unary_rm(g, e->op == U_NEG ? 3 : 2, RG_RAX, ot->t.width);
            reext(g, RG_RAX, ot);
            break;
        case U_NOT:
            if (gen_value_reg(g, e->u.un.operand, NULL, RG_RAX, base)) return 1;
            test_rr(g, RG_RAX, RG_RAX);
            setcc(g, CC_E, RG_RAX);
            zext_byte(g, RG_RAX);
            break;
        case U_DEREF: {
            const CGTyS *pt = t;
            if (gen_value_reg(g, e->u.un.operand, NULL, RG_RAX, base)) return 1;
            load_mem(g, RG_RAX, RG_RAX, 0, pt);
            break;
        }
        case U_ADDR:
            if (gen_addr(g, e->u.un.operand, RG_RAX, base)) return 1;
            break;
        default:
            return fail(g, "internal: invalid unary operator");
        }
        mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
        return 0;
    }
    case EX_CAST: {
        const CGTyS *tt = ty_of_ast(g, e->u.cast.ty);
        if (!tt) return 1;
        if (gen_value_reg(g, e->u.cast.operand, NULL, RG_RAX, base)) return 1;
        if (tt->t.width < 8)
            mov_rr_narrow(g, RG_RAX, tt->t.width, tt->t.sign ? EXT_S : EXT_Z);
        mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
        return 0;
    }
    case EX_INDEX: {
        /* element read = address of the element (gen_addr, the same path
           stores and & take), then one load at the element's width */
        const CGTyS *t = expr_type(g, e, hint);
        if (!t) return 1;
        if (gen_addr(g, e, RG_RAX, base)) return 1;
        load_mem(g, RG_RAX, RG_RAX, 0, t);
        mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
        return 0;
    }
    case EX_FIELD: {
        /* field read = address of the field, then a load at its width */
        const CGTyS *t = expr_type(g, e, NULL);
        if (!t) return 1;
        if (gen_addr(g, e, RG_RAX, base)) return 1;
        load_mem(g, RG_RAX, RG_RAX, 0, t);
        mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
        return 0;
    }
    case EX_BINARY: {
        const CGTyS *t = expr_type(g, e, hint);
        const CGTyS *lt;
        int lf = is_foldable(e->u.bin.lhs);
        int rf = is_foldable(e->u.bin.rhs);
        u32 lbase = base + 1;
        u32 rbase;
        if (!t) return 1;
        if (rf) {
            lt = expr_type(g, e->u.bin.lhs, NULL);
            if (!lt) return 1;
        } else if (lf) {
            lt = expr_type(g, e->u.bin.rhs, NULL);
            if (!lt) return 1;
        } else {
            lt = expr_type(g, e->u.bin.lhs, NULL);
            if (!lt) return 1;
        }
        rbase = lbase + (lf ? 0 : expr_size(g, e->u.bin.lhs));
        /* left to right (syntax.md §8.3): the left operand's effects first */
        if (!lf && gen_expr_slot(g, e->u.bin.lhs, NULL, lbase)) return 1;
        if (!rf && gen_expr_slot(g, e->u.bin.rhs, NULL, rbase)) return 1;
        /* combine: left operand in RAX, right in RCX. Pure (constant)
           children are materialized here; they have no effects, so the
           defined evaluation order is unaffected. */
        if (lf) {
            if (gen_value_reg(g, e->u.bin.lhs, lt, RG_RAX, base)) return 1;
        } else {
            mov_rm(g, RG_RAX, RG_RSP, (s32)TMP_OFF(lbase), 8, EXT_NONE);
        }
        if (rf) {
            if (gen_value_reg(g, e->u.bin.rhs, lt, RG_RCX, base)) return 1;
        } else {
            mov_rm(g, RG_RCX, RG_RSP, (s32)TMP_OFF(rbase), 8, EXT_NONE);
        }
        switch (e->op) {
        case B_ADD:
            alu_rr(g, ALU_ADD, RG_RAX, RG_RCX, t->t.width);
            reext(g, RG_RAX, t);
            break;
        case B_SUB:
            alu_rr(g, ALU_SUB, RG_RAX, RG_RCX, t->t.width);
            reext(g, RG_RAX, t);
            break;
        case B_MUL:
            imul_rr(g, RG_RAX, RG_RCX, t->t.width);
            reext(g, RG_RAX, t);
            break;
        case B_AND:
        case B_OR:
        case B_XOR:
            alu_rr(g, e->op == B_AND ? ALU_AND : (e->op == B_OR ? ALU_OR : ALU_XOR),
                   RG_RAX, RG_RCX, t->t.width);
            reext(g, RG_RAX, t);
            break;
        case B_DIV:
        case B_MOD:
            /* 64-bit division on canonical operands: no spurious #DE for
               narrow types, truncation per syntax.md §8.5 */
            if (t->t.sign) {
                cqo(g);
                div_rm(g, RG_RCX, 1);
            } else {
                alu_rr(g, ALU_XOR, RG_RDX, RG_RDX, 4);
                div_rm(g, RG_RCX, 0);
            }
            if (e->op == B_MOD) mov_rr(g, RG_RAX, RG_RDX, 8);
            break;
        case B_SHL:
        case B_SHR: {
            /* count mod operand width (syntax.md §8.5); SAR for signed >> */
            u32 w = t->t.width;
            int sh = e->op == B_SHL ? SH_SHL : (t->t.sign ? SH_SAR : SH_SHR);
            if (w < 8) alu_ri(g, ALU_AND, RG_RCX, (s32)(w * 8 - 1), 4);
            shift_cl(g, sh, RG_RAX, w);
            reext(g, RG_RAX, t);
            break;
        }
        default:
            alu_rr(g, ALU_CMP, RG_RAX, RG_RCX, lt->t.width);
            setcc(g, jcc_of(e->op, lt->t.sign), RG_RAX);
            zext_byte(g, RG_RAX);
            break;
        }
        mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
        return 0;
    }
    case EX_CALL: {
        const CGTyS *t = expr_type(g, e, hint);
        CGFn *f;
        if (!t) return 1;
        f = fn_by_name(g, e->u.call.callee->u.name);
        if (!f) return fail(g, "internal: call of unknown function");
        if (emit_call(g, f->label, e->u.call.args, e->u.call.nargs,
                      e->u.call.callee->u.name, base)) return 1;
        mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
        return 0;
    }
    case EX_ARRAY_LIT:
        return fail(g, "internal: array literal outside an array binding");
    case EX_STRUCT_LIT:
        return fail(g, "internal: struct literal outside an initializer");
    }
    return fail(g, "internal: invalid expression node");
}



/* one member of a composite initializer into the binding's storage at off
   from rsp (the runtime analog of emit_const_data): a nested struct
   literal or array-of-struct literal recurses into the member's own
   bytes, a union member delegates to cg_union_lit's zero-then-store, a
   scalar takes the normal gen_value_reg path and one store at
   the member's width; interior padding bytes of the storage are never
   written and never read (the same rule as the .rodata/.data layout) */
 int gen_member_init(Codegen *g, const Expr *e, const CGTyS *t, u32 off)
{
    u32 i;
    if (t->t.kind == 3) {
        if (t->t.is_union) {
            /* union member (codegen.h §union emission): the destination
               the enclosing position owns is this member's own bytes at
               `off`; the zero-then-store lowering is cg_union_lit's */
            if (!e || e->kind != EX_STRUCT_LIT)
                return fail(g, "internal: union binding without union literal");
            if (e->u.slit.ninits != 1)
                return fail(g, "internal: union literal member count mismatch");
            cg.ulit_ty = t;
            cg.ulit_dst = off;
            cg_union_lit(g, e);
            return g->err ? 1 : 0;
        }
        if (!e || e->kind != EX_STRUCT_LIT)
            return fail(g, "internal: struct binding without struct literal");
        if (e->u.slit.ninits != t->t.nfields)
            return fail(g, "internal: struct literal field count mismatch");
        for (i = 0; i < t->t.nfields; i++)
            if (gen_member_init(g, e->u.slit.inits[i].val, t->t.fields[i].ty,
                                off + t->t.fields[i].off)) return 1;
        return 0;
    }
    if (t->t.kind == 2) {
        if (!e || e->kind != EX_ARRAY_LIT)
            return fail(g, "internal: array binding without array literal");
        if (e->u.arr.nelems != t->t.alen)
            return fail(g, "internal: array literal length mismatch");
        for (i = 0; i < e->u.arr.nelems; i++)
            if (gen_member_init(g, &e->u.arr.elems[i], t->t.sub,
                                off + (u32)(i * t->t.elem_size))) return 1;
        return 0;
    }
    if (gen_value_reg(g, e, t, RG_RAX, 0)) return 1;
    mov_mr(g, RG_RSP, (s32)off, RG_RAX, t->t.width);
    return 0;
}



/* ---- union emission (codegen.h §union emission; declared by T32,
   defined here by T35) ---- */

/* the union reading of EX_STRUCT_LIT: zero-then-store into the
   destination the enclosing position owns (fresh local slot, array
   element, enclosing literal field — the ST_LET path and gen_member_init
   set cg.ulit_ty / cg.ulit_dst immediately before calling). Fixed order:
   (1) zero the full union size with immediate-to-memory stores of the
   largest width that fits the remaining bytes (8/4/2/1, unaligned
   allowed), consuming no register; (2) evaluate the single member value
   through the ordinary expression path — no destination register is held
   across this step, the member expression may contain calls; (3) write
   the member value at offset 0 by the ordinary rule for its type, a
   width-store for primitives, bool and pointers, the existing
   aggregate-literal lowering in place for struct, union and array
   members. Zeroing first keeps the whole storage defined before any side
   effect of the member expression. */
void cg_union_lit(Codegen *g, const Expr *lit)
{
    const CGTyS *t = cg.ulit_ty;
    const CGField *m;
    u32 dst = cg.ulit_dst;
    u32 off, size;
    if (!lit || lit->kind != EX_STRUCT_LIT) {
        fail(g, "internal: union literal outside an initializer");
        return;
    }
    if (!t || t->t.kind != 3 || !t->t.is_union) {
        fail(g, "internal: union literal without a union binding");
        return;
    }
    if (lit->u.slit.ninits != 1) {
        fail(g, "internal: union literal member count mismatch");
        return;
    }
    m = field_view(g, t, lit->u.slit.inits[0].name);
    if (!m) {
        fail(g, "internal: unknown field in checked program");
        return;
    }
    /* (1) zero the full storage from offset 0 upward, largest width first
       (the 8/4/2/1 ladder covers every remaining byte count greedily) */
    size = t->t.width;
    for (off = 0; off < size; ) {
        u32 rem = size - off;
        u32 w = rem >= 8 ? 8 : (rem >= 4 ? 4 : (rem >= 2 ? 2 : 1));
        mov_mi(g, RG_RSP, (s32)(dst + off), 0, w);
        off += w;
    }
    if (m->ty->t.kind >= 2) {
        /* (2)+(3) composite member: the existing aggregate-literal
           lowering in place, into the same bytes (the checker guarantees
           the matching literal kind and exactly one entry per level) */
        gen_member_init(g, lit->u.slit.inits[0].val, m->ty, dst);
        return;
    }
    /* scalar member: ordinary expression path, then the width-store */
    if (gen_value_reg(g, lit->u.slit.inits[0].val, m->ty, RG_RAX, 0)) return;
    mov_mr(g, RG_RSP, (s32)dst, RG_RAX, m->ty->t.width);
}
