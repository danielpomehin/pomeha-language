/* sema.c — pomeha stage 3 core: shared helpers, the type-tree check and
   the pipeline entry points (docs/syntax.md v0.4 §2–§11, docs/ast.md).

   The stage checks the T9 AST and never rewrites it: everything the walk
   computes lives in Sema's own structures (docs/ast.md). Its files:
   - sema.c          message/format helpers, the primitive predicates and
                     type equality, check_type (the type-tree check) and
                     sema_check_size_of, sema_init/sema_run;
   - sema_big.c      unbounded big-integer arithmetic (magnitude LE limbs);
   - sema_const.c    compile-time constant evaluation (§8.6 L3);
   - sema_names.c    name resolution (locals/tops) and the union literal
                     and member checks of §4.7;
   - sema_expr.c     type_expr — the expression typing rules;
   - sema_stmt.c     statement walking, termination checks, global
                     initializer checks, walk_decl;
   - sema_layout.c   composite layout (struct/union rows, offsets, sizes).
   The file-static internals shared by the stage files live in
   sema_internal.h; sema.h is the stage's only public contract.

   Reporting: the sticky first-error model (parser.h) — once err is 1,
   later sema_run calls return 1 without side effects. No C library: all
   formatting into err_buf is manual (architecture.md §2). */

#ifndef POMEHA_SEMA_PRIV_H
#define POMEHA_SEMA_PRIV_H

#include <stddef.h>   /* NULL: freestanding header, no library functions */

#include "sema.h"

#include "sema_internal.h"

void buf_u64(Buf *bf, u64 v);

const char *prim_name(u8 prim);

void buf_type(Buf *bf, const Type *t, const u8 *src);

void fail_expected(Sema *sm, Span sp, const Type *want,
                          const Type *found);

void fail_expected_str(Sema *sm, Span sp, const Type *want,
                              const char *found);

void fail_op(Sema *sm, Span sp, const char *kind, const char *op,
                    const char *tail);

void fail_2u(Sema *sm, Span sp, const char *pre, u64 a,
                    const char *mid, u64 b);

void fail_fit(Sema *sm, Span sp, const Type *t, int literal);

int is_int_prim(const Type *t);

int is_signed_prim(const Type *t);

u8 prim_width(const Type *t)   /* bytes */;

const SemaStruct *as_struct(Sema *sm, const Type *t);

int type_eq(Sema *sm, const Type *a, const Type *b);

const Type *mk_ptr(Sema *sm, const Type *inner, Span sp);

int check_type(Sema *sm, const Type *t, Span sp, int ctx);

int sema_check_size_of(Sema *sm, const Expr *e);

int lvalue_form(const Expr *e);

void sema_init(Sema *sm, const u8 *src);

int sema_run(Sema *sm, const Program *prog);

extern const Type T_BOOL;

extern const Type T_I64;

extern const Type T_U64;

extern _Alignas(8) u8 sema_mem[SEMA_ARENA_BYTES];

#endif
