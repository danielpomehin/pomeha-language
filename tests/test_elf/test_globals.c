/* test_elf: test_globals, test_abs64, expect_err, test_errors. */

#include "suite.h"

void test_globals(void)
{
    Codegen cg;
    const Program *p;
    Type *tu64 = NULL, *tu8 = NULL, *ti32 = NULL, *ttbl = NULL, *tpu8 = NULL;
    Decl *list[4];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *ph;
    u32 i, nbr = 0, nrip = 0, nabs = 0;
    u64 ro_off, data_off;

    reset_pool();
    t_src = (const u8 *)GLB_SRC;
    tu64 = test_elf_ty_prim(PR_U64);
    tu8 = test_elf_ty_prim(PR_U8);
    ti32 = test_elf_ty_prim(PR_I32);
    ttbl = ty_array(4, tu8);
    tpu8 = test_elf_ty_ptr(ttbl);

    /* fn add2(x: u64, y: u64) -> u64 { return x + y; } */
    {
        Param *pl = &params[n_params];
        params[n_params++] = (Param){ sl("(x:", 1, 1), tu64 };
        params[n_params++] = (Param){ sl(", y:", 2, 1), tu64 };
        Stmt *r = st_ret(e_bin(B_ADD, e_ident("(x:", 1, 1),
                                      e_ident(", y:", 2, 1)));
        list[0] = d_fn("fn add2", 3, 4, tu64, pl, 2, blk(&r, 1));
    }
    /* fn main() -> i32 { ... } (same body shape as test_codegen rich) */
    {
        Expr *a0 = e_int(2), *a1 = e_int(40);
        Expr *args[2];
        args[0] = a0; args[1] = a1;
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
            s3->u.ifsel.then_blk = blk(&r1, 1);
        }
        Stmt *r0 = st_ret(e_int(0));
        Stmt *lst[5];
        lst[0] = s0; lst[1] = s1; lst[2] = s2; lst[3] = s3; lst[4] = r0;
        list[1] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(lst, 5));
    }
    /* globals after the functions: COUNT then TBL (source order) */
    list[2] = d_let("COUNT", 0, 5, tu64, e_int(7), 1);
    {
        Expr *e1 = e_int(1), *e2 = e_int(2), *e3 = e_int(3), *e4 = e_int(4);
        Expr *els[4];
        els[0] = e1; els[1] = e2; els[2] = e3; els[3] = e4;
        list[3] = d_let("TBL", 0, 3, ttbl, e_array(els, 4), 0);
    }
    p = prog(list, 4);

    codegen_init(&cg, p, &target_linux, t_src);
    if (codegen_run(&cg) != 0) { ck(0, "glb: codegen succeeds");
        fprintf(stderr, "  glb err: %s\n", cg.err_msg ? cg.err_msg : "?"); return; }
    ck(cg.nlabels == 7, "glb: 7 labels (start, 2 fns, 2 globals, 2 branch)");
    ck(cg.nfixups == 6, "glb: 6 fixups (2 calls, 3 RIP globals, 1 branch)");
    ck(cg.fixups[0].kind == FX_REL32_BR && cg.fixups[0].label == 2,
       "glb: stub calls main");
    for (i = 0; i < cg.nfixups; i++) {
        if (cg.fixups[i].kind == FX_REL32_BR) nbr++;
        else if (cg.fixups[i].kind == FX_REL32_RIP) nrip++;
        else nabs++;
    }
    ck(nbr == 3 && nrip == 3 && nabs == 0,
       "glb: no ABS64 in v0.1, kinds split 3 BR / 3 RIP");
    ck(cg.sec[SEC_DATA].used == 8 && cg.sec[SEC_DATA].base[0] == 7,
       "glb: .data holds COUNT = 7");
    ck(cg.sec[SEC_RODATA].used == 4 && cg.sec[SEC_RODATA].base[0] == 1 &&
       cg.sec[SEC_RODATA].base[1] == 2 && cg.sec[SEC_RODATA].base[2] == 3 &&
       cg.sec[SEC_RODATA].base[3] == 4, "glb: .rodata holds TBL = 1 2 3 4");

    ck(elf_write(&cg, &img, &imgsize, &msg) == 0, "glb: elf_write succeeds");
    if (msg) ck(0, msg);

    /* phdr1 now covers header page + .text + .rodata contiguously */
    ph = img + 64;
    ck(rd64(ph + 32) == T_SEG_ALIGN + cg.sec[SEC_TEXT].used +
       cg.sec[SEC_RODATA].used, "glb: ph1 filesz covers .text + .rodata");
    /* phdr2 covers .data exactly */
    ph += 56;
    ck(rd32(ph + 4) == 6, "glb: ph2 flags R+W");
    ck(rd64(ph + 8) == t_doff(&cg), "glb: ph2 offset at the next boundary");
    ck(rd64(ph + 16) == T_BASE + t_doff(&cg), "glb: ph2 vaddr follows");
    ck(rd64(ph + 32) == 8 && rd64(ph + 40) == 8, "glb: ph2 filesz/memsz = 8");
    ck(rd64(ph + 48) == T_SEG_ALIGN, "glb: ph2 align 0x1000");

    /* section bytes at the §7.1 offsets: TBL in R+X, COUNT in R+W */
    ro_off = t_va_of(&cg, SEC_RODATA) - T_BASE;
    data_off = t_doff(&cg);
    ck(img[ro_off] == 1 && img[ro_off + 1] == 2 && img[ro_off + 2] == 3 &&
       img[ro_off + 3] == 4, "glb: TBL image at its computed file offset");
    ck(img[data_off] == 7 && img[data_off + 1] == 0 && img[data_off + 7] == 0,
       "glb: COUNT image at its computed file offset");
    ck(img[data_off - 1] == 0, "glb: segment gap zeroed");

    check_fixups(&cg, img, "glb");
    ck(imgsize == t_doff(&cg) + cg.sec[SEC_DATA].used,
       "glb: image size = .data segment end");
}

/* ---- ABS64: on Linux it resolves statically to the fixed 0x400000 base
   (backend.md §3.3, §7.1) and produces no relocation table. v0.1 cannot
   produce an ABS64 fixup naturally (no function/data pointers), so the
   test rewrites the stub call fixup in place to exercise the patch value
   and the addend fold. ---- */
void test_abs64(void)
{
    Codegen cg;
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    u64 site_va, target_va;
    const u8 *site;

    run_min(&cg);
    if (cg.err) return;
    cg.fixups[0].kind = FX_ABS64;
    cg.fixups[0].addend = 16;
    ck(elf_write(&cg, &img, &imgsize, &msg) == 0, "abs64: elf_write succeeds");
    if (msg) ck(0, msg);
    site_va = t_va_of(&cg, (SecId)cg.fixups[0].sec) + cg.fixups[0].off;
    target_va = t_va_of(&cg, (SecId)cg.labels[cg.fixups[0].label].sec) +
                cg.labels[cg.fixups[0].label].off;
    site = img + (site_va - T_BASE);
    ck(rd64(site) == target_va + 16,
       "abs64: static value = target vaddr + addend at the fixed base");
    ck(rd16(img + 56) == 3, "abs64: still exactly three phdrs");
    ck(rd64(img + 40) == 0, "abs64: e_shoff still 0, no tables added");
    ck(img[64 + 3 * 56] == 0, "abs64: no fourth program header");
}

/* ---- errors: anything section 7 does not define fails explicitly ---- */
void expect_err(Codegen *cg, const char *want, const char *tag)
{
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    char name[96];
    sprintf(name, "%s: elf_write fails", tag);
    ck(elf_write(cg, &img, &imgsize, &msg) == 1, name);
    sprintf(name, "%s: message is \"%s\"", tag, want);
    ck(msg && strcmp(msg, want) == 0, name);
    ck(img == NULL, "err: no image returned");
}

void test_errors(void)
{
    Codegen cg;

    /* a label the writer cannot resolve: §7 defines no symbols */
    run_min(&cg);
    if (!cg.err) {
        cg.labels[1].defined = 0;
        expect_err(&cg, "undefined label at patch time", "undef");
    }

    /* a section beyond the u32 offset space of the layout */
    run_min(&cg);
    if (!cg.err) {
        cg.sec[SEC_TEXT].used = 0xFFFFF000;
        expect_err(&cg, "section too large", "bigsec");
    }

    /* a section beyond the writer's static image block */
    run_min(&cg);
    if (!cg.err) {
        cg.sec[SEC_TEXT].used = 0x8000000;         /* 128 MiB > 64 MiB */
        expect_err(&cg, "image too large", "bigimg");
    }

    /* codegen already failed: the writer refuses the input */
    run_min(&cg);
    if (!cg.err) {
        cg.err = 1;
        expect_err(&cg, "codegen failed", "cgerr");
    }
}
