/* test_codegen_comp: test_arr. */

#include "suite.h"

void test_arr(void)
{
    Codegen cg;
    const Program *p;
    Type *tu32 = NULL, *ti32 = NULL, *tpt = NULL, *tarr3 = NULL, *tarr2 = NULL;
    Decl *list[4];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 i;

    reset_pool();
    t_src = (const u8 *)ARR_SRC;
    tu32 = test_codegen_comp_ty_prim(PR_U32);
    ti32 = test_codegen_comp_ty_prim(PR_I32);
    tpt = ty_named("Pt", 0, 2);
    tarr3 = ty_array(3, tpt);
    tarr2 = ty_array(2, tpt);

    /* struct Pt { x: u32, y: u32 }: x@0, y@4, size 8 (stride of [n]Pt) */
    {
        Field *pf = &fields[n_fields];
        fld("x: u32", 0, 1, tu32);
        fld("y: u32", 0, 1, tu32);
        list[0] = d_struct("struct Pt", 7, 2, pf, 2);
    }
    /* fn main: [3]Pt literal into the frame slot, ps[1].y = 7 through the
       element index, reads ps[0].x and ps[2].y in the return sum */
    {
        FieldInit *pi0, *pi1, *pi2;
        Expr *e0, *e1, *e2;
        Expr *elems[3], *lit;
        Stmt *l1, *s1, *r;
        Expr *r0, *r2;
        Stmt *lst[3];
        pi0 = &finits[n_finits];
        finit("x: 1", 0, 1, e_int(1));
        finit("y: 2", 0, 1, e_int(2));
        e0 = e_struct(pi0, 2);
        pi1 = &finits[n_finits];
        finit("x: 3", 0, 1, e_int(3));
        finit("y: 4", 0, 1, e_int(4));
        e1 = e_struct(pi1, 2);
        pi2 = &finits[n_finits];
        finit("x: 5", 0, 1, e_int(5));
        finit("y: 6", 0, 1, e_int(6));
        e2 = e_struct(pi2, 2);
        elems[0] = e0; elems[1] = e1; elems[2] = e2;
        lit = e_array(elems, 3);
        l1 = st_let("let mut ps", 8, 2, tarr3, lit, 1);
        s1 = st_assign(e_field(e_index(e_ident("ps[1]", 0, 2), e_int(1)),
                               "[1].y", 4, 1),
                       e_int(7));
        r0 = e_field(e_index(e_ident("ps[0]", 0, 2), e_int(0)),
                     "[0].x", 4, 1);
        r2 = e_field(e_index(e_ident("ps[2]", 0, 2), e_int(2)),
                     "[2].y", 4, 1);
        r = st_ret(e_bin(B_ADD, r0, r2));
        lst[0] = l1; lst[1] = s1; lst[2] = r;
        list[1] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 3));
    }
    /* immutable PTS into .rodata, mutable GP into .data */
    {
        Expr *elems[3], *lit;
        u32 k, v;
        for (k = 0; k < 3; k++) {
            FieldInit *pi = &finits[n_finits];
            v = (u32)(9 + k * 2);
            finit("x: 9", 0, 1, e_int(v));
            finit("y: 10", 0, 1, e_int(v + 1));
            elems[k] = e_struct(pi, 2);
        }
        lit = e_array(elems, 3);
        list[2] = d_let("PTS", 0, 3, tarr3, lit, 0);
    }
    {
        Expr *elems[2], *lit;
        u32 k, v;
        for (k = 0; k < 2; k++) {
            FieldInit *pi = &finits[n_finits];
            v = (u32)(15 + k * 2);
            finit("x: 15", 0, 1, e_int(v));
            finit("y: 16", 0, 1, e_int(v + 1));
            elems[k] = e_struct(pi, 2);
        }
        lit = e_array(elems, 2);
        list[3] = d_let("GP", 0, 2, tarr2, lit, 1);
    }
    p = prog(list, 4);

    codegen_init(&cg, p, &target_uefi, t_src);
    if (codegen_run(&cg) != 0) { ck(0, "arr: codegen succeeds");
        fprintf(stderr, "  arr err: %s\n", cg.err_msg ? cg.err_msg : "?"); return; }
    ck(cg.nlabels == 4, "arr: 4 labels (start, main, 2 globals)");
    ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR,
       "arr: only the stub call fixup");

    /* folded global images: elements at stride 8 (x@k*8, y@k*8+4), PTS 24
       bytes, GP 16 bytes, no interior or inter-global padding */
    ck(cg.sec[SEC_RODATA].used == 24, "arr: .rodata holds PTS, 24 bytes");
    ck(cg.sec[SEC_RODATA].base[0] == 9 && cg.sec[SEC_RODATA].base[4] == 10 &&
       cg.sec[SEC_RODATA].base[8] == 11 && cg.sec[SEC_RODATA].base[12] == 12 &&
       cg.sec[SEC_RODATA].base[16] == 13 && cg.sec[SEC_RODATA].base[20] == 14,
       "arr: PTS folded at element strides and field offsets");
    ck(cg.sec[SEC_DATA].used == 16, "arr: .data holds GP, 16 bytes");
    ck(cg.sec[SEC_DATA].base[0] == 15 && cg.sec[SEC_DATA].base[4] == 16 &&
       cg.sec[SEC_DATA].base[8] == 17 && cg.sec[SEC_DATA].base[12] == 18,
       "arr: GP folded at element strides and field offsets");

    /* element addressing: the frame literal walks element and field steps
       with lea rcx,[rcx+4]; ps[1].y = 7 adds the index step lea rcx,[rcx+8]
       before the field step; reads lea rax,[rax+d] then mov eax,[rax] */
    text = cg.sec[SEC_TEXT].base;
    {
        int found_v[8];
        int found_ls4 = 0, found_ls8 = 0, found_st = 0;
        int found_lr16 = 0, found_lr4 = 0, found_ld = 0;
        u32 v;
        for (v = 1; v <= 7; v++) found_v[v - 1] = 0;
        for (i = 14; i + 5 < cg.sec[SEC_TEXT].used; i++) {
            for (v = 1; v <= 7; v++)
                if (text[i] == 0xB8 && text[i + 1] == v && text[i + 2] == 0 &&
                    text[i + 3] == 0 && text[i + 4] == 0)
                    found_v[v - 1] = 1;             /* mov eax,v */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x49 &&
                text[i + 3] == 0x04)
                found_ls4 = 1;                      /* lea rcx,[rcx+4] */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x49 &&
                text[i + 3] == 0x08)
                found_ls8 = 1;                      /* lea rcx,[rcx+8] (elem 1) */
            if (text[i] == 0x89 && text[i + 1] == 0x41 && text[i + 2] == 0x00)
                found_st = 1;                       /* mov [rcx],eax */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x40 &&
                text[i + 3] == 0x10)
                found_lr16 = 1;                     /* lea rax,[rax+16] (elem 2) */
            if (text[i] == 0x48 && text[i + 1] == 0x8D && text[i + 2] == 0x40 &&
                text[i + 3] == 0x04)
                found_lr4 = 1;                      /* lea rax,[rax+4] (.y) */
            if (text[i] == 0x8B && text[i + 1] == 0x40 && text[i + 2] == 0x00)
                found_ld = 1;                       /* mov eax,[rax] */
        }
        for (v = 1; v <= 7; v++)
            ck(found_v[v - 1], "arr: element literal value reaches RAX");
        ck(found_ls4, "arr: literal field steps = lea rcx,[rcx+4]");
        ck(found_ls8, "arr: index step ps[1] = lea rcx,[rcx+8]");
        ck(found_st, "arr: u32 element field stores = mov [rcx],eax");
        ck(found_lr16, "arr: read index step ps[2] = lea rax,[rax+16]");
        ck(found_lr4, "arr: read field step .y = lea rax,[rax+4]");
        ck(found_ld, "arr: element field loads = mov eax,[rax]");
    }

    ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "arr: pe_write succeeds");
    if (msg) ck(0, msg);
    check_fixups(&cg, img, "arr");
    {
        u32 ro_off = 0x200, data_off;
        SecId s;
        for (s = SEC_TEXT; s < SEC_RODATA; s++)
            ro_off += (((u32)cg.sec[s].used + 0x1FFu) & ~0x1FFu);
        ck(img[ro_off] == 9 && img[ro_off + 4] == 10 && img[ro_off + 8] == 11 &&
           img[ro_off + 12] == 12 && img[ro_off + 16] == 13 &&
           img[ro_off + 20] == 14, "arr: PTS bytes in the serialized .rdata");
        data_off = ro_off + (((u32)cg.sec[SEC_RODATA].used + 0x1FFu) & ~0x1FFu);
        ck(img[data_off] == 15 && img[data_off + 4] == 16 &&
           img[data_off + 8] == 17 && img[data_off + 12] == 18,
           "arr: GP bytes in the serialized .data");
    }
}
