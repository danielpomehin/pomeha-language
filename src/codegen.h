/* codegen.h — pomeha stage 4 interface: checked program + Target ->
   x86_64 machine-code bytes (docs/backend.md §1–§5, architecture.md §2).
   Consumes the AST only through parser.h and sema.h; the program handed
   in must be the unchanged output of a successful parser_run that passed
   sema_run (architecture.md §1: stage N+1 runs only on zero diagnostics).

   Deviation note (T12, accepted by the user): the Files line of TASK.md
   names src/pe.c for the PE32+ writer and no src/target.h / src/target.c.
   The Target descriptor therefore lives here, and pe.c holds the UEFI
   descriptor values plus the PE32+ writer — the responsibility split
   architecture.md §2 gives src/target_uefi.c. */

#ifndef POMEHA_CODEGEN_H
#define POMEHA_CODEGEN_H

#include "parser.h"
#include "sema.h"
#include <stddef.h>

typedef int32_t s32;

/* ---- x86_64 register encodings (0..15 = the ModRM reg/rm space) ---- */

enum {
    RG_RAX = 0,  RG_RCX = 1,  RG_RDX = 2,  RG_RBX = 3,
    RG_RSP = 4,  RG_RBP = 5,  RG_RSI = 6,  RG_RDI = 7,
    RG_R8  = 8,  RG_R9  = 9,  RG_R10 = 10, RG_R11 = 11,
    RG_R12 = 12, RG_R13 = 13, RG_R14 = 14, RG_R15 = 15
};

/* ---- Target descriptor (docs/backend.md §5; §6.3 for the uefi values).
   v0.1 has no floats and no aggregate arguments or returns (syntax.md
   §4.5, §10), so every argument and return is integer/bool/pointer: the
   integer class only. RBP is excluded from every pool (backend.md §4). */

typedef struct {
    const char *name;            /* CLI name (architecture.md §4) */
    u8 int_arg_regs[6];          /* ordered integer argument registers
                                    (SysV: 6 per §7.3, MS x64: 4) */
    u32 n_int_arg_regs;          /* register argument count; args beyond it
                                    go on the stack */
    u8 int_ret_reg;              /* integer return register */
    u8 callee_saved_int[7];      /* fixed push order: R15 down to R8, then
                                    RBX, then RSI/RDI where nonvolatile */
    u32 n_callee_saved_int;
    u32 shadow_space_bytes;      /* MS x64: 32; SysV: 0 */
    u32 stack_arg_base;          /* first stack argument at callee entry:
                                    40 (MS x64: 8 return address + 32 shadow)
                                    / 8 (SysV: 8 return address) */
    u32 stack_align;             /* 16 on both targets */
    u32 red_zone;                /* 0 on both (backend.md §5) */
} Target;

/* Defined in pe.c (the UEFI target file of this task, see the header
   note): descriptor values + PE32+ image writer. */
extern const Target target_uefi;

/* Defined in elf.c (the Linux target file, same split as pe.c): SysV
   descriptor values + ELF64 image writer. */
extern const Target target_linux;

/* ---- backend output model (docs/backend.md §2–§3) ---- */

/* Fixed section set: .text (code), .rodata (constants), .data (initialized
   writable); no .bss (backend.md §2). The PE writer names .rodata .rdata. */
typedef enum { SEC_TEXT = 0, SEC_RODATA = 1, SEC_DATA = 2, SEC_COUNT = 3 } SecId;

/* Fixup kinds (docs/backend.md §3.2). All are recorded during emission and
   patched in one pass after layout (§3.3); branches are always rel32, so
   patching never moves code. */
typedef enum {
    FX_REL32_BR  = 0,   /* rel32 to a code label: target - (site + 4) */
    FX_REL32_RIP = 1,   /* RIP-relative to code or data:
                           target - (site + 4) + addend */
    FX_ABS64     = 2    /* 64-bit absolute address in .data/.rdata:
                           ImageBase + target + addend (+ DIR64 .reloc) */
} FixupKind;

typedef struct {
    u8  sec;      /* SecId of the fixup site */
    u8  kind;     /* FixupKind */
    u16 pad;      /* always written as 0, never read */
    u32 off;      /* byte offset of the patch site within the section */
    u32 label;    /* target label id */
    u64 addend;   /* folded into the patch value (backend.md §3.2) */
} Fixup;   /* 16 bytes */

/* One label: (section, offset) defined during emission; referenced by id
   from fixups and from codegen's own branch/call emission. */
typedef struct {
    u8  sec;      /* SecId the label is defined in */
    u8  defined;  /* 1 once its offset is final */
    u16 pad;      /* always written as 0, never read */
    u32 off;      /* byte offset within the section */
} Label;   /* 8 bytes */

/* Label id space: 0 = _Start (AddressOfEntryPoint), 1..NF = functions in
   source order, NF+1..NF+NG = globals in source order, then branch labels
   allocated while emitting. All labels are internal: the compiler is also
   the linker (backend.md §1), no symbols cross the image boundary. */

/* ---- codegen state: all state explicit in this struct, no globals ----
   (the memory blocks behind the pointers are static arrays in codegen.c
   and pe.c, one owner per block, docs/ast.md §10.1) */

typedef struct {
    /* input */
    const u8 *src;             /* file bytes; name slices point here and
                                  stay alive for the whole run (ast.md §2) */
    const Program *prog;       /* checked program (read-only) */
    const Target  *tgt;        /* ABI descriptor (read-only) */

    /* emitted bytes, one growable buffer per section (backend.md §4 of
       architecture.md: per-section growable byte buffers) */
    Arena sec[SEC_COUNT];

    /* fixups and labels, fixed-capacity blocks owned by this stage */
    Fixup *fixups;
    u32    nfixups;
    Label *labels;
    u32    nlabels;

    /* first error, sticky, consistent with the earlier stages: once err
       is 1, every later codegen_run returns 1 without side effects and
       the message stays unchanged. Backend failures have no source
       position (capacity limits only; a checked program cannot fail
       codegen otherwise), so the location is omitted per architecture.md
       §3, and err_line/err_col stay 0. */
    u8   err;
    const char *err_msg;       /* static message, or err_buf */
    char err_buf[80];
} Codegen;

/* Reset the state for one run over the checked program with the given
   target and source bytes (name slices resolve against src). Resets all
   section buffers (bulk free is the only free, docs/ast.md §10.2). No
   allocation. */
void codegen_init(Codegen *g, const Program *prog, const Target *tgt, const u8 *src);

/* Publish stage 3's layout-fact rows for this run (T61, sema.h
   SemaStruct): codegen consumes composite sizes and alignments from these
   rows instead of recomputing the struct layout rule (docs/backend.md §2).
   Call after a clean sema_run and before codegen_run; the rows point into
   the sema arena and must stay alive for the whole run, and must be
   republished for every further run. Without rows (host unit tests over
   hand-built ASTs) codegen_layout.c computes the same rule itself —
   identical bytes, one formula home. */
void codegen_set_sema(const SemaStruct *rows, u32 nrows);

/* Emit one run: the entry stub into .text (backend.md §6.2), then every
   function, then every global into .data/.rodata. On success returns 0;
   fixups are recorded but NOT patched — layout and the one patch pass are
   the container writer's steps (backend.md §2). On the first failure
   returns 1 with the message recorded; sticky, no recovery. */
int codegen_run(Codegen *cg);

/* ---- union emission (docs/ast.md §7.1; declared by T32, defined in
   codegen.c by T35; T36 checks the emitted bytes in tests/test_codegen.c
   against this block plus docs/ast.md) ----

   Member offset use. Every member offset is the constant 0: all members
   overlap on the union's first byte, there is no per-member offset table,
   and &c.m is *T at the union's own address. The union reading of
   EX_FIELD is the struct field path with two substitutions: the union's
   member table for the field table (resolved by the same route the
   struct path resolves fields) and offset 0 for the field offset.
   Everything else is the existing struct code: base address computation,
   the member's type driving width and value rules (bool members follow
   the same raw-byte rule as bool fields, ast.md §7.1), load/store
   opcodes, chain continuation over composite members (c.halves[i],
   u.s.f), and the ST_ASSIGN / U_ADDR / U_DEREF contexts. A member store
   writes exactly the member's bytes and leaves the rest of the storage
   as the initializer left it.

   Storage overlap. Alignment is the maximum member alignment, size is
   the largest member size rounded up to that alignment (member sizes and
   alignments are the struct field rule values the composite sizing
   machinery already produces — ast.md §4.6, §7.1); the trailing bytes
   are padding, written 0 at initialization and never read, since no
   member reaches them. Every composite size, alignment and stride
   computation that already handles struct types handles union types
   through cg_union_size / cg_union_align the same way: a union-typed
   local occupies a slot sized cg_union_size and aligned cg_union_align,
   the element stride of an array of unions is cg_union_size (already
   alignment-rounded), and a union-typed struct field sits like any
   composite field at the offset its alignment forces. Recursion cannot
   occur: the checker rejects recursive value chains over structs and
   unions as one graph (ast.md §7.1).

   Literal lowering (runtime positions only: local ST_LET.init and the
   nested runtime positions — array-literal elements of union type,
   union-typed fields and members inside an enclosing literal; the
   checker guarantees exactly one FieldInit entry). Fixed order:
   (1) zero the full cg_union_size at the destination, from offset 0
   upward, as immediate-to-memory stores of the largest width that fits
   the remaining bytes (8/4/2/1), unaligned allowed — consumes no
   register; (2) evaluate the single member value through the ordinary
   expression path — no destination register is held across this step,
   the member expression may contain calls; (3) write the member value at
   offset 0 by the ordinary rule for its type: width-store for
   primitives, bool and pointers, the existing aggregate-literal lowering
   in place for struct, union and array members. Zeroing first keeps the
   whole storage defined before any side effect of the member expression.
   Const and global positions emit no code: the global emitter writes the
   member's constant bytes at offset 0 and 0 for every remaining byte of
   cg_union_size, no runtime init pass, section per the existing global
   rule. A union-typed local is fully written exactly once, at creation
   (initializers are mandatory); whole-union assignment, argument passing
   and return are checker errors, so no union copy lowering exists.

   Register policy. Unions add none: no register beyond the struct
   path's, only caller-saved registers of the current target (no
   callee-saved register beyond the prologue's fixed saves, RSP/RBP never
   as data), no spills, no save/restore, no register state across a
   member access. Nothing tracks a tag — no discrimination state anywhere
   in codegen (ast.md §7.1), and no new Codegen state. Example (ast.md
   §7.1): union V { a: [3]u8, b: u16 } has alignment 2, size 4, byte 3
   padding; a local V { b: x } zeroes 4 bytes, then stores 2 at offset 0. */

/* Layout facts of a resolved union declaration (DE_STRUCT with
   is_union = 1), computed from its Field array alone: member sizes and
   alignments per the struct field rule (ast.md §4.6, §7.1), the union
   formula on top. Returns 0 for anything that is not a union
   declaration. */
u64 cg_union_size(const Decl *u);
u32 cg_union_align(const Decl *u);

/* Emit the union reading of EX_STRUCT_LIT at the destination the
   enclosing position owns (fresh local slot, array element, enclosing
   literal field): zero-then-store per the rules above. */
void cg_union_lit(Codegen *cg, const Expr *lit);

/* ---- PE32+ writer (pe.c): layout, one fixup patch pass, serialization ----
   (backend.md §2 steps 2–4; §6.1 image format). Consumes codegen's output
   as-is; writes nothing to disk — main.c owns the file IO around it. */

/* Lay out the image, patch every fixup (one linear pass per section,
   backend.md §3.3), serialize the PE32+ .efi image, return 0. On success
   *image points at the static image block (valid until the next pe_write)
   and *size at its byte length. Returns 1 on capacity or format failure
   (sticky message in err_msg when err_out is not NULL). */
int pe_write(Codegen *cg, u8 **image, u64 *size, const char **err_msg);

/* ---- ELF64 writer (elf.c): layout, one fixup patch pass, serialization ----
   (backend.md §2 steps 2–4; §7.1 image format). Same contract as pe_write;
   ABS64 slots resolve statically to the fixed 0x400000 ET_EXEC base
   (backend.md §3.3, §7.1) — no .reloc on this target. */
int elf_write(Codegen *cg, u8 **image, u64 *size, const char **err_msg);

#endif /* POMEHA_CODEGEN_H */
