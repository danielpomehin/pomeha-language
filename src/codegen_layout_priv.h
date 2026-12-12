/* codegen_layout.c — pomeha stage 4: the composite layout area, split out
   of codegen.c (T59). ty_of_ast builds the derived type views of
   primitives, pointers, arrays and struct/union types; cg_member_layout
   and the public cg_union_size / cg_union_align compute the Decl-only
   union layout facts (codegen.h §union emission). Composite sizes and
   alignments are consumed from stage 3's recorded layout-fact rows
   (sema.h SemaStruct, published by codegen_set_sema, T61); the struct
   and union formulas below are the single fallback home for runs without
   rows (host unit tests over hand-built ASTs) — no second copy in
   ty_of_ast. The state and helpers they consume (cg, the view types,
   ty_new/ty_prim/ty_ptr, fail, align_to) are defined in codegen.c and
   declared in codegen_internal.h; the public interface stays codegen.h.
   No emission lives here: consumption changes no emitted byte. */

#ifndef POMEHA_CODEGEN_LAYOUT_PRIV_H
#define POMEHA_CODEGEN_LAYOUT_PRIV_H

#include "codegen.h"

#include "codegen_internal.h"

CGStruct *struct_by_name(Codegen *g, Slice name);

void codegen_set_sema(const SemaStruct *rows, u32 nrows);

const SemaStruct *sema_row_of(const Decl *d);

const Decl *cg_named_decl(const Type *t);

u32 cg_field_align(const Type *t, u32 natural);

int cg_member_layout(const Type *t, u64 *size, u32 *align, u32 depth);

u64 cg_union_size(const Decl *u);

u32 cg_union_align(const Decl *u);

const CGTyS *ty_of_ast(Codegen *g, const Type *t);

extern const u8 *cg_src;

extern u32 cg_layout_depth;

extern const SemaStruct *sem_rows;

extern u32 sem_nrows;

#endif
