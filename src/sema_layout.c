/* sema_layout.c — pomeha stage 3, the composite layout area of sema.c
   (task T60): struct and union resolution, layout-fact recording, the
   struct field-offset accumulation and the union size computation, per
   syntax.md §4.6 (structs, addition A1) and §4.7 (unions, addition A2).
   The rows are SemaStruct (sema.h): resolved and created on first use out
   of pass 1's top-level table by struct_lookup, sized by type_size_align,
   filled by struct_layout and union_layout, and exposed through the
   pinned sema_check_union_decl entry. Shared file-static internals come
   from sema_internal.h; sema.h is the only public contract.

   Reporting: the same sticky first-error model as sema.c: once err is 1,
   every check here returns without recording and the first error keeps
   its position and message. Types have no span: a layout rejection
   reports the span of the construct the computation walked in from
   (docs/ast.md §4).

   No C library: compiler sources call none (architecture.md §2), so all
   formatting into err_buf is manual (sema_internal.h). */

#include <stddef.h>   /* NULL: freestanding header, no library functions */

#include "sema.h"
#include "sema_internal.h"

/* ---------------- struct resolution and layout (syntax.md §4.6) ---------------- */

/* The layout row of a name, or NULL when the name is no struct or union
   type. Rows are created on first use out of pass 1's top-level table;
   their number is bounded by the stbl capacity allocated in sema_run.
   The row's is_union flag selects the layout rule (§4.6 struct, §4.7
   union); members/nmembers stay NULL/0 until the row is computed. */
SemaStruct *struct_lookup(Sema *sm, Slice name)
{
    u32 i;
    for (i = 0; i < sm->nstbl; i++)
        if (slice_eq(sm->src, sm->stbl[i].name, name))
            return &sm->stbl[i];
    for (i = 0; i < sm->ntop; i++) {
        if (sm->top[i].decl->kind == DE_STRUCT &&
            slice_eq(sm->src, sm->top[i].name, name)) {
            SemaStruct *st = &sm->stbl[sm->nstbl++];
            st->name = sm->top[i].name;
            st->decl = sm->top[i].decl;
            st->size = 0;
            st->align = 1;
            st->state = 0;
            st->is_union = st->decl->is_union;
            st->nmembers = 0;
            st->members = NULL;
            return st;
        }
    }
    return NULL;
}

/* Size and alignment of a well-formed type (syntax.md §4.1–§4.6):
   primitives by width, pointers 8, arrays N*element with the element's
   alignment, named types by their computed facts. A 0 result means the
   size does not fit u32; the caller reports it. Named types must have
   completed layout (state 2); callers run check_type first. */
static void type_size_align(Sema *sm, const Type *t, u32 *size, u32 *align)
{
    switch (t->kind) {
    case TY_PRIM: {
        static const u8 w[9] = { 1, 1, 2, 4, 8, 1, 2, 4, 8 };
        *size = *align = w[t->prim];
        return;
    }
    case TY_PTR:
        *size = *align = 8;
        return;
    case TY_ARRAY: {
        u32 es, ea;
        type_size_align(sm, t->u.arr.elem, &es, &ea);
        if (es == 0 || t->u.arr.len > (u64)(0xFFFFFFFFull / es)) {
            *size = *align = 0;
            return;
        }
        *size = (u32)(t->u.arr.len * es);
        *align = ea;
        return;
    }
    case TY_NAMED: {
        SemaStruct *st = struct_lookup(sm, t->u.name);
        if (st != NULL && st->state == 2) {
            *size = st->size;
            *align = st->align;
        } else {
            *size = *align = 0;
        }
        return;
    }
    default:
        *size = *align = 0;
        return;
    }
}

/* Placement alignment of one field or member (syntax.md §4.6/§4.7): a
   composite type (a struct, a union, or an array of them) is placed at
   alignment 8, whatever the composite's own alignment; its size and the
   stride of its elements stay the composite's own. The written type tree
   decides: array layers are stripped, and a remaining named type is a
   composite (pointers keep their own 8). */
static u32 field_place_align(const Type *t, u32 natural)
{
    while (t->kind == TY_ARRAY)
        t = t->u.arr.elem;
    return (t->kind == TY_NAMED && natural < 8) ? 8 : natural;
}

/* Compute the layout facts of one struct (syntax.md §4.6): fields in
   declaration order, each at its natural alignment (1/2/4/8 by primitive
   width, 8 for pointers and composites); struct alignment is the max
   field alignment; the size is rounded up to it. Checks every field type,
   rejects duplicate field names, and rejects recursive layouts through the
   state machine (state 1 = computing). */
int struct_layout(Sema *sm, SemaStruct *st, Span sp)
{
    const Decl *d = st->decl;
    u32 off = 0;
    u32 align = 1;
    u32 i;

    if (st->state == 2)
        return 1;
    if (st->state == 1) {
        fail_named(sm, sp, "recursive struct '", st->name, "'");
        return 0;
    }
    st->state = 1;
    for (i = 0; i < d->u.strct.nfields; i++) {
        const Field *f = &d->u.strct.fields[i];
        u32 fs, fa;
        u32 j;
        for (j = 0; j < i; j++) {
            if (slice_eq(sm->src, f->name, d->u.strct.fields[j].name)) {
                fail_named(sm, sp, "duplicate name '", f->name, "'");
                return 0;
            }
        }
        /* the construct name is reserved (syntax.md §8.8): not a field
           name either; member names carry no span, so the report is at
           the declaration's span */
        if (name_is(sm->src, f->name, "size_of")) {
            fail_named(sm, sp, "'", f->name, "' is a reserved name");
            return 0;
        }
        if (!check_type(sm, f->ty, sp, CTX_LET))
            return 0;
        type_size_align(sm, f->ty, &fs, &fa);
        if (fs == 0 || fa == 0) {
            fail_static(sm, sp, "struct type too large");
            return 0;
        }
        fa = field_place_align(f->ty, fa);
        if (fa > align)
            align = fa;
        {
            u32 start = off;
            if (start % fa != 0) {
                u32 gap = fa - (start % fa);
                if (start > 0xFFFFFFFFu - gap) {
                    fail_static(sm, sp, "struct type too large");
                    return 0;
                }
                start += gap;
            }
            if (start > 0xFFFFFFFFu - fs) {
                fail_static(sm, sp, "struct type too large");
                return 0;
            }
            off = start + fs;
        }
    }
    {
        u32 size = off;
        if (size % align != 0) {
            u32 gap = align - (size % align);
            if (size > 0xFFFFFFFFu - gap) {
                fail_static(sm, sp, "struct type too large");
                return 0;
            }
            size += gap;
        }
        st->size = size;
    }
    st->align = align;
    st->state = 2;
    return 1;
}

/* ---------------- union layout (syntax.md §4.7) ---------------- */

/* Compute the layout-facts row of one union (sema.h: the exact checks and
   messages): member facts in declaration order, one arena bump, then size
   and align — every member at offset 0, alignment = max member alignment,
   size = the largest member rounded up to it — with the declaration
   checks: duplicate member names, member type resolution, and the shared
   recursion check. Member names carry no span, so every rejection reports
   the declaration's span (row->decl->span). Member facts recorded before a
   later check here rejects stand; state leaves 1 only when every check
   passed. Returns 0 on success, 1 when the first error was recorded
   here. sp is the span of the construct the check runs for, threaded
   like struct_layout's: the shared recursion check reports the
   re-entered declaration at the span of the computation that walked
   into it. */
int union_layout(Sema *sm, SemaStruct *st, Span sp)
{
    const Decl *d = st->decl;
    u32 maxs = 0;
    u32 align = 1;
    u32 i, j;

    if (sm->err)
        return 1;
    if (st->state == 2)
        return 0;
    if (st->state == 1) {
        fail_named(sm, sp, "recursive struct '", st->name, "'");
        return 1;
    }
    st->state = 1;
    st->members = NULL;
    st->nmembers = 0;
    if (d->u.strct.nfields > 0) {
        st->members = arena_alloc(&sm->arena,
                                  (u64)d->u.strct.nfields * sizeof(SemaMember));
        if (st->members == NULL) {
            fail_static(sm, sp, "program too large");
            return 1;
        }
    }
    for (i = 0; i < d->u.strct.nfields; i++) {
        const Field *f = &d->u.strct.fields[i];
        u32 fs, fa;
        for (j = 0; j < i; j++) {
            if (slice_eq(sm->src, f->name, d->u.strct.fields[j].name)) {
                fail_named(sm, sp, "duplicate member '", f->name, "'");
                return 1;
            }
        }
        /* the construct name is reserved (syntax.md §8.8): not a member
           name either, reported at the declaration's span */
        if (name_is(sm->src, f->name, "size_of")) {
            fail_named(sm, sp, "'", f->name, "' is a reserved name");
            return 1;
        }
        if (!check_type(sm, f->ty, sp, CTX_LET))
            return 1;
        type_size_align(sm, f->ty, &fs, &fa);
        if (fs == 0 || fa == 0) {
            fail_static(sm, sp, "struct type too large");
            return 1;
        }
        /* the member's placement alignment (field_place_align): its
           contribution to the union alignment (syntax.md §4.6/§4.7),
           so the row's align stays the max over the recorded facts */
        fa = field_place_align(f->ty, fa);
        st->members[i].name = f->name;
        st->members[i].ty = f->ty;
        st->members[i].size = fs;
        st->members[i].align = fa;
        st->nmembers = i + 1;
        if (fa > align)
            align = fa;
        if (fs > maxs)
            maxs = fs;
    }
    {
        u32 size = maxs;
        if (size % align != 0) {
            u32 gap = align - (size % align);
            if (size > 0xFFFFFFFFu - gap) {
                fail_static(sm, sp, "struct type too large");
                return 1;
            }
            size += gap;
        }
        st->size = size;
    }
    st->align = align;
    st->state = 2;
    return 0;
}

/* The pinned entry (sema.h): the declaration's own span, like every
   caller that is not in the middle of a type check. */
int sema_check_union_decl(Sema *sm, const SemaStruct *row)
{
    return union_layout(sm, (SemaStruct *)row, row->decl->span);
}
