/* test_parser.c — host unit tests for the stage 2 declarations and
   statements (own main, explicit assertions, no test framework, C11
   standard headers only, zero dependencies). Covers the declaration and
   statement grammar of docs/syntax.md v0.4: top-level forms, types,
   structs (shapes and literals), statements and blocks, the lvalue rule;
   AST shape per docs/ast.md, node spans, arena use. The expression
   ladder lives in test_parser_expr.c, error reporting and limits in
   test_parser_errors.c. */

#ifndef POMEHA_TEST_PARSER_SUITE_H
#define POMEHA_TEST_PARSER_SUITE_H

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

const Type *type_of(const char *ty);

int e_int(const Expr *e, u64 v, int of);

int e_ident(const Expr *e, const char *s);

int e_un(const Expr *e, int op);

int e_bin(const Expr *e, int op);

int e_index(const Expr *e);

int e_arr(const Expr *e, u32 n);

int esp(const Expr *e, u32 line, u32 col);

int test_parser_ty_prim(const Type *t, int prim);

int test_parser_ty_ptr(const Type *t);

int ty_arr(const Type *t, u64 len, int of);

void pos_of(const char *src, const char *needle, u32 *line, u32 *col);

void err_at(const char *src, const char *needle, const char *msg,
                   const char *name);

int e_struct(const Expr *e, u32 n);

int e_field(const Expr *e);

int fld_named(const Expr *e, const char *s);

void test_decls(void);

void test_types(void);

void test_structs(void);

void test_statements(void);

void test_lvalues(void);

extern int g_fail;

extern Parser P;

extern const Program *PR;

extern const char *SRC;

#endif
