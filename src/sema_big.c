/* sema_big.c — pomeha stage 3, unbounded big-integer arithmetic
   (docs/syntax.md §8.6: constant folding with intermediates far above 64
   bits; architecture.md §3: a value that leaves the working range is a
   fail-fast diagnostic, never a wraparound emulation).

   Representation: magnitude in LE u32 limbs, always trimmed (no leading
   zero limbs) plus an int32_t sign; zero is sign 0. Every value lives in
   the sema arena (ast.md §10 memory model), so allocation failure is a
   fail-fast error. */
#include <stddef.h>   /* NULL: freestanding header, no library functions */
#include "sema.h"
#include "sema_internal.h"
   /* magnitude LE, trimmed */

static Big *big_new(Sema *sm, u32 limbs, Span sp)
{
    Big *b = arena_alloc(&sm->arena, sizeof(Big));
    if (b == NULL) {
        fail_static(sm, sp, "constant expression too large");
        return NULL;
    }
    if (limbs > 0) {
        u32 i;
        b->limbs = arena_alloc(&sm->arena, (u64)limbs * 4);
        if (b->limbs == NULL) {
            fail_static(sm, sp, "constant expression too large");
            return NULL;
        }
        /* the arena is reused across runs and never cleared: every limb a
           routine does not write must still read as 0 */
        for (i = 0; i < limbs; i++)
            b->limbs[i] = 0;
    } else {
        b->limbs = NULL;
    }
    b->n = 0;
    b->sign = 0;
    return b;
}



static u32 mag_trim(const u32 *l, u32 n)
{
    while (n > 0 && l[n - 1] == 0)
        n--;
    return n;
}



 u32 mag_bits(const u32 *l, u32 n)   /* n >= 1, top limb nonzero */
{
    u32 top = l[n - 1];
    u32 b = (n - 1) * 32;
    while (top > 0) {
        b++;
        top >>= 1;
    }
    return b;
}



/* r = a + b, r capacity >= max(na, nb) + 1; returns the trimmed count. */
static u32 mag_add(u32 *r, const u32 *a, u32 na, const u32 *b, u32 nb)
{
    u64 carry = 0;
    u32 n = na > nb ? na : nb;
    u32 i;
    for (i = 0; i < n; i++) {
        u64 s = carry;
        if (i < na)
            s += a[i];
        if (i < nb)
            s += b[i];
        r[i] = (u32)s;
        carry = s >> 32;
    }
    if (carry) {
        r[n] = (u32)carry;
        n++;
    }
    return n;
}



/* r = a - b with a >= b; returns the trimmed count. */
static u32 mag_sub(u32 *r, const u32 *a, u32 na, const u32 *b, u32 nb)
{
    u32 borrow = 0;
    u32 i;
    for (i = 0; i < na; i++) {
        u64 s = (u64)a[i] - borrow - (i < nb ? (u64)b[i] : 0);
        r[i] = (u32)s;
        borrow = (s >> 63) & 1;   /* high bit set when the limb borrowed */
    }
    return mag_trim(r, na);
}



static int mag_cmp(const u32 *a, u32 na, const u32 *b, u32 nb)
{
    if (na != nb)
        return na < nb ? -1 : 1;
    {
        u32 i = na;
        while (i > 0) {
            i--;
            if (a[i] != b[i])
                return a[i] < b[i] ? -1 : 1;
        }
    }
    return 0;
}



/* r = a * b, r capacity >= na + nb; returns the trimmed count. */
static u32 mag_mul(u32 *r, const u32 *a, u32 na, const u32 *b, u32 nb)
{
    u32 n = na + nb;
    u32 i, j;
    for (i = 0; i < n; i++)
        r[i] = 0;
    for (i = 0; i < na; i++) {
        u64 carry = 0;
        for (j = 0; j < nb; j++) {
            u64 s = (u64)a[i] * b[j] + r[i + j] + carry;
            r[i + j] = (u32)s;
            carry = s >> 32;
        }
        {
            u32 k = i + nb;
            while (carry > 0) {
                u64 s = (u64)r[k] + carry;
                r[k] = (u32)s;
                carry = s >> 32;
                k++;
            }
        }
    }
    return mag_trim(r, n);
}



/* Truncating division (toward zero, syntax.md §8.5): q and r limbs hold
   a / b and a % b; b != 0 (the caller reports division by zero). */
static void mag_divmod(const u32 *a, u32 na, const u32 *b, u32 nb,
                       u32 *q, u32 *nq, u32 *r, u32 *nr)
{
    u32 bits = mag_bits(a, na);
    u32 r_n = 0;
    u32 i;
    for (i = 0; i < na; i++)
        q[i] = 0;
    i = bits;
    while (i > 0) {
        u32 hi;
        i--;
        /* r = r * 2 + bit i of a */
        hi = (a[i >> 5] >> (i & 31)) & 1u;
        {
            u32 k;
            for (k = 0; k < r_n; k++) {
                u32 nx = (r[k] << 1) | hi;
                hi = r[k] >> 31;
                r[k] = nx;
            }
            if (hi) {
                r[r_n] = hi;
                r_n++;
            }
        }
        if (mag_cmp(r, r_n, b, nb) >= 0) {
            u32 borrow = 0, k;
            for (k = 0; k < r_n; k++) {
                u64 s = (u64)r[k] - borrow - (k < nb ? (u64)b[k] : 0);
                r[k] = (u32)s;
                borrow = (s >> 63) & 1;
            }
            r_n = mag_trim(r, r_n);
            q[i >> 5] |= 1u << (i & 31);
        }
    }
    *nq = mag_trim(q, na);
    *nr = r_n;
}



static Big *big_copy(Sema *sm, const Big *v, Span sp)
{
    Big *b = big_new(sm, v->n, sp);
    u32 i;
    if (b == NULL)
        return NULL;
    for (i = 0; i < v->n; i++)
        b->limbs[i] = v->limbs[i];
    b->n = v->n;
    b->sign = v->sign;
    return b;
}



 Big *big_u64(Sema *sm, u64 v, Span sp)
{
    Big *b = big_new(sm, 2, sp);
    if (b == NULL)
        return NULL;
    b->limbs[0] = (u32)v;
    b->limbs[1] = (u32)(v >> 32);
    b->n = mag_trim(b->limbs, 2);
    b->sign = b->n ? 1 : 0;
    return b;
}



 Big *big_neg(Sema *sm, const Big *v, Span sp)
{
    Big *b = big_copy(sm, v, sp);
    if (b == NULL)
        return NULL;
    b->sign = -b->sign;
    return b;
}



 int big_is_zero(const Big *v) { return v->sign == 0; }


 int big_is_neg(const Big *v)  { return v->sign < 0; }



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
    mag_divmod(a->limbs, a->n, b->limbs, b->n, q->limbs, &nq, r->limbs, &nr);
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
