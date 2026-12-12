/* test_parser_expr: test_expressions_primary. */

#include "suite.h"

/* ---- primary expressions ---- */
void test_expressions_primary(void)
{
    const Expr *e;

    ck(e_int(expr_of("42"), 42, 0), "expr: decimal literal");
    ck(e_int(expr_of("0xFF"), 255, 0), "expr: hex literal");
    ck(e_int(expr_of("0b1011"), 11, 0), "expr: binary literal");
    ck(e_int(expr_of("18446744073709551616"), 0, 1),
       "expr: overflowing literal keeps int_of and wraps");
    ck(e_bool(expr_of("true"), 1) && e_bool(expr_of("false"), 0),
       "expr: boolean literals are keyword nodes");
    ck(e_ident(expr_of("abc_1"), "abc_1"), "expr: identifier keeps its slice");

    e = expr_of("[1, 2, 3]");
    ck(e_arr(e, 3) && e_int(&e->u.arr.elems[0], 1, 0) &&
       e_int(&e->u.arr.elems[1], 2, 0) && e_int(&e->u.arr.elems[2], 3, 0),
       "expr: array literal with three elements");
    e = expr_of("[[1], [2, 3]]");
    ck(e_arr(e, 2) && e_arr(&e->u.arr.elems[0], 1) && e_arr(&e->u.arr.elems[1], 2),
       "expr: nested array literals");

    e = expr_of("(1)");
    ck(e_int(e, 1, 0), "expr: parenthesized leaves no node");

    e = expr_of("f()");
    ck(e_call(e, 0) && e->u.call.args == NULL && e_ident(e->u.call.callee, "f"),
       "expr: call with no args");
    e = expr_of("f(1, 2, 3)");
    ck(e_call(e, 3) && e_int(&e->u.call.args[0], 1, 0) &&
       e_int(&e->u.call.args[2], 3, 0), "expr: call with three args");
    e = expr_of("f([1, 2], g(3))");
    ck(e_call(e, 2) && e_arr(&e->u.call.args[0], 2) &&
       e_call(&e->u.call.args[1], 1),
       "expr: array literal and nested call as arguments");

    e = expr_of("a[i]");
    ck(e_index(e) && e_ident(e->u.idx.base, "a") && e_ident(e->u.idx.index, "i"),
       "expr: index");
    e = expr_of("a[i][j]");
    ck(e_index(e) && e_index(e->u.idx.base), "expr: chained indexes");
    e = expr_of("f(x)(y)");
    ck(e_call(e, 1) && e_call(e->u.call.callee, 1) &&
       e_ident(e->u.call.callee->u.call.callee, "f"),
       "expr: call on call result");
    e = expr_of("f(x)[i]");
    ck(e_index(e) && e_call(e->u.idx.base, 1), "expr: index on call result");
    e = expr_of("a[i](x)");
    ck(e_call(e, 1) && e_index(e->u.call.callee),
       "expr: grammar accepts a call on an indexed base");
}
