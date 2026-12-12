/* test_parser_union.c — host unit tests for the stage 2 parser: the union
   material of docs/ast.md §7.1 (T26) as implemented by the applied parser
   (T28). Own main(), explicit assertions, no test framework, C11 standard
   headers only, zero dependencies. Covers union declarations with primitive,
   pointer, array and nested members, union type references (TY_NAMED), union
   literals (EX_STRUCT_LIT + FieldInit, stored as written), member suffixes
   in postfix and lvalue position, every union parser error case with its
   exact position and message, the TK_UNION token of src/lexer.h, and the
   sticky first-error stop. The parser itself is not changed by this task. */

#ifndef POMEHA_TEST_PARSER_UNION_SUITE_H
#define POMEHA_TEST_PARSER_UNION_SUITE_H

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

int e_bool(const Expr *e, int v);

int e_ident(const Expr *e, const char *s);

int e_un(const Expr *e, int op);

int e_index(const Expr *e);

int e_arr(const Expr *e, u32 n);

int e_struct(const Expr *e, u32 n);

int e_field(const Expr *e);

int fld_named(const Expr *e, const char *s);

int esp(const Expr *e, u32 line, u32 col);

int test_parser_union_ty_prim(const Type *t, int prim);

int test_parser_union_ty_ptr(const Type *t);

int ty_arr(const Type *t, u64 len, int of);

int ty_named(const Type *t);

int sl_eq(Slice s, const char *t);

void pos_of(const char *src, const char *needle, u32 *line, u32 *col);

u32 sl(const char *src, const char *needle);

u32 sc(const char *src, const char *needle);

void err_at(const char *src, const char *needle, const char *msg,
                   const char *name);

void test_union_tokens(void);

void test_union_decls(void);

void test_union_members(void);

void test_union_type_refs(void);

void test_union_literals(void);

void test_union_field_read(void);

void test_union_field_write(void);

void test_union_errors(void);

void test_sticky(void);

extern int g_fail;

extern Parser P;

extern const Program *PR;

extern const char *SRC;

#endif
