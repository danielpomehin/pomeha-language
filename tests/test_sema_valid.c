/* test_sema_valid.c — host unit test: one annotated full program of
   docs/syntax.md §15 must pass stage 3 with zero diagnostics (own main,
   no test framework). The program EXAMPLE exercises every implemented
   construct in one source; the check is the absence of the first-error
   diagnostic, nothing else. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/sema.h"

static int g_fail = 0;



static void check(int ok, const char *name)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fail++;
    }
}



static Parser P;


static Sema SM;


static const Program *PR;


static const char *SRC;

   /* source of the current run, for slice checks */

/* Parse and check one program: 0 = clean, 1 = first semantic error,
   -1 = the source does not parse (every source here must parse: parse
   errors belong to test_parser.c). */
static int run(const char *src)
{
    SRC = src;
    parser_init(&P, 0, (const u8 *)src, (u32)strlen(src));
    PR = parser_run(&P);
    if (PR == NULL)
        return -1;
    sema_init(&SM, (const u8 *)src);
    return sema_run(&SM, PR);
}



static void ok_src(const char *src, const char *name)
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



/* ---- smoke: valid programs over the whole rule set ---- */

static const char *EXAMPLE =
    "let FB: *u8 = 0xB8000 as *u8;\n"
    "let mut POKED: u64 = 0;\n"
    "let MASK: [4]u8 = [1, 2, 4, 8];\n"
    "let GRID: [2][3]u8 = [[1, 2, 3], [4, 5, 6]];\n"
    "fn poke(addr: u64, byte: u8) {\n"
    "    let p: *u8 = addr as *u8;\n"
    "    *p = byte;\n"
    "    return;\n"
    "}\n"
    "fn clear_slot(slot: **u8) {\n"
    "    **slot = 0;\n"
    "    return;\n"
    "}\n"
    "fn bit_count(x: u32) -> u32 {\n"
    "    let mut n: u32 = 0;\n"
    "    let mut v: u32 = x;\n"
    "    while v != 0 {\n"
    "        n = n + (v & 1);\n"
    "        v = v >> 1;\n"
    "    }\n"
    "    return n;\n"
    "}\n"
    "fn scramble(x: i16) -> i16 {\n"
    "    let a: i16 = ~x;\n"
    "    let b: i16 = x ^ 0x00FF;\n"
    "    let c: i16 = x << 2;\n"
    "    let d: bool = (a < 0) | (b > 0);\n"
    "    if d {\n"
    "        return c;\n"
    "    }\n"
    "    return a - b + c;\n"
    "}\n"
    "fn divmod(x: i32, y: i32) -> i32 {\n"
    "    let q: i32 = x / y;\n"
    "    let r: i32 = x % y;\n"
    "    return q + r;\n"
    "}\n"
    "fn clamp(x: i32) -> i32 {\n"
    "    if x <= -10 {\n"
    "        return -10;\n"
    "    }\n"
    "    if x >= 10 {\n"
    "        return 10;\n"
    "    }\n"
    "    return x;\n"
    "}\n"
    "fn cast_demo(w: u32) -> u8 {\n"
    "    let small: u8 = w as u8;\n"
    "    let wide: i64 = w as i64;\n"
    "    let back: u8 = wide as u8;\n"
    "    let mid: u16 = w as u16;\n"
    "    let neg: i64 = -1;\n"
    "    let tiny: i8 = -128;\n"
    "    let lo: u8 = 0b11110000;\n"
    "    return small + back + neg as u8 + mid as u8 + tiny as u8 + lo;\n"
    "}\n"
    "fn sum_row(row: *[4]u8) -> u32 {\n"
    "    let mut total: u32 = 0;\n"
    "    let mut i: u64 = 0;\n"
    "    while i < 4 {\n"
    "        if i == 1 {\n"
    "            i = i + 1;\n"
    "            continue;\n"
    "        }\n"
    "        if i == 3 {\n"
    "            break;\n"
    "        }\n"
    "        total = total + ((*row)[i] as u32);\n"
    "        i = i + 1;\n"
    "    }\n"
    "    return total;\n"
    "}\n"
    "fn main() -> i32 {\n"
    "    let mut cursor: *u8 = 0 as *u8;\n"
    "    if cursor == (0 as *u8) {\n"
    "        cursor = FB;\n"
    "    }\n"
    "    *cursor = 0x2A;\n"
    "    poke(FB as u64 + 1, 0x41);\n"
    "    POKED = POKED + 1;\n"
    "    let cell: u8 = 9;\n"
    "    let p: *u8 = &cell;\n"
    "    clear_slot(&p);\n"
    "    let n: u32 = bit_count(0xF0F0);\n"
    "    let s: u32 = sum_row(&MASK);\n"
    "    let g: u8 = GRID[0][2];\n"
    "    let c: i32 = clamp(-25);\n"
    "    let cd: u8 = cast_demo(70000);\n"
    "    let mut ok: bool = true;\n"
    "    while ok {\n"
    "        ok = false;\n"
    "    }\n"
    "    let flags_ok: bool = (n == 8) & (s == 5) & (c == -10) & !(g != 3);\n"
    "    if flags_ok {\n"
    "        return 0;\n"
    "    } else {\n"
    "        return 1;\n"
    "    }\n"
    "}\n";



static void test_valid_programs(void)
{
    ok_src("fn main() -> i32 { return 0; }", "valid: minimal");
    ok_src("fn is_even(n: u64) -> bool {\n"
           "    if n == 0 {\n"
           "        return true;\n"
           "    }\n"
           "    return is_odd(n - 1);\n"
           "}\n"
           "fn is_odd(n: u64) -> bool {\n"
           "    if n == 0 {\n"
           "        return false;\n"
           "    }\n"
           "    return is_even(n - 1);\n"
           "}\n"
           "fn fact(n: u64) -> u64 {\n"
           "    if n <= 1 {\n"
           "        return 1;\n"
           "    }\n"
           "    return n * fact(n - 1);\n"
           "}\n"
           "fn main() -> i32 {\n"
           "    if is_even(10) {\n"
           "        return 0;\n"
           "    }\n"
           "    return 1;\n"
           "}\n",
           "valid: recursion and mutual recursion, two passes");
    ok_src("let MASK: u8 = 0x0F;\n"
           "fn main() -> i32 {\n"
           "    let mut x: i32 = -5;\n"
           "    let mut b: bool = false;\n"
           "    b = (x < 0) & (x > -10);\n"
           "    b = !b | (x == -5);\n"
           "    x = (x << 2) + (x >> 1);\n"
           "    x = x ^ 0xFF & 0x0F;\n"
           "    let y: i64 = x as i64;\n"
           "    let z: u64 = y as u64;\n"
           "    let w: u8 = z as u8;\n"
           "    let p: *u8 = 0xB8000 as *u8;\n"
           "    if p == (0 as *u8) {\n"
           "        return 1;\n"
           "    }\n"
           "    if MASK == (0x0F & 0xFF) {\n"
           "        return 0;\n"
           "    }\n"
           "    return 1;\n"
           "}\n",
           "valid: operators, casts, eager bool logic");
    ok_src("let mut BASE: u64 = 0;\n"
           "let FB: *u8 = 0xB8000 as *u8;\n"
           "let GRID: [2][2]u64 = [[1, 2], [3, 4]];\n"
           "fn poke(addr: u64, byte: u8) {\n"
           "    let p: *u8 = addr as *u8;\n"
           "    *p = byte;\n"
           "    return;\n"
           "}\n"
           "fn sum_row(row: *[3]u64) -> u64 {\n"
           "    let mut total: u64 = 0;\n"
           "    let mut i: u64 = 0;\n"
           "    while i < 3 {\n"
           "        total = total + (*row)[i];\n"
           "        i = i + 1;\n"
           "    }\n"
           "    return total;\n"
           "}\n"
           "fn main() -> i32 {\n"
           "    let mut a: [3]u64 = [1, 2, 3];\n"
           "    a[1] = GRID[0][1];\n"
           "    BASE = a[2] + sum_row(&a);\n"
           "    poke(FB as u64, 0x2A);\n"
           "    return 0;\n"
           "}\n",
           "valid: arrays, pointers, globals, call statements");
    ok_src(EXAMPLE, "valid: the annotated §15 example program");
}

int main(void)
{
    test_valid_programs();
    return g_fail ? 1 : 0;
}
