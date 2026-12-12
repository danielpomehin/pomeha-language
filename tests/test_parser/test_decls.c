/* test_parser: test_decls, test_types. */

#include "suite.h"

/* ---- declarations ---- */
void test_decls(void)
{
    ck(parse("") == 0 && PR->ndecls == 0 && PR->decls == NULL,
       "decls: empty file, empty flat list");
    ck(parse("// only a comment\n") == 0 && PR->ndecls == 0,
       "decls: comment-only file");
    ck(parse("   \n\t\r  ") == 0 && PR->ndecls == 0,
       "decls: whitespace-only file");

    ck(parse("fn f() { }") == 0 && PR->ndecls == 1, "decls: one void fn");
    ck(decl(0)->kind == DE_FN && decl(0)->mut == 0, "decls: DE_FN kind, mut 0");
    ck(decl(0)->u.fn.name.len == 1 && SRC[decl(0)->u.fn.name.off] == 'f',
       "decls: fn name slice");
    ck(decl(0)->u.fn.ret == NULL && decl(0)->u.fn.nparams == 0,
       "decls: void fn has no ret and no params");
    ck(decl(0)->u.fn.body != NULL && decl(0)->u.fn.body->nstmts == 0,
       "decls: empty body block");
    ck(decl(0)->span.line == 1 && decl(0)->span.col == 1,
       "decls: fn span is the fn token");

    ck(parse("fn add(a: u64, b: u64) -> u64 { return a; }") == 0,
       "decls: fn with params and return type");
    ck(decl(0)->u.fn.nparams == 2, "decls: two params");
    ck(decl(0)->u.fn.params[0].name.len == 1 && test_parser_ty_prim(decl(0)->u.fn.params[0].ty, PR_U64),
       "decls: param a: u64");
    ck(decl(0)->u.fn.params[1].name.len == 1 && test_parser_ty_prim(decl(0)->u.fn.params[1].ty, PR_U64),
       "decls: param b: u64");
    ck(test_parser_ty_prim(decl(0)->u.fn.ret, PR_U64), "decls: ret u64");
    ck(body_of(decl(0))->nstmts == 1 && stmt(body_of(decl(0)), 0)->kind == ST_RETURN,
       "decls: body has the return");

    ck(parse("let X: u64 = 1;\nlet mut Y: u64 = 2;\n") == 0 && PR->ndecls == 2,
       "decls: two global lets in source order");
    ck(decl(0)->kind == DE_LET && decl(0)->mut == 0, "decls: global let immutable");
    ck(decl(1)->kind == DE_LET && decl(1)->mut == 1, "decls: let mut global");
    ck(test_parser_ty_prim(decl(0)->u.let.ty, PR_U64) && e_int(decl(0)->u.let.init, 1, 0),
       "decls: global let payload");
    ck(decl(0)->span.line == 1 && decl(0)->span.col == 1 &&
       decl(1)->span.line == 2 && decl(1)->span.col == 1,
       "decls: global spans are the let tokens");

    ck(parse("fn f() {} let G: u8 = 0; fn g() {}") == 0 && PR->ndecls == 3 &&
       decl(0)->kind == DE_FN && decl(1)->kind == DE_LET && decl(2)->kind == DE_FN,
       "decls: mixed items keep source order");

    ck(parse("fn if() {}") == 1, "decls: reserved word is not a name");
}

/* ---- types ---- */
void test_types(void)
{
    static const int prims[9] = { PR_BOOL, PR_I8, PR_I16, PR_I32, PR_I64,
        PR_U8, PR_U16, PR_U32, PR_U64 };
    static const char *names[9] = { "bool", "i8", "i16", "i32", "i64",
        "u8", "u16", "u32", "u64" };
    char src[256];
    char inner[32];
    int i, ok = 1;

    for (i = 0; i < 9; i++) {
        sprintf(src, "fn f(p%d: %s) {}", i, names[i]);
        sprintf(inner, "types: %s parsed", names[i]);
        if (parse(src) != 0 || !test_parser_ty_prim(decl(0)->u.fn.params[0].ty, prims[i]))
            ok = 0;
    }
    ck(ok, "types: all nine primitive type names");

    ck(test_parser_ty_ptr(type_of("*u8")) && test_parser_ty_prim(type_of("*u8")->u.inner, PR_U8),
       "types: *u8");
    ck(test_parser_ty_ptr(type_of("**u8")) && test_parser_ty_ptr(type_of("**u8")->u.inner) &&
       test_parser_ty_prim(type_of("**u8")->u.inner->u.inner, PR_U8),
       "types: **u8 nests two TY_PTR");
    ck(ty_arr(type_of("[4]u8"), 4, 0) && test_parser_ty_prim(type_of("[4]u8")->u.arr.elem, PR_U8),
       "types: [4]u8");
    ck(ty_arr(type_of("[2][3]u8"), 2, 0) &&
       ty_arr(type_of("[2][3]u8")->u.arr.elem, 3, 0) &&
       test_parser_ty_prim(type_of("[2][3]u8")->u.arr.elem->u.arr.elem, PR_U8),
       "types: [2][3]u8 composes");
    ck(test_parser_ty_ptr(type_of("*[4]u8")) && ty_arr(type_of("*[4]u8")->u.inner, 4, 0),
       "types: *[4]u8 is a pointer to array");
    ck(ty_arr(type_of("[4]*u8"), 4, 0) && test_parser_ty_ptr(type_of("[4]*u8")->u.arr.elem),
       "types: [4]*u8 is an array of pointers");
    ck(ty_arr(type_of("[0]u8"), 0, 0),
       "types: [0]u8 parses (N >= 1 is a checker rule)");
    ck(ty_arr(type_of("[18446744073709551615]u8"), 18446744073709551615ULL, 0),
       "types: u64-maximum array length");
    ck(ty_arr(type_of("[18446744073709551616]u8"), 0, 1),
       "types: overflowing length keeps int_of and wraps");

    ck(parse("let P: *bool = 0 as *bool;") == 0 && test_parser_ty_ptr(decl(0)->u.let.ty) &&
       test_parser_ty_prim(decl(0)->u.let.ty->u.inner, PR_BOOL),
       "types: pointer to bool in a global");

    /* named (struct) types parse wherever a type is written (§4.6);
       resolution is a checker rule (test_sema.c) */
    ck(parse("fn f(p: Point) {}") == 0 && decl(0)->u.fn.params[0].ty->kind == TY_NAMED &&
       decl(0)->u.fn.params[0].ty->u.name.len == 5 &&
       memcmp(SRC + decl(0)->u.fn.params[0].ty->u.name.off, "Point", 5) == 0,
       "types: named type keeps its slice");
    ck(test_parser_ty_ptr(type_of("*Point")) && type_of("*Point")->u.inner->kind == TY_NAMED,
       "types: *Point is a pointer to a named type");
    ck(ty_arr(type_of("[4]Point"), 4, 0) &&
       type_of("[4]Point")->u.arr.elem->kind == TY_NAMED,
       "types: [4]Point is an array of a named type");
    ck(parse("struct S { p: *S, pair: [2]u8 }") == 0 && PR->ndecls == 1 &&
       decl(0)->kind == DE_STRUCT && decl(0)->u.strct.nfields == 2 &&
       decl(0)->u.strct.fields[0].ty->kind == TY_PTR &&
       decl(0)->u.strct.fields[0].ty->u.inner->kind == TY_NAMED &&
       decl(0)->u.strct.fields[1].ty->kind == TY_ARRAY,
       "types: struct fields take pointer, array and named types");
}
