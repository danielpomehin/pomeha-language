/* test_sema_structs.c — host unit tests for the struct rules of
   docs/syntax.md §4.6 (addition A1): layout facts, storage-only
   composites, full explicit initializers, field access and the exact
   spans and messages of every rejection (own main, no test framework). */

#ifndef POMEHA_TEST_SEMA_STRUCTS_SUITE_H
#define POMEHA_TEST_SEMA_STRUCTS_SUITE_H

#include <stdio.h>

#include <stdlib.h>

#include <string.h>

#include "../../src/sema.h"

void check(int ok, const char *name);

int run(const char *src);

void ok_src(const char *src, const char *name);

void pos_of(const char *src, const char *needle, u32 *line, u32 *col);

void err_at(const char *src, const char *needle, const char *msg,
                   const char *name);

void test_structs(void);

extern int g_fail;

extern Parser P;

extern Sema SM;

extern const Program *PR;

extern const char *SRC;

#endif
