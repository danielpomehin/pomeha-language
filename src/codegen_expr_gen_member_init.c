/* codegen_expr: gen_member_init, cg_union_lit. */

#include "codegen_expr_priv.h"

/* one member of a composite initializer into the binding's storage at off
   from rsp (the runtime analog of emit_const_data): a nested struct
   literal or array-of-struct literal recurses into the member's own
   bytes, a union member delegates to cg_union_lit's zero-then-store, a
   scalar takes the normal gen_value_reg path and one store at
   the member's width; interior padding bytes of the storage are never
   written and never read (the same rule as the .rodata/.data layout) */
int gen_member_init(Codegen *g, const Expr *e, const CGTyS *t, u32 off)
{
    u32 i;
    if (t->t.kind == 3) {
        if (t->t.is_union) {
            /* union member (codegen.h §union emission): the destination
               the enclosing position owns is this member's own bytes at
               `off`; the zero-then-store lowering is cg_union_lit's */
            if (!e || e->kind != EX_STRUCT_LIT)
                return fail(g, "internal: union binding without union literal");
            if (e->u.slit.ninits != 1)
                return fail(g, "internal: union literal member count mismatch");
            cg.ulit_ty = t;
            cg.ulit_dst = off;
            cg_union_lit(g, e);
            return g->err ? 1 : 0;
        }
        if (!e || e->kind != EX_STRUCT_LIT)
            return fail(g, "internal: struct binding without struct literal");
        if (e->u.slit.ninits != t->t.nfields)
            return fail(g, "internal: struct literal field count mismatch");
        for (i = 0; i < t->t.nfields; i++)
            if (gen_member_init(g, e->u.slit.inits[i].val, t->t.fields[i].ty,
                                off + t->t.fields[i].off)) return 1;
        return 0;
    }
    if (t->t.kind == 2) {
        if (!e || e->kind != EX_ARRAY_LIT)
            return fail(g, "internal: array binding without array literal");
        if (e->u.arr.nelems != t->t.alen)
            return fail(g, "internal: array literal length mismatch");
        for (i = 0; i < e->u.arr.nelems; i++)
            if (gen_member_init(g, &e->u.arr.elems[i], t->t.sub,
                                off + (u32)(i * t->t.elem_size))) return 1;
        return 0;
    }
    if (gen_value_reg(g, e, t, RG_RAX, 0)) return 1;
    mov_mr(g, RG_RSP, (s32)off, RG_RAX, t->t.width);
    return 0;
}

/* ---- union emission (codegen.h §union emission; declared by T32,
   defined here by T35) ---- */
/* the union reading of EX_STRUCT_LIT: zero-then-store into the
   destination the enclosing position owns (fresh local slot, array
   element, enclosing literal field — the ST_LET path and gen_member_init
   set cg.ulit_ty / cg.ulit_dst immediately before calling). Fixed order:
   (1) zero the full union size with immediate-to-memory stores of the
   largest width that fits the remaining bytes (8/4/2/1, unaligned
   allowed), consuming no register; (2) evaluate the single member value
   through the ordinary expression path — no destination register is held
   across this step, the member expression may contain calls; (3) write
   the member value at offset 0 by the ordinary rule for its type, a
   width-store for primitives, bool and pointers, the existing
   aggregate-literal lowering in place for struct, union and array
   members. Zeroing first keeps the whole storage defined before any side
   effect of the member expression. */
void cg_union_lit(Codegen *g, const Expr *lit)
{
    const CGTyS *t = cg.ulit_ty;
    const CGField *m;
    u32 dst = cg.ulit_dst;
    u32 off, size;
    if (!lit || lit->kind != EX_STRUCT_LIT) {
        fail(g, "internal: union literal outside an initializer");
        return;
    }
    if (!t || t->t.kind != 3 || !t->t.is_union) {
        fail(g, "internal: union literal without a union binding");
        return;
    }
    if (lit->u.slit.ninits != 1) {
        fail(g, "internal: union literal member count mismatch");
        return;
    }
    m = field_view(g, t, lit->u.slit.inits[0].name);
    if (!m) {
        fail(g, "internal: unknown field in checked program");
        return;
    }
    /* (1) zero the full storage from offset 0 upward, largest width first
       (the 8/4/2/1 ladder covers every remaining byte count greedily) */
    size = t->t.width;
    for (off = 0; off < size; ) {
        u32 rem = size - off;
        u32 w = rem >= 8 ? 8 : (rem >= 4 ? 4 : (rem >= 2 ? 2 : 1));
        mov_mi(g, RG_RSP, (s32)(dst + off), 0, w);
        off += w;
    }
    if (m->ty->t.kind >= 2) {
        /* (2)+(3) composite member: the existing aggregate-literal
           lowering in place, into the same bytes (the checker guarantees
           the matching literal kind and exactly one entry per level) */
        gen_member_init(g, lit->u.slit.inits[0].val, m->ty, dst);
        return;
    }
    /* scalar member: ordinary expression path, then the width-store */
    if (gen_value_reg(g, lit->u.slit.inits[0].val, m->ty, RG_RAX, 0)) return;
    mov_mr(g, RG_RSP, (s32)dst, RG_RAX, m->ty->t.width);
}
