/* codegen_fold.c — pomeha stage 4, compile-time constant folding
   (docs/syntax.md §8.6 L3, docs/backend.md §3).

   Constant subexpressions fold in unbounded arithmetic: a 512-bit two's
   complement working precision, LE limbs. A value that leaves that range
   is a fail-fast diagnostic (architecture.md §3) — no guessing, no
   wraparound emulation. size_of(T) forms (§8.8) fold through the same
   derived type views every other layout decision consumes; both targets
   emit the identical immediate. */
#include "codegen.h"
#include "codegen_internal.h"


typedef struct { u64 v[8]; } Big;



/* ---- compile-time folding (syntax.md §6.3 const initializers and §8.6
   L3 plus the §8.8 size_of leaves: unbounded integer arithmetic, each
   `as` applies §8.7; the working precision is 512 bits and a value that
   leaves it is a fail-fast diagnostic, never a wraparound) ---- */

static Big big_u64(u64 v)
{
    Big r;
    int i;
    r.v[0] = v;
    for (i = 1; i < 8; i++) r.v[i] = 0;
    return r;
}



static int big_is_zero(Big a)
{
    int i;
    for (i = 0; i < 8; i++)
        if (a.v[i]) return 0;
    return 1;
}



static int big_is_neg(Big a) { return (a.v[7] >> 63) != 0; }



static int big_add(Big *r, Big a, Big b)
{
    u64 carry = 0;
    int i;
    for (i = 0; i < 8; i++) {
        u64 s = a.v[i] + b.v[i];
        u64 c1 = s < a.v[i];
        u64 s2 = s + carry;
        u64 c2 = s2 < s;
        r->v[i] = s2;
        carry = c1 + c2;
    }
    /* signed overflow of 512-bit two's complement: both operands have the
       same sign and the sum has the other one (the carries between limbs
       say nothing about bit 511) */
    if (big_is_neg(a) == big_is_neg(b) && big_is_neg(*r) != big_is_neg(a))
        return 1;   /* unbounded result leaves 512-bit two's complement */
    return 0;
}



static int big_neg(Big *r, Big a)
{
    int i;
    u64 carry = 1;
    for (i = 0; i < 8; i++) {
        u64 s = ~a.v[i] + carry;
        r->v[i] = s;
        carry = s < carry;
    }
    /* overflow only for 2^511 (unreachable below 512 bits of magnitude) */
    if (r->v[7] == 0x8000000000000000ull) {
        for (i = 0; i < 7; i++)
            if (r->v[i]) return 0;
        return 1;
    }
    return 0;
}



static int big_sub(Big *r, Big a, Big b)
{
    Big nb;
    if (big_neg(&nb, b)) return 1;
    return big_add(r, a, nb);
}



/* bitwise not: ~x = -x-1, exact on the two's-complement form */
static void big_not(Big *r, Big a)
{
    int i;
    for (i = 0; i < 8; i++) r->v[i] = ~a.v[i];
}



static void big_bit(Big *r, Big a, Big b, int op)
{
    int i;
    for (i = 0; i < 8; i++)
        r->v[i] = op == 0 ? (a.v[i] & b.v[i])
                : op == 1 ? (a.v[i] ^ b.v[i])
                          : (a.v[i] | b.v[i]);
}



static int big_shl(Big *r, Big a, u64 n)
{
    u64 t[16];
    int i, j, ok;
    u64 sign;
    for (i = 0; i < 8; i++) { t[i] = a.v[i]; t[8 + i] = 0; }
    if (big_is_zero(a)) { *r = a; return 0; }
    if (n >= 512) return 1;
    {
        u64 limb = n / 64, bit = n % 64;
        if (limb) {
            for (j = 15; j >= 0; j--)
                t[j] = j >= (int)limb ? t[j - limb] : 0;
        }
        if (bit) {
            u64 carry = 0;
            for (j = 0; j < 16; j++) {
                u64 nc = t[j] >> (64 - bit);
                t[j] = (t[j] << bit) | carry;
                carry = nc;
            }
        }
    }
    /* representable iff the upper half is the sign extension of bit 511 */
    sign = (t[7] >> 63) ? 0xFFFFFFFFFFFFFFFFull : 0;
    ok = 1;
    for (i = 8; i < 16; i++)
        if (t[i] != sign) ok = 0;
    for (i = 0; i < 8; i++) r->v[i] = t[i];
    return ok ? 0 : 1;
}



static void big_shr(Big *r, Big a, u64 n)
{
    u64 fill = big_is_neg(a) ? 0xFFFFFFFFFFFFFFFFull : 0;
    u64 limb = n / 64, bit = n % 64;
    int j;
    if (n >= 512) {
        for (j = 0; j < 8; j++) r->v[j] = fill;
        return;
    }
    for (j = 0; j < 8; j++)
        r->v[j] = (j + limb < 8) ? a.v[j + limb] : fill;
    if (bit) {
        for (j = 0; j < 8; j++) {
            u64 hi = (j + 1 < 8 && j + 1 + limb < 8) ? r->v[j + 1] :
                     (j + 1 + limb < 8 ? 0 : fill);
            r->v[j] = (r->v[j] >> bit) | (hi << (64 - bit));
        }
    }
}



/* exact 512/512 magnitude division, restoring, bitwise (compile-time
   only: at most 512 shift-subtract steps) */
static void mag_divmod(Big *q, Big *r, Big ma, Big mb)
{
    Big rem;
    int i, j;
    for (j = 0; j < 8; j++) { rem.v[j] = 0; q->v[j] = 0; }
    for (i = 511; i >= 0; i--) {
        u64 bit = (ma.v[i / 64] >> (i % 64)) & 1;
        u64 carry = 0, carry2 = 0;
        /* rem = rem << 1 | bit */
        for (j = 0; j < 8; j++) {
            u64 nc = rem.v[j] >> 63;
            rem.v[j] = (rem.v[j] << 1) | carry;
            carry = nc;
        }
        rem.v[0] |= bit;
        /* compare rem >= mb */
        {
            int ge = 0;
            for (j = 7; j >= 0; j--) {
                if (rem.v[j] != mb.v[j]) { ge = rem.v[j] > mb.v[j]; break; }
                if (j == 0) ge = 1;
            }
            if (ge) {
                /* rem -= mb */
                for (j = 0; j < 8; j++) {
                    u64 sub = mb.v[j] + carry2;
                    u64 ovf = sub < carry2;
                    carry2 = ovf | (rem.v[j] < sub);
                    rem.v[j] = rem.v[j] - sub;
                }
                q->v[i / 64] |= 1ull << (i % 64);
            }
        }
    }
    *r = rem;
}



static int big_divmod(Big *q, Big *r, Big a, Big b)
{
    Big ma, mb, mq, mr;
    int neg_q, neg_r;
    if (big_is_zero(b)) return 1;   /* unreachable: sema rejects */
    /* magnitudes (a, b cannot be 2^511: any op producing it failed above) */
    if (big_is_neg(a)) { if (big_neg(&ma, a)) return 1; }
    else ma = a;
    if (big_is_neg(b)) { if (big_neg(&mb, b)) return 1; }
    else mb = b;
    mag_divmod(&mq, &mr, ma, mb);
    neg_q = (big_is_neg(a) != big_is_neg(b));
    neg_r = big_is_neg(a);
    if (neg_q) { if (big_neg(&mq, mq)) return 1; }
    if (neg_r) { if (big_neg(&mr, mr)) return 1; }
    *q = mq;
    *r = mr;
    return 0;
}



static int big_is_neg_v(Big a) { return big_is_neg(a); }



/* high half of a 64x64 -> 128 product */
static u64 mulhi(u64 a, u64 b)
{
    u32 al = (u32)a, ah = (u32)(a >> 32), bl = (u32)b, bh = (u32)(b >> 32);
    u64 ll = (u64)al * bl;
    u64 lh = (u64)al * bh;
    u64 hl = (u64)ah * bl;
    u64 hh = (u64)ah * bh;
    u64 mid = (ll >> 32) + (lh & 0xFFFFFFFFull) + (hl & 0xFFFFFFFFull);
    return hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
}



/* fold one expression into *out; returns 0 on success */
static int fold_expr(Codegen *g, const Expr *e, Big *out)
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
        *out = big_u64(e->u.int_val);
        return 0;
    case EX_BOOL_LIT:
        *out = big_u64(e->u.bool_val);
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
        *out = big_u64(t->t.width);
        return 0;
    case EX_UNARY:
        if (fold_expr(g, e->u.un.operand, &a)) return 1;
        if (e->op == U_NEG) {
            if (big_neg(out, a)) { fail(g, "constant out of range"); return 1; }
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
        case B_ADD: if (big_add(out, a, b)) { fail(g, "constant out of range"); return 1; } return 0;
        case B_SUB: if (big_sub(out, a, b)) { fail(g, "constant out of range"); return 1; } return 0;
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
            if (big_is_zero(b)) { fail(g, "division by zero in constant"); return 1; }
            if (big_divmod(&a, &b, a, b)) { fail(g, "constant out of range"); return 1; }
            *out = e->op == B_DIV ? a : b;
            return 0;
        case B_SHL:
            if (big_is_neg_v(b)) { fail(g, "negative shift count in constant"); return 1; }
            /* counts above u64 stay out of range for any nonzero value */
            if (b.v[1] | b.v[2] | b.v[3] | b.v[4] | b.v[5] | b.v[6] | b.v[7]) {
                if (big_is_zero(a)) { *out = a; return 0; }
                fail(g, "constant out of range");
                return 1;
            }
            if (big_shl(out, a, b.v[0])) { fail(g, "constant out of range"); return 1; }
            return 0;
        case B_SHR:
            if (big_is_neg_v(b)) { fail(g, "negative shift count in constant"); return 1; }
            /* a count above u64 shifts everything out: arithmetic fill */
            if (b.v[1] | b.v[2] | b.v[3] | b.v[4] | b.v[5] | b.v[6] | b.v[7])
                big_shr(out, a, 512);
            else
                big_shr(out, a, b.v[0]);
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
