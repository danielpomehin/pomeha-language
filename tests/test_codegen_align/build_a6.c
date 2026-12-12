/* test_codegen_align: build_a6. */

#include "suite.h"

/* the seven corpus a6_composite_align declarations, shared by the local
   and the global test; the declaration prefix is byte-identical in
   ALIGN_SRC and GIMG_SRC, so the slice anchors resolve in both */
u32 build_a6(Decl **list)
{
    Type *tu8 = test_codegen_align_ty_prim(PR_U8);
    Type *tu16 = test_codegen_align_ty_prim(PR_U16);
    Type *tinner = ty_named("Inner", 0, 5);
    Type *tu = ty_named("U", 0, 1);
    Field *inf, *ouf, *arf, *uf, *wuf, *wdf, *plf;

    /* struct Inner { x: u8 }: size 1, alignment 1 */
    inf = &fields[n_fields];
    fld("x: u8", 0, 1, tu8);
    list[0] = d_struct("struct Inner", 7, 5, inf, 1);
    /* struct Outer { a: u8, i: Inner, b: u8 }: a@0, i@8, b@9; align 8;
       size 16 (the T51 rule: the composite field i aligns to 8) */
    ouf = &fields[n_fields];
    fld("a: u8", 0, 1, tu8);
    fld("i: Inner", 0, 1, tinner);
    fld("b: u8", 0, 1, tu8);
    list[1] = d_struct("struct Outer", 7, 5, ouf, 3);
    /* struct Arr { a: u8, r: [2]Inner }: a@0, r@8 (2 bytes, stride 1);
       align 8; size 16 (array of composites aligns to 8 too) */
    arf = &fields[n_fields];
    fld("struct Arr { a", 13, 1, tu8);
    fld("r: [2]Inner", 0, 1, ty_array(2, tinner));
    list[2] = d_struct("struct Arr", 7, 3, arf, 2);
    /* union U { p: u8, q: u16 }: size 2, alignment 2 */
    uf = &fields[n_fields];
    fld("p: u8", 0, 1, tu8);
    fld("q: u16", 0, 1, tu16);
    list[3] = d_union("union U", 6, 1, uf, 2);
    /* struct WithU { a: u8, u: U }: a@0, u@8; align 8; size 16 (a union
       field aligns to 8 like any composite field) */
    wuf = &fields[n_fields];
    fld("struct WithU { a", 15, 1, tu8);
    fld("u: U", 0, 1, tu);
    list[4] = d_struct("struct WithU", 7, 5, wuf, 2);
    /* union Wide { i: Inner, b: u8 }: the composite member forces
       alignment 8; size 1 rounded up to 8 (the §4.7 member rule) */
    wdf = &fields[n_fields];
    fld("union Wide { i: Inner", 13, 1, tinner);
    fld("union Wide { i: Inner, b", 23, 1, tu8);
    list[5] = d_union("union Wide", 6, 4, wdf, 2);
    /* struct Plain { a: u8, b: u16 }: primitives keep natural alignment:
       b@2; size 4 (the negative control of the corpus) */
    plf = &fields[n_fields];
    fld("struct Plain { a", 15, 1, tu8);
    fld("b: u16", 0, 1, tu16);
    list[6] = d_struct("struct Plain", 7, 5, plf, 2);
    return 7;
}
