/* test_codegen_comp: st, st_let, st_assign, st_ret, blk, d_fn, d_let, prog, reset_pool, t_rva_of, check_fixups. */

#include "suite.h"

Stmt *st(int kind)
{
    Stmt *s = &stmts[n_stmts++];
    memset(s, 0, sizeof *s);
    s->kind = (u8)kind;
    return s;
}

Stmt *st_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init, int mut)
{
    Stmt *s = st(ST_LET);
    s->mut = (u8)mut;
    s->u.let.name = sl(pat, rel, len);
    s->u.let.ty = t;
    s->u.let.init = init;
    return s;
}

Stmt *st_assign(Expr *target, Expr *value)
{
    Stmt *s = st(ST_ASSIGN);
    s->u.assign.target = target;
    s->u.assign.value = value;
    return s;
}

Stmt *st_ret(Expr *v)
{
    Stmt *s = st(ST_RETURN);
    s->u.ret.value = v;
    return s;
}

Block *blk(Stmt **list, u32 n)
{
    Block *b = &blocks[n_blocks++];
    u32 i;
    b->nstmts = n;
    if (n) {
        for (i = 0; i < n; i++) stmts[n_stmts++] = *list[i];
        b->stmts = &stmts[n_stmts - n];
    } else {
        b->stmts = NULL;
    }
    return b;
}

Decl *d_fn(const char *pat, u32 rel, u32 len, Type *ret,
                  Param *plist, u32 np, Block *body)
{
    Decl *d = &decls[n_decls++];
    memset(d, 0, sizeof *d);
    d->kind = DE_FN;
    d->u.fn.name = sl(pat, rel, len);
    d->u.fn.ret = ret;
    d->u.fn.params = np ? plist : NULL;
    d->u.fn.nparams = np;
    d->u.fn.body = body;
    return d;
}

Decl *d_let(const char *pat, u32 rel, u32 len, Type *t, Expr *init, int mut)
{
    Decl *d = &decls[n_decls++];
    memset(d, 0, sizeof *d);
    d->kind = DE_LET;
    d->mut = (u8)mut;
    d->u.let.name = sl(pat, rel, len);
    d->u.let.ty = t;
    d->u.let.init = init;
    return d;
}

const Program *prog(Decl **list, u32 n)
{
    static Program p;
    static Decl pd[POOL];
    u32 i;
    for (i = 0; i < n; i++) pd[i] = *list[i];
    p.decls = n ? pd : NULL;
    p.ndecls = n;
    return &p;
}

void reset_pool(void)
{
    n_exprs = n_stmts = n_blocks = n_params = n_fields = n_finits = 0;
    n_decls = n_types = 0;
}

/* ---- common checks over one produced image ---- */
/* every REL32 fixup must point exactly at its label after the patch pass;
   the layout math mirrors backend.md §6.1 independently of pe.c */
u32 t_rva_of(Codegen *cg, SecId s)
{
    u32 rva = 0x1000;
    SecId i;
    for (i = SEC_TEXT; i < s; i++) {
        rva += (u32)cg->sec[i].used;
        rva = (rva + 0xFFFu) & ~0xFFFu;
    }
    return rva;
}

void check_fixups(Codegen *cg, const u8 *img, const char *tag)
{
    u32 i;
    for (i = 0; i < cg->nfixups; i++) {
        Fixup *f = &cg->fixups[i];
        char name[96];
        u32 site_rva = t_rva_of(cg, (SecId)f->sec) + f->off;
        u32 target_rva = t_rva_of(cg, (SecId)cg->labels[f->label].sec) +
                         cg->labels[f->label].off;
        u8 *site = (u8 *)img + 0x200;
        SecId s;
        for (s = SEC_TEXT; s < (SecId)f->sec; s++)
            site += (( (u32)cg->sec[s].used + 0x1FFu) & ~0x1FFu);
        site += f->off;
        sprintf(name, "%s: fixup %u resolved (kind %u)", tag, i, f->kind);
        if (f->kind == FX_REL32_BR || f->kind == FX_REL32_RIP) {
            u32 rel = rd32(site);
            ck((u32)((u64)site_rva + 4 + rel) == target_rva, name);
        } else {
            sprintf(name, "%s: fixup %u ABS64 value", tag, i);
            ck(rd64(site) == (u64)0x10000000u + target_rva + f->addend, name);
        }
        sprintf(name, "%s: fixup %u label defined", tag, i);
        ck(cg->labels[f->label].defined == 1, name);
    }
}
