/* test_codegen_align: test_align_locals. */

#include "suite.h"

void test_align_locals(void)
{
    Codegen cg;
    const Program *p;
    Type *tu64 = NULL, *ti32 = NULL;
    Decl *list[8];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 t;
    /* first-target capture for the both-target body comparison */
    static u8 body0[16384];
    u32 body0_len = 0;

    /* o.i.x = 4: value, base lea rcx,[rsp+64], field step 8, byte store */
    static const u8 seq_oix[17] = {
        0xB8, 0x04, 0x00, 0x00, 0x00,
        0x48, 0x8D, 0x4C, 0x24, 0x40,
        0x48, 0x8D, 0x49, 0x08,
        0x88, 0x41, 0x00
    };
    /* m.b = 6: value, base lea rcx,[rsp+96], byte store — the union
       member sits at offset 0, no field step between base and store */
    static const u8 seq_mb[13] = {
        0xB8, 0x06, 0x00, 0x00, 0x00,
        0x48, 0x8D, 0x4C, 0x24, 0x60,
        0x88, 0x41, 0x00
    };
    /* read o.i.x: lea rax,[rsp+64], field step 8, movzx rax,byte [rax] */
    static const u8 seq_rix[14] = {
        0x48, 0x8D, 0x44, 0x24, 0x40,
        0x48, 0x8D, 0x40, 0x08,
        0x48, 0x0F, 0xB6, 0x40, 0x00
    };
    /* read o.b: lea rax,[rsp+64], field step 9, movzx rax,byte [rax] */
    static const u8 seq_rib[14] = {
        0x48, 0x8D, 0x44, 0x24, 0x40,
        0x48, 0x8D, 0x40, 0x09,
        0x48, 0x0F, 0xB6, 0x40, 0x00
    };
    /* folded size of every let, in statement order (the corpus's eight
       size_of checks, docs/syntax.md §4.6/§4.7/§8.8) */
    static const struct { const char *what; u32 v; } sof[8] = {
        { "size_of(Inner)", 1 },
        { "size_of(Outer)", 16 },
        { "size_of(Arr)", 16 },
        { "size_of(U)", 2 },
        { "size_of(WithU)", 16 },
        { "size_of(Wide)", 8 },
        { "size_of(Plain)", 4 },
        { "size_of([3]Inner)", 3 }
    };
    /* byte-width member stores at [rsp+disp8]: 88 44 24 d */
    static const u8 b_rsp[3] = { 0x88, 0x44, 0x24 };
    /* qword slot stores at [rsp+disp8]: 48 89 44 24 d */
    static const u8 qw_rsp[4] = { 0x48, 0x89, 0x44, 0x24 };

    reset_pool();
    t_src = (const u8 *)ALIGN_SRC;
    tu64 = test_codegen_align_ty_prim(PR_U64);
    ti32 = test_codegen_align_ty_prim(PR_I32);
    build_a6(list);
    {
        Stmt *lst[15];
        FieldInit *xi, *oi, *ui, *wi, *mi, *di, *r0i, *r1i, *ai;
        Expr *inner, *olit, *ulit, *wlit, *mlit, *minner;
        Expr *r0, *r1, *rlit, *arlit;
        Expr *els[2];

        /* the corpus sizes as folded lets: one mov eax,imm32 per let */
        lst[0] = st_let("let s1", 4, 2, tu64, e_size_of(ty_named("Inner", 0, 5)), 0);
        lst[1] = st_let("let s2", 4, 2, tu64, e_size_of(ty_named("Outer", 0, 5)), 0);
        lst[2] = st_let("let s3", 4, 2, tu64, e_size_of(ty_named("Arr", 0, 3)), 0);
        lst[3] = st_let("let s4", 4, 2, tu64, e_size_of(ty_named("U", 0, 1)), 0);
        lst[4] = st_let("let s5", 4, 2, tu64, e_size_of(ty_named("WithU", 0, 5)), 0);
        lst[5] = st_let("let s6", 4, 2, tu64, e_size_of(ty_named("Wide", 0, 4)), 0);
        lst[6] = st_let("let s7", 4, 2, tu64, e_size_of(ty_named("Plain", 0, 5)), 0);
        lst[7] = st_let("let s8", 4, 2, tu64,
                        e_size_of(ty_array(3, ty_named("Inner", 0, 5))), 0);
        /* o: Outer = { a: 1, i: { x: 2 }, b: 3 } at slot 64 */
        xi = &finits[n_finits];
        finit("x: 2", 0, 1, e_int(2));
        inner = e_struct(xi, 1);
        oi = &finits[n_finits];
        finit("a: 1", 0, 1, e_int(1));
        finit("i: {", 0, 1, inner);
        finit("b: 3", 0, 1, e_int(3));
        olit = e_struct(oi, 3);
        lst[8] = st_let("let mut o", 8, 1, ty_named("o: Outer", 3, 5), olit, 1);
        /* w: WithU = { a: 1, u: { q: 513 } } at slot 80 (u at +8) */
        ui = &finits[n_finits];
        finit("q: 513", 0, 1, e_int(513));
        ulit = e_struct(ui, 1);
        wi = &finits[n_finits];
        finit("a: 1", 0, 1, e_int(1));
        finit("u: {", 0, 1, ulit);
        wlit = e_struct(wi, 2);
        lst[9] = st_let("let mut w", 8, 1, ty_named("w: WithU", 3, 5), wlit, 1);
        /* m: Wide = { i: { x: 5 } } at slot 96 (member at offset 0) */
        mi = &finits[n_finits];
        finit("x: 5", 0, 1, e_int(5));
        minner = e_struct(mi, 1);
        di = &finits[n_finits];
        finit("i: {", 0, 1, minner);
        mlit = e_struct(di, 1);
        lst[10] = st_let("let mut m", 8, 1, ty_named("m: Wide", 3, 4), mlit, 1);
        /* ar: Arr = { a: 7, r: [{ x: 8 }, { x: 9 }] } at slot 104
           (r at +8, elements at stride 1) */
        r0i = &finits[n_finits];
        finit("x: 8", 0, 1, e_int(8));
        r0 = e_struct(r0i, 1);
        r1i = &finits[n_finits];
        finit("x: 9", 0, 1, e_int(9));
        r1 = e_struct(r1i, 1);
        els[0] = r0;
        els[1] = r1;
        rlit = e_array(els, 2);
        ai = &finits[n_finits];
        finit("a: 7", 0, 1, e_int(7));
        finit("r: [{", 0, 1, rlit);
        arlit = e_struct(ai, 2);
        lst[11] = st_let("let mut ar", 8, 2, ty_named("ar: Arr", 4, 3), arlit, 1);
        /* address-difference writes (the corpus's &field - &base checks,
           emitted as the constant the field-step lea adds) */
        lst[12] = st_assign(e_field(e_field(e_ident("o", 0, 1),
                                            "i: Inner", 0, 1),
                                    "x: u8", 0, 1),
                            e_int(4));
        lst[13] = st_assign(e_field(e_ident("m", 0, 1), "b: u8", 0, 1),
                            e_int(6));
        /* the corpus's value reads: o.i.x and o.b */
        lst[14] = st_ret(e_bin(B_ADD,
                               e_cast(ti32,
                                      e_field(e_field(e_ident("o", 0, 1),
                                                      "i: Inner", 0, 1),
                                              "x: u8", 0, 1)),
                               e_cast(ti32,
                                      e_field(e_ident("o", 0, 1),
                                              "b: u8", 0, 1))));
        list[7] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 15));
    }
    p = prog(list, 8);

    for (t = 0; t < 2; t++) {
        char tag[16];
        u32 tused, z[4], k, pos;

        sprintf(tag, "align %s", t ? "linux" : "uefi");
        codegen_init(&cg, p, t ? &target_linux : &target_uefi, t_src);
        if (codegen_run(&cg) != 0) {
            ck(0, "align: codegen succeeds");
            fprintf(stderr, "  %s err: %s\n", tag,
                    cg.err_msg ? cg.err_msg : "?");
            return;
        }
        ck(cg.labels[0].defined == 1 && cg.labels[0].sec == SEC_TEXT &&
           cg.labels[0].off == 0, "align: _Start at text offset 0");
        ck(cg.labels[1].defined == 1 && cg.labels[1].sec == SEC_TEXT,
           "align: main defined in .text");
        ck(cg.nlabels == 2, "align: 2 labels (start, main)");
        ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR &&
           cg.fixups[0].label == 1, "align: only the stub call fixup");
        ck(cg.sec[SEC_RODATA].used == 0 && cg.sec[SEC_DATA].used == 0,
           "align: no globals, empty .rodata/.data");

        text = cg.sec[SEC_TEXT].base;
        tused = (u32)cg.sec[SEC_TEXT].used;

        /* folded sizes in statement order: a wrong layout rule for any
           shape breaks the sequence (the corpus checks 1-8) */
        pos = 0;
        for (k = 0; k < 8; k++) {
            u8 pat[5];
            char name[96];
            int o;
            pat[0] = 0xB8;
            pat[1] = (u8)sof[k].v;
            pat[2] = 0;
            pat[3] = 0;
            pat[4] = 0;
            o = find_bytes(text + pos, tused - pos, pat, 5);
            sprintf(name, "align: %s = %u, folded and in order",
                    sof[k].what, sof[k].v);
            ck(o >= 0, name);
            if (o < 0) break;
            pos += (u32)o + 5;
        }

        /* o's literal member stores at slot 64 + the field offsets: the
           store displacement IS the field offset (a6: a@0, i@8, b@9) */
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x40", 4) >= 0,
           "align: o.a store at rsp+64 (slot base, offset 0)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x48", 4) >= 0,
           "align: o.i.x store at rsp+72 = slot+8 (composite field at 8)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x49", 4) >= 0,
           "align: o.b store at rsp+73 = slot+9");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x41", 4) < 0 &&
           find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x42", 4) < 0,
           "align: no stores at the natural-alignment offsets 1/2");

        /* w's union field u at slot 80 + 8: the size-2 union is zeroed
           there with one 2-byte immediate store and the member value is
           stored at the same address (member offset 0) */
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x50", 4) >= 0,
           "align: w.a store at rsp+80 (slot base, offset 0)");
        ck(find_bytes(text, tused,
                      (const u8 *)"\x66\xC7\x44\x24\x58\x00\x00", 7) >= 0,
           "align: w.u zeroed at rsp+88 = slot+8 (union field at 8)");
        ck(find_bytes(text, tused, (const u8 *)"\x66\x89\x44\x24\x58", 5) >= 0,
           "align: w.u.q store at rsp+88 (member offset 0)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x51", 4) < 0,
           "align: no WithU field store at offset 1");
        ck(find_bytes(text, tused,
                      (const u8 *)"\xB8\x01\x02\x00\x00", 5) >= 0,
           "align: w.u.q value 513 reaches RAX");

        /* m: union Wide at slot 96 — zeroed with one 8-byte store, the
           composite member written in place at offset 0 */
        ck(find_bytes(text, tused,
                      (const u8 *)"\x48\xC7\x44\x24\x60\x00\x00\x00\x00",
                      9) >= 0,
           "align: m zeroed at rsp+96 with one 8-byte store (Wide size 8)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x60", 4) >= 0,
           "align: m.i.x store at rsp+96 (member offset 0)");

        /* ar: r at slot 104 + 8, elements at stride 1 (the composite's
           own size): 112 and 113 */
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x68", 4) >= 0,
           "align: ar.a store at rsp+104 (slot base, offset 0)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x70", 4) >= 0,
           "align: ar.r[0].x store at rsp+112 = slot+8 (array field at 8)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x71", 4) >= 0,
           "align: ar.r[1].x store at rsp+113 (element stride 1)");

        /* aggregate store shapes: 8 byte-width member stores (o 3, w 1,
           m 1, ar 3); qword [rsp+d8] stores: the 8 fold-let slots plus
           the one disp8 temp store of the return sum's result slot
           (TMP_OFF(0) = 120), every other temp store sits at 128+ and
           takes the disp32 form excluded by this pattern */
        ck(count_op(text, tused, b_rsp, 3, NULL, 0) == 8,
           "align: 8 byte member stores at [rsp+d8]");
        ck(count_op(text, tused, qw_rsp, 4, NULL, 0) == 9,
           "align: 9 qword disp8 stores (8 fold slots + 1 temp at 120)");

        /* the emitted address differences: value, base, constant step */
        ck(find_bytes(text, tused, seq_oix, 17) >= 0,
           "align: o.i.x = 4 = value, base lea, field step 8, byte store");
        ck(find_bytes(text, tused, seq_mb, 13) >= 0,
           "align: m.b = 6 = value, base lea, store (member offset 0)");
        ck(find_bytes(text, tused, seq_rix, 14) >= 0,
           "align: o.i.x read = base lea, field step 8, movzx");
        ck(find_bytes(text, tused, seq_rib, 14) >= 0,
           "align: o.b read = base lea, field step 9, movzx");
        ck(find_bytes(text, tused, (const u8 *)"\x48\x8D\x49\x01", 4) < 0,
           "align: no field step of 1 on the store path");

        /* union zeroing shapes: Wide once at 8 bytes, U once at 2 */
        scan_zero_stores(text, tused, z);
        ck(z[0] == 1 && z[1] == 0 && z[2] == 1 && z[3] == 0,
           "align: union zeroing = one 8-byte and one 2-byte store");

        if (t == 0) {
            ck(pe_write(&cg, &img, &imgsize, &msg) == 0,
               "align: pe_write succeeds");
            if (msg) ck(0, msg);
            check_fixups(&cg, img, "align");
            body0_len = tused - cg.labels[1].off;
            memcpy(body0, text + cg.labels[1].off, body0_len);
        } else {
            ck(tused - cg.labels[1].off == body0_len &&
               memcmp(text + cg.labels[1].off, body0, body0_len) == 0,
               "align: main body byte-identical on both targets");
        }
    }
}
