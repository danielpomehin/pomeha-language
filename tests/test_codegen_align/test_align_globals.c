/* test_codegen_align: test_align_globals. */

#include "suite.h"

void test_align_globals(void)
{
    Codegen cg;
    const Program *p;
    Type *ti32 = NULL;
    Decl *list[15];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    u32 t;
    static u8 ro0[4096], da0[4096], tx0[16384];
    u32 ro0_len = 0, da0_len = 0, tx0_off = 0, tx0_len = 0;

    reset_pool();
    t_src = (const u8 *)GIMG_SRC;
    ti32 = test_codegen_align_ty_prim(PR_I32);
    build_a6(list);
    list[7] = d_fn("fn main", 3, 4, ti32, NULL, 0, NULL);
    {
        Stmt *r0 = st_ret(e_int(0));
        list[7]->u.fn.body = blk(&r0, 1);
    }
    /* globals in source order: labels 2..8; immutable into .rodata,
       mutable into .data */
    {
        FieldInit *oi, *ii;
        Expr *inner, *lit;
        ii = &finits[n_finits];
        finit("x: 2", 0, 1, e_int(2));
        inner = e_struct(ii, 1);
        oi = &finits[n_finits];
        finit("a: 1", 0, 1, e_int(1));
        finit("i: {", 0, 1, inner);
        finit("b: 3", 0, 1, e_int(3));
        lit = e_struct(oi, 3);
        list[8] = d_let("O: Outer", 0, 1, ty_named("O: Outer", 3, 5), lit, 0);
    }
    {
        FieldInit *ai, *e0i, *e1i;
        Expr *e0, *e1, *els[2], *rlit, *lit;
        e0i = &finits[n_finits];
        finit("x: 5", 0, 1, e_int(5));
        e0 = e_struct(e0i, 1);
        e1i = &finits[n_finits];
        finit("x: 6", 0, 1, e_int(6));
        e1 = e_struct(e1i, 1);
        els[0] = e0;
        els[1] = e1;
        rlit = e_array(els, 2);
        ai = &finits[n_finits];
        finit("a: 4", 0, 1, e_int(4));
        finit("r: [{", 0, 1, rlit);
        lit = e_struct(ai, 2);
        list[9] = d_let("A2: Arr", 0, 2, ty_named("A2: Arr", 4, 3), lit, 0);
    }
    {
        FieldInit *ui, *wi;
        Expr *ulit, *lit;
        ui = &finits[n_finits];
        finit("q: 513", 0, 1, e_int(513));
        ulit = e_struct(ui, 1);
        wi = &finits[n_finits];
        finit("a: 7", 0, 1, e_int(7));
        finit("u: {", 0, 1, ulit);
        lit = e_struct(wi, 2);
        list[10] = d_let("WU: WithU", 0, 2, ty_named("WU: WithU", 4, 5), lit, 0);
    }
    {
        FieldInit *mi, *di;
        Expr *minner, *lit;
        mi = &finits[n_finits];
        finit("x: 21", 0, 1, e_int(21));
        minner = e_struct(mi, 1);
        di = &finits[n_finits];
        finit("i: {", 0, 1, minner);
        lit = e_struct(di, 1);
        list[11] = d_let("W8: Wide", 0, 2, ty_named("W8: Wide", 4, 4), lit, 0);
    }
    {
        FieldInit *pi;
        Expr *lit;
        pi = &finits[n_finits];
        finit("a: 8", 0, 1, e_int(8));
        finit("b: 9", 0, 1, e_int(9));
        lit = e_struct(pi, 2);
        list[12] = d_let("PL: Plain", 0, 2, ty_named("PL: Plain", 4, 5), lit, 0);
    }
    {
        FieldInit *oi, *ii;
        Expr *inner, *lit;
        ii = &finits[n_finits];
        finit("x: 12", 0, 1, e_int(12));
        inner = e_struct(ii, 1);
        oi = &finits[n_finits];
        finit("a: 11", 0, 1, e_int(11));
        finit("i: {", 0, 1, inner);
        finit("b: 13", 0, 1, e_int(13));
        lit = e_struct(oi, 3);
        list[13] = d_let("G: Outer", 0, 1, ty_named("G: Outer", 3, 5), lit, 1);
    }
    {
        FieldInit *ui, *wi;
        Expr *ulit, *lit;
        ui = &finits[n_finits];
        finit("q: 300", 0, 1, e_int(300));
        ulit = e_struct(ui, 1);
        wi = &finits[n_finits];
        finit("a: 14", 0, 1, e_int(14));
        finit("u: {", 0, 1, ulit);
        lit = e_struct(wi, 2);
        list[14] = d_let("GU: WithU", 0, 2, ty_named("GU: WithU", 4, 5), lit, 1);
    }
    p = prog(list, 15);

    for (t = 0; t < 2; t++) {
        char tag[16];
        const u8 *ro, *da;

        sprintf(tag, "gimg %s", t ? "linux" : "uefi");
        codegen_init(&cg, p, t ? &target_linux : &target_uefi, t_src);
        if (codegen_run(&cg) != 0) {
            ck(0, "gimg: codegen succeeds");
            fprintf(stderr, "  %s err: %s\n", tag,
                    cg.err_msg ? cg.err_msg : "?");
            return;
        }
        ck(cg.nlabels == 9,
           "gimg: 9 labels (_Start, main, 7 globals)");
        ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR &&
           cg.fixups[0].label == 1, "gimg: only the stub call fixup");
        ck(cg.sec[SEC_RODATA].used == 60,
           "gimg: .rodata holds O, A2, WU, W8, PL (60 bytes)");
        ck(cg.sec[SEC_DATA].used == 32,
           "gimg: .data holds G, GU (32 bytes)");

        /* each global starts at its alignment in section order, so the
           label offsets pin every composite size: 16/16/16/8/4 */
        ck(cg.labels[2].sec == SEC_RODATA && cg.labels[2].off == 0,
           "gimg: O at .rodata 0");
        ck(cg.labels[3].sec == SEC_RODATA && cg.labels[3].off == 16,
           "gimg: A2 at .rodata 16 (Outer size 16)");
        ck(cg.labels[4].sec == SEC_RODATA && cg.labels[4].off == 32,
           "gimg: WU at .rodata 32 (Arr size 16)");
        ck(cg.labels[5].sec == SEC_RODATA && cg.labels[5].off == 48,
           "gimg: W8 at .rodata 48 (WithU size 16)");
        ck(cg.labels[6].sec == SEC_RODATA && cg.labels[6].off == 56,
           "gimg: PL at .rodata 56 (Wide size 8)");
        ck(cg.labels[7].sec == SEC_DATA && cg.labels[7].off == 0,
           "gimg: G at .data 0");
        ck(cg.labels[8].sec == SEC_DATA && cg.labels[8].off == 16,
           "gimg: GU at .data 16 (Outer size 16)");

        ro = cg.sec[SEC_RODATA].base;
        da = cg.sec[SEC_DATA].base;
        ck(ro[0] == 1 && ro[8] == 2 && ro[9] == 3 && ro[15] == 0,
           "gimg: O = a@0, i@8, b@9, padding bytes present to 16");
        ck(ro[16] == 4 && ro[24] == 5 && ro[25] == 6 && ro[31] == 0,
           "gimg: A2 = a@0, r@8 with element stride 1, padding to 16");
        ck(ro[32] == 7 && ro[40] == 1 && ro[41] == 2 && ro[47] == 0,
           "gimg: WU = a@0, u@8 (q bytes 01 02), padding to 16");
        ck(ro[48] == 21 && ro[49] == 0 && ro[55] == 0,
           "gimg: W8 = member bytes at offset 0, union size 8 padding");
        ck(ro[56] == 8 && ro[57] == 0 && ro[58] == 9 && ro[59] == 0,
           "gimg: PL = a@0, b@2 natural alignment, size 4");
        ck(da[0] == 11 && da[8] == 12 && da[9] == 13 && da[15] == 0,
           "gimg: G = a@0, i@8, b@9 in .data");
        ck(da[16] == 14 && da[24] == 0x2C && da[25] == 1 && da[31] == 0,
           "gimg: GU = a@0, u@8, q = 300 little-endian, padding to 16");

        if (t == 0) {
            u32 ro_off = 0x200, data_off;
            SecId s;
            ck(pe_write(&cg, &img, &imgsize, &msg) == 0,
               "gimg: pe_write succeeds");
            if (msg) ck(0, msg);
            check_fixups(&cg, img, "gimg");
            for (s = SEC_TEXT; s < SEC_RODATA; s++)
                ro_off += (((u32)cg.sec[s].used + 0x1FFu) & ~0x1FFu);
            ck(img[ro_off] == 1 && img[ro_off + 8] == 2 &&
               img[ro_off + 9] == 3, "gimg: O bytes in the serialized .rdata");
            ck(img[ro_off + 48] == 21 && img[ro_off + 56] == 8 &&
               img[ro_off + 58] == 9,
               "gimg: W8 and PL bytes in the serialized .rdata");
            data_off = ro_off +
                       (((u32)cg.sec[SEC_RODATA].used + 0x1FFu) & ~0x1FFu);
            ck(img[data_off] == 11 && img[data_off + 8] == 12 &&
               img[data_off + 9] == 13,
               "gimg: G bytes in the serialized .data");
            ck(img[data_off + 24] == 0x2C && img[data_off + 25] == 1,
               "gimg: GU bytes in the serialized .data");
            ro0_len = (u32)cg.sec[SEC_RODATA].used;
            da0_len = (u32)cg.sec[SEC_DATA].used;
            tx0_off = cg.labels[1].off;
            tx0_len = (u32)cg.sec[SEC_TEXT].used - tx0_off;
            memcpy(ro0, ro, ro0_len);
            memcpy(da0, da, da0_len);
            memcpy(tx0, cg.sec[SEC_TEXT].base + tx0_off, tx0_len);
        } else {
            ck((u32)cg.sec[SEC_RODATA].used == ro0_len &&
               memcmp(cg.sec[SEC_RODATA].base, ro0, ro0_len) == 0 &&
               (u32)cg.sec[SEC_DATA].used == da0_len &&
               memcmp(cg.sec[SEC_DATA].base, da0, da0_len) == 0 &&
               (u32)cg.sec[SEC_TEXT].used - cg.labels[1].off == tx0_len &&
               memcmp(cg.sec[SEC_TEXT].base + cg.labels[1].off, tx0,
                      tx0_len) == 0,
               "gimg: sections and main body byte-identical on both targets");
        }
    }
}
