/* codegen_enc: sec_bump, e8, e16, e32, e64, new_label, def_label, add_fixup, rex, mem_disp, pick_mod, mem_auto, op_prefix, rex_w, alu_rr, alu_ri, mov_rr, mov_ri, .... */

#include "codegen_enc_priv.h"

/* ---- section buffer appends (little-endian multi-byte fields) ---- */
u8 cg_sink;

/* writes after an exhausted buffer land here; the run
                        has already failed and codegen_run returns 1 */
u8 *sec_bump(Codegen *g, SecId s, u32 n)
{
    Arena *a = &g->sec[s];
    u8 *p;
    if (a->used + n > a->cap || a->used + n < a->used) {
        fail(g, "section buffer exhausted");
        return &cg_sink;
    }
    p = a->base + a->used;
    a->used += n;
    return p;
}

void e8(Codegen *g, SecId s, u8 b)  { *sec_bump(g, s, 1) = b; }

void e16(Codegen *g, SecId s, u16 v)
{
    u8 *p = sec_bump(g, s, 2);
    p[0] = (u8)v; p[1] = (u8)(v >> 8);
}

void e32(Codegen *g, SecId s, u32 v)
{
    u8 *p = sec_bump(g, s, 4);
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}

void e64(Codegen *g, SecId s, u64 v)
{
    int i;
    u8 *p = sec_bump(g, s, 8);
    for (i = 0; i < 8; i++) p[i] = (u8)(v >> (8 * i));
}

/* ---- fixups and labels (backend.md §3.2) ---- */
u32 new_label(Codegen *g)
{
    if (cg.next_label >= CG_LABEL_CAP) {
        fail(g, "label table exhausted");
        return 0;
    }
    g->labels[cg.next_label].sec = SEC_TEXT;
    g->labels[cg.next_label].defined = 0;
    g->labels[cg.next_label].pad = 0;
    g->labels[cg.next_label].off = 0;
    return cg.next_label++;
}

void def_label(Codegen *g, u32 id, SecId s, u32 off)
{
    g->labels[id].sec = (u8)s;
    g->labels[id].defined = 1;
    g->labels[id].off = off;
}

void add_fixup(Codegen *g, SecId s, u32 off, u8 kind, u32 label, u64 addend)
{
    Fixup *f;
    if (g->nfixups >= CG_FIXUP_CAP) {
        fail(g, "fixup table exhausted");
        return;
    }
    f = &g->fixups[g->nfixups++];
    f->sec = (u8)s;
    f->kind = kind;
    f->pad = 0;
    f->off = off;
    f->label = label;
    f->addend = addend;
}

void rex(Codegen *g, SecId s, int w, int reg, int index, int rm)
{
    int b = (w ? 8 : 0) | (reg >= 8 ? 4 : 0) | (index >= 8 ? 2 : 0) | (rm >= 8 ? 1 : 0);
    if (b) e8(g, s, (u8)(0x40 | b));
}

/* ModRM (+SIB, +disp) for [base+disp] with a full reg field in 0..15.
   rm 101 with mod 0 is RIP-relative and reserved for the lea/mov RIP forms
   below; rm 101 otherwise is RBP, which never occurs (backend.md §4). */
u32 mem_disp(Codegen *g, SecId s, int mod, int reg, int base, s32 disp)
{
    u32 at = g->sec[s].used;
    if (base == RG_RSP) {
        e8(g, s, (u8)((mod << 6) | ((reg & 7) << 3) | 0x04));
        e8(g, s, 0x24);                      /* SIB: scale 1, no index, base RSP */
    } else {
        e8(g, s, (u8)((mod << 6) | ((reg & 7) << 3) | (base & 7)));
    }
    if (mod == 1) e8(g, s, (u8)disp);
    else if (mod == 2) e32(g, s, (u32)disp);
    return (mod == 2) ? at : 0;
}

int pick_mod(s32 disp) { return (disp >= -128 && disp <= 127) ? 1 : 2; }

/* [base+disp] operand with automatic disp8/disp32 choice; returns the
   offset of the disp32 when one was emitted, else 0 */
u32 mem_auto(Codegen *g, SecId s, int reg, int base, s32 disp)
{
    return mem_disp(g, s, pick_mod(disp), reg, base, disp);
}

void op_prefix(Codegen *g, SecId s, u32 width)
{
    if (width == 2) e8(g, s, 0x66);
}

int rex_w(int width) { return width == 8; }

/* ALU r/m, r (op in the ALU_* enum): dst = dst OP src. Byte order: 66,
   REX, opcode, ModRM. */
void alu_rr(Codegen *g, int op, int dst, int src, u32 width)
{
    if (width == 1) e8(g, SEC_TEXT, (u8)(op * 8 + 0));
    else {
        op_prefix(g, SEC_TEXT, width);
        rex(g, SEC_TEXT, rex_w(width), src, 0, dst);
        e8(g, SEC_TEXT, (u8)(op * 8 + 1));
    }
    e8(g, SEC_TEXT, (u8)(0xC0 | ((src & 7) << 3) | (dst & 7)));
}

/* ALU r/m, imm: dst = dst OP imm (imm8 form 83, imm32 form 81) */
void alu_ri(Codegen *g, int op, int dst, s32 imm, u32 width)
{
    int imm8 = (imm >= -128 && imm <= 127);
    if (width == 1) {
        rex(g, SEC_TEXT, 0, op, 0, dst);
        e8(g, SEC_TEXT, 0x80);
        e8(g, SEC_TEXT, (u8)(0xC0 | (op << 3) | (dst & 7)));
        e8(g, SEC_TEXT, (u8)imm);
        return;
    }
    op_prefix(g, SEC_TEXT, width);
    rex(g, SEC_TEXT, rex_w(width), op, 0, dst);
    e8(g, SEC_TEXT, imm8 ? 0x83 : 0x81);
    e8(g, SEC_TEXT, (u8)(0xC0 | (op << 3) | (dst & 7)));
    if (imm8) e8(g, SEC_TEXT, (u8)imm); else e32(g, SEC_TEXT, (u32)imm);
}

/* mov r/m, r */
void mov_rr(Codegen *g, int dst, int src, u32 width)
{
    if (width == 1) {
        rex(g, SEC_TEXT, 0, src, 0, dst);
        e8(g, SEC_TEXT, 0x88);
    } else {
        op_prefix(g, SEC_TEXT, width);
        rex(g, SEC_TEXT, rex_w(width), src, 0, dst);
        e8(g, SEC_TEXT, 0x89);
    }
    e8(g, SEC_TEXT, (u8)(0xC0 | ((src & 7) << 3) | (dst & 7)));
}

/* mov reg, canonical 64-bit immediate: nonnegative immediates under 2^31
   take the 5-byte imm32 form (which zeroes the upper half), everything
   else movabs with the full canonical value */
void mov_ri(Codegen *g, int dst, u64 imm)
{
    if (imm <= 0x7FFFFFFFull) {
        rex(g, SEC_TEXT, 0, 0, 0, dst);
        e8(g, SEC_TEXT, (u8)(0xB8 + (dst & 7)));
        e32(g, SEC_TEXT, (u32)imm);
        return;
    }
    rex(g, SEC_TEXT, 1, 0, 0, dst);
    e8(g, SEC_TEXT, (u8)(0xB8 + (dst & 7)));
    e64(g, SEC_TEXT, imm);
}

/* load [base+disp] into dst with the given extension; EXT_NONE keeps the
   mov (the upper half is preserved/zeroed per width), EXT_Z/EXT_S use
   movzx/movsx into the full 64-bit register (canonical narrow form) */
void mov_rm(Codegen *g, int dst, int base, s32 disp, u32 width, int ext)
{
    if (ext == EXT_NONE) {
        op_prefix(g, SEC_TEXT, width);
        rex(g, SEC_TEXT, rex_w(width), dst, 0, base);
        e8(g, SEC_TEXT, 0x8B);
        mem_auto(g, SEC_TEXT, dst, base, disp);
        return;
    }
    rex(g, SEC_TEXT, 1, dst, 0, base);
    if (ext == EXT_S && width == 4) {
        e8(g, SEC_TEXT, 0x63);              /* movsxd r64, r/m32: one-byte op */
    } else {
        e8(g, SEC_TEXT, 0x0F);
        if (ext == EXT_Z)
            e8(g, SEC_TEXT, (u8)(width == 1 ? 0xB6 : (width == 2 ? 0xB7 : 0xB6)));
        else
            e8(g, SEC_TEXT, (u8)(width == 1 ? 0xBE : (width == 2 ? 0xBF : 0xB6)));
    }
    mem_auto(g, SEC_TEXT, dst, base, disp);
}

/* narrow a value already held in register r to the canonical 64-bit form
   in place (register operand, never a memory access) */
void mov_rr_narrow(Codegen *g, int r, u32 width, int ext)
{
    rex(g, SEC_TEXT, 1, r, 0, r);
    if (ext == EXT_S && width == 4) {
        e8(g, SEC_TEXT, 0x63);              /* movsxd r64, r/m32: one-byte op */
    } else {
        e8(g, SEC_TEXT, 0x0F);
        if (ext == EXT_Z)
            e8(g, SEC_TEXT, (u8)(width == 1 ? 0xB6 : (width == 2 ? 0xB7 : 0xB6)));
        else
            e8(g, SEC_TEXT, (u8)(width == 1 ? 0xBE : (width == 2 ? 0xBF : 0xB6)));
    }
    e8(g, SEC_TEXT, (u8)(0xC0 | ((r & 7) << 3) | (r & 7)));
}
