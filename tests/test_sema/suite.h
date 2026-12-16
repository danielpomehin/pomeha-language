/* test_sema.c — host unit tests for the stage 3 core checks (own main,
   explicit assertions, no test framework, C11 standard headers only,
   zero dependencies). Covers the checks of docs/syntax.md §2–§11 outside
   the composites: entries and duplicates, undeclared names, assignment
   compatibility, calls, operators, casts, arrays, constants, termination
   and the sticky first-error stop. Valid programs produce no diagnostics;
   every error case asserts the span and the message of the first
   diagnostic. Struct rules are in test_sema_structs.c, union rules in
   test_sema_unions.c, size_of rules in test_sema_sizeof.c, the annotated
   full-program check in test_sema_valid.c. */

#ifndef POMEHA_TEST_SEMA_SUITE_H
#define POMEHA_TEST_SEMA_SUITE_H

#include <stdio.h>

#include <stdlib.h>

#include <string.h>

#include "../../src/sema.h"

void check(int ok, const char *name);

void ck(int ok, const char *name);

int run(const char *src);

void ok_src(const char *src, const char *name);

void pos_of(const char *src, const char *needle, u32 *line, u32 *col);

void err_at(const char *src, const char *needle, const char *msg,
                   const char *name);

void test_entry(void);

void test_duplicates(void);

void test_undeclared(void);

void test_assign(void);

void test_calls(void);

void test_operators(void);

void test_casts(void);

void test_arrays(void);

void test_const(void);

void test_termination(void);

void test_sticky(void);

extern int g_fail;

extern Parser P;

extern Sema SM;

extern const Program *PR;

extern const char *SRC;

#endif
