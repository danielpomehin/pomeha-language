/* test_codegen_union: test_union_mix. */

#include "suite.h"

void test_union_mix(void)
{
    Codegen cg;
    const Program *p;
    Type *tu8 = NULL, *tu16 = NULL, *tu32 = NULL, *tu64 = NULL, *ti32 = NULL;
    Type *tv = NULL, *tvs = NULL;
    Decl *list[8];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 t;

    static const u8 ex4866[2] = { 0x48, 0x66 };
    static const u8 st32a[3] = { 0x89, 0x41, 0x00 };
    static const u8 st32b[2] = { 0x89, 0x01 };
    static const u8 st32c[3] = { 0x89, 0x44, 0x24 };
    static const u8 st16a[4] = { 0x66, 0x89, 0x41, 0x00 };
    static const u8 st16b[3] = { 0x66, 0x89, 0x01 };
    static const u8 st16c[4] = { 0x66, 0x89, 0x44, 0x24 };
    static const u8 ld32a[3] = { 0x8B, 0x40, 0x00 };
    static const u8 ld32b[2] = { 0x8B, 0x00 };
    static const u8 ld16a[5] = { 0x48, 0x0F, 0xB7, 0x40, 0x00 };
    static const u8 ld16b[4] = { 0x48, 0x0F, 0xB7, 0x00 };
    /* the one legitimate store-path step: struct field y at offset 4
       inside the member, and the [2]V element stride 4 */
    static const u8 lers4[4] = { 0x48, 0x8D, 0x49, 0x04 };
    static const u8 lerr_d8[3] = { 0x48, 0x8D, 0x40 };
    static const u8 lerr_d32[3] = { 0x48, 0x8D, 0x80 };
    static const u8 lers_d32[3] = { 0x48, 0x8D, 0x88 };
    static const u8 add32[2] = { 0x01, 0xC8 };

    reset_pool();
    t_src = (const u8 *)UNION_MIX_SRC;
    tu8 = test_codegen_union_ty_prim(PR_U8);
    tu16 = test_codegen_union_ty_prim(PR_U16);
    tu32 = test_codegen_union_ty_prim(PR_U32);
    tu64 = test_codegen_union_ty_prim(PR_U64);
    ti32 = test_codegen_union_ty_prim(PR_I32);

    {
        Field *sf = &fields[n_fields];
        fld("x: u32", 0, 1, tu32);
        fld("y: u32", 0, 1, tu32);
        list[0] = d_struct("struct S", 7, 1, sf, 2);
    }
    {
        Field *bf = &fields[n_fields];
        fld("w: u64", 0, 1, tu64);
        fld("s: S", 0, 1, ty_named("s: S", 3, 1));
        list[1] = d_union("union Big", 6, 3, bf, 2);
    }
    {
        Field *vf = &fields[n_fields];
        fld("a: [3]u8", 0, 1, ty_array(3, tu8));
        fld("b: u16", 0, 1, tu16);
        list[2] = d_union("union V", 6, 1, vf, 2);
    }
    /* union T12 { a: [3]u32, b: u32 }: largest member 12, align 4, size 12 */
    {
        Field *tf = &fields[n_fields];
        fld("a: [3]u32", 0, 1, ty_array(3, tu32));
        fld("b: u32", 0, 1, tu32);
        list[3] = d_union("union T12", 6, 3, tf, 2);
    }
    /* fn main: a nested struct member literal, an array member literal,
       an array of unions with per-element zero-then-store, the chain
       store g.s.y, the stride store vs[1].b, and flat member reads */
    {
        FieldInit *gi, *gsi, *ti, *vi0, *vi1;
        Expr *inner, *arr, *litg, *litt, *e0, *e1, *elems[2], *litvs;
        Stmt *l1, *l2, *l3, *s1, *s2, *lq, *lr;
        Stmt *lst[7];
        gsi = &finits[n_finits];
        finit("x: 1", 0, 1, e_int(1));
        finit("y: 2", 0, 1, e_int(2));
        inner = e_struct(gsi, 2);
        gi = &finits[n_finits];
        finit("s: {", 0, 1, inner);
        litg = e_struct(gi, 1);
        l1 = st_let("let mut g", 8, 1, ty_named("g: Big", 3, 3), litg, 1);
        ti = &finits[n_finits];
        {
            Expr *a4 = e_int(4), *a5 = e_int(5), *a6 = e_int(6);
            Expr *ael[3];
            ael[0] = a4; ael[1] = a5; ael[2] = a6;
            arr = e_array(ael, 3);
        }
        finit("a: [4", 0, 1, arr);
        litt = e_struct(ti, 1);
        l2 = st_let("let mut t", 8, 1, ty_named("t: T12", 3, 3), litt, 1);
        vi0 = &finits[n_finits];
        finit("b: 3", 0, 1, e_int(3));
        e0 = e_struct(vi0, 1);
        vi1 = &finits[n_finits];
        finit("b: 4", 0, 1, e_int(4));
        e1 = e_struct(vi1, 1);
        elems[0] = e0; elems[1] = e1;
        litvs = e_array(elems, 2);
        tv = ty_named("vs: [2]V", 7, 1);
        tvs = ty_array(2, tv);
        l3 = st_let("let mut vs", 8, 2, tvs, litvs, 1);
        s1 = st_assign(e_field(e_field(e_ident("g.s", 0, 1), "s: {", 0, 1),
                               "y: u32", 0, 1),
                       e_int(5));
        s2 = st_assign(e_field(e_index(e_ident("vs[1]", 0, 2), e_int(1)),
                               "b: u16", 0, 1),
                       e_int(6));
        lq = st_let("let r2", 4, 2, tu16,
                    e_field(e_index(e_ident("vs[0]", 0, 2), e_int(0)),
                            "b: u16", 0, 1), 0);
        lr = st_ret(e_cast(ti32,
                           e_bin(B_ADD,
                                 e_field(e_field(e_ident("g.s", 0, 1),
                                                 "s: {", 0, 1),
                                         "x: u32", 0, 1),
                                 e_cast(tu32, e_ident("r2", 0, 2)))));
        lst[0] = l1; lst[1] = l2; lst[2] = l3; lst[3] = s1; lst[4] = s2;
        lst[5] = lq; lst[6] = lr;
        list[4] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 7));
    }
    /* GS into .rodata, GV2 into .rodata, GB3 into .data */
    {
        FieldInit *gi, *gsi;
        Expr *inner;
        gsi = &finits[n_finits];
        finit("x: 7", 0, 1, e_int(7));
        finit("y: 8", 0, 1, e_int(8));
        inner = e_struct(gsi, 2);
        gi = &finits[n_finits];
        finit("s: { x: 7", 0, 1, inner);
        list[5] = d_let("GS", 0, 2, ty_named("GS: Big", 4, 3),
                        e_struct(gi, 1), 0);
    }
    {
        FieldInit *gi;
        gi = &finits[n_finits];
        finit("b: 300", 0, 1, e_int(300));
        list[6] = d_let("GV2", 0, 3, ty_named("GV2: V", 5, 1),
                        e_struct(gi, 1), 0);
    }
    {
        FieldInit *gi;
        gi = &finits[n_finits];
        finit("w: 60", 0, 1, e_int(60));
        list[7] = d_let("GB3", 0, 3, ty_named("GB3: Big", 5, 3),
                        e_struct(gi, 1), 1);
    }
    p = prog(list, 8);

    for (t = 0; t < 2; t++) {
        char tag[16];
        u32 z[4];
        int nst32, nst16, nld32, nld16;

        sprintf(tag, "umix %s", t ? "linux" : "uefi");
        codegen_init(&cg, p, t ? &target_linux : &target_uefi, t_src);
        if (codegen_run(&cg) != 0) {
            ck(0, "umix: codegen succeeds");
            fprintf(stderr, "  %s err: %s\n", tag,
                    cg.err_msg ? cg.err_msg : "?");
            return;
        }
        ck(cg.nlabels == 5, "umix: 5 labels (start, main, 3 globals)");
        ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR &&
           cg.fixups[0].label == 1, "umix: only the stub call fixup");

        /* folded global images: GS = x@0, y@4 (size 8), GV2 = 2C 01 00 00 */
        ck(cg.sec[SEC_RODATA].used == 12, "umix: .rodata holds GS and GV2");
        ck(cg.sec[SEC_RODATA].base[0] == 7 && cg.sec[SEC_RODATA].base[4] == 8,
           "umix: GS nested struct member folded at field offsets");
        ck(cg.sec[SEC_RODATA].base[8] == 0x2C && cg.sec[SEC_RODATA].base[9] == 1 &&
           cg.sec[SEC_RODATA].base[10] == 0 && cg.sec[SEC_RODATA].base[11] == 0,
           "umix: GV2 = { b: 300 } at offset 0 with padding");
        ck(cg.sec[SEC_DATA].used == 8 && cg.sec[SEC_DATA].base[0] == 60 &&
           cg.sec[SEC_DATA].base[1] == 0, "umix: GB3 = { w: 60 } in .data");

        /* zero-then-store over composite shapes: g (8) one qword, t (12)
           qword then dword, the two [2]V elements one dword each — the
           largest-width-that-fits rule, no 2/1-byte remnants */
        text = cg.sec[SEC_TEXT].base;
        scan_zero_stores(text, (u32)cg.sec[SEC_TEXT].used, z);
        ck(z[0] == 2 && z[1] == 3 && z[2] == 0 && z[3] == 0,
           "umix: zeroing splits sizes 8 and 12 = 8+4, elements 4");

        /* literal values reach RAX (u32 member/array values) */
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x01\x00\x00\x00", 5) >= 0,
           "umix: nested member value 1 reaches RAX");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x02\x00\x00\x00", 5) >= 0,
           "umix: nested member value 2 reaches RAX");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x04\x00\x00\x00", 5) >= 0,
           "umix: array member value 4 reaches RAX");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x05\x00\x00\x00", 5) >= 0,
           "umix: chain store value 5 reaches RAX");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x06\x00\x00\x00", 5) >= 0,
           "umix: array member value 6 reaches RAX");

        /* u32 member stores: three T12 array elements plus g.s.y = 5;
           u16 member stores: two element literals plus vs[1].b = 6 */
        nst32 = count_op(text, (u32)cg.sec[SEC_TEXT].used, st32a, 3, ex4866, 2) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st32b, 2, ex4866, 2) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st32c, 3, ex4866, 2);
        nst16 = count_op(text, (u32)cg.sec[SEC_TEXT].used, st16a, 4, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st16b, 3, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st16c, 4, ex4866, 2);
        ck(nst32 >= 4, "umix: u32 member and element stores");
        ck(nst16 >= 3, "umix: u16 element member stores");

        /* reads at offset 0: g.s.x (u32) and vs[0].b (u16), each once */
        nld32 = count_op(text, (u32)cg.sec[SEC_TEXT].used, ld32a, 3, ex4866, 2) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, ld32b, 2, ex4866, 2);
        nld16 = count_op(text, (u32)cg.sec[SEC_TEXT].used, ld16a, 5, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, ld16b, 4, NULL, 0);
        ck(nld32 == 1, "umix: chain read g.s.x loads at offset 0");
        ck(nld16 == 1, "umix: element read vs[0].b loads at offset 0");
        ck(count_op(text, (u32)cg.sec[SEC_TEXT].used, add32, 2, NULL, 0) == 1,
           "umix: u32 sum in the return = add eax,ecx");

        /* the only store-path steps are the struct field offset 4 (g.s.y)
           and the element stride 4 (vs[1], element walking); the read
           path of this program adds no rax step at all */
        ck(count_op(text, (u32)cg.sec[SEC_TEXT].used, lers4, 4, NULL, 0) >= 2,
           "umix: chain and stride steps = lea rcx,[rcx+4]");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used, lerr_d8, 3) < 0 &&
           find_bytes(text, (u32)cg.sec[SEC_TEXT].used, lerr_d32, 3) < 0 &&
           find_bytes(text, (u32)cg.sec[SEC_TEXT].used, lers_d32, 3) < 0,
           "umix: no zero or spurious offset steps");

        if (t == 0) {
            ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "umix: pe_write succeeds");
            if (msg) ck(0, msg);
            check_fixups(&cg, img, "umix");
            {
                u32 ro_off = 0x200, data_off;
                SecId s;
                for (s = SEC_TEXT; s < SEC_RODATA; s++)
                    ro_off += (((u32)cg.sec[s].used + 0x1FFu) & ~0x1FFu);
                ck(img[ro_off] == 7 && img[ro_off + 4] == 8 &&
                   img[ro_off + 8] == 0x2C && img[ro_off + 9] == 1,
                   "umix: GS, GV2 bytes in the serialized .rdata");
                data_off = ro_off + (((u32)cg.sec[SEC_RODATA].used + 0x1FFu) & ~0x1FFu);
                ck(img[data_off] == 60,
                   "umix: GB3 bytes in the serialized .data");
            }
        }
    }
}
