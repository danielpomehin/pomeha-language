/* sema: check_type, sema_check_size_of, lvalue_form, sema_init, sema_run. */

#include "sema_priv.h"

/* ---------------- type tree checks (syntax.md §4.4) ---------------- */
/* N >= 1 and a length that fits u64 are checker rules (docs/ast.md §4);
   each error reports the span of the construct containing the type
   (docs/ast.md §4). Parameter and result types cannot be arrays, structs
   or unions themselves: composites are storage, not values, and cannot
   be passed or returned (syntax.md §4.6, §4.7, §10); pointers to them
   are fine. Array elements inherit the value-ness of the array, so a
   struct or union element of a value array computes its layout; under a
   pointer nothing does. */
int check_type(Sema *sm, const Type *t, Span sp, int ctx)
{
    if (sm->err)
        return 0;
    switch (t->kind) {
    case TY_PRIM:
        return 1;
    case TY_PTR:
        return check_type(sm, t->u.inner, sp, CTX_PTR);
    case TY_NAMED: {
        SemaStruct *st = struct_lookup(sm, t->u.name);
        if (st == NULL) {
            SemaTop *tt = sm_top_lookup(sm, t->u.name);
            if (tt == NULL)
                fail_named(sm, sp, "unknown type '", t->u.name, "'");
            else
                fail_named(sm, sp, "'", t->u.name, "' is not a struct type");
            return 0;
        }
        if (ctx == CTX_PARAM) {
            fail_static(sm, sp, "struct type not allowed for a parameter");
            return 0;
        }
        if (ctx == CTX_RET) {
            fail_static(sm, sp, "struct type not allowed for a return type");
            return 0;
        }
        if (ctx == CTX_PTR)
            return 1;   /* existence only: no layout through a pointer */
        if (st->is_union)
            return !union_layout(sm, st, sp);
        return struct_layout(sm, st, sp);
    }
    case TY_ARRAY:
        if (ctx == CTX_PARAM) {
            fail_static(sm, sp, "array type not allowed for a parameter");
            return 0;
        }
        if (ctx == CTX_RET) {
            fail_static(sm, sp, "array type not allowed for a return type");
            return 0;
        }
        if (t->int_of) {
            fail_static(sm, sp, "array length exceeds u64");
            return 0;
        }
        if (t->u.arr.len == 0) {
            fail_static(sm, sp, "array length must be at least 1");
            return 0;
        }
        return check_type(sm, t->u.arr.elem, sp, CTX_LET);
    default:
        fail_static(sm, sp, "not a type");
        return 0;
    }
}

/* ---------------- size_of operand (syntax.md §8.8) ---------------- */
/* Check one size_of form (sema.h: the exact rule set). The operand is
   one Type tree; types have no span, so every operand rejection reports
   the form's span — the size_of token (docs/ast.md §5). Resolution runs
   through check_type at the CTX_LET reading, the same reading as the
   type after ':': named operands resolve through the type table and
   compute their layout row on first use, a pointer operand checks its
   pointee's existence only, an array operand applies the §4.4 length
   rules. On success the form's type is u64 exactly (§8.8): the caller
   returns the stage's u64 singleton — the node stores no resolved size
   and sema records none (docs/ast.md §5: codegen folds the value). */
int sema_check_size_of(Sema *sm, const Expr *e)
{
    if (sm->err)
        return 1;
    if (!check_type(sm, e->u.size_of.ty, e->span, CTX_LET))
        return 1;
    return 0;
}

/* ---------------- expression typing ---------------- */
int lvalue_form(const Expr *e)
{
    switch (e->kind) {
    case EX_IDENT:
        return 1;
    case EX_UNARY:
        return e->op == U_DEREF && lvalue_form(e->u.un.operand);
    case EX_INDEX:
        return lvalue_form(e->u.idx.base);
    case EX_FIELD:
        return lvalue_form(e->u.fld.base);
    default:
        return 0;
    }
}

/* ---------------- entry points ---------------- */
/* The stage's own static block (docs/ast.md §10.1): one reservation,
   arena_reset in sema_init is the bulk free between runs. */
_Alignas(8) u8 sema_mem[SEMA_ARENA_BYTES];

void sema_init(Sema *sm, const u8 *src)
{
    sm->src = src;
    sm->arena.base = sema_mem;
    sm->arena.cap = SEMA_ARENA_BYTES;
    sm->arena.used = 0;
    sm->err = 0;
    sm->err_file = 0;
    sm->err_line = 0;
    sm->err_col = 0;
    sm->err_msg = NULL;
    sm->err_buf[0] = '\0';
    sm->top = NULL;
    sm->ntop = 0;
    sm->stbl = NULL;
    sm->nstbl = 0;
    sm->loc = NULL;
    sm->nloc = 0;
    sm->loc_cap = 0;
    sm->loc_base = 0;
    sm->nloc_all = 0;
    sm->in_loop = 0;
    sm->fn_ret = NULL;
    sm->lit_pos = 0;
}

int sema_run(Sema *sm, const Program *prog)
{
    u32 i;
    const Decl *mainfn = NULL;
    if (sm->err)
        return 1;   /* sticky: no side effects, fields unchanged */
    if (prog == NULL)
        return 1;
    /* pass 1: the flat namespace in source order (syntax.md §2); one
       table for both kinds, since fn and global names collide */
    if (prog->ndecls > 0) {
        sm->top = arena_alloc(&sm->arena,
                              (u64)prog->ndecls * sizeof(SemaTop));
        if (sm->top == NULL) {
            Span sp = { 0, 1, 1 };
            fail_static(sm, sp, "program too large");
            return 1;
        }
    }
    /* struct and union rows: one per struct or union declaration, filled
       on first use (sema.h SemaStruct; layout per syntax.md §4.6, §4.7) */
    {
        u32 nst = 0;
        for (i = 0; i < prog->ndecls; i++)
            if (prog->decls[i].kind == DE_STRUCT)
                nst++;
        if (nst > 0) {
            sm->stbl = arena_alloc(&sm->arena, (u64)nst * sizeof(SemaStruct));
            if (sm->stbl == NULL) {
                Span sp = { 0, 1, 1 };
                fail_static(sm, sp, "program too large");
                return 1;
            }
        }
    }
    for (i = 0; i < prog->ndecls; i++) {
        const Decl *d = &prog->decls[i];
        Slice name = decl_name(d);
        if (sm_top_lookup(sm, name)) {
            fail_named(sm, d->span, "duplicate name '", name, "'");
            return 1;
        }
        /* the construct name is reserved (syntax.md §8.8): no top-level
           binding — fn, global, struct or union — may take it */
        if (name_is(sm->src, name, "size_of")) {
            fail_named(sm, d->span, "'", name, "' is a reserved name");
            return 1;
        }
        sm->top[sm->ntop].name = name;
        sm->top[sm->ntop].decl = d;
        sm->ntop++;
        if (d->kind == DE_FN && name_is(sm->src, name, "main"))
            mainfn = d;
    }
    /* entry point: exactly one fn main() -> i32 (syntax.md §2) */
    if (mainfn == NULL) {
        Span sp = { 0, 1, 1 };
        fail_static(sm, sp, "no 'main' function");
        return 1;
    }
    if (mainfn->u.fn.nparams != 0 || mainfn->u.fn.ret == NULL ||
        mainfn->u.fn.ret->kind != TY_PRIM ||
        mainfn->u.fn.ret->prim != PR_I32) {
        fail_static(sm, mainfn->span, "main must be 'fn main() -> i32'");
        return 1;
    }
    /* pass 2: check every declaration in source order */
    for (i = 0; i < prog->ndecls; i++) {
        walk_decl(sm, &prog->decls[i]);
        if (sm->err)
            return 1;
    }
    return 0;
}
