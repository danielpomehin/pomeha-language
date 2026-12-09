/* codegen_scan.c — pomeha stage 4, collection and the static pre-pass
   (docs/backend.md §4).

   Pass 1 collects the top-level tables (functions, globals, structs) and
   builds the derived type views ty_new/ty_prim/ty_ptr and expr_type — the
   single source of type truth for every emission decision. The scan pass
   then computes, per function, every expression's fixed stack slot and the
   outgoing-call area (backend.md §4: one slot per node, scratch in
   RAX/RCX inside a single node, nothing live across nodes or calls — no
   register allocator). */
#include "codegen.h"
#include "codegen_internal.h"


/* ---- derived type views (backend.md consumes types through the
   annotated AST of parser.h; no type information is written back) ---- */

CGTyS *ty_new(Codegen *g)
{
    if (cg.ntys >= CG_MAX_TYS) {
        fail(g, "type table exhausted");
        return NULL;
    }
    return &cg.tys[cg.ntys++];
}



const CGTyS *ty_prim(Codegen *g, int prim)
{
    static const struct { u32 w, a; u8 sign, is_bool; } pt[9] = {
        { 1, 1, 0, 1 },   /* PR_BOOL */
        { 1, 1, 1, 0 },   /* PR_I8   */
        { 2, 2, 1, 0 },   /* PR_I16  */
        { 4, 4, 1, 0 },   /* PR_I32  */
        { 8, 8, 1, 0 },   /* PR_I64  */
        { 1, 1, 0, 0 },   /* PR_U8   */
        { 2, 2, 0, 0 },   /* PR_U16  */
        { 4, 4, 0, 0 },   /* PR_U32  */
        { 8, 8, 0, 0 },   /* PR_U64  */
    };
    CGTyS *t = ty_new(g);
    if (!t) return NULL;
    t->t.kind = 0;
    t->t.prim = (u8)prim;
    t->t.sign = pt[prim].sign;
    t->t.is_bool = pt[prim].is_bool;
    t->t.is_union = 0;
    t->t.width = pt[prim].w;
    t->t.align = pt[prim].a;
    t->t.elem_size = 0;
    t->t.alen = 0;
    t->t.ast = NULL;
    t->t.sub = NULL;
    t->t.fields = NULL;
    t->t.nfields = 0;
    return t;
}



const CGTyS *ty_ptr(Codegen *g, const CGTyS *pointee)
{
    CGTyS *t = ty_new(g);
    if (!t) return NULL;
    t->t.kind = 1;
    t->t.prim = 0;
    t->t.sign = 0;
    t->t.is_bool = 0;
    t->t.is_union = 0;
    t->t.width = 8;
    t->t.align = 8;
    t->t.elem_size = 0;
    t->t.alen = 0;
    t->t.ast = NULL;
    t->t.sub = pointee;
    t->t.fields = NULL;
    t->t.nfields = 0;
    return t;
}



/* Field view of a struct by selector, or NULL. */
 const CGField *field_view(Codegen *g, const CGTyS *st, Slice name)
{
    u32 i, j;
    for (i = 0; i < st->t.nfields; i++) {
        const CGField *f = &st->t.fields[i];
        if (f->name.len != name.len) continue;
        for (j = 0; j < name.len; j++)
            if (g->src[f->name.off + j] != g->src[name.off + j]) break;
        if (j == name.len) return f;
    }
    return NULL;
}



/* ---- name tables: two passes over Program (syntax.md §2), the same
   flat namespace sema validated; lookup is linear, deterministic ---- */

 int slice_is(Codegen *g, Slice s, const char *lit)
{
    u32 n = 0, i;
    while (lit[n]) n++;
    if (s.len != n) return 0;
    for (i = 0; i < n; i++)
        if (g->src[s.off + i] != (u8)lit[i]) return 0;
    return 1;
}



 int collect_tops(Codegen *g)
{
    const Program *p = g->prog;
    u32 i;
    cg.nfns = 0;
    cg.nglobs = 0;
    cg.nnames = 0;
    cg.nstructs = 0;
    cg.nfields = 0;
    /* pass 1a: struct memo rows first, so a struct type used before its
       declaration resolves (the namespace is order-independent, §2; the
       views themselves are built lazily by ty_of_ast) */
    for (i = 0; i < p->ndecls; i++) {
        const Decl *d = &p->decls[i];
        if (d->kind != DE_STRUCT)
            continue;
        if (cg.nnames >= CG_MAX_TOPS)
            return fail(g, "too many top-level declarations");
        cg.names[cg.nnames].name = d->u.strct.name;
        cg.names[cg.nnames].index = cg.nstructs;
        cg.names[cg.nnames].kind = 2;
        cg.nnames++;
        cg.structs[cg.nstructs].name = d->u.strct.name;
        cg.structs[cg.nstructs].decl = d;
        cg.structs[cg.nstructs].view = NULL;
        cg.structs[cg.nstructs].state = 0;
        cg.nstructs++;
    }
    /* pass 1b: functions and globals in source order */
    for (i = 0; i < p->ndecls; i++) {
        const Decl *d = &p->decls[i];
        if (d->kind == DE_STRUCT)
            continue;
        if (cg.nfns + cg.nglobs >= CG_MAX_TOPS)
            return fail(g, "too many top-level declarations");
        if (d->kind == DE_FN) {
            CGFn *f = &cg.fns[cg.nfns];
            f->name = d->u.fn.name;
            f->ret = d->u.fn.ret ? ty_of_ast(g, d->u.fn.ret) : NULL;
            if (g->err) return 1;
            f->params = d->u.fn.params;
            f->nparams = d->u.fn.nparams;
            if (cg_nptys + f->nparams > CG_MAX_PARAMS ||
                cg_nptys + f->nparams < cg_nptys)
                return fail(g, "too many parameters");
            f->ptys = &cg_pty_tbl[cg_nptys];
            {
                u32 pi;
                for (pi = 0; pi < f->nparams; pi++) {
                    f->ptys[pi] = ty_of_ast(g, f->params[pi].ty);
                    if (g->err) return 1;
                    cg_nptys++;
                }
            }
            /* labels 1..NF+NG are reserved in declaration order (see
               codegen_run); a global declared before this fn has already
               taken its slot, so the fn formula counts globals too */
            f->label = 1 + cg.nfns + cg.nglobs;
            f->decl = d;
            if (cg.nnames >= CG_MAX_TOPS)
                return fail(g, "too many top-level declarations");
            cg.names[cg.nnames].name = d->u.fn.name;
            cg.names[cg.nnames].index = cg.nfns;
            cg.names[cg.nnames].kind = 1;
            cg.nnames++;
            cg.nfns++;
        } else {
            CGGlob *gl = &cg.globs[cg.nglobs];
            gl->name = d->u.let.name;
            gl->ty = ty_of_ast(g, d->u.let.ty);
            if (g->err) return 1;
            gl->mut = d->mut;
            gl->label = 1 + cg.nfns + cg.nglobs;
            gl->size = gl->ty->t.width;
            gl->init = d->u.let.init;
            if (cg.nnames >= CG_MAX_TOPS)
                return fail(g, "too many top-level declarations");
            cg.names[cg.nnames].name = d->u.let.name;
            cg.names[cg.nnames].index = cg.nglobs;
            cg.names[cg.nnames].kind = 0;
            cg.nnames++;
            cg.nglobs++;
        }
    }
    return 0;
}



static CGName *top_lookup(Codegen *g, Slice name)
{
    u32 i, j;
    for (i = 0; i < cg.nnames; i++) {
        CGName *n = &cg.names[i];
        if (n->name.len != name.len) continue;
        for (j = 0; j < name.len; j++)
            if (g->src[n->name.off + j] != g->src[name.off + j]) break;
        if (j == name.len) return n;
    }
    return NULL;
}



 CGVar *var_lookup(Codegen *g, Slice name)
{
    u32 i, j;
    for (i = 0; i < cg.nvars; i++) {
        CGVar *v = &cg.vars[i];
        if (v->name.len != name.len) continue;
        for (j = 0; j < name.len; j++)
            if (g->src[v->name.off + j] != g->src[name.off + j]) break;
        if (j == name.len) return v;
    }
    return NULL;
}



 CGFn *fn_by_name(Codegen *g, Slice name)
{
    CGName *n = top_lookup(g, name);
    if (!n || n->kind != 1) return NULL;
    return &cg.fns[n->index];
}



 CGGlob *glob_by_name(Codegen *g, Slice name)
{
    CGName *n = top_lookup(g, name);
    if (!n || n->kind != 0) return NULL;
    return &cg.globs[n->index];
}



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
static u32 call_out_bytes(const Target *t, u32 nargs)
{
    u32 stack = nargs > t->n_int_arg_regs ? nargs - t->n_int_arg_regs : 0;
    return t->shadow_space_bytes + 8 * stack;
}



static void scan_call(Codegen *g, const Expr *e)
{
    u32 i;
    if (e->kind != EX_CALL) {
        if (e->kind == EX_UNARY) { scan_call(g, e->u.un.operand); return; }
        if (e->kind == EX_CAST) { scan_call(g, e->u.cast.operand); return; }
        if (e->kind == EX_FIELD) { scan_call(g, e->u.fld.base); return; }
        if (e->kind == EX_BINARY) {
            scan_call(g, e->u.bin.lhs);
            scan_call(g, e->u.bin.rhs);
            return;
        }
        if (e->kind == EX_INDEX) {
            scan_call(g, e->u.idx.base);
            scan_call(g, e->u.idx.index);
            return;
        }
        if (e->kind == EX_ARRAY_LIT) {
            for (i = 0; i < e->u.arr.nelems; i++) scan_call(g, &e->u.arr.elems[i]);
            return;
        }
        if (e->kind == EX_STRUCT_LIT) {
            for (i = 0; i < e->u.slit.ninits; i++) scan_call(g, e->u.slit.inits[i].val);
            return;
        }
        return;
    }
    {
        u32 ob = call_out_bytes(g->tgt, e->u.call.nargs);
        if (ob > cg.outbytes) cg.outbytes = ob;
        if (e->u.call.nargs > CG_MAX_ARGS) {
            fail(g, "too many call arguments");
            return;
        }
        for (i = 0; i < e->u.call.nargs; i++) scan_call(g, &e->u.call.args[i]);
    }
}



/* slot budget of one initializer member: members are emitted sequentially
   into the binding's storage, so the budget is the max of one member
   emission; a nested struct literal or array-of-struct literal recurses
   into its own members (the same rule the emission applies), a scalar
   counts its gen_expr_slot span as usual */
static u32 init_budget(Codegen *g, const Expr *e, const CGTyS *t)
{
    u32 n = 0, i;
    if (t->t.kind == 3) {
        if (t->t.is_union) {
            /* union literal: the checker guarantees exactly one FieldInit
               entry (codegen.h §union emission); the budget is the member
               value's own emission, recursing into nested composite
               literals the same way the struct path does */
            const CGField *m;
            if (!e || e->kind != EX_STRUCT_LIT)
                return fail(g, "internal: union binding without union literal"), 0;
            if (e->u.slit.ninits != 1)
                return fail(g, "internal: union literal member count mismatch"), 0;
            m = field_view(g, t, e->u.slit.inits[0].name);
            if (!m)
                return fail(g, "internal: unknown field in checked program"), 0;
            return init_budget(g, e->u.slit.inits[0].val, m->ty);
        }
        if (!e || e->kind != EX_STRUCT_LIT)
            return fail(g, "internal: struct binding without struct literal"), 0;
        if (e->u.slit.ninits != t->t.nfields)
            return fail(g, "internal: struct literal field count mismatch"), 0;
        for (i = 0; i < t->t.nfields; i++) {
            u32 es = init_budget(g, e->u.slit.inits[i].val, t->t.fields[i].ty);
            if (es > n) n = es;
        }
        return n;
    }
    if (t->t.kind == 2) {
        if (!e || e->kind != EX_ARRAY_LIT)
            return fail(g, "internal: array binding without array literal"), 0;
        if (e->u.arr.nelems != t->t.alen)
            return fail(g, "internal: array literal length mismatch"), 0;
        for (i = 0; i < e->u.arr.nelems; i++) {
            u32 es = init_budget(g, &e->u.arr.elems[i], t->t.sub);
            if (es > n) n = es;
        }
        return n;
    }
    return is_foldable(e) ? 0 : expr_size(g, e);
}



/* per-function pre-pass: locals, slot budget, outgoing area */
static int scan_stmt(Codegen *g, const Stmt *st, u32 *temps);



 int scan_block(Codegen *g, const Block *b, u32 *temps)
{
    u32 i;
    for (i = 0; i < b->nstmts; i++)
        if (scan_stmt(g, &b->stmts[i], temps)) return 1;
    return 0;
}



static int scan_stmt(Codegen *g, const Stmt *st, u32 *temps)
{
    u32 t, i;
    switch (st->kind) {
    case ST_LET: {
        const CGTyS *ty = ty_of_ast(g, st->u.let.ty);
        CGVar *v;
        u32 sz;
        if (g->err) return 1;
        if (cg.nvars >= CG_MAX_VARS) return fail(g, "too many locals");
        if (cg.varbytes + ty->t.width < cg.varbytes ||
            align_to(cg.varbytes, ty->t.align) + ty->t.width > CG_VAR_BYTES)
            return fail(g, "frame too large");
        cg.varbytes = align_to(cg.varbytes, ty->t.align);
        v = &cg.vars[cg.nvars++];
        v->name = st->u.let.name;
        v->ty = ty;
        v->off = cg.varbytes;
        sz = align_to(ty->t.width, 8);
        v->size = sz;
        cg.varbytes += sz;
        if (ty->t.kind == 2 && (!st->u.let.init || st->u.let.init->kind != EX_ARRAY_LIT))
            return fail(g, "internal: array binding without array literal");
        if (ty->t.kind == 3 && (!st->u.let.init || st->u.let.init->kind != EX_STRUCT_LIT))
            return fail(g, "internal: struct binding without struct literal");
        if (ty->t.kind == 3 && ty->t.is_union) {
            /* union literal: exactly one member (codegen.h §union
               emission); the member expression may contain calls, so it
               takes the ordinary call scan like a scalar initializer, and
               the slot budget is the member value's own */
            scan_call(g, st->u.let.init->u.slit.inits[0].val);
            t = init_budget(g, st->u.let.init, ty);
            if (t > *temps) *temps = t;
            return 0;
        }
        if (ty->t.kind == 3) {
            /* field values are emitted sequentially into the binding's
               storage; the slot budget is the max of one member emission,
               recursing into nested struct literals and array-of-struct
               literals (like array elements) */
            if (st->u.let.init->u.slit.ninits != ty->t.nfields)
                return fail(g, "internal: struct literal field count mismatch");
            scan_call(g, st->u.let.init);   /* calls inside member values */
            for (i = 0; i < ty->t.nfields; i++) {
                u32 es = init_budget(g, st->u.let.init->u.slit.inits[i].val,
                                     ty->t.fields[i].ty);
                if (es > *temps) *temps = es;
            }
            return 0;
        }
        if (st->u.let.init && st->u.let.init->kind == EX_ARRAY_LIT) {
            scan_call(g, st->u.let.init);   /* calls inside element values */
            for (i = 0; i < st->u.let.init->u.arr.nelems; i++) {
                u32 es = init_budget(g, &st->u.let.init->u.arr.elems[i],
                                     ty->t.sub);
                if (es > *temps) *temps = es;   /* elements are sequential */
            }
        } else if (st->u.let.init) {
            scan_call(g, st->u.let.init);
            t = is_foldable(st->u.let.init) ? 0 : expr_size(g, st->u.let.init);
            if (t > *temps) *temps = t;
        }
        return 0;
    }
    case ST_ASSIGN:
        scan_call(g, st->u.assign.target);
        scan_call(g, st->u.assign.value);
        t = expr_size(g, st->u.assign.value) + lvalue_size(g, st->u.assign.target) + 2;
        if (t > *temps) *temps = t;
        return 0;
    case ST_IF: {
        u32 bt = 0, et = 0;
        scan_call(g, st->u.ifsel.cond);
        t = expr_size(g, st->u.ifsel.cond) + 1;
        if (scan_block(g, st->u.ifsel.then_blk, &bt)) return 1;
        if (st->u.ifsel.else_blk && scan_block(g, st->u.ifsel.else_blk, &et)) return 1;
        if (bt > t) t = bt;
        if (et > t) t = et;
        if (t > *temps) *temps = t;
        return 0;
    }
    case ST_WHILE: {
        u32 bt = 0;
        scan_call(g, st->u.wh.cond);
        t = expr_size(g, st->u.wh.cond) + 1;
        if (scan_block(g, st->u.wh.body, &bt)) return 1;
        if (bt > t) t = bt;
        if (t > *temps) *temps = t;
        return 0;
    }
    case ST_RETURN:
        if (st->u.ret.value) {
            scan_call(g, st->u.ret.value);
            t = expr_size(g, st->u.ret.value) + 1;
            if (t > *temps) *temps = t;
        }
        return 0;
    case ST_CALL: {
        CGFn *f = fn_by_name(g, st->u.call.name);
        u32 ob;
        if (!f) return fail(g, "internal: call of unknown function");
        if (st->u.call.nargs > CG_MAX_ARGS) return fail(g, "too many call arguments");
        ob = call_out_bytes(g->tgt, st->u.call.nargs);
        if (ob > cg.outbytes) cg.outbytes = ob;
        t = 1;
        for (i = 0; i < st->u.call.nargs; i++) {
            scan_call(g, &st->u.call.args[i]);
            t += is_foldable(&st->u.call.args[i]) ? 1
                 : expr_size(g, &st->u.call.args[i]);
        }
        if (t > *temps) *temps = t;
        return 0;
    }
    case ST_BREAK:
    case ST_CONTINUE:
        return 0;
    }
    return fail(g, "internal: invalid statement node");
}
