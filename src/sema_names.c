/* sema_names.c — pomeha stage 3, name resolution and the union checks
   (docs/syntax.md §4.7, addition A2).

   loc_lookup/loc_declare own the local binding list, top_lookup the
   top-level table; struct_lit_names validates struct literal field names.
   The union check entry points (sema.h) pin the exact §4.7 rule set: a
   union literal names exactly one member, a member expression resolves
   through the union's member rows at offset 0, and every access keeps the
   tag discipline the language defines. */
#include <stddef.h>   /* NULL: freestanding header, no library functions */
#include "sema.h"
#include "sema_internal.h"


/* ---------------- name resolution ---------------- */

/* The visible bindings of the current function: entries up to nloc, and
   nloc shrinks back when a block ends (scope runs to the end of the
   enclosing block, syntax.md §5). */
 SemaLoc *loc_lookup(Sema *sm, Slice name)
{
    u32 i = sm->nloc;
    while (i > sm->loc_base) {
        i--;
        if (slice_eq(sm->src, sm->loc[i].name, name))
            return &sm->loc[i];
    }
    return NULL;
}



/* Every binding declared in the current function so far, closed scopes
   included: all local names are unique per function (syntax.md §5). */
 int loc_exists(Sema *sm, Slice name)
{
    u32 i = sm->nloc_all;
    while (i > sm->loc_base) {
        i--;
        if (slice_eq(sm->src, sm->loc[i].name, name))
            return 1;
    }
    return 0;
}



 SemaTop *sm_top_lookup(Sema *sm, Slice name)
{
    u32 i = sm->ntop;
    while (i > 0) {
        i--;
        if (slice_eq(sm->src, sm->top[i].name, name))
            return &sm->top[i];
    }
    return NULL;
}



 Slice decl_name(const Decl *d)
{
    if (d->kind == DE_FN)
        return d->u.fn.name;
    if (d->kind == DE_STRUCT)
        return d->u.strct.name;
    return d->u.let.name;
}



/* Append one local binding; the visible table grows in the arena, and
   nloc_all keeps the function-wide high-water for uniqueness checks. */
 int loc_declare(Sema *sm, Slice name, const Type *ty, u8 mut, Span sp)
{
    if (sm->nloc == sm->loc_cap) {
        u32 ncap = sm->loc_cap ? sm->loc_cap * 2 : 256;
        SemaLoc *nl = arena_alloc(&sm->arena, (u64)ncap * sizeof(SemaLoc));
        u32 i;
        if (nl == NULL) {
            fail_static(sm, sp, "program too large");
            return 0;
        }
        for (i = sm->loc_base; i < sm->nloc; i++)
            nl[i] = sm->loc[i];
        sm->loc = nl;
        sm->loc_cap = ncap;
    }
    sm->loc[sm->nloc].name = name;
    sm->loc[sm->nloc].ty = ty;
    sm->loc[sm->nloc].mut = mut;
    sm->nloc++;
    if (sm->nloc > sm->nloc_all)
        sm->nloc_all = sm->nloc;
    return 1;
}



/* ---------------- struct literal checks (syntax.md §4.6) ---------------- */

/* Count and field-name checks shared by local and global struct literal
   initializers (syntax.md §4.6: a full explicit field list in declaration
   order — no zero-fill, no partial init). Returns 0 on the first error. */
 int struct_lit_names(Sema *sm, const SemaStruct *st, const Expr *lit)
{
    const Decl *d = st->decl;
    u32 i;
    if (sm->err)
        return 0;
    if (lit->u.slit.ninits != d->u.strct.nfields) {
        fail_2u(sm, lit->span, "struct literal has ", lit->u.slit.ninits,
                " fields, expected ", d->u.strct.nfields);
        return 0;
    }
    for (i = 0; i < lit->u.slit.ninits; i++) {
        const FieldInit *fi = &lit->u.slit.inits[i];
        const Field *f = &d->u.strct.fields[i];
        if (!slice_eq(sm->src, fi->name, f->name)) {
            u32 j;
            int known = 0;
            for (j = 0; j < d->u.strct.nfields; j++)
                if (slice_eq(sm->src, fi->name, d->u.strct.fields[j].name))
                    known = 1;
            if (known)
                fail_static(sm, fi->val->span,
                            "struct literal fields must be in declaration order");
            else
                fail_named(sm, fi->val->span, "unknown field '",
                           fi->name, "'");
            return 0;
        }
    }
    return 1;
}



/* ---------------- union literal and member checks (syntax.md §4.7) ---------------- */

/* Is t a union type? 1 when t names a union declaration: the row's
   is_union flag selects the layout rule (sema.h SemaStruct). */
 int is_union_type(Sema *sm, const Type *t)
{
    const SemaStruct *st = as_struct(sm, t);
    return st != NULL && st->is_union;
}



/* The front of the union literal reading, shared by the local and the
   global initializer paths (sema.h sema_check_union_lit): the position
   whitelist, the one-entry count with the struct reading's count message,
   and the member lookup. Returns the member fact row, or NULL after
   recording the first error. */
 const SemaMember *union_lit_member(Sema *sm, const SemaStruct *row,
                                          const Expr *lit)
{
    const FieldInit *fi;
    u32 i;
    if (sm->err)
        return NULL;
    if (sm->lit_pos == 0) {
        fail_static(sm, lit->span,
                    "union literal outside a union-typed initializer");
        return NULL;
    }
    if (lit->u.slit.ninits != 1) {
        fail_2u(sm, lit->span, "struct literal has ", lit->u.slit.ninits,
                " fields, expected ", 1);
        return NULL;
    }
    fi = &lit->u.slit.inits[0];
    for (i = 0; i < row->nmembers; i++)
        if (slice_eq(sm->src, row->members[i].name, fi->name))
            return &row->members[i];
    fail_named(sm, lit->span, "unknown member '", fi->name, "'");
    return NULL;
}



/* Resolve one member access on a union-typed base (sema.h: the exact
   rules). The base expression is already typed; the node's span is its
   base's span (docs/ast.md §5). Accepts exactly when the selector names a
   member of the row; the expression's type is then the member's type at
   offset 0, and &c.m is *T at the union's address. Member assignment
   follows the assignment rules in walk_stmt (mut binding or through a
   pointer, value type exactly the member's type); whole-union assignment,
   argument passing and return stay with the storage rejections. Returns a
   pointer to the member's fact row, NULL when the first error was
   recorded here. */
const SemaMember *sema_check_union_member(Sema *sm, const Expr *fld,
                                          const SemaStruct *row)
{
    u32 i;
    if (sm->err)
        return NULL;
    if (sema_check_union_decl(sm, row))
        return NULL;   /* first use: compute the row; no-op when done */
    for (i = 0; i < row->nmembers; i++)
        if (slice_eq(sm->src, row->members[i].name, fld->u.fld.name))
            return &row->members[i];
    fail_named(sm, fld->span, "unknown member '", fld->u.fld.name, "'");
    return NULL;
}



/* Check one union literal at a position whose expected type resolves to a
   union row (sema.h: the exact rules). Accepts exactly one entry whose
   name is a member of the row and whose value's type is exactly the
   member's type — integer literal fit per the typed-position rules,
   identity by name for TY_NAMED, no implicit conversions. The global
   initializer path keeps the const subset in check_global_init. Returns 0
   on success, 1 when the first error was recorded here. */
int sema_check_union_lit(Sema *sm, const Expr *lit, const SemaStruct *row)
{
    const SemaMember *m;
    const Type *vt;
    u8 saved_pos;
    if (sm->err)
        return 1;
    if (sema_check_union_decl(sm, row))
        return 1;   /* first use: compute the row; no-op when done */
    m = union_lit_member(sm, row, lit);
    if (m == NULL)
        return 1;
    saved_pos = sm->lit_pos;
    if (is_union_type(sm, m->ty))
        sm->lit_pos = 3;   /* entry value of a union-typed member */
    vt = type_expr(sm, lit->u.slit.inits[0].val, m->ty);
    sm->lit_pos = saved_pos;
    if (vt == NULL)
        return 1;
    if (!type_eq(sm, vt, m->ty)) {
        fail_expected(sm, lit->u.slit.inits[0].val->span, m->ty, vt);
        return 1;
    }
    return 0;
}
