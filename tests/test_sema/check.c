/* test_sema: check, ck, run, ok_src, pos_of, err_at, test_entry, test_duplicates, test_undeclared. */

#include "suite.h"

int g_fail = 0;

void check(int ok, const char *name)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fail++;
    }
}

void ck(int ok, const char *name)
{
    check(ok, name);
}

Parser P;

Sema SM;

const Program *PR;

const char *SRC;

/* source of the current run, for slice checks */
/* Parse and check one program: 0 = clean, 1 = first semantic error,
   -1 = the source does not parse (every source here must parse: parse
   errors belong to test_parser.c). */
int run(const char *src)
{
    SRC = src;
    parser_init(&P, 0, (const u8 *)src, (u32)strlen(src));
    PR = parser_run(&P);
    if (PR == NULL)
        return -1;
    sema_init(&SM, (const u8 *)src);
    return sema_run(&SM, PR);
}

void ok_src(const char *src, const char *name)
{
    char buf[256];
    int r = run(src);
    if (r == -1) {
        sprintf(buf, "%s (parses)", name);
        check(0, buf);
        return;
    }
    sprintf(buf, "%s (no diagnostics)", name);
    check(r == 0, buf);
}

/* Locate needle in src (NULL needle = the end-of-file position) and
   report its 1-based line and byte column, the way the lexer tracks
   positions. */
void pos_of(const char *src, const char *needle, u32 *line, u32 *col)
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

void err_at(const char *src, const char *needle, const char *msg,
                   const char *name)
{
    char buf[256];
    u32 line, col;
    int r = run(src);
    if (r == -1) {
        sprintf(buf, "%s (parses)", name);
        check(0, buf);
        return;
    }
    if (r != 1) {
        sprintf(buf, "%s (error reported)", name);
        check(0, buf);
        return;
    }
    pos_of(src, needle, &line, &col);
    sprintf(buf, "%s (position)", name);
    check(SM.err == 1 && SM.err_file == 0 && SM.err_line == line &&
          SM.err_col == col, buf);
    sprintf(buf, "%s (message)", name);
    check(SM.err_msg != NULL && strcmp(SM.err_msg, msg) == 0, buf);
}

/* ---- entry point (syntax.md §2) ---- */
void test_entry(void)
{
    ok_src("fn main() -> i32 { return 0; }", "entry: minimal program");
    ck(run("fn f() { return; }") == 1 && SM.err_file == 0 &&
       SM.err_line == 1 && SM.err_col == 1 &&
       strcmp(SM.err_msg, "no 'main' function") == 0,
       "entry: no main reports at 1:1");
    ck(run("") == 1 && SM.err_line == 1 && SM.err_col == 1 &&
       strcmp(SM.err_msg, "no 'main' function") == 0,
       "entry: empty program has no main");
    err_at("fn main() -> i32 { return 0; }\nfn main() -> i32 { return 1; }",
           "fn main() -> i32 { return 1", "duplicate name 'main'",
           "entry: duplicate main");
    err_at("fn main(x: u8) -> i32 { return 0; }", "fn main",
           "main must be 'fn main() -> i32'", "entry: main with a parameter");
    err_at("fn main() -> u64 { return 0; }", "fn main",
           "main must be 'fn main() -> i32'",
           "entry: main with another return type");
    err_at("fn main() { return; }", "fn main",
           "main must be 'fn main() -> i32'", "entry: void main");
}

/* ---- duplicate names (syntax.md §2 flat namespace, §5 no shadowing) ---- */
void test_duplicates(void)
{
    err_at("fn f() { return; }\nfn f() { return 1; }", "fn f() { return 1",
           "duplicate name 'f'", "dup: fn and fn");
    err_at("let A: u8 = 0;\nlet A: u8 = 1;", "let A: u8 = 1;",
           "duplicate name 'A'", "dup: global and global");
    err_at("let A: u8 = 0;\nfn A() { return; }", "fn A(",
           "duplicate name 'A'", "dup: global then fn");
    err_at("fn A() { return; }\nlet A: u8 = 0;", "let A:",
           "duplicate name 'A'", "dup: fn then global");
    err_at("fn f(a: u8, a: u8) { return; }\nfn main() -> i32 { return 0; }", "fn f",
           "duplicate name 'a'", "dup: param and param");
    err_at("fn f(a: u8) { let a: u8 = 0; }\n           fn main() -> i32 { return 0; }", "let a:",
           "duplicate name 'a'", "dup: param then local");
    err_at("fn f() { let x: u8 = 0; let x: u8 = 1; }\n           fn main() -> i32 { return 0; }", "let x: u8 = 1;",
           "duplicate name 'x'", "dup: local and local");
    err_at("fn f() { if true { let x: u8 = 0; } else { let x: u8 = 1; } }\n           fn main() -> i32 { return 0; }",
           "let x: u8 = 1;", "duplicate name 'x'", "dup: sibling blocks");
    err_at("let G: u8 = 0;\nfn f() { let G: u8 = 0; }\n           fn main() -> i32 { return 0; }", "let G: u8 = 0; }",
           "duplicate name 'G'", "dup: local shadows global");
    err_at("fn f() { return; }\nfn main() -> i32 { let f: u8 = 0; return 0; }",
           "let f:", "duplicate name 'f'", "dup: local shadows fn");
    err_at("let P: u8 = 0;\nfn f(P: u8) { return; }\n           fn main() -> i32 { return 0; }", "fn f(P:",
           "duplicate name 'P'", "dup: param shadows global");
    /* a name free in one function is free in another */
    ok_src("fn f() { let x: u8 = 0; return; }\n"
           "fn g() { let x: u8 = 0; return; }\n"
           "fn main() -> i32 { return 0; }",
           "dup: locals of different functions");
}

/* ---- declaration resolution (syntax.md §2, §5 scope) ---- */
void test_undeclared(void)
{
    err_at("fn main() -> i32 { return x; }", "x;",
           "undeclared name 'x'", "undecl: return value");
    err_at("fn main() -> i32 { x = 1; return 0; }", "x =",
           "undeclared name 'x'", "undecl: assign target");
    err_at("fn main() -> i32 { return f(); }", "f(",
           "undeclared name 'f'", "undecl: call");
    err_at("fn main() -> i32 { f(1); return 0; }", "f(1)",
           "undeclared name 'f'", "undecl: call statement");
    err_at("fn main() -> i32 { let y: u8 = x; return 0; }", "x;",
           "undeclared name 'x'", "undecl: initializer");
    err_at("fn main() -> i32 { let x: u8 = x; return 0; }", "x;",
           "undeclared name 'x'", "undecl: own initializer");
    err_at("fn main() -> i32 { if true { let x: u8 = 0; } x = 1; return 0; }",
           "x = 1", "undeclared name 'x'", "undecl: scope ended");
    err_at("fn main() -> i32 { x = 1; let x: u8 = 0; return 0; }", "x = 1",
           "undeclared name 'x'", "undecl: use before declaration");
    err_at("fn g() { return; }\nfn main() -> i32 { g = 1; return 0; }",
           "g =", "'g' is a function, not a value",
           "undecl: fn as assign target");
    err_at("fn g() { return; }\nfn main() -> i32 { let y: u8 = g; return 0; }",
           "g;", "'g' is a function, not a value",
           "undecl: fn as a value");
    ok_src("fn main() -> i32 { let x: u8 = 1; if true { let y: u8 = x; } "
           "return 0; }",
           "scope: inner block sees the outer binding");
    err_at("fn main() -> i32 { if true { let y: u8 = 1; } "
           "let z: u8 = y; return 0; }", "y;",
           "undeclared name 'y'", "scope: inner binding ends with the block");
    ok_src("fn main() -> i32 { if true { let a: u8 = 1; } "
           "else { let b: u8 = 2; } return 0; }",
           "scope: sibling blocks with distinct names");
}
