/* test_codegen_align: test_align_deep. */

#include "suite.h"

void test_align_deep(void)
{
    Codegen cg;
    const Program *p;
    Type *tu64 = NULL, *ti32 = NULL, *tinner = NULL, *tdeep = NULL;
    Decl *list[3];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 t;
    static u8 body0[16384];
    u32 body0_len = 0;

    /* d.t.x = 7: value, lea rcx,[rsp+0], field step 128 as disp32, store */
    static const u8 seq_dtx[20] = {
        0xB8, 0x07, 0x00, 0x00, 0x00,
        0x48, 0x8D, 0x4C, 0x24, 0x00,
        0x48, 0x8D, 0x89, 0x80, 0x00, 0x00, 0x00,
        0x88, 0x41, 0x00
    };
    /* read d.t.x: lea rax,[rsp+0], field step 128 as disp32, movzx */
    static const u8 seq_rdx[17] = {
        0x48, 0x8D, 0x44, 0x24, 0x00,
        0x48, 0x8D, 0x80, 0x80, 0x00, 0x00, 0x00,
        0x48, 0x0F, 0xB6, 0x40, 0x00
    };
    static const u8 b_rsp[3] = { 0x88, 0x44, 0x24 };
    static const u8 qw_rsp[4] = { 0x48, 0x89, 0x44, 0x24 };

    reset_pool();
    t_src = (const u8 *)DEEP_SRC;
    tu64 = test_codegen_align_ty_prim(PR_U64);
    ti32 = test_codegen_align_ty_prim(PR_I32);
    tinner = ty_named("Inner", 0, 5);
    tdeep = ty_named("Deep", 0, 4);
    {
        Stmt *lst[4];
        Field *inf, *df;
        FieldInit *di, *ti;
        Expr *inner, *dlit;
        char pat[16];
        u32 k;

        /* struct Inner { x: u8 }: the member type's own row (every decl
           of the source must be present in the hand-built AST) */
        inf = &fields[n_fields];
        fld("x: u8", 0, 1, test_codegen_align_ty_prim(PR_U8));
        list[0] = d_struct("struct Inner", 7, 5, inf, 1);
        df = &fields[n_fields];
        for (k = 0; k < 15; k++) {
            sprintf(pat, "f%d: u64", k);
            fld(pat, 0, k < 10 ? 2 : 3, tu64);
        }
        /* the narrow g before the composite member makes the natural
           offset 121 differ from the rule's 128 */
        fld("g: u8", 0, 1, test_codegen_align_ty_prim(PR_U8));
        fld("t: Inner", 0, 1, tinner);
        list[1] = d_struct("struct Deep", 7, 4, df, 17);
        /* d: Deep = { f0..f14, g: 15, t: { x: 9 } } at slot 0 */
        ti = &finits[n_finits];
        finit("x: 9", 0, 1, e_int(9));
        inner = e_struct(ti, 1);
        di = &finits[n_finits];
        for (k = 0; k < 15; k++) {
            Expr *ev = e_int(k);
            sprintf(pat, "f%d: %d", k, k);
            finit(pat, 0, k < 10 ? 2 : 3, ev);
        }
        finit("g: 15", 0, 1, e_int(15));
        finit("t: { x", 0, 1, inner);
        dlit = e_struct(di, 17);
        lst[0] = st_let("let mut d", 8, 1, ty_named("d: Deep", 3, 4), dlit, 1);
        lst[1] = st_let("let s", 4, 1, tu64, e_size_of(tdeep), 0);
        lst[2] = st_assign(e_field(e_field(e_ident("d", 0, 1),
                                           "t: Inner", 0, 1),
                                   "x: u8", 0, 1),
                           e_int(7));
        lst[3] = st_ret(e_cast(ti32,
                               e_field(e_field(e_ident("d", 0, 1),
                                               "t: Inner", 0, 1),
                                       "x: u8", 0, 1)));
        list[2] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 4));
    }
    p = prog(list, 3);

    for (t = 0; t < 2; t++) {
        char tag[16];
        u32 tused;

        sprintf(tag, "deep %s", t ? "linux" : "uefi");
        codegen_init(&cg, p, t ? &target_linux : &target_uefi, t_src);
        if (codegen_run(&cg) != 0) {
            ck(0, "deep: codegen succeeds");
            fprintf(stderr, "  %s err: %s\n", tag,
                    cg.err_msg ? cg.err_msg : "?");
            return;
        }
        ck(cg.nlabels == 2, "deep: 2 labels (start, main)");
        ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR &&
           cg.fixups[0].label == 1, "deep: only the stub call fixup");
        ck(cg.sec[SEC_RODATA].used == 0 && cg.sec[SEC_DATA].used == 0,
           "deep: no globals, empty .rodata/.data");

        text = cg.sec[SEC_TEXT].base;
        tused = (u32)cg.sec[SEC_TEXT].used;

        /* size_of(Deep) = 136: 15 u64 fields to 120, the u8 g at 120,
           the composite member t at 128 (aligned to 8 past 121), size
           rounded to 136 */
        ck(find_bytes(text, tused, (const u8 *)"\xB8\x88\x00\x00\x00", 5) >= 0,
           "deep: size_of(Deep) folds to 136");

        /* the 15 qword field stores walk 0..112 at stride 8 */
        ck(count_op(text, tused, qw_rsp, 4, NULL, 0) == 15,
           "deep: 15 qword field stores at [rsp+d8]");

        /* the composite member t lands at exactly 128: its byte store is
           the disp32 SIB form; the natural-alignment offset 121 (and the
           disp8 forms it would produce) must not appear; the one legal
           disp8 byte store is the u8 field g at 120 */
        ck(find_bytes(text, tused,
                      (const u8 *)"\x88\x84\x24\x80\x00\x00\x00", 7) >= 0,
           "deep: t.x literal store at rsp+128 (disp32 form)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x78", 4) >= 0,
           "deep: g store at rsp+120 (u8 field, natural alignment)");
        ck(count_op(text, tused, b_rsp, 3, NULL, 0) == 1,
           "deep: exactly one disp8 byte store (g at 120)");
        ck(find_bytes(text, tused, (const u8 *)"\x88\x44\x24\x79", 4) < 0,
           "deep: no store at the natural-alignment offset 121");

        /* the s let at slot 136 pins the Deep slot span: 136 bytes */
        ck(find_bytes(text, tused,
                      (const u8 *)"\x48\x89\x84\x24\x88\x00\x00\x00", 8) >= 0,
           "deep: s slot store at rsp+136 (Deep spans 136 bytes)");

        /* the emitted address difference to d.t.x is the constant 128 in
           both directions (a6 style, past disp8 range) */
        ck(find_bytes(text, tused, seq_dtx, 20) >= 0,
           "deep: d.t.x = 7 = value, base lea, field step 128, store");
        ck(find_bytes(text, tused, seq_rdx, 17) >= 0,
           "deep: d.t.x read = base lea, field step 128, movzx");
        ck(find_bytes(text, tused, (const u8 *)"\x48\x8D\x49\x79", 4) < 0 &&
           find_bytes(text, tused, (const u8 *)"\x48\x8D\x40\x79", 4) < 0,
           "deep: no field step of 121 on either path");

        if (t == 0) {
            ck(pe_write(&cg, &img, &imgsize, &msg) == 0,
               "deep: pe_write succeeds");
            if (msg) ck(0, msg);
            check_fixups(&cg, img, "deep");
            body0_len = tused - cg.labels[1].off;
            memcpy(body0, text + cg.labels[1].off, body0_len);
        } else {
            ck(tused - cg.labels[1].off == body0_len &&
               memcmp(text + cg.labels[1].off, body0, body0_len) == 0,
               "deep: main body byte-identical on both targets");
        }
    }
}
