/* sema_big: big_add, big_sub, big_mul, big_divmod, big_shl, big_shr. */

#include "sema_big_priv.h"

Big *big_add(Sema *sm, const Big *a, const Big *b, Span sp)
{
    Big *r;
    if (a->sign == 0)
        return big_copy(sm, b, sp);
    if (b->sign == 0)
        return big_copy(sm, a, sp);
    if (a->sign == b->sign) {
        r = big_new(sm, (a->n > b->n ? a->n : b->n) + 1, sp);
        if (r == NULL)
            return NULL;
        r->n = mag_add(r->limbs, a->limbs, a->n, b->limbs, b->n);
        r->sign = a->sign;
        return r;
    }
    /* opposite signs: subtract the smaller magnitude from the larger */
    {
        int c = mag_cmp(a->limbs, a->n, b->limbs, b->n);
        if (c == 0) {
            r = big_new(sm, 0, sp);
            if (r == NULL)
                return NULL;
            return r;   /* zero */
        }
        r = big_new(sm, a->n > b->n ? a->n : b->n, sp);
        if (r == NULL)
            return NULL;
        if (c > 0) {
            r->n = mag_sub(r->limbs, a->limbs, a->n, b->limbs, b->n);
            r->sign = a->sign;
        } else {
            r->n = mag_sub(r->limbs, b->limbs, b->n, a->limbs, a->n);
            r->sign = b->sign;
        }
        return r;
    }
}

Big *big_sub(Sema *sm, const Big *a, const Big *b, Span sp)
{
    Big *nb = big_neg(sm, b, sp);
    Big *r;
    if (nb == NULL)
        return NULL;
    r = big_add(sm, a, nb, sp);
    return r;
}

Big *big_mul(Sema *sm, const Big *a, const Big *b, Span sp)
{
    Big *r;
    if (a->sign == 0 || b->sign == 0) {
        r = big_new(sm, 0, sp);
        if (r == NULL)
            return NULL;
        return r;
    }
    r = big_new(sm, a->n + b->n, sp);
    if (r == NULL)
        return NULL;
    r->n = mag_mul(r->limbs, a->limbs, a->n, b->limbs, b->n);
    if (r->n == 0)
        r->sign = 0;
    else
        r->sign = a->sign * b->sign;
    return r;
}

Big *big_divmod(Sema *sm, const Big *a, const Big *b, int want_rem,
                       Span sp)
{
    Big *q, *r;
    u32 nq, nr;
    if (a->sign == 0) {
        q = big_new(sm, 0, sp);
        if (q == NULL)
            return NULL;
        return q;   /* 0 / b = 0, 0 % b = 0 */
    }
    q = big_new(sm, a->n, sp);
    r = big_new(sm, b->n + 1, sp);   /* one spare limb while shifting up */
    if (q == NULL || r == NULL)
        return NULL;
    sema_big_mag_divmod(a->limbs, a->n, b->limbs, b->n, q->limbs, &nq, r->limbs, &nr);
    q->n = nq;
    r->n = nr;
    if (want_rem) {
        /* % takes the sign of the dividend (syntax.md §8.5) */
        r->sign = nr ? a->sign : 0;
        return r;
    }
    q->sign = nq ? a->sign * b->sign : 0;
    return q;
}

Big *big_shl(Sema *sm, const Big *a, u64 cnt, Span sp)
{
    Big *r;
    u32 lshift = (u32)(cnt & 31);
    u64 words = cnt >> 5;
    u64 newn64;
    u32 i;
    if (a->sign == 0 || cnt == 0)
        return big_copy(sm, a, sp);
    newn64 = (u64)a->n + words + 1;
    if (newn64 > 0x7fffffffuLL) {
        fail_static(sm, sp, "constant expression too large");
        return NULL;
    }
    r = big_new(sm, (u32)newn64, sp);
    if (r == NULL)
        return NULL;
    for (i = 0; i < (u32)words; i++)
        r->limbs[i] = 0;
    {
        u32 carry = 0;
        for (i = 0; i < a->n; i++) {
            u32 lo = a->limbs[i] << lshift;
            u32 hi = lshift ? (a->limbs[i] >> (32 - lshift)) : 0;
            r->limbs[i + words] = lo | carry;
            carry = hi;
        }
        r->limbs[a->n + (u32)words] = carry;
    }
    r->n = mag_trim(r->limbs, (u32)newn64);
    r->sign = r->n ? a->sign : 0;
    return r;
}

Big *big_shr(Sema *sm, const Big *a, u64 cnt, Span sp)
{
    /* >> is floor(x / 2^cnt): for a >= 0 the plain shift; for a < 0 the
       value is -ceil(m / 2^cnt), i.e. -(q + 1) when bits drop. */
    Big *r;
    u32 rshift = (u32)(cnt & 31);
    u64 words = cnt >> 5;
    int dropped = 0;
    u32 qn, i, lo;
    if (a->sign == 0)
        return big_copy(sm, a, sp);
    if (words >= (u64)a->n) {
        dropped = 1;            /* the whole magnitude is below 2^cnt */
        qn = 0;
    } else {
        for (i = 0; i < (u32)words; i++)
            if (a->limbs[i] != 0) {
                dropped = 1;
                break;
            }
        if (!dropped && rshift != 0 &&
            (a->limbs[words] & ((1u << rshift) - 1)) != 0)
            dropped = 1;
        qn = a->n - (u32)words;
    }
    r = big_new(sm, qn ? qn : 1, sp);
    if (r == NULL)
        return NULL;
    if (qn == 0) {
        r->n = 0;
        r->sign = 0;
    } else {
        lo = 0;
        for (i = 0; i < qn; i++) {
            u32 src = a->limbs[i + (u32)words];
            u32 nx = (src >> rshift) | (rshift ? (lo << (32 - rshift)) : 0);
            lo = src;
            r->limbs[i] = nx;
        }
        r->n = mag_trim(r->limbs, qn);
        r->sign = r->n ? 1 : 0;
    }
    if (a->sign < 0) {
        if (dropped) {
            Big *one = big_u64(sm, 1, sp);
            if (one == NULL)
                return NULL;
            {
                Big *q1 = big_add(sm, r, one, sp);
                if (q1 == NULL)
                    return NULL;
                r = q1;
            }
        }
        if (r->sign != 0)
            r->sign = -1;
    }
    return r;
}
