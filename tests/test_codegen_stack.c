/* test_codegen_stack.c — host unit tests for stack-argument placement
   (own main, style of tests/test_codegen.c, no test framework). Covers
   the T45 frame rule of docs/backend.md §4 on both target descriptors:
   a call with more arguments than the target's integer argument registers
   writes the outgoing arguments into the outgoing call area at the frame
   bottom ([rsp + shadow_space_bytes + 8k]), and a callee reads its stack
   arguments at frame + stack_arg_base + 8k (stack_arg_base 40 on uefi:
   8 return address + 32 shadow space, 8 on linux).

   Unlike tests/test_codegen.c the AST here is not hand-built: the pipeline
   runs from small in-memory source strings through the documented entry
   points of the four stage headers (parser_run -> sema_run -> codegen_run,
   architecture.md §1) for both targets on the same parsed program. The
   expected byte arrays below are the exact .text output: one instruction
   per comment line, and every check compares byte by byte, so any mismatch
   in instruction, register encoding or displacement fails by name. */

#include <stdio.h>
#include <string.h>

#include "../src/parser.h"
#include "../src/sema.h"
#include "../src/codegen.h"

static int g_fail = 0;

static void ck(int ok, const char *name)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fail++;
    }
}

/* compare n bytes of .text at off against want; the first differing byte
   is reported with its absolute offset, so a mismatch names itself */
static void ck_bytes(const Codegen *g, u32 off, const u8 *want, u32 n,
                     const char *name)
{
    const u8 *got = g->sec[SEC_TEXT].base + off;
    u32 i;
    if (off + n > g->sec[SEC_TEXT].used) {
        fprintf(stderr, "FAIL: %s (.text ends before byte %u)\n", name,
                off + n);
        g_fail++;
        return;
    }
    for (i = 0; i < n; i++) {
        if (got[i] != want[i]) {
            fprintf(stderr, "FAIL: %s (byte %u at %u: got %02X, want %02X)\n",
                    name, i, off + i, got[i], want[i]);
            g_fail++;
            return;
        }
    }
}

/* ---- the target descriptors the byte patterns are built on
   (docs/backend.md §5, §6.3, §7.3; pe.c / elf.c hold the values) ---- */

static void check_descriptors(void)
{
    static const u8 uefi_regs[4] = { RG_RCX, RG_RDX, RG_R8, RG_R9 };
    static const u8 linux_regs[6] = { RG_RDI, RG_RSI, RG_RDX, RG_RCX,
                                      RG_R8, RG_R9 };
    ck(target_uefi.n_int_arg_regs == 4, "uefi: 4 integer argument registers");
    ck(memcmp(target_uefi.int_arg_regs, uefi_regs, 4) == 0,
       "uefi: argument registers RCX RDX R8 R9");
    ck(target_uefi.shadow_space_bytes == 32, "uefi: 32-byte shadow space");
    ck(target_uefi.stack_arg_base == 40, "uefi: stack_arg_base 40");
    ck(target_uefi.stack_align == 16 && target_uefi.red_zone == 0,
       "uefi: 16-byte stack alignment, no red zone");
    ck(target_linux.n_int_arg_regs == 6, "linux: 6 integer argument registers");
    ck(memcmp(target_linux.int_arg_regs, linux_regs, 6) == 0,
       "linux: argument registers RDI RSI RDX RCX R8 R9");
    ck(target_linux.shadow_space_bytes == 0, "linux: no shadow space");
    ck(target_linux.stack_arg_base == 8, "linux: stack_arg_base 8");
    ck(target_linux.stack_align == 16 && target_linux.red_zone == 0,
       "linux: 16-byte stack alignment, no red zone");
}

/* ---- expected .text bytes, both programs, both targets ----
   p1: fn sum7(a..g: i64) -> i64 { return a; }
       fn main() -> i32 { return sum7(11, 22, 33, 44, 55, 66, 77) as i32; }
   p2: fn sum5(a..e: i64) -> i64 { return a; }
       fn main() -> i32 { return sum5(5, 6, 7, 8, 9) as i32; } */

static const u8 e_stub_uefi[] = {
    0x48, 0x83, 0xEC, 0x28,                     /* sub rsp,40 */
    0xE8, 0x00, 0x00, 0x00, 0x00,               /* call main (rel32 site) */
    0x48, 0x83, 0xC4, 0x28,                     /* add rsp,40 */
    0xC3                                        /* ret */
};

static const u8 e_stub_linux[] = {
    0xE8, 0x00, 0x00, 0x00, 0x00,               /* call main (rel32 site) */
    0x48, 0x89, 0xC7,                           /* mov rdi,rax */
    0xB8, 0xE7, 0x00, 0x00, 0x00,               /* mov eax,231 (exit_group) */
    0x0F, 0x05                                  /* syscall */
};

/* ---- p1: sum7 / 7-argument call ---- */

static const u8 e_p1_uefi_sum7[] = {
    0x48, 0x83, 0xEC, 0x48,                     /* sub rsp,72 (frame 8 mod 16) */
    0x48, 0x89, 0x4C, 0x24, 0x00,               /* mov [rsp+0],rcx */
    0x48, 0x89, 0x54, 0x24, 0x08,               /* mov [rsp+8],rdx */
    0x4C, 0x89, 0x44, 0x24, 0x10,               /* mov [rsp+16],r8 */
    0x4C, 0x89, 0x4C, 0x24, 0x18,               /* mov [rsp+24],r9 */
    /* callee stack arguments: read at frame+stack_arg_base+8k = 72+40+8k */
    0x48, 0x8B, 0x44, 0x24, 0x70,               /* mov rax,[rsp+112] (k=0) */
    0x48, 0x89, 0x44, 0x24, 0x20,               /* mov [rsp+32],rax (slot 4) */
    0x48, 0x8B, 0x44, 0x24, 0x78,               /* mov rax,[rsp+120] (k=1) */
    0x48, 0x89, 0x44, 0x24, 0x28,               /* mov [rsp+40],rax (slot 5) */
    0x48, 0x8B, 0x84, 0x24, 0x80, 0x00, 0x00, 0x00, /* mov rax,[rsp+128] (k=2) */
    0x48, 0x89, 0x44, 0x24, 0x30,               /* mov [rsp+48],rax (slot 6) */
    0x48, 0x8B, 0x44, 0x24, 0x00,               /* mov rax,[rsp+0] (return a) */
    0x48, 0x83, 0xC4, 0x48,                     /* add rsp,72 */
    0xC3,                                       /* ret (return) */
    0x48, 0x83, 0xC4, 0x48,                     /* add rsp,72 (fall-through guard) */
    0xC3                                        /* ret (guard) */
};

static const u8 e_p1_uefi_main[] = {
    0x48, 0x81, 0xEC, 0x88, 0x00, 0x00, 0x00,   /* sub rsp,136 (imm32) */
    0xB8, 0x0B, 0x00, 0x00, 0x00,               /* mov eax,11 */
    0x48, 0x89, 0x44, 0x24, 0x40,               /* mov [rsp+64],rax (spill 1) */
    0xB8, 0x16, 0x00, 0x00, 0x00,               /* mov eax,22 */
    0x48, 0x89, 0x44, 0x24, 0x48,               /* mov [rsp+72],rax (spill 2) */
    0xB8, 0x21, 0x00, 0x00, 0x00,               /* mov eax,33 */
    0x48, 0x89, 0x44, 0x24, 0x50,               /* mov [rsp+80],rax (spill 3) */
    0xB8, 0x2C, 0x00, 0x00, 0x00,               /* mov eax,44 */
    0x48, 0x89, 0x44, 0x24, 0x58,               /* mov [rsp+88],rax (spill 4) */
    0xB8, 0x37, 0x00, 0x00, 0x00,               /* mov eax,55 */
    0x48, 0x89, 0x44, 0x24, 0x60,               /* mov [rsp+96],rax (spill 5) */
    0xB8, 0x42, 0x00, 0x00, 0x00,               /* mov eax,66 */
    0x48, 0x89, 0x44, 0x24, 0x68,               /* mov [rsp+104],rax (spill 6) */
    0xB8, 0x4D, 0x00, 0x00, 0x00,               /* mov eax,77 */
    0x48, 0x89, 0x44, 0x24, 0x70,               /* mov [rsp+112],rax (spill 7) */
    0x48, 0x8B, 0x4C, 0x24, 0x40,               /* mov rcx,[rsp+64] */
    0x48, 0x8B, 0x54, 0x24, 0x48,               /* mov rdx,[rsp+72] */
    0x4C, 0x8B, 0x44, 0x24, 0x50,               /* mov r8,[rsp+80] */
    0x4C, 0x8B, 0x4C, 0x24, 0x58,               /* mov r9,[rsp+88] */
    /* outgoing stack arguments written into the outgoing area at the frame
       bottom, above the shadow space: [rsp+32+8k], below every spill slot */
    0x48, 0x8B, 0x44, 0x24, 0x60,               /* mov rax,[rsp+96] */
    0x48, 0x89, 0x44, 0x24, 0x20,               /* mov [rsp+32],rax (arg 4) */
    0x48, 0x8B, 0x44, 0x24, 0x68,               /* mov rax,[rsp+104] */
    0x48, 0x89, 0x44, 0x24, 0x28,               /* mov [rsp+40],rax (arg 5) */
    0x48, 0x8B, 0x44, 0x24, 0x70,               /* mov rax,[rsp+112] */
    0x48, 0x89, 0x44, 0x24, 0x30,               /* mov [rsp+48],rax (arg 6) */
    0xE8, 0x00, 0x00, 0x00, 0x00,               /* call sum7 (rel32 site) */
    0x48, 0x89, 0x44, 0x24, 0x38,               /* mov [rsp+56],rax (result) */
    0x48, 0x8B, 0x44, 0x24, 0x38,               /* mov rax,[rsp+56] (reload) */
    0x48, 0x63, 0xC0,                           /* movsxd rax,eax (as i32) */
    0x48, 0x89, 0x44, 0x24, 0x38,               /* mov [rsp+56],rax (store) */
    0x48, 0x8B, 0x44, 0x24, 0x38,               /* mov rax,[rsp+56] (reload) */
    0x48, 0x81, 0xC4, 0x88, 0x00, 0x00, 0x00,   /* add rsp,136 */
    0xC3,                                       /* ret (return) */
    0x48, 0x81, 0xC4, 0x88, 0x00, 0x00, 0x00,   /* add rsp,136 (guard) */
    0xC3                                        /* ret (guard) */
};

static const u8 e_p1_linux_sum7[] = {
    0x48, 0x83, 0xEC, 0x48,                     /* sub rsp,72 (frame 8 mod 16) */
    0x48, 0x89, 0x7C, 0x24, 0x00,               /* mov [rsp+0],rdi */
    0x48, 0x89, 0x74, 0x24, 0x08,               /* mov [rsp+8],rsi */
    0x48, 0x89, 0x54, 0x24, 0x10,               /* mov [rsp+16],rdx */
    0x48, 0x89, 0x4C, 0x24, 0x18,               /* mov [rsp+24],rcx */
    0x4C, 0x89, 0x44, 0x24, 0x20,               /* mov [rsp+32],r8 */
    0x4C, 0x89, 0x4C, 0x24, 0x28,               /* mov [rsp+40],r9 */
    /* callee stack argument: read at frame+stack_arg_base = 72+8 (k=0) */
    0x48, 0x8B, 0x44, 0x24, 0x50,               /* mov rax,[rsp+80] */
    0x48, 0x89, 0x44, 0x24, 0x30,               /* mov [rsp+48],rax (slot 6) */
    0x48, 0x8B, 0x44, 0x24, 0x00,               /* mov rax,[rsp+0] (return a) */
    0x48, 0x83, 0xC4, 0x48,                     /* add rsp,72 */
    0xC3,                                       /* ret (return) */
    0x48, 0x83, 0xC4, 0x48,                     /* add rsp,72 (fall-through guard) */
    0xC3                                        /* ret (guard) */
};

static const u8 e_p1_linux_main[] = {
    0x48, 0x83, 0xEC, 0x58,                     /* sub rsp,88 */
    0xB8, 0x0B, 0x00, 0x00, 0x00,               /* mov eax,11 */
    0x48, 0x89, 0x44, 0x24, 0x10,               /* mov [rsp+16],rax (spill 1) */
    0xB8, 0x16, 0x00, 0x00, 0x00,               /* mov eax,22 */
    0x48, 0x89, 0x44, 0x24, 0x18,               /* mov [rsp+24],rax (spill 2) */
    0xB8, 0x21, 0x00, 0x00, 0x00,               /* mov eax,33 */
    0x48, 0x89, 0x44, 0x24, 0x20,               /* mov [rsp+32],rax (spill 3) */
    0xB8, 0x2C, 0x00, 0x00, 0x00,               /* mov eax,44 */
    0x48, 0x89, 0x44, 0x24, 0x28,               /* mov [rsp+40],rax (spill 4) */
    0xB8, 0x37, 0x00, 0x00, 0x00,               /* mov eax,55 */
    0x48, 0x89, 0x44, 0x24, 0x30,               /* mov [rsp+48],rax (spill 5) */
    0xB8, 0x42, 0x00, 0x00, 0x00,               /* mov eax,66 */
    0x48, 0x89, 0x44, 0x24, 0x38,               /* mov [rsp+56],rax (spill 6) */
    0xB8, 0x4D, 0x00, 0x00, 0x00,               /* mov eax,77 */
    0x48, 0x89, 0x44, 0x24, 0x40,               /* mov [rsp+64],rax (spill 7) */
    0x48, 0x8B, 0x7C, 0x24, 0x10,               /* mov rdi,[rsp+16] */
    0x48, 0x8B, 0x74, 0x24, 0x18,               /* mov rsi,[rsp+24] */
    0x48, 0x8B, 0x54, 0x24, 0x20,               /* mov rdx,[rsp+32] */
    0x48, 0x8B, 0x4C, 0x24, 0x28,               /* mov rcx,[rsp+40] */
    0x4C, 0x8B, 0x44, 0x24, 0x30,               /* mov r8,[rsp+48] */
    0x4C, 0x8B, 0x4C, 0x24, 0x38,               /* mov r9,[rsp+56] */
    /* outgoing stack argument at the frame bottom: [rsp+0+8k], no shadow */
    0x48, 0x8B, 0x44, 0x24, 0x40,               /* mov rax,[rsp+64] */
    0x48, 0x89, 0x44, 0x24, 0x00,               /* mov [rsp+0],rax (arg 6) */
    0xE8, 0x00, 0x00, 0x00, 0x00,               /* call sum7 (rel32 site) */
    0x48, 0x89, 0x44, 0x24, 0x08,               /* mov [rsp+8],rax (result) */
    0x48, 0x8B, 0x44, 0x24, 0x08,               /* mov rax,[rsp+8] (reload) */
    0x48, 0x63, 0xC0,                           /* movsxd rax,eax (as i32) */
    0x48, 0x89, 0x44, 0x24, 0x08,               /* mov [rsp+8],rax (store) */
    0x48, 0x8B, 0x44, 0x24, 0x08,               /* mov rax,[rsp+8] (reload) */
    0x48, 0x83, 0xC4, 0x58,                     /* add rsp,88 */
    0xC3,                                       /* ret (return) */
    0x48, 0x83, 0xC4, 0x58,                     /* add rsp,88 (guard) */
    0xC3                                        /* ret (guard) */
};

/* ---- p2: sum5 / 5-argument call ---- */

static const u8 e_p2_uefi_sum5[] = {
    0x48, 0x83, 0xEC, 0x38,                     /* sub rsp,56 (frame 8 mod 16) */
    0x48, 0x89, 0x4C, 0x24, 0x00,               /* mov [rsp+0],rcx */
    0x48, 0x89, 0x54, 0x24, 0x08,               /* mov [rsp+8],rdx */
    0x4C, 0x89, 0x44, 0x24, 0x10,               /* mov [rsp+16],r8 */
    0x4C, 0x89, 0x4C, 0x24, 0x18,               /* mov [rsp+24],r9 */
    /* callee stack argument: read at frame+stack_arg_base = 56+40 (k=0) */
    0x48, 0x8B, 0x44, 0x24, 0x60,               /* mov rax,[rsp+96] */
    0x48, 0x89, 0x44, 0x24, 0x20,               /* mov [rsp+32],rax (slot 4) */
    0x48, 0x8B, 0x44, 0x24, 0x00,               /* mov rax,[rsp+0] (return a) */
    0x48, 0x83, 0xC4, 0x38,                     /* add rsp,56 */
    0xC3,                                       /* ret (return) */
    0x48, 0x83, 0xC4, 0x38,                     /* add rsp,56 (fall-through guard) */
    0xC3                                        /* ret (guard) */
};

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

/* ---- per-case layout: label offsets, .text size, call fixup sites ---- */

typedef struct {
    const u8 *stub;    u32 stub_len;
    const u8 *sum;     u32 sum_len;
    const u8 *main;    u32 main_len;
    u32 off_sum;       /* label 1: the callee, first fn in source order */
    u32 off_main;      /* label 2: main */
    u32 used;          /* .text total (no globals in either program) */
    u32 fx0_off;       /* rel32 site of the _Start -> main call */
    u32 fx1_off;       /* rel32 site of the main -> callee call */
} Case;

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

/* ---- one (program, target) run: labels, fixups, then every byte ---- */

static void check_case(const char *tag, const Codegen *g, const Case *c)
{
    char name[96];
    sprintf(name, "%s: 3 labels", tag);
    ck(g->nlabels == 3, name);
    sprintf(name, "%s: label 0 (_Start) at 0, defined", tag);
    ck(g->labels[0].defined == 1 && g->labels[0].sec == SEC_TEXT &&
       g->labels[0].off == 0, name);
    sprintf(name, "%s: label 1 (callee) at %u", tag, c->off_sum);
    ck(g->labels[1].defined == 1 && g->labels[1].off == c->off_sum, name);
    sprintf(name, "%s: label 2 (main) at %u", tag, c->off_main);
    ck(g->labels[2].defined == 1 && g->labels[2].off == c->off_main, name);
    sprintf(name, "%s: .text %u bytes", tag, c->used);
    ck(g->sec[SEC_TEXT].used == c->used, name);
    sprintf(name, "%s: .rodata/.data empty", tag);
    ck(g->sec[SEC_RODATA].used == 0 && g->sec[SEC_DATA].used == 0, name);
    sprintf(name, "%s: 2 call fixups", tag);
    ck(g->nfixups == 2, name);
    if (g->nfixups == 2) {
        sprintf(name, "%s: fixup 0 site %u -> main", tag, c->fx0_off);
        ck(g->fixups[0].sec == SEC_TEXT &&
           g->fixups[0].kind == FX_REL32_BR &&
           g->fixups[0].off == c->fx0_off &&
           g->fixups[0].label == 2 && g->fixups[0].addend == 0, name);
        sprintf(name, "%s: fixup 1 site %u -> callee", tag, c->fx1_off);
        ck(g->fixups[1].sec == SEC_TEXT &&
           g->fixups[1].kind == FX_REL32_BR &&
           g->fixups[1].off == c->fx1_off &&
           g->fixups[1].label == 1 && g->fixups[1].addend == 0, name);
    }
    sprintf(name, "%s: entry stub bytes", tag);
    ck_bytes(g, 0, c->stub, c->stub_len, name);
    sprintf(name, "%s: callee bytes (stack args read at frame+stack_arg_base)",
            tag);
    ck_bytes(g, c->off_sum, c->sum, c->sum_len, name);
    sprintf(name, "%s: main bytes (outgoing args at the frame bottom)", tag);
    ck_bytes(g, c->off_main, c->main, c->main_len, name);
}

/* one program: parse + check once, then codegen on both descriptors */
static void run_program(const char *tag, const char *src,
                        const Case *uefi, const Case *lin)
{
    Parser ps;
    Sema sm;
    Codegen g;
    const Program *prog;
    char name[96];

    parser_init(&ps, 0, (const u8 *)src, (u32)strlen(src));
    prog = parser_run(&ps);
    sprintf(name, "%s: parse", tag);
    ck(prog != NULL && ps.err == 0, name);
    if (!prog || ps.err) {
        fprintf(stderr, "  parse error at %u:%u: %s\n", ps.err_line,
                ps.err_col, ps.err_msg ? ps.err_msg : "?");
        return;
    }
    sema_init(&sm, (const u8 *)src);
    sprintf(name, "%s: sema", tag);
    ck(sema_run(&sm, prog) == 0, name);
    if (sm.err) {
        fprintf(stderr, "  sema error at %u:%u: %s\n", sm.err_line,
                sm.err_col, sm.err_msg ? sm.err_msg : "?");
        return;
    }

    codegen_init(&g, prog, &target_uefi, (const u8 *)src);
    sprintf(name, "%s: codegen uefi", tag);
    ck(codegen_run(&g) == 0 && g.err == 0, name);
    if (g.err) {
        fprintf(stderr, "  codegen error: %s\n", g.err_msg ? g.err_msg : "?");
        return;
    }
    {
        char t2[80];
        sprintf(t2, "%s/uefi", tag);
        check_case(t2, &g, uefi);
    }

    codegen_init(&g, prog, &target_linux, (const u8 *)src);
    sprintf(name, "%s: codegen linux", tag);
    ck(codegen_run(&g) == 0 && g.err == 0, name);
    if (g.err) {
        fprintf(stderr, "  codegen error: %s\n", g.err_msg ? g.err_msg : "?");
        return;
    }
    {
        char t2[80];
        sprintf(t2, "%s/linux", tag);
        check_case(t2, &g, lin);
    }
}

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

int main(void)
{
    check_descriptors();
    /* 7-argument call: uefi passes 3 stack arguments, linux 1 */
    run_program("p1", p1_src, &c_p1_uefi, &c_p1_linux);
    /* 5-argument call: uefi passes 1 stack argument, linux none */
    run_program("p2", p2_src, &c_p2_uefi, &c_p2_linux);
    if (g_fail == 0) {
        printf("test_codegen_stack: all byte patterns match\n");
        return 0;
    }
    printf("test_codegen_stack: %d checks failed\n", g_fail);
    return 1;
}
