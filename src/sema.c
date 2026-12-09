/* sema.c — pomeha stage 3 core: shared helpers, the type-tree check and
   the pipeline entry points (docs/syntax.md v0.4 §2–§11, docs/ast.md).

   The stage checks the T9 AST and never rewrites it: everything the walk
   computes lives in Sema's own structures (docs/ast.md). Its files:
   - sema.c          message/format helpers, the primitive predicates and
                     type equality, check_type (the type-tree check) and
                     sema_check_size_of, sema_init/sema_run;
   - sema_big.c      unbounded big-integer arithmetic (magnitude LE limbs);
   - sema_const.c    compile-time constant evaluation (§8.6 L3);
   - sema_names.c    name resolution (locals/tops) and the union literal
                     and member checks of §4.7;
   - sema_expr.c     type_expr — the expression typing rules;
   - sema_stmt.c     statement walking, termination checks, global
                     initializer checks, walk_decl;
   - sema_layout.c   composite layout (struct/union rows, offsets, sizes).
   The file-static internals shared by the stage files live in
   sema_internal.h; sema.h is the stage's only public contract.

   Reporting: the sticky first-error model (parser.h) — once err is 1,
   later sema_run calls return 1 without side effects. No C library: all
   formatting into err_buf is manual (architecture.md §2). */
#include <stddef.h>   /* NULL: freestanding header, no library functions */
#include "sema.h"
#include "sema_internal.h"

/* ---------------- error recording ---------------- */

/* The shared core of this section — fail, fail_static, fail_named and
   the err_buf append helpers — is file-static in sema_internal.h; what
   stays here are the formatted message helpers this file uses alone. */

/* Decimal append for err_buf. */
static void buf_u64(Buf *bf, u64 v)
{
    char tmp[24];
    u32 i = 0;
    if (v == 0) {
        buf_chr(bf, '0');
        return;
    }
    while (v > 0) {
        tmp[i++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (i > 0)
        buf_chr(bf, tmp[--i]);
}



static const char *prim_name(u8 prim)
{
    static const char *names[9] = { "bool", "i8", "i16", "i32", "i64",
                                    "u8", "u16", "u32", "u64" };
    return names[prim];
}



static void buf_type(Buf *bf, const Type *t, const u8 *src)
{
    if (t == NULL) {
        buf_str(bf, "void");
        return;
    }
    switch (t->kind) {
    case TY_PRIM:
        buf_str(bf, prim_name(t->prim));
        break;
    case TY_PTR:
        buf_chr(bf, '*');
        buf_type(bf, t->u.inner, src);
        break;
    case TY_ARRAY:
        buf_chr(bf, '[');
        buf_u64(bf, t->u.arr.len);
        buf_chr(bf, ']');
        buf_type(bf, t->u.arr.elem, src);
        break;
    case TY_NAMED:
        buf_name(bf, src, t->u.name);
        break;
    default:
        buf_str(bf, "?");
        break;
    }
}



/* "expected X, found Y" with both sides as types. */
 void fail_expected(Sema *sm, Span sp, const Type *want,
                          const Type *found)
{
    Buf bf;
    buf_init(sm, &bf);
    buf_str(&bf, "expected ");
    buf_type(&bf, want, sm->src);
    buf_str(&bf, ", found ");
    buf_type(&bf, found, sm->src);
    fail(sm, sp);
    if (sm->err_msg == NULL)
        sm->err_msg = sm->err_buf;
}



/* "expected X, found Y" with the found side as raw text (an untyped
   integer constant reads "integer literal" at a bare literal node and
   "integer constant" when folded from a larger expression). */
 void fail_expected_str(Sema *sm, Span sp, const Type *want,
                              const char *found)
{
    Buf bf;
    buf_init(sm, &bf);
    buf_str(&bf, "expected ");
    buf_type(&bf, want, sm->src);
    buf_str(&bf, ", found ");
    buf_str(&bf, found);
    fail(sm, sp);
    if (sm->err_msg == NULL)
        sm->err_msg = sm->err_buf;
}



/* "operator 'op' tail" / "unary 'op' tail". */
 void fail_op(Sema *sm, Span sp, const char *kind, const char *op,
                    const char *tail)
{
    Buf bf;
    buf_init(sm, &bf);
    buf_str(&bf, kind);
    buf_chr(&bf, ' ');
    buf_chr(&bf, '\'');
    buf_str(&bf, op);
    buf_chr(&bf, '\'');
    buf_str(&bf, tail);
    fail(sm, sp);
    if (sm->err_msg == NULL)
        sm->err_msg = sm->err_buf;
}



/* "...N...M..." with two numbers. */
 void fail_2u(Sema *sm, Span sp, const char *pre, u64 a,
                    const char *mid, u64 b)
{
    Buf bf;
    buf_init(sm, &bf);
    buf_str(&bf, pre);
    buf_u64(&bf, a);
    buf_str(&bf, mid);
    buf_u64(&bf, b);
    fail(sm, sp);
    if (sm->err_msg == NULL)
        sm->err_msg = sm->err_buf;
}



 void fail_fit(Sema *sm, Span sp, const Type *t, int literal)
{
    Buf bf;
    buf_init(sm, &bf);
    buf_str(&bf, literal ? "literal does not fit " : "constant does not fit ");
    buf_type(&bf, t, sm->src);
    fail(sm, sp);
    if (sm->err_msg == NULL)
        sm->err_msg = sm->err_buf;
}



/* ---------------- type helpers ---------------- */

/* Sema's own singletons for types the AST has no node for (the default
   i64 of syntax.md §8.6 L4, bool results, the u64 index type). */
 const Type T_BOOL = { TY_PRIM, PR_BOOL, 0, 0, { 0 } };


 const Type T_I64  = { TY_PRIM, PR_I64,  0, 0, { 0 } };


 const Type T_U64  = { TY_PRIM, PR_U64,  0, 0, { 0 } };



 int is_int_prim(const Type *t)
{
    return t != NULL && t->kind == TY_PRIM && t->prim != PR_BOOL;
}



 int is_signed_prim(const Type *t)
{
    return t->prim == PR_I8 || t->prim == PR_I16 ||
           t->prim == PR_I32 || t->prim == PR_I64;
}



 u8 prim_width(const Type *t)   /* bytes */
{
    static const u8 w[9] = { 1, 1, 2, 4, 8, 1, 2, 4, 8 };
    return w[t->prim];
}



/* Is t a struct or union type? Returns its layout row, or NULL for every
   other type (syntax.md §4.6, §4.7); the row's is_union flag selects the
   layout rule. */
 const SemaStruct *as_struct(Sema *sm, const Type *t)
{
    if (t == NULL || t->kind != TY_NAMED)
        return NULL;
    return struct_lookup(sm, t->u.name);
}



/* Structural equality (syntax.md: "the same type", "the same pointee
   type"). Array lengths compare exactly; int_of types are rejected
   before any comparison, so both sides are well-formed here. Named
   (struct or union) types are identical exactly when they resolve to the
   same row — the flat namespace makes the name the identity. */
 int type_eq(Sema *sm, const Type *a, const Type *b)
{
    if (a == b)
        return 1;
    if (a == NULL || b == NULL || a->kind != b->kind)
        return 0;
    switch (a->kind) {
    case TY_PRIM:
        return a->prim == b->prim;
    case TY_PTR:
        return type_eq(sm, a->u.inner, b->u.inner);
    case TY_ARRAY:
        return a->u.arr.len == b->u.arr.len &&
               type_eq(sm, a->u.arr.elem, b->u.arr.elem);
    case TY_NAMED: {
        const SemaStruct *sa = struct_lookup(sm, a->u.name);
        const SemaStruct *sb = struct_lookup(sm, b->u.name);
        if (sa != NULL && sb != NULL)
            return sa == sb;
        return slice_eq(sm->src, a->u.name, b->u.name);
    }
    default:
        return 0;
    }
}



/* One sema type node: the & operator's result needs a fresh *T
   (docs/ast.md §4 allows the semantic stage to canonicalize types into
   its own structures). */
 const Type *mk_ptr(Sema *sm, const Type *inner, Span sp)
{
    Type *t = arena_alloc(&sm->arena, sizeof(Type));
    if (t == NULL) {
        fail_static(sm, sp, "program too large");
        return NULL;
    }
    t->kind = TY_PTR;
    t->prim = 0;
    t->int_of = 0;
    t->pad = 0;
    t->u.inner = (Type *)inner;
    return t;
}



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
static _Alignas(8) u8 sema_mem[SEMA_ARENA_BYTES];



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
