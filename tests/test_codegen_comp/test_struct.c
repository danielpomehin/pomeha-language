/* test_codegen_comp: test_struct. */

#include "suite.h"

void test_struct(void)
{
    Codegen cg;
    const Program *p;
    Type *tu32 = NULL, *tu8 = NULL, *ti32 = NULL;
    Decl *list[6];
    Field *bf_pad = NULL;
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 i;

    reset_pool();
    t_src = (const u8 *)STRUCT_SRC;
    tu32 = test_codegen_comp_ty_prim(PR_U32);
    tu8 = test_codegen_comp_ty_prim(PR_U8);
    ti32 = test_codegen_comp_ty_prim(PR_I32);

    /* struct Pt { x: u32, y: u32 } and struct Pad { a: u8, b: u32 } */
    {
        Field *pf = &fields[n_fields];
        fld("x: u32", 0, 1, tu32);
        fld("y: u32", 0, 1, tu32);
        list[0] = d_struct("struct Pt", 7, 2, pf, 2);
    }
    {
        Field *bf = &fields[n_fields];
        fld("a: u8", 0, 1, tu8);
        fld("b: u32", 0, 1, tu32);
        bf_pad = bf;
    }
    /* fn main() -> i32 { let mut p = {1,2}; p.y = 5; let q = &p; (*q).x = 9;
       return p.x + p.y; } */
    {
        FieldInit *pi = &finits[n_finits];
        finit("x: 1", 0, 1, e_int(1));
        finit("y: 2", 0, 1, e_int(2));
        Stmt *l1 = st_let("let mut p", 8, 1, ty_named("p: Pt", 3, 2),
                          e_struct(pi, 2), 1);
        Stmt *s1 = st_assign(e_field(e_ident("p.y", 0, 1), "y: u32", 0, 1),
                             e_int(5));
        Stmt *l2 = st_let("let q", 4, 1, test_codegen_comp_ty_ptr(ty_named("q: *Pt", 4, 2)),
                          e_un(U_ADDR, e_ident("&p", 1, 1)), 0);
        Stmt *s2 = st_assign(e_field(e_un(U_DEREF, e_ident("q", 0, 1)),
                                     "x: u32", 0, 1),
                             e_int(9));
        Expr *sum = e_bin(B_ADD, e_field(e_ident("p.x", 0, 1), "x: u32", 0, 1),
                          e_field(e_ident("p.y", 0, 1), "y: u32", 0, 1));
        Stmt *r = st_ret(sum);
        Stmt *lst[5];
        lst[0] = l1; lst[1] = s1; lst[2] = l2; lst[3] = s2; lst[4] = r;
        list[1] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 5));
    }
    /* globals: immutable ORIGIN, mutable G, immutable padded P0 */
    {
        FieldInit *oi = &finits[n_finits];
        finit("x: 3", 0, 1, e_int(3));
        finit("y: 4", 0, 1, e_int(4));
        list[2] = d_let("ORIGIN", 0, 6, ty_named("ORIGIN: Pt", 8, 2),
                        e_struct(oi, 2), 0);
    }
    {
        FieldInit *gi = &finits[n_finits];
        finit("x: 5", 0, 1, e_int(5));
        finit("y: 6", 0, 1, e_int(6));
        list[3] = d_let("G", 0, 1, ty_named("G: Pt", 3, 2), e_struct(gi, 2), 1);
    }
    {
        FieldInit *pi = &finits[n_finits];
        finit("a: 7", 0, 1, e_int(7));
        finit("b: 9", 0, 1, e_int(9));
        list[4] = d_let("P0", 0, 2, ty_named("P0: Pad", 4, 3),
                        e_struct(pi, 2), 0);
    }
    /* Pad's declaration comes last in the source; names resolve in two
       passes, so the decl list keeps the source order */
    list[5] = d_struct("struct Pad", 7, 3, bf_pad, 2);
    p = prog(list, 6);

    codegen_init(&cg, p, &target_uefi, t_src);
    if (codegen_run(&cg) != 0) { ck(0, "struct: codegen succeeds");
        fprintf(stderr, "  struct err: %s\n", cg.err_msg ? cg.err_msg : "?"); return; }
    ck(cg.nlabels == 5, "struct: 5 labels (start, main, 3 globals)");

    /* .rodata: ORIGIN = 3,4 then P0 with interior padding 07 00 00 00 09... */
    ck(cg.sec[SEC_RODATA].used == 16, "struct: .rodata holds two 8-byte globals");
    ck(cg.sec[SEC_RODATA].base[0] == 3 && cg.sec[SEC_RODATA].base[4] == 4,
       "struct: ORIGIN fields at their offsets");
    ck(cg.sec[SEC_RODATA].base[8] == 7 && cg.sec[SEC_RODATA].base[9] == 0 &&
       cg.sec[SEC_RODATA].base[10] == 0 && cg.sec[SEC_RODATA].base[11] == 0 &&
       cg.sec[SEC_RODATA].base[12] == 9 && cg.sec[SEC_RODATA].base[15] == 0,
       "struct: P0 padding bytes are present and zero (a@0, b@4)");
    /* .data: G = 5,6 */
    ck(cg.sec[SEC_DATA].used == 8 && cg.sec[SEC_DATA].base[0] == 5 &&
       cg.sec[SEC_DATA].base[4] == 6, "struct: G in .data at its offsets");

    /* field addressing (syntax.md §4.6): struct literal values reach RAX
       and store at the field's frame offset; field stores address the
       field as base+offset (lea rcx,[rcx+4] for p.y); (*q).x loads the
       pointer first (mov rcx,[rsp+8]); field reads load at [rax+disp];
       the return adds the two u32 fields */
    text = cg.sec[SEC_TEXT].base;
    {
        int found_i1 = 0, found_i2 = 0, found_off = 0, found_q = 0;
        int found_st = 0, found_ld = 0, found_lea4 = 0, found_add = 0;
        for (i = 14; i + 8 < cg.sec[SEC_TEXT].used; i++) {
            if (text[i] == 0xB8 && text[i + 1] == 1 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_i1 = 1;                       /* mov eax,1 */
            if (text[i] == 0xB8 && text[i + 1] == 2 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_i2 = 1;                       /* mov eax,2 */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x49 &&
                text[i + 3] == 0x04)
                found_off = 1;                      /* lea rcx,[rcx+4] */
            if (text[i] == 0x48 && text[i + 1] == 0x8B && text[i + 2] == 0x4C &&
                text[i + 3] == 0x24 && text[i + 4] == 0x08)
                found_q = 1;                        /* mov rcx,[rsp+8] (q) */
            if (text[i] == 0x89 && text[i + 1] == 0x41 && text[i + 2] == 0x00)
                found_st = 1;                       /* mov [rcx],eax */
            if (text[i] == 0x8B && text[i + 1] == 0x40 && text[i + 2] == 0x00)
                found_ld = 1;                       /* mov eax,[rax] */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x40 &&
                text[i + 3] == 0x04)
                found_lea4 = 1;                     /* lea rax,[rax+4] */
            if (text[i] == 0x01 && text[i + 1] == 0xC8)
                found_add = 1;                      /* add eax,ecx */
        }
        ck(found_i1 && found_i2, "struct: literal values reach RAX");
        ck(found_off, "struct: p.y field addressing = lea rcx,[rcx+4]");
        ck(found_q, "struct: (*q).x loads the pointer");
        ck(found_st, "struct: field stores at the field width");
        ck(found_ld && found_lea4 && found_add,
           "struct: field reads and the u32 add");
    }

    ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "struct: pe_write succeeds");
    if (msg) ck(0, msg);
    check_fixups(&cg, img, "struct");
    {
        /* the ORIGIN image bytes inside the serialized .rdata */
        u32 ro_off = 0x200;
        SecId s;
        for (s = SEC_TEXT; s < SEC_RODATA; s++)
            ro_off += (((u32)cg.sec[s].used + 0x1FFu) & ~0x1FFu);
        ck(img[ro_off] == 3 && img[ro_off + 4] == 4,
           "struct: ORIGIN bytes in the image");
        ck(img[ro_off + 8] == 7 && img[ro_off + 12] == 9,
           "struct: P0 bytes with padding in the image");
    }
}
