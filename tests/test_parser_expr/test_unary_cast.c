/* test_parser_expr: test_unary_cast, test_precedence, test_const_init. */

#include "suite.h"

/* ---- unary, casts, precedence, associativity ---- */
void test_unary_cast(void)
{
    const Expr *e;

    e = expr_of("-x");
    ck(e_un(e, U_NEG) && e_ident(e->u.un.operand, "x"), "unary: -");
    e = expr_of("~x");
    ck(e_un(e, U_BNOT), "unary: ~");
    e = expr_of("!b");
    ck(e_un(e, U_NOT), "unary: !");
    e = expr_of("*p");
    ck(e_un(e, U_DEREF), "unary: * deref");
    e = expr_of("&a");
    ck(e_un(e, U_ADDR), "unary: & address-of");

    e = expr_of("- -1");
    ck(e_un(e, U_NEG) && e_un(e->u.un.operand, U_NEG) &&
       e_int(e->u.un.operand->u.un.operand, 1, 0),
       "unary: prefix chains nest right-recursive");
    e = expr_of("**p");
    ck(e_un(e, U_DEREF) && e_un(e->u.un.operand, U_DEREF), "unary: **p as read");
    e = expr_of("&*p");
    ck(e_un(e, U_ADDR) && e_un(e->u.un.operand, U_DEREF), "unary: &*p");
    e = expr_of("&a[i]");
    ck(e_un(e, U_ADDR) && e_index(e->u.un.operand), "unary: &a[i]");

    e = expr_of("x as u64");
    ck(e_cast(e) && test_parser_expr_ty_prim(e->u.cast.ty, PR_U64) && e_ident(e->u.cast.operand, "x"),
       "cast: target type node");
    e = expr_of("x as u64 as *u8");
    ck(e_cast(e) && test_parser_expr_ty_ptr(e->u.cast.ty) && e_cast(e->u.cast.operand) &&
       test_parser_expr_ty_prim(e->u.cast.operand->u.cast.ty, PR_U64),
       "cast: chains left to right");
    e = expr_of("-x as u8");
    ck(e_cast(e) && e_un(e->u.cast.operand, U_NEG),
       "cast: prefix unary binds tighter than as");
    e = expr_of("0xB8000 as *u8");
    ck(e_cast(e) && test_parser_expr_ty_ptr(e->u.cast.ty) &&
       test_parser_expr_ty_prim(e->u.cast.ty->u.inner, PR_U8),
       "cast: pointer target");
    e = expr_of("x as [4]u8");
    ck(e_cast(e) && ty_arr(e->u.cast.ty, 4, 0),
       "cast: grammar accepts an array target (checker rejects)");
}

void test_precedence(void)
{
    const Expr *e;

    e = expr_of("a + b * c");
    ck(e_bin(e, B_ADD) && e_bin(e->u.bin.rhs, B_MUL),
       "prec: * binds tighter than +");
    e = expr_of("a * b + c");
    ck(e_bin(e, B_ADD) && e_bin(e->u.bin.lhs, B_MUL),
       "prec: multiplicative first operand groups");
    e = expr_of("(a + b) * c");
    ck(e_bin(e, B_MUL) && e_bin(e->u.bin.lhs, B_ADD),
       "prec: parens group the addition");

    e = expr_of("a - b - c");
    ck(e_bin(e, B_SUB) && e_bin(e->u.bin.lhs, B_SUB) &&
       e_ident(e->u.bin.lhs->u.bin.lhs, "a"),
       "assoc: binary operators are left-associative");
    e = expr_of("a - (b - c)");
    ck(e_bin(e, B_SUB) && e_bin(e->u.bin.rhs, B_SUB),
       "assoc: parens move the grouping right");

    e = expr_of("a << b + c");
    ck(e_bin(e, B_SHL) && e_bin(e->u.bin.rhs, B_ADD),
       "prec: additive binds tighter than shift");
    e = expr_of("a + b << c");
    ck(e_bin(e, B_SHL) && e_bin(e->u.bin.lhs, B_ADD),
       "prec: shift above additive");

    e = expr_of("a < b == c < d");
    ck(e_bin(e, B_EQ) && e_bin(e->u.bin.lhs, B_LT) && e_bin(e->u.bin.rhs, B_LT),
       "prec: relational binds tighter than equality");
    e = expr_of("a == b < c");
    ck(e_bin(e, B_EQ) && e_bin(e->u.bin.rhs, B_LT),
       "prec: comparison inside equality right operand");

    e = expr_of("a & b == c");
    ck(e_bin(e, B_AND) && e_bin(e->u.bin.rhs, B_EQ),
       "prec: equality binds tighter than &");
    e = expr_of("a ^ b & c");
    ck(e_bin(e, B_XOR) && e_bin(e->u.bin.rhs, B_AND),
       "prec: & binds tighter than ^");
    e = expr_of("a | b ^ c");
    ck(e_bin(e, B_OR) && e_bin(e->u.bin.rhs, B_XOR),
       "prec: ^ binds tighter than |");

    e = expr_of("a | b ^ c & d == e < f << g + h * i");
    ck(e_bin(e, B_OR) &&
       e_bin(e->u.bin.rhs, B_XOR) &&
       e_bin(e->u.bin.rhs->u.bin.rhs, B_AND) &&
       e_bin(e->u.bin.rhs->u.bin.rhs->u.bin.rhs, B_EQ) &&
       e_bin(e->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs, B_LT) &&
       e_bin(e->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs, B_SHL) &&
       e_bin(e->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs,
             B_ADD) &&
       e_bin(e->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs->u.bin.rhs
             ->u.bin.rhs, B_MUL),
       "prec: the complete §8.1 ladder nests in one shape");

    e = expr_of("a * b as u8");
    ck(e_bin(e, B_MUL) && e_cast(e->u.bin.rhs),
       "prec: cast binds tighter than *");
    e = expr_of("a as u8 * b");
    ck(e_bin(e, B_MUL) && e_cast(e->u.bin.lhs),
       "prec: cast on the left of *");
    e = expr_of("(a < b) & (c < d)");
    ck(e_bin(e, B_AND) && e_bin(e->u.bin.lhs, B_LT) && e_bin(e->u.bin.rhs, B_LT),
       "prec: combined conditions need parens per §8.1");

    e = expr_of("a / b % c");
    ck(e_bin(e, B_MOD) && e_bin(e->u.bin.lhs, B_DIV),
       "prec: * / % one level, left-associative");
    e = expr_of("a >> b >> c");
    ck(e_bin(e, B_SHR) && e_bin(e->u.bin.lhs, B_SHR),
       "assoc: shifts are left-associative");
}

/* ---- constant initializer subset ---- */
void test_const_init(void)
{
    ck(parse("let A: u64 = 1 + 2 * 3;") == 0, "const: arithmetic allowed");
    ck(parse("let A: i64 = -5;") == 0 && e_un(decl(0)->u.let.init, U_NEG),
       "const: unary minus allowed");
    ck(parse("let A: u64 = ~7;") == 0 && e_un(decl(0)->u.let.init, U_BNOT),
       "const: unary ~ allowed");
    ck(parse("let A: bool = true;") == 0 && e_bool(decl(0)->u.let.init, 1),
       "const: boolean literal allowed");
    ck(parse("let A: u8 = 300 as u8;") == 0 && e_cast(decl(0)->u.let.init),
       "const: as cast allowed");
    ck(parse("let A: u64 = (1 + 2) * 3;") == 0, "const: parens allowed");
    ck(parse("let A: u64 = 1 << 2 | 4 & 3 ^ 1;") == 0,
       "const: shifts and bitwise operators allowed");
    ck(parse("let A: [4]u8 = [1, 2, 3, 4];") == 0 &&
       e_arr(decl(0)->u.let.init, 4), "const: array literal allowed");
    ck(parse("let A: [2][3]u8 = [[1, 2, 3], [4, 5, 6]];") == 0 &&
       e_arr(decl(0)->u.let.init, 2) &&
       e_arr(&decl(0)->u.let.init->u.arr.elems[1], 3),
       "const: nested array literals");

    err_at("let A: u64 = B;", "B", "identifier in constant initializer",
           "const reject: identifier");
    err_at("let A: u64 = f();", "f(", "call in constant initializer",
           "const reject: call");
    err_at("let A: u64 = V[0];", "V[", "index in constant initializer",
           "const reject: index");
    err_at("let A: u64 = *P;", "*", "operator '*' in constant initializer",
           "const reject: deref");
    err_at("let A: u64 = &B;", "&", "operator '&' in constant initializer",
           "const reject: address-of");
    err_at("let A: u64 = !B;", "!", "operator '!' in constant initializer",
           "const reject: not");
    err_at("let A: u64 = 1 < 2;", "1 < 2", "operator '<' in constant initializer",
           "const reject: less");
    err_at("let A: u64 = 1 == 2;", "1 ==",
           "operator '==' in constant initializer", "const reject: equal");
    err_at("let A: u64 = 1 != 2;", "1 !=",
           "operator '!=' in constant initializer", "const reject: not-equal");
    err_at("let A: u64 = [B];", "B", "identifier in constant initializer",
           "const reject: inside array literal");
    err_at("let A: u64 = f() as u64;", "f(", "call in constant initializer",
           "const reject: inside cast operand");
    err_at("let A: u64 = 1 + 2 < 3;", "1 + 2 < 3",
           "operator '<' in constant initializer",
           "const reject: nested under allowed operators");

    ck(parse("fn f() { let y: u64 = x; }") == 0,
       "const: local let initializers are unrestricted");
}
