/* sema_stmt.c — pomeha stage 3, statement walking (docs/syntax.md §6:
   statements, §7: termination).

   walk_stmt dispatches one statement, walk_block one block; term_stmt/
   term_block implement the termination rules every function body must
   satisfy; check_global_init checks a global initializer against its
   declared type; walk_decl walks one declaration (locals with their
   initializers, globals, functions) and is the stage's pass-2 driver from
   sema_run. */

#ifndef POMEHA_SEMA_STMT_PRIV_H
#define POMEHA_SEMA_STMT_PRIV_H

#include <stddef.h>   /* NULL: freestanding header, no library functions */

#include "sema.h"

#include "sema_internal.h"

/* ---------------- statements ---------------- */
void walk_block(Sema *sm, const Block *b);

void walk_stmt(Sema *sm, const Stmt *st);

void walk_block(Sema *sm, const Block *b);

/* ---------------- declarations ---------------- */
/* Structural termination (syntax.md §6.2): a block is terminated when
   its last statement is a return, or an if with an else whose blocks
   are both terminated. A while never terminates. No reachability
   analysis; unreachable code is allowed. */
int term_block(const Block *b);

int term_stmt(const Stmt *s);

int term_block(const Block *b);

void check_global_init(Sema *sm, const Type *ty, const Expr *init,
                              Span sp);

void walk_decl(Sema *sm, const Decl *d);

#endif
