/* test_codegen_expr: test_rich. */

#include "suite.h"

void test_rich(void)
{
    Codegen cg;
    const Program *p;
    Type *tu64 = NULL, *tu8 = NULL, *ti32 = NULL, *tpu8 = NULL, *ttbl = NULL;
    Decl *list[4];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 t_off;

    reset_pool();
    t_src = (const u8 *)RICH_SRC;
    tu64 = test_codegen_expr_ty_prim(PR_U64);
    tu8 = test_codegen_expr_ty_prim(PR_U8);
    ti32 = test_codegen_expr_ty_prim(PR_I32);
    ttbl = ty_array(4, tu8);
    tpu8 = test_codegen_expr_ty_ptr(ttbl);

    /* fn add2(x: u64, y: u64) -> u64 { ... } */
    {
        Param *pl = &params[n_params];
        params[n_params++] = (Param){ sl("(x:", 1, 1), tu64 };
        params[n_params++] = (Param){ sl(", y:", 2, 1), tu64 };
        {
            Stmt *l1 = st_let("let lo", 4, 2, tu8, e_cast(tu8, e_ident("(x:", 1, 1)), 0);
            Stmt *l2 = st_let("let hi", 4, 2, tu8, e_cast(tu8, e_ident(", y:", 2, 1)), 0);
            Expr *sum = e_bin(B_ADD,
                              e_bin(B_ADD, e_cast(tu64, e_ident("lo", 0, 2)),
                                    e_cast(tu64, e_ident("hi", 0, 2))),
                              e_int(1));
            Stmt *r = st_ret(sum);
            Stmt *lst[3];
            lst[0] = l1; lst[1] = l2; lst[2] = r;
            list[0] = d_fn("fn add2", 3, 4, tu64, pl, 2, blk(lst, 3));
        }
    }
    /* fn main() -> i32 { ... } */
    {
        Expr *a0 = e_int(2), *a1 = e_int(40);
        Expr *args[2];
        args[0] = a0; args[1] = a1;
        {
            Stmt *s0 = st_assign(e_ident("COUNT", 0, 5),
                                 e_call("add2(", 0, 4, args, 2));
            Stmt *s1 = st_let("let q", 4, 1, tpu8,
                              e_un(U_ADDR, e_ident("&TBL", 1, 3)), 0);
            Stmt *s2 = st_assign(e_index(e_un(U_DEREF, e_ident("q", 0, 1)),
                                         e_int(1)), e_int(9));
            Stmt *s3 = st_if(e_bin(B_NE, e_ident("COUNT", 0, 5), e_int(43)),
                             blk(NULL, 0), NULL);
            {
                Stmt *r1 = st_ret(e_int(1));
                /* put the return INTO the then-block */
                s3->u.ifsel.then_blk = blk(&r1, 1);
            }
            Stmt *r0 = st_ret(e_int(0));
            Stmt *lst[5];
            lst[0] = s0; lst[1] = s1; lst[2] = s2; lst[3] = s3; lst[4] = r0;
            list[1] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 5));
        }
    }
    /* globals after the functions: order is irrelevant (syntax.md §2) */
    list[2] = d_let("COUNT", 0, 5, tu64, e_int(7), 1);
    {
        Expr *e1 = e_int(1), *e2 = e_int(2), *e3 = e_int(3), *e4 = e_int(4);
        Expr *els[4];
        els[0] = e1; els[1] = e2; els[2] = e3; els[3] = e4;
        list[3] = d_let("TBL", 0, 3, ttbl, e_array(els, 4), 0);
    }
    p = prog(list, 4);

    codegen_init(&cg, p, &target_uefi, t_src);
    if (codegen_run(&cg) != 0) { ck(0, "rich: codegen succeeds");
        fprintf(stderr, "  rich err: %s\n", cg.err_msg ? cg.err_msg : "?"); return; }
    ck(cg.nlabels == 7, "rich: 7 labels (start, 2 fns, 2 globals, 2 branch)");
        ck(cg.nfixups == 6, "rich: 6 fixups (2 calls, 3 RIP globals, 1 branch)");
    ck(cg.fixups[0].kind == FX_REL32_BR && cg.fixups[0].label == 2,
       "rich: stub calls main");
    /* .data: COUNT = 7; .rodata: TBL = 1 2 3 4 */
    ck(cg.sec[SEC_DATA].used == 8 && cg.sec[SEC_DATA].base[0] == 7,
       "rich: .data holds COUNT = 7");
    ck(cg.sec[SEC_RODATA].used == 4 && cg.sec[SEC_RODATA].base[0] == 1 &&
       cg.sec[SEC_RODATA].base[1] == 2 && cg.sec[SEC_RODATA].base[2] == 3 &&
       cg.sec[SEC_RODATA].base[3] == 4, "rich: .rodata holds TBL = 1 2 3 4");

    /* add2 prologue: frame = 32 locals + 24 temps -> F = 56 (8 mod 16) */
    text = cg.sec[SEC_TEXT].base;
    t_off = 14;                            /* after the entry stub */
    ck(byte_at(text, t_off, 0x48) && byte_at(text, t_off + 1, 0x83) &&
       byte_at(text, t_off + 2, 0xEC) && byte_at(text, t_off + 3, 0x58),
       "rich: add2 sub rsp,88");
    ck(byte_at(text, t_off + 4, 0x48) && byte_at(text, t_off + 5, 0x89) &&
       byte_at(text, t_off + 6, 0x4C) && byte_at(text, t_off + 7, 0x24) &&
       byte_at(text, t_off + 8, 0x00),
       "rich: add2 spills x = mov [rsp],rcx");
    ck(byte_at(text, t_off + 9, 0x48) && byte_at(text, t_off + 10, 0x89) &&
       byte_at(text, t_off + 11, 0x54) && byte_at(text, t_off + 12, 0x24) &&
       byte_at(text, t_off + 13, 0x08),
       "rich: add2 spills y = mov [rsp+8],rdx");
    /* narrow canonical forms and loads, located by pattern */
    {
        u32 i;
        int found_zx = 0, found_ld = 0, found_imm = 0;
        for (i = 0; i + 6 < cg.sec[SEC_TEXT].used; i++) {
            if (text[i] == 0x48 && text[i + 1] == 0x0F && text[i + 2] == 0xB6 &&
                text[i + 3] == 0xC0)
                found_zx = 1;                       /* movzx rax, al */
            if (text[i] == 0x48 && text[i + 1] == 0x0F && text[i + 2] == 0xB6 &&
                text[i + 3] == 0x44 && text[i + 4] == 0x24 && text[i + 5] == 0x10)
                found_ld = 1;                       /* movzx rax, byte [rsp+16] */
            if (text[i] == 0xB9 && text[i + 1] == 0x01 && text[i + 2] == 0 &&
                text[i + 3] == 0 && text[i + 4] == 0)
                found_imm = 1;                      /* mov ecx,1 (pure literal) */
        }
        ck(found_zx, "rich: x as u8 = movzx rax,al");
        ck(found_ld, "rich: lo load = movzx rax,byte [rsp+16]");
        ck(found_imm, "rich: pure literal 1 = mov ecx,1");
    }

    ck(pe_write(&cg, &img, &imgsize, &msg) == 0, "rich: pe_write succeeds");
    if (msg) ck(0, msg);
    check_fixups(&cg, img, "rich");
    ck(rd16(img + 0x46) == 3, "rich: still 3 sections (no ABS64 in v0.1)");
    ck(rd32(img + 0x58 + 8) == 0x400, "rich: SizeOfInitializedData = rodata+data");
    ck(rd32(img + 0x148 + 80 + 12) ==
       t_rva_of(&cg, SEC_DATA), "rich: .data RVA matches layout");
    /* COUNT's byte image lives at the start of .data */
    {
        u32 data_off = 0x200;
        SecId s;
        for (s = SEC_TEXT; s < SEC_DATA; s++)
            data_off += (((u32)cg.sec[s].used + 0x1FFu) & ~0x1FFu);
        ck(img[data_off] == 7 && img[data_off + 1] == 0,
           "rich: COUNT image in the .data raw bytes");
    }
}
