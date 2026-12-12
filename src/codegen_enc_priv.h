/* codegen_enc.c — pomeha stage 4, the x86_64 encoder (docs/backend.md §3).

   Table-driven: every instruction form used by v0.1 is emitted by exactly
   one helper, legacy encodings only (backend.md §3.1). The helpers write
   into the per-section growable byte buffers (.text/.rodata/.data, no
   .bss) and record fixups and labels during emission; the container writer
   patches them later in one pass (backend.md §2, §3). Narrow stores keep
   the canonical 64-bit form of the value in registers and slots alike. */

#ifndef POMEHA_CODEGEN_ENC_PRIV_H
#define POMEHA_CODEGEN_ENC_PRIV_H

#include "codegen.h"

#include "codegen_internal.h"

u8 *sec_bump(Codegen *g, SecId s, u32 n);

void e8(Codegen *g, SecId s, u8 b);

void e16(Codegen *g, SecId s, u16 v);

void e32(Codegen *g, SecId s, u32 v);

void e64(Codegen *g, SecId s, u64 v);

u32 new_label(Codegen *g);

void def_label(Codegen *g, u32 id, SecId s, u32 off);

void add_fixup(Codegen *g, SecId s, u32 off, u8 kind, u32 label, u64 addend);

void rex(Codegen *g, SecId s, int w, int reg, int index, int rm);

u32 mem_disp(Codegen *g, SecId s, int mod, int reg, int base, s32 disp);

int pick_mod(s32 disp);

u32 mem_auto(Codegen *g, SecId s, int reg, int base, s32 disp);

void op_prefix(Codegen *g, SecId s, u32 width);

int rex_w(int width);

void alu_rr(Codegen *g, int op, int dst, int src, u32 width);

void alu_ri(Codegen *g, int op, int dst, s32 imm, u32 width);

void mov_rr(Codegen *g, int dst, int src, u32 width);

void mov_ri(Codegen *g, int dst, u64 imm);

void mov_rm(Codegen *g, int dst, int base, s32 disp, u32 width, int ext);

void mov_rr_narrow(Codegen *g, int r, u32 width, int ext);

void mov_mr(Codegen *g, int base, s32 disp, int src, u32 width);

void mov_mi(Codegen *g, int base, s32 disp, u64 imm, u32 width);

void lea_rm(Codegen *g, int dst, int base, s32 disp);

void lea_ri(Codegen *g, int dst, int base, int index, int scale_log2, s32 disp);

u32 lea_rip(Codegen *g, int dst, u32 label, u64 addend);

u32 rip_access(Codegen *g, int reg, u32 label, u32 width, int ext, int store);

void setcc(Codegen *g, int cc, int dst);

void zext_byte(Codegen *g, int r);

void jmp32(Codegen *g, u32 label);

void jcc32(Codegen *g, int cc, u32 label);

void call32(Codegen *g, u32 label);

void ret_instr(Codegen *g);

void sub_rsp(Codegen *g, u32 imm);

void add_rsp(Codegen *g, u32 imm);

void syscall_instr(Codegen *g);

void imul_rr(Codegen *g, int dst, int src, u32 width);

void div_rm(Codegen *g, int rm, int signed_div);

void cqo(Codegen *g);

void shift_cl(Codegen *g, int op, int rm, u32 width);

void unary_rm(Codegen *g, int op, int rm, u32 width);

void test_rr(Codegen *g, int a, int b);

extern u8 cg_sink;

#endif
