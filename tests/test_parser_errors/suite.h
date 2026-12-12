/* test_parser_errors.c — host unit tests for the stage 2 error model
   (own main, no test framework). Covers exact error positions and
   messages, the sticky first-error stop, node spans over whole programs,
   the nesting and chain limits (with generated oversized sources), the
   arena accounting and the annotated §15 example program. */

#ifndef POMEHA_TEST_PARSER_ERRORS_SUITE_H
#define POMEHA_TEST_PARSER_ERRORS_SUITE_H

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

int test_parser_errors_ty_prim(const Type *t, int prim);

int test_parser_errors_ty_ptr(const Type *t);

int ty_arr(const Type *t, u64 len, int of);

int ssp(const Stmt *s, u32 line, u32 col);

void pos_of(const char *src, const char *needle, u32 *line, u32 *col);

u32 sl(const char *src, const char *needle);

u32 sc(const char *src, const char *needle);

void err_at(const char *src, const char *needle, const char *msg,
                   const char *name);

void rep_str(char *dst, const char *unit, int n);

void test_spans(void);

void test_errors(void);

void test_sticky(void);

void test_limits(void);

void test_arena(void);

void test_example(void);

extern int g_fail;

extern Parser P;

extern const Program *PR;

extern const char *SRC;

extern char LIM[1 << 16];

extern const char *EXAMPLE;

#endif
