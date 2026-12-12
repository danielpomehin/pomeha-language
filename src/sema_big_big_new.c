/* sema_big: big_new, mag_trim, mag_bits, mag_add, mag_sub, mag_cmp, mag_mul, sema_big_mag_divmod, big_copy, big_u64, big_neg, big_is_zero, big_is_neg. */

#include "sema_big_priv.h"

Big *big_new(Sema *sm, u32 limbs, Span sp)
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

u32 mag_trim(const u32 *l, u32 n)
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
u32 mag_add(u32 *r, const u32 *a, u32 na, const u32 *b, u32 nb)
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
u32 mag_sub(u32 *r, const u32 *a, u32 na, const u32 *b, u32 nb)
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

int mag_cmp(const u32 *a, u32 na, const u32 *b, u32 nb)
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
u32 mag_mul(u32 *r, const u32 *a, u32 na, const u32 *b, u32 nb)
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
void sema_big_mag_divmod(const u32 *a, u32 na, const u32 *b, u32 nb,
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

Big *big_copy(Sema *sm, const Big *v, Span sp)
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
