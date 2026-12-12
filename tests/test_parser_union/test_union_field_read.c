/* test_parser_union: test_union_field_read, test_union_field_write, test_union_errors, test_sticky. */

#include "suite.h"

/* ---- member suffix in postfix position: EX_FIELD chains (§7.1, §5) ---- */
void test_union_field_read(void)
{
    const Expr *e;

    e = expr_of("c.v");
    ck(fld_named(e, "v") && e_ident(e->u.fld.base, "c"),
       "union read: c.v with an identifier base");
    ck(esp(e, 1, 24), "union read: span is the base's span");

    e = expr_of("(*p).v");
    ck(fld_named(e, "v") && e_un(e->u.fld.base, U_DEREF) &&
       e_ident(e->u.fld.base->u.un.operand, "p"),
       "union read: (*p).v keeps the explicit dereference");

    e = expr_of("n.u.num");
    ck(fld_named(e, "num") && fld_named(e->u.fld.base, "u") &&
       e_ident(e->u.fld.base->u.fld.base, "n"),
       "union read: field, member, member chain");

    e = expr_of("c.halves[i]");
    ck(e_index(e) && fld_named(e->u.idx.base, "halves") &&
       e_ident(e->u.idx.index, "i"),
       "union read: index over a member");

    e = expr_of("u.s.f");
    ck(fld_named(e, "f") && fld_named(e->u.fld.base, "s") &&
       e_ident(e->u.fld.base->u.fld.base, "u"),
       "union read: member, field, member chain");

    e = expr_of("s.c.v");
    ck(fld_named(e, "v") && fld_named(e->u.fld.base, "c") &&
       e_ident(e->u.fld.base->u.fld.base, "s"),
       "union read: struct field to union member chain");

    e = expr_of("u.bytes[i]");
    ck(e_index(e) && fld_named(e->u.idx.base, "bytes"),
       "union read: index over an array member");

    /* checker rejections the grammar accepts (docs/ast.md §7.1) */
    ck(fld_named(expr_of("c.zz"), "zz"),
       "union read: unknown member name parses (checker rejects)");
    ck(fld_named(expr_of("p.v"), "v"),
       "union read: '.member' on a pointer without deref parses");
}

/* ---- member suffix in lvalue position: ST_ASSIGN targets (§7.1, §6) ---- */
void test_union_field_write(void)
{
    const Expr *t;

    t = stmt_of("c.v = 1;")->u.assign.target;
    ck(fld_named(t, "v") && e_ident(t->u.fld.base, "c"),
       "union lvalue: c.v");

    t = stmt_of("(*p).v = 1;")->u.assign.target;
    ck(fld_named(t, "v") && e_un(t->u.fld.base, U_DEREF),
       "union lvalue: (*p).v");

    t = stmt_of("n.u.num = 1;")->u.assign.target;
    ck(fld_named(t, "num") && fld_named(t->u.fld.base, "u"),
       "union lvalue: n.u.num");

    t = stmt_of("c.halves[i] = 1;")->u.assign.target;
    ck(e_index(t) && fld_named(t->u.idx.base, "halves"),
       "union lvalue: c.halves[i]");

    t = stmt_of("u.s.f = 1;")->u.assign.target;
    ck(fld_named(t, "f") && fld_named(t->u.fld.base, "s"),
       "union lvalue: u.s.f");

    t = stmt_of("*c.ptr = 1;")->u.assign.target;
    ck(e_un(t, U_DEREF) && fld_named(t->u.un.operand, "ptr"),
       "union lvalue: *c.ptr derefs the member");
}

/* ---- errors: every union parser case, exact position and message ---- */
void test_union_errors(void)
{
    /* declaration shapes: the parser rejects them exactly as for structs
       (docs/ast.md §7.1) */
    err_at("union", NULL,
           "expected identifier after 'union', found end of file",
           "union error: bare union");
    err_at("union Cell", NULL,
           "expected '{', found end of file",
           "union error: missing body");
    err_at("union Cell { }", "}",
           "expected field name, found '}'",
           "union error: empty member list");
    err_at("union Cell { v }", "}",
           "expected ':', found '}'",
           "union error: member without a type");
    err_at("union Cell { v: }", "}",
           "expected type, found '}'",
           "union error: member without a type name");
    err_at("union Cell { v: u8, }", "}",
           "expected field name, found '}'",
           "union error: trailing comma");
    err_at("union Cell { v: u8 w: u16 }", "w",
           "expected '}', found identifier",
           "union error: missing comma between members");
    err_at("union Cell { v: u8", NULL,
           "expected '}', found end of file",
           "union error: unclosed body");
    err_at("union Cell { v: 5 }", "5",
           "expected type, found integer literal",
           "union error: literal is not a member type");
    err_at("union Cell { union: u8 }", "union:",
           "expected field name, found 'union'",
           "union error: reserved word is not a member name");
    err_at("union if { v: u8 }", "if",
           "expected identifier after 'union', found 'if'",
           "union error: reserved word is not a name");

    /* placement: unions are top level only, and the keyword is not a type */
    err_at("fn f() { union Cell { v: u8 } }", "union Cell {",
           "expected statement, found 'union'",
           "union error: declaration inside a function");
    err_at("fn f(p: union) {}", "union",
           "expected type, found 'union'",
           "union error: keyword is not a type name");
    err_at("union U { a: u8 } x", "x",
           "expected 'fn', 'let', 'struct' or 'union', found identifier",
           "union error: stray token after a union");

    /* literals and access: the shared rules, on union-typed positions */
    err_at("fn f() { let c: Cell = { v: 1, }; }", "};",
           "expected field name, found '}'",
           "union lit error: trailing comma");
    err_at("fn f() { let c: Cell = { v: }; }", "}",
           "expected expression, found '}'",
           "union lit error: entry without a value");
    err_at("fn f() { let c: Cell = { v: 1 } return; }", "return",
           "expected ';', found 'return'",
           "union lit error: literal without semicolon");
    err_at("fn f() { let c: Cell = { v: 1;", ";",
           "expected '}', found ';'",
           "union lit error: unclosed literal");
    err_at("fn f() { return c.; }", ";",
           "expected field name, found ';'",
           "union read error: selector missing");
    err_at("fn f() { c. = 1; }", "= 1;",
           "expected field name, found '='",
           "union lvalue error: selector missing");
    err_at("fn f() { c.v. = 1; }", "= 1;",
           "expected field name, found '='",
           "union lvalue error: chained selector missing");

    /* global union initializers sit in the const subset: one entry whose
       value is a constant initializer (docs/ast.md §8, §7.1) */
    err_at("let C: Cell = { v: B };", "B",
           "identifier in constant initializer",
           "union const reject: identifier");
    err_at("let C: Cell = { v: f() };", "f(",
           "call in constant initializer",
           "union const reject: call");
    err_at("let C: Cell = { v: *P };", "*",
           "operator '*' in constant initializer",
           "union const reject: deref");
    err_at("let C: Cell = { v: c.m };", "c.",
           "field access in constant initializer",
           "union const reject: field access");
    err_at("let C: Cell = { v: 1 < 2 };", "1 <",
           "operator '<' in constant initializer",
           "union const reject: less");
}

/* ---- sticky first-error stop ---- */
void test_sticky(void)
{
    const char *m;
    u32 l, c;
    const char *src = "union Cell { v: u8, }";

    ck(parse(src) == 1, "sticky: a union error stops the run");
    l = P.err_line; c = P.err_col; m = P.err_msg;
    ck(l == 1 && c == sc(src, "}") &&
       strcmp(m, "expected field name, found '}'") == 0,
       "sticky: first error recorded");
    ck(parser_run(&P) == NULL, "sticky: later parser_run returns NULL");
    ck(P.err == 1 && P.err_line == l && P.err_col == c && P.err_msg == m,
       "sticky: error fields unchanged after later calls");
    ck(parser_run(&P) == NULL && P.err_msg == m,
       "sticky: third call still returns NULL, message stable");

    ck(parse("union Cell { v: u8 }") == 0 && decl(0)->is_union == 1,
       "sticky: a fresh run parses again");
}
