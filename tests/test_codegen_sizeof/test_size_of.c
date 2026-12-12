/* test_codegen_sizeof: test_size_of. */

#include "suite.h"

void test_size_of(void)
{
    Codegen cg;
    const Program *p;
    Type *tu8 = NULL, *ti8 = NULL, *tb = NULL, *ti16 = NULL, *tu16 = NULL;
    Type *tu32 = NULL, *ti64 = NULL, *tu64 = NULL, *ti32 = NULL;
    Type *tpt = NULL, *tpad = NULL, *tin = NULL, *tout = NULL;
    Type *tv = NULL, *tcell = NULL;
    Decl *list[7];
    u8 *img = NULL;
    u64 imgsize = 0;
    const char *msg = NULL;
    const u8 *text;
    u32 t;

    /* expected folded value of every let, in statement order (§8.8 table
       and examples; Pad is the §4.6 struct, V and Cell the §4.7 unions,
       Out the nested composite with a struct field, an array field and a
       pointer field) */
    static const struct { const char *what; u32 v; } sof[19] = {
        { "size_of(u8)", 1 },
        { "size_of(i8)", 1 },
        { "size_of(bool)", 1 },
        { "size_of(i16)", 2 },
        { "size_of(u32)", 4 },
        { "size_of(i64)", 8 },
        { "size_of(*u8)", 8 },
        { "size_of(**u8)", 8 },
        { "size_of(*Pt)", 8 },
        { "size_of([4]u8)", 4 },
        { "size_of([2][3]u8)", 6 },
        { "size_of([10]Pt)", 80 },
        { "size_of(Pad)", 12 },
        { "size_of(Out)", 40 },
        { "size_of(V)", 4 },
        { "size_of(Cell)", 8 },
        { "size_of(Pad) + size_of(V)", 16 },
        { "size_of([2][3]u8) * 3", 18 },
        { "size_of(Out) as u32", 40 }
    };

    reset_pool();
    t_src = (const u8 *)SOF_SRC;
    tu8 = test_codegen_sizeof_ty_prim(PR_U8);
    ti8 = test_codegen_sizeof_ty_prim(PR_I8);
    tb = test_codegen_sizeof_ty_prim(PR_BOOL);
    ti16 = test_codegen_sizeof_ty_prim(PR_I16);
    tu16 = test_codegen_sizeof_ty_prim(PR_U16);
    tu32 = test_codegen_sizeof_ty_prim(PR_U32);
    ti64 = test_codegen_sizeof_ty_prim(PR_I64);
    tu64 = test_codegen_sizeof_ty_prim(PR_U64);
    ti32 = test_codegen_sizeof_ty_prim(PR_I32);
    tpt = ty_named("Pt", 0, 2);
    tpad = ty_named("Pad", 0, 3);
    tin = ty_named("In", 0, 2);
    tout = ty_named("Out", 0, 3);
    tv = ty_named("V", 0, 1);
    tcell = ty_named("Cell", 0, 4);

    /* struct Pt { x: u32, y: u32 }: x@0, y@4, size 8 (stride of [10]Pt) */
    {
        Field *pf = &fields[n_fields];
        fld("x: u32", 0, 1, tu32);
        fld("y: u32", 0, 1, tu32);
        list[0] = d_struct("struct Pt", 7, 2, pf, 2);
    }
    /* struct Pad { a: u8, b: u32, c: u16 }: a@0, b@4, c@8, align 4, size 12
       (the §4.6 example, padding bytes 9-11 included) */
    {
        Field *df = &fields[n_fields];
        fld("a: u8", 0, 1, tu8);
        fld("b: u32", 0, 1, tu32);
        fld("c: u16", 0, 1, tu16);
        list[1] = d_struct("struct Pad", 7, 3, df, 3);
    }
    /* struct In { v: u64 }: size 8, align 8 */
    {
        Field *nf = &fields[n_fields];
        fld("v: u64", 0, 1, tu64);
        list[2] = d_struct("struct In", 7, 2, nf, 1);
    }
    /* struct Out { tag: u8, in: In, rows: [2]In, next: *Out }: tag@0,
       in@8, rows@16, next@32; align 8; size 40 (§8.8 Outer case) */
    {
        Field *of = &fields[n_fields];
        fld("tag: u8", 0, 3, tu8);
        fld("in: In", 0, 2, tin);
        fld("rows: [2]In", 0, 4, ty_array(2, tin));
        fld("next: *Out", 0, 4, test_codegen_sizeof_ty_ptr(tout));
        list[3] = d_struct("struct Out", 7, 3, of, 4);
    }
    /* union V { a: [3]u8, b: u16 }: align 2, size 4, byte 3 padding
       (the §4.7 example) */
    {
        Field *vf = &fields[n_fields];
        fld("a: [3]u8", 0, 1, ty_array(3, tu8));
        fld("b: u16", 0, 1, tu16);
        list[4] = d_union("union V", 6, 1, vf, 2);
    }
    /* union Cell { whole: u64, byte: u8, halves: [2]u32 }: align 8, size 8 */
    {
        Field *cf = &fields[n_fields];
        fld("whole: u64", 0, 5, tu64);
        fld("byte: u8", 0, 4, tu8);
        fld("halves: [2]u32", 0, 6, ty_array(2, tu32));
        list[5] = d_union("union Cell", 6, 4, cf, 3);
    }
    /* fn main: one u64 (u32 for the cast) let per §8.8 case, then the
       three fold-leaf combinations, then return 0 */
    {
        Stmt *l[20], *r;
        l[0] = st_let("let a", 4, 1, tu64, e_size_of(tu8), 0);
        l[1] = st_let("let b", 4, 1, tu64, e_size_of(ti8), 0);
        l[2] = st_let("let c", 4, 1, tu64, e_size_of(tb), 0);
        l[3] = st_let("let d", 4, 1, tu64, e_size_of(ti16), 0);
        l[4] = st_let("let e", 4, 1, tu64, e_size_of(tu32), 0);
        l[5] = st_let("let f", 4, 1, tu64, e_size_of(ti64), 0);
        l[6] = st_let("let g", 4, 1, tu64, e_size_of(test_codegen_sizeof_ty_ptr(tu8)), 0);
        l[7] = st_let("let h", 4, 1, tu64, e_size_of(test_codegen_sizeof_ty_ptr(test_codegen_sizeof_ty_ptr(tu8))), 0);
        l[8] = st_let("let i", 4, 1, tu64, e_size_of(test_codegen_sizeof_ty_ptr(tpt)), 0);
        l[9] = st_let("let j", 4, 1, tu64, e_size_of(ty_array(4, tu8)), 0);
        l[10] = st_let("let k", 4, 1, tu64,
                       e_size_of(ty_array(2, ty_array(3, tu8))), 0);
        l[11] = st_let("let l", 4, 1, tu64, e_size_of(ty_array(10, tpt)), 0);
        l[12] = st_let("let m", 4, 1, tu64, e_size_of(tpad), 0);
        l[13] = st_let("let n", 4, 1, tu64, e_size_of(tout), 0);
        l[14] = st_let("let o", 4, 1, tu64, e_size_of(tv), 0);
        l[15] = st_let("let p", 4, 1, tu64, e_size_of(tcell), 0);
        l[16] = st_let("let q", 4, 1, tu64,
                       e_bin(B_ADD, e_size_of(tpad), e_size_of(tv)), 0);
        l[17] = st_let("let r", 4, 1, tu64,
                       e_bin(B_MUL, e_size_of(ty_array(2, ty_array(3, tu8))),
                             e_int(3)), 0);
        l[18] = st_let("let s", 4, 1, tu32, e_cast(tu32, e_size_of(tout)), 0);
        r = st_ret(e_int(0));
        l[19] = r;
        list[6] = d_fn("fn main", 3, 4, ti32, NULL, 0, blk(l, 20));
    }
    p = prog(list, 7);

    for (t = 0; t < 2; t++) {
        char tag[16];
        u32 k, pos;

        sprintf(tag, "sof %s", t ? "linux" : "uefi");
        codegen_init(&cg, p, t ? &target_linux : &target_uefi, t_src);
        if (codegen_run(&cg) != 0) {
            ck(0, "sof: codegen succeeds");
            fprintf(stderr, "  %s err: %s\n", tag,
                    cg.err_msg ? cg.err_msg : "?");
            return;
        }
        ck(cg.nlabels == 2, "sof: 2 labels (start, main)");
        ck(cg.nfixups == 1 && cg.fixups[0].kind == FX_REL32_BR &&
           cg.fixups[0].label == 1, "sof: only the stub call fixup");
        ck(cg.sec[SEC_RODATA].used == 0 && cg.sec[SEC_DATA].used == 0,
           "sof: no globals, empty .rodata/.data");

        /* each folded §8.8 value reaches RAX exactly once, in statement
           order: the scan resumes past every match, so a wrong or missing
           fold for any operand class breaks the sequence */
        text = cg.sec[SEC_TEXT].base;
        pos = 0;
        for (k = 0; k < 19; k++) {
            u8 pat[5];
            char name[96];
            int o;
            pat[0] = 0xB8;
            pat[1] = (u8)sof[k].v;
            pat[2] = 0;
            pat[3] = 0;
            pat[4] = 0;
            o = find_bytes(text + pos, (u32)cg.sec[SEC_TEXT].used - pos,
                           pat, 5);
            sprintf(name, "sof: %s = %u, folded and in order",
                    sof[k].what, sof[k].v);
            ck(o >= 0, name);
            if (o < 0) break;
            pos += (u32)o + 5;
        }

        if (t == 0) {
            ck(pe_write(&cg, &img, &imgsize, &msg) == 0,
               "sof: pe_write succeeds");
            if (msg) ck(0, msg);
            check_fixups(&cg, img, "sof");
        }
    }
}
