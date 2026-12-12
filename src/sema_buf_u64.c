/* sema: buf_u64, prim_name, buf_type, fail_expected, fail_expected_str, fail_op, fail_2u, fail_fit, is_int_prim, is_signed_prim, prim_width, as_struct, typ.... */

#include "sema_priv.h"

/* ---------------- error recording ---------------- */
/* The shared core of this section — fail, fail_static, fail_named and
   the err_buf append helpers — is file-static in sema_internal.h; what
   stays here are the formatted message helpers this file uses alone. */
/* Decimal append for err_buf. */
void buf_u64(Buf *bf, u64 v)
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

const char *prim_name(u8 prim)
{
    static const char *names[9] = { "bool", "i8", "i16", "i32", "i64",
                                    "u8", "u16", "u32", "u64" };
    return names[prim];
}

void buf_type(Buf *bf, const Type *t, const u8 *src)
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
