/* sema_big.c — pomeha stage 3, unbounded big-integer arithmetic
   (docs/syntax.md §8.6: constant folding with intermediates far above 64
   bits; architecture.md §3: a value that leaves the working range is a
   fail-fast diagnostic, never a wraparound emulation).

   Representation: magnitude in LE u32 limbs, always trimmed (no leading
   zero limbs) plus an int32_t sign; zero is sign 0. Every value lives in
   the sema arena (ast.md §10 memory model), so allocation failure is a
   fail-fast error. */

#ifndef POMEHA_SEMA_BIG_PRIV_H
#define POMEHA_SEMA_BIG_PRIV_H

#include <stddef.h>   /* NULL: freestanding header, no library functions */

#include "sema.h"

#include "sema_internal.h"

Big *big_new(Sema *sm, u32 limbs, Span sp);

u32 mag_trim(const u32 *l, u32 n);

u32 mag_bits(const u32 *l, u32 n)   /* n >= 1, top limb nonzero */;

u32 mag_add(u32 *r, const u32 *a, u32 na, const u32 *b, u32 nb);

u32 mag_sub(u32 *r, const u32 *a, u32 na, const u32 *b, u32 nb);

int mag_cmp(const u32 *a, u32 na, const u32 *b, u32 nb);

u32 mag_mul(u32 *r, const u32 *a, u32 na, const u32 *b, u32 nb);

void sema_big_mag_divmod(const u32 *a, u32 na, const u32 *b, u32 nb,
                       u32 *q, u32 *nq, u32 *r, u32 *nr);

Big *big_copy(Sema *sm, const Big *v, Span sp);

Big *big_u64(Sema *sm, u64 v, Span sp);

Big *big_neg(Sema *sm, const Big *v, Span sp);

int big_is_zero(const Big *v);

int big_is_neg(const Big *v);

Big *big_add(Sema *sm, const Big *a, const Big *b, Span sp);

Big *big_sub(Sema *sm, const Big *a, const Big *b, Span sp);

Big *big_mul(Sema *sm, const Big *a, const Big *b, Span sp);

Big *big_divmod(Sema *sm, const Big *a, const Big *b, int want_rem,
                       Span sp);

Big *big_shl(Sema *sm, const Big *a, u64 cnt, Span sp);

Big *big_shr(Sema *sm, const Big *a, u64 cnt, Span sp);

Big *big_bitop(Sema *sm, const Big *a, const Big *b, u8 op, Span sp);

int big_fits_prim(Sema *sm, const Big *v, const Type *t, Span sp);

Big *big_cast(Sema *sm, const Big *v, const Type *t, Span sp);

#endif
