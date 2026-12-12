/* test_parser_expr: test_size_of. */

#include "suite.h"

void test_size_of(void)
{
    static const int prims[9] = { PR_BOOL, PR_I8, PR_I16, PR_I32, PR_I64,
        PR_U8, PR_U16, PR_U32, PR_U64 };
    static const char *names[9] = { "bool", "i8", "i16", "i32", "i64",
        "u8", "u16", "u32", "u64" };
    char buf[64];
    const Expr *e;
    int i, ok = 1;

    /* every §8.8 operand form parses to the T38 node: u.size_of.ty is built
       by the same type rule as after ':', '->' and 'as' (§12.3) */
    for (i = 0; i < 9; i++) {
        sprintf(buf, "size_of(%s)", names[i]);
        e = expr_of(buf);
        if (!e_size_of(e) || !test_parser_expr_ty_prim(e->u.size_of.ty, prims[i]))
            ok = 0;
    }
    ck(ok, "size_of: all nine primitive type names as operands");

    e = expr_of("size_of(*u8)");
    ck(e_size_of(e) && test_parser_expr_ty_ptr(e->u.size_of.ty) &&
       test_parser_expr_ty_prim(e->u.size_of.ty->u.inner, PR_U8), "size_of: *u8 operand");
    e = expr_of("size_of(**u8)");
    ck(e_size_of(e) && test_parser_expr_ty_ptr(e->u.size_of.ty) &&
       test_parser_expr_ty_ptr(e->u.size_of.ty->u.inner) &&
       test_parser_expr_ty_prim(e->u.size_of.ty->u.inner->u.inner, PR_U8),
       "size_of: **u8 nests two TY_PTR");
    e = expr_of("size_of(*Point)");
    ck(e_size_of(e) && test_parser_expr_ty_ptr(e->u.size_of.ty) &&
       e->u.size_of.ty->u.inner->kind == TY_NAMED,
       "size_of: *Point is a pointer to a named type");
    e = expr_of("size_of(*[4]u8)");
    ck(e_size_of(e) && test_parser_expr_ty_ptr(e->u.size_of.ty) &&
       ty_arr(e->u.size_of.ty->u.inner, 4, 0),
       "size_of: *[4]u8 is a pointer to an array");
    e = expr_of("size_of([4]*u8)");
    ck(e_size_of(e) && ty_arr(e->u.size_of.ty, 4, 0) &&
       test_parser_expr_ty_ptr(e->u.size_of.ty->u.arr.elem),
       "size_of: [4]*u8 is an array of pointers");

    e = expr_of("size_of([4]u8)");
    ck(e_size_of(e) && ty_arr(e->u.size_of.ty, 4, 0) &&
       test_parser_expr_ty_prim(e->u.size_of.ty->u.arr.elem, PR_U8), "size_of: [4]u8 operand");
    e = expr_of("size_of([2][3]u8)");
    ck(e_size_of(e) && ty_arr(e->u.size_of.ty, 2, 0) &&
       ty_arr(e->u.size_of.ty->u.arr.elem, 3, 0) &&
       test_parser_expr_ty_prim(e->u.size_of.ty->u.arr.elem->u.arr.elem, PR_U8),
       "size_of: [2][3]u8 composes");
    e = expr_of("size_of([10]Point)");
    ck(e_size_of(e) && ty_arr(e->u.size_of.ty, 10, 0) &&
       e->u.size_of.ty->u.arr.elem->kind == TY_NAMED,
       "size_of: [10]Point is an array of a named type");

    e = expr_of("size_of(Nosuch)");
    ck(e_size_of(e) && e->u.size_of.ty->kind == TY_NAMED &&
       e->u.size_of.ty->u.name.len == 6 &&
       memcmp(SRC + e->u.size_of.ty->u.name.off, "Nosuch", 6) == 0,
       "size_of: unknown name parses as a named type (checker rejects)");
    {
        const Stmt *s;
        ck(parse("fn f() { let n: u64 = 1; let m: u64 = size_of(n); }") == 0,
           "size_of: a local name as operand parses");
        s = stmt(body_of(decl(0)), 1);
        ck(e_size_of(s->u.let.init) &&
           s->u.let.init->u.size_of.ty->kind == TY_NAMED &&
           s->u.let.init->u.size_of.ty->u.name.len == 1 &&
           SRC[s->u.let.init->u.size_of.ty->u.name.off] == 'n',
           "size_of: a local name is never read as a value (checker rejects)");
    }
    {
        const Decl *d;
        const Stmt *s;
        const Expr *v;
        ck(parse("struct S { a: u8, b: u32, c: u16 }\n"
                 "union V { a: [3]u8, b: u16 }\n"
                 "fn f() -> u64 { return size_of(S) + size_of(V); }") == 0 &&
           PR->ndecls == 3, "size_of: struct and union operands parse");
        d = decl(2);
        s = stmt(body_of(d), 0);
        v = s->u.ret.value;
        ck(e_bin(v, B_ADD) && e_size_of(v->u.bin.lhs) &&
           v->u.bin.lhs->u.size_of.ty->kind == TY_NAMED &&
           v->u.bin.lhs->u.size_of.ty->u.name.len == 1 &&
           SRC[v->u.bin.lhs->u.size_of.ty->u.name.off] == 'S' &&
           e_size_of(v->u.bin.rhs) &&
           v->u.bin.rhs->u.size_of.ty->kind == TY_NAMED &&
           v->u.bin.rhs->u.size_of.ty->u.name.len == 1 &&
           SRC[v->u.bin.rhs->u.size_of.ty->u.name.off] == 'V',
           "size_of: struct and union operands keep their named types");
    }

    /* §8.8: anywhere in a function body an expression may be written */
    e = stmt_of("let n: u64 = size_of(Point);")->u.let.init;
    ck(e_size_of(e) && e->u.size_of.ty->kind == TY_NAMED,
       "size_of: local initializer");
    e = stmt_of("n = size_of(u64);")->u.assign.value;
    ck(e_size_of(e) && test_parser_expr_ty_prim(e->u.size_of.ty, PR_U64),
       "size_of: assignment right side");
    e = expr_of("g(size_of(u8), 2)");
    ck(e_call(e, 2) && e_size_of(&e->u.call.args[0]) &&
       test_parser_expr_ty_prim(e->u.call.args[0].u.size_of.ty, PR_U8),
       "size_of: call argument");
    e = expr_of("a[size_of(u8)]");
    ck(e_index(e) && e_size_of(e->u.idx.index) &&
       test_parser_expr_ty_prim(e->u.idx.index->u.size_of.ty, PR_U8),
       "size_of: array index");
    e = expr_of("[size_of(u8), 2]");
    ck(e_arr(e, 2) && e_size_of(&e->u.arr.elems[0]),
       "size_of: array-literal element");
    e = expr_of("n * size_of(Entry)");
    ck(e_bin(e, B_MUL) && e_size_of(e->u.bin.rhs),
       "size_of: operand of * (the §8.8 stride form)");
    e = stmt_of("if size_of(u8) == 1 { }")->u.ifsel.cond;
    ck(e_bin(e, B_EQ) && e_size_of(e->u.bin.lhs),
       "size_of: condition through a comparison");
    e = expr_of("size_of(Point) as u32");
    ck(e_cast(e) && e_size_of(e->u.cast.operand),
       "size_of: cast operand");

    /* a primary of §8.1 level 1: no new operator, no new precedence */
    e = expr_of("size_of(u8) * 2 + 3");
    ck(e_bin(e, B_ADD) && e_bin(e->u.bin.lhs, B_MUL) &&
       e_size_of(e->u.bin.lhs->u.bin.lhs),
       "size_of: sits in the §8.1 ladder as a primary");
    e = expr_of("size_of(Point).x");
    ck(e_field(e) && e_size_of(e->u.fld.base),
       "size_of: postfix suffix chains over it (checker rejects)");

    ck(esp(expr_of("size_of(u8)"), 1, 24),
       "size_of: span is the size_of token");

    /* the reserved name outside the construct parses as ordinary identifier
       material; every such use is rejected by the checker (§8.8 Name class) */
    ck(parse("fn size_of() {}\n"
             "let size_of: u64 = 1;\n"
             "struct T { size_of: u8 }\n"
             "union U { size_of: u8 }") == 0 && PR->ndecls == 4 &&
       decl(0)->kind == DE_FN &&
       decl(0)->u.fn.name.len == 7 &&
       memcmp(SRC + decl(0)->u.fn.name.off, "size_of", 7) == 0 &&
       decl(1)->kind == DE_LET &&
       decl(2)->kind == DE_STRUCT && decl(2)->is_union == 0 &&
       decl(2)->u.strct.fields[0].name.len == 7 &&
       memcmp(SRC + decl(2)->u.strct.fields[0].name.off, "size_of", 7) == 0 &&
       decl(3)->kind == DE_STRUCT && decl(3)->is_union == 1,
       "size_of name: declaration names stay ordinary identifiers (checker rejects)");
    ck(e_ident(expr_of("size_of"), "size_of"),
       "size_of name: a bare read is an EX_IDENT (checker rejects)");
    ck(fld_named(expr_of("s.size_of"), "size_of"),
       "size_of name: a field selector keeps its slice (checker rejects)");
    {
        const Stmt *s = stmt_of("size_of(S);");
        ck(s && s->kind == ST_CALL && s->u.call.name.len == 7 &&
           memcmp(SRC + s->u.call.name.off, "size_of", 7) == 0 &&
           s->u.call.nargs == 1 && e_ident(&s->u.call.args[0], "S"),
           "size_of name: statement dispatch reads a call (checker rejects)");
    }

    /* errors: the one-type argument list and the type rule (§8.8 Parsing) */
    err_at("fn f() -> u64 { return size_of(); }", ");",
           "expected type, found ')'", "size_of reject: zero arguments");
    err_at("fn f() -> u64 { return size_of(0); }", "0)",
           "expected type, found integer literal",
           "size_of reject: literal operand");
    err_at("fn f() -> u64 { return size_of(true); }", "true",
           "expected type, found 'true'",
           "size_of reject: bool literal operand");
    err_at("fn f() -> u64 { return size_of(Point, Cell); }", ",",
           "expected ')', found ','", "size_of reject: two arguments");
    err_at("fn f() -> u64 { return size_of(u8,); }", ",",
           "expected ')', found ','", "size_of reject: trailing comma");
    err_at("fn f() -> u64 { return size_of(", NULL,
           "expected type, found end of file", "size_of reject: eof after (");
    err_at("fn f() -> u64 { return size_of(u8", NULL,
           "expected ')', found end of file", "size_of reject: eof after type");
    err_at("fn f() -> u64 { return size_of([x]u8); }", "x]",
           "expected integer literal as array length, found identifier",
           "size_of reject: array length must be a literal");
    err_at("fn f() -> u64 { return size_of([4 u8); }", "u8",
           "expected ']', found 'u8'",
           "size_of reject: array length without ]");
    err_at("fn f() -> u64 { return size_of(size_of(u8)); }", "(u8))",
           "expected ')', found '('",
           "size_of reject: nested form reads as a named type");
    err_at("fn f() { let a: [size_of(u8)]u8 = [0]; }", "size_of",
           "expected integer literal as array length, found identifier",
           "size_of reject: array bound stays a literal");

    /* position: the closed constant initializer list excludes size_of (§6.3) */
    err_at("let A: u64 = size_of(u8);", "size_of",
           "size_of in constant initializer",
           "size_of reject: constant initializer");
    err_at("let A: u64 = 1 + size_of(u8);", "size_of",
           "size_of in constant initializer",
           "size_of reject: nested in a constant initializer");
    err_at("fn f() {\n    return size_of(\n}", "}",
           "expected type, found '}'", "size_of reject: position on line 3");
}
