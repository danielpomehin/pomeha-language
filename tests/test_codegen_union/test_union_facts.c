/* test_codegen_union: test_union_facts. */

#include "suite.h"

void test_union_facts(void)
{
    Decl *dv, *dw, *dp, *ds;
    Field *fv, *fw, *fp, *fs;

    reset_pool();
    t_src = (const u8 *)UNION_FACTS_SRC;
    fv = &fields[n_fields];
    fld("a: [3]u8", 0, 1, ty_array(3, test_codegen_union_ty_prim(PR_U8)));
    fld("b: u16", 0, 1, test_codegen_union_ty_prim(PR_U16));
    dv = d_union("union V", 6, 1, fv, 2);
    fw = &fields[n_fields];
    fld("d: u32", 0, 1, test_codegen_union_ty_prim(PR_U32));
    fld("q: u16", 0, 1, test_codegen_union_ty_prim(PR_U16));
    dw = d_union("union W", 6, 1, fw, 2);
    fp = &fields[n_fields];
    fld("p: *u8", 0, 1, test_codegen_union_ty_ptr(test_codegen_union_ty_prim(PR_U8)));
    fld("b: u8", 0, 1, test_codegen_union_ty_prim(PR_U8));
    dp = d_union("union P", 6, 1, fp, 2);
    fs = &fields[n_fields];
    fld("x: u32", 0, 1, test_codegen_union_ty_prim(PR_U32));
    fld("y: u32", 0, 1, test_codegen_union_ty_prim(PR_U32));
    ds = d_struct("struct S", 7, 1, fs, 2);

    ck(cg_union_size(dv) == 4 && cg_union_align(dv) == 2,
       "ufacts: V = size 4, align 2 (ast.md §7.1 example)");
    ck(cg_union_size(dw) == 4 && cg_union_align(dw) == 4,
       "ufacts: W = size 4, align 4");
    ck(cg_union_size(dp) == 8 && cg_union_align(dp) == 8,
       "ufacts: P = size 8, align 8 (pointer member)");
    ck(cg_union_size(ds) == 0,
       "ufacts: non-union declaration reports 0");
}
