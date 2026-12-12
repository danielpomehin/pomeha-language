/* test_parser: test_structs, test_statements. */

#include "suite.h"

void test_structs(void)
{
    const Decl *d;
    const Stmt *s;
    const Expr *e;

    /* struct declarations */
    ck(parse("struct Point { x: u32, y: u32 }") == 0 && PR->ndecls == 1,
       "struct decl: one item");
    d = decl(0);
    ck(d->kind == DE_STRUCT && d->mut == 0 && d->u.strct.nfields == 2,
       "struct decl: DE_STRUCT kind, two fields");
    ck(d->u.strct.name.len == 5 && memcmp(SRC + d->u.strct.name.off, "Point", 5) == 0,
       "struct decl: name slice");
    ck(d->u.strct.fields[0].name.len == 1 &&
       d->u.strct.fields[0].ty->kind == TY_PRIM &&
       d->u.strct.fields[0].ty->prim == PR_U32 &&
       d->u.strct.fields[1].name.len == 1 &&
       d->u.strct.fields[1].ty->prim == PR_U32,
       "struct decl: field names and types in order");
    ck(d->span.line == 1 && d->span.col == 1,
       "struct decl: span is the struct token");

    ck(parse("struct One { a: u8 }") == 0 && decl(0)->u.strct.nfields == 1,
       "struct decl: single field");
    ck(parse("fn f() {} struct S { a: u8 } let G: u8 = 0;") == 0 &&
       PR->ndecls == 3 && decl(0)->kind == DE_FN && decl(1)->kind == DE_STRUCT &&
       decl(2)->kind == DE_LET,
       "struct decl: mixed items keep source order");
    ck(parse("struct S { a: u8 }\nstruct T { b: S }") == 0 && PR->ndecls == 2 &&
       decl(1)->u.strct.fields[0].ty->kind == TY_NAMED,
       "struct decl: a field may name another struct");
    ck(parse("struct S { p: *S }") == 0 && PR->ndecls == 1,
       "struct decl: self-reference through a pointer parses");

    /* struct literals */
    e = NULL;
    {
        static char buf[256];
        sprintf(buf, "fn f() { let p: Point = { x: 1, y: 2 }; }");
        ck(parse(buf) == 0, "struct lit: initializer parses");
        s = stmt(body_of(decl(0)), 0);
        ck(s->kind == ST_LET && e_struct(s->u.let.init, 2),
           "struct lit: EX_STRUCT_LIT with two entries");
        ck(s->u.let.init->u.slit.inits[0].name.len == 1 &&
           memcmp(SRC + s->u.let.init->u.slit.inits[0].name.off, "x", 1) == 0 &&
           e_int(s->u.let.init->u.slit.inits[0].val, 1, 0) &&
           s->u.let.init->u.slit.inits[1].name.len == 1 &&
           memcmp(SRC + s->u.let.init->u.slit.inits[1].name.off, "y", 1) == 0 &&
           e_int(s->u.let.init->u.slit.inits[1].val, 2, 0),
           "struct lit: entry selectors and values");
        ck(s->u.let.init->span.col == 25,
           "struct lit: span is the '{' token");
    }
    ck(parse("fn f() { let p: Point = { x: { y: { z: 1 } } }; }") == 0 &&
       e_struct(stmt(body_of(decl(0)), 0)->u.let.init, 1),
       "struct lit: nested struct literals parse");
    ck(parse("fn f() { let a: [2]Point = [{ x: 1, y: 2 }, { x: 3, y: 4 }]; }") == 0 &&
       e_arr(stmt(body_of(decl(0)), 0)->u.let.init, 2),
       "struct lit: array literal of struct literals");
    ck(parse("fn f() { let p: Point = { }; }") == 0 &&
       stmt(body_of(decl(0)), 0)->u.let.init->u.slit.ninits == 0 &&
       stmt(body_of(decl(0)), 0)->u.let.init->u.slit.inits == NULL,
       "struct lit: empty literal parses, 0 entries (checker rejects)");
    ck(parse("let P: Point = { x: 1, y: 2 };") == 0 &&
       e_struct(decl(0)->u.let.init, 2),
       "struct lit: global constant initializer parses");

    /* field access */
    e = expr_of("p.x");
    ck(fld_named(e, "x") && e_ident(e->u.fld.base, "p"),
       "field: x.f with an identifier base");
    e = expr_of("a.b.c.d");
    ck(fld_named(e, "d") && fld_named(e->u.fld.base, "c") &&
       fld_named(e->u.fld.base->u.fld.base, "b") &&
       e_ident(e->u.fld.base->u.fld.base->u.fld.base, "a"),
       "field: chains nest left-associative");
    e = expr_of("(*p).x");
    ck(fld_named(e, "x") && e_un(e->u.fld.base, U_DEREF) &&
       e_ident(e->u.fld.base->u.un.operand, "p"),
       "field: (*p).x keeps the explicit dereference");
    e = expr_of("a[i].x");
    ck(fld_named(e, "x") && e_index(e->u.fld.base) &&
       e_ident(e->u.fld.base->u.idx.base, "a"),
       "field: index then field");
    e = expr_of("s.rows[i].v");
    ck(fld_named(e, "v") && e_index(e->u.fld.base) &&
       fld_named(e->u.fld.base->u.idx.base, "rows"),
       "field: field, index, field interleave");
    e = expr_of("p.x.y[i]");
    ck(e_index(e) && fld_named(e->u.idx.base, "y"),
       "field: index over a field chain");
    ck(esp(expr_of("p.x"), 1, 24), "field: span is the base's span");

    /* field access as assignment target */
    e = stmt_of("p.x = 1;")->u.assign.target;
    ck(fld_named(e, "x") && e_ident(e->u.fld.base, "p"), "lvalue: p.x");
    e = stmt_of("(*p).x = 1;")->u.assign.target;
    ck(fld_named(e, "x") && e_un(e->u.fld.base, U_DEREF), "lvalue: (*p).x");
    e = stmt_of("a[i].x = 1;")->u.assign.target;
    ck(fld_named(e, "x") && e_index(e->u.fld.base), "lvalue: a[i].x");
    e = stmt_of("s.f[0] = 1;")->u.assign.target;
    ck(e_index(e) && fld_named(e->u.idx.base, "f"), "lvalue: s.f[0]");
    e = stmt_of("*s.p = 1;")->u.assign.target;
    ck(e_un(e, U_DEREF) && fld_named(e->u.un.operand, "p"),
       "lvalue: *s.p derefs the field");

    /* errors: positions and messages */
    err_at("struct", NULL, "expected identifier after 'struct', found end of file",
           "struct error: bare struct");
    err_at("struct S", NULL, "expected '{', found end of file",
           "struct error: missing body");
    err_at("struct S { }", "}", "expected field name, found '}'",
           "struct error: empty field list");
    err_at("struct S { x }", "}", "expected ':', found '}'",
           "struct error: field without type");
    err_at("struct S { x: }", "}", "expected type, found '}'",
           "struct error: field without a type name");
    err_at("struct S { x: u8, }", "}", "expected field name, found '}'",
           "struct error: trailing comma");
    err_at("fn f() { struct S { x: u8 } }", "struct S",
           "expected statement, found 'struct'",
           "struct error: declaration inside a function");
    err_at("fn f() { p. = 1; }", "= 1;",
           "expected field name, found '='",
           "struct error: field access without a selector");
    err_at("fn f() { p.x. = 1; }", "= 1;",
           "expected field name, found '='",
           "struct error: chained selector missing");
    err_at("fn f() { let x: u8 = { a: 1, }; }", "};",
           "expected field name, found '}'",
           "struct error: literal trailing comma");
    err_at("fn f() { let x: u8 = { a: }; }", "}",
           "expected expression, found '}'",
           "struct error: entry without a value");
    err_at("fn f() { let x: u8 = { a: 1 } return; }", "return",
           "expected ';', found 'return'",
           "struct error: literal without semicolon");
}

/* ---- statements ---- */
void test_statements(void)
{
    const Stmt *s;

    s = stmt_of("let x: u8 = 1;");
    ck(s && s->kind == ST_LET && s->mut == 0, "stmt let: immutable");
    ck(s->u.let.name.len == 1 && test_parser_ty_prim(s->u.let.ty, PR_U8) &&
       e_int(s->u.let.init, 1, 0), "stmt let: payload");

    s = stmt_of("let mut x: u8 = 1;");
    ck(s && s->kind == ST_LET && s->mut == 1, "stmt let mut: mut flag");

    s = stmt_of("x = 1;");
    ck(s && s->kind == ST_ASSIGN, "stmt assign: kind");
    ck(e_ident(s->u.assign.target, "x") && e_int(s->u.assign.value, 1, 0),
       "stmt assign: target and value");

    s = stmt_of("if x { y = 1; }");
    ck(s && s->kind == ST_IF && s->u.ifsel.else_blk == NULL,
       "stmt if: no else, else_blk NULL");
    ck(e_ident(s->u.ifsel.cond, "x") && s->u.ifsel.then_blk->nstmts == 1,
       "stmt if: cond and then block");

    s = stmt_of("if x { y = 1; } else { y = 2; }");
    ck(s && s->kind == ST_IF && s->u.ifsel.else_blk != NULL &&
       s->u.ifsel.else_blk->nstmts == 1, "stmt if else: both blocks");

    s = stmt_of("if x { y = 1; } else { if y { y = 2; } }");
    ck(s && s->u.ifsel.else_blk->nstmts == 1 &&
       stmt(s->u.ifsel.else_blk, 0)->kind == ST_IF,
       "stmt if: else-if is a nested ST_IF inside the else block");

    s = stmt_of("while x { break; continue; }");
    ck(s && s->kind == ST_WHILE && s->u.wh.body->nstmts == 2,
       "stmt while: cond and body");
    ck(stmt(s->u.wh.body, 0)->kind == ST_BREAK &&
       stmt(s->u.wh.body, 1)->kind == ST_CONTINUE,
       "stmt while: break and continue have no payload");

    s = stmt_of("return;");
    ck(s && s->kind == ST_RETURN && s->u.ret.value == NULL,
       "stmt return: bare return has no value");
    s = stmt_of("return 1 + 2;");
    ck(s && s->kind == ST_RETURN && e_bin(s->u.ret.value, B_ADD),
       "stmt return: value expression");

    s = stmt_of("poke(1, 2);");
    ck(s && s->kind == ST_CALL && s->u.call.name.len == 4 &&
       memcmp(SRC + s->u.call.name.off, "poke", 4) == 0 && s->u.call.nargs == 2 &&
       e_int(&s->u.call.args[0], 1, 0) && e_int(&s->u.call.args[1], 2, 0),
       "stmt call: bare identifier callee and args");
    s = stmt_of("tick();");
    ck(s && s->kind == ST_CALL && s->u.call.nargs == 0 && s->u.call.args == NULL,
       "stmt call: no args, args NULL");

    ck(parse("fn f() { let a: u8 = 1; x = 2; if a { } while a { } return; "
             "break; continue; g(); }") == 0 &&
       body_of(decl(0))->nstmts == 8,
       "stmt: the complete statement set parses in one block");

    /* block statement counting across nested if/else and while blocks */
    ck(parse("fn f() { if a { x = 1; } else { y = 2; } z = 3; }") == 0 &&
       body_of(decl(0))->nstmts == 2,
       "stmt: block counting skips else-block statements");
    ck(parse("fn f() { while a { x = 1; } y = 2; }") == 0 &&
       body_of(decl(0))->nstmts == 2,
       "stmt: block counting resumes after a while body");
    ck(parse("fn f() { if a { if b { } } c = 1; }") == 0 &&
       body_of(decl(0))->nstmts == 2,
       "stmt: nested empty if blocks");
    ck(parse("fn f() { if a { x = 1; } else { if b { y = 2; } } z = 3; }") == 0 &&
       body_of(decl(0))->nstmts == 2,
       "stmt: else with a nested if");
    ck(parse("fn f() { }") == 0 && body_of(decl(0))->nstmts == 0 &&
       body_of(decl(0))->stmts == NULL,
       "stmt: empty block has no list");
}
