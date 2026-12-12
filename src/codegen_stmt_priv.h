/* codegen_stmt.c — pomeha stage 4, statement and function emission
   (docs/backend.md §4–§5): statements and blocks, the per-function
   prologue/epilogue with the frame of backend.md §4, global initializers
   into .rodata/.data with their padding bytes present, and the entry stub
   that calls main. Composite initializers emit member-by-member into the
   binding's own bytes, locals and globals alike. */

#ifndef POMEHA_CODEGEN_STMT_PRIV_H
#define POMEHA_CODEGEN_STMT_PRIV_H

#include "codegen.h"

#include "codegen_internal.h"

/* ---- statements ---- */
int gen_block(Codegen *g, const Block *b);

int gen_stmt(Codegen *g, const Stmt *st);

int gen_block(Codegen *g, const Block *b);

int emit_fn(Codegen *g, u32 index);

int emit_const_data(Codegen *g, const Expr *e, const CGTyS *t, SecId s,
                           u32 base);

int emit_globals(Codegen *g);

int emit_entry_stub(Codegen *g, u32 main_label);

#endif
