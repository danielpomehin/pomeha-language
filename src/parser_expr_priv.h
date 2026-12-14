/* parser_expr.c — pomeha stage 2, the type grammar and the expression
   ladder (docs/syntax.md v0.4 §8, precedence per §8.1).

   parse_type parses the type syntax (primitives, pointers, arrays, named
   composites). The binary ladder is a fixed level chain from bitwise-or
   down to multiplicative, each level left-associative through
   parse_binary_level; unary and postfix wrap it, calls collect arguments
   through parse_args, and parse_primary produces the leaf forms
   (literals, identifiers, parenthesized, array and struct literals).
   size_of(T) (§8.8) is parsed as a primary and keeps the type operand in
   EX_SIZE_OF. parse_lvalue pins the lvalue rule (identifier, indexing,
   field access), check_const_init validates the const-initializer
   subset. Spans and the sticky first-error model follow parser.h. */

#ifndef POMEHA_PARSER_EXPR_PRIV_H
#define POMEHA_PARSER_EXPR_PRIV_H

#include <stddef.h>   /* NULL: freestanding header, no library functions */

#include "parser.h"

#include "parser_internal.h"

Type *parse_type(Parser *ps);

void parse_bitwise_or(Parser *ps, Expr *out);

void parse_bitwise_xor(Parser *ps, Expr *out);

void parse_bitwise_and(Parser *ps, Expr *out);

void parse_equality(Parser *ps, Expr *out);

void parse_relational(Parser *ps, Expr *out);

void parse_shift(Parser *ps, Expr *out);

void parse_additive(Parser *ps, Expr *out);

void parse_multiplicative(Parser *ps, Expr *out);

void parse_cast(Parser *ps, Expr *out);

void parse_unary(Parser *ps, Expr *out);

void parse_postfix(Parser *ps, Expr *out);

void parse_primary(Parser *ps, Expr *out);

void parse_array_literal(Parser *ps, Expr *out);

void parse_struct_literal(Parser *ps, Expr *out);

int is_size_of_name(Parser *ps, Slice name);

void parse_size_of(Parser *ps, Expr *out);

void parse_binary_level(Parser *ps, Expr *out,
                               const u8 *kinds, const u8 *ops, u32 nops,
                               void (*next)(Parser *, Expr *));

void parse_expression(Parser *ps, Expr *out);

Expr *parse_args(Parser *ps, u32 lp, u32 *nargs_out);

void parse_lvalue(Parser *ps, Expr *out);

void check_const_init(Parser *ps, const Expr *e);

#endif
