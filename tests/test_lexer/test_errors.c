/* test_lexer: test_errors, test_smoke_all_kinds. */

#include "suite.h"

/* ---- lexical errors: report position and message, then stop ---- */
void test_errors(void)
{
    /* a character that cannot start any token (syntax.md §3.6) */
    err_at("@", 1, 1, "error char @");
    err_at("  @", 1, 3, "error char after spaces");
    err_at("$ . ? \" ' \\", 1, 1, "error char $ first");
    err_at("#", 1, 1, "error char #");
    err_at("\n\n#", 3, 1, "error char position line 3");
    err_at("\x01", 1, 1, "error byte control 0x01");
    err_at("\x0B", 1, 1, "error byte vertical tab is not whitespace");
    err_at("\x7F", 1, 1, "error byte DEL");
    err_at("\xC3\xA9", 1, 1, "error byte non-ASCII (UTF-8 lead)");
    err_at("x \xC3\xA9", 1, 3, "error byte non-ASCII after token");

    /* hex/binary prefixes commit the token: at least one digit is required
       after 0x and 0b (syntax.md §3.4) */
    err_at("0x", 1, 1, "error hex bare prefix at EOF");
    err_at("0xg", 1, 1, "error hex prefix no digit");
    err_at("0x + 1", 1, 1, "error hex prefix space");
    err_at("0b", 1, 1, "error bin bare prefix at EOF");
    err_at("0b2", 1, 1, "error bin prefix no binary digit");
    err_at("\nlet x = 0x;\n", 2, 9, "error hex prefix position");

    /* tokens before the error were produced; the error is then final */
    ck(lex("1+@") == 1 && N == 2 && int_is(0, 1, 0) && kind_is(1, TK_PLUS),
       "error stop: tokens before the error remain");
    check(L.err_line == 1 && L.err_col == 3, "error stop: position of @");

    /* sticky: no token after the error, no recovery */
    {
        Token t;
        memset(&t, 0xAB, sizeof t);
        check(lexer_next(&L, &t) == 1, "sticky: next call returns 1");
        check(t.kind == (u8)0xAB && t.int_of == (u8)0xAB && t.pad == (u16)0xABAB,
              "sticky: token untouched");
        check(L.err_line == 1 && L.err_col == 3, "sticky: error fields stable");
        check(L.err_msg[0] != 0, "sticky: message set");
    }

    /* error messages distinguish the cases */
    ck(lex("@") == 1 && strcmp(L.err_msg, "unexpected character '@'") == 0,
       "message: printable character");
    ck(lex("\x01") == 1 && strcmp(L.err_msg, "unexpected byte 0x01") == 0,
       "message: control byte in hex");
    ck(lex("\xC3\xA9") == 1 && strcmp(L.err_msg, "unexpected byte 0xC3") == 0,
       "message: non-ASCII byte in hex");
    ck(lex("0x") == 1 &&
       strcmp(L.err_msg, "invalid hexadecimal literal: no digit after 0x") == 0,
       "message: hex prefix");
    ck(lex("0b") == 1 &&
       strcmp(L.err_msg, "invalid binary literal: no digit after 0b") == 0,
       "message: binary prefix");

    /* pad is always 0 and int_of 0 outside TK_INT_LIT */
    ck(lex("let fn ( ) 1 x") == 0, "fields: clean run");
    {
        int i, ok = 1;
        for (i = 0; i < N; i++)
            if (T[i].pad != 0 || (T[i].kind != TK_INT_LIT && T[i].int_of != 0))
                ok = 0;
        ck(ok, "fields: pad 0 everywhere, int_of only on TK_INT_LIT");
    }
}

/* ---- smoke test: every one of the 56 kinds appears in one stream ---- */
const char *SMOKE =
    "// every construct lexes\n"
    "let FB: *u8 = 0xB8000 as *u8;\n"
    "let mut POKED: u64 = 0;\n"
    "let MASK: [4]u8 = [1, 2, 4, 8];\n"
    "struct Point { x: u32, y: u32 }\n"
    "union Cell { whole: u64, byte: u8, halves: [2]u32 }\n"
    "let mut ORIGIN: Point = { x: 0, y: 0 };\n"
    "let mut CELL: Cell = { whole: 0 };\n"
    "fn poke(addr: u64, byte: u8) {\n"
    "    let p: *u8 = addr as *u8;\n"
    "    *p = byte;\n"
    "    return;\n"
    "}\n"
    "fn main() -> i32 {\n"
    "    let mut i: u32 = 0;\n"
    "    while i < 10 {\n"
    "        if i == 2 { i = i + 1; continue; } else { break; }\n"
    "        if i > 0 & i <= 3 | false { i = i + 1; }\n"
    "        if true { POKED = POKED + (i % 3) - (i / 2) * (1 << 2);\n"
    "                  POKED = POKED >> 1 ^ ~i;\n"
    "                  i = i >= 2;\n"
    "        }\n"
    "    }\n"
    "    ORIGIN.y = ORIGIN.x;\n"
    "    CELL.byte = CELL.halves[0];\n"
    "    let neg: i64 = -1;\n"
    "    let s16: i16 = -2;\n"
    "    let u16v: u16 = 0xFFFF;\n"
    "    let t: i8 = ~0 as i8 ^ 0b1010;\n"
    "    let ok: bool = (POKED != 0) & !(false) | (true);\n"
    "    return 0;\n"
    "}\n";

void test_smoke_all_kinds(void)
{
    int seen[TK_EOF + 1];
    int i, ok = 1;
    memset(seen, 0, sizeof seen);
    ck(lex(SMOKE) == 0, "smoke: clean run");
    ck(kind_is(N - 1, TK_EOF), "smoke: ends in EOF");
    ck(span_is(N - 1, 33, 1), "smoke: EOF span on the final line");
    for (i = 0; i < N; i++) {
        if (T[i].pad != 0)
            ok = 0;
        seen[T[i].kind] = 1;
    }
    ck(ok, "smoke: pad 0 on every token");
    for (i = 0; i <= (int)TK_EOF; i++) {
        char buf[64];
        sprintf(buf, "smoke: token kind %d seen", i);
        ck(seen[i] == 1, buf);
    }
}
