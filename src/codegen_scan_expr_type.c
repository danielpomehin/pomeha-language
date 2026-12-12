/* codegen_scan: expr_type, lvalue_size, expr_size, call_out_bytes. */

#include "codegen_scan_priv.h"

const CGTyS *expr_type(Codegen *g, const Expr *e, const CGTyS *hint)
{
    switch (e->kind) {
    case EX_INT_LIT:
        return hint ? hint : cg.ty_i64;
    case EX_BOOL_LIT:
        return cg.ty_bool;
    case EX_IDENT: {
        CGVar *v = var_lookup(g, e->u.name);
        if (v) return v->ty;
        {
            CGGlob *gl = glob_by_name(g, e->u.name);
            if (gl) return gl->ty;
        }
        fail(g, "internal: unknown name in checked program");
        return NULL;
    }
    case EX_ARRAY_LIT:
        if (!hint || hint->t.kind != 2) {
            fail(g, "internal: array literal outside an array binding");
            return NULL;
        }
        return hint->t.sub;
    case EX_STRUCT_LIT:
        if (!hint || hint->t.kind != 3) {
            fail(g, "internal: struct literal outside a struct binding");
            return NULL;
        }
        return hint;
    case EX_FIELD: {
        const CGTyS *bt = expr_type(g, e->u.fld.base, NULL);
        const CGField *f;
        if (!bt) return NULL;
        if (bt->t.kind != 3) {
            fail(g, "internal: field access on a non-struct");
            return NULL;
        }
        f = field_view(g, bt, e->u.fld.name);
        if (!f) {
            fail(g, "internal: unknown field in checked program");
            return NULL;
        }
        return f->ty;
    }
    case EX_INDEX: {
        const CGTyS *b = expr_type(g, e->u.idx.base, NULL);
        if (!b) return NULL;
        if (b->t.kind != 2) {
            fail(g, "internal: indexing a non-array");
            return NULL;
        }
        return b->t.sub;
    }
    case EX_CALL: {
        CGFn *f;
        if (e->u.call.callee->kind != EX_IDENT) {
            fail(g, "internal: call of a non-name");
            return NULL;
        }
        f = fn_by_name(g, e->u.call.callee->u.name);
        if (!f) {
            fail(g, "internal: call of unknown function");
            return NULL;
        }
        if (!f->ret) {
            fail(g, "internal: void call used as a value");
            return NULL;
        }
        return f->ret;
    }
    case EX_UNARY:
        switch (e->op) {
        case U_NEG:
        case U_BNOT:
            if (is_foldable(e)) return hint ? hint : cg.ty_i64;
            return expr_type(g, e->u.un.operand, NULL);
        case U_NOT:
            return cg.ty_bool;
        case U_DEREF: {
            const CGTyS *t = expr_type(g, e->u.un.operand, NULL);
            if (!t) return NULL;
            if (t->t.kind != 1) {
                fail(g, "internal: dereference of a non-pointer");
                return NULL;
            }
            return t->t.sub;
        }
        case U_ADDR: {
            const CGTyS *t = expr_type(g, e->u.un.operand, NULL);
            if (!t) return NULL;
            return ty_ptr(g, t);
        }
        }
        fail(g, "internal: invalid unary operator");
        return NULL;
    case EX_BINARY: {
        int cmp = e->op >= B_LT && e->op <= B_NE;
        const CGTyS *lt;
        int lf = is_foldable(e->u.bin.lhs);
        int rf = is_foldable(e->u.bin.rhs);
        if (lf && rf && !cmp) return hint ? hint : cg.ty_i64;
        if (rf) {
            lt = expr_type(g, e->u.bin.lhs, NULL);       /* L2: literal takes
                                                           the typed neighbor */
            if (!lt) return NULL;
        } else if (lf) {
            lt = expr_type(g, e->u.bin.rhs, NULL);
            if (!lt) return NULL;
        } else {
            lt = expr_type(g, e->u.bin.lhs, NULL);
            if (!lt) return NULL;
        }
        return cmp ? cg.ty_bool : lt;
    }
    case EX_CAST:
        return ty_of_ast(g, e->u.cast.ty);
    case EX_SIZE_OF:
        return cg.ty_u64;           /* §8.8: u64 exactly, everywhere; not a
                                       literal (§8.6), so no hint retypes it */
    }
    fail(g, "internal: invalid expression node");
    return NULL;
}

u32 lvalue_size(Codegen *g, const Expr *e)
{
    switch (e->kind) {
    case EX_IDENT:
        return 0;                       /* lea, no slot */
    case EX_INDEX:
        return lvalue_size(g, e->u.idx.base) + expr_size(g, e->u.idx.index);
    case EX_FIELD:
        return lvalue_size(g, e->u.fld.base);
    case EX_UNARY:
        if (e->op == U_DEREF) return expr_size(g, e->u.un.operand);
        return 0;
    default:
        return 0;
    }
}

u32 expr_size(Codegen *g, const Expr *e)
{
    u32 n = 1, i;
    switch (e->kind) {
    case EX_INT_LIT:
    case EX_BOOL_LIT:
    case EX_SIZE_OF:
        return 0;                       /* pure: emitted at the consumer */
    case EX_IDENT:
        return 1;                       /* capture: one slot */
    case EX_INDEX:
        return 1 + expr_size(g, e->u.idx.index) + lvalue_size(g, e->u.idx.base);
    case EX_FIELD:
        return 1 + lvalue_size(g, e->u.fld.base);
    case EX_UNARY:
        if (e->op == U_ADDR) {
            /* the address computation itself takes no scratch slot, but
               every capture path still stores the resulting pointer at the
               span's base slot, so the span is at least one slot; a span of
               lvalue_size lets the next captured value reuse the same slot
               (&binding arguments, binary operands) and clobber it */
            u32 l = lvalue_size(g, e->u.un.operand);
            return l ? l : 1;
        }
        return expr_size(g, e->u.un.operand) + 1;
    case EX_CAST:
        return expr_size(g, e->u.cast.operand) + 1;
    case EX_BINARY:
        n = 1;
        if (!is_foldable(e->u.bin.lhs)) n += expr_size(g, e->u.bin.lhs);
        if (!is_foldable(e->u.bin.rhs)) n += expr_size(g, e->u.bin.rhs);
        return n;
    case EX_CALL:
        n = 1;
        for (i = 0; i < e->u.call.nargs; i++)
            n += is_foldable(&e->u.call.args[i]) ? 1
                 : expr_size(g, &e->u.call.args[i]);
        return n;
    case EX_ARRAY_LIT:
        n = 0;
        for (i = 0; i < e->u.arr.nelems; i++)
            n += is_foldable(&e->u.arr.elems[i]) ? 1
                 : expr_size(g, &e->u.arr.elems[i]);
        return n;
    }
    return 0;
}

/* outgoing call area of one call: shadow space plus stack arguments */
u32 call_out_bytes(const Target *t, u32 nargs)
{
    u32 stack = nargs > t->n_int_arg_regs ? nargs - t->n_int_arg_regs : 0;
    return t->shadow_space_bytes + 8 * stack;
}
