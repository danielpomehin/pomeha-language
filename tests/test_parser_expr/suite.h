/* test_parser_expr.c — host unit tests for the stage 2 expression
   grammar (own main, no test framework). Covers the §8.1 precedence
   ladder, primary forms, unary and casts, calls and arguments, array and
   struct literals, size_of (§8.8) forms and positions, the
   const-initializer subset: AST shape, spans and the sticky stop. */

#ifndef POMEHA_TEST_PARSER_EXPR_SUITE_H
#define POMEHA_TEST_PARSER_EXPR_SUITE_H

#include <stdio.h>

#include <stdlib.h>

#include <string.h>

#include "../../src/parser.h"

void check(int ok, const char *name);

void ck(int ok, const char *name);

int parse(const char *src);

const Decl *decl(int i);

const Block *body_of(const Decl *d);

const Stmt *stmt(const Block *b, int i);

const Expr *expr_of(const char *inner);

const Stmt *stmt_of(const char *inner);

int e_int(const Expr *e, u64 v, int of);

int e_bool(const Expr *e, int v);

int e_ident(const Expr *e, const char *s);

int e_un(const Expr *e, int op);

int e_bin(const Expr *e, int op);

int e_cast(const Expr *e);

int e_call(const Expr *e, u32 n);

int e_index(const Expr *e);

int e_arr(const Expr *e, u32 n);

int esp(const Expr *e, u32 line, u32 col);

int test_parser_expr_ty_prim(const Type *t, int prim);

int test_parser_expr_ty_ptr(const Type *t);

int ty_arr(const Type *t, u64 len, int of);

void pos_of(const char *src, const char *needle, u32 *line, u32 *col);

void err_at(const char *src, const char *needle, const char *msg,
                   const char *name);

int e_field(const Expr *e);

int fld_named(const Expr *e, const char *s);

int e_size_of(const Expr *e);

void test_expressions_primary(void);

void test_size_of(void);

void test_unary_cast(void);

void test_precedence(void);

void test_const_init(void);

extern int g_fail;

extern Parser P;

extern const Program *PR;

extern const char *SRC;

#endif
