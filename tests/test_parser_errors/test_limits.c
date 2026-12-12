/* test_parser_errors: test_limits, test_arena. */

#include "suite.h"

void test_limits(void)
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

void test_arena(void)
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
