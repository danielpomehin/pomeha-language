/* codegen_scan.c — pomeha stage 4, collection and the static pre-pass
   (docs/backend.md §4).

   Pass 1 collects the top-level tables (functions, globals, structs) and
   builds the derived type views ty_new/ty_prim/ty_ptr and expr_type — the
   single source of type truth for every emission decision. The scan pass
   then computes, per function, every expression's fixed stack slot and the
   outgoing-call area (backend.md §4: one slot per node, scratch in
   RAX/RCX inside a single node, nothing live across nodes or calls — no
   register allocator). */

#ifndef POMEHA_CODEGEN_SCAN_PRIV_H
#define POMEHA_CODEGEN_SCAN_PRIV_H

#include "codegen.h"

#include "codegen_internal.h"

CGTyS *ty_new(Codegen *g);

const CGTyS *ty_prim(Codegen *g, int prim);

const CGTyS *ty_ptr(Codegen *g, const CGTyS *pointee);

const CGField *field_view(Codegen *g, const CGTyS *st, Slice name);

int slice_is(Codegen *g, Slice s, const char *lit);

int collect_tops(Codegen *g);

CGName *top_lookup(Codegen *g, Slice name);

CGVar *var_lookup(Codegen *g, Slice name);

CGFn *fn_by_name(Codegen *g, Slice name);

CGGlob *glob_by_name(Codegen *g, Slice name);

const CGTyS *expr_type(Codegen *g, const Expr *e, const CGTyS *hint);

u32 lvalue_size(Codegen *g, const Expr *e);

u32 expr_size(Codegen *g, const Expr *e);

u32 call_out_bytes(const Target *t, u32 nargs);

void scan_call(Codegen *g, const Expr *e);

u32 init_budget(Codegen *g, const Expr *e, const CGTyS *t);

/* per-function pre-pass: locals, slot budget, outgoing area */
int scan_stmt(Codegen *g, const Stmt *st, u32 *temps);

int scan_block(Codegen *g, const Block *b, u32 *temps);

int scan_stmt(Codegen *g, const Stmt *st, u32 *temps);

#endif
