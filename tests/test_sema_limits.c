/* test_sema_limits.c — host unit tests for the composite size and offset
   limits of sema_layout.c (task T62, docs/testing.md layer 1): a struct
   or union whose size or field offset exceeds the u32 offset range is
   rejected with the positioned "struct type too large" error at the span
   the computation walked in from. Every top-level composite gets its row
   computed by the declaration walk (sema_internal.h: walk_decl on every
   composite declaration), so with the declaration before the use the
   rejection reports the declaration's token — the same convention as the
   sibling declaration checks pinned in test_sema.c; a row computed from
   a size_of form instead reports the form's span (sema.h, the size_of
   span rule). Own main(),
   explicit assertions, no test framework, C11 standard headers only,
   zero dependencies. The probes cover the struct field-offset
   accumulation (plain end overflow and the alignment step), the union
   size computation (member size bound and end rounding) and the shared
   array-size bound of type_size_align, and pin the exact u32 boundary
   (0xFFFFFFFF) as accepted. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/sema.h"

static int g_fail = 0;

static void check(int ok, const char *name)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fail++;
    }
}

static Parser P;
static Sema SM;
static const Program *PR;

/* Parse and check one program: 0 = clean, 1 = first semantic error,
   -1 = the source does not parse (every source here must parse: parse
   errors belong to test_parser.c). */
static int run(const char *src)
{
    parser_init(&P, 0, (const u8 *)src, (u32)strlen(src));
    PR = parser_run(&P);
    if (PR == NULL)
        return -1;
    sema_init(&SM, (const u8 *)src);
    return sema_run(&SM, PR);
}

static void ok_src(const char *src, const char *name)
{
    char buf[256];
    int r = run(src);
    if (r == -1) {
        sprintf(buf, "%s (parses)", name);
        check(0, buf);
        return;
    }
    sprintf(buf, "%s (no diagnostics)", name);
    check(r == 0, buf);
}

/* Locate needle in src and report its 1-based line and byte column, the
   way the lexer tracks positions. */
static void pos_of(const char *src, const char *needle, u32 *line, u32 *col)
{
    const char *p = strstr(src, needle);
    const char *ls = p;
    const char *q = src;
    u32 l = 1;
    while (ls > src && ls[-1] != '\n')
        ls--;
    while (q < ls) {
        if (*q++ == '\n')
            l++;
    }
    *line = l;
    *col = (u32)(p - ls) + 1;
}

/* A composite whose size or field offset exceeds the u32 offset range
   must report exactly "struct type too large" at the span of the
   construct the layout computation walked in from — here the composite
   declaration, which walk_decl lays out before any use (sema_internal.h;
   the same convention as the sibling declaration checks in test_sema.c).
   needle is the declaration's first token. */
static void too_large_at_decl(const char *src, const char *needle,
                              const char *name)
{
    char buf[256];
    u32 line, col;
    int r = run(src);
    if (r != 1) {
        sprintf(buf, "%s (error reported)", name);
        check(0, buf);
        return;
    }
    pos_of(src, needle, &line, &col);
    sprintf(buf, "%s (position)", name);
    check(SM.err == 1 && SM.err_file == 0 && SM.err_line == line &&
          SM.err_col == col, buf);
    sprintf(buf, "%s (message)", name);
    check(SM.err_msg != NULL &&
          strcmp(SM.err_msg, "struct type too large") == 0, buf);
}

/* ---- struct offset accumulation (sema_layout.c, syntax.md §4.6) ---- */

static void test_struct_limits(void)
{
    /* field a fills the range to 0xFFFFFFFF exactly; field b would start
       at 0x100000000 — rejected, not wrapped to offset 0 */
    too_large_at_decl(
        "struct Big { a: [4294967295]u8, b: u8 }\n"
        "fn main() -> i32 { let a: u64 = size_of(Big); return a as i32; }\n",
        "struct Big", "struct limits: field offset past u32");
    /* the alignment step of the second field overflows the range */
    too_large_at_decl(
        "struct Big { a: [4294967295]u8, b: u16 }\n"
        "fn main() -> i32 { let a: u64 = size_of(Big); return a as i32; }\n",
        "struct Big", "struct limits: alignment step past u32");
    /* the shared array-size bound: 536870913 * 8 does not fit u32 and
       its cast would truncate to 8 — rejected before the accumulation */
    too_large_at_decl(
        "struct Huge { a: [536870913]u64, b: u8 }\n"
        "fn main() -> i32 { let a: u64 = size_of(Huge); return a as i32; }\n",
        "struct Huge", "struct limits: array field size past u32");
}

/* ---- union size computation (sema_layout.c, syntax.md §4.7) ---- */

static void test_union_limits(void)
{
    /* the largest member fills 0xFFFFFFFF; rounding the union size up
       to the union alignment 2 exceeds the range — rejected, not
       wrapped to 0 */
    too_large_at_decl(
        "union Big { a: [4294967295]u8, b: u16 }\n"
        "fn main() -> i32 { let a: u64 = size_of(Big); return a as i32; }\n",
        "union Big", "union limits: size rounding past u32");
    /* one member type alone is larger than the u32 range */
    too_large_at_decl(
        "union Huge { a: [4294967296]u8, b: u8 }\n"
        "fn main() -> i32 { let a: u64 = size_of(Huge); return a as i32; }\n",
        "union Huge", "union limits: member size past u32");
}

/* ---- the exact u32 boundary is a legal size ---- */

static void test_bounds_accepted(void)
{
    ok_src("struct Edge { a: [4294967295]u8 }\n"
           "fn main() -> i32 { let a: u64 = size_of(Edge); return a as i32; }\n",
           "limits: struct of exactly 0xFFFFFFFF bytes accepted");
    ok_src("union Edge { a: [4294967295]u8, b: u8 }\n"
           "fn main() -> i32 { let a: u64 = size_of(Edge); return a as i32; }\n",
           "limits: union of exactly 0xFFFFFFFF bytes accepted");
}

/* ---- first error, sticky ---- */

static void test_sticky_first_error(void)
{
    /* a later valid size_of does not overwrite the recorded position
       and message of the layout rejection */
    too_large_at_decl(
        "struct Big { a: [4294967295]u8, b: u8 }\n"
        "struct Ok { x: u8 }\n"
        "fn main() -> i32 { let a: u64 = size_of(Big); "
        "let b: u64 = size_of(Ok); return a as i32; }\n",
        "struct Big", "limits: first error stays sticky");
}

int main(void)
{
    test_struct_limits();
    test_union_limits();
    test_bounds_accepted();
    test_sticky_first_error();
    return g_fail ? 1 : 0;
}
