/* parser_internal.h — pomeha stage 2 internal header: the internals of
   parser.c (arena, token stream, error helpers, statements and
   declarations) shared with parser_expr.c (the expression grammar).
   Stage-internal on purpose (architecture.md §2: the stage boundaries are
   the stage headers): nothing outside these two files includes it, and
   the public interface stays parser.h. */

#ifndef POMEHA_PARSER_INTERNAL_H
#define POMEHA_PARSER_INTERNAL_H

#include "parser.h"


/* ---- internals shared across the stage files (auto-added by the split) ---- */

extern const char * const UNARY_OP_NAME[5];
extern const char * const BINARY_OP_NAME[16];

void set_err(Parser *ps, u32 line, u32 col, const char *msg);
void err_at_cur(Parser *ps, const char *msg);
int nest_enter(Parser *ps);
int chain_step(Parser *ps, u32 *chain);
void err_expected(Parser *ps, const char *what);
void err_const_op(Parser *ps, Span span, const char *op);
void err_count(Parser *ps);
u8 cur_kind(Parser *ps);
Token *cur_tok(Parser *ps);
u8 peek_kind(Parser *ps);
void adv(Parser *ps);
int expect(Parser *ps, u8 kind, const char *what);
int expect_ident(Parser *ps, Slice *out, const char *what);
void *ast_alloc(Parser *ps, u64 size);
Expr *expr_alloc(Parser *ps);
Expr *expr_list_alloc(Parser *ps, u32 n);
Type *type_alloc(Parser *ps);
void expr_fill(Expr *e, u8 kind, u8 op, u8 int_of, Span span);
u32 count_list(Parser *ps, u32 open_idx, u8 sep);
u8 prim_of(u8 kind);
Type *parse_type(Parser *ps);
void parse_expression(Parser *ps, Expr *out);
Expr *parse_args(Parser *ps, u32 lp, u32 *nargs_out);
void parse_lvalue(Parser *ps, Expr *out);
void check_const_init(Parser *ps, const Expr *e);

#endif /* POMEHA_PARSER_INTERNAL_H */
