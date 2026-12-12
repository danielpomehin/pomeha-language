/* test_codegen_comp: test_nest. */

#include "suite.h"

void test_nest(void)
{
    Codegen cg;
    const Program *p;
    Type *tu32 = NULL, *ti32 = NULL, *tin = NULL;
    Decl *list[5];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 i;

    reset_pool();
    t_src = (const u8 *)NEST_SRC;
    tu32 = test_codegen_comp_ty_prim(PR_U32);
    ti32 = test_codegen_comp_ty_prim(PR_I32);
    tin = ty_named("In", 0, 2);            /* the In type of Out's field i */

    /* struct In { a: u32, b: u32 }: a@0, b@4, size 8 */
    {
        Field *inf = &fields[n_fields];
        fld("a: u32", 0, 1, tu32);
        fld("b: u32", 0, 1, tu32);
        list[0] = d_struct("struct In", 7, 2, inf, 2);
    }
    /* struct Out { i: In, c: u32, d: u32 }: i@0 (8 bytes), c@8, d@12, size 16 */
    {
        Field *ouf = &fields[n_fields];
        fld("i: In", 0, 1, tin);
        fld("c: u32", 0, 1, tu32);
        fld("d: u32", 0, 1, tu32);
        list[1] = d_struct("struct Out", 7, 3, ouf, 3);
    }
    /* fn main: nested literal { i: { a: 1, b: 2 }, c: 3, d: 4 } into the
       frame slot, nested field store o.i.b = 5, nested field reads in the
       return sum */
    {
        FieldInit *ii, *oi;
        Expr *inner, *lit;
        Stmt *l1, *s1, *r;
        Expr *ra, *rb, *rc;
        Stmt *lst[3];
        ii = &finits[n_finits];
        finit("a: 1", 0, 1, e_int(1));
        finit("b: 2", 0, 1, e_int(2));
        inner = e_struct(ii, 2);
        oi = &finits[n_finits];
        finit("i: {", 0, 1, inner);
        finit("c: 3", 0, 1, e_int(3));
        finit("d: 4", 0, 1, e_int(4));
        lit = e_struct(oi, 3);
        l1 = st_let("let mut o", 8, 1, ty_named("o: Out", 3, 3), lit, 1);
        s1 = st_assign(e_field(e_field(e_ident("o.i", 0, 1), "i: In", 0, 1),
                               "i.b", 2, 1),
                       e_int(5));
        ra = e_field(e_field(e_ident("o.i", 0, 1), "i: In", 0, 1), "i.a", 2, 1);
        rb = e_field(e_field(e_ident("o.i", 0, 1), "i: In", 0, 1), "i.b", 2, 1);
        rc = e_field(e_ident("o.c", 0, 1), "c: u32", 0, 1);
        r = st_ret(e_bin(B_ADD, e_bin(B_ADD, ra, rb), rc));
        lst[0] = l1; lst[1] = s1; lst[2] = r;
        list[2] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 3));
    }
    /* immutable G1 into .rodata, mutable G2 into .data */
    {
        FieldInit *ii, *oi;
        Expr *inner, *lit;
        ii = &finits[n_finits];
        finit("a: 7", 0, 1, e_int(7));
        finit("b: 8", 0, 1, e_int(8));
        inner = e_struct(ii, 2);
        oi = &finits[n_finits];
        finit("i: {", 0, 1, inner);
        finit("c: 9", 0, 1, e_int(9));
        finit("d: 10", 0, 1, e_int(10));
        lit = e_struct(oi, 3);
        list[3] = d_let("G1", 0, 2, ty_named("G1: Out", 4, 3), lit, 0);
    }
    {
        FieldInit *ii, *oi;
        Expr *inner, *lit;
        ii = &finits[n_finits];
        finit("a: 11", 0, 1, e_int(11));
        finit("b: 12", 0, 1, e_int(12));
        inner = e_struct(ii, 2);
        oi = &finits[n_finits];
        finit("i: {", 0, 1, inner);
        finit("c: 13", 0, 1, e_int(13));
        finit("d: 14", 0, 1, e_int(14));
        lit = e_struct(oi, 3);
        list[4] = d_let("G2", 0, 2, ty_named("G2: Out", 4, 3), lit, 1);
    }
    p = prog(list, 5);

    codegen_init(&cg, p, &target_uefi, t_src);
    if (codegen_run(&cg) != 0) { ck(0, "nest: codegen succeeds");
        fprintf(stderr, "  nest err: %s\n", cg.err_msg ? cg.err_msg : "?"); return; }
    ck(cg.nlabels == 4, "nest: 4 labels (start, main, 2 globals)");
    ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR,
       "nest: only the stub call fixup");

    /* folded global images: i@0 (a@0, b@4), c@8, d@12 — 16 bytes per
       global, no interior or inter-global padding at this size */
    ck(cg.sec[SEC_RODATA].used == 16, "nest: .rodata holds G1, 16 bytes");
    ck(cg.sec[SEC_RODATA].base[0] == 7 && cg.sec[SEC_RODATA].base[4] == 8 &&
       cg.sec[SEC_RODATA].base[8] == 9 && cg.sec[SEC_RODATA].base[12] == 10,
       "nest: G1 nested literal folded at field offsets");
    ck(cg.sec[SEC_DATA].used == 16, "nest: .data holds G2, 16 bytes");
    ck(cg.sec[SEC_DATA].base[0] == 11 && cg.sec[SEC_DATA].base[4] == 12 &&
       cg.sec[SEC_DATA].base[8] == 13 && cg.sec[SEC_DATA].base[12] == 14,
       "nest: G2 nested literal folded at field offsets");

    /* field addressing: each literal value reaches RAX (mov eax,imm32),
       u32 field stores walk the running base with lea rcx,[rcx+4] per
       nonzero step and store mov [rcx],eax; nested reads lea rax,[rax+d]
       per step and load mov eax,[rax] */
    text = cg.sec[SEC_TEXT].base;
    {
        int found_v1 = 0, found_v2 = 0, found_v3 = 0, found_v4 = 0, found_v5 = 0;
        int found_ls4 = 0, found_st = 0, found_lr4 = 0, found_lr8 = 0, found_ld = 0;
        for (i = 14; i + 5 < cg.sec[SEC_TEXT].used; i++) {
            if (text[i] == 0xB8 && text[i + 1] == 1 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_v1 = 1;                       /* mov eax,1 (i.a) */
            if (text[i] == 0xB8 && text[i + 1] == 2 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_v2 = 1;                       /* mov eax,2 (i.b) */
            if (text[i] == 0xB8 && text[i + 1] == 3 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_v3 = 1;                       /* mov eax,3 (c) */
            if (text[i] == 0xB8 && text[i + 1] == 4 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_v4 = 1;                       /* mov eax,4 (d) */
            if (text[i] == 0xB8 && text[i + 1] == 5 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_v5 = 1;                       /* mov eax,5 (o.i.b) */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x49 &&
                text[i + 3] == 0x04)
                found_ls4 = 1;                      /* lea rcx,[rcx+4] */
            if (text[i] == 0x89 && text[i + 1] == 0x41 && text[i + 2] == 0x00)
                found_st = 1;                       /* mov [rcx],eax */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x40 &&
                text[i + 3] == 0x04)
                found_lr4 = 1;                      /* lea rax,[rax+4] (o.i.b) */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x40 &&
                text[i + 3] == 0x08)
                found_lr8 = 1;                      /* lea rax,[rax+8] (o.c) */
            if (text[i] == 0x8B && text[i + 1] == 0x40 && text[i + 2] == 0x00)
                found_ld = 1;                       /* mov eax,[rax] */
        }
        ck(found_v1 && found_v2 && found_v3 && found_v4,
           "nest: literal values 1-4 reach RAX");
        ck(found_v5, "nest: o.i.b store value 5 reaches RAX");
        ck(found_ls4, "nest: field store steps = lea rcx,[rcx+4]");
        ck(found_st, "nest: u32 field stores = mov [rcx],eax");
        ck(found_lr4 && found_lr8, "nest: nested read addressing = lea rax,[rax+4/8]");
        ck(found_ld, "nest: nested field loads = mov eax,[rax]");
    }

    ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "nest: pe_write succeeds");
    if (msg) ck(0, msg);
    check_fixups(&cg, img, "nest");
    {
        u32 ro_off = 0x200, data_off;
        SecId s;
        for (s = SEC_TEXT; s < SEC_RODATA; s++)
            ro_off += (((u32)cg.sec[s].used + 0x1FFu) & ~0x1FFu);
        ck(img[ro_off] == 7 && img[ro_off + 4] == 8 && img[ro_off + 8] == 9 &&
           img[ro_off + 12] == 10, "nest: G1 bytes in the serialized .rdata");
        data_off = ro_off + (((u32)cg.sec[SEC_RODATA].used + 0x1FFu) & ~0x1FFu);
        ck(img[data_off] == 11 && img[data_off + 4] == 12 &&
           img[data_off + 8] == 13 && img[data_off + 12] == 14,
           "nest: G2 bytes in the serialized .data");
    }
}
