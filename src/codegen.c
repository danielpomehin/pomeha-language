/* codegen.c — pomeha stage 4: direct x86_64 machine-code emission from the
   sema-checked AST (docs/backend.md §1–§5, architecture.md §2/§4).

   Structure, fixed here:
   - one table-driven encoder below: every instruction form used by v0.1 is
     emitted by exactly one helper, legacy encodings only (backend.md §3.1);
   - per-section growable byte buffers (.text/.rodata/.data, no .bss) and a
     fixup list recorded during emission, patched later by the container
     writer in one pass (backend.md §2, §3);
   - evaluation is memory-first and fully deterministic: every expression
     node owns one fixed stack slot computed by a static pre-pass, scratch
     work happens in RAX/RCX inside a single node, and nothing lives in a
     register across nodes or calls — so no register allocator is needed
     and the nonvolatile pool is allocated exactly never (backend.md §4:
     allocated only for values that must live across calls);
   - narrow values are held canonically in 64-bit form (sign-extended when
     signed, zero-extended when unsigned) in registers and slots alike;
   - constant subexpressions of docs/syntax.md §8.6 L3 are folded at
     compile time in unbounded arithmetic (512-bit working precision; a
     value that leaves that range is a fail-fast diagnostic, architecture
     .md §3 — no guessing, no wraparound emulation); size_of(T) forms
     (§8.8) fold to the u64 byte constant of T through the same derived
     type views every other layout decision consumes — no runtime code
     exists for the form, and both targets emit the identical immediate;
   - struct fields (syntax.md §4.6, addition A1) are pure base+offset
     addressing: a field view carries one constant displacement, loads and
     stores keep the field's own width, and struct globals are laid out in
     .rodata/.data with their padding bytes present. Composite initializers
     (a struct literal inside a struct literal, an array-of-struct literal)
     emit member-by-member into the binding's own bytes, locals and
     globals alike. Union members (ast.md §7.1) reuse the same machinery
     with the member offset pinned to 0: a union view carries every member
     at offset 0 plus the union formula's size and alignment, a union
     literal lowers zero-then-store, and a union global is its member's
     constant bytes plus zero padding. No ABI change: a
     struct never crosses a call boundary (storage, not a value).

   The program handed in is assumed sema-clean (architecture.md §1: stage 4
   runs only after zero diagnostics); every violation of that contract is
   still a fail-fast error, never a guess. */

#include "codegen.h"

/* ---- capacities of the static blocks owned by this stage
   (docs/ast.md §10.1: static fixed blocks, one owner; untouched pages of
   a block are never made resident by the host) ---- */

#define CG_TEXT_BYTES    33554432uLL   /* 32 MiB of code */
#define CG_RODATA_BYTES  16777216uLL   /* 16 MiB of constants */
#define CG_DATA_BYTES    16777216uLL   /* 16 MiB of writable data */
#define CG_FIXUP_CAP     1048576u      /* 1M fixups */
#define CG_LABEL_CAP     1048576u      /* 1M labels */
#define CG_MAX_TOPS      65536u        /* top-level items */
#define CG_MAX_PARAMS    65536u        /* parameters across all functions */
#define CG_MAX_VARS      8192u         /* locals per function */
#define CG_VAR_BYTES     1048576u      /* 1 MiB of locals per function */
#define CG_MAX_TEMPS     2048u         /* expression slots per function */
#define CG_MAX_ARGS      256u          /* arguments per call */
#define CG_MAX_LOOPS     256u          /* while nesting */
#define CG_MAX_TYS       131072u       /* derived type views per run */
#define CG_MAX_FIELDS    65536u        /* struct fields across all views */
#define CG_MAX_STRUCTS   CG_MAX_TOPS   /* struct declarations per run */

static _Alignas(8) u8    cg_text_mem[CG_TEXT_BYTES];
static _Alignas(8) u8    cg_rodata_mem[CG_RODATA_BYTES];
static _Alignas(8) u8    cg_data_mem[CG_DATA_BYTES];
static Fixup cg_fixup_mem[CG_FIXUP_CAP];
static Label cg_label_mem[CG_LABEL_CAP];

/* ---- per-run working state (one static instance, like the memory
   blocks above; the compiler runs one pipeline at a time) ---- */

typedef struct { u64 v[8]; } Big;   /* 512-bit two's complement, LE limbs */

/* One field of a struct view: source selector, byte offset, type view. */
typedef struct { Slice name; u32 off; const struct CGTyS *ty; } CGField;

typedef struct {         /* derived type view (never written back to AST) */
    u8  kind;            /* 0 primitive, 1 pointer, 2 array, 3 struct/union */
    u8  prim;            /* PrimKind when kind = 0 */
    u8  sign;            /* 1 signed, 0 unsigned/bool/pointer */
    u8  is_bool;
    u8  is_union;        /* kind 3: 1 = union, all members overlap at
                            offset 0 (codegen.h §union emission) */
    u32 width;           /* bytes; pointer 8; array len*elem; struct/union
                            size */
    u32 align;           /* bytes; struct = max field alignment */
    u32 elem_size;       /* kind 2: bytes per element */
    u64 alen;            /* kind 2: element count */
    const Type *ast;     /* kind 2: element AST type, else NULL */
    const struct CGTyS *sub;  /* kind 1/2: pointee/element view */
    const CGField *fields;    /* kind 3: fields in declaration order */
    u32 nfields;              /* kind 3: field count */
} CGTy;
typedef struct CGTyS CGTyS;
struct CGTyS { CGTy t; };

/* Memo row of one struct declaration: the view is built on first use;
   state 1 marks a struct whose layout is being computed (self-reference
   through a pointer sees the shell, through a value field is a cycle). */
typedef struct { Slice name; const Decl *decl; const CGTyS *view; u8 state; } CGStruct;

typedef struct { Slice name; const CGTyS *ty; u32 off; u32 size; } CGVar;
typedef struct { Slice name; u32 index; u8 kind; } CGName;  /* 0 glob, 1 fn, 2 struct */

typedef struct {
    Slice name;
    const CGTyS *ret;    /* NULL = void */
    const Param *params; /* contiguous Param array of the AST decl */
    const CGTyS **ptys;  /* precomputed views of the parameter types */
    u32 nparams;
    u32 label;
    const Decl *decl;
} CGFn;
typedef struct { Slice name; const CGTyS *ty; u8 mut; u32 label; u32 size; const Expr *init; } CGGlob;

/* the static blocks of this stage: the tables behind the pointers in cg
   (docs/ast.md §10.1: one owner per block, untouched pages never resident) */
static CGFn cg_fn_tbl[CG_MAX_TOPS];
static CGGlob cg_glob_tbl[CG_MAX_TOPS];
static CGName cg_name_tbl[CG_MAX_TOPS];
static CGVar cg_var_tbl[CG_MAX_VARS];
static CGTyS cg_ty_tbl[CG_MAX_TYS];
static CGStruct cg_struct_tbl[CG_MAX_STRUCTS];
static CGField cg_field_mem[CG_MAX_FIELDS];
static const CGTyS *cg_pty_tbl[CG_MAX_PARAMS];
static u32 cg_nptys;

static struct {
    /* top-level tables, pass 1 over Program */
    CGFn   *fns;    u32 nfns;
    CGGlob *globs;  u32 nglobs;
    const Param *params; u32 nparams;
    CGName *names;  u32 nnames;
    CGStruct *structs; u32 nstructs;
    CGField *fields; u32 nfields;

    /* derived type views */
    CGTyS *tys;     u32 ntys;

    /* current function context */
    u32   cur_fn;          /* index into fns, CG_MAX_TOPS when none */
    CGVar *vars;           /* this function's locals */
    u32   nvars;
    u32   varbytes;        /* bytes of local storage */
    u32   ntemps;          /* expression slots (pre-pass) */
    u32   outbytes;        /* outgoing call area (pre-pass) */
    u32   frame;           /* F of backend.md §4 */
    u32   loop_break[CG_MAX_LOOPS];
    u32   loop_cont[CG_MAX_LOOPS];
    u32   nloops;

    /* label allocation cursor */
    u32 next_label;

    /* cached static type views, rebuilt each run */
    const CGTyS *ty_i64;
    const CGTyS *ty_bool;
    const CGTyS *ty_u64;

    /* lowering position of the union literal cg_union_lit emits (codegen.h
       §union emission): the union view and the RSP offset of the
       destination the enclosing position owns; set by the caller, consumed
       at entry, never held across a member expression */
    const CGTyS *ulit_ty;
    u32 ulit_dst;
} cg;

static u32 align_to(u32 v, u32 a) { return (v + a - 1) / a * a; }

static int fail(Codegen *g, const char *msg)
{
    if (!g->err) {
        g->err = 1;
        g->err_msg = msg;
    }
    return 1;
}

/* ---- section buffer appends (little-endian multi-byte fields) ---- */

static u8 cg_sink;   /* writes after an exhausted buffer land here; the run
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

static void e8(Codegen *g, SecId s, u8 b)  { *sec_bump(g, s, 1) = b; }
static void e16(Codegen *g, SecId s, u16 v)
{
    u8 *p = sec_bump(g, s, 2);
    p[0] = (u8)v; p[1] = (u8)(v >> 8);
}
static void e32(Codegen *g, SecId s, u32 v)
{
    u8 *p = sec_bump(g, s, 4);
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}
static void e64(Codegen *g, SecId s, u64 v)
{
    int i;
    u8 *p = sec_bump(g, s, 8);
    for (i = 0; i < 8; i++) p[i] = (u8)(v >> (8 * i));
}

/* ---- fixups and labels (backend.md §3.2) ---- */

static u32 new_label(Codegen *g)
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

static void def_label(Codegen *g, u32 id, SecId s, u32 off)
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

/* ---- the encoder: one helper per instruction form (backend.md §3.1) ----
   Register operands are the 0..15 encodings; width is operand width in
   bytes. REX.W covers 64-bit operands, REX.B/R/X the high register bits. */

enum { ALU_ADD = 0, ALU_OR = 1, ALU_AND = 4, ALU_SUB = 5, ALU_XOR = 6, ALU_CMP = 7 };
enum { CC_E = 0x94, CC_NE = 0x95, CC_L = 0x9C, CC_GE = 0x9D,
       CC_LE = 0x9E, CC_G = 0x9F, CC_B = 0x92, CC_AE = 0x93,
       CC_BE = 0x96, CC_A = 0x97 };
enum { SH_SHL = 4, SH_SHR = 5, SH_SAR = 7 };
enum { EXT_NONE = 0, EXT_Z = 1, EXT_S = 2 };

static void rex(Codegen *g, SecId s, int w, int reg, int index, int rm)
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
static void alu_rr(Codegen *g, int op, int dst, int src, u32 width)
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
static void alu_ri(Codegen *g, int op, int dst, s32 imm, u32 width)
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
static void mov_rr(Codegen *g, int dst, int src, u32 width)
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
static void mov_ri(Codegen *g, int dst, u64 imm)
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
static void mov_rm(Codegen *g, int dst, int base, s32 disp, u32 width, int ext)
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
static void mov_rr_narrow(Codegen *g, int r, u32 width, int ext)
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
static void mov_mr(Codegen *g, int base, s32 disp, int src, u32 width)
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
static void mov_mi(Codegen *g, int base, s32 disp, u64 imm, u32 width)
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
static void lea_rm(Codegen *g, int dst, int base, s32 disp)
{
    rex(g, SEC_TEXT, 1, dst, 0, base);
    e8(g, SEC_TEXT, 0x8D);
    mem_auto(g, SEC_TEXT, dst, base, disp);
}

/* lea r64, [base+index*scale+disp]; scale_log2 0..3; index != RG_RSP */
static void lea_ri(Codegen *g, int dst, int base, int index, int scale_log2, s32 disp)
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
static u32 lea_rip(Codegen *g, int dst, u32 label, u64 addend)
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
static u32 rip_access(Codegen *g, int reg, u32 label, u32 width, int ext, int store)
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
static void setcc(Codegen *g, int cc, int dst)
{
    rex(g, SEC_TEXT, 0, 0, 0, dst);
    e8(g, SEC_TEXT, 0x0F);
    e8(g, SEC_TEXT, (u8)cc);
    e8(g, SEC_TEXT, (u8)(0xC0 | (dst & 7)));
}

/* movzx r64, r/m8 of the same register: canonicalize after setcc/byte ops */
static void zext_byte(Codegen *g, int r)
{
    rex(g, SEC_TEXT, 1, r, 0, r);
    e8(g, SEC_TEXT, 0x0F);
    e8(g, SEC_TEXT, 0xB6);
    e8(g, SEC_TEXT, (u8)(0xC0 | ((r & 7) << 3) | (r & 7)));
}

/* branch/call, always rel32 (backend.md §3.1); the fixup site is the
   rel32 operand itself (patch value = target - (site + 4)) */
static void jmp32(Codegen *g, u32 label)
{
    u32 at;
    e8(g, SEC_TEXT, 0xE9);
    at = g->sec[SEC_TEXT].used;
    e32(g, SEC_TEXT, 0);
    add_fixup(g, SEC_TEXT, at, FX_REL32_BR, label, 0);
}
static void jcc32(Codegen *g, int cc, u32 label)
{
    u32 at;
    e8(g, SEC_TEXT, 0x0F);
    e8(g, SEC_TEXT, (u8)(0x80 | (cc & 0x0F)));
    at = g->sec[SEC_TEXT].used;
    e32(g, SEC_TEXT, 0);
    add_fixup(g, SEC_TEXT, at, FX_REL32_BR, label, 0);
}
static void call32(Codegen *g, u32 label)
{
    u32 at;
    e8(g, SEC_TEXT, 0xE8);
    at = g->sec[SEC_TEXT].used;
    e32(g, SEC_TEXT, 0);
    add_fixup(g, SEC_TEXT, at, FX_REL32_BR, label, 0);
}

static void ret_instr(Codegen *g) { e8(g, SEC_TEXT, 0xC3); }

/* sub/add rsp, imm (frame management, backend.md §4) */
static void sub_rsp(Codegen *g, u32 imm)
{
    if (imm <= 127) { e8(g, SEC_TEXT, 0x48); e8(g, SEC_TEXT, 0x83); e8(g, SEC_TEXT, 0xEC); e8(g, SEC_TEXT, (u8)imm); }
    else { e8(g, SEC_TEXT, 0x48); e8(g, SEC_TEXT, 0x81); e8(g, SEC_TEXT, 0xEC); e32(g, SEC_TEXT, imm); }
}
static void add_rsp(Codegen *g, u32 imm)
{
    if (imm <= 127) { e8(g, SEC_TEXT, 0x48); e8(g, SEC_TEXT, 0x83); e8(g, SEC_TEXT, 0xC4); e8(g, SEC_TEXT, (u8)imm); }
    else { e8(g, SEC_TEXT, 0x48); e8(g, SEC_TEXT, 0x81); e8(g, SEC_TEXT, 0xC4); e32(g, SEC_TEXT, imm); }
}

/* syscall (0F 05): the only form that crosses into the kernel, emitted
   solely by the Linux entry stub for exit_group (backend.md §7.2) */
static void syscall_instr(Codegen *g)
{
    e8(g, SEC_TEXT, 0x0F);
    e8(g, SEC_TEXT, 0x05);
}

/* imul r, r/m (dst = dst * src) at operand width */
static void imul_rr(Codegen *g, int dst, int src, u32 width)
{
    op_prefix(g, SEC_TEXT, width);
    rex(g, SEC_TEXT, rex_w(width), dst, 0, src);
    e8(g, SEC_TEXT, 0x0F);
    e8(g, SEC_TEXT, 0xAF);
    e8(g, SEC_TEXT, (u8)(0xC0 | ((dst & 7) << 3) | (src & 7)));
}

/* div/idiv r/m64 */
static void div_rm(Codegen *g, int rm, int signed_div)
{
    rex(g, SEC_TEXT, 1, 0, 0, rm);
    e8(g, SEC_TEXT, 0xF7);
    e8(g, SEC_TEXT, (u8)(0xC0 | ((signed_div ? 7 : 6) << 3) | (rm & 7)));
}

static void cqo(Codegen *g) { e8(g, SEC_TEXT, 0x48); e8(g, SEC_TEXT, 0x99); }

/* shift r/m by CL at operand width */
static void shift_cl(Codegen *g, int op, int rm, u32 width)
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
static void unary_rm(Codegen *g, int op, int rm, u32 width)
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
static void test_rr(Codegen *g, int a, int b)
{
    rex(g, SEC_TEXT, 1, b, 0, a);
    e8(g, SEC_TEXT, 0x85);
    e8(g, SEC_TEXT, (u8)(0xC0 | ((b & 7) << 3) | (a & 7)));
}

/* ---- derived type views (backend.md consumes types through the
   annotated AST of parser.h; no type information is written back) ---- */

static CGTyS *ty_new(Codegen *g)
{
    if (cg.ntys >= CG_MAX_TYS) {
        fail(g, "type table exhausted");
        return NULL;
    }
    return &cg.tys[cg.ntys++];
}

static const CGTyS *ty_prim(Codegen *g, int prim)
{
    static const struct { u32 w, a; u8 sign, is_bool; } pt[9] = {
        { 1, 1, 0, 1 },   /* PR_BOOL */
        { 1, 1, 1, 0 },   /* PR_I8   */
        { 2, 2, 1, 0 },   /* PR_I16  */
        { 4, 4, 1, 0 },   /* PR_I32  */
        { 8, 8, 1, 0 },   /* PR_I64  */
        { 1, 1, 0, 0 },   /* PR_U8   */
        { 2, 2, 0, 0 },   /* PR_U16  */
        { 4, 4, 0, 0 },   /* PR_U32  */
        { 8, 8, 0, 0 },   /* PR_U64  */
    };
    CGTyS *t = ty_new(g);
    if (!t) return NULL;
    t->t.kind = 0;
    t->t.prim = (u8)prim;
    t->t.sign = pt[prim].sign;
    t->t.is_bool = pt[prim].is_bool;
    t->t.is_union = 0;
    t->t.width = pt[prim].w;
    t->t.align = pt[prim].a;
    t->t.elem_size = 0;
    t->t.alen = 0;
    t->t.ast = NULL;
    t->t.sub = NULL;
    t->t.fields = NULL;
    t->t.nfields = 0;
    return t;
}

static const CGTyS *ty_ptr(Codegen *g, const CGTyS *pointee)
{
    CGTyS *t = ty_new(g);
    if (!t) return NULL;
    t->t.kind = 1;
    t->t.prim = 0;
    t->t.sign = 0;
    t->t.is_bool = 0;
    t->t.is_union = 0;
    t->t.width = 8;
    t->t.align = 8;
    t->t.elem_size = 0;
    t->t.alen = 0;
    t->t.ast = NULL;
    t->t.sub = pointee;
    t->t.fields = NULL;
    t->t.nfields = 0;
    return t;
}

/* Memo row of a struct type by name, or NULL. */
static CGStruct *struct_by_name(Codegen *g, Slice name)
{
    u32 i, j;
    for (i = 0; i < cg.nstructs; i++) {
        CGStruct *st = &cg.structs[i];
        if (st->name.len != name.len) continue;
        for (j = 0; j < name.len; j++)
            if (g->src[st->name.off + j] != g->src[name.off + j]) break;
        if (j == name.len) return st;
    }
    return NULL;
}

/* Field view of a struct by selector, or NULL. */
static const CGField *field_view(Codegen *g, const CGTyS *st, Slice name)
{
    u32 i, j;
    for (i = 0; i < st->t.nfields; i++) {
        const CGField *f = &st->t.fields[i];
        if (f->name.len != name.len) continue;
        for (j = 0; j < name.len; j++)
            if (g->src[f->name.off + j] != g->src[name.off + j]) break;
        if (j == name.len) return f;
    }
    return NULL;
}

/* ---- union layout facts (codegen.h §union emission): the union formula
   computed from a resolved union declaration's Field array — alignment is
   the maximum member alignment, size the largest member size rounded up
   to it. Member sizes and alignments come out of the struct field rule
   (ast.md §4.6, §7.1), the same formula the view branch of ty_of_ast
   applies; named member types resolve through the struct table collect_tops
   filled for this run (cg_src mirrors the run's source bytes for the name
   comparison). Both helpers return 0 for anything that is not a union
   declaration; a valid union never yields alignment 0. ---- */

static const u8 *cg_src;   /* the running source bytes, for member-name
                              resolution inside the Decl-only helpers */

static u32 cg_layout_depth;   /* union-nesting guard: value cycles through
                                 structs and unions are checker-rejected
                                 (ast.md §7.1), the cap is fail-fast insurance */

static const Decl *cg_named_decl(const Type *t)
{
    u32 i, j;
    Slice name = t->u.name;
    if (!cg_src) return NULL;
    for (i = 0; i < cg.nstructs; i++) {
        CGStruct *st = &cg.structs[i];
        if (st->name.len != name.len) continue;
        for (j = 0; j < name.len; j++)
            if (cg_src[st->name.off + j] != cg_src[name.off + j]) break;
        if (j == name.len) return st->decl;
    }
    return NULL;
}

/* syntax.md §4.6/§4.7: a field or member of composite type (a struct, a
   union, or an array of them) is placed at alignment 8, whatever the
   composite's own alignment; its size and the stride of its elements stay
   the composite's own. */
static u32 cg_field_align(const Type *t, u32 natural)
{
    while (t->kind == TY_ARRAY)
        t = t->u.arr.elem;
    return (t->kind == TY_NAMED && natural < 8) ? 8 : natural;
}

/* size and alignment of one member type by the struct field rule; returns
   1 when the type cannot be laid out (unknown name, oversized array) */
static int cg_member_layout(const Type *t, u64 *size, u32 *align, u32 depth)
{
    static const u8 wa[9] = { 1, 1, 2, 4, 8, 1, 2, 4, 8 };  /* the ty_prim
                                                 widths, align = width */
    u32 i;
    if (depth > 64) return 1;
    switch (t->kind) {
    case TY_PRIM:
        if (t->prim >= 9) return 1;
        *size = wa[t->prim];
        *align = wa[t->prim];
        return 0;
    case TY_PTR:
        *size = 8;
        *align = 8;
        return 0;
    case TY_ARRAY:
        if (cg_member_layout(t->u.arr.elem, size, align, depth + 1)) return 1;
        if (*size && t->u.arr.len > 0xFFFFFFFFull / *size) return 1;
        *size *= t->u.arr.len;
        return 0;
    case TY_NAMED: {
        const Decl *d = cg_named_decl(t);
        if (!d || d->kind != DE_STRUCT) return 1;
        if (d->is_union) {
            u32 a;
            u64 s = 0;
            int bad;
            if (cg_layout_depth >= 64) return 1;
            cg_layout_depth++;
            a = cg_union_align(d);
            bad = (a == 0);
            if (!bad) s = cg_union_size(d);
            cg_layout_depth--;
            *align = a;
            *size = s;
            return bad;
        }
        /* struct member: offsets accumulate at natural alignment, size is
           the end rounded up to the max field alignment — the ty_of_ast
           formula, restated here so the Decl-only helpers stay pure */
        {
            u64 off = 0;
            u32 ma = 1;
            for (i = 0; i < d->u.strct.nfields; i++) {
                u64 fs;
                u32 fa;
                if (cg_member_layout(d->u.strct.fields[i].ty, &fs, &fa,
                                     depth + 1)) return 1;
                if (fs == 0) return 1;
                fa = cg_field_align(d->u.strct.fields[i].ty, fa);
                off = (off + fa - 1) / fa * fa;
                off += fs;
                if (fa > ma) ma = fa;
            }
            *size = (off + ma - 1) / ma * ma;
            *align = ma;
            return 0;
        }
    }
    default:
        return 1;
    }
}

u64 cg_union_size(const Decl *u)
{
    u64 max = 0;
    u32 maxa = 1;
    u32 i;
    if (!u || u->kind != DE_STRUCT || !u->is_union)
        return 0;
    for (i = 0; i < u->u.strct.nfields; i++) {
        u64 fs;
        u32 fa;
        if (cg_member_layout(u->u.strct.fields[i].ty, &fs, &fa, 0)) return 0;
        fa = cg_field_align(u->u.strct.fields[i].ty, fa);
        if (fs > max) max = fs;
        if (fa > maxa) maxa = fa;
    }
    return (max + maxa - 1) / maxa * maxa;
}

u32 cg_union_align(const Decl *u)
{
    u32 maxa = 1;
    u32 i;
    if (!u || u->kind != DE_STRUCT || !u->is_union)
        return 0;
    for (i = 0; i < u->u.strct.nfields; i++) {
        u64 fs;
        u32 fa;
        if (cg_member_layout(u->u.strct.fields[i].ty, &fs, &fa, 0)) return 0;
        fa = cg_field_align(u->u.strct.fields[i].ty, fa);
        if (fa > maxa) maxa = fa;
    }
    return maxa;
}

static const CGTyS *ty_of_ast(Codegen *g, const Type *t)
{
    const CGTyS *e;
    CGTyS *r;
    switch (t->kind) {
    case TY_PRIM:
        return ty_prim(g, t->prim);
    case TY_PTR:
        e = ty_of_ast(g, t->u.inner);
        if (!e) return NULL;
        return ty_ptr(g, e);
    case TY_ARRAY:
        e = ty_of_ast(g, t->u.arr.elem);
        if (!e) return NULL;
        if (t->u.arr.len > 0xFFFFFFFFull / (e->t.width ? e->t.width : 1)) {
            fail(g, "array type too large");
            return NULL;
        }
        r = ty_new(g);
        if (!r) return NULL;
        r->t.kind = 2;
        r->t.prim = 0;
        r->t.sign = 0;
        r->t.is_bool = 0;
        r->t.is_union = 0;
        r->t.width = (u32)(t->u.arr.len * e->t.width);
        r->t.align = e->t.align;
        r->t.elem_size = e->t.width;
        r->t.alen = t->u.arr.len;
        r->t.ast = t->u.arr.elem;
        r->t.sub = e;
        r->t.fields = NULL;
        r->t.nfields = 0;
        return r;
    case TY_NAMED: {
        /* Struct or union view, built once per declaration (syntax.md
           §4.6, ast.md §7.1): struct fields in declaration order at
           natural alignment, struct alignment the max field alignment,
           size rounded up to it; union members all at offset 0 per the
           codegen.h §union emission rules. A self-reference through a
           pointer sees the memoized shell (pointers are 8 bytes
           regardless of the pointee); a value-field cycle is an error the
           semantic stage reports first. */
        CGStruct *st = struct_by_name(g, t->u.name);
        CGTyS *shell;
        u32 off = 0, align = 1, i;
        if (!st)
            return fail(g, "internal: unknown struct type"), NULL;
        if (st->view)
            return st->view;
        shell = ty_new(g);
        if (!shell) return NULL;
        shell->t.kind = 3;
        shell->t.prim = 0;
        shell->t.sign = 0;
        shell->t.is_bool = 0;
        shell->t.is_union = st->decl->is_union;
        shell->t.width = 0;
        shell->t.align = 1;
        shell->t.elem_size = 0;
        shell->t.alen = 0;
        shell->t.ast = NULL;
        shell->t.sub = NULL;
        shell->t.fields = NULL;
        shell->t.nfields = 0;
        st->view = shell;
        st->state = 1;
        if (cg.nfields + st->decl->u.strct.nfields > CG_MAX_FIELDS ||
            cg.nfields + st->decl->u.strct.nfields < cg.nfields)
            return fail(g, "field table exhausted"), NULL;
        /* reserve this view's field block up front: building a member's
           type may recursively build another struct view into the same
           table, and those rows must land past this block (a struct with
           a struct-valued field would otherwise alias the inner view's
           fields through the pointer captured here) */
        CGField *blk = &cg.fields[cg.nfields];
        shell->t.fields = blk;
        shell->t.nfields = st->decl->u.strct.nfields;
        cg.nfields += st->decl->u.strct.nfields;
        if (shell->t.is_union) {
            /* Union view (codegen.h §union emission): every member sits at
               offset 0 — all members overlap on the union's first byte —
               and the shell carries the union formula's size and alignment
               (cg_union_size / cg_union_align), the values slot sizing,
               array strides and composite field placement consume. No
               per-member offset table exists beyond the constant 0. */
            for (i = 0; i < st->decl->u.strct.nfields; i++) {
                const Field *f = &st->decl->u.strct.fields[i];
                const CGTyS *fv = ty_of_ast(g, f->ty);
                if (!fv) return NULL;
                blk[i].name = f->name;
                blk[i].off = 0;
                blk[i].ty = fv;
            }
            shell->t.width = (u32)cg_union_size(st->decl);
            shell->t.align = cg_union_align(st->decl);
            if (shell->t.width == 0)
                return fail(g, "internal: union layout unavailable"), NULL;
            st->state = 2;
            return shell;
        }
        for (i = 0; i < st->decl->u.strct.nfields; i++) {
            const Field *f = &st->decl->u.strct.fields[i];
            const CGTyS *fv = ty_of_ast(g, f->ty);
            CGField *cf = &blk[i];
            u32 fa, fs;
            if (!fv) return NULL;
            fa = cg_field_align(f->ty, fv->t.align);
            fs = fv->t.width;
            if (fs == 0)
                return fail(g, "recursive struct type"), NULL;
            cf->name = f->name;
            off = align_to(off, fa);
            cf->off = off;
            cf->ty = fv;
            off += fs;
            if (fa > align) align = fa;
        }
        shell->t.width = align_to(off, align);
        shell->t.align = align;
        st->state = 2;
        return shell;
    }
    }
    fail(g, "invalid type node");
    return NULL;
}

/* ---- compile-time folding (syntax.md §6.3 const initializers and §8.6
   L3 plus the §8.8 size_of leaves: unbounded integer arithmetic, each
   `as` applies §8.7; the working precision is 512 bits and a value that
   leaves it is a fail-fast diagnostic, never a wraparound) ---- */

static Big big_u64(u64 v)
{
    Big r;
    int i;
    r.v[0] = v;
    for (i = 1; i < 8; i++) r.v[i] = 0;
    return r;
}

static int big_is_zero(Big a)
{
    int i;
    for (i = 0; i < 8; i++)
        if (a.v[i]) return 0;
    return 1;
}

static int big_is_neg(Big a) { return (a.v[7] >> 63) != 0; }

static int big_add(Big *r, Big a, Big b)
{
    u64 carry = 0;
    int i;
    for (i = 0; i < 8; i++) {
        u64 s = a.v[i] + b.v[i];
        u64 c1 = s < a.v[i];
        u64 s2 = s + carry;
        u64 c2 = s2 < s;
        r->v[i] = s2;
        carry = c1 + c2;
    }
    /* signed overflow of 512-bit two's complement: both operands have the
       same sign and the sum has the other one (the carries between limbs
       say nothing about bit 511) */
    if (big_is_neg(a) == big_is_neg(b) && big_is_neg(*r) != big_is_neg(a))
        return 1;   /* unbounded result leaves 512-bit two's complement */
    return 0;
}

static int big_neg(Big *r, Big a)
{
    int i;
    u64 carry = 1;
    for (i = 0; i < 8; i++) {
        u64 s = ~a.v[i] + carry;
        r->v[i] = s;
        carry = s < carry;
    }
    /* overflow only for 2^511 (unreachable below 512 bits of magnitude) */
    if (r->v[7] == 0x8000000000000000ull) {
        for (i = 0; i < 7; i++)
            if (r->v[i]) return 0;
        return 1;
    }
    return 0;
}

static int big_sub(Big *r, Big a, Big b)
{
    Big nb;
    if (big_neg(&nb, b)) return 1;
    return big_add(r, a, nb);
}

/* bitwise not: ~x = -x-1, exact on the two's-complement form */
static void big_not(Big *r, Big a)
{
    int i;
    for (i = 0; i < 8; i++) r->v[i] = ~a.v[i];
}

static void big_bit(Big *r, Big a, Big b, int op)
{
    int i;
    for (i = 0; i < 8; i++)
        r->v[i] = op == 0 ? (a.v[i] & b.v[i])
                : op == 1 ? (a.v[i] ^ b.v[i])
                          : (a.v[i] | b.v[i]);
}

static int big_shl(Big *r, Big a, u64 n)
{
    u64 t[16];
    int i, j, ok;
    u64 sign;
    for (i = 0; i < 8; i++) { t[i] = a.v[i]; t[8 + i] = 0; }
    if (big_is_zero(a)) { *r = a; return 0; }
    if (n >= 512) return 1;
    {
        u64 limb = n / 64, bit = n % 64;
        if (limb) {
            for (j = 15; j >= 0; j--)
                t[j] = j >= (int)limb ? t[j - limb] : 0;
        }
        if (bit) {
            u64 carry = 0;
            for (j = 0; j < 16; j++) {
                u64 nc = t[j] >> (64 - bit);
                t[j] = (t[j] << bit) | carry;
                carry = nc;
            }
        }
    }
    /* representable iff the upper half is the sign extension of bit 511 */
    sign = (t[7] >> 63) ? 0xFFFFFFFFFFFFFFFFull : 0;
    ok = 1;
    for (i = 8; i < 16; i++)
        if (t[i] != sign) ok = 0;
    for (i = 0; i < 8; i++) r->v[i] = t[i];
    return ok ? 0 : 1;
}

static void big_shr(Big *r, Big a, u64 n)
{
    u64 fill = big_is_neg(a) ? 0xFFFFFFFFFFFFFFFFull : 0;
    u64 limb = n / 64, bit = n % 64;
    int j;
    if (n >= 512) {
        for (j = 0; j < 8; j++) r->v[j] = fill;
        return;
    }
    for (j = 0; j < 8; j++)
        r->v[j] = (j + limb < 8) ? a.v[j + limb] : fill;
    if (bit) {
        for (j = 0; j < 8; j++) {
            u64 hi = (j + 1 < 8 && j + 1 + limb < 8) ? r->v[j + 1] :
                     (j + 1 + limb < 8 ? 0 : fill);
            r->v[j] = (r->v[j] >> bit) | (hi << (64 - bit));
        }
    }
}

/* exact 512/512 magnitude division, restoring, bitwise (compile-time
   only: at most 512 shift-subtract steps) */
static void mag_divmod(Big *q, Big *r, Big ma, Big mb)
{
    Big rem;
    int i, j;
    for (j = 0; j < 8; j++) { rem.v[j] = 0; q->v[j] = 0; }
    for (i = 511; i >= 0; i--) {
        u64 bit = (ma.v[i / 64] >> (i % 64)) & 1;
        u64 carry = 0, carry2 = 0;
        /* rem = rem << 1 | bit */
        for (j = 0; j < 8; j++) {
            u64 nc = rem.v[j] >> 63;
            rem.v[j] = (rem.v[j] << 1) | carry;
            carry = nc;
        }
        rem.v[0] |= bit;
        /* compare rem >= mb */
        {
            int ge = 0;
            for (j = 7; j >= 0; j--) {
                if (rem.v[j] != mb.v[j]) { ge = rem.v[j] > mb.v[j]; break; }
                if (j == 0) ge = 1;
            }
            if (ge) {
                /* rem -= mb */
                for (j = 0; j < 8; j++) {
                    u64 sub = mb.v[j] + carry2;
                    u64 ovf = sub < carry2;
                    carry2 = ovf | (rem.v[j] < sub);
                    rem.v[j] = rem.v[j] - sub;
                }
                q->v[i / 64] |= 1ull << (i % 64);
            }
        }
    }
    *r = rem;
}

static int big_divmod(Big *q, Big *r, Big a, Big b)
{
    Big ma, mb, mq, mr;
    int neg_q, neg_r;
    if (big_is_zero(b)) return 1;   /* unreachable: sema rejects */
    /* magnitudes (a, b cannot be 2^511: any op producing it failed above) */
    if (big_is_neg(a)) { if (big_neg(&ma, a)) return 1; }
    else ma = a;
    if (big_is_neg(b)) { if (big_neg(&mb, b)) return 1; }
    else mb = b;
    mag_divmod(&mq, &mr, ma, mb);
    neg_q = (big_is_neg(a) != big_is_neg(b));
    neg_r = big_is_neg(a);
    if (neg_q) { if (big_neg(&mq, mq)) return 1; }
    if (neg_r) { if (big_neg(&mr, mr)) return 1; }
    *q = mq;
    *r = mr;
    return 0;
}

static int big_is_neg_v(Big a) { return big_is_neg(a); }

/* high half of a 64x64 -> 128 product */
static u64 mulhi(u64 a, u64 b)
{
    u32 al = (u32)a, ah = (u32)(a >> 32), bl = (u32)b, bh = (u32)(b >> 32);
    u64 ll = (u64)al * bl;
    u64 lh = (u64)al * bh;
    u64 hl = (u64)ah * bl;
    u64 hh = (u64)ah * bh;
    u64 mid = (ll >> 32) + (lh & 0xFFFFFFFFull) + (hl & 0xFFFFFFFFull);
    return hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
}

/* fold one expression into *out; returns 0 on success */
static int fold_expr(Codegen *g, const Expr *e, Big *out)
{
    Big a, b;
    const Type *tt;
    const CGTyS *t;
    u64 w, i;
    switch (e->kind) {
    case EX_INT_LIT:
        if (e->int_of) {
            fail(g, "integer literal exceeds u64");
            return 1;
        }
        *out = big_u64(e->u.int_val);
        return 0;
    case EX_BOOL_LIT:
        *out = big_u64(e->u.bool_val);
        return 0;
    case EX_SIZE_OF:
        /* syntax.md §8.8: one more constant leaf of §8.6 L3. The value is
           the byte size of the operand type alone, folded from the AST
           layout through the same derived type views every other layout
           decision consumes (ty_of_ast: the struct formula over fields,
           cg_union_size / cg_union_align for unions, len*elem arrays,
           8-byte pointers), so the constant agrees with the slot spans,
           strides and field placements emitted around it. Sema resolved
           and validated the operand; a view failure here is the fail-fast
           internal error, never a guess. */
        t = ty_of_ast(g, e->u.size_of.ty);
        if (!t) return 1;
        *out = big_u64(t->t.width);
        return 0;
    case EX_UNARY:
        if (fold_expr(g, e->u.un.operand, &a)) return 1;
        if (e->op == U_NEG) {
            if (big_neg(out, a)) { fail(g, "constant out of range"); return 1; }
        } else {
            big_not(out, a);
        }
        return 0;
    case EX_CAST:
        tt = e->u.cast.ty;
        if (tt->kind == TY_PRIM && tt->prim == PR_BOOL) {
            fail(g, "cast to bool in constant");
            return 1;
        }
        if (fold_expr(g, e->u.cast.operand, &a)) return 1;
        t = ty_of_ast(g, tt);
        if (!t) return 1;
        w = t->t.width * 8;
        /* value mod 2^width, then reinterpret in the target type */
        for (i = 0; i < 8; i++) {
            u64 lo = i * 64, hi = lo + 64;
            if (lo >= w) out->v[i] = 0;
            else if (hi <= w) out->v[i] = a.v[i];
            else {
                u64 keep = w - lo;
                out->v[i] = a.v[i] & ((keep == 64) ? ~0ull : ((1ull << keep) - 1));
            }
        }
        if (t->t.sign && w < 512) {
            u64 bit = (out->v[(w - 1) / 64] >> ((w - 1) % 64)) & 1;
            if (bit) {
                u64 lo = (w - 1) / 64, pos = (w - 1) % 64;
                for (i = lo; i < 8; i++)
                    out->v[i] |= (i == lo) ? (~0ull << pos) : ~0ull;
            }
        }
        return 0;
    case EX_BINARY:
        if (fold_expr(g, e->u.bin.lhs, &a)) return 1;
        if (fold_expr(g, e->u.bin.rhs, &b)) return 1;
        switch (e->op) {
        case B_ADD: if (big_add(out, a, b)) { fail(g, "constant out of range"); return 1; } return 0;
        case B_SUB: if (big_sub(out, a, b)) { fail(g, "constant out of range"); return 1; } return 0;
        case B_MUL: {
            u64 t[16];
            int j, k, ok;
            u64 sign;
            for (j = 0; j < 16; j++) t[j] = 0;
            for (j = 0; j < 8; j++) {
                u64 carry = 0;
                for (k = 0; k < 8; k++) {
                    u64 lo = a.v[j] * b.v[k];
                    u64 hi = mulhi(a.v[j], b.v[k]);
                    u64 s = t[j + k] + lo;
                    u64 c1 = s < t[j + k];
                    u64 s2 = s + carry;
                    u64 c2 = s2 < s;
                    t[j + k] = s2;
                    carry = hi + c1 + c2;
                }
                for (k = j + 8; carry && k < 16; k++) {
                    u64 s = t[k] + carry;
                    t[k] = s;
                    carry = s < carry;
                }
            }
            sign = (t[7] >> 63) ? ~0ull : 0;
            ok = 1;
            for (j = 8; j < 16; j++)
                if (t[j] != sign) ok = 0;
            if (!ok) { fail(g, "constant out of range"); return 1; }
            for (j = 0; j < 8; j++) out->v[j] = t[j];
            return 0;
        }
        case B_DIV:
        case B_MOD:
            if (big_is_zero(b)) { fail(g, "division by zero in constant"); return 1; }
            if (big_divmod(&a, &b, a, b)) { fail(g, "constant out of range"); return 1; }
            *out = e->op == B_DIV ? a : b;
            return 0;
        case B_SHL:
            if (big_is_neg_v(b)) { fail(g, "negative shift count in constant"); return 1; }
            /* counts above u64 stay out of range for any nonzero value */
            if (b.v[1] | b.v[2] | b.v[3] | b.v[4] | b.v[5] | b.v[6] | b.v[7]) {
                if (big_is_zero(a)) { *out = a; return 0; }
                fail(g, "constant out of range");
                return 1;
            }
            if (big_shl(out, a, b.v[0])) { fail(g, "constant out of range"); return 1; }
            return 0;
        case B_SHR:
            if (big_is_neg_v(b)) { fail(g, "negative shift count in constant"); return 1; }
            /* a count above u64 shifts everything out: arithmetic fill */
            if (b.v[1] | b.v[2] | b.v[3] | b.v[4] | b.v[5] | b.v[6] | b.v[7])
                big_shr(out, a, 512);
            else
                big_shr(out, a, b.v[0]);
            return 0;
        case B_AND: big_bit(out, a, b, 0); return 0;
        case B_XOR: big_bit(out, a, b, 1); return 0;
        case B_OR:  big_bit(out, a, b, 2); return 0;
        default:
            fail(g, "operator not allowed in constant");
            return 1;
        }
    default:
        fail(g, "expression not allowed in constant");
        return 1;
    }
}

/* is e a compile-time constant expression per §8.6 L3? */
static int is_foldable(const Expr *e)
{
    switch (e->kind) {
    case EX_INT_LIT:
    case EX_BOOL_LIT:
    case EX_SIZE_OF:                /* §8.8: a constant leaf, like a literal */
        return 1;
    case EX_UNARY:
        return (e->op == U_NEG || e->op == U_BNOT) && is_foldable(e->u.un.operand);
    case EX_CAST:
        return is_foldable(e->u.cast.operand);
    case EX_BINARY:
        switch (e->op) {
        case B_ADD: case B_SUB: case B_MUL: case B_DIV: case B_MOD:
        case B_SHL: case B_SHR: case B_AND: case B_XOR: case B_OR:
            return is_foldable(e->u.bin.lhs) && is_foldable(e->u.bin.rhs);
        default:
            return 0;
        }
    default:
        return 0;
    }
}

/* fold to the canonical 64-bit immediate of type t (mod 2^width, then the
   type's sign interpretation, syntax.md §8.6/§8.7) */
static int fold_imm(Codegen *g, const Expr *e, const CGTyS *t, u64 *imm)
{
    Big v;
    u64 w, pos, lo;
    if (fold_expr(g, e, &v)) return 1;
    w = (u64)t->t.width * 8;
    lo = 0;
    if (w < 512) {
        u64 limb = w / 64, keep = w % 64;
        if (limb < 8) {
            v.v[limb] &= (keep == 0) ? 0 : ((1ull << keep) - 1);
            for (pos = limb + 1; pos < 8; pos++) v.v[pos] = 0;
        }
    }
    if (t->t.sign && w > 0 && w < 512) {
        pos = w - 1;
        if ((v.v[pos / 64] >> (pos % 64)) & 1) {
            u64 mask = ~0ull << (pos % 64);
            v.v[pos / 64] |= mask;
            for (lo = pos / 64 + 1; lo < 8; lo++) v.v[lo] = ~0ull;
        }
    }
    *imm = v.v[0];
    return 0;
}

/* ---- name tables: two passes over Program (syntax.md §2), the same
   flat namespace sema validated; lookup is linear, deterministic ---- */

static int slice_is(Codegen *g, Slice s, const char *lit)
{
    u32 n = 0, i;
    while (lit[n]) n++;
    if (s.len != n) return 0;
    for (i = 0; i < n; i++)
        if (g->src[s.off + i] != (u8)lit[i]) return 0;
    return 1;
}

static int collect_tops(Codegen *g)
{
    const Program *p = g->prog;
    u32 i;
    cg.nfns = 0;
    cg.nglobs = 0;
    cg.nnames = 0;
    cg.nstructs = 0;
    cg.nfields = 0;
    /* pass 1a: struct memo rows first, so a struct type used before its
       declaration resolves (the namespace is order-independent, §2; the
       views themselves are built lazily by ty_of_ast) */
    for (i = 0; i < p->ndecls; i++) {
        const Decl *d = &p->decls[i];
        if (d->kind != DE_STRUCT)
            continue;
        if (cg.nnames >= CG_MAX_TOPS)
            return fail(g, "too many top-level declarations");
        cg.names[cg.nnames].name = d->u.strct.name;
        cg.names[cg.nnames].index = cg.nstructs;
        cg.names[cg.nnames].kind = 2;
        cg.nnames++;
        cg.structs[cg.nstructs].name = d->u.strct.name;
        cg.structs[cg.nstructs].decl = d;
        cg.structs[cg.nstructs].view = NULL;
        cg.structs[cg.nstructs].state = 0;
        cg.nstructs++;
    }
    /* pass 1b: functions and globals in source order */
    for (i = 0; i < p->ndecls; i++) {
        const Decl *d = &p->decls[i];
        if (d->kind == DE_STRUCT)
            continue;
        if (cg.nfns + cg.nglobs >= CG_MAX_TOPS)
            return fail(g, "too many top-level declarations");
        if (d->kind == DE_FN) {
            CGFn *f = &cg.fns[cg.nfns];
            f->name = d->u.fn.name;
            f->ret = d->u.fn.ret ? ty_of_ast(g, d->u.fn.ret) : NULL;
            if (g->err) return 1;
            f->params = d->u.fn.params;
            f->nparams = d->u.fn.nparams;
            if (cg_nptys + f->nparams > CG_MAX_PARAMS ||
                cg_nptys + f->nparams < cg_nptys)
                return fail(g, "too many parameters");
            f->ptys = &cg_pty_tbl[cg_nptys];
            {
                u32 pi;
                for (pi = 0; pi < f->nparams; pi++) {
                    f->ptys[pi] = ty_of_ast(g, f->params[pi].ty);
                    if (g->err) return 1;
                    cg_nptys++;
                }
            }
            /* labels 1..NF+NG are reserved in declaration order (see
               codegen_run); a global declared before this fn has already
               taken its slot, so the fn formula counts globals too */
            f->label = 1 + cg.nfns + cg.nglobs;
            f->decl = d;
            if (cg.nnames >= CG_MAX_TOPS)
                return fail(g, "too many top-level declarations");
            cg.names[cg.nnames].name = d->u.fn.name;
            cg.names[cg.nnames].index = cg.nfns;
            cg.names[cg.nnames].kind = 1;
            cg.nnames++;
            cg.nfns++;
        } else {
            CGGlob *gl = &cg.globs[cg.nglobs];
            gl->name = d->u.let.name;
            gl->ty = ty_of_ast(g, d->u.let.ty);
            if (g->err) return 1;
            gl->mut = d->mut;
            gl->label = 1 + cg.nfns + cg.nglobs;
            gl->size = gl->ty->t.width;
            gl->init = d->u.let.init;
            if (cg.nnames >= CG_MAX_TOPS)
                return fail(g, "too many top-level declarations");
            cg.names[cg.nnames].name = d->u.let.name;
            cg.names[cg.nnames].index = cg.nglobs;
            cg.names[cg.nnames].kind = 0;
            cg.nnames++;
            cg.nglobs++;
        }
    }
    return 0;
}

static CGName *top_lookup(Codegen *g, Slice name)
{
    u32 i, j;
    for (i = 0; i < cg.nnames; i++) {
        CGName *n = &cg.names[i];
        if (n->name.len != name.len) continue;
        for (j = 0; j < name.len; j++)
            if (g->src[n->name.off + j] != g->src[name.off + j]) break;
        if (j == name.len) return n;
    }
    return NULL;
}

static CGVar *var_lookup(Codegen *g, Slice name)
{
    u32 i, j;
    for (i = 0; i < cg.nvars; i++) {
        CGVar *v = &cg.vars[i];
        if (v->name.len != name.len) continue;
        for (j = 0; j < name.len; j++)
            if (g->src[v->name.off + j] != g->src[name.off + j]) break;
        if (j == name.len) return v;
    }
    return NULL;
}

static CGFn *fn_by_name(Codegen *g, Slice name)
{
    CGName *n = top_lookup(g, name);
    if (!n || n->kind != 1) return NULL;
    return &cg.fns[n->index];
}

static CGGlob *glob_by_name(Codegen *g, Slice name)
{
    CGName *n = top_lookup(g, name);
    if (!n || n->kind != 0) return NULL;
    return &cg.globs[n->index];
}

/* ---- static types used by literal typing (syntax.md §8.6 L4) ---- */

static const CGTyS *expr_type(Codegen *g, const Expr *e, const CGTyS *hint);

static const CGTyS *expr_type(Codegen *g, const Expr *e, const CGTyS *hint)
{
    switch (e->kind) {
    case EX_INT_LIT:
        return hint ? hint : cg.ty_i64;
    case EX_BOOL_LIT:
        return cg.ty_bool;
    case EX_IDENT: {
        CGVar *v = var_lookup(g, e->u.name);
        if (v) return v->ty;
        {
            CGGlob *gl = glob_by_name(g, e->u.name);
            if (gl) return gl->ty;
        }
        fail(g, "internal: unknown name in checked program");
        return NULL;
    }
    case EX_ARRAY_LIT:
        if (!hint || hint->t.kind != 2) {
            fail(g, "internal: array literal outside an array binding");
            return NULL;
        }
        return hint->t.sub;
    case EX_STRUCT_LIT:
        if (!hint || hint->t.kind != 3) {
            fail(g, "internal: struct literal outside a struct binding");
            return NULL;
        }
        return hint;
    case EX_FIELD: {
        const CGTyS *bt = expr_type(g, e->u.fld.base, NULL);
        const CGField *f;
        if (!bt) return NULL;
        if (bt->t.kind != 3) {
            fail(g, "internal: field access on a non-struct");
            return NULL;
        }
        f = field_view(g, bt, e->u.fld.name);
        if (!f) {
            fail(g, "internal: unknown field in checked program");
            return NULL;
        }
        return f->ty;
    }
    case EX_INDEX: {
        const CGTyS *b = expr_type(g, e->u.idx.base, NULL);
        if (!b) return NULL;
        if (b->t.kind != 2) {
            fail(g, "internal: indexing a non-array");
            return NULL;
        }
        return b->t.sub;
    }
    case EX_CALL: {
        CGFn *f;
        if (e->u.call.callee->kind != EX_IDENT) {
            fail(g, "internal: call of a non-name");
            return NULL;
        }
        f = fn_by_name(g, e->u.call.callee->u.name);
        if (!f) {
            fail(g, "internal: call of unknown function");
            return NULL;
        }
        if (!f->ret) {
            fail(g, "internal: void call used as a value");
            return NULL;
        }
        return f->ret;
    }
    case EX_UNARY:
        switch (e->op) {
        case U_NEG:
        case U_BNOT:
            if (is_foldable(e)) return hint ? hint : cg.ty_i64;
            return expr_type(g, e->u.un.operand, NULL);
        case U_NOT:
            return cg.ty_bool;
        case U_DEREF: {
            const CGTyS *t = expr_type(g, e->u.un.operand, NULL);
            if (!t) return NULL;
            if (t->t.kind != 1) {
                fail(g, "internal: dereference of a non-pointer");
                return NULL;
            }
            return t->t.sub;
        }
        case U_ADDR: {
            const CGTyS *t = expr_type(g, e->u.un.operand, NULL);
            if (!t) return NULL;
            return ty_ptr(g, t);
        }
        }
        fail(g, "internal: invalid unary operator");
        return NULL;
    case EX_BINARY: {
        int cmp = e->op >= B_LT && e->op <= B_NE;
        const CGTyS *lt;
        int lf = is_foldable(e->u.bin.lhs);
        int rf = is_foldable(e->u.bin.rhs);
        if (lf && rf && !cmp) return hint ? hint : cg.ty_i64;
        if (rf) {
            lt = expr_type(g, e->u.bin.lhs, NULL);       /* L2: literal takes
                                                           the typed neighbor */
            if (!lt) return NULL;
        } else if (lf) {
            lt = expr_type(g, e->u.bin.rhs, NULL);
            if (!lt) return NULL;
        } else {
            lt = expr_type(g, e->u.bin.lhs, NULL);
            if (!lt) return NULL;
        }
        return cmp ? cg.ty_bool : lt;
    }
    case EX_CAST:
        return ty_of_ast(g, e->u.cast.ty);
    case EX_SIZE_OF:
        return cg.ty_u64;           /* §8.8: u64 exactly, everywhere; not a
                                       literal (§8.6), so no hint retypes it */
    }
    fail(g, "internal: invalid expression node");
    return NULL;
}

/* ---- slot spans (static budget of gen_expr_slot, see the file head) ---- */

static u32 expr_size(Codegen *g, const Expr *e);
static u32 lvalue_size(Codegen *g, const Expr *e);

static u32 lvalue_size(Codegen *g, const Expr *e)
{
    switch (e->kind) {
    case EX_IDENT:
        return 0;                       /* lea, no slot */
    case EX_INDEX:
        return lvalue_size(g, e->u.idx.base) + expr_size(g, e->u.idx.index);
    case EX_FIELD:
        return lvalue_size(g, e->u.fld.base);
    case EX_UNARY:
        if (e->op == U_DEREF) return expr_size(g, e->u.un.operand);
        return 0;
    default:
        return 0;
    }
}

static u32 expr_size(Codegen *g, const Expr *e)
{
    u32 n = 1, i;
    switch (e->kind) {
    case EX_INT_LIT:
    case EX_BOOL_LIT:
    case EX_SIZE_OF:
        return 0;                       /* pure: emitted at the consumer */
    case EX_IDENT:
        return 1;                       /* capture: one slot */
    case EX_INDEX:
        return 1 + expr_size(g, e->u.idx.index) + lvalue_size(g, e->u.idx.base);
    case EX_FIELD:
        return 1 + lvalue_size(g, e->u.fld.base);
    case EX_UNARY:
        if (e->op == U_ADDR) {
            /* the address computation itself takes no scratch slot, but
               every capture path still stores the resulting pointer at the
               span's base slot, so the span is at least one slot; a span of
               lvalue_size lets the next captured value reuse the same slot
               (&binding arguments, binary operands) and clobber it */
            u32 l = lvalue_size(g, e->u.un.operand);
            return l ? l : 1;
        }
        return expr_size(g, e->u.un.operand) + 1;
    case EX_CAST:
        return expr_size(g, e->u.cast.operand) + 1;
    case EX_BINARY:
        n = 1;
        if (!is_foldable(e->u.bin.lhs)) n += expr_size(g, e->u.bin.lhs);
        if (!is_foldable(e->u.bin.rhs)) n += expr_size(g, e->u.bin.rhs);
        return n;
    case EX_CALL:
        n = 1;
        for (i = 0; i < e->u.call.nargs; i++)
            n += is_foldable(&e->u.call.args[i]) ? 1
                 : expr_size(g, &e->u.call.args[i]);
        return n;
    case EX_ARRAY_LIT:
        n = 0;
        for (i = 0; i < e->u.arr.nelems; i++)
            n += is_foldable(&e->u.arr.elems[i]) ? 1
                 : expr_size(g, &e->u.arr.elems[i]);
        return n;
    }
    return 0;
}

/* outgoing call area of one call: shadow space plus stack arguments */
static u32 call_out_bytes(const Target *t, u32 nargs)
{
    u32 stack = nargs > t->n_int_arg_regs ? nargs - t->n_int_arg_regs : 0;
    return t->shadow_space_bytes + 8 * stack;
}

static void scan_call(Codegen *g, const Expr *e)
{
    u32 i;
    if (e->kind != EX_CALL) {
        if (e->kind == EX_UNARY) { scan_call(g, e->u.un.operand); return; }
        if (e->kind == EX_CAST) { scan_call(g, e->u.cast.operand); return; }
        if (e->kind == EX_FIELD) { scan_call(g, e->u.fld.base); return; }
        if (e->kind == EX_BINARY) {
            scan_call(g, e->u.bin.lhs);
            scan_call(g, e->u.bin.rhs);
            return;
        }
        if (e->kind == EX_INDEX) {
            scan_call(g, e->u.idx.base);
            scan_call(g, e->u.idx.index);
            return;
        }
        if (e->kind == EX_ARRAY_LIT) {
            for (i = 0; i < e->u.arr.nelems; i++) scan_call(g, &e->u.arr.elems[i]);
            return;
        }
        if (e->kind == EX_STRUCT_LIT) {
            for (i = 0; i < e->u.slit.ninits; i++) scan_call(g, e->u.slit.inits[i].val);
            return;
        }
        return;
    }
    {
        u32 ob = call_out_bytes(g->tgt, e->u.call.nargs);
        if (ob > cg.outbytes) cg.outbytes = ob;
        if (e->u.call.nargs > CG_MAX_ARGS) {
            fail(g, "too many call arguments");
            return;
        }
        for (i = 0; i < e->u.call.nargs; i++) scan_call(g, &e->u.call.args[i]);
    }
}

/* slot budget of one initializer member: members are emitted sequentially
   into the binding's storage, so the budget is the max of one member
   emission; a nested struct literal or array-of-struct literal recurses
   into its own members (the same rule the emission applies), a scalar
   counts its gen_expr_slot span as usual */
static u32 init_budget(Codegen *g, const Expr *e, const CGTyS *t)
{
    u32 n = 0, i;
    if (t->t.kind == 3) {
        if (t->t.is_union) {
            /* union literal: the checker guarantees exactly one FieldInit
               entry (codegen.h §union emission); the budget is the member
               value's own emission, recursing into nested composite
               literals the same way the struct path does */
            const CGField *m;
            if (!e || e->kind != EX_STRUCT_LIT)
                return fail(g, "internal: union binding without union literal"), 0;
            if (e->u.slit.ninits != 1)
                return fail(g, "internal: union literal member count mismatch"), 0;
            m = field_view(g, t, e->u.slit.inits[0].name);
            if (!m)
                return fail(g, "internal: unknown field in checked program"), 0;
            return init_budget(g, e->u.slit.inits[0].val, m->ty);
        }
        if (!e || e->kind != EX_STRUCT_LIT)
            return fail(g, "internal: struct binding without struct literal"), 0;
        if (e->u.slit.ninits != t->t.nfields)
            return fail(g, "internal: struct literal field count mismatch"), 0;
        for (i = 0; i < t->t.nfields; i++) {
            u32 es = init_budget(g, e->u.slit.inits[i].val, t->t.fields[i].ty);
            if (es > n) n = es;
        }
        return n;
    }
    if (t->t.kind == 2) {
        if (!e || e->kind != EX_ARRAY_LIT)
            return fail(g, "internal: array binding without array literal"), 0;
        if (e->u.arr.nelems != t->t.alen)
            return fail(g, "internal: array literal length mismatch"), 0;
        for (i = 0; i < e->u.arr.nelems; i++) {
            u32 es = init_budget(g, &e->u.arr.elems[i], t->t.sub);
            if (es > n) n = es;
        }
        return n;
    }
    return is_foldable(e) ? 0 : expr_size(g, e);
}

/* per-function pre-pass: locals, slot budget, outgoing area */
static int scan_stmt(Codegen *g, const Stmt *st, u32 *temps);

static int scan_block(Codegen *g, const Block *b, u32 *temps)
{
    u32 i;
    for (i = 0; i < b->nstmts; i++)
        if (scan_stmt(g, &b->stmts[i], temps)) return 1;
    return 0;
}

static int scan_stmt(Codegen *g, const Stmt *st, u32 *temps)
{
    u32 t, i;
    switch (st->kind) {
    case ST_LET: {
        const CGTyS *ty = ty_of_ast(g, st->u.let.ty);
        CGVar *v;
        u32 sz;
        if (g->err) return 1;
        if (cg.nvars >= CG_MAX_VARS) return fail(g, "too many locals");
        if (cg.varbytes + ty->t.width < cg.varbytes ||
            align_to(cg.varbytes, ty->t.align) + ty->t.width > CG_VAR_BYTES)
            return fail(g, "frame too large");
        cg.varbytes = align_to(cg.varbytes, ty->t.align);
        v = &cg.vars[cg.nvars++];
        v->name = st->u.let.name;
        v->ty = ty;
        v->off = cg.varbytes;
        sz = align_to(ty->t.width, 8);
        v->size = sz;
        cg.varbytes += sz;
        if (ty->t.kind == 2 && (!st->u.let.init || st->u.let.init->kind != EX_ARRAY_LIT))
            return fail(g, "internal: array binding without array literal");
        if (ty->t.kind == 3 && (!st->u.let.init || st->u.let.init->kind != EX_STRUCT_LIT))
            return fail(g, "internal: struct binding without struct literal");
        if (ty->t.kind == 3 && ty->t.is_union) {
            /* union literal: exactly one member (codegen.h §union
               emission); the member expression may contain calls, so it
               takes the ordinary call scan like a scalar initializer, and
               the slot budget is the member value's own */
            scan_call(g, st->u.let.init->u.slit.inits[0].val);
            t = init_budget(g, st->u.let.init, ty);
            if (t > *temps) *temps = t;
            return 0;
        }
        if (ty->t.kind == 3) {
            /* field values are emitted sequentially into the binding's
               storage; the slot budget is the max of one member emission,
               recursing into nested struct literals and array-of-struct
               literals (like array elements) */
            if (st->u.let.init->u.slit.ninits != ty->t.nfields)
                return fail(g, "internal: struct literal field count mismatch");
            scan_call(g, st->u.let.init);   /* calls inside member values */
            for (i = 0; i < ty->t.nfields; i++) {
                u32 es = init_budget(g, st->u.let.init->u.slit.inits[i].val,
                                     ty->t.fields[i].ty);
                if (es > *temps) *temps = es;
            }
            return 0;
        }
        if (st->u.let.init && st->u.let.init->kind == EX_ARRAY_LIT) {
            scan_call(g, st->u.let.init);   /* calls inside element values */
            for (i = 0; i < st->u.let.init->u.arr.nelems; i++) {
                u32 es = init_budget(g, &st->u.let.init->u.arr.elems[i],
                                     ty->t.sub);
                if (es > *temps) *temps = es;   /* elements are sequential */
            }
        } else if (st->u.let.init) {
            scan_call(g, st->u.let.init);
            t = is_foldable(st->u.let.init) ? 0 : expr_size(g, st->u.let.init);
            if (t > *temps) *temps = t;
        }
        return 0;
    }
    case ST_ASSIGN:
        scan_call(g, st->u.assign.target);
        scan_call(g, st->u.assign.value);
        t = expr_size(g, st->u.assign.value) + lvalue_size(g, st->u.assign.target) + 2;
        if (t > *temps) *temps = t;
        return 0;
    case ST_IF: {
        u32 bt = 0, et = 0;
        scan_call(g, st->u.ifsel.cond);
        t = expr_size(g, st->u.ifsel.cond) + 1;
        if (scan_block(g, st->u.ifsel.then_blk, &bt)) return 1;
        if (st->u.ifsel.else_blk && scan_block(g, st->u.ifsel.else_blk, &et)) return 1;
        if (bt > t) t = bt;
        if (et > t) t = et;
        if (t > *temps) *temps = t;
        return 0;
    }
    case ST_WHILE: {
        u32 bt = 0;
        scan_call(g, st->u.wh.cond);
        t = expr_size(g, st->u.wh.cond) + 1;
        if (scan_block(g, st->u.wh.body, &bt)) return 1;
        if (bt > t) t = bt;
        if (t > *temps) *temps = t;
        return 0;
    }
    case ST_RETURN:
        if (st->u.ret.value) {
            scan_call(g, st->u.ret.value);
            t = expr_size(g, st->u.ret.value) + 1;
            if (t > *temps) *temps = t;
        }
        return 0;
    case ST_CALL: {
        CGFn *f = fn_by_name(g, st->u.call.name);
        u32 ob;
        if (!f) return fail(g, "internal: call of unknown function");
        if (st->u.call.nargs > CG_MAX_ARGS) return fail(g, "too many call arguments");
        ob = call_out_bytes(g->tgt, st->u.call.nargs);
        if (ob > cg.outbytes) cg.outbytes = ob;
        t = 1;
        for (i = 0; i < st->u.call.nargs; i++) {
            scan_call(g, &st->u.call.args[i]);
            t += is_foldable(&st->u.call.args[i]) ? 1
                 : expr_size(g, &st->u.call.args[i]);
        }
        if (t > *temps) *temps = t;
        return 0;
    }
    case ST_BREAK:
    case ST_CONTINUE:
        return 0;
    }
    return fail(g, "internal: invalid statement node");
}

/* ---- emission ---- */

#define TOFF(g) ((g)->sec[SEC_TEXT].used)
/* Frame, from RSP upward (docs/backend.md §4): outgoing call area, locals,
   temp slots. cg.outbytes is known only after the pre-pass, which then
   shifts every local by it (emit_fn). */
#define TMP_OFF(t) (cg.outbytes + cg.varbytes + 8u * (t))

/* re-establish the canonical 64-bit form after a narrow operation */
static void reext(Codegen *g, int r, const CGTyS *t)
{
    if (!t || t->t.kind != 0) return;
    if (t->t.width == 8) return;
    if (t->t.width == 4 && !t->t.sign) return;   /* 32-bit ops zero the top */
    mov_rr_narrow(g, r, t->t.width, t->t.sign ? EXT_S : EXT_Z);
}

static int jcc_of(int op, int sign)
{
    switch (op) {
    case B_EQ: return CC_E;
    case B_NE: return CC_NE;
    case B_LT: return sign ? CC_L : CC_B;
    case B_LE: return sign ? CC_LE : CC_BE;
    case B_GT: return sign ? CC_G : CC_A;
    case B_GE: return sign ? CC_GE : CC_AE;
    }
    return CC_E;
}

static int load_ext(const CGTyS *t)
{
    /* 8-byte values (u64/i64 and pointers) need no extension: the plain mov
       reads all 8 bytes; a narrow type extends per its sign. */
    if ((t->t.kind == 0 || t->t.kind == 1) && t->t.width == 8) return EXT_NONE;
    if (t->t.kind == 0 && t->t.width == 4 && !t->t.sign) return EXT_NONE;
    return t->t.sign ? EXT_S : EXT_Z;
}

/* load width bytes of [base+disp] canonically into r */
static void load_mem(Codegen *g, int r, int base, s32 disp, const CGTyS *t)
{
    if ((t->t.kind == 0 || t->t.kind == 1) && t->t.width == 8) {
        mov_rm(g, r, base, disp, 8, EXT_NONE);
        return;
    }
    if (t->t.kind == 0 && t->t.width == 4 && !t->t.sign) {
        mov_rm(g, r, base, disp, 4, EXT_NONE);
        return;
    }
    if (t->t.kind != 0 || t->t.width > 8) {
        fail(g, "internal: composite used as a value");
        return;
    }
    mov_rm(g, r, base, disp, t->t.width, t->t.sign ? EXT_S : EXT_Z);
}

static int gen_value_reg(Codegen *g, const Expr *e, const CGTyS *hint, int r, u32 base);
static int gen_expr_slot(Codegen *g, const Expr *e, const CGTyS *hint, u32 base);
static int gen_addr(Codegen *g, const Expr *e, int r, u32 base);
static int gen_elem_base(Codegen *g, const Expr *e, int r, u32 base);
static int emit_call(Codegen *g, u32 fn_label, const Expr *args, u32 nargs,
                     Slice callee_name, u32 base);

/* imul r64, r/m64, imm32 (dst = rm * imm) */
static void imul_ri(Codegen *g, int dst, int rm, s32 imm)
{
    rex(g, SEC_TEXT, 1, dst, 0, rm);
    e8(g, SEC_TEXT, 0x69);
    e8(g, SEC_TEXT, (u8)(0xC0 | ((dst & 7) << 3) | (rm & 7)));
    e32(g, SEC_TEXT, (u32)imm);
}

/* value of e into register r (canonical 64-bit form) */
static int gen_value_reg(Codegen *g, const Expr *e, const CGTyS *hint, int r, u32 base)
{
    u64 imm;
    if (is_foldable(e)) {
        const CGTyS *t = expr_type(g, e, hint);
        if (!t) return 1;
        if (e->kind == EX_BOOL_LIT) imm = e->u.bool_val;
        else if (fold_imm(g, e, t, &imm)) return 1;
        mov_ri(g, r, imm);
        return 0;
    }
    if (e->kind == EX_IDENT) {
        const CGTyS *t = expr_type(g, e, NULL);
        CGVar *v;
        CGGlob *gl;
        if (!t) return 1;
        if (t->t.kind == 2 || t->t.kind == 3)
            return fail(g, "internal: composite used as a value");
        v = var_lookup(g, e->u.name);
        if (v) { load_mem(g, r, RG_RSP, (s32)v->off, t); return 0; }
        gl = glob_by_name(g, e->u.name);
        if (gl) { rip_access(g, r, gl->label, t->t.width, load_ext(t), 0); return 0; }
        return fail(g, "internal: unknown name in checked program");
    }
    if (e->kind == EX_UNARY && e->op == U_ADDR) {
        return gen_addr(g, e->u.un.operand, r, base);
    }
    if (gen_expr_slot(g, e, hint, base)) return 1;
    mov_rm(g, r, RG_RSP, (s32)TMP_OFF(base), 8, EXT_NONE);
    return 0;
}

/* address of the array element 0 of an indexable expression */
static int gen_elem_base(Codegen *g, const Expr *e, int r, u32 base)
{
    CGVar *v;
    CGGlob *gl;
    switch (e->kind) {
    case EX_IDENT:
        v = var_lookup(g, e->u.name);
        if (v) { lea_rm(g, r, RG_RSP, (s32)v->off); return 0; }
        gl = glob_by_name(g, e->u.name);
        if (gl) { lea_rip(g, r, gl->label, 0); return 0; }
        return fail(g, "internal: unknown name in checked program");
    case EX_UNARY:
        if (e->op == U_DEREF)
            return gen_value_reg(g, e->u.un.operand, NULL, r, base);
        return fail(g, "internal: invalid index base");
    case EX_FIELD:
        return gen_addr(g, e, r, base);
    case EX_INDEX:
        return gen_addr(g, e, r, base);
    default:
        return fail(g, "internal: invalid index base");
    }
}

/* address of an lvalue into r */
static int gen_addr(Codegen *g, const Expr *e, int r, u32 base)
{
    CGVar *v;
    CGGlob *gl;
    switch (e->kind) {
    case EX_IDENT:
        v = var_lookup(g, e->u.name);
        if (v) { lea_rm(g, r, RG_RSP, (s32)v->off); return 0; }
        gl = glob_by_name(g, e->u.name);
        if (gl) { lea_rip(g, r, gl->label, 0); return 0; }
        return fail(g, "internal: unknown name in checked program");
    case EX_UNARY:
        if (e->op == U_DEREF)
            return gen_value_reg(g, e->u.un.operand, NULL, r, base);
        return fail(g, "internal: invalid assignment target");
    case EX_FIELD: {
        /* base+offset field addressing (syntax.md §4.6): the base is an
           lvalue chain, the field offset is a constant displacement */
        const CGTyS *bt = expr_type(g, e->u.fld.base, NULL);
        const CGField *f;
        if (!bt) return 1;
        if (bt->t.kind != 3)
            return fail(g, "internal: field access on a non-struct");
        f = field_view(g, bt, e->u.fld.name);
        if (!f)
            return fail(g, "internal: unknown field in checked program");
        if (gen_addr(g, e->u.fld.base, r, base)) return 1;
        if (f->off)
            lea_rm(g, r, r, (s32)f->off);
        return 0;
    }
    case EX_INDEX: {
        const CGTyS *bt = expr_type(g, e->u.idx.base, NULL);
        u32 esz;
        if (!bt) return 1;
        if (bt->t.kind != 2) return fail(g, "internal: indexing a non-array");
        esz = bt->t.elem_size;
        /* base address first (its addressing slots start at `base`), then
           the index (disjoint, after lvalue_size(base) slots); the scaled
           step is applied in the target register itself, the same running
           base the field steps of gen_addr walk */
        if (gen_elem_base(g, e->u.idx.base, r, base)) return 1;
        if (is_foldable(e->u.idx.index)) {
            u64 imm;
            if (fold_imm(g, e->u.idx.index, cg.ty_u64, &imm)) return 1;
            if (esz > 1) {
                if (imm > 0xFFFFFFFFull / esz)
                    return fail(g, "index displacement too large");
                imm *= esz;
            }
            if (imm == 0)
                return 0;
            if (imm <= 0x7FFFFFFFull) {
                lea_rm(g, r, r, (s32)imm);
            } else {
                mov_ri(g, RG_RCX, imm);
                lea_ri(g, r, r, RG_RCX, 0, 0);
            }
        } else {
            u32 ib = base + lvalue_size(g, e->u.idx.base);
            if (gen_value_reg(g, e->u.idx.index, cg.ty_u64, RG_RCX, ib)) return 1;
            if (esz > 1) imul_ri(g, RG_RCX, RG_RCX, (s32)esz);
            lea_ri(g, r, r, RG_RCX, 0, 0);
        }
        return 0;
    }
    default:
        return fail(g, "internal: invalid assignment target");
    }
}

/* call: capture every argument into its slot (left to right, §8.3), load
   the ABI argument registers, place stack arguments above the shadow
   space, and emit the call; the result lands in RAX */
static int emit_call(Codegen *g, u32 fn_label, const Expr *args, u32 nargs,
                     Slice callee_name, u32 base)
{
    const Target *t = g->tgt;
    u32 i, run = 1;
    CGFn *f = fn_by_name(g, callee_name);
    if (!f) return fail(g, "internal: call of unknown function");
    for (i = 0; i < nargs; i++) {
        const CGTyS *pt = NULL;
        u32 slot = base + run;
        u32 span;
        if (i < f->nparams) pt = f->ptys[i];
        if (gen_value_reg(g, &args[i], pt, RG_RAX, slot)) return 1;
        mov_mr(g, RG_RSP, (s32)TMP_OFF(slot), RG_RAX, 8);
        span = is_foldable(&args[i]) ? 1 : expr_size(g, &args[i]);
        run += span;
    }
    for (i = 0; i < nargs && i < t->n_int_arg_regs; i++) {
        u32 slot = base + 1;
        u32 j;
        for (j = 0; j < i; j++)
            slot += is_foldable(&args[j]) ? 1 : expr_size(g, &args[j]);
        mov_rm(g, t->int_arg_regs[i], RG_RSP, (s32)TMP_OFF(slot), 8, EXT_NONE);
    }
    for (i = t->n_int_arg_regs; i < nargs; i++) {
        u32 slot = base + 1;
        u32 j;
        for (j = 0; j < i; j++)
            slot += is_foldable(&args[j]) ? 1 : expr_size(g, &args[j]);
        mov_rm(g, RG_RAX, RG_RSP, (s32)TMP_OFF(slot), 8, EXT_NONE);
        /* the callee reads stack argument k at its [rsp + stack_arg_base + 8k],
           which is the caller's [rsp + shadow + 8k]: the outgoing area is the
           lowest part of the frame */
        mov_mr(g, RG_RSP,
               (s32)(t->shadow_space_bytes + 8u * (i - t->n_int_arg_regs)),
               RG_RAX, 8);
    }
    call32(g, fn_label);
    return 0;
}

/* full emission of e with its value stored at temp slot `base` */
static int gen_expr_slot(Codegen *g, const Expr *e, const CGTyS *hint, u32 base)
{
    switch (e->kind) {
    case EX_INT_LIT:
    case EX_BOOL_LIT: {
        const CGTyS *t = expr_type(g, e, hint);
        u64 imm;
        if (!t) return 1;
        if (e->kind == EX_BOOL_LIT) imm = e->u.bool_val;
        else if (fold_imm(g, e, t, &imm)) return 1;
        mov_ri(g, RG_RAX, imm);
        mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
        return 0;
    }
    case EX_IDENT: {
        const CGTyS *t = expr_type(g, e, NULL);
        CGVar *v;
        CGGlob *gl;
        if (!t) return 1;
        v = var_lookup(g, e->u.name);
        if (v) {
            load_mem(g, RG_RAX, RG_RSP, (s32)v->off, t);
            mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
            return 0;
        }
        gl = glob_by_name(g, e->u.name);
        if (gl) {
            rip_access(g, RG_RAX, gl->label, t->t.width, load_ext(t), 0);
            mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
            return 0;
        }
        return fail(g, "internal: unknown name in checked program");
    }
    case EX_UNARY: {
        const CGTyS *t = expr_type(g, e, hint);
        const CGTyS *ot;
        if (!t) return 1;
        switch (e->op) {
        case U_NEG:
        case U_BNOT:
            ot = is_foldable(e) ? t : expr_type(g, e->u.un.operand, NULL);
            if (!ot) return 1;
            if (gen_value_reg(g, e->u.un.operand, is_foldable(e) ? t : NULL,
                              RG_RAX, base)) return 1;
            unary_rm(g, e->op == U_NEG ? 3 : 2, RG_RAX, ot->t.width);
            reext(g, RG_RAX, ot);
            break;
        case U_NOT:
            if (gen_value_reg(g, e->u.un.operand, NULL, RG_RAX, base)) return 1;
            test_rr(g, RG_RAX, RG_RAX);
            setcc(g, CC_E, RG_RAX);
            zext_byte(g, RG_RAX);
            break;
        case U_DEREF: {
            const CGTyS *pt = t;
            if (gen_value_reg(g, e->u.un.operand, NULL, RG_RAX, base)) return 1;
            load_mem(g, RG_RAX, RG_RAX, 0, pt);
            break;
        }
        case U_ADDR:
            if (gen_addr(g, e->u.un.operand, RG_RAX, base)) return 1;
            break;
        default:
            return fail(g, "internal: invalid unary operator");
        }
        mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
        return 0;
    }
    case EX_CAST: {
        const CGTyS *tt = ty_of_ast(g, e->u.cast.ty);
        if (!tt) return 1;
        if (gen_value_reg(g, e->u.cast.operand, NULL, RG_RAX, base)) return 1;
        if (tt->t.width < 8)
            mov_rr_narrow(g, RG_RAX, tt->t.width, tt->t.sign ? EXT_S : EXT_Z);
        mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
        return 0;
    }
    case EX_INDEX: {
        /* element read = address of the element (gen_addr, the same path
           stores and & take), then one load at the element's width */
        const CGTyS *t = expr_type(g, e, hint);
        if (!t) return 1;
        if (gen_addr(g, e, RG_RAX, base)) return 1;
        load_mem(g, RG_RAX, RG_RAX, 0, t);
        mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
        return 0;
    }
    case EX_FIELD: {
        /* field read = address of the field, then a load at its width */
        const CGTyS *t = expr_type(g, e, NULL);
        if (!t) return 1;
        if (gen_addr(g, e, RG_RAX, base)) return 1;
        load_mem(g, RG_RAX, RG_RAX, 0, t);
        mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
        return 0;
    }
    case EX_BINARY: {
        const CGTyS *t = expr_type(g, e, hint);
        const CGTyS *lt;
        int lf = is_foldable(e->u.bin.lhs);
        int rf = is_foldable(e->u.bin.rhs);
        u32 lbase = base + 1;
        u32 rbase;
        if (!t) return 1;
        if (rf) {
            lt = expr_type(g, e->u.bin.lhs, NULL);
            if (!lt) return 1;
        } else if (lf) {
            lt = expr_type(g, e->u.bin.rhs, NULL);
            if (!lt) return 1;
        } else {
            lt = expr_type(g, e->u.bin.lhs, NULL);
            if (!lt) return 1;
        }
        rbase = lbase + (lf ? 0 : expr_size(g, e->u.bin.lhs));
        /* left to right (syntax.md §8.3): the left operand's effects first */
        if (!lf && gen_expr_slot(g, e->u.bin.lhs, NULL, lbase)) return 1;
        if (!rf && gen_expr_slot(g, e->u.bin.rhs, NULL, rbase)) return 1;
        /* combine: left operand in RAX, right in RCX. Pure (constant)
           children are materialized here; they have no effects, so the
           defined evaluation order is unaffected. */
        if (lf) {
            if (gen_value_reg(g, e->u.bin.lhs, lt, RG_RAX, base)) return 1;
        } else {
            mov_rm(g, RG_RAX, RG_RSP, (s32)TMP_OFF(lbase), 8, EXT_NONE);
        }
        if (rf) {
            if (gen_value_reg(g, e->u.bin.rhs, lt, RG_RCX, base)) return 1;
        } else {
            mov_rm(g, RG_RCX, RG_RSP, (s32)TMP_OFF(rbase), 8, EXT_NONE);
        }
        switch (e->op) {
        case B_ADD:
            alu_rr(g, ALU_ADD, RG_RAX, RG_RCX, t->t.width);
            reext(g, RG_RAX, t);
            break;
        case B_SUB:
            alu_rr(g, ALU_SUB, RG_RAX, RG_RCX, t->t.width);
            reext(g, RG_RAX, t);
            break;
        case B_MUL:
            imul_rr(g, RG_RAX, RG_RCX, t->t.width);
            reext(g, RG_RAX, t);
            break;
        case B_AND:
        case B_OR:
        case B_XOR:
            alu_rr(g, e->op == B_AND ? ALU_AND : (e->op == B_OR ? ALU_OR : ALU_XOR),
                   RG_RAX, RG_RCX, t->t.width);
            reext(g, RG_RAX, t);
            break;
        case B_DIV:
        case B_MOD:
            /* 64-bit division on canonical operands: no spurious #DE for
               narrow types, truncation per syntax.md §8.5 */
            if (t->t.sign) {
                cqo(g);
                div_rm(g, RG_RCX, 1);
            } else {
                alu_rr(g, ALU_XOR, RG_RDX, RG_RDX, 4);
                div_rm(g, RG_RCX, 0);
            }
            if (e->op == B_MOD) mov_rr(g, RG_RAX, RG_RDX, 8);
            break;
        case B_SHL:
        case B_SHR: {
            /* count mod operand width (syntax.md §8.5); SAR for signed >> */
            u32 w = t->t.width;
            int sh = e->op == B_SHL ? SH_SHL : (t->t.sign ? SH_SAR : SH_SHR);
            if (w < 8) alu_ri(g, ALU_AND, RG_RCX, (s32)(w * 8 - 1), 4);
            shift_cl(g, sh, RG_RAX, w);
            reext(g, RG_RAX, t);
            break;
        }
        default:
            alu_rr(g, ALU_CMP, RG_RAX, RG_RCX, lt->t.width);
            setcc(g, jcc_of(e->op, lt->t.sign), RG_RAX);
            zext_byte(g, RG_RAX);
            break;
        }
        mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
        return 0;
    }
    case EX_CALL: {
        const CGTyS *t = expr_type(g, e, hint);
        CGFn *f;
        if (!t) return 1;
        f = fn_by_name(g, e->u.call.callee->u.name);
        if (!f) return fail(g, "internal: call of unknown function");
        if (emit_call(g, f->label, e->u.call.args, e->u.call.nargs,
                      e->u.call.callee->u.name, base)) return 1;
        mov_mr(g, RG_RSP, (s32)TMP_OFF(base), RG_RAX, 8);
        return 0;
    }
    case EX_ARRAY_LIT:
        return fail(g, "internal: array literal outside an array binding");
    case EX_STRUCT_LIT:
        return fail(g, "internal: struct literal outside an initializer");
    }
    return fail(g, "internal: invalid expression node");
}

/* one member of a composite initializer into the binding's storage at off
   from rsp (the runtime analog of emit_const_data): a nested struct
   literal or array-of-struct literal recurses into the member's own
   bytes, a union member delegates to cg_union_lit's zero-then-store, a
   scalar takes the normal gen_value_reg path and one store at
   the member's width; interior padding bytes of the storage are never
   written and never read (the same rule as the .rodata/.data layout) */
static int gen_member_init(Codegen *g, const Expr *e, const CGTyS *t, u32 off)
{
    u32 i;
    if (t->t.kind == 3) {
        if (t->t.is_union) {
            /* union member (codegen.h §union emission): the destination
               the enclosing position owns is this member's own bytes at
               `off`; the zero-then-store lowering is cg_union_lit's */
            if (!e || e->kind != EX_STRUCT_LIT)
                return fail(g, "internal: union binding without union literal");
            if (e->u.slit.ninits != 1)
                return fail(g, "internal: union literal member count mismatch");
            cg.ulit_ty = t;
            cg.ulit_dst = off;
            cg_union_lit(g, e);
            return g->err ? 1 : 0;
        }
        if (!e || e->kind != EX_STRUCT_LIT)
            return fail(g, "internal: struct binding without struct literal");
        if (e->u.slit.ninits != t->t.nfields)
            return fail(g, "internal: struct literal field count mismatch");
        for (i = 0; i < t->t.nfields; i++)
            if (gen_member_init(g, e->u.slit.inits[i].val, t->t.fields[i].ty,
                                off + t->t.fields[i].off)) return 1;
        return 0;
    }
    if (t->t.kind == 2) {
        if (!e || e->kind != EX_ARRAY_LIT)
            return fail(g, "internal: array binding without array literal");
        if (e->u.arr.nelems != t->t.alen)
            return fail(g, "internal: array literal length mismatch");
        for (i = 0; i < e->u.arr.nelems; i++)
            if (gen_member_init(g, &e->u.arr.elems[i], t->t.sub,
                                off + (u32)(i * t->t.elem_size))) return 1;
        return 0;
    }
    if (gen_value_reg(g, e, t, RG_RAX, 0)) return 1;
    mov_mr(g, RG_RSP, (s32)off, RG_RAX, t->t.width);
    return 0;
}

/* ---- union emission (codegen.h §union emission; declared by T32,
   defined here by T35) ---- */

/* the union reading of EX_STRUCT_LIT: zero-then-store into the
   destination the enclosing position owns (fresh local slot, array
   element, enclosing literal field — the ST_LET path and gen_member_init
   set cg.ulit_ty / cg.ulit_dst immediately before calling). Fixed order:
   (1) zero the full union size with immediate-to-memory stores of the
   largest width that fits the remaining bytes (8/4/2/1, unaligned
   allowed), consuming no register; (2) evaluate the single member value
   through the ordinary expression path — no destination register is held
   across this step, the member expression may contain calls; (3) write
   the member value at offset 0 by the ordinary rule for its type, a
   width-store for primitives, bool and pointers, the existing
   aggregate-literal lowering in place for struct, union and array
   members. Zeroing first keeps the whole storage defined before any side
   effect of the member expression. */
void cg_union_lit(Codegen *g, const Expr *lit)
{
    const CGTyS *t = cg.ulit_ty;
    const CGField *m;
    u32 dst = cg.ulit_dst;
    u32 off, size;
    if (!lit || lit->kind != EX_STRUCT_LIT) {
        fail(g, "internal: union literal outside an initializer");
        return;
    }
    if (!t || t->t.kind != 3 || !t->t.is_union) {
        fail(g, "internal: union literal without a union binding");
        return;
    }
    if (lit->u.slit.ninits != 1) {
        fail(g, "internal: union literal member count mismatch");
        return;
    }
    m = field_view(g, t, lit->u.slit.inits[0].name);
    if (!m) {
        fail(g, "internal: unknown field in checked program");
        return;
    }
    /* (1) zero the full storage from offset 0 upward, largest width first
       (the 8/4/2/1 ladder covers every remaining byte count greedily) */
    size = t->t.width;
    for (off = 0; off < size; ) {
        u32 rem = size - off;
        u32 w = rem >= 8 ? 8 : (rem >= 4 ? 4 : (rem >= 2 ? 2 : 1));
        mov_mi(g, RG_RSP, (s32)(dst + off), 0, w);
        off += w;
    }
    if (m->ty->t.kind >= 2) {
        /* (2)+(3) composite member: the existing aggregate-literal
           lowering in place, into the same bytes (the checker guarantees
           the matching literal kind and exactly one entry per level) */
        gen_member_init(g, lit->u.slit.inits[0].val, m->ty, dst);
        return;
    }
    /* scalar member: ordinary expression path, then the width-store */
    if (gen_value_reg(g, lit->u.slit.inits[0].val, m->ty, RG_RAX, 0)) return;
    mov_mr(g, RG_RSP, (s32)dst, RG_RAX, m->ty->t.width);
}

/* ---- statements ---- */

static int gen_block(Codegen *g, const Block *b);

static int gen_stmt(Codegen *g, const Stmt *st)
{
    switch (st->kind) {
    case ST_LET: {
        CGVar *v = var_lookup(g, st->u.let.name);
        if (!v) return fail(g, "internal: unknown local");
        if (v->ty->t.kind == 2) {
            /* array literal into the binding's storage (syntax.md §10):
               one value per element; struct elements recurse
               member-by-member into the element's own bytes */
            const Expr *init = st->u.let.init;
            if (!init || init->kind != EX_ARRAY_LIT)
                return fail(g, "internal: array binding without array literal");
            if (init->u.arr.nelems != v->ty->t.alen)
                return fail(g, "internal: array literal length mismatch");
            if (gen_member_init(g, init, v->ty, v->off)) return 1;
        } else if (v->ty->t.kind == 3) {
            /* struct literal into the binding's storage: one store per
               scalar field, at the field's own width and offset (syntax.md
               §4.6); nested struct literals and array-of-struct literals
               recurse member-by-member into the member's own bytes */
            const Expr *init = st->u.let.init;
            if (!init || init->kind != EX_STRUCT_LIT)
                return fail(g, "internal: struct binding without struct literal");
            if (v->ty->t.is_union ?
                    init->u.slit.ninits != 1 :
                    init->u.slit.ninits != v->ty->t.nfields)
                return fail(g, v->ty->t.is_union
                            ? "internal: union literal member count mismatch"
                            : "internal: struct literal field count mismatch");
            if (gen_member_init(g, init, v->ty, v->off)) return 1;
        } else {
            if (gen_value_reg(g, st->u.let.init, v->ty, RG_RAX, 0)) return 1;
            mov_mr(g, RG_RSP, (s32)v->off, RG_RAX, 8);
        }
        return 0;
    }
    case ST_ASSIGN: {
        const CGTyS *t = expr_type(g, st->u.assign.target, NULL);
        CGVar *v;
        CGGlob *gl;
        if (!t) return 1;
        /* the right side first, then the store (syntax.md §8.3) */
        if (gen_value_reg(g, st->u.assign.value, t, RG_RAX, 0)) return 1;
        if (st->u.assign.target->kind == EX_IDENT) {
            v = var_lookup(g, st->u.assign.target->u.name);
            if (v) { mov_mr(g, RG_RSP, (s32)v->off, RG_RAX, t->t.width); return 0; }
            gl = glob_by_name(g, st->u.assign.target->u.name);
            if (gl) {
                rip_access(g, RG_RAX, gl->label, t->t.width, EXT_NONE, 1);
                return 0;
            }
            return fail(g, "internal: unknown name in checked program");
        }
        if (gen_addr(g, st->u.assign.target, RG_RCX, 0)) return 1;
        mov_mr(g, RG_RCX, 0, RG_RAX, t->t.width);
        return 0;
    }
    case ST_IF: {
        u32 l_else = new_label(g);
        u32 l_end = new_label(g);
        if (gen_value_reg(g, st->u.ifsel.cond, NULL, RG_RAX, 0)) return 1;
        test_rr(g, RG_RAX, RG_RAX);
        jcc32(g, CC_E, st->u.ifsel.else_blk ? l_else : l_end);
        if (gen_block(g, st->u.ifsel.then_blk)) return 1;
        if (st->u.ifsel.else_blk) {
            jmp32(g, l_end);
            def_label(g, l_else, SEC_TEXT, TOFF(g));
            if (gen_block(g, st->u.ifsel.else_blk)) return 1;
        }
        def_label(g, l_end, SEC_TEXT, TOFF(g));
        return 0;
    }
    case ST_WHILE: {
        u32 l_cond = new_label(g);
        u32 l_end = new_label(g);
        def_label(g, l_cond, SEC_TEXT, TOFF(g));
        if (cg.nloops >= CG_MAX_LOOPS) return fail(g, "loop nesting too deep");
        cg.loop_break[cg.nloops] = l_end;
        cg.loop_cont[cg.nloops] = l_cond;
        cg.nloops++;
        if (gen_value_reg(g, st->u.wh.cond, NULL, RG_RAX, 0)) return 1;
        test_rr(g, RG_RAX, RG_RAX);
        jcc32(g, CC_E, l_end);
        if (gen_block(g, st->u.wh.body)) return 1;
        cg.nloops--;
        jmp32(g, l_cond);
        def_label(g, l_end, SEC_TEXT, TOFF(g));
        return 0;
    }
    case ST_RETURN:
        if (st->u.ret.value) {
            if (gen_value_reg(g, st->u.ret.value, cg.fns[cg.cur_fn].ret,
                              RG_RAX, 0)) return 1;
        }
        add_rsp(g, cg.frame);
        ret_instr(g);
        return 0;
    case ST_BREAK:
        if (cg.nloops == 0) return fail(g, "internal: break outside a loop");
        jmp32(g, cg.loop_break[cg.nloops - 1]);
        return 0;
    case ST_CONTINUE:
        if (cg.nloops == 0) return fail(g, "internal: continue outside a loop");
        jmp32(g, cg.loop_cont[cg.nloops - 1]);
        return 0;
    case ST_CALL: {
        CGFn *f = fn_by_name(g, st->u.call.name);
        if (!f) return fail(g, "internal: call of unknown function");
        return emit_call(g, f->label, st->u.call.args, st->u.call.nargs,
                         st->u.call.name, 0);
    }
    }
    return fail(g, "internal: invalid statement node");
}

static int gen_block(Codegen *g, const Block *b)
{
    u32 i;
    for (i = 0; i < b->nstmts; i++)
        if (gen_stmt(g, &b->stmts[i])) return 1;
    return 0;
}

/* ---- functions (prologue per backend.md §4; no nonvolatile register is
   ever allocated, so the prologue only reserves the frame) ---- */

static int emit_fn(Codegen *g, u32 index)
{
    const CGFn *f = &cg.fns[index];
    const Decl *d = f->decl;
    u32 temps = 0, i;
    cg.cur_fn = index;
    cg.nvars = 0;
    cg.varbytes = 0;
    cg.ntemps = 0;
    cg.outbytes = 0;
    cg.nloops = 0;
    for (i = 0; i < f->nparams; i++) {
        const CGTyS *pt = f->ptys[i];
        CGVar *v;
        if (g->err) return 1;
        if (cg.nvars >= CG_MAX_VARS) return fail(g, "too many locals");
        cg.varbytes = align_to(cg.varbytes, pt->t.align);
        v = &cg.vars[cg.nvars++];
        v->name = f->params[i].name;
        v->ty = pt;
        v->off = cg.varbytes;
        v->size = align_to(pt->t.width, 8);
        cg.varbytes += v->size;
    }
    if (scan_block(g, d->u.fn.body, &temps)) return 1;
    if (g->err) return 1;
    if (temps > CG_MAX_TEMPS) return fail(g, "expression too deep for the frame");
    cg.ntemps = temps;
    /* frame F: rsp is 16-byte aligned inside the frame; entry rsp is 8 mod
       16 (return address pushed), so F is 8 mod 16 (backend.md §4) */
    for (i = 0; i < cg.nvars; i++) cg.vars[i].off += cg.outbytes;
    cg.frame = align_to(cg.outbytes + cg.varbytes + 8u * cg.ntemps, 8);
    if ((cg.frame & 15u) == 0) cg.frame += 8;
    def_label(g, f->label, SEC_TEXT, TOFF(g));
    sub_rsp(g, cg.frame);
    for (i = 0; i < f->nparams; i++) {
        CGVar *v = var_lookup(g, f->params[i].name);
        if (!v) return fail(g, "internal: missing parameter slot");
        if (i < g->tgt->n_int_arg_regs) {
            mov_mr(g, RG_RSP, (s32)v->off, g->tgt->int_arg_regs[i], 8);
        } else {
            /* entry rsp + stack_arg_base + 8k, seen from the reserved frame */
            mov_rm(g, RG_RAX, RG_RSP,
                   (s32)(cg.frame + g->tgt->stack_arg_base +
                         8u * (i - g->tgt->n_int_arg_regs)), 8, EXT_NONE);
            mov_mr(g, RG_RSP, (s32)v->off, RG_RAX, 8);
        }
    }
    if (gen_block(g, d->u.fn.body)) return 1;
    /* every body is terminated (syntax.md §6.2); guard bytes for the
       impossible fall-through path */
    add_rsp(g, cg.frame);
    ret_instr(g);
    return 0;
}

/* ---- globals: compile-time initialized data, no .bss (backend.md §2) ----

   base is the section offset where the object's bytes start; composite
   cases pad the section forward to each member position and to the end of
   the object, so interior and trailing padding bytes exist in the image
   (written as 0, never read — the same rule as node padding, ast.md §1). */
static int emit_const_data(Codegen *g, const Expr *e, const CGTyS *t, SecId s,
                           u32 base)
{
    if (t->t.kind == 3) {
        u32 i;
        if (t->t.is_union) {
            /* union global (codegen.h §union emission): no runtime init
               pass — the member's constant bytes at offset 0, then 0 for
               every remaining byte of the union size; the section was
               chosen per the existing global rule by emit_globals */
            const CGField *m;
            if (!e || e->kind != EX_STRUCT_LIT || e->u.slit.ninits != 1)
                return fail(g, "internal: bad union initializer");
            m = field_view(g, t, e->u.slit.inits[0].name);
            if (!m)
                return fail(g, "internal: unknown field in checked program");
            if (emit_const_data(g, e->u.slit.inits[0].val, m->ty, s, base))
                return 1;
            while (g->sec[s].used < base + t->t.width)
                e8(g, s, 0);
            return 0;
        }
        if (!e || e->kind != EX_STRUCT_LIT || e->u.slit.ninits != t->t.nfields)
            return fail(g, "internal: bad struct initializer");
        for (i = 0; i < t->t.nfields; i++) {
            const CGField *f = &t->t.fields[i];
            u32 want = base + f->off;
            Arena *a = &g->sec[s];
            while (a->used < want)
                e8(g, s, 0);
            if (emit_const_data(g, e->u.slit.inits[i].val, f->ty, s, want))
                return 1;
        }
        while (g->sec[s].used < base + t->t.width)
            e8(g, s, 0);
        return 0;
    }
    if (t->t.kind == 2) {
        u32 i;
        if (!e || e->kind != EX_ARRAY_LIT || e->u.arr.nelems != t->t.alen)
            return fail(g, "internal: bad array initializer");
        for (i = 0; i < e->u.arr.nelems; i++)
            if (emit_const_data(g, &e->u.arr.elems[i], t->t.sub, s,
                                base + i * t->t.elem_size)) return 1;
        return 0;
    }
    {
        u64 imm;
        if (e->kind == EX_BOOL_LIT) imm = e->u.bool_val;
        else if (fold_imm(g, e, t, &imm)) return 1;
        if (t->t.width == 1) e8(g, s, (u8)imm);
        else if (t->t.width == 2) e16(g, s, (u16)imm);
        else if (t->t.width == 4) e32(g, s, (u32)imm);
        else e64(g, s, imm);
    }
    return 0;
}

static int emit_globals(Codegen *g)
{
    u32 i;
    for (i = 0; i < cg.nglobs; i++) {
        CGGlob *gl = &cg.globs[i];
        SecId s = gl->mut ? SEC_DATA : SEC_RODATA;
        Arena *a = &g->sec[s];
        u32 off = align_to(a->used, gl->ty->t.align);
        u32 start;
        while (a->used < off) e8(g, s, 0);
        start = a->used;
        def_label(g, gl->label, s, a->used);
        if (emit_const_data(g, gl->init, gl->ty, s, start)) return 1;
    }
    return 0;
}

/* ---- entry stub (backend.md §6.2 / §7.2): label 0 = _Start; it calls
   fn main() -> i32 with no arguments and then either returns the i32
   result in RAX to the firmware (UEFI) or hands it to the exit_group
   syscall (Linux); the Linux stub never returns ---- */

static int emit_entry_stub(Codegen *g, u32 main_label)
{
    const Target *t = g->tgt;
    u32 f = t->shadow_space_bytes;
    if (f == 0) {
        /* SysV descriptor (backend.md §5: shadow space is 0 only on
           Linux): the kernel enters _Start with rsp 16-byte aligned and no
           return address (the words at rsp are argc and friends, never
           read), so rsp is already 16-byte aligned immediately before the
           call. main returns its i32 result sign-extended in RAX;
           exit_group takes the status in RDI (SysV argument register 1)
           and the number 231 in RAX. The syscall ends the process, so no
           ret is emitted and _Start never returns. */
        def_label(g, 0, SEC_TEXT, TOFF(g));
        call32(g, main_label);
        mov_rr(g, RG_RDI, RG_RAX, 8);
        mov_ri(g, RG_RAX, 231);              /* 231 = exit_group */
        syscall_instr(g);
        return 0;
    }
    /* firmware calls _Start per MS x64: rsp is 8 mod 16 at entry (return
       address); pad so rsp is 16-byte aligned around the call */
    while ((8u + f) % 16u) f += 8u;
    def_label(g, 0, SEC_TEXT, TOFF(g));
    sub_rsp(g, f);
    call32(g, main_label);
    add_rsp(g, f);
    ret_instr(g);
    return 0;
}

/* ---- stage interface ---- */

void codegen_init(Codegen *g, const Program *prog, const Target *tgt, const u8 *src)
{
    static u8 *const bases[SEC_COUNT] = { cg_text_mem, cg_rodata_mem, cg_data_mem };
    static const u64 caps[SEC_COUNT] = { CG_TEXT_BYTES, CG_RODATA_BYTES, CG_DATA_BYTES };
    SecId s;
    g->prog = prog;
    g->tgt = tgt;
    g->src = src;
    for (s = 0; s < SEC_COUNT; s++) {
        g->sec[s].base = bases[s];
        g->sec[s].cap = caps[s];
        g->sec[s].used = 0;
    }
    g->fixups = cg_fixup_mem;
    g->nfixups = 0;
    g->labels = cg_label_mem;
    g->nlabels = 0;
    g->err = 0;
    g->err_msg = NULL;
    g->err_buf[0] = 0;
}

int codegen_run(Codegen *g)
{
    u32 i, main_i = CG_MAX_TOPS;
    if (g->err) return 1;
    /* the static blocks of this stage (docs/ast.md §10.1) */
    cg.fns = cg_fn_tbl;
    cg.globs = cg_glob_tbl;
    cg.names = cg_name_tbl;
    cg.vars = cg_var_tbl;
    cg.tys = cg_ty_tbl;
    cg.structs = cg_struct_tbl;
    cg.fields = cg_field_mem;
    cg_src = g->src;      /* member-name resolution for the Decl-only
                             union layout helpers (cg_union_size/align) */
    cg.nfns = 0;
    cg.nglobs = 0;
    cg.nnames = 0;
    cg.ntys = 0;
    cg.nstructs = 0;
    cg.nfields = 0;
    cg_nptys = 0;
    cg.next_label = 1;                    /* label 0 = _Start */
    cg.ty_i64 = ty_prim(g, PR_I64);
    cg.ty_bool = ty_prim(g, PR_BOOL);
    cg.ty_u64 = ty_prim(g, PR_U64);
    if (g->err) return 1;
    if (collect_tops(g)) return 1;
    /* label ids: 0 = _Start, 1..NF+NG reserved by the tables above, then
       branch labels; (re)initialize the whole range for this run */
    cg.next_label = 1 + cg.nfns + cg.nglobs;
    if (cg.next_label > CG_LABEL_CAP) return fail(g, "label table exhausted");
    for (i = 0; i < cg.next_label; i++) {
        g->labels[i].sec = SEC_TEXT;
        g->labels[i].defined = 0;
        g->labels[i].pad = 0;
        g->labels[i].off = 0;
    }
    /* entry: exactly one fn main() -> i32 (checked by sema, syntax.md §2) */
    for (i = 0; i < cg.nfns; i++)
        if (slice_is(g, cg.fns[i].name, "main")) main_i = i;
    if (main_i == CG_MAX_TOPS) return fail(g, "internal: no entry point");
    if (emit_entry_stub(g, cg.fns[main_i].label)) return 1;
    for (i = 0; i < cg.nfns; i++)
        if (emit_fn(g, i)) return 1;
    if (emit_globals(g)) return 1;
    g->nlabels = cg.next_label;
    return g->err ? 1 : 0;
}


