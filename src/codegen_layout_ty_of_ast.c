/* codegen_layout: ty_of_ast. */

#include "codegen_layout_priv.h"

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
