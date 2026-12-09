/* codegen_layout.c — pomeha stage 4: the composite layout area, split out
   of codegen.c (T59). ty_of_ast builds the derived type views of
   primitives, pointers, arrays and struct/union types; cg_member_layout
   and the public cg_union_size / cg_union_align compute the Decl-only
   union layout facts (codegen.h §union emission). Composite sizes and
   alignments are consumed from stage 3's recorded layout-fact rows
   (sema.h SemaStruct, published by codegen_set_sema, T61); the struct
   and union formulas below are the single fallback home for runs without
   rows (host unit tests over hand-built ASTs) — no second copy in
   ty_of_ast. The state and helpers they consume (cg, the view types,
   ty_new/ty_prim/ty_ptr, fail, align_to) are defined in codegen.c and
   declared in codegen_internal.h; the public interface stays codegen.h.
   No emission lives here: consumption changes no emitted byte. */

#include "codegen.h"
#include "codegen_internal.h"

/* Memo row of a struct type by name, or NULL. */
static CGStruct *struct_by_name(Codegen *g, Slice name)
{
    u32 i, j;
    for (i = 0; i < cg.nstructs; i++) {
        CGStruct *st = &cg.structs[i];
        if (st->name.len != name.len) continue;
        for (j = 0; j < name.len; j++)
            if (g->src[st->name.off + j] != g->src[name.off + j]) break;
        if (j == name.len) return st;
    }
    return NULL;
}

/* ---- union layout facts (codegen.h §union emission): the union formula
   computed from a resolved union declaration's Field array — alignment is
   the maximum member alignment, size the largest member size rounded up
   to it. Member sizes and alignments come out of the struct field rule
   (ast.md §4.6, §7.1), the rule the view branch of ty_of_ast consumes
   from the sema rows (T61) and falls back to here; named member types
   resolve through the struct table collect_tops
   filled for this run (cg_src mirrors the run's source bytes for the name
   comparison). Both helpers return 0 for anything that is not a union
   declaration; a valid union never yields alignment 0. ---- */

const u8 *cg_src;   /* the running source bytes, for member-name
                              resolution inside the Decl-only helpers */

static u32 cg_layout_depth;   /* union-nesting guard: value cycles through
                                 structs and unions are checker-rejected
                                 (ast.md §7.1), the cap is fail-fast insurance */

/* ---- stage 3's layout facts (T61, sema.h SemaStruct): the rows of the
   current run, published by the host through codegen_set_sema before
   codegen_run (main.c: sema has already passed, architecture.md §1).
   NULL/0 = stage 4 runs without sema rows (host unit tests over hand-built
   ASTs): every consumer below falls back to the formulas of this file —
   one home, no per-caller copies. Rows are keyed by their resolved Decl
   pointer: sema and codegen both hold the Program's own Decl addresses,
   so identity is exact and no name comparison is needed. ---- */

static const SemaStruct *sem_rows;   /* rows of this run, or NULL */
static u32 sem_nrows;

void codegen_set_sema(const SemaStruct *rows, u32 nrows)
{
    sem_rows = rows;
    sem_nrows = nrows;
}

/* Row of one resolved struct or union declaration, or NULL. */
static const SemaStruct *sema_row_of(const Decl *d)
{
    u32 i;
    if (!sem_rows || !d) return NULL;
    for (i = 0; i < sem_nrows; i++)
        if (sem_rows[i].decl == d) return &sem_rows[i];
    return NULL;
}

static const Decl *cg_named_decl(const Type *t)
{
    u32 i, j;
    Slice name = t->u.name;
    if (!cg_src) return NULL;
    for (i = 0; i < cg.nstructs; i++) {
        CGStruct *st = &cg.structs[i];
        if (st->name.len != name.len) continue;
        for (j = 0; j < name.len; j++)
            if (cg_src[st->name.off + j] != cg_src[name.off + j]) break;
        if (j == name.len) return st->decl;
    }
    return NULL;
}

/* syntax.md §4.6/§4.7: a field or member of composite type (a struct, a
   union, or an array of them) is placed at alignment 8, whatever the
   composite's own alignment; its size and the stride of its elements stay
   the composite's own. */
static u32 cg_field_align(const Type *t, u32 natural)
{
    while (t->kind == TY_ARRAY)
        t = t->u.arr.elem;
    return (t->kind == TY_NAMED && natural < 8) ? 8 : natural;
}

/* size and alignment of one member type by the struct field rule; returns
   1 when the type cannot be laid out (unknown name, oversized array).
   Composite members consume the sema row's recorded totals (T61); the
   recursion below is the no-rows fallback. */
static int cg_member_layout(const Type *t, u64 *size, u32 *align, u32 depth)
{
    static const u8 wa[9] = { 1, 1, 2, 4, 8, 1, 2, 4, 8 };  /* the ty_prim
                                                 widths, align = width */
    u32 i;
    if (depth > 64) return 1;
    switch (t->kind) {
    case TY_PRIM:
        if (t->prim >= 9) return 1;
        *size = wa[t->prim];
        *align = wa[t->prim];
        return 0;
    case TY_PTR:
        *size = 8;
        *align = 8;
        return 0;
    case TY_ARRAY:
        if (cg_member_layout(t->u.arr.elem, size, align, depth + 1)) return 1;
        if (*size && t->u.arr.len > 0xFFFFFFFFull / *size) return 1;
        *size *= t->u.arr.len;
        return 0;
    case TY_NAMED: {
        const Decl *d = cg_named_decl(t);
        if (!d || d->kind != DE_STRUCT) return 1;
        {
            const SemaStruct *row = sema_row_of(d);
            if (row) {
                *size = row->size;
                *align = row->align;
                return 0;
            }
        }
        if (d->is_union) {
            u32 a;
            u64 s = 0;
            int bad;
            if (cg_layout_depth >= 64) return 1;
            cg_layout_depth++;
            a = cg_union_align(d);
            bad = (a == 0);
            if (!bad) s = cg_union_size(d);
            cg_layout_depth--;
            *align = a;
            *size = s;
            return bad;
        }
        /* struct member: offsets accumulate at natural alignment, size is
           the end rounded up to the max field alignment — the ty_of_ast
           formula, restated here so the Decl-only helpers stay pure */
        {
            u64 off = 0;
            u32 ma = 1;
            for (i = 0; i < d->u.strct.nfields; i++) {
                u64 fs;
                u32 fa;
                if (cg_member_layout(d->u.strct.fields[i].ty, &fs, &fa,
                                     depth + 1)) return 1;
                if (fs == 0) return 1;
                fa = cg_field_align(d->u.strct.fields[i].ty, fa);
                off = (off + fa - 1) / fa * fa;
                off += fs;
                if (fa > ma) ma = fa;
            }
            *size = (off + ma - 1) / ma * ma;
            *align = ma;
            return 0;
        }
    }
    default:
        return 1;
    }
}

u64 cg_union_size(const Decl *u)
{
    u64 max = 0;
    u32 maxa = 1;
    u32 i;
    if (!u || u->kind != DE_STRUCT || !u->is_union)
        return 0;
    {
        const SemaStruct *row = sema_row_of(u);
        if (row) return row->size;
    }
    for (i = 0; i < u->u.strct.nfields; i++) {
        u64 fs;
        u32 fa;
        if (cg_member_layout(u->u.strct.fields[i].ty, &fs, &fa, 0)) return 0;
        fa = cg_field_align(u->u.strct.fields[i].ty, fa);
        if (fs > max) max = fs;
        if (fa > maxa) maxa = fa;
    }
    return (max + maxa - 1) / maxa * maxa;
}

u32 cg_union_align(const Decl *u)
{
    u32 maxa = 1;
    u32 i;
    if (!u || u->kind != DE_STRUCT || !u->is_union)
        return 0;
    {
        const SemaStruct *row = sema_row_of(u);
        if (row) return row->align;
    }
    for (i = 0; i < u->u.strct.nfields; i++) {
        u64 fs;
        u32 fa;
        if (cg_member_layout(u->u.strct.fields[i].ty, &fs, &fa, 0)) return 0;
        fa = cg_field_align(u->u.strct.fields[i].ty, fa);
        if (fa > maxa) maxa = fa;
    }
    return maxa;
}

const CGTyS *ty_of_ast(Codegen *g, const Type *t)
{
    const CGTyS *e;
    CGTyS *r;
    switch (t->kind) {
    case TY_PRIM:
        return ty_prim(g, t->prim);
    case TY_PTR:
        e = ty_of_ast(g, t->u.inner);
        if (!e) return NULL;
        return ty_ptr(g, e);
    case TY_ARRAY:
        e = ty_of_ast(g, t->u.arr.elem);
        if (!e) return NULL;
        if (t->u.arr.len > 0xFFFFFFFFull / (e->t.width ? e->t.width : 1)) {
            fail(g, "array type too large");
            return NULL;
        }
        r = ty_new(g);
        if (!r) return NULL;
        r->t.kind = 2;
        r->t.prim = 0;
        r->t.sign = 0;
        r->t.is_bool = 0;
        r->t.is_union = 0;
        r->t.width = (u32)(t->u.arr.len * e->t.width);
        r->t.align = e->t.align;
        r->t.elem_size = e->t.width;
        r->t.alen = t->u.arr.len;
        r->t.ast = t->u.arr.elem;
        r->t.sub = e;
        r->t.fields = NULL;
        r->t.nfields = 0;
        return r;
    case TY_NAMED: {
        /* Struct or union view, built once per declaration (syntax.md
           §4.6, ast.md §7.1): struct fields in declaration order at
           natural alignment; the shell's size and alignment are consumed
           from the sema row of the declaration (T61) — sema records no
           per-field offsets, so the field table keeps its own offset
           accumulation over the member views; without rows the totals
           come from cg_member_layout, the one formula home. Union
           members all at offset 0 per the codegen.h §union emission
           rules (their totals via cg_union_size / cg_union_align, which
           consume the row the same way). A self-reference through a
           pointer sees the memoized shell (pointers are 8 bytes
           regardless of the pointee); a value-field cycle is an error the
           semantic stage reports first. */
        CGStruct *st = struct_by_name(g, t->u.name);
        CGTyS *shell;
        u32 off = 0, i;
        if (!st)
            return fail(g, "internal: unknown struct type"), NULL;
        if (st->view)
            return st->view;
        shell = ty_new(g);
        if (!shell) return NULL;
        shell->t.kind = 3;
        shell->t.prim = 0;
        shell->t.sign = 0;
        shell->t.is_bool = 0;
        shell->t.is_union = st->decl->is_union;
        shell->t.width = 0;
        shell->t.align = 1;
        shell->t.elem_size = 0;
        shell->t.alen = 0;
        shell->t.ast = NULL;
        shell->t.sub = NULL;
        shell->t.fields = NULL;
        shell->t.nfields = 0;
        st->view = shell;
        st->state = 1;
        if (cg.nfields + st->decl->u.strct.nfields > CG_MAX_FIELDS ||
            cg.nfields + st->decl->u.strct.nfields < cg.nfields)
            return fail(g, "field table exhausted"), NULL;
        /* reserve this view's field block up front: building a member's
           type may recursively build another struct view into the same
           table, and those rows must land past this block (a struct with
           a struct-valued field would otherwise alias the inner view's
           fields through the pointer captured here) */
        CGField *blk = &cg.fields[cg.nfields];
        shell->t.fields = blk;
        shell->t.nfields = st->decl->u.strct.nfields;
        cg.nfields += st->decl->u.strct.nfields;
        if (shell->t.is_union) {
            /* Union view (codegen.h §union emission): every member sits at
               offset 0 — all members overlap on the union's first byte —
               and the shell carries the union formula's size and alignment
               (cg_union_size / cg_union_align), the values slot sizing,
               array strides and composite field placement consume. No
               per-member offset table exists beyond the constant 0. */
            for (i = 0; i < st->decl->u.strct.nfields; i++) {
                const Field *f = &st->decl->u.strct.fields[i];
                const CGTyS *fv = ty_of_ast(g, f->ty);
                if (!fv) return NULL;
                blk[i].name = f->name;
                blk[i].off = 0;
                blk[i].ty = fv;
            }
            shell->t.width = (u32)cg_union_size(st->decl);
            shell->t.align = cg_union_align(st->decl);
            if (shell->t.width == 0)
                return fail(g, "internal: union layout unavailable"), NULL;
            st->state = 2;
            return shell;
        }
        for (i = 0; i < st->decl->u.strct.nfields; i++) {
            const Field *f = &st->decl->u.strct.fields[i];
            const CGTyS *fv = ty_of_ast(g, f->ty);
            CGField *cf = &blk[i];
            u32 fa, fs;
            if (!fv) return NULL;
            fa = cg_field_align(f->ty, fv->t.align);
            fs = fv->t.width;
            if (fs == 0)
                return fail(g, "recursive struct type"), NULL;
            cf->name = f->name;
            off = align_to(off, fa);
            cf->off = off;
            cf->ty = fv;
            off += fs;
        }
        {
            const SemaStruct *row = sema_row_of(st->decl);
            if (row) {
                shell->t.width = row->size;
                shell->t.align = row->align;
            } else {
                u64 fs;
                u32 fa;
                if (cg_member_layout(t, &fs, &fa, 0))
                    return fail(g, "internal: struct layout unavailable"),
                           NULL;
                shell->t.width = (u32)fs;
                shell->t.align = fa;
            }
        }
        st->state = 2;
        return shell;
    }
    }
    fail(g, "invalid type node");
    return NULL;
}
