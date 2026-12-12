/* test_parser_errors: test_spans, test_errors, test_sticky. */

#include "suite.h"

/* ---- spans ---- */
void test_spans(void)
{
    /* Every expected position is derived from the source itself, so the
       assertions cannot drift from the columns. */
    static const char *SRC_SPANS =
        "let A: u64 = 1 + 2;\n"                   /* line 1 */
        "fn f() {\n"                              /* line 2 */
        "    let x: u8 = -a;\n"                   /* line 3 */
        "    y = g(1)[0];\n"                      /* line 4 */
        "    if x { y = 1; } else { y = 2; }\n"   /* line 5 */
        "    while x { break; continue; }\n"      /* line 6 */
        "    return x;\n"                         /* line 7 */
        "}\n";                                    /* line 8 */

    const Decl *d;
    const Block *b;
    const char *src = SRC_SPANS;

    ck(parse(src) == 0 && PR->ndecls == 2, "spans: example parses");

    d = decl(0);
    ck(d->span.line == sl(src, "let A") && d->span.col == sc(src, "let A"),
       "spans: global let at its let token");
    ck(e_bin(d->u.let.init, B_ADD) &&
       esp(d->u.let.init, sl(src, "1 + 2"), sc(src, "1 + 2")),
       "spans: binary starts at its left operand");
    ck(esp(d->u.let.init->u.bin.lhs, sl(src, "1 + 2"), sc(src, "1 + 2")) &&
       esp(d->u.let.init->u.bin.rhs, sl(src, "2;"), sc(src, "2;")),
       "spans: literal operands");

    d = decl(1);
    ck(d->span.line == sl(src, "fn f() {") && d->span.col == sc(src, "fn f() {"),
       "spans: fn at its fn token");
    b = body_of(d);

    ck(ssp(stmt(b, 0), sl(src, "let x"), sc(src, "let x")) &&
       stmt(b, 0)->kind == ST_LET,
       "spans: let statement at its let token");
    ck(e_un(stmt(b, 0)->u.let.init, U_NEG) &&
       esp(stmt(b, 0)->u.let.init, sl(src, "-a"), sc(src, "-a")),
       "spans: unary starts at its operator token");
    ck(esp(stmt(b, 0)->u.let.init->u.un.operand, sl(src, "a;"), sc(src, "a;")),
       "spans: unary operand");

    ck(ssp(stmt(b, 1), sl(src, "y ="), sc(src, "y =")) &&
       stmt(b, 1)->kind == ST_ASSIGN,
       "spans: assign at its target's first token");
    ck(esp(stmt(b, 1)->u.assign.value, sl(src, "g(1)"), sc(src, "g(1)")),
       "spans: index starts at its base");
    ck(e_call(stmt(b, 1)->u.assign.value->u.idx.base, 1) &&
       esp(stmt(b, 1)->u.assign.value->u.idx.base, sl(src, "g(1)"), sc(src, "g(1)")),
       "spans: call starts at its callee");

    ck(ssp(stmt(b, 2), sl(src, "if x"), sc(src, "if x")) &&
       stmt(b, 2)->kind == ST_IF,
       "spans: if at its if token");
    ck(esp(stmt(b, 2)->u.ifsel.cond, sl(src, "x {"), sc(src, "x {")),
       "spans: if condition");
    ck(ssp(stmt(stmt(b, 2)->u.ifsel.then_blk, 0), sl(src, "y = 1"), sc(src, "y = 1")) &&
       ssp(stmt(stmt(b, 2)->u.ifsel.else_blk, 0), sl(src, "y = 2"), sc(src, "y = 2")),
       "spans: statements inside if and else blocks");

    ck(ssp(stmt(b, 3), sl(src, "while x"), sc(src, "while x")) &&
       stmt(b, 3)->kind == ST_WHILE,
       "spans: while at its while token");
    ck(ssp(stmt(stmt(b, 3)->u.wh.body, 0), sl(src, "break"), sc(src, "break")) &&
       ssp(stmt(stmt(b, 3)->u.wh.body, 1), sl(src, "continue"), sc(src, "continue")),
       "spans: break and continue at their keywords");

    ck(ssp(stmt(b, 4), sl(src, "return x"), sc(src, "return x")) &&
       stmt(b, 4)->kind == ST_RETURN,
       "spans: return at its return token");
    ck(esp(stmt(b, 4)->u.ret.value, sl(src, "x;"), sc(src, "x;")),
       "spans: return value");

    /* a parenthesized expression keeps the inner expression's first token
       as its span (parens leave no node, docs/ast.md §1) */
    {
        const Expr *e = expr_of("( 1 + 2 )");
        ck(e && esp(e, sl(SRC, "1 + 2"), sc(SRC, "1 + 2")),
           "spans: parenthesized keeps the inner span");
    }
}

/* ---- errors: position and message, sticky stop ---- */
void test_errors(void)
{
    /* top level */
    err_at("fn", NULL, "expected identifier after 'fn', found end of file",
           "error: fn without name");
    err_at("fn f(", NULL, "expected identifier, found end of file",
           "error: unclosed parameter list");
    err_at("fn f(a)", ")", "expected ':', found ')'",
           "error: parameter without type");
    err_at("fn f(a:)", ")", "expected type, found ')'",
           "error: parameter without a type name");
    err_at("fn f() ->", NULL, "expected type, found end of file",
           "error: return clause without type");
    err_at("let", NULL, "expected identifier, found end of file",
           "error: bare let");
    err_at("}", "}", "expected 'fn', 'let', 'struct' or 'union', found '}'",
           "error: stray brace at top level");
    err_at("fn f() {} x", "x", "expected 'fn', 'let', 'struct' or 'union', found identifier",
           "error: identifier at top level");

    /* types */
    err_at("fn f(a: 5) {}", "5", "expected type, found integer literal",
           "error: literal is not a type");
    err_at("fn f(a: [x]u8) {}", "x]",
           "expected integer literal as array length, found identifier",
           "error: array length must be a literal");
    err_at("fn f(a: [4 u8) {}", "u8", "expected ']', found 'u8'",
           "error: array length without ]");

    /* statements */
    err_at("fn f() { 123 }", "123", "expected statement, found integer literal",
           "error: literal cannot start a statement");
    err_at("fn f() { let x = 1; }", "=", "expected ':', found '='",
           "error: let without type annotation");
    err_at("fn f() { let x: u8; }", ";", "expected '=', found ';'",
           "error: let without initializer");
    err_at("fn f() { let x: u8 = ; }", ";", "expected expression, found ';'",
           "error: let with empty initializer");
    err_at("fn f() { x = ; }", ";", "expected expression, found ';'",
           "error: assign with empty value");
    err_at("fn f() { if x return; }", "return", "expected '{', found 'return'",
           "error: if without braces");
    err_at("fn f() { else }", "else", "expected '}', found 'else'",
           "error: else without if");
    err_at("fn f() { return }", "}", "expected expression, found '}'",
           "error: return without semicolon");
    err_at("fn f() { f(1) = 2; }", "=", "expected ';', found '='",
           "error: call statement followed by assignment");
    err_at("fn f() { (a + b) = 1; }", "+", "expected ')', found '+'",
           "error: parenthesized non-lvalue target");
    err_at("fn f() { x[; }", ";", "expected expression, found ';'",
           "error: index without expression");
    err_at("fn f() { let x: u8 = 1 }", "}", "expected ';', found '}'",
           "error: statement without semicolon");
    err_at("fn f() {", NULL, "expected '}', found end of file",
           "error: unclosed block");

    /* expressions */
    err_at("fn f() { x = (1, 2); }", ",", "expected ')', found ','",
           "error: comma is not an operator");
    err_at("fn f() { x = [1,]; }", "]", "expected expression, found ']'",
           "error: array literal trailing comma");
    err_at("fn f() { x = []; }", "]", "expected expression, found ']'",
           "error: empty array literal");
    err_at("fn f() { x = 1 +; }", ";", "expected expression, found ';'",
           "error: dangling operator");
    err_at("fn f() { x = f(1,); }", ");", "expected expression, found ')'",
           "error: argument list trailing comma");
    err_at("fn f() { x = 1 as; }", ";", "expected type, found ';'",
           "error: cast without target type");

    /* lexical errors surface through the parser with the lexer's report */
    err_at("fn @", "@", "unexpected character '@'", "error: lexical @");
    err_at("fn f() { return 0x; }", "0x",
           "invalid hexadecimal literal: no digit after 0x",
           "error: lexical hex prefix");

    /* multi-line position */
    err_at("fn f() {\n\n    let x: u8 = ;\n}", ";",
           "expected expression, found ';'", "error: position on line 3");
}

void test_sticky(void)
{
    const char *m;
    u32 l, c;

    ck(parse("fn f() { let }") == 1, "sticky: syntax error stops the run");
    l = P.err_line; c = P.err_col; m = P.err_msg;
    ck(l == 1 && c == 14 && strcmp(m, "expected identifier, found '}'") == 0,
       "sticky: first error recorded");
    ck(parser_run(&P) == NULL, "sticky: later parser_run returns NULL");
    ck(P.err == 1 && P.err_line == l && P.err_col == c && P.err_msg == m,
       "sticky: error fields unchanged after later calls");
    ck(parser_run(&P) == NULL && P.err_msg == m,
       "sticky: third call still returns NULL, message stable");

    ck(parse("fn f() { return @; }") == 1, "sticky: lexical error stops the run");
    l = P.err_line; c = P.err_col; m = P.err_msg;
    ck(parser_run(&P) == NULL && P.err == 1 && P.err_line == l &&
       P.err_col == c && P.err_msg == m,
       "sticky: lexical error is sticky the same way");

    /* a fresh parser_init clears the sticky state */
    ck(parse("fn ok() {}") == 0 && PR->ndecls == 1,
       "sticky: new run parses again");
}
