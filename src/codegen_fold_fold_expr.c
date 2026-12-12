/* codegen_fold: fold_expr, is_foldable, fold_imm. */

#include "codegen_fold_priv.h"

/* fold one expression into *out; returns 0 on success */
int fold_expr(Codegen *g, const Expr *e, Big *out)
{
    Big a, b;
    const Type *tt;
    const CGTyS *t;
    u64 w, i;
    switch (e->kind) {
    case EX_INT_LIT:
        if (e->int_of) {
            fail(g, "integer literal exceeds u64");
            return 1;
        }
        *out = codegen_fold_big_u64(e->u.int_val);
        return 0;
    case EX_BOOL_LIT:
        *out = codegen_fold_big_u64(e->u.bool_val);
        return 0;
    case EX_SIZE_OF:
        /* syntax.md §8.8: one more constant leaf of §8.6 L3. The value is
           the byte size of the operand type alone, folded from the AST
           layout through the same derived type views every other layout
           decision consumes (ty_of_ast: the struct formula over fields,
           cg_union_size / cg_union_align for unions, len*elem arrays,
           8-byte pointers), so the constant agrees with the slot spans,
           strides and field placements emitted around it. Sema resolved
           and validated the operand; a view failure here is the fail-fast
           internal error, never a guess. */
        t = ty_of_ast(g, e->u.size_of.ty);
        if (!t) return 1;
        *out = codegen_fold_big_u64(t->t.width);
        return 0;
    case EX_UNARY:
        if (fold_expr(g, e->u.un.operand, &a)) return 1;
        if (e->op == U_NEG) {
            if (codegen_fold_big_neg(out, a)) { fail(g, "constant out of range"); return 1; }
        } else {
            big_not(out, a);
        }
        return 0;
    case EX_CAST:
        tt = e->u.cast.ty;
        if (tt->kind == TY_PRIM && tt->prim == PR_BOOL) {
            fail(g, "cast to bool in constant");
            return 1;
        }
        if (fold_expr(g, e->u.cast.operand, &a)) return 1;
        t = ty_of_ast(g, tt);
        if (!t) return 1;
        w = t->t.width * 8;
        /* value mod 2^width, then reinterpret in the target type */
        for (i = 0; i < 8; i++) {
            u64 lo = i * 64, hi = lo + 64;
            if (lo >= w) out->v[i] = 0;
            else if (hi <= w) out->v[i] = a.v[i];
            else {
                u64 keep = w - lo;
                out->v[i] = a.v[i] & ((keep == 64) ? ~0ull : ((1ull << keep) - 1));
            }
        }
        if (t->t.sign && w < 512) {
            u64 bit = (out->v[(w - 1) / 64] >> ((w - 1) % 64)) & 1;
            if (bit) {
                u64 lo = (w - 1) / 64, pos = (w - 1) % 64;
                for (i = lo; i < 8; i++)
                    out->v[i] |= (i == lo) ? (~0ull << pos) : ~0ull;
            }
        }
        return 0;
    case EX_BINARY:
        if (fold_expr(g, e->u.bin.lhs, &a)) return 1;
        if (fold_expr(g, e->u.bin.rhs, &b)) return 1;
        switch (e->op) {
        case B_ADD: if (codegen_fold_big_add(out, a, b)) { fail(g, "constant out of range"); return 1; } return 0;
        case B_SUB: if (codegen_fold_big_sub(out, a, b)) { fail(g, "constant out of range"); return 1; } return 0;
        case B_MUL: {
            u64 t[16];
            int j, k, ok;
            u64 sign;
            for (j = 0; j < 16; j++) t[j] = 0;
            for (j = 0; j < 8; j++) {
                u64 carry = 0;
                for (k = 0; k < 8; k++) {
                    u64 lo = a.v[j] * b.v[k];
                    u64 hi = mulhi(a.v[j], b.v[k]);
                    u64 s = t[j + k] + lo;
                    u64 c1 = s < t[j + k];
                    u64 s2 = s + carry;
                    u64 c2 = s2 < s;
                    t[j + k] = s2;
                    carry = hi + c1 + c2;
                }
                for (k = j + 8; carry && k < 16; k++) {
                    u64 s = t[k] + carry;
                    t[k] = s;
                    carry = s < carry;
                }
            }
            sign = (t[7] >> 63) ? ~0ull : 0;
            ok = 1;
            for (j = 8; j < 16; j++)
                if (t[j] != sign) ok = 0;
            if (!ok) { fail(g, "constant out of range"); return 1; }
            for (j = 0; j < 8; j++) out->v[j] = t[j];
            return 0;
        }
        case B_DIV:
        case B_MOD:
            if (codegen_fold_big_is_zero(b)) { fail(g, "division by zero in constant"); return 1; }
            if (codegen_fold_big_divmod(&a, &b, a, b)) { fail(g, "constant out of range"); return 1; }
            *out = e->op == B_DIV ? a : b;
            return 0;
        case B_SHL:
            if (big_is_neg_v(b)) { fail(g, "negative shift count in constant"); return 1; }
            /* counts above u64 stay out of range for any nonzero value */
            if (b.v[1] | b.v[2] | b.v[3] | b.v[4] | b.v[5] | b.v[6] | b.v[7]) {
                if (codegen_fold_big_is_zero(a)) { *out = a; return 0; }
                fail(g, "constant out of range");
                return 1;
            }
            if (codegen_fold_big_shl(out, a, b.v[0])) { fail(g, "constant out of range"); return 1; }
            return 0;
        case B_SHR:
            if (big_is_neg_v(b)) { fail(g, "negative shift count in constant"); return 1; }
            /* a count above u64 shifts everything out: arithmetic fill */
            if (b.v[1] | b.v[2] | b.v[3] | b.v[4] | b.v[5] | b.v[6] | b.v[7])
                codegen_fold_big_shr(out, a, 512);
            else
                codegen_fold_big_shr(out, a, b.v[0]);
            return 0;
        case B_AND: big_bit(out, a, b, 0); return 0;
        case B_XOR: big_bit(out, a, b, 1); return 0;
        case B_OR:  big_bit(out, a, b, 2); return 0;
        default:
            fail(g, "operator not allowed in constant");
            return 1;
        }
    default:
        fail(g, "expression not allowed in constant");
        return 1;
    }
}

/* is e a compile-time constant expression per §8.6 L3? */
int is_foldable(const Expr *e)
{
    switch (e->kind) {
    case EX_INT_LIT:
    case EX_BOOL_LIT:
    case EX_SIZE_OF:                /* §8.8: a constant leaf, like a literal */
        return 1;
    case EX_UNARY:
        return (e->op == U_NEG || e->op == U_BNOT) && is_foldable(e->u.un.operand);
    case EX_CAST:
        return is_foldable(e->u.cast.operand);
    case EX_BINARY:
        switch (e->op) {
        case B_ADD: case B_SUB: case B_MUL: case B_DIV: case B_MOD:
        case B_SHL: case B_SHR: case B_AND: case B_XOR: case B_OR:
            return is_foldable(e->u.bin.lhs) && is_foldable(e->u.bin.rhs);
        default:
            return 0;
        }
    default:
        return 0;
    }
}

/* fold to the canonical 64-bit immediate of type t (mod 2^width, then the
   type's sign interpretation, syntax.md §8.6/§8.7) */
int fold_imm(Codegen *g, const Expr *e, const CGTyS *t, u64 *imm)
{
    Big v;
    u64 w, pos, lo;
    if (fold_expr(g, e, &v)) return 1;
    w = (u64)t->t.width * 8;
    lo = 0;
    if (w < 512) {
        u64 limb = w / 64, keep = w % 64;
        if (limb < 8) {
            v.v[limb] &= (keep == 0) ? 0 : ((1ull << keep) - 1);
            for (pos = limb + 1; pos < 8; pos++) v.v[pos] = 0;
        }
    }
    if (t->t.sign && w > 0 && w < 512) {
        pos = w - 1;
        if ((v.v[pos / 64] >> (pos % 64)) & 1) {
            u64 mask = ~0ull << (pos % 64);
            v.v[pos / 64] |= mask;
            for (lo = pos / 64 + 1; lo < 8; lo++) v.v[lo] = ~0ull;
        }
    }
    *imm = v.v[0];
    return 0;
}
