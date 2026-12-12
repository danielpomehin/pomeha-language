/* test_codegen_align: ck, rd32, rd64, t_rva_of, check_fixups, find_bytes, count_op, scan_zero_stores, soff, sl, test_codegen_align_ty_prim, ty_array, ty_named, ex, e_int. */

#include "suite.h"

int g_fail = 0;

void ck(int ok, const char *name)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fail++;
    }
}

u32 rd32(const u8 *p)
{
    return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}

u64 rd64(const u8 *p)
{
    return rd32(p) | (u64)rd32(p + 4) << 32;
}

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
            site += (((u32)cg->sec[s].used + 0x1FFu) & ~0x1FFu);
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

/* ---- byte-pattern scans (same helpers as tests/test_codegen.c) ---- */
int find_bytes(const u8 *buf, u32 used, const u8 *pat, u32 plen)
{
    u32 i;
    for (i = 0; i + plen <= used; i++) {
        u32 k;
        int ok = 1;
        for (k = 0; k < plen; k++)
            if (buf[i + k] != pat[k]) { ok = 0; break; }
        if (ok) return (int)i;
    }
    return -1;
}

int count_op(const u8 *buf, u32 used, const u8 *pat, u32 plen,
                    const u8 *excl, u32 nexcl)
{
    u32 i, n = 0;
    for (i = 0; i + plen <= used; i++) {
        u32 k;
        int ok = 1;
        for (k = 0; k < plen; k++)
            if (buf[i + k] != pat[k]) { ok = 0; break; }
        if (!ok || (i > 0 && nexcl > 0)) {
            u32 j;
            for (j = 0; ok && j < nexcl; j++)
                if (i > 0 && buf[i - 1] == excl[j]) ok = 0;
        }
        if (ok) n++;
    }
    return (int)n;
}

/* immediate-to-memory zero stores by width class z[0..3] = 8/4/2/1-byte
   (48 C7 / C7 / 66 C7 / C6, reg field 0, memory operand); the union
   zeroing pass is the only source of such stores in these programs */
void scan_zero_stores(const u8 *t, u32 used, u32 z[4])
{
    u32 i = 0;
    z[0] = z[1] = z[2] = z[3] = 0;
    while (i < used) {
        u32 moff = 0, wcls = 4;
        if (t[i] == 0x48 && i + 2 < used && t[i + 1] == 0xC7) { moff = 2; wcls = 0; }
        else if (t[i] == 0xC7) { moff = 1; wcls = 1; }
        else if (t[i] == 0x66 && i + 2 < used && t[i + 1] == 0xC7) { moff = 2; wcls = 2; }
        else if (t[i] == 0xC6) { moff = 1; wcls = 3; }
        if (wcls == 4) { i++; continue; }
        {
            u32 m = t[i + moff], mod = (m >> 6) & 3, immlen, pos;
            if (((m >> 3) & 7) != 0 || mod == 3 ||
                (mod == 0 && (m & 7) == 5)) { i++; continue; }
            immlen = (wcls <= 1) ? 4 : (wcls == 2 ? 2 : 1);
            pos = i + moff + 1;
            if ((m & 7) == 4) pos++;            /* SIB byte follows */
            if (mod == 1) pos += 1;             /* disp8 */
            else if (mod == 2) pos += 4;        /* disp32 */
            if (pos + immlen > used) break;
            {
                u32 k, zero = 1;
                for (k = 0; k < immlen; k++)
                    if (t[pos + k] != 0) { zero = 0; break; }
                if (zero) z[wcls]++;
            }
            i = pos + immlen;
        }
    }
}

Expr  exprs[POOL];

u32 n_exprs;

Stmt  stmts[POOL];

u32 n_stmts;

Block blocks[POOL];

u32 n_blocks;

Field fields[POOL];

u32 n_fields;

FieldInit finits[POOL];

u32 n_finits;

Decl  decls[POOL];

u32 n_decls;

Type  types[POOL];

u32 n_types;

const u8 *t_src;  /* current program source */

u32 soff(const char *pat, u32 rel)
{
    const char *p = strstr((const char *)t_src, pat);
    if (!p) return 0;
    return (u32)(p - (const char *)t_src) + rel;
}

Slice sl(const char *pat, u32 rel, u32 len)
{
    Slice s;
    s.off = soff(pat, rel);
    s.len = len;
    return s;
}

Type *test_codegen_align_ty_prim(int prim)
{
    Type *t = &types[n_types++];
    memset(t, 0, sizeof *t);
    t->kind = TY_PRIM;
    t->prim = (u8)prim;
    return t;
}

Type *ty_array(u64 len, Type *elem)
{
    Type *t = &types[n_types++];
    memset(t, 0, sizeof *t);
    t->kind = TY_ARRAY;
    t->u.arr.len = len;
    t->u.arr.elem = elem;
    return t;
}

Type *ty_named(const char *pat, u32 rel, u32 len)
{
    Type *t = &types[n_types++];
    memset(t, 0, sizeof *t);
    t->kind = TY_NAMED;
    t->u.name = sl(pat, rel, len);
    return t;
}

Expr *ex(int kind)
{
    Expr *e = &exprs[n_exprs++];
    memset(e, 0, sizeof *e);
    e->kind = (u8)kind;
    return e;
}

Expr *e_int(u64 v)
{
    Expr *e = ex(EX_INT_LIT);
    e->u.int_val = v;
    return e;
}
