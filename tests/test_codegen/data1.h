/* test_codegen: expected bytes and sources, part 1. */
#pragma once

/* ---- MIN: fn main() -> i32 { return 42; } ---- */
static const char MIN_SRC[] = "fn main() -> i32 { return 42; }";

/* ---- RICH: calls, globals, if, narrow types, pointer indexing ---- */
static const char RICH_SRC[] =
    "fn add2(x: u64, y: u64) -> u64 {\n"
    "    let lo: u8 = x as u8;\n"
    "    let hi: u8 = y as u8;\n"
    "    return lo as u64 + hi as u64 + 1;\n"
    "}\n"
    "fn main() -> i32 {\n"
    "    COUNT = add2(2, 40);\n"
    "    let q: *u8 = &TBL;\n"
    "    (*q)[1] = 9;\n"
    "    if COUNT != 43 {\n"
    "        return 1;\n"
    "    }\n"
    "    return 0;\n"
    "}\n"
    "let COUNT: u64 = 7;\n"
    "let TBL: [4]u8 = [1, 2, 3, 4];\n";

/* ---- FOLD: constant folding rules of syntax.md §6.3 / §8.6 ---- */
static const char FOLD_SRC[] =
    "fn main() -> i32 {\n"
    "    let x: u64 = (1 << 70) as u32;\n"
    "    let y: u8 = 300 as u8 + 12;\n"
    "    let n: i16 = -5;\n"
    "    let z: u64 = 1 << 40;\n"
    "    return y as i32;\n"
    "}\n";

/* ---- narrow arithmetic: signed re-extension, shifts, division ---- */
static const char NARROW_SRC[] =
    "fn main() -> i32 {\n"
    "    let mut a: i16 = -3;\n"
    "    let mut b: i16 = 7;\n"
    "    let mut q: i32 = 0;\n"
    "    let mut r: u8 = 200;\n"
    "    a = a * b;\n"
    "    b = b << 1;\n"
    "    q = q / b;\n"
    "    r = r + 100;\n"
    "    return a as i32 + q as i32 + r as i32;\n"
    "}\n";

/* ---- STRUCT: field addressing, struct globals with padding ---- */
static const char STRUCT_SRC[] =
    "struct Pt { x: u32, y: u32 }\n"
    "fn main() -> i32 {\n"
    "    let mut p: Pt = { x: 1, y: 2 };\n"
    "    p.y = 5;\n"
    "    let q: *Pt = &p;\n"
    "    (*q).x = 9;\n"
    "    return p.x + p.y;\n"
    "}\n"
    "let ORIGIN: Pt = { x: 3, y: 4 };\n"
    "let mut G: Pt = { x: 5, y: 6 };\n"
    "let P0: Pad = { a: 7, b: 9 };\n"
    "struct Pad { a: u8, b: u32 }\n";

/* ---- NEST: nested struct literals (T24 codegen): field addressing and
   folded global images ---- */
static const char NEST_SRC[] =
    "struct In { a: u32, b: u32 }\n"
    "struct Out { i: In, c: u32, d: u32 }\n"
    "fn main() -> i32 {\n"
    "    let mut o: Out = { i: { a: 1, b: 2 }, c: 3, d: 4 };\n"
    "    o.i.b = 5;\n"
    "    return o.i.a + o.i.b + o.c;\n"
    "}\n"
    "let G1: Out = { i: { a: 7, b: 8 }, c: 9, d: 10 };\n"
    "let mut G2: Out = { i: { a: 11, b: 12 }, c: 13, d: 14 };\n";

/* ---- ARR: array-of-struct literals (T24 codegen): element stride
   addressing and folded global images ---- */
static const char ARR_SRC[] =
    "struct Pt { x: u32, y: u32 }\n"
    "fn main() -> i32 {\n"
    "    let mut ps: [3]Pt = [{ x: 1, y: 2 }, { x: 3, y: 4 }, { x: 5, y: 6 }];\n"
    "    ps[1].y = 7;\n"
    "    return ps[0].x + ps[2].y;\n"
    "}\n"
    "let PTS: [3]Pt = [{ x: 9, y: 10 }, { x: 11, y: 12 }, { x: 13, y: 14 }];\n"
    "let mut GP: [2]Pt = [{ x: 15, y: 16 }, { x: 17, y: 18 }];\n";

/* ---- UNION: union literals (zero-then-store) and flat member access on
   both targets (T36; emission rules in codegen.h union block, ast.md §7.1).
   Members overlap at offset 0, so the field-step leas of the struct path
   are absent; every local literal zeroes the full union size first as
   immediate-to-memory stores of the largest width that fits ---- */
static const char UNION_SRC[] =
    "struct S { x: u32, y: u32 }\n"
    "union Big { w: u64, s: S }\n"
    "union V { a: [3]u8, b: u16 }\n"
    "union W { d: u32, q: u16 }\n"
    "fn main() -> i32 {\n"
    "    let mut g: Big = { w: 5 };\n"
    "    let mut v: V = { b: 7 };\n"
    "    let mut w: W = { d: 90 };\n"
    "    g.w = 12;\n"
    "    v.b = 34;\n"
    "    w.q = 3;\n"
    "    let p: *Big = &g;\n"
    "    (*p).w = 21;\n"
    "    let r16: u16 = v.b;\n"
    "    return (w.d + r16 as u32) as i32;\n"
    "}\n"
    "let GB: Big = { w: 46 };\n"
    "let mut GB2: Big = { w: 51 };\n"
    "let GV: V = { a: [1, 2, 3] };\n"
    "let GW: W = { q: 300 };\n";

/* ---- UNION MIX: composite members, chains and array elements (T36).
   Struct members keep the struct field offsets inside the member (the
   chain g.s.y steps by 4), array-of-union elements stride by
   cg_union_size, and a size-12 union zeroes as 8 then 4 ---- */
static const char UNION_MIX_SRC[] =
    "struct S { x: u32, y: u32 }\n"
    "union Big { w: u64, s: S }\n"
    "union V { a: [3]u8, b: u16 }\n"
    "union T12 { a: [3]u32, b: u32 }\n"
    "fn main() -> i32 {\n"
    "    let mut g: Big = { s: { x: 1, y: 2 } };\n"
    "    let mut t: T12 = { a: [4, 5, 6] };\n"
    "    let mut vs: [2]V = [{ b: 3 }, { b: 4 }];\n"
    "    g.s.y = 5;\n"
    "    vs[1].b = 6;\n"
    "    let r2: u16 = vs[0].b;\n"
    "    return (g.s.x + r2 as u32) as i32;\n"
    "}\n"
    "let GS: Big = { s: { x: 7, y: 8 } };\n"
    "let GV2: V = { b: 300 };\n"
    "let mut GB3: Big = { w: 60 };\n";

/* ---- UNION FACTS: cg_union_size / cg_union_align over the union formula
   (codegen.h union block, ast.md §7.1): alignment is the maximum member
   alignment, size is the largest member size rounded up to it ---- */
static const char UNION_FACTS_SRC[] =
    "union V { a: [3]u8, b: u16 }\n"
    "union W { d: u32, q: u16 }\n"
    "union P { p: *u8, b: u8 }\n"
    "struct S { x: u32, y: u32 }\n";

/* ---- SIZE_OF: folded size_of(T) byte sizes on both targets (T43;
   syntax.md §8.8 with §4.6 struct and §4.7 union layout). A size_of form
   is one more constant leaf of the §8.6 L3 fold (§8.8 evaluation), so
   every let initializer below emits exactly one folded constant load of
   the established form mov eax,imm32; the scan walks the loads in
   statement order, so each operand class must fold to exactly its §8.8
   value ---- */
static const char SOF_SRC[] =
    "struct Pt { x: u32, y: u32 }\n"
    "struct Pad { a: u8, b: u32, c: u16 }\n"
    "struct In { v: u64 }\n"
    "struct Out { tag: u8, in: In, rows: [2]In, next: *Out }\n"
    "union V { a: [3]u8, b: u16 }\n"
    "union Cell { whole: u64, byte: u8, halves: [2]u32 }\n"
    "fn main() -> i32 {\n"
    "    let a: u64 = size_of(u8);\n"
    "    let b: u64 = size_of(i8);\n"
    "    let c: u64 = size_of(bool);\n"
    "    let d: u64 = size_of(i16);\n"
    "    let e: u64 = size_of(u32);\n"
    "    let f: u64 = size_of(i64);\n"
    "    let g: u64 = size_of(*u8);\n"
    "    let h: u64 = size_of(**u8);\n"
    "    let i: u64 = size_of(*Pt);\n"
    "    let j: u64 = size_of([4]u8);\n"
    "    let k: u64 = size_of([2][3]u8);\n"
    "    let l: u64 = size_of([10]Pt);\n"
    "    let m: u64 = size_of(Pad);\n"
    "    let n: u64 = size_of(Out);\n"
    "    let o: u64 = size_of(V);\n"
    "    let p: u64 = size_of(Cell);\n"
    "    let q: u64 = size_of(Pad) + size_of(V);\n"
    "    let r: u64 = size_of([2][3]u8) * 3;\n"
    "    let s: u32 = size_of(Out) as u32;\n"
    "    return 0;\n"
    "}\n";
