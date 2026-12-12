/* test_lexer.c — host unit tests for the stage 1 lexer (docs/testing.md
   layer 1). Own main(), explicit assertions, no test framework, C11
   standard headers only, zero dependencies. Covers every token kind,
   the boundary cases of docs/syntax.md §3 and the lexical error cases. */

#ifndef POMEHA_TEST_LEXER_SUITE_H
#define POMEHA_TEST_LEXER_SUITE_H

#include <stdio.h>

#include <stdlib.h>

#include <string.h>

#include "../../src/lexer.h"

#define MAXT 512

void check(int ok, const char *name);

int lex(const char *src);

int kind_is(int i, int kind);

int int_is(int i, u64 val, int of);

int ident_is(int i, const char *s);

int span_is(int i, u32 line, u32 col);

void ck(int ok, const char *name);

void err_at(const char *src, u32 line, u32 col, const char *name);

void test_keywords(void);

void test_struct_and_dot(void);

void test_union(void);

void test_type_names(void);

void test_identifiers(void);

void test_reserved_prefix_identifiers(void);

void test_integer_literals(void);

void test_lowercase_prefixes(void);

void test_munch_splits_after_literals(void);

void test_single_char_symbols(void);

void test_two_char_symbols(void);

void test_symbol_maximal_munch(void);

void test_whitespace_and_comments(void);

void test_spans(void);

void test_errors(void);

void test_smoke_all_kinds(void);

extern int g_fail;

extern Token T[MAXT];

extern int N;

extern int LERR;

extern Lexer L;

extern const char *SRC;

extern const char *SMOKE;

#endif
