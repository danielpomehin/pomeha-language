/* sema_big: big_bitop, big_fits_prim, big_cast. */

#include "sema_big_priv.h"

/* Two's-complement bitwise ops on unbounded values: both operands are
   sign-extended to a common width (their own bits plus one sign limb),
   the op applies limb-wise, and the result is read back with its top
   bit as the sign. */
Big *big_bitop(Sema *sm, const Big *a, const Big *b, u8 op, Span sp)
{
    u32 w = (a->n > b->n ? a->n : b->n) + 1;
    u32 i;
    u32 *ta = arena_alloc(&sm->arena, (u64)w * 4);
    u32 *tb = arena_alloc(&sm->arena, (u64)w * 4);
    u32 *tr = arena_alloc(&sm->arena, (u64)w * 4);
    Big *r;
    int neg_result;
    if (ta == NULL || tb == NULL || tr == NULL) {
        fail_static(sm, sp, "constant expression too large");
        return NULL;
    }
    for (i = 0; i < w; i++) {
        u32 va = i < a->n ? a->limbs[i] : 0;
        u32 vb = i < b->n ? b->limbs[i] : 0;
        if (a->sign < 0)
            va = ~va;
        if (b->sign < 0)
            vb = ~vb;
        ta[i] = va;
        tb[i] = vb;
    }
    if (a->sign < 0) {          /* ~m + 1: two's complement of -m */
        for (i = 0; i < w && ++ta[i] == 0; i++)
            ;
    }
    if (b->sign < 0) {
        for (i = 0; i < w && ++tb[i] == 0; i++)
            ;
    }
    for (i = 0; i < w; i++) {
        switch (op) {
        case 0: tr[i] = ta[i] & tb[i]; break;
        case 1: tr[i] = ta[i] | tb[i]; break;
        default: tr[i] = ta[i] ^ tb[i]; break;
        }
    }
    neg_result = (tr[w - 1] >> 31) != 0;
    if (neg_result) {           /* read back: -(~tr + 1) */
        for (i = 0; i < w; i++)
            tr[i] = ~tr[i];
        for (i = 0; i < w && ++tr[i] == 0; i++)
            ;
    }
    r = big_new(sm, w, sp);
    if (r == NULL)
        return NULL;
    for (i = 0; i < w; i++)
        r->limbs[i] = tr[i];
    r->n = mag_trim(r->limbs, w);
    r->sign = r->n ? (neg_result ? -1 : 1) : 0;
    return r;
}

/* Does v fit the primitive type t (syntax.md §4.1 ranges)? */
int big_fits_prim(Sema *sm, const Big *v, const Type *t, Span sp)
{
    Big *bound;
    int fits;
    if (v->sign == 0)
        return 1;
    if (!is_signed_prim(t)) {
        /* unsigned: 0 <= v <= 2^width - 1 */
        u64 maxv = prim_width(t) == 8 ? 0 : ((u64)1 << (8 * prim_width(t))) - 1;
        if (prim_width(t) == 8)
            return v->sign > 0 && v->n <= 2;   /* < 2^64 by construction */
        if (v->sign < 0)
            return 0;
        bound = big_u64(sm, maxv, sp);
        if (bound == NULL)
            return 0;
        fits = mag_cmp(v->limbs, v->n, bound->limbs, bound->n) <= 0;
        return fits;
    }
    /* signed: -2^(w-1) <= v <= 2^(w-1) - 1 */
    {
        u64 half = (u64)1 << (8 * prim_width(t) - 1);
        if (v->sign > 0) {
            bound = big_u64(sm, half - 1, sp);
            if (bound == NULL)
                return 0;
            return mag_cmp(v->limbs, v->n, bound->limbs, bound->n) <= 0;
        }
        bound = big_u64(sm, half, sp);
        if (bound == NULL)
            return 0;
        return mag_cmp(v->limbs, v->n, bound->limbs, bound->n) <= 0;
    }
}

/* An `as` cast on a constant: the value modulo 2^width, read in the
   target type (syntax.md §8.7); pointers have width 64. The result
   always fits the target, so the caller records the cast type instead
   of re-checking a fit. */
Big *big_cast(Sema *sm, const Big *v, const Type *t, Span sp)
{
    u64 mask, r, mag;
    u32 w;
    Big *b;
    if (v->sign == 0)
        return big_copy(sm, v, sp);
    w = (t->kind == TY_PTR) ? 64 : (u32)(8 * prim_width(t));
    mask = (w == 64) ? ~(u64)0 : (((u64)1 << w) - 1);
    r = 0;
    if (v->n > 0)
        r = v->limbs[0];
    if (v->n > 1 && w > 32)
        r |= (u64)v->limbs[1] << 32;
    r &= mask;
    if (v->sign < 0)
        r = (mask - r + 1) & mask;   /* (-m) mod 2^w */
    if (t->kind == TY_PTR || !is_signed_prim(t))
        return big_u64(sm, r, sp);
    /* signed target: a set high bit reads as negative (syntax.md §8.7) */
    if (((r >> (w - 1)) & 1) == 0)
        return big_u64(sm, r, sp);
    mag = (w == 64) ? ((u64)0 - r) : ((((u64)1 << w) - r) & mask);
    if (w < 64) {
        b = big_u64(sm, mag, sp);
        if (b == NULL)
            return NULL;
        b->sign = -1;
        return b;
    }
    b = big_new(sm, 2, sp);
    if (b == NULL)
        return NULL;
    b->limbs[0] = (u32)mag;
    b->limbs[1] = (u32)(mag >> 32);
    b->n = mag_trim(b->limbs, 2);
    b->sign = b->n ? -1 : 0;
    return b;
}
