/* test_parser_union: test_union_tokens, test_union_decls, test_union_members, test_union_type_refs, test_union_literals. */

#include "suite.h"

/* ---- the union keyword: TK_UNION per src/lexer.h ---- */
void test_union_tokens(void)
{
    static const char *US = "union U { a: u8 }";
    static const char *SS = "struct S { a: u8 }";
    Lexer lx;
    Token tk;

    lexer_init(&lx, 0, (const u8 *)US, (u32)strlen(US));
    ck(lexer_next(&lx, &tk) == 0 && tk.kind == TK_UNION,
       "tokens: 'union' is TK_UNION");
    ck(lexer_next(&lx, &tk) == 0 && tk.kind == TK_IDENT &&
       tk.v.name.len == 1 && US[tk.v.name.off] == 'U',
       "tokens: the union name is an identifier");

    lexer_init(&lx, 0, (const u8 *)SS, (u32)strlen(SS));
    ck(lexer_next(&lx, &tk) == 0 && tk.kind == TK_STRUCT,
       "tokens: 'struct' stays TK_STRUCT");
}

/* ---- union declarations (docs/ast.md §7.1: DE_STRUCT with is_union) ---- */
void test_union_decls(void)
{
    const Decl *d;

    ck(parse("union Cell { v: u8, p: *u8 }") == 0 && PR->ndecls == 1,
       "union decl: one item");
    d = decl(0);
    ck(d->kind == DE_STRUCT && d->mut == 0 && d->is_union == 1,
       "union decl: DE_STRUCT kind with is_union set");
    ck(sl_eq(d->u.strct.name, "Cell"), "union decl: name slice");
    ck(d->u.strct.nfields == 2 &&
       sl_eq(d->u.strct.fields[0].name, "v") &&
       test_parser_union_ty_prim(d->u.strct.fields[0].ty, PR_U8) &&
       sl_eq(d->u.strct.fields[1].name, "p") &&
       test_parser_union_ty_ptr(d->u.strct.fields[1].ty) &&
       test_parser_union_ty_prim(d->u.strct.fields[1].ty->u.inner, PR_U8),
       "union decl: member names and types in order");
    ck(d->span.line == 1 && d->span.col == 1,
       "union decl: span is the union token");

    ck(parse("union One { a: bool }") == 0 &&
       decl(0)->u.strct.nfields == 1 &&
       test_parser_union_ty_prim(decl(0)->u.strct.fields[0].ty, PR_BOOL),
       "union decl: single bool member");

    ck(parse("union Cell {\n    v: u8,\n    p: *u8\n}") == 0 &&
       decl(0)->u.strct.nfields == 2,
       "union decl: members across lines");

    /* struct and union share DE_STRUCT; the flag records the keyword */
    ck(parse("struct S { a: u8 }\nunion U { b: u8 }") == 0 && PR->ndecls == 2 &&
       decl(0)->kind == DE_STRUCT && decl(0)->is_union == 0 &&
       decl(1)->kind == DE_STRUCT && decl(1)->is_union == 1,
       "union decl: is_union separates the struct and union readings");
    ck(decl(1)->span.line == sl(SRC, "union U") &&
       decl(1)->span.col == sc(SRC, "union U"),
       "union decl: second item spans its union token");

    ck(parse("fn f() {} union U { a: u8 } let G: u8 = 0;") == 0 &&
       PR->ndecls == 3 && decl(0)->kind == DE_FN && decl(0)->is_union == 0 &&
       decl(1)->kind == DE_STRUCT && decl(1)->is_union == 1 &&
       decl(2)->kind == DE_LET && decl(2)->is_union == 0,
       "union decl: mixed items keep source order, flag only on DE_STRUCT");

    ck(parse("union A { x: u8 }\nunion B { y: *A }") == 0 && PR->ndecls == 2 &&
       decl(0)->is_union == 1 && decl(1)->is_union == 1 &&
       sl_eq(decl(0)->u.strct.name, "A") && sl_eq(decl(1)->u.strct.name, "B"),
       "union decl: two unions in source order");
}

/* ---- union member types: primitive, pointer, array, nested (§7.1) ---- */
void test_union_members(void)
{
    const Decl *d;

    ck(parse("struct Pair { lo: u8, hi: u8 }\n"
             "union Cell { raw: u8, ptr: *Pair, self: *Cell, "
             "bytes: [3]u8, pair: Pair }") == 0 && PR->ndecls == 2,
       "union members: all type shapes parse");
    d = decl(1);
    ck(d->is_union == 1 && d->u.strct.nfields == 5,
       "union members: five members in order");
    ck(test_parser_union_ty_prim(d->u.strct.fields[0].ty, PR_U8),
       "union members: primitive member");
    ck(test_parser_union_ty_ptr(d->u.strct.fields[1].ty) &&
       ty_named(d->u.strct.fields[1].ty->u.inner),
       "union members: pointer to struct member");
    ck(test_parser_union_ty_ptr(d->u.strct.fields[2].ty) &&
       ty_named(d->u.strct.fields[2].ty->u.inner),
       "union members: pointer to the union itself");
    ck(ty_arr(d->u.strct.fields[3].ty, 3, 0) &&
       test_parser_union_ty_prim(d->u.strct.fields[3].ty->u.arr.elem, PR_U8),
       "union members: array member");
    ck(ty_named(d->u.strct.fields[4].ty),
       "union members: nested struct member");

    ck(parse("union A { x: u8 }\nunion B { a: A, arr: [4]A }") == 0 &&
       PR->ndecls == 2 && ty_named(decl(1)->u.strct.fields[0].ty) &&
       ty_arr(decl(1)->u.strct.fields[1].ty, 4, 0) &&
       ty_named(decl(1)->u.strct.fields[1].ty->u.arr.elem),
       "union members: nested union member and array of union members");

    ck(parse("union U { p: *U }") == 0 && decl(0)->u.strct.nfields == 1 &&
       test_parser_union_ty_ptr(decl(0)->u.strct.fields[0].ty),
       "union members: self-reference through a pointer parses");
}

/* ---- union type references: TY_NAMED wherever a type is written (§7.1) ---- */
void test_union_type_refs(void)
{
    ck(parse("fn f(c: Cell) {}") == 0 &&
       ty_named(decl(0)->u.fn.params[0].ty) &&
       sl_eq(decl(0)->u.fn.params[0].ty->u.name, "Cell"),
       "union type: parameter position");

    ck(test_parser_union_ty_ptr(type_of("*Cell")) && ty_named(type_of("*Cell")->u.inner),
       "union type: pointer to a union");
    ck(ty_arr(type_of("[4]Cell"), 4, 0) &&
       ty_named(type_of("[4]Cell")->u.arr.elem),
       "union type: array of unions");

    ck(parse("let c: Cell = { v: 1 };") == 0 &&
       ty_named(decl(0)->u.let.ty) && e_struct(decl(0)->u.let.init, 1),
       "union type: global binding position");

    ck(parse("struct S { c: Cell, cs: [2]Cell }") == 0 &&
       ty_named(decl(0)->u.strct.fields[0].ty) &&
       ty_arr(decl(0)->u.strct.fields[1].ty, 2, 0) &&
       ty_named(decl(0)->u.strct.fields[1].ty->u.arr.elem),
       "union type: struct field positions");

    ck(parse("union Outer { in: Cell }") == 0 &&
       ty_named(decl(0)->u.strct.fields[0].ty),
       "union type: union member position");

    /* the node records the written identifier only; which declaration it
       binds to is a checker fact (docs/ast.md §7.1) */
    ck(parse("fn f(x: NoSuch) {}") == 0 &&
       sl_eq(decl(0)->u.fn.params[0].ty->u.name, "NoSuch"),
       "union type: unresolved name parses the same way");
}

/* ---- union literals: EX_STRUCT_LIT + FieldInit, stored as written (§7.1) ---- */
void test_union_literals(void)
{
    const Stmt *s;

    {
        static char buf[256];
        sprintf(buf, "fn f() { let c: Cell = { v: 1 }; }");
        ck(parse(buf) == 0, "union lit: initializer parses");
        s = stmt(body_of(decl(0)), 0);
        ck(s->kind == ST_LET && e_struct(s->u.let.init, 1),
           "union lit: EX_STRUCT_LIT with one entry");
        ck(sl_eq(s->u.let.init->u.slit.inits[0].name, "v") &&
           e_int(s->u.let.init->u.slit.inits[0].val, 1, 0),
           "union lit: member selector and value");
        ck(s->u.let.init->span.line == sl(SRC, "{ v: 1 }") &&
           s->u.let.init->span.col == sc(SRC, "{ v: 1 }"),
           "union lit: span is the '{' token");
    }

    /* the counts are checker rules: 0 and above 1 parse and are stored */
    ck(parse("fn f() { let c: Cell = { }; }") == 0 &&
       stmt(body_of(decl(0)), 0)->u.let.init->u.slit.ninits == 0 &&
       stmt(body_of(decl(0)), 0)->u.let.init->u.slit.inits == NULL,
       "union lit: empty form parses with 0 entries (checker rejects)");
    ck(parse("fn f() { let c: Cell = { a: 1, b: 2 }; }") == 0 &&
       stmt(body_of(decl(0)), 0)->u.let.init->u.slit.ninits == 2,
       "union lit: two entries parse (checker rejects)");

    ck(parse("let C: Cell = { v: 1 };") == 0 &&
       e_struct(decl(0)->u.let.init, 1),
       "union lit: global constant initializer parses");
    ck(parse("let A: [2]Cell = [{ v: 1 }, { v: 2 }];") == 0 &&
       e_arr(decl(0)->u.let.init, 2) &&
       e_struct(&decl(0)->u.let.init->u.arr.elems[1], 1),
       "union lit: array of unions as a constant initializer");
    ck(parse("let G: S = { c: { v: 1 } };") == 0 &&
       e_struct(decl(0)->u.let.init, 1) &&
       e_struct(decl(0)->u.let.init->u.slit.inits[0].val, 1),
       "union lit: nested constant initializer parses");

    ck(parse("fn f() { let c: Cell = { b: true }; }") == 0 &&
       e_bool(stmt(body_of(decl(0)), 0)->u.let.init->u.slit.inits[0].val, 1),
       "union lit: bool member value");

    ck(parse("fn f() { let a: [2]Cell = [{ v: 1 }, { v: 2 }]; }") == 0 &&
       e_arr(stmt(body_of(decl(0)), 0)->u.let.init, 2) &&
       e_struct(&stmt(body_of(decl(0)), 0)->u.let.init->u.arr.elems[1], 1),
       "union lit: array literal of union literals");

    ck(parse("fn f() { let s: S = { c: { v: 1 } }; }") == 0 &&
       e_struct(stmt(body_of(decl(0)), 0)->u.let.init, 1) &&
       e_struct(stmt(body_of(decl(0)), 0)->u.let.init->u.slit.inits[0].val, 1),
       "union lit: nested inside a struct literal");

    ck(parse("fn f() { let u: U = { s: { x: 1 } }; }") == 0 &&
       e_struct(stmt(body_of(decl(0)), 0)->u.let.init, 1),
       "union lit: struct-typed member value parses");

    /* entry names are stored as written: an unknown member name is a
       checker error, the grammar accepts it (docs/ast.md §7.1) */
    ck(parse("fn f() { let c: Cell = { zz: 1 }; }") == 0 &&
       sl_eq(stmt(body_of(decl(0)), 0)->u.let.init->u.slit.inits[0].name, "zz"),
       "union lit: unknown member name parses (checker rejects)");
}
