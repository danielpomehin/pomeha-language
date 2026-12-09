/* codegen_enc.c — pomeha stage 4, the x86_64 encoder (docs/backend.md §3).

   Table-driven: every instruction form used by v0.1 is emitted by exactly
   one helper, legacy encodings only (backend.md §3.1). The helpers write
   into the per-section growable byte buffers (.text/.rodata/.data, no
   .bss) and record fixups and labels during emission; the container writer
   patches them later in one pass (backend.md §2, §3). Narrow stores keep
   the canonical 64-bit form of the value in registers and slots alike. */
#include "codegen.h"
#include "codegen_internal.h"


/* ---- section buffer appends (little-endian multi-byte fields) ---- */

static u8 cg_sink;

   /* writes after an exhausted buffer land here; the run
                        has already failed and codegen_run returns 1 */

static u8 *sec_bump(Codegen *g, SecId s, u32 n)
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



static void add_fixup(Codegen *g, SecId s, u32 off, u8 kind, u32 label, u64 addend)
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
static u32 mem_disp(Codegen *g, SecId s, int mod, int reg, int base, s32 disp)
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



static int pick_mod(s32 disp) { return (disp >= -128 && disp <= 127) ? 1 : 2; }



/* [base+disp] operand with automatic disp8/disp32 choice; returns the
   offset of the disp32 when one was emitted, else 0 */

static u32 mem_auto(Codegen *g, SecId s, int reg, int base, s32 disp)
{
    return mem_disp(g, s, pick_mod(disp), reg, base, disp);
}



static void op_prefix(Codegen *g, SecId s, u32 width)
{
    if (width == 2) e8(g, s, 0x66);
}



static int rex_w(int width) { return width == 8; }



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



/* test r/m, r (64-bit only: canonical values keep upper bits significant) */
 void test_rr(Codegen *g, int a, int b)
{
    rex(g, SEC_TEXT, 1, b, 0, a);
    e8(g, SEC_TEXT, 0x85);
    e8(g, SEC_TEXT, (u8)(0xC0 | ((b & 7) << 3) | (a & 7)));
}
