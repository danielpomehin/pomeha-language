/* test_parser_errors: test_example. */

#include "suite.h"

void test_example(void)
{
    const Decl *d;
    const Block *main_body;
    const Stmt *st;
    const Expr *e;

    ck(parse(EXAMPLE) == 0, "example: the annotated §15 program parses");
    ck(PR->ndecls == 13, "example: 13 top-level items in source order");
    ck(PR->decls != NULL, "example: flat declaration list allocated");

    d = decl(0);   /* let FB: *u8 = 0xB8000 as *u8; */
    ck(d->kind == DE_LET && d->mut == 0 && d->span.line == 8 && d->span.col == 1,
       "example: FB span on line 8");
    ck(test_parser_errors_ty_ptr(d->u.let.ty) && test_parser_errors_ty_prim(d->u.let.ty->u.inner, PR_U8),
       "example: FB type *u8");
    ck(e_cast(d->u.let.init) && esp(d->u.let.init, 8, 15) &&
       e_int(d->u.let.init->u.cast.operand, 0xB8000, 0),
       "example: FB init is a cast from the hex literal");

    d = decl(1);
    ck(d->kind == DE_LET && d->mut == 1 && test_parser_errors_ty_prim(d->u.let.ty, PR_U64) &&
       e_int(d->u.let.init, 0, 0), "example: POKED is a mutable u64 global");

    d = decl(2);
    ck(ty_arr(d->u.let.ty, 4, 0) && test_parser_errors_ty_prim(d->u.let.ty->u.arr.elem, PR_U8) &&
       e_arr(d->u.let.init, 4) && e_int(&d->u.let.init->u.arr.elems[3], 8, 0),
       "example: MASK is [4]u8 with four elements");

    d = decl(3);
    ck(ty_arr(d->u.let.ty, 2, 0) && ty_arr(d->u.let.ty->u.arr.elem, 3, 0) &&
       e_arr(d->u.let.init, 2) && e_arr(&d->u.let.init->u.arr.elems[1], 3),
       "example: GRID is [2][3]u8 with nested array literals");

    d = decl(4);   /* fn poke */
    ck(d->kind == DE_FN && d->u.fn.nparams == 2 && d->u.fn.ret == NULL &&
       body_of(d)->nstmts == 3, "example: poke is void with two params");
    ck(test_parser_errors_ty_prim(d->u.fn.params[0].ty, PR_U64) && test_parser_errors_ty_prim(d->u.fn.params[1].ty, PR_U8),
       "example: poke param types");
    st = stmt(body_of(d), 0);
    ck(st->kind == ST_LET && test_parser_errors_ty_ptr(st->u.let.ty) && e_cast(st->u.let.init),
       "example: poke let p is a cast");
    st = stmt(body_of(d), 1);
    ck(st->kind == ST_ASSIGN && e_un(st->u.assign.target, U_DEREF) &&
       e_ident(st->u.assign.target->u.un.operand, "p"),
       "example: *p = byte derefs the target");
    ck(stmt(body_of(d), 2)->kind == ST_RETURN &&
       stmt(body_of(d), 2)->u.ret.value == NULL,
       "example: poke ends with a bare return");

    d = decl(5);   /* fn clear_slot(slot: **u8) */
    ck(test_parser_errors_ty_ptr(d->u.fn.params[0].ty) && test_parser_errors_ty_ptr(d->u.fn.params[0].ty->u.inner),
       "example: clear_slot takes **u8");
    st = stmt(body_of(d), 0);
    ck(e_un(st->u.assign.target, U_DEREF) &&
       e_un(st->u.assign.target->u.un.operand, U_DEREF),
       "example: **slot = 0 is a double deref target");

    d = decl(6);   /* fn bit_count */
    ck(d->u.fn.ret != NULL && test_parser_errors_ty_prim(d->u.fn.ret, PR_U32),
       "example: bit_count returns u32");
    st = stmt(body_of(d), 2);
    ck(st->kind == ST_WHILE && e_bin(st->u.wh.cond, B_NE) &&
       e_int(st->u.wh.cond->u.bin.rhs, 0, 0),
       "example: while v != 0 condition");
    ck(stmt(st->u.wh.body, 0)->kind == ST_ASSIGN &&
       e_bin(stmt(st->u.wh.body, 0)->u.assign.value, B_ADD) &&
       e_bin(stmt(st->u.wh.body, 0)->u.assign.value->u.bin.rhs, B_AND),
       "example: n = n + (v & 1) shape");

    d = decl(7);   /* fn scramble */
    st = stmt(body_of(d), 3);
    ck(st->kind == ST_LET && e_bin(st->u.let.init, B_OR) &&
       e_bin(st->u.let.init->u.bin.lhs, B_LT) &&
       e_bin(st->u.let.init->u.bin.rhs, B_GT),
       "example: (a < 0) | (b > 0) eager or");
    st = stmt(body_of(d), 4);
    ck(st->kind == ST_IF && st->u.ifsel.else_blk == NULL,
       "example: scramble's if has no else");
    st = stmt(body_of(d), 5);
    ck(e_bin(st->u.ret.value, B_ADD) && e_bin(st->u.ret.value->u.bin.lhs, B_SUB),
       "example: a - b + c is left-associative");

    d = decl(9);   /* fn clamp */
    st = stmt(body_of(d), 0);
    ck(st->kind == ST_IF && e_bin(st->u.ifsel.cond, B_LE) &&
       e_un(st->u.ifsel.cond->u.bin.rhs, U_NEG) &&
       e_int(st->u.ifsel.cond->u.bin.rhs->u.un.operand, 10, 0),
       "example: if x <= -10 has a negative constant");

    d = decl(11);  /* fn sum_row */
    ck(test_parser_errors_ty_ptr(d->u.fn.params[0].ty) &&
       ty_arr(d->u.fn.params[0].ty->u.inner, 4, 0),
       "example: sum_row takes *[4]u8");
    st = stmt(stmt(body_of(d), 2)->u.wh.body, 2);
    ck(st->kind == ST_ASSIGN && e_bin(st->u.assign.value, B_ADD) &&
       e_cast(st->u.assign.value->u.bin.rhs) &&
       e_index(st->u.assign.value->u.bin.rhs->u.cast.operand) &&
       e_un(st->u.assign.value->u.bin.rhs->u.cast.operand->u.idx.base, U_DEREF),
       "example: total = total + ((*row)[i] as u32) shape");

    d = decl(12);  /* fn main */
    main_body = body_of(d);
    ck(d->u.fn.ret != NULL && test_parser_errors_ty_prim(d->u.fn.ret, PR_I32) &&
       d->u.fn.nparams == 0 && main_body->nstmts == 17,
       "example: main has signature () -> i32 and 17 statements");

    st = stmt(main_body, 0);
    ck(st->kind == ST_LET && st->mut == 1 && test_parser_errors_ty_ptr(st->u.let.ty) &&
       e_cast(st->u.let.init), "example: let mut cursor with a cast init");

    st = stmt(main_body, 1);
    ck(st->kind == ST_IF && st->u.ifsel.else_blk == NULL &&
       e_bin(st->u.ifsel.cond, B_EQ) && e_cast(st->u.ifsel.cond->u.bin.rhs) &&
       test_parser_errors_ty_ptr(st->u.ifsel.cond->u.bin.rhs->u.cast.ty),
       "example: if cursor == (0 as *u8) has no else");

    e = stmt(main_body, 7)->u.call.args;   /* clear_slot(&p); */
    ck(stmt(main_body, 7)->kind == ST_CALL &&
       stmt(main_body, 7)->u.call.nargs == 1 && e_un(&e[0], U_ADDR),
       "example: clear_slot(&p) passes the address-of");

    e = stmt(main_body, 10)->u.let.init;   /* let g: u8 = GRID[0][2]; */
    ck(e_index(e) && e_index(e->u.idx.base) && e_ident(e->u.idx.base->u.idx.base, "GRID"),
       "example: GRID[0][2] is a chained index read");

    st = stmt(main_body, 14);
    ck(st->kind == ST_WHILE && stmt(st->u.wh.body, 0)->kind == ST_ASSIGN &&
       e_bool(stmt(st->u.wh.body, 0)->u.assign.value, 0),
       "example: while ok { ok = false; }");

    e = stmt(main_body, 15)->u.let.init;   /* let flags_ok: bool = ... */
    ck(e_bin(e, B_AND) && e_bin(e->u.bin.lhs, B_AND) &&
       e_un(e->u.bin.rhs, U_NOT) && e_bin(e->u.bin.rhs->u.un.operand, B_NE),
       "example: flags_ok chain ends in !(g != 3)");
    ck(e_bin(e->u.bin.lhs->u.bin.lhs, B_AND) &&
       e_bin(e->u.bin.lhs->u.bin.rhs, B_EQ) &&
       e_un(e->u.bin.lhs->u.bin.rhs->u.bin.rhs, U_NEG),
       "example: (n == 8) & (s == 5) & (c == -10) grouping");
}
