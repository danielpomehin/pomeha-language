/* codegen_enc: mov_mr, mov_mi, lea_rm, lea_ri, lea_rip, rip_access, setcc, zext_byte, jmp32, jcc32, call32, ret_instr, sub_rsp, add_rsp, syscall_instr, imul_rr, d.... */

#include "codegen_enc_priv.h"

/* store register into [base+disp] at operand width */
void mov_mr(Codegen *g, int base, s32 disp, int src, u32 width)
{
    if (width == 1) {
        rex(g, SEC_TEXT, 0, src, 0, base);
        e8(g, SEC_TEXT, 0x88);
    } else {
        op_prefix(g, SEC_TEXT, width);
        rex(g, SEC_TEXT, rex_w(width), src, 0, base);
        e8(g, SEC_TEXT, 0x89);
    }
    mem_auto(g, SEC_TEXT, src, base, disp);
}

/* store an immediate into [base+disp] at operand width: the memory-only
   form of the union zeroing rule (codegen.h §union emission — consumes no
   register); the 8-byte form is the sign-extending imm32 encoding, used
   with a zero immediate */
void mov_mi(Codegen *g, int base, s32 disp, u64 imm, u32 width)
{
    if (width == 1) {
        rex(g, SEC_TEXT, 0, 0, 0, base);
        e8(g, SEC_TEXT, 0xC6);
        mem_auto(g, SEC_TEXT, 0, base, disp);
        e8(g, SEC_TEXT, (u8)imm);
        return;
    }
    op_prefix(g, SEC_TEXT, width);
    rex(g, SEC_TEXT, rex_w(width), 0, 0, base);
    e8(g, SEC_TEXT, 0xC7);
    mem_auto(g, SEC_TEXT, 0, base, disp);
    if (width == 2) e16(g, SEC_TEXT, (u16)imm);
    else if (width == 4) e32(g, SEC_TEXT, (u32)imm);
    else if (imm <= 0x7FFFFFFFull) e32(g, SEC_TEXT, (u32)imm);
    else fail(g, "immediate does not fit the memory form");
}

/* lea r64, [base+disp32] */
void lea_rm(Codegen *g, int dst, int base, s32 disp)
{
    rex(g, SEC_TEXT, 1, dst, 0, base);
    e8(g, SEC_TEXT, 0x8D);
    mem_auto(g, SEC_TEXT, dst, base, disp);
}

/* lea r64, [base+index*scale+disp]; scale_log2 0..3; index != RG_RSP */
void lea_ri(Codegen *g, int dst, int base, int index, int scale_log2, s32 disp)
{
    int mod = (disp == 0 && base != RG_RSP) ? 0 : pick_mod(disp);
    rex(g, SEC_TEXT, 1, dst, index, base);
    e8(g, SEC_TEXT, 0x8D);
    e8(g, SEC_TEXT, (u8)((mod << 6) | ((dst & 7) << 3) | 0x04));
    e8(g, SEC_TEXT, (u8)((scale_log2 << 6) | ((index & 7) << 3) | (base & 7)));
    if (mod == 1) e8(g, SEC_TEXT, (u8)disp);
    else if (mod == 2) e32(g, SEC_TEXT, (u32)disp);
}

/* lea r64, [RIP+disp32]; returns the disp32 fixup site offset */
u32 lea_rip(Codegen *g, int dst, u32 label, u64 addend)
{
    u32 at;
    rex(g, SEC_TEXT, 1, dst, 0, 5);
    e8(g, SEC_TEXT, 0x8D);
    e8(g, SEC_TEXT, (u8)(0x05 | ((dst & 7) << 3)));
    at = g->sec[SEC_TEXT].used;           /* the disp32 operand itself */
    e32(g, SEC_TEXT, 0);
    add_fixup(g, SEC_TEXT, at, FX_REL32_RIP, label, addend);
    return at;
}

/* RIP-relative load (store = 0) or store (store = 1) of a global at
   operand width with extension; returns the fixup site offset */
u32 rip_access(Codegen *g, int reg, u32 label, u32 width, int ext, int store)
{
    u32 at;
    if (store) {
        if (width == 1) e8(g, SEC_TEXT, 0x88);
        else {
            op_prefix(g, SEC_TEXT, width);
            rex(g, SEC_TEXT, rex_w(width), reg, 0, 5);
            e8(g, SEC_TEXT, 0x89);
        }
    } else if (ext == EXT_NONE) {
        op_prefix(g, SEC_TEXT, width);
        rex(g, SEC_TEXT, rex_w(width), reg, 0, 5);
        e8(g, SEC_TEXT, 0x8B);
    } else {
        rex(g, SEC_TEXT, 1, reg, 0, 5);
        if (ext == EXT_S && width == 4)
            e8(g, SEC_TEXT, 0x63);              /* movsxd: one-byte opcode */
        else {
            e8(g, SEC_TEXT, 0x0F);
            if (ext == EXT_Z)
                e8(g, SEC_TEXT, (u8)(width == 1 ? 0xB6 : (width == 2 ? 0xB7 : 0xB6)));
            else
                e8(g, SEC_TEXT, (u8)(width == 1 ? 0xBE : (width == 2 ? 0xBF : 0xB6)));
        }
    }
    e8(g, SEC_TEXT, (u8)(0x05 | ((reg & 7) << 3)));
    at = g->sec[SEC_TEXT].used;               /* the disp32 operand itself */
    e32(g, SEC_TEXT, 0);
    add_fixup(g, SEC_TEXT, at, FX_REL32_RIP, label, 0);
    return at;
}

/* setcc r/m8 (low byte of the register) */
void setcc(Codegen *g, int cc, int dst)
{
    rex(g, SEC_TEXT, 0, 0, 0, dst);
    e8(g, SEC_TEXT, 0x0F);
    e8(g, SEC_TEXT, (u8)cc);
    e8(g, SEC_TEXT, (u8)(0xC0 | (dst & 7)));
}

/* movzx r64, r/m8 of the same register: canonicalize after setcc/byte ops */
void zext_byte(Codegen *g, int r)
{
    rex(g, SEC_TEXT, 1, r, 0, r);
    e8(g, SEC_TEXT, 0x0F);
    e8(g, SEC_TEXT, 0xB6);
    e8(g, SEC_TEXT, (u8)(0xC0 | ((r & 7) << 3) | (r & 7)));
}

/* branch/call, always rel32 (backend.md §3.1); the fixup site is the
   rel32 operand itself (patch value = target - (site + 4)) */
void jmp32(Codegen *g, u32 label)
{
    u32 at;
    e8(g, SEC_TEXT, 0xE9);
    at = g->sec[SEC_TEXT].used;
    e32(g, SEC_TEXT, 0);
    add_fixup(g, SEC_TEXT, at, FX_REL32_BR, label, 0);
}

void jcc32(Codegen *g, int cc, u32 label)
{
    u32 at;
    e8(g, SEC_TEXT, 0x0F);
    e8(g, SEC_TEXT, (u8)(0x80 | (cc & 0x0F)));
    at = g->sec[SEC_TEXT].used;
    e32(g, SEC_TEXT, 0);
    add_fixup(g, SEC_TEXT, at, FX_REL32_BR, label, 0);
}

void call32(Codegen *g, u32 label)
{
    u32 at;
    e8(g, SEC_TEXT, 0xE8);
    at = g->sec[SEC_TEXT].used;
    e32(g, SEC_TEXT, 0);
    add_fixup(g, SEC_TEXT, at, FX_REL32_BR, label, 0);
}

void ret_instr(Codegen *g) { e8(g, SEC_TEXT, 0xC3); }

/* sub/add rsp, imm (frame management, backend.md §4) */
void sub_rsp(Codegen *g, u32 imm)
{
    if (imm <= 127) { e8(g, SEC_TEXT, 0x48); e8(g, SEC_TEXT, 0x83); e8(g, SEC_TEXT, 0xEC); e8(g, SEC_TEXT, (u8)imm); }
    else { e8(g, SEC_TEXT, 0x48); e8(g, SEC_TEXT, 0x81); e8(g, SEC_TEXT, 0xEC); e32(g, SEC_TEXT, imm); }
}

void add_rsp(Codegen *g, u32 imm)
{
    if (imm <= 127) { e8(g, SEC_TEXT, 0x48); e8(g, SEC_TEXT, 0x83); e8(g, SEC_TEXT, 0xC4); e8(g, SEC_TEXT, (u8)imm); }
    else { e8(g, SEC_TEXT, 0x48); e8(g, SEC_TEXT, 0x81); e8(g, SEC_TEXT, 0xC4); e32(g, SEC_TEXT, imm); }
}

/* syscall (0F 05): the only form that crosses into the kernel, emitted
   solely by the Linux entry stub for exit_group (backend.md §7.2) */
void syscall_instr(Codegen *g)
{
    e8(g, SEC_TEXT, 0x0F);
    e8(g, SEC_TEXT, 0x05);
}

/* imul r, r/m (dst = dst * src) at operand width */
void imul_rr(Codegen *g, int dst, int src, u32 width)
{
    op_prefix(g, SEC_TEXT, width);
    rex(g, SEC_TEXT, rex_w(width), dst, 0, src);
    e8(g, SEC_TEXT, 0x0F);
    e8(g, SEC_TEXT, 0xAF);
    e8(g, SEC_TEXT, (u8)(0xC0 | ((dst & 7) << 3) | (src & 7)));
}

/* div/idiv r/m64 */
void div_rm(Codegen *g, int rm, int signed_div)
{
    rex(g, SEC_TEXT, 1, 0, 0, rm);
    e8(g, SEC_TEXT, 0xF7);
    e8(g, SEC_TEXT, (u8)(0xC0 | ((signed_div ? 7 : 6) << 3) | (rm & 7)));
}

void cqo(Codegen *g) { e8(g, SEC_TEXT, 0x48); e8(g, SEC_TEXT, 0x99); }

/* shift r/m by CL at operand width */
void shift_cl(Codegen *g, int op, int rm, u32 width)
{
    if (width == 1) e8(g, SEC_TEXT, 0xD2);
    else {
        op_prefix(g, SEC_TEXT, width);
        rex(g, SEC_TEXT, rex_w(width), 0, 0, rm);
        e8(g, SEC_TEXT, 0xD3);
    }
    e8(g, SEC_TEXT, (u8)(0xC0 | (op << 3) | (rm & 7)));
}

/* neg/not r/m at operand width */
void unary_rm(Codegen *g, int op, int rm, u32 width)
{
    if (width == 1) e8(g, SEC_TEXT, 0xF6);
    else {
        op_prefix(g, SEC_TEXT, width);
        rex(g, SEC_TEXT, rex_w(width), 0, 0, rm);
        e8(g, SEC_TEXT, 0xF7);
    }
    e8(g, SEC_TEXT, (u8)(0xC0 | (op << 3) | (rm & 7)));
}
