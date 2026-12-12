/* codegen_expr: reext, jcc_of, load_ext, load_mem, imul_ri, gen_value_reg, gen_elem_base, gen_addr. */

#include "codegen_expr_priv.h"

/* re-establish the canonical 64-bit form after a narrow operation */
void reext(Codegen *g, int r, const CGTyS *t)
{
    if (!t || t->t.kind != 0) return;
    if (t->t.width == 8) return;
    if (t->t.width == 4 && !t->t.sign) return;   /* 32-bit ops zero the top */
    mov_rr_narrow(g, r, t->t.width, t->t.sign ? EXT_S : EXT_Z);
}

int jcc_of(int op, int sign)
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

int load_ext(const CGTyS *t)
{
    /* 8-byte values (u64/i64 and pointers) need no extension: the plain mov
       reads all 8 bytes; a narrow type extends per its sign. */
    if ((t->t.kind == 0 || t->t.kind == 1) && t->t.width == 8) return EXT_NONE;
    if (t->t.kind == 0 && t->t.width == 4 && !t->t.sign) return EXT_NONE;
    return t->t.sign ? EXT_S : EXT_Z;
}

/* load width bytes of [base+disp] canonically into r */
void load_mem(Codegen *g, int r, int base, s32 disp, const CGTyS *t)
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

/* imul r64, r/m64, imm32 (dst = rm * imm) */
void imul_ri(Codegen *g, int dst, int rm, s32 imm)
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
int gen_elem_base(Codegen *g, const Expr *e, int r, u32 base)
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
