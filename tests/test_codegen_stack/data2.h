/* test_codegen_stack: expected bytes and sources, part 2. */
#pragma once

static const u8 e_p2_uefi_main[] = {
    0x48, 0x83, 0xEC, 0x68,                     /* sub rsp,104 */
    0xB8, 0x05, 0x00, 0x00, 0x00,               /* mov eax,5 */
    0x48, 0x89, 0x44, 0x24, 0x30,               /* mov [rsp+48],rax (spill 1) */
    0xB8, 0x06, 0x00, 0x00, 0x00,               /* mov eax,6 */
    0x48, 0x89, 0x44, 0x24, 0x38,               /* mov [rsp+56],rax (spill 2) */
    0xB8, 0x07, 0x00, 0x00, 0x00,               /* mov eax,7 */
    0x48, 0x89, 0x44, 0x24, 0x40,               /* mov [rsp+64],rax (spill 3) */
    0xB8, 0x08, 0x00, 0x00, 0x00,               /* mov eax,8 */
    0x48, 0x89, 0x44, 0x24, 0x48,               /* mov [rsp+72],rax (spill 4) */
    0xB8, 0x09, 0x00, 0x00, 0x00,               /* mov eax,9 */
    0x48, 0x89, 0x44, 0x24, 0x50,               /* mov [rsp+80],rax (spill 5) */
    0x48, 0x8B, 0x4C, 0x24, 0x30,               /* mov rcx,[rsp+48] */
    0x48, 0x8B, 0x54, 0x24, 0x38,               /* mov rdx,[rsp+56] */
    0x4C, 0x8B, 0x44, 0x24, 0x40,               /* mov r8,[rsp+64] */
    0x4C, 0x8B, 0x4C, 0x24, 0x48,               /* mov r9,[rsp+72] */
    /* outgoing stack argument at the frame bottom: [rsp+32+8k], k=0 */
    0x48, 0x8B, 0x44, 0x24, 0x50,               /* mov rax,[rsp+80] */
    0x48, 0x89, 0x44, 0x24, 0x20,               /* mov [rsp+32],rax (arg 4) */
    0xE8, 0x00, 0x00, 0x00, 0x00,               /* call sum5 (rel32 site) */
    0x48, 0x89, 0x44, 0x24, 0x28,               /* mov [rsp+40],rax (result) */
    0x48, 0x8B, 0x44, 0x24, 0x28,               /* mov rax,[rsp+40] (reload) */
    0x48, 0x63, 0xC0,                           /* movsxd rax,eax (as i32) */
    0x48, 0x89, 0x44, 0x24, 0x28,               /* mov [rsp+40],rax (store) */
    0x48, 0x8B, 0x44, 0x24, 0x28,               /* mov rax,[rsp+40] (reload) */
    0x48, 0x83, 0xC4, 0x68,                     /* add rsp,104 */
    0xC3,                                       /* ret (return) */
    0x48, 0x83, 0xC4, 0x68,                     /* add rsp,104 (guard) */
    0xC3                                        /* ret (guard) */
};

static const u8 e_p2_linux_sum5[] = {
    0x48, 0x83, 0xEC, 0x38,                     /* sub rsp,56 (frame 8 mod 16) */
    0x48, 0x89, 0x7C, 0x24, 0x00,               /* mov [rsp+0],rdi */
    0x48, 0x89, 0x74, 0x24, 0x08,               /* mov [rsp+8],rsi */
    0x48, 0x89, 0x54, 0x24, 0x10,               /* mov [rsp+16],rdx */
    0x48, 0x89, 0x4C, 0x24, 0x18,               /* mov [rsp+24],rcx */
    0x4C, 0x89, 0x44, 0x24, 0x20,               /* mov [rsp+32],r8 */
    /* 5 params fit the first 5 SysV registers: no r9 store, no stack args */
    0x48, 0x8B, 0x44, 0x24, 0x00,               /* mov rax,[rsp+0] (return a) */
    0x48, 0x83, 0xC4, 0x38,                     /* add rsp,56 */
    0xC3,                                       /* ret (return) */
    0x48, 0x83, 0xC4, 0x38,                     /* add rsp,56 (fall-through guard) */
    0xC3                                        /* ret (guard) */
};

static const u8 e_p2_linux_main[] = {
    0x48, 0x83, 0xEC, 0x48,                     /* sub rsp,72 */
    0xB8, 0x05, 0x00, 0x00, 0x00,               /* mov eax,5 */
    0x48, 0x89, 0x44, 0x24, 0x08,               /* mov [rsp+8],rax (spill 1) */
    0xB8, 0x06, 0x00, 0x00, 0x00,               /* mov eax,6 */
    0x48, 0x89, 0x44, 0x24, 0x10,               /* mov [rsp+16],rax (spill 2) */
    0xB8, 0x07, 0x00, 0x00, 0x00,               /* mov eax,7 */
    0x48, 0x89, 0x44, 0x24, 0x18,               /* mov [rsp+24],rax (spill 3) */
    0xB8, 0x08, 0x00, 0x00, 0x00,               /* mov eax,8 */
    0x48, 0x89, 0x44, 0x24, 0x20,               /* mov [rsp+32],rax (spill 4) */
    0xB8, 0x09, 0x00, 0x00, 0x00,               /* mov eax,9 */
    0x48, 0x89, 0x44, 0x24, 0x28,               /* mov [rsp+40],rax (spill 5) */
    0x48, 0x8B, 0x7C, 0x24, 0x08,               /* mov rdi,[rsp+8] */
    0x48, 0x8B, 0x74, 0x24, 0x10,               /* mov rsi,[rsp+16] */
    0x48, 0x8B, 0x54, 0x24, 0x18,               /* mov rdx,[rsp+24] */
    0x48, 0x8B, 0x4C, 0x24, 0x20,               /* mov rcx,[rsp+32] */
    0x4C, 0x8B, 0x44, 0x24, 0x28,               /* mov r8,[rsp+40] */
    /* no outgoing stack arguments: the outgoing area is 0 bytes */
    0xE8, 0x00, 0x00, 0x00, 0x00,               /* call sum5 (rel32 site) */
    0x48, 0x89, 0x44, 0x24, 0x00,               /* mov [rsp+0],rax (result) */
    0x48, 0x8B, 0x44, 0x24, 0x00,               /* mov rax,[rsp+0] (reload) */
    0x48, 0x63, 0xC0,                           /* movsxd rax,eax (as i32) */
    0x48, 0x89, 0x44, 0x24, 0x00,               /* mov [rsp+0],rax (store) */
    0x48, 0x8B, 0x44, 0x24, 0x00,               /* mov rax,[rsp+0] (reload) */
    0x48, 0x83, 0xC4, 0x48,                     /* add rsp,72 */
    0xC3,                                       /* ret (return) */
    0x48, 0x83, 0xC4, 0x48,                     /* add rsp,72 (guard) */
    0xC3                                        /* ret (guard) */
};

static const Case c_p1_uefi = {
    e_stub_uefi, sizeof e_stub_uefi,
    e_p1_uefi_sum7, sizeof e_p1_uefi_sum7,
    e_p1_uefi_main, sizeof e_p1_uefi_main,
    14, 86, 257, 5, 214
};

static const Case c_p1_linux = {
    e_stub_linux, sizeof e_stub_linux,
    e_p1_linux_sum7, sizeof e_p1_linux_sum7,
    e_p1_linux_main, sizeof e_p1_linux_main,
    15, 74, 226, 1, 189
};

static const Case c_p2_uefi = {
    e_stub_uefi, sizeof e_stub_uefi,
    e_p2_uefi_sum5, sizeof e_p2_uefi_sum5,
    e_p2_uefi_main, sizeof e_p2_uefi_main,
    14, 63, 185, 5, 148
};

static const Case c_p2_linux = {
    e_stub_linux, sizeof e_stub_linux,
    e_p2_linux_sum5, sizeof e_p2_linux_sum5,
    e_p2_linux_main, sizeof e_p2_linux_main,
    15, 59, 176, 1, 139
};

static const char p1_src[] =
    "fn sum7(a: i64, b: i64, c: i64, d: i64, e: i64, f: i64, g: i64) -> i64 {\n"
    "    return a;\n"
    "}\n"
    "fn main() -> i32 {\n"
    "    return sum7(11, 22, 33, 44, 55, 66, 77) as i32;\n"
    "}\n";

static const char p2_src[] =
    "fn sum5(a: i64, b: i64, c: i64, d: i64, e: i64) -> i64 {\n"
    "    return a;\n"
    "}\n"
    "fn main() -> i32 {\n"
    "    return sum5(5, 6, 7, 8, 9) as i32;\n"
    "}\n";
