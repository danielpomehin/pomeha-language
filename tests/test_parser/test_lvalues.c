/* test_parser: test_lvalues. */

#include "suite.h"

/* ---- lvalues ---- */
void test_lvalues(void)
{
    const Expr *t;

    t = stmt_of("x = 1;")->u.assign.target;
    ck(e_ident(t, "x"), "lvalue: bare identifier");

    t = stmt_of("*p = 1;")->u.assign.target;
    ck(e_un(t, U_DEREF) && e_ident(t->u.un.operand, "p"), "lvalue: *p");

    t = stmt_of("**p = 1;")->u.assign.target;
    ck(e_un(t, U_DEREF) && e_un(t->u.un.operand, U_DEREF), "lvalue: **p");

    t = stmt_of("a[i] = 1;")->u.assign.target;
    ck(e_index(t) && e_ident(t->u.idx.base, "a") && e_ident(t->u.idx.index, "i"),
       "lvalue: a[i]");

    t = stmt_of("a[i][j] = 1;")->u.assign.target;
    ck(e_index(t) && e_index(t->u.idx.base) && e_ident(t->u.idx.base->u.idx.base, "a"),
       "lvalue: a[i][j]");

    t = stmt_of("(*p)[i] = 1;")->u.assign.target;
    ck(e_index(t) && e_un(t->u.idx.base, U_DEREF) && e_ident(t->u.idx.index, "i"),
       "lvalue: (*p)[i], parens leave no node");

    t = stmt_of("*a[i] = 1;")->u.assign.target;
    ck(e_un(t, U_DEREF) && e_index(t->u.un.operand),
       "lvalue: *a[i] derefs the element");

    t = stmt_of("(p) = 1;")->u.assign.target;
    ck(e_ident(t, "p"), "lvalue: (p) is the identifier");

    ck(parse("fn f() { f() = 1; }") == 1, "lvalue: call result is not a target");
    ck(parse("fn f() { &a = 1; }") == 1,
       "lvalue: address-of cannot start a statement");
}
