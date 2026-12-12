/* codegen_fold: codegen_fold_big_u64, codegen_fold_big_is_zero, codegen_fold_big_is_neg, codegen_fold_big_add, codegen_fold_big_neg, codegen_fold_big_sub, big_not,.... */

#include "codegen_fold_priv.h"

/* ---- compile-time folding (syntax.md §6.3 const initializers and §8.6
   L3 plus the §8.8 size_of leaves: unbounded integer arithmetic, each
   `as` applies §8.7; the working precision is 512 bits and a value that
   leaves it is a fail-fast diagnostic, never a wraparound) ---- */
Big codegen_fold_big_u64(u64 v)
{
    Big r;
    int i;
    r.v[0] = v;
    for (i = 1; i < 8; i++) r.v[i] = 0;
    return r;
}

int codegen_fold_big_is_zero(Big a)
{
    int i;
    for (i = 0; i < 8; i++)
        if (a.v[i]) return 0;
    return 1;
}

int codegen_fold_big_is_neg(Big a) { return (a.v[7] >> 63) != 0; }

int codegen_fold_big_add(Big *r, Big a, Big b)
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
    if (codegen_fold_big_is_neg(a) == codegen_fold_big_is_neg(b) && codegen_fold_big_is_neg(*r) != codegen_fold_big_is_neg(a))
        return 1;   /* unbounded result leaves 512-bit two's complement */
    return 0;
}

int codegen_fold_big_neg(Big *r, Big a)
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

int codegen_fold_big_sub(Big *r, Big a, Big b)
{
    Big nb;
    if (codegen_fold_big_neg(&nb, b)) return 1;
    return codegen_fold_big_add(r, a, nb);
}

/* bitwise not: ~x = -x-1, exact on the two's-complement form */
void big_not(Big *r, Big a)
{
    int i;
    for (i = 0; i < 8; i++) r->v[i] = ~a.v[i];
}

void big_bit(Big *r, Big a, Big b, int op)
{
    int i;
    for (i = 0; i < 8; i++)
        r->v[i] = op == 0 ? (a.v[i] & b.v[i])
                : op == 1 ? (a.v[i] ^ b.v[i])
                          : (a.v[i] | b.v[i]);
}

int codegen_fold_big_shl(Big *r, Big a, u64 n)
{
    u64 t[16];
    int i, j, ok;
    u64 sign;
    for (i = 0; i < 8; i++) { t[i] = a.v[i]; t[8 + i] = 0; }
    if (codegen_fold_big_is_zero(a)) { *r = a; return 0; }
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

void codegen_fold_big_shr(Big *r, Big a, u64 n)
{
    u64 fill = codegen_fold_big_is_neg(a) ? 0xFFFFFFFFFFFFFFFFull : 0;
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
void codegen_fold_mag_divmod(Big *q, Big *r, Big ma, Big mb)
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

int codegen_fold_big_divmod(Big *q, Big *r, Big a, Big b)
{
    Big ma, mb, mq, mr;
    int neg_q, neg_r;
    if (codegen_fold_big_is_zero(b)) return 1;   /* unreachable: sema rejects */
    /* magnitudes (a, b cannot be 2^511: any op producing it failed above) */
    if (codegen_fold_big_is_neg(a)) { if (codegen_fold_big_neg(&ma, a)) return 1; }
    else ma = a;
    if (codegen_fold_big_is_neg(b)) { if (codegen_fold_big_neg(&mb, b)) return 1; }
    else mb = b;
    codegen_fold_mag_divmod(&mq, &mr, ma, mb);
    neg_q = (codegen_fold_big_is_neg(a) != codegen_fold_big_is_neg(b));
    neg_r = codegen_fold_big_is_neg(a);
    if (neg_q) { if (codegen_fold_big_neg(&mq, mq)) return 1; }
    if (neg_r) { if (codegen_fold_big_neg(&mr, mr)) return 1; }
    *q = mq;
    *r = mr;
    return 0;
}

int big_is_neg_v(Big a) { return codegen_fold_big_is_neg(a); }

/* high half of a 64x64 -> 128 product */
u64 mulhi(u64 a, u64 b)
{
    u32 al = (u32)a, ah = (u32)(a >> 32), bl = (u32)b, bh = (u32)(b >> 32);
    u64 ll = (u64)al * bl;
    u64 lh = (u64)al * bh;
    u64 hl = (u64)ah * bl;
    u64 hh = (u64)ah * bh;
    u64 mid = (ll >> 32) + (lh & 0xFFFFFFFFull) + (hl & 0xFFFFFFFFull);
    return hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
}
