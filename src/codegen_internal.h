/* codegen_internal.h — pomeha stage 4 internal interface shared by
   codegen.c (state, encoder, emission) and codegen_layout.c (the
   composite layout area: ty_of_ast, cg_member_layout, cg_union_size,
   cg_union_align). Stage-internal on purpose (architecture.md §2: the
   stage boundaries are the stage headers): nothing outside these two
   files includes it, and the public interface stays codegen.h. */

#ifndef POMEHA_CODEGEN_INTERNAL_H
#define POMEHA_CODEGEN_INTERNAL_H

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

/* ---- view types and per-run state shared by the two files ---- */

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

typedef struct {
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
} CGState;

/* the one per-run state instance, defined in codegen.c */
extern CGState cg;

/* the running source bytes for the Decl-only layout helpers, published
   by codegen_run (codegen.c) and read in codegen_layout.c */
extern const u8 *cg_src;

/* ---- helpers defined in codegen.c, called from both files ---- */

u32 align_to(u32 v, u32 a);
int fail(Codegen *g, const char *msg);

/* derived type view constructors */
CGTyS *ty_new(Codegen *g);
const CGTyS *ty_prim(Codegen *g, int prim);
const CGTyS *ty_ptr(Codegen *g, const CGTyS *pointee);

/* derived type view of one AST type, built lazily (codegen_layout.c) */
const CGTyS *ty_of_ast(Codegen *g, const Type *t);


/* ---- internals shared across the stage files (auto-added by the split) ---- */

/* ---- emission ---- */

#define TOFF(g) ((g)->sec[SEC_TEXT].used)

/* Frame, from RSP upward (docs/backend.md §4): outgoing call area, locals,
   temp slots. cg.outbytes is known only after the pre-pass, which then
   shifts every local by it (emit_fn). */
#define TMP_OFF(t) (cg.outbytes + cg.varbytes + 8u * (t))

/* ---- the encoder: one helper per instruction form (backend.md §3.1) ----
   Register operands are the 0..15 encodings; width is operand width in
   bytes. REX.W covers 64-bit operands, REX.B/R/X the high register bits. */

enum { ALU_ADD = 0, ALU_OR = 1, ALU_AND = 4, ALU_SUB = 5, ALU_XOR = 6, ALU_CMP = 7 };

enum { CC_E = 0x94, CC_NE = 0x95, CC_L = 0x9C, CC_GE = 0x9D,
       CC_LE = 0x9E, CC_G = 0x9F, CC_B = 0x92, CC_AE = 0x93,
       CC_BE = 0x96, CC_A = 0x97 };

enum { SH_SHL = 4, SH_SHR = 5, SH_SAR = 7 };

enum { EXT_NONE = 0, EXT_Z = 1, EXT_S = 2 };

extern const CGTyS *cg_pty_tbl[CG_MAX_PARAMS];
extern u32 cg_nptys;

void e8(Codegen *g, SecId s, u8 b);
void e16(Codegen *g, SecId s, u16 v);
void e32(Codegen *g, SecId s, u32 v);
void e64(Codegen *g, SecId s, u64 v);
u32 new_label(Codegen *g);
void def_label(Codegen *g, u32 id, SecId s, u32 off);
void rex(Codegen *g, SecId s, int w, int reg, int index, int rm);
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
const CGField *field_view(Codegen *g, const CGTyS *st, Slice name);
int is_foldable(const Expr *e);
int fold_imm(Codegen *g, const Expr *e, const CGTyS *t, u64 *imm);
int slice_is(Codegen *g, Slice s, const char *lit);
int collect_tops(Codegen *g);
CGVar *var_lookup(Codegen *g, Slice name);
CGFn *fn_by_name(Codegen *g, Slice name);
CGGlob *glob_by_name(Codegen *g, Slice name);
const CGTyS *expr_type(Codegen *g, const Expr *e, const CGTyS *hint);
u32 lvalue_size(Codegen *g, const Expr *e);
u32 expr_size(Codegen *g, const Expr *e);
int scan_block(Codegen *g, const Block *b, u32 *temps);
int gen_value_reg(Codegen *g, const Expr *e, const CGTyS *hint, int r, u32 base);
int gen_addr(Codegen *g, const Expr *e, int r, u32 base);
int emit_call(Codegen *g, u32 fn_label, const Expr *args, u32 nargs, Slice callee_name, u32 base);
int gen_member_init(Codegen *g, const Expr *e, const CGTyS *t, u32 off);
int emit_fn(Codegen *g, u32 index);
int emit_globals(Codegen *g);
int emit_entry_stub(Codegen *g, u32 main_label);

#endif /* POMEHA_CODEGEN_INTERNAL_H */
