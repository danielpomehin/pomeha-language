/* codegen_expr: gen_expr_slot. */

#include "codegen_expr_priv.h"

/* full emission of e with its value stored at temp slot `base` */
int gen_expr_slot(Codegen *g, const Expr *e, const CGTyS *hint, u32 base)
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
