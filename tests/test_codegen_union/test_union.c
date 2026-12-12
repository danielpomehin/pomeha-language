/* test_codegen_union: test_union. */

#include "suite.h"

void test_union(void)
{
    Codegen cg;
    const Program *p;
    Type *tu8 = NULL, *tu16 = NULL, *tu32 = NULL, *tu64 = NULL, *ti32 = NULL;
    Decl *list[9];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 t;

    /* exclusions for narrow-form counts: wider 8/16-bit encodings */
    static const u8 ex4866[2] = { 0x48, 0x66 };
    static const u8 ex48[1] = { 0x48 };
    /* store encodings, width 8/4/2: disp8-0, no-displacement and
       frame-slot SIB forms (the literal member store targets the
       binding's own [rsp+d] slot: the SIB form of the same width-store) */
    static const u8 st64a[4] = { 0x48, 0x89, 0x41, 0x00 };
    static const u8 st64b[3] = { 0x48, 0x89, 0x01 };
    static const u8 st64c[4] = { 0x48, 0x89, 0x44, 0x24 };
    static const u8 st32a[3] = { 0x89, 0x41, 0x00 };
    static const u8 st32b[2] = { 0x89, 0x01 };
    static const u8 st32c[3] = { 0x89, 0x44, 0x24 };
    static const u8 st16a[4] = { 0x66, 0x89, 0x41, 0x00 };
    static const u8 st16b[3] = { 0x66, 0x89, 0x01 };
    static const u8 st16c[4] = { 0x66, 0x89, 0x44, 0x24 };
    /* load encodings, width 4/2: the u32 load keeps the plain mov (32-bit
       ops zero the top half), the u16 load is the canonical zero-extend */
    static const u8 ld32a[3] = { 0x8B, 0x40, 0x00 };
    static const u8 ld32b[2] = { 0x8B, 0x00 };
    static const u8 ld16a[5] = { 0x48, 0x0F, 0xB7, 0x40, 0x00 };
    static const u8 ld16b[4] = { 0x48, 0x0F, 0xB7, 0x00 };
    /* self-step leas (union members sit at offset 0: none may appear) */
    static const u8 lerr_d8[3] = { 0x48, 0x8D, 0x40 };
    static const u8 lerr_d32[3] = { 0x48, 0x8D, 0x80 };
    static const u8 lers_d8[3] = { 0x48, 0x8D, 0x49 };
    static const u8 lers_d32[3] = { 0x48, 0x8D, 0x88 };
    /* pointer load for (*p).w: mov rcx,[rsp+d] */
    static const u8 ldpr_d8[4] = { 0x48, 0x8B, 0x4C, 0x24 };
    static const u8 ldpr_d32[4] = { 0x48, 0x8B, 0x8C, 0x24 };
    static const u8 add32[2] = { 0x01, 0xC8 };

    reset_pool();
    t_src = (const u8 *)UNION_SRC;
    tu8 = test_codegen_union_ty_prim(PR_U8);
    tu16 = test_codegen_union_ty_prim(PR_U16);
    tu32 = test_codegen_union_ty_prim(PR_U32);
    tu64 = test_codegen_union_ty_prim(PR_U64);
    ti32 = test_codegen_union_ty_prim(PR_I32);

    /* struct S { x: u32, y: u32 }: x@0, y@4, size 8 (Big's composite member) */
    {
        Field *sf = &fields[n_fields];
        fld("x: u32", 0, 1, tu32);
        fld("y: u32", 0, 1, tu32);
        list[0] = d_struct("struct S", 7, 1, sf, 2);
    }
    /* union Big { w: u64, s: S }: both members at offset 0, align 8, size 8 */
    {
        Field *bf = &fields[n_fields];
        fld("w: u64", 0, 1, tu64);
        fld("s: S", 0, 1, ty_named("s: S", 3, 1));
        list[1] = d_union("union Big", 6, 3, bf, 2);
    }
    /* union V { a: [3]u8, b: u16 }: the ast.md §7.1 example, size 4 align 2 */
    {
        Field *vf = &fields[n_fields];
        fld("a: [3]u8", 0, 1, ty_array(3, tu8));
        fld("b: u16", 0, 1, tu16);
        list[2] = d_union("union V", 6, 1, vf, 2);
    }
    /* union W { d: u32, q: u16 }: size 4 align 4 */
    {
        Field *wf = &fields[n_fields];
        fld("d: u32", 0, 1, tu32);
        fld("q: u16", 0, 1, tu16);
        list[3] = d_union("union W", 6, 1, wf, 2);
    }
    /* fn main: three union literals into fresh frame slots (zero-then-store),
       flat member stores at offset 0, one member store through a pointer,
       one plain member read into a u16 local, one u32 member read */
    {
        FieldInit *gi, *vi, *wi;
        Stmt *l1, *l2, *l3, *s1, *s2, *s3, *lp, *s4, *lq, *lr;
        Stmt *lst[10];
        gi = &finits[n_finits];
        finit("w: 5", 0, 1, e_int(5));
        l1 = st_let("let mut g", 8, 1, ty_named("g: Big", 3, 3),
                    e_struct(gi, 1), 1);
        vi = &finits[n_finits];
        finit("b: 7", 0, 1, e_int(7));
        l2 = st_let("let mut v", 8, 1, ty_named("v: V", 3, 1),
                    e_struct(vi, 1), 1);
        wi = &finits[n_finits];
        finit("d: 90", 0, 1, e_int(90));
        l3 = st_let("let mut w", 8, 1, ty_named("w: W", 3, 1),
                    e_struct(wi, 1), 1);
        s1 = st_assign(e_field(e_ident("g.w", 0, 1), "w: u64", 0, 1),
                       e_int(12));
        s2 = st_assign(e_field(e_ident("v.b", 0, 1), "b: u16", 0, 1),
                       e_int(34));
        s3 = st_assign(e_field(e_ident("w.q", 0, 1), "q: u16", 0, 1),
                       e_int(3));
        lp = st_let("let p", 4, 1, test_codegen_union_ty_ptr(ty_named("let p", 8, 3)),
                    e_un(U_ADDR, e_ident("&g", 1, 1)), 0);
        s4 = st_assign(e_field(e_un(U_DEREF, e_ident("let p", 4, 1)),
                               "w: u64", 0, 1), e_int(21));
        lq = st_let("let r16", 4, 3, tu16,
                    e_field(e_ident("v.b", 0, 1), "b: u16", 0, 1), 0);
        lr = st_ret(e_cast(ti32,
                           e_bin(B_ADD,
                                 e_field(e_ident("w.d", 0, 1), "d: u32", 0, 1),
                                 e_cast(tu32, e_ident("r16", 0, 3)))));
        lst[0] = l1; lst[1] = l2; lst[2] = l3; lst[3] = s1; lst[4] = s2;
        lst[5] = s3; lst[6] = lp; lst[7] = s4; lst[8] = lq; lst[9] = lr;
        list[4] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 10));
    }
    /* immutable GB into .rodata, mutable GB2 into .data */
    {
        FieldInit *gi;
        gi = &finits[n_finits];
        finit("w: 46", 0, 1, e_int(46));
        list[5] = d_let("GB", 0, 2, ty_named("GB: Big", 4, 3),
                        e_struct(gi, 1), 0);
    }
    {
        FieldInit *gi;
        gi = &finits[n_finits];
        finit("w: 51", 0, 1, e_int(51));
        list[6] = d_let("GB2", 0, 3, ty_named("GB2: Big", 5, 3),
                        e_struct(gi, 1), 1);
    }
    /* GV: array member folded at offset 0, byte 3 is padding */
    {
        FieldInit *gi;
        Expr *els[3];
        Expr *e1 = e_int(1), *e2 = e_int(2), *e3 = e_int(3);
        els[0] = e1; els[1] = e2; els[2] = e3;
        gi = &finits[n_finits];
        finit("a: [1", 0, 1, e_array(els, 3));
        list[7] = d_let("GV", 0, 2, ty_named("GV: V", 4, 1),
                        e_struct(gi, 1), 0);
    }
    {
        FieldInit *gi;
        gi = &finits[n_finits];
        finit("q: 300", 0, 1, e_int(300));
        list[8] = d_let("GW", 0, 2, ty_named("GW: W", 4, 1),
                        e_struct(gi, 1), 0);
    }
    p = prog(list, 9);

    for (t = 0; t < 2; t++) {
        char tag[16];
        u32 z[4];
        int nst64, nst32, nst16, nld32, nld16;

        sprintf(tag, "union %s", t ? "linux" : "uefi");
        codegen_init(&cg, p, t ? &target_linux : &target_uefi, t_src);
        if (codegen_run(&cg) != 0) {
            ck(0, "union: codegen succeeds");
            fprintf(stderr, "  %s err: %s\n", tag,
                    cg.err_msg ? cg.err_msg : "?");
            return;
        }
        ck(cg.nlabels == 6, "union: 6 labels (start, main, 4 globals)");
        ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR &&
           cg.fixups[0].label == 1, "union: only the stub call fixup");

        /* folded global images: member bytes at offset 0, 0 for every
           remaining byte of the union's size (GB 8, GV 4 with byte 3
           padding, GW 4; GB2 alone in .data) */
        ck(cg.sec[SEC_RODATA].used == 16, "union: .rodata holds GB, GV, GW");
        ck(cg.sec[SEC_RODATA].base[0] == 46 && cg.sec[SEC_RODATA].base[1] == 0,
           "union: GB = { w: 46 } fills its 8 bytes");
        ck(cg.sec[SEC_RODATA].base[8] == 1 && cg.sec[SEC_RODATA].base[9] == 2 &&
           cg.sec[SEC_RODATA].base[10] == 3 && cg.sec[SEC_RODATA].base[11] == 0,
           "union: GV array member at offset 0, byte 3 padding zero");
        ck(cg.sec[SEC_RODATA].base[12] == 0x2C && cg.sec[SEC_RODATA].base[13] == 1 &&
           cg.sec[SEC_RODATA].base[14] == 0 && cg.sec[SEC_RODATA].base[15] == 0,
           "union: GW = { q: 300 } little-endian, upper bytes zero");
        ck(cg.sec[SEC_DATA].used == 8 && cg.sec[SEC_DATA].base[0] == 51 &&
           cg.sec[SEC_DATA].base[1] == 0, "union: GB2 = { w: 51 } in .data");

        /* zero-then-store: g (size 8) one 8-byte zero store, v and w
           (size 4) one 4-byte zero store each, no 2/1-byte remnants */
        text = cg.sec[SEC_TEXT].base;
        scan_zero_stores(text, (u32)cg.sec[SEC_TEXT].used, z);
        ck(z[0] == 1 && z[1] == 2 && z[2] == 0 && z[3] == 0,
           "union: zeroing = largest-width immediate stores (8,4,4)");

        /* literal and assigned member values reach RAX (u32/u64 members) */
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x05\x00\x00\x00", 5) >= 0,
           "union: member value 5 reaches RAX");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x0C\x00\x00\x00", 5) >= 0,
           "union: member value 12 reaches RAX");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x15\x00\x00\x00", 5) >= 0,
           "union: member value 21 reaches RAX");
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used,
                      (const u8 *)"\xB8\x5A\x00\x00\x00", 5) >= 0,
           "union: member value 90 reaches RAX");

        /* member stores at offset 0 by member width: three u64 stores
           (literal g.w, g.w = 12, (*p).w = 21), one u32 store (w.d = 90),
           at least three u16 stores (v.b literal and assign, w.q = 3) */
        nst64 = count_op(text, (u32)cg.sec[SEC_TEXT].used, st64a, 4, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st64b, 3, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st64c, 4, NULL, 0);
        nst32 = count_op(text, (u32)cg.sec[SEC_TEXT].used, st32a, 3, ex4866, 2) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st32b, 2, ex4866, 2) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st32c, 3, ex4866, 2);
        nst16 = count_op(text, (u32)cg.sec[SEC_TEXT].used, st16a, 4, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st16b, 3, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, st16c, 4, ex48, 1);
        ck(nst64 >= 3, "union: u64 member stores at offset 0");
        ck(nst32 == 1, "union: u32 member store at offset 0");
        ck(nst16 >= 3, "union: u16 member stores at offset 0");

        /* plain member reads at offset 0: w.d (u32) and v.b (u16), each once */
        nld32 = count_op(text, (u32)cg.sec[SEC_TEXT].used, ld32a, 3, ex4866, 2) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, ld32b, 2, ex4866, 2);
        nld16 = count_op(text, (u32)cg.sec[SEC_TEXT].used, ld16a, 5, NULL, 0) +
                count_op(text, (u32)cg.sec[SEC_TEXT].used, ld16b, 4, NULL, 0);
        ck(nld32 == 1, "union: u32 member load at offset 0");
        ck(nld16 == 1, "union: u16 member load at offset 0");
        ck(count_op(text, (u32)cg.sec[SEC_TEXT].used, add32, 2, NULL, 0) == 1,
           "union: u32 sum in the return = add eax,ecx");

        /* the union reading of EX_FIELD is the struct field path with
           offset 0: no self-step leas of either base register */
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used, lerr_d8, 3) < 0 &&
           find_bytes(text, (u32)cg.sec[SEC_TEXT].used, lerr_d32, 3) < 0 &&
           find_bytes(text, (u32)cg.sec[SEC_TEXT].used, lers_d8, 3) < 0 &&
           find_bytes(text, (u32)cg.sec[SEC_TEXT].used, lers_d32, 3) < 0,
           "union: member access adds no offset step (offset 0)");

        /* (*p).w loads the pointer value into the store-path base register */
        ck(find_bytes(text, (u32)cg.sec[SEC_TEXT].used, ldpr_d8, 4) >= 0 ||
           find_bytes(text, (u32)cg.sec[SEC_TEXT].used, ldpr_d32, 4) >= 0,
           "union: (*p).w loads the pointer first");

        if (t == 0) {
            ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "union: pe_write succeeds");
            if (msg) ck(0, msg);
            check_fixups(&cg, img, "union");
            {
                u32 ro_off = 0x200, data_off;
                SecId s;
                for (s = SEC_TEXT; s < SEC_RODATA; s++)
                    ro_off += (((u32)cg.sec[s].used + 0x1FFu) & ~0x1FFu);
                ck(img[ro_off] == 46 && img[ro_off + 8] == 1 &&
                   img[ro_off + 11] == 0 && img[ro_off + 12] == 0x2C &&
                   img[ro_off + 13] == 1,
                   "union: GB, GV, GW bytes in the serialized .rdata");
                data_off = ro_off + (((u32)cg.sec[SEC_RODATA].used + 0x1FFu) & ~0x1FFu);
                ck(img[data_off] == 51,
                   "union: GB2 bytes in the serialized .data");
            }
        }
    }
}
