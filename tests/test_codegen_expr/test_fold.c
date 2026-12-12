/* test_codegen_expr: test_fold, test_narrow. */

#include "suite.h"

void test_fold(void)
{
    Codegen cg;
    const Program *p;
    Decl *list[1];
    Type *tu64 = NULL, *tu8 = NULL, *ti16 = NULL, *ti32 = NULL;
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;

    reset_pool();
    t_src = (const u8 *)FOLD_SRC;
    tu64 = test_codegen_expr_ty_prim(PR_U64);
    tu8 = test_codegen_expr_ty_prim(PR_U8);
    ti16 = test_codegen_expr_ty_prim(PR_I16);
    ti32 = test_codegen_expr_ty_prim(PR_I32);
    {
        Type *tu32 = test_codegen_expr_ty_prim(PR_U32);
        Stmt *l[5];
        l[0] = st_let("let x", 4, 1, tu64,
                      e_cast(tu32, e_bin(B_SHL, e_int(1), e_int(70))), 0);
        l[1] = st_let("let y", 4, 1, tu8,
                      e_bin(B_ADD, e_cast(tu8, e_int(300)), e_int(12)), 0);
        l[2] = st_let("let n", 4, 1, ti16, e_un(U_NEG, e_int(5)), 0);
        l[3] = st_let("let z", 4, 1, tu64, e_bin(B_SHL, e_int(1), e_int(40)), 0);
        l[4] = st_ret(e_cast(ti32, e_ident("y", 0, 1)));
        list[0] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(l, 5));
    }
    p = prog(list, 1);

    codegen_init(&cg, p, &target_uefi, t_src);
    if (codegen_run(&cg) != 0) { ck(0, "fold: codegen succeeds");
        fprintf(stderr, "  fold err: %s\n", cg.err_msg ? cg.err_msg : "?"); return; }
    text = cg.sec[SEC_TEXT].base;
    /* (1 << 70) as u32 folds to 0 (unbounded eval, then mod 2^32) */
    {
        u32 i;
        int found = 0;
        for (i = 14; i + 5 < cg.sec[SEC_TEXT].used; i++)
            if (text[i] == 0xB8 && text[i + 1] == 0 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found = 1;
        ck(found, "fold: (1 << 70) as u32 = 0");
    }
    /* 300 as u8 + 12 folds to 56 */
    {
        u32 i;
        int found = 0;
        for (i = 14; i + 5 < cg.sec[SEC_TEXT].used; i++)
            if (text[i] == 0xB8 && text[i + 1] == 56 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found = 1;
        ck(found, "fold: 300 as u8 + 12 = 56");
    }
    /* -5 in i16: canonical 64-bit imm via movabs (48 B8 + imm64) */
    {
        u32 i;
        int found = 0;
        for (i = 14; i + 10 < cg.sec[SEC_TEXT].used; i++)
            if (text[i] == 0x48 && text[i + 1] == 0xB8 &&
                text[i + 2] == 0xFB && text[i + 3] == 0xFF &&
                text[i + 4] == 0xFF && text[i + 5] == 0xFF &&
                text[i + 6] == 0xFF && text[i + 7] == 0xFF &&
                text[i + 8] == 0xFF && text[i + 9] == 0xFF)
                found = 1;
        ck(found, "fold: -5 i16 = movabs canonical");
    }
    /* 1 << 40 stays exact: movabs rax, 2^40 = 0x0000010000000000 */
    {
        u32 i;
        int found = 0;
        for (i = 14; i + 10 < cg.sec[SEC_TEXT].used; i++)
            if (text[i] == 0x48 && text[i + 1] == 0xB8 &&
                text[i + 2] == 0x00 && text[i + 3] == 0x00 &&
                text[i + 4] == 0x00 && text[i + 5] == 0x00 &&
                text[i + 6] == 0x00 && text[i + 7] == 0x01 &&
                text[i + 8] == 0x00 && text[i + 9] == 0x00)
                found = 1;
        ck(found, "fold: 1 << 40 exact in u64");
    }
    ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "fold: pe_write succeeds");
    check_fixups(&cg, img, "fold");
    ck(rd32(img + 0x58 + 16) == 0x1000, "fold: entry RVA = 0x1000");
}

void test_narrow(void)
{
    Codegen cg;
    const Program *p;
    Decl *list[1];
    Type *ti16 = NULL, *ti32 = NULL, *tu8 = NULL;
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 i;

    reset_pool();
    t_src = (const u8 *)NARROW_SRC;
    ti16 = test_codegen_expr_ty_prim(PR_I16);
    ti32 = test_codegen_expr_ty_prim(PR_I32);
    tu8 = test_codegen_expr_ty_prim(PR_U8);
    {
        Stmt *all[9], *l[4], *s[4];
        u32 n = 0, k;
        l[0] = st_let("let mut a", 8, 1, ti16, e_un(U_NEG, e_int(3)), 1);
        l[1] = st_let("let mut b", 8, 1, ti16, e_int(7), 1);
        l[2] = st_let("let mut q", 8, 1, ti32, e_int(0), 1);
        l[3] = st_let("let mut r", 8, 1, tu8, e_int(200), 1);
        s[0] = st_assign(e_ident("a", 0, 1),
                         e_bin(B_MUL, e_ident("a", 0, 1), e_ident("b", 0, 1)));
        s[1] = st_assign(e_ident("b", 0, 1),
                         e_bin(B_SHL, e_ident("b", 0, 1), e_int(1)));
        s[2] = st_assign(e_ident("q", 0, 1),
                         e_bin(B_DIV, e_ident("q", 0, 1), e_ident("b", 0, 1)));
        s[3] = st_assign(e_ident("r", 0, 1),
                         e_bin(B_ADD, e_ident("r", 0, 1), e_int(100)));
        for (k = 0; k < 4; k++) all[n++] = l[k];
        for (k = 0; k < 4; k++) all[n++] = s[k];
        all[n++] = st_ret(e_bin(B_ADD,
                                e_bin(B_ADD, e_cast(ti32, e_ident("a", 0, 1)),
                                      e_cast(ti32, e_ident("q", 0, 1))),
                                e_cast(ti32, e_ident("r", 0, 1))));
        list[0] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(all, n));
    }
    p = prog(list, 1);

    codegen_init(&cg, p, &target_uefi, t_src);
    if (codegen_run(&cg) != 0) { ck(0, "narrow: codegen succeeds");
        fprintf(stderr, "  narrow err: %s\n", cg.err_msg ? cg.err_msg : "?"); return; }
    text = cg.sec[SEC_TEXT].base;
    /* i16 multiply re-extends: imul ax,cx (66 0F AF C1) then movsx rax,ax */
    {
        int found_mul = 0, found_ext = 0;
        for (i = 14; i + 5 < cg.sec[SEC_TEXT].used; i++) {
            if (text[i] == 0x66 && text[i + 1] == 0x0F && text[i + 2] == 0xAF &&
                text[i + 3] == 0xC1)
                found_mul = 1;
            if (text[i] == 0x48 && text[i + 1] == 0x63)
                found_ext = 1;                      /* movsxd r64 (i32 re-ext) */
        }
        ck(found_mul, "narrow: i16 mul = imul ax,cx");
        ck(found_ext, "narrow: signed re-extension = movsxd/movsx rax");
    }
    /* i16 shift: count masked to 15 (and ecx,15 = 83 E1 0F), 66 D3 E0 shl ax,cl */
    {
        int found_mask = 0, found_sh = 0;
        for (i = 14; i + 4 < cg.sec[SEC_TEXT].used; i++) {
            if (text[i] == 0x83 && text[i + 1] == 0xE1 && text[i + 2] == 0x0F)
                found_mask = 1;
            if (text[i] == 0x66 && text[i + 1] == 0xD3 && text[i + 2] == 0xE0)
                found_sh = 1;
        }
        ck(found_mask, "narrow: shift count masked to width (and ecx,15)");
        ck(found_sh, "narrow: width-matched shift = shl ax,cl");
    }
    /* signed division: cqo (48 99) then idiv rcx (F7 F9) */
    {
        int found_cqo = 0, found_idiv = 0;
        for (i = 14; i + 3 < cg.sec[SEC_TEXT].used; i++) {
            if (text[i] == 0x48 && text[i + 1] == 0x99) found_cqo = 1;
            if (text[i] == 0xF7 && text[i + 1] == 0xF9) found_idiv = 1;
        }
        ck(found_cqo, "narrow: signed div sign-extends (cqo)");
        ck(found_idiv, "narrow: idiv rcx");
    }
    ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "narrow: pe_write succeeds");
    check_fixups(&cg, img, "narrow");
}
