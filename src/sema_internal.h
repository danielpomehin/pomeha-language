/* sema_internal.h — pomeha stage 3 internal header: the file-static
   internals of sema.c shared with sema_layout.c (task T60 split). Not an
   interface: sema.h is the stage's only contract (architecture.md §2),
   and nothing here is visible to another stage. The error-recording and
   byte helpers are defined here as file-static so both stage files share
   the same bodies without exporting a symbol; the layout routines and
   the type-tree check are declared here because the two files call each
   other's fixed points — check_type computes a composite's layout row on
   first use, and the layout routines run check_type on every field and
   member type. */

#ifndef POMEHA_SEMA_INTERNAL_H
#define POMEHA_SEMA_INTERNAL_H

#include <stddef.h>   /* NULL: freestanding header, no library functions */

#include "sema.h"

/* ---------------- error recording ---------------- */

/* Record the first error; later errors are ignored (fail-fast, one
   diagnostic per run, architecture.md §3). */
static void fail(Sema *sm, Span sp)
{
    if (sm->err)
        return;
    sm->err = 1;
    sm->err_file = sp.file;
    sm->err_line = sp.line;
    sm->err_col = sp.col;
}

static void fail_static(Sema *sm, Span sp, const char *msg)
{
    fail(sm, sp);
    if (sm->err_msg == NULL)
        sm->err_msg = msg;
}

/* Append helpers for err_buf (96 bytes, always truncated at the cap and
   never left unterminated). */
typedef struct { char *b; u32 cap; u32 n; } Buf;

static void buf_init(Sema *sm, Buf *bf)
{
    bf->b = sm->err_buf;
    bf->cap = sizeof sm->err_buf;
    bf->n = 0;
    sm->err_buf[0] = '\0';
}

static void buf_str(Buf *bf, const char *s)
{
    while (*s && bf->n + 1 < bf->cap)
        bf->b[bf->n++] = *s++;
    bf->b[bf->n] = '\0';
}

static void buf_chr(Buf *bf, char c)
{
    if (bf->n + 1 < bf->cap) {
        bf->b[bf->n++] = c;
        bf->b[bf->n] = '\0';
    }
}

/* Identifier bytes, capped: names have no length limit (syntax.md §3.2),
   so a long name is truncated in the message. */
static void buf_name(Buf *bf, const u8 *src, Slice name)
{
    u32 i;
    for (i = 0; i < name.len && i < 24; i++)
        buf_chr(bf, (char)src[name.off + i]);
    if (name.len > 24)
        buf_str(bf, "...");
}

/* "...'name'..." messages: pre + 'name' + post. */
static void fail_named(Sema *sm, Span sp, const char *pre, Slice name,
                       const char *post)
{
    Buf bf;
    buf_init(sm, &bf);
    buf_str(&bf, pre);
    buf_name(&bf, sm->src, name);
    buf_str(&bf, post);
    fail(sm, sp);
    if (sm->err_msg == NULL)
        sm->err_msg = sm->err_buf;
}

/* ---------------- shared byte helpers ---------------- */

static int slice_eq(const u8 *src, Slice a, Slice b)
{
    u32 i;
    if (a.len != b.len)
        return 0;
    for (i = 0; i < a.len; i++)
        if (src[a.off + i] != src[b.off + i])
            return 0;
    return 1;
}

static int name_is(const u8 *src, Slice a, const char *word)
{
    u32 i;
    for (i = 0; i < a.len; i++) {
        if (word[i] == '\0' || src[a.off + i] != (u8)word[i])
            return 0;
    }
    return word[i] == '\0';
}

/* Which construct a checked type belongs to (its span source). CTX_PTR
   marks the target of a pointer: a named type there must exist, but its
   layout is not computed — a self-reference through a pointer is not a
   value cycle (syntax.md §4.6). */
enum { CTX_LET, CTX_PARAM, CTX_RET, CTX_CAST, CTX_PTR };

/* ---------------- cross-file internals ---------------- */

/* The type-tree check (defined in sema.c): the layout routines run it at
   CTX_LET on every field and member type. */
int check_type(Sema *sm, const Type *t, Span sp, int ctx);

/* Struct and union resolution (defined in sema_layout.c): the layout row
   of a name, created on first use out of pass 1's top-level table. */
SemaStruct *struct_lookup(Sema *sm, Slice name);

/* The layout computations (defined in sema_layout.c): check_type calls
   them on a named type's first use, walk_decl on every composite
   declaration. */
int struct_layout(Sema *sm, SemaStruct *st, Span sp);
int union_layout(Sema *sm, SemaStruct *st, Span sp);

#endif /* POMEHA_SEMA_INTERNAL_H */
