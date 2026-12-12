/* codegen_fold.c — pomeha stage 4, compile-time constant folding
   (docs/syntax.md §8.6 L3, docs/backend.md §3).

   Constant subexpressions fold in unbounded arithmetic: a 512-bit two's
   complement working precision, LE limbs. A value that leaves that range
   is a fail-fast diagnostic (architecture.md §3) — no guessing, no
   wraparound emulation. size_of(T) forms (§8.8) fold through the same
   derived type views every other layout decision consumes; both targets
   emit the identical immediate. */

#ifndef POMEHA_CODEGEN_FOLD_PRIV_H
#define POMEHA_CODEGEN_FOLD_PRIV_H

#include "codegen.h"

#include "codegen_internal.h"

typedef struct { u64 v[8]; } Big;

Big codegen_fold_big_u64(u64 v);

int codegen_fold_big_is_zero(Big a);

int codegen_fold_big_is_neg(Big a);

int codegen_fold_big_add(Big *r, Big a, Big b);

int codegen_fold_big_neg(Big *r, Big a);

int codegen_fold_big_sub(Big *r, Big a, Big b);

void big_not(Big *r, Big a);

void big_bit(Big *r, Big a, Big b, int op);

int codegen_fold_big_shl(Big *r, Big a, u64 n);

void codegen_fold_big_shr(Big *r, Big a, u64 n);

void codegen_fold_mag_divmod(Big *q, Big *r, Big ma, Big mb);

int codegen_fold_big_divmod(Big *q, Big *r, Big a, Big b);

int big_is_neg_v(Big a);

u64 mulhi(u64 a, u64 b);

int fold_expr(Codegen *g, const Expr *e, Big *out);

int is_foldable(const Expr *e);

int fold_imm(Codegen *g, const Expr *e, const CGTyS *t, u64 *imm);

#endif
