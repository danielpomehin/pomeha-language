/* test_sema_unions.c — host unit tests for the union rules of
   docs/syntax.md §4.7 (addition A2, the exact rule set pinned in sema.h):
   literals naming one member, member access, pointer discipline and the
   exact spans and messages of every rejection (own main, no test
   framework). */

#ifndef POMEHA_TEST_SEMA_UNIONS_SUITE_H
#define POMEHA_TEST_SEMA_UNIONS_SUITE_H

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

void test_unions(void);

extern int g_fail;

extern Parser P;

extern Sema SM;

extern const Program *PR;

extern const char *SRC;

#endif
