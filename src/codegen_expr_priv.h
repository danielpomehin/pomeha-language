/* codegen_expr.c — pomeha stage 4, expression emission (docs/backend.md
   §4–§5): value and address generation for every expression node, calls,
   and the member-by-member stores of composite literals.

   Struct fields (syntax.md §4.6, addition A1) are pure base+offset
   addressing: a field view carries one constant displacement, loads and
   stores keep the field's own width. Union members (ast.md §7.1) reuse
   the same machinery with the member offset pinned to 0: a union literal
   lowers zero-then-store. Narrow values are re-extended to the canonical
   64-bit form after every narrow operation. No ABI change: a struct never
   crosses a call boundary (storage, not a value). */

#ifndef POMEHA_CODEGEN_EXPR_PRIV_H
#define POMEHA_CODEGEN_EXPR_PRIV_H

#include "codegen.h"

#include "codegen_internal.h"

void reext(Codegen *g, int r, const CGTyS *t);

int jcc_of(int op, int sign);

int load_ext(const CGTyS *t);

void load_mem(Codegen *g, int r, int base, s32 disp, const CGTyS *t);

int gen_expr_slot(Codegen *g, const Expr *e, const CGTyS *hint, u32 base);

int gen_elem_base(Codegen *g, const Expr *e, int r, u32 base);

void imul_ri(Codegen *g, int dst, int rm, s32 imm);

int gen_value_reg(Codegen *g, const Expr *e, const CGTyS *hint, int r, u32 base);

int gen_addr(Codegen *g, const Expr *e, int r, u32 base);

int emit_call(Codegen *g, u32 fn_label, const Expr *args, u32 nargs,
                     Slice callee_name, u32 base);

int gen_member_init(Codegen *g, const Expr *e, const CGTyS *t, u32 off);

void cg_union_lit(Codegen *g, const Expr *lit);

#endif
