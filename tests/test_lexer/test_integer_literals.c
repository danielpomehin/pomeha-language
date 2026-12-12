/* test_lexer: test_integer_literals, test_lowercase_prefixes, test_munch_splits_after_literals, test_single_char_symbols, test_two_char_symbols, test_symbol_maxi.... */

#include "suite.h"

void test_integer_literals(void)
{
    ck(lex("0 1 7 42 007") == 0, "int decimal: clean run");
    ck(int_is(0, 0, 0), "int decimal: 0");
    ck(int_is(1, 1, 0), "int decimal: 1");
    ck(int_is(2, 7, 0), "int decimal: 7");
    ck(int_is(3, 42, 0), "int decimal: 42");
    ck(int_is(4, 7, 0), "int decimal: leading zeros stay decimal (no octal)");

    ck(lex("0x0 0xff 0xFF 0x10 0x1a2B3c") == 0, "int hex: clean run");
    ck(int_is(0, 0x0, 0), "int hex: 0x0");
    ck(int_is(1, 0xff, 0), "int hex: 0xff lowercase");
    ck(int_is(2, 0xFF, 0), "int hex: 0xFF uppercase digits");
    ck(int_is(3, 0x10, 0), "int hex: 0x10");
    ck(int_is(4, 0x1a2B3c, 0), "int hex: mixed case digits");

    ck(lex("0b0 0b1 0b1011 0b11110000") == 0, "int binary: clean run");
    ck(int_is(0, 0, 0), "int binary: 0b0");
    ck(int_is(1, 1, 0), "int binary: 0b1");
    ck(int_is(2, 11, 0), "int binary: 0b1011");
    ck(int_is(3, 240, 0), "int binary: 0b11110000");

    ck(lex("18446744073709551615") == 0, "int max: clean run");
    ck(int_is(0, 18446744073709551615ULL, 0), "int max: u64 maximum, int_of 0");

    ck(lex("18446744073709551616") == 0, "int over: clean run");
    ck(int_is(0, 0, 1), "int over: 2^64 keeps int_of 1, value mod 2^64");

    ck(lex("18446744073709551617") == 0, "int over+1: clean run");
    ck(int_is(0, 1, 1), "int over+1: value mod 2^64");

    ck(lex("0x10000000000000000") == 0, "hex over: clean run");
    ck(int_is(0, 0, 1), "hex over: 2^64 flags and wraps");

    ck(lex("0xFFFFFFFFFFFFFFFFF") == 0, "hex over 17F: clean run");
    ck(int_is(0, 18446744073709551615ULL, 1),
       "hex over: 17 hex digits wrap to all ones");

    ck(lex("0b100000000000000000000000000000000000000000000000000000000000000000"
           "00000000") == 0, "bin over: clean run");
    ck(int_is(0, 0, 1), "bin over: 1 bit shifted past u64 wraps to 0");
}

void test_lowercase_prefixes(void)
{
    /* prefixes are lowercase (syntax.md §3.4): 0X/0B are not prefixes */
    ck(lex("0X1 0B1") == 0, "prefix case: clean run");
    ck(N == 5 && kind_is(4, TK_EOF), "prefix case: token count");
    ck(int_is(0, 0, 0) && ident_is(1, "X1"), "prefix case: 0X1 -> 0, X1");
    ck(int_is(2, 0, 0) && ident_is(3, "B1"), "prefix case: 0B1 -> 0, B1");
}

void test_munch_splits_after_literals(void)
{
    /* maximal munch inside a token form: digits are consumed greedily, the
       run stops at the first non-digit and the next token starts there */
    ck(lex("0b12") == 0 && N == 3, "munch: 0b12 -> 0b1, 2");
    ck(int_is(0, 1, 0) && int_is(1, 2, 0), "munch: 0b12 values");
    ck(lex("0x1g") == 0 && N == 3, "munch: 0x1g -> 0x1, g");
    ck(int_is(0, 1, 0) && ident_is(1, "g"), "munch: 0x1g tokens");
    ck(lex("123abc") == 0 && N == 3, "munch: 123abc -> 123, abc");
    ck(int_is(0, 123, 0) && ident_is(1, "abc"), "munch: 123abc tokens");
    ck(lex("1_0") == 0 && N == 3, "munch: 1_0 -> 1, _0 (no underscores)");
    ck(int_is(0, 1, 0) && ident_is(1, "_0"), "munch: 1_0 tokens");
}

/* ---- symbols ---- */
void test_single_char_symbols(void)
{
    static const int ks[22] = { TK_LPAREN, TK_RPAREN, TK_LBRACE, TK_RBRACE,
        TK_LBRACKET, TK_RBRACKET, TK_COMMA, TK_SEMI, TK_COLON, TK_ASSIGN,
        TK_LT, TK_GT, TK_PLUS, TK_MINUS, TK_STAR, TK_SLASH, TK_PERCENT,
        TK_AMP, TK_PIPE, TK_CARET, TK_TILDE, TK_BANG };
    static const char *src =
        "( ) { } [ ] , ; : = < > + - * / % & | ^ ~ !";
    int i;
    ck(lex(src) == 0, "symbols 1-char: clean run");
    ck(N == 23 && kind_is(22, TK_EOF), "symbols 1-char: 22 tokens then EOF");
    for (i = 0; i < 22; i++) {
        char buf[64];
        sprintf(buf, "symbols 1-char: kind %d", i);
        ck(kind_is(i, ks[i]), buf);
        ck(T[i].v.name.len == 0 && T[i].v.name.off == 0, "symbols 1-char: no slice");
    }
}

void test_two_char_symbols(void)
{
    static const int ks[7] = { TK_ARROW, TK_EQ, TK_NE, TK_LE, TK_GE, TK_SHL, TK_SHR };
    int i;
    ck(lex("-> == != <= >= << >>") == 0, "symbols 2-char: clean run");
    ck(N == 8 && kind_is(7, TK_EOF), "symbols 2-char: 7 tokens then EOF");
    for (i = 0; i < 7; i++) {
        char buf[64];
        sprintf(buf, "symbols 2-char: kind %d", i);
        ck(kind_is(i, ks[i]), buf);
    }
}

void test_symbol_maximal_munch(void)
{
    /* maximal munch (syntax.md §3.6): the longest match wins */
    ck(lex("->-") == 0 && N == 3 && kind_is(0, TK_ARROW) && kind_is(1, TK_MINUS),
       "munch symbols: -> then -");
    ck(lex("=-") == 0 && N == 3 && kind_is(0, TK_ASSIGN) && kind_is(1, TK_MINUS),
       "munch symbols: = then -");
    ck(lex("===") == 0 && N == 3 && kind_is(0, TK_EQ) && kind_is(1, TK_ASSIGN),
       "munch symbols: == then =");
    ck(lex("!==") == 0 && N == 3 && kind_is(0, TK_NE) && kind_is(1, TK_ASSIGN),
       "munch symbols: != then =");
    ck(lex("<<<") == 0 && N == 3 && kind_is(0, TK_SHL) && kind_is(1, TK_LT),
       "munch symbols: << then <");
    ck(lex(">>>") == 0 && N == 3 && kind_is(0, TK_SHR) && kind_is(1, TK_GT),
       "munch symbols: >> then >");
    ck(lex("<<=") == 0 && N == 3 && kind_is(0, TK_SHL) && kind_is(1, TK_ASSIGN),
       "munch symbols: << then =");
    ck(lex("<==") == 0 && N == 3 && kind_is(0, TK_LE) && kind_is(1, TK_ASSIGN),
       "munch symbols: <= then =");
    ck(lex("!==-") == 0 && N == 4 && kind_is(0, TK_NE) &&
       kind_is(1, TK_ASSIGN) && kind_is(2, TK_MINUS),
       "munch symbols: != then = then -");
    /* the example of syntax.md §3.6: a>>b lexes a, >>, b */
    ck(lex("a>>b") == 0 && N == 4 && ident_is(0, "a") && kind_is(1, TK_SHR) &&
       ident_is(2, "b"), "munch symbols: a>>b per syntax.md 3.6");
    ck(lex("a->b") == 0 && N == 4 && ident_is(0, "a") && kind_is(1, TK_ARROW) &&
       ident_is(2, "b"), "munch symbols: a->b");
    ck(lex("x<=y>=z==w!=v") == 0 && N == 10 && kind_is(1, TK_LE) &&
       kind_is(3, TK_GE) && kind_is(5, TK_EQ) && kind_is(7, TK_NE),
       "munch symbols: comparison chain");
    ck(lex("if(x){return;}") == 0 && N == 9 && kind_is(0, TK_IF) &&
       kind_is(1, TK_LPAREN) && ident_is(2, "x") && kind_is(3, TK_RPAREN) &&
       kind_is(4, TK_LBRACE) && kind_is(5, TK_RETURN) && kind_is(6, TK_SEMI) &&
       kind_is(7, TK_RBRACE), "whitespace separation: if(x){return;}");
    ck(lex("1+2") == 0 && N == 4 && int_is(0, 1, 0) && kind_is(1, TK_PLUS) &&
       int_is(2, 2, 0), "whitespace separation: 1+2");
}

/* ---- whitespace, comments, spans ---- */
void test_whitespace_and_comments(void)
{
    ck(lex("") == 0 && N == 1 && kind_is(0, TK_EOF), "empty source: EOF only");
    ck(span_is(0, 1, 1), "empty source: EOF span (1,1)");

    ck(lex(" \t\r\n \t\r") == 0 && N == 1 && kind_is(0, TK_EOF),
       "whitespace: all four forms, no tokens");
    ck(span_is(0, 2, 4), "whitespace: EOF after run ends mid-line");

    ck(lex("\n\nx") == 0 && N == 2 && ident_is(0, "x"), "lines: x on line 3");
    ck(span_is(0, 3, 1), "lines: span of x is (3,1)");
    ck(span_is(1, 3, 2), "lines: EOF span after x");

    ck(lex("// hello world") == 0 && N == 1 && kind_is(0, TK_EOF),
       "comment: contents ignored, runs to EOF");
    ck(span_is(0, 1, 15), "comment: EOF one past the last byte");

    ck(lex("//") == 0 && N == 1 && kind_is(0, TK_EOF), "comment: bare //");
    ck(lex("x//y") == 0 && N == 2 && ident_is(0, "x") && kind_is(1, TK_EOF),
       "comment: starts mid-line after a token");

    ck(lex("// a\nb") == 0 && N == 2 && ident_is(0, "b"),
       "comment: ends at LF, next token follows");
    ck(span_is(0, 2, 1), "comment: next token on line 2");

    ck(lex("// \t symbols @@@ /* */ //\nx") == 0 && N == 2 && ident_is(0, "x"),
       "comment: any contents, no block comments");

    ck(lex("1//2\n3") == 0 && N == 3 && int_is(0, 1, 0) && int_is(1, 3, 0),
       "comment: 1//2 is literal then comment");
    ck(span_is(1, 2, 1), "comment: 3 is on line 2");

    ck(lex("1/2") == 0 && N == 4 && int_is(0, 1, 0) && kind_is(1, TK_SLASH) &&
       int_is(2, 2, 0), "division: single slash is TK_SLASH");
}

void test_spans(void)
{
    /* col counts BYTES since the last LF: tabs and CR are ordinary bytes
       (docs/ast.md §2) */
    ck(lex("\t\tx") == 0 && span_is(0, 1, 3), "span: tab counts as one byte");
    ck(lex("a\rb") == 0 && N == 3 && span_is(0, 1, 1) && span_is(1, 1, 3),
       "span: CR is an ordinary byte, not a line break");
    ck(lex("a\r\nb") == 0 && N == 3 && span_is(0, 1, 1) && span_is(1, 2, 1),
       "span: CRLF breaks the line at the LF");
    ck(lex("x") == 0 && span_is(1, 1, 2), "eof span: one past last byte");
    ck(lex("x\n") == 0 && span_is(1, 2, 1), "eof span: after final LF");
    ck(lex("x\r\n") == 0 && span_is(1, 2, 1), "eof span: after final CRLF");
    ck(lex("\n") == 0 && span_is(0, 2, 1), "eof span: lone LF");
    ck(lex("let x = 12;\nlet y = 0xFF;\n") == 0 && N == 11,
       "spans: multi-line clean run");
    ck(span_is(0, 1, 1) && span_is(1, 1, 5) && span_is(3, 1, 9) &&
       span_is(4, 1, 11) && span_is(5, 2, 1) && span_is(8, 2, 9) &&
       span_is(9, 2, 13) && span_is(10, 3, 1),
       "spans: line and col per token");
}
