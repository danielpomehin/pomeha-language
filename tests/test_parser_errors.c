/* test_parser_errors.c — host unit tests for the stage 2 error model
   (own main, no test framework). Covers exact error positions and
   messages, the sticky first-error stop, node spans over whole programs,
   the nesting and chain limits (with generated oversized sources), the
   arena accounting and the annotated §15 example program. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/parser.h"

static int g_fail = 0;



static void check(int ok, const char *name)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fail++;
    }
}



static void ck(int ok, const char *name)
{
    check(ok, name);
}



static Parser P;


static const Program *PR;


static const char *SRC;

   /* source of the current run, for slice checks */

/* Parse the whole string: 0 = clean run, 1 = first error recorded. */
static int parse(const char *src)
{
    SRC = src;
    parser_init(&P, 0, (const u8 *)src, (u32)strlen(src));
    PR = parser_run(&P);
    return PR ? 0 : 1;
}



static const Decl *decl(int i)
{
    return &PR->decls[i];
}



static const Block *body_of(const Decl *d)
{
    return d->u.fn.body;
}



static const Stmt *stmt(const Block *b, int i)
{
    return &b->stmts[i];
}



/* Parse "fn f() -> u64 { return EXPR; }" and return the return value. */
static const Expr *expr_of(const char *inner)
{
    static char buf[4096];
    sprintf(buf, "fn f() -> u64 { return %s; }", inner);
    if (parse(buf) != 0)
        return NULL;
    return stmt(body_of(decl(0)), 0)->u.ret.value;
}



/* ---- expression / type inspection helpers ---- */

static int e_int(const Expr *e, u64 v, int of)
{
    return e && e->kind == EX_INT_LIT && e->u.int_val == v && e->int_of == (u8)of;
}



static int e_bool(const Expr *e, int v)
{
    return e && e->kind == EX_BOOL_LIT && e->u.bool_val == (u8)v;
}



static int e_ident(const Expr *e, const char *s)
{
    return e && e->kind == EX_IDENT && e->u.name.len == strlen(s) &&
           memcmp(SRC + e->u.name.off, s, strlen(s)) == 0;
}



static int e_un(const Expr *e, int op)
{
    return e && e->kind == EX_UNARY && e->op == (u8)op;
}



static int e_bin(const Expr *e, int op)
{
    return e && e->kind == EX_BINARY && e->op == (u8)op;
}



static int e_cast(const Expr *e)
{
    return e && e->kind == EX_CAST;
}



static int e_call(const Expr *e, u32 n)
{
    return e && e->kind == EX_CALL && e->u.call.nargs == n;
}



static int e_index(const Expr *e)
{
    return e && e->kind == EX_INDEX;
}



static int e_arr(const Expr *e, u32 n)
{
    return e && e->kind == EX_ARRAY_LIT && e->u.arr.nelems == n;
}



static int esp(const Expr *e, u32 line, u32 col)
{
    return e && e->span.file == 0 && e->span.line == line && e->span.col == col;
}



static int ty_prim(const Type *t, int prim)
{
    return t && t->kind == TY_PRIM && t->prim == (u8)prim;
}



static int ty_ptr(const Type *t)
{
    return t && t->kind == TY_PTR;
}



static int ty_arr(const Type *t, u64 len, int of)
{
    return t && t->kind == TY_ARRAY && t->u.arr.len == len && t->int_of == (u8)of;
}



static int ssp(const Stmt *s, u32 line, u32 col)
{
    return s && s->span.file == 0 && s->span.line == line && s->span.col == col;
}



/* Locate needle in src (NULL needle = the end-of-file position) and report
   its 1-based line and byte column, the way the lexer tracks positions. */
static void pos_of(const char *src, const char *needle, u32 *line, u32 *col)
{
    const char *p = needle ? strstr(src, needle) : src + strlen(src);
    const char *ls = p;
    const char *q = src;
    u32 l = 1;
    while (ls > src && ls[-1] != '\n')
        ls--;
    while (q < ls) {
        if (*q++ == '\n')
            l++;
    }
    *line = l;
    *col = (u32)(p - ls) + 1;
}



static u32 sl(const char *src, const char *needle)
{
    u32 l, c;
    pos_of(src, needle, &l, &c);
    return l;
}



static u32 sc(const char *src, const char *needle)
{
    u32 l, c;
    pos_of(src, needle, &l, &c);
    return c;
}



static void err_at(const char *src, const char *needle, const char *msg,
                   const char *name)
{
    char buf[256];
    u32 line, col;
    if (parse(src) != 1) {
        sprintf(buf, "%s (error reported)", name);
        check(0, buf);
        return;
    }
    pos_of(src, needle, &line, &col);
    sprintf(buf, "%s (position)", name);
    check(P.err == 1 && P.err_line == line && P.err_col == col, buf);
    sprintf(buf, "%s (message)", name);
    check(P.err_msg != NULL && strcmp(P.err_msg, msg) == 0, buf);
}



/* ---- arena use ---- */

/* ---- depth limits, per-block statement counting, parameter lists ---- */

static char LIM[1 << 16];



static void rep_str(char *dst, const char *unit, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        strcpy(dst, unit);
        dst += strlen(unit);
    }
    *dst = 0;
}



/* ---- smoke: the annotated example of docs/syntax.md §15 ---- */

static const char *EXAMPLE =
    "// ============================================================\n"
    "// pomeha v0.1 - annotated example: every construct, one file.\n"
    "// ============================================================\n"
    "\n"
    "// ---- globals: \"let\" at top level, constant initializer only ----\n"
    "\n"
    "// Immutable global pointer: hex literal, explicit int -> pointer cast.\n"
    "let FB: *u8 = 0xB8000 as *u8;\n"
    "\n"
    "// Mutable global: initializer mandatory, no zero-fill.\n"
    "let mut POKED: u64 = 0;\n"
    "\n"
    "// Immutable global array: array literal, exactly 4 elements of u8.\n"
    "let MASK: [4]u8 = [1, 2, 4, 8];\n"
    "\n"
    "// Array of arrays with nested array literals.\n"
    "let GRID: [2][3]u8 = [[1, 2, 3], [4, 5, 6]];\n"
    "\n"
    "// ---- functions ----\n"
    "\n"
    "// Void function: no \"->\" clause; body ends with a bare \"return;\".\n"
    "// Parameters are immutable and always annotated.\n"
    "fn poke(addr: u64, byte: u8) {\n"
    "    let p: *u8 = addr as *u8;   // int -> pointer cast (value mod 2^64)\n"
    "    *p = byte;                  // deref as assignment target\n"
    "    return;\n"
    "}\n"
    "\n"
    "// Pointer to pointer: a \"**u8\" parameter, double deref writes the u8.\n"
    "fn clear_slot(slot: **u8) {\n"
    "    **slot = 0;\n"
    "    return;\n"
    "}\n"
    "\n"
    "// Counts set bits.\n"
    "fn bit_count(x: u32) -> u32 {\n"
    "    let mut n: u32 = 0;\n"
    "    let mut v: u32 = x;\n"
    "    while v != 0 {              // condition must be bool\n"
    "        n = n + (v & 1);        // & on integers: bitwise AND\n"
    "        v = v >> 1;             // shift right, count mod 32\n"
    "    }\n"
    "    return n;\n"
    "}\n"
    "\n"
    "// Signed ops: ~ ^ << on i16, eager | on bool, parens around comparisons.\n"
    "fn scramble(x: i16) -> i16 {\n"
    "    let a: i16 = ~x;                    // bitwise NOT, same width\n"
    "    let b: i16 = x ^ 0x00FF;            // xor with a hex literal\n"
    "    let c: i16 = x << 2;                // shift left, count mod 16\n"
    "    let d: bool = (a < 0) | (b > 0);    // eager |, no short-circuit\n"
    "    if d {\n"
    "        return c;\n"
    "    }\n"
    "    return a - b + c;                   // binary - and +, left-associative\n"
    "}\n"
    "\n"
    "// Truncating signed division: % takes the sign of the dividend.\n"
    "fn divmod(x: i32, y: i32) -> i32 {\n"
    "    let q: i32 = x / y;         // divisor 0 raises #DE (defined, x86_64)\n"
    "    let r: i32 = x % y;\n"
    "    return q + r;\n"
    "}\n"
    "\n"
    "// Relational operators with negative literal constants.\n"
    "fn clamp(x: i32) -> i32 {\n"
    "    if x <= -10 {\n"
    "        return -10;\n"
    "    }\n"
    "    if x >= 10 {\n"
    "        return 10;\n"
    "    }\n"
    "    return x;\n"
    "}\n"
    "\n"
    "// Narrowing and widening casts; all wrapping is mod 2^width.\n"
    "fn cast_demo(w: u32) -> u8 {\n"
    "    let small: u8 = w as u8;    // 70000 becomes 112 (mod 256)\n"
    "    let wide: i64 = w as i64;   // widening keeps the value\n"
    "    let back: u8 = wide as u8;  // narrowing keeps the low 8 bits\n"
    "    let mid: u16 = w as u16;    // mod 65536\n"
    "    let neg: i64 = -1;          // unary minus on a literal\n"
    "    let tiny: i8 = -128;        // minimum of i8\n"
    "    let lo: u8 = 0b11110000;    // binary literal\n"
    "    return small + back + neg as u8 + mid as u8 + tiny as u8 + lo;\n"
    "}\n"
    "\n"
    "// Loop with break and continue; indexing through a pointer to array.\n"
    "fn sum_row(row: *[4]u8) -> u32 {\n"
    "    let mut total: u32 = 0;\n"
    "    let mut i: u64 = 0;\n"
    "    while i < 4 {\n"
    "        if i == 1 {\n"
    "            i = i + 1;\n"
    "            continue;                    // skip element 1\n"
    "        }\n"
    "        if i == 3 {\n"
    "            break;                       // leave the loop\n"
    "        }\n"
    "        total = total + ((*row)[i] as u32);   // (*p)[i]: explicit deref\n"
    "        i = i + 1;\n"
    "    }\n"
    "    return total;\n"
    "}\n"
    "\n"
    "// ---- entry point ----\n"
    "\n"
    "// Exactly one main, exactly this signature; the i32 result is the exit code.\n"
    "fn main() -> i32 {\n"
    "    let mut cursor: *u8 = 0 as *u8;     // no null literal: cast from 0\n"
    "    if cursor == (0 as *u8) {           // pointer equality, same pointee\n"
    "        cursor = FB;                    // read an immutable global\n"
    "    }\n"
    "    *cursor = 0x2A;                     // raw store through the pointer\n"
    "\n"
    "    poke(FB as u64 + 1, 0x41);          // call statement: result discarded\n"
    "    POKED = POKED + 1;                  // mutable global assignment\n"
    "\n"
    "    let cell: u8 = 9;\n"
    "    let p: *u8 = &cell;                 // address-of a local\n"
    "    clear_slot(&p);                     // &p is **u8; cell is 0 afterwards\n"
    "\n"
    "    let n: u32 = bit_count(0xF0F0);     // 8 set bits; literal fits u32\n"
    "    let s: u32 = sum_row(&MASK);        // &MASK is *[4]u8\n"
    "    let g: u8 = GRID[0][2];             // indexes are u64 (literals fit)\n"
    "    let c: i32 = clamp(-25);            // -10\n"
    "    let cd: u8 = cast_demo(70000);\n"
    "\n"
    "    let mut ok: bool = true;\n"
    "    while ok {                          // while over a bool binding\n"
    "        ok = false;                     // runs exactly once\n"
    "    }\n"
    "\n"
    "    // Eager &, ! on bool; parentheses are mandatory around comparisons.\n"
    "    let flags_ok: bool = (n == 8) & (s == 5) & (c == -10) & !(g != 3);\n"
    "\n"
    "    if flags_ok {\n"
    "        return 0;\n"
    "    } else {\n"
    "        return 1;\n"
    "    }\n"
    "}\n";



/* ---- spans ---- */

static void test_spans(void)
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

static void test_errors(void)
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



static void test_sticky(void)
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



static void test_limits(void)
{
    char *p;
    int i;

    /* nesting: parentheses */
    p = LIM;
    p += sprintf(p, "fn main() -> i32 { return ");
    rep_str(p, "(", 100); p += 100;
    p += sprintf(p, "1");
    rep_str(p, ")", 100); p += 100;
    sprintf(p, "; }");
    ck(parse(LIM) == 0, "limits: 100 nested parentheses parse");

    p = LIM;
    p += sprintf(p, "fn main() -> i32 { return ");
    rep_str(p, "(", 200); p += 200;
    p += sprintf(p, "1");
    rep_str(p, ")", 200); p += 200;
    sprintf(p, "; }");
    ck(parse(LIM) == 1 && P.err_msg != NULL &&
       strcmp(P.err_msg, "nesting too deep (limit 128)") == 0,
       "limits: 200 nested parentheses are a clean error");

    /* nesting: prefix operators, lvalue derefs, array types, pointer types, blocks */
    p = LIM;
    p += sprintf(p, "fn main() -> i32 { return ");
    rep_str(p, "-", 5000); p += 5000;
    sprintf(p, "1; }");
    ck(parse(LIM) == 1 && strcmp(P.err_msg, "nesting too deep (limit 128)") == 0,
       "limits: 5000 prefix operators are a clean error");

    p = LIM;
    p += sprintf(p, "fn main() -> i32 { let mut x: i32 = 0; ");
    rep_str(p, "*", 5000); p += 5000;
    sprintf(p, "x = 1; return 0; }");
    ck(parse(LIM) == 1 && strcmp(P.err_msg, "nesting too deep (limit 128)") == 0,
       "limits: 5000 deref targets are a clean error");

    p = LIM;
    p += sprintf(p, "fn main() -> i32 { let x: ");
    rep_str(p, "[1]", 5000); p += 15000;
    sprintf(p, "i32 = 0; return 0; }");
    ck(parse(LIM) == 1 && strcmp(P.err_msg, "nesting too deep (limit 128)") == 0,
       "limits: 5000 nested array types are a clean error");

    p = LIM;
    p += sprintf(p, "fn main() -> i32 { let x: ");
    rep_str(p, "*", 5000); p += 5000;
    sprintf(p, "i32 = 0; return 0; }");
    ck(parse(LIM) == 1 && strcmp(P.err_msg, "nesting too deep (limit 128)") == 0,
       "limits: 5000 pointer stars are a clean error");

    p = LIM;
    p += sprintf(p, "fn main() -> i32 { ");
    rep_str(p, "if true { ", 5000); p += 10 * 5000;
    rep_str(p, "} ", 5000); p += 2 * 5000;
    sprintf(p, "return 0; }");
    ck(parse(LIM) == 1 && strcmp(P.err_msg, "nesting too deep (limit 128)") == 0,
       "limits: 5000 nested blocks are a clean error");

    /* chains: exactly 128 links are accepted, 129 are not */
    for (i = 128; i <= 129; i++) {
        p = LIM;
        p += sprintf(p, "fn main() -> i32 { let x: i64 = 1; let y: i64 = x");
        rep_str(p, " + x", i); p += 4 * i;
        sprintf(p, "; return 0; }");
        if (i == 128)
            ck(parse(LIM) == 0, "limits: a chain of 128 binary operators parses");
        else
            ck(parse(LIM) == 1 && strcmp(P.err_msg, "expression chain too long (limit 128)") == 0,
               "limits: a chain of 129 binary operators is a clean error");
    }
    p = LIM;
    p += sprintf(p, "fn main() -> i32 { let x: i64 = 1; let y: i64 = x");
    rep_str(p, " as i64", 300); p += 7 * 300;
    sprintf(p, "; return 0; }");
    ck(parse(LIM) == 1 && strcmp(P.err_msg, "expression chain too long (limit 128)") == 0,
       "limits: 300 chained casts are a clean error");
    p = LIM;
    p += sprintf(p, "fn main() -> i32 { let x: i64 = 1; let y: i64 = (x)");
    rep_str(p, "[0]", 300); p += 3 * 300;
    sprintf(p, "; return 0; }");
    ck(parse(LIM) == 1 && strcmp(P.err_msg, "expression chain too long (limit 128)") == 0,
       "limits: 300 chained index suffixes are a clean error");

    /* statement counting stops at the block's own closing brace: AST memory
       grows linearly with the number of functions, not quadratically */
    p = LIM;
    for (i = 0; i < 1500; i++)
        p += sprintf(p, "fn f%d() -> i32 { return 1; }\n", i);
    ck(parse(LIM) == 0, "limits: 1500 small functions parse");
    ck(P.ast_arena.used < (1u << 20), "limits: AST size is linear in the number of functions");

    /* parameter lists reject a trailing comma like every other list */
    err_at("fn f(a: i32,) -> i32 { return a; }", ")",
           "expected identifier, found ')'", "params: trailing comma");
    err_at("let x: i32 = 1; 5", "5",
           "expected 'fn', 'let', 'struct' or 'union', found integer literal",
           "program: dispatch error lists all four item kinds");
}



static void test_arena(void)
{
    static _Alignas(8) u8 buf[64];
    Arena a;

    a.base = buf;
    a.cap = 64;
    a.used = 0;
    ck(arena_alloc(&a, 0) == buf && a.used == 0,
       "arena: size 0 returns the current position, no bump");
    ck(arena_alloc(&a, 1) == buf && a.used == 8,
       "arena: size 1 rounds up to 8");
    ck(((unsigned long)(buf + 8) & 7) == 0, "arena: positions stay 8-aligned");
    ck(arena_alloc(&a, 9) == buf + 8 && a.used == 24,
       "arena: size 9 rounds up to 16, bump is contiguous");
    ck(arena_alloc(&a, 41) == NULL && a.used == 24,
       "arena: exhaustion returns NULL without a partial bump");
    ck(arena_alloc(&a, 40) == buf + 24 && a.used == 64,
       "arena: exact fit reaches the cap");
    arena_reset(&a);
    ck(a.used == 0, "arena: reset is a bulk free");
    ck(arena_alloc(&a, 64) == buf && a.used == 64,
       "arena: allocation after reset starts at the base");

    ck(parse("fn f() { return 1; }") == 0, "arena: clean parse");
    ck(P.ast_arena.used > 0, "arena: AST arena holds the tree after a run");
    ck(P.tok_arena.used == 0, "arena: token arena reset after a successful run");
    ck(parse("fn f() { return }") == 1, "arena: failing parse");
    ck(P.tok_arena.used > 0, "arena: token arena kept after an error (no reset)");
    ck(parse("") == 0 && P.ast_arena.used > 0 && P.tok_arena.used == 0,
       "arena: a new run starts from reset arenas");
}



static void test_example(void)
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
    ck(ty_ptr(d->u.let.ty) && ty_prim(d->u.let.ty->u.inner, PR_U8),
       "example: FB type *u8");
    ck(e_cast(d->u.let.init) && esp(d->u.let.init, 8, 15) &&
       e_int(d->u.let.init->u.cast.operand, 0xB8000, 0),
       "example: FB init is a cast from the hex literal");

    d = decl(1);
    ck(d->kind == DE_LET && d->mut == 1 && ty_prim(d->u.let.ty, PR_U64) &&
       e_int(d->u.let.init, 0, 0), "example: POKED is a mutable u64 global");

    d = decl(2);
    ck(ty_arr(d->u.let.ty, 4, 0) && ty_prim(d->u.let.ty->u.arr.elem, PR_U8) &&
       e_arr(d->u.let.init, 4) && e_int(&d->u.let.init->u.arr.elems[3], 8, 0),
       "example: MASK is [4]u8 with four elements");

    d = decl(3);
    ck(ty_arr(d->u.let.ty, 2, 0) && ty_arr(d->u.let.ty->u.arr.elem, 3, 0) &&
       e_arr(d->u.let.init, 2) && e_arr(&d->u.let.init->u.arr.elems[1], 3),
       "example: GRID is [2][3]u8 with nested array literals");

    d = decl(4);   /* fn poke */
    ck(d->kind == DE_FN && d->u.fn.nparams == 2 && d->u.fn.ret == NULL &&
       body_of(d)->nstmts == 3, "example: poke is void with two params");
    ck(ty_prim(d->u.fn.params[0].ty, PR_U64) && ty_prim(d->u.fn.params[1].ty, PR_U8),
       "example: poke param types");
    st = stmt(body_of(d), 0);
    ck(st->kind == ST_LET && ty_ptr(st->u.let.ty) && e_cast(st->u.let.init),
       "example: poke let p is a cast");
    st = stmt(body_of(d), 1);
    ck(st->kind == ST_ASSIGN && e_un(st->u.assign.target, U_DEREF) &&
       e_ident(st->u.assign.target->u.un.operand, "p"),
       "example: *p = byte derefs the target");
    ck(stmt(body_of(d), 2)->kind == ST_RETURN &&
       stmt(body_of(d), 2)->u.ret.value == NULL,
       "example: poke ends with a bare return");

    d = decl(5);   /* fn clear_slot(slot: **u8) */
    ck(ty_ptr(d->u.fn.params[0].ty) && ty_ptr(d->u.fn.params[0].ty->u.inner),
       "example: clear_slot takes **u8");
    st = stmt(body_of(d), 0);
    ck(e_un(st->u.assign.target, U_DEREF) &&
       e_un(st->u.assign.target->u.un.operand, U_DEREF),
       "example: **slot = 0 is a double deref target");

    d = decl(6);   /* fn bit_count */
    ck(d->u.fn.ret != NULL && ty_prim(d->u.fn.ret, PR_U32),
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
    ck(ty_ptr(d->u.fn.params[0].ty) &&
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
    ck(d->u.fn.ret != NULL && ty_prim(d->u.fn.ret, PR_I32) &&
       d->u.fn.nparams == 0 && main_body->nstmts == 17,
       "example: main has signature () -> i32 and 17 statements");

    st = stmt(main_body, 0);
    ck(st->kind == ST_LET && st->mut == 1 && ty_ptr(st->u.let.ty) &&
       e_cast(st->u.let.init), "example: let mut cursor with a cast init");

    st = stmt(main_body, 1);
    ck(st->kind == ST_IF && st->u.ifsel.else_blk == NULL &&
       e_bin(st->u.ifsel.cond, B_EQ) && e_cast(st->u.ifsel.cond->u.bin.rhs) &&
       ty_ptr(st->u.ifsel.cond->u.bin.rhs->u.cast.ty),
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

int main(void)
{
    test_spans();
    test_errors();
    test_sticky();
    test_limits();
    test_arena();
    test_example();
    return g_fail ? 1 : 0;
}
