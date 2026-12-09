/* codegen.c — pomeha stage 4 core: per-run state and the pipeline entry
   points (docs/backend.md §1–§5, architecture.md §2/§4).

   The stage lowers the sema-checked AST to x86_64 machine code; its files:
   - codegen.c        state blocks (sections, fixups, labels, tables), fail,
                      align_to, codegen_init/codegen_run;
   - codegen_enc.c    the table-driven x86_64 encoder;
   - codegen_fold.c   512-bit big-integer arithmetic and compile-time folding;
   - codegen_scan.c   pass-1 collection, name lookup, the slot pre-pass;
   - codegen_expr.c   expression emission;
   - codegen_stmt.c   statement/function/global emission and the entry stub;
   - codegen_layout.c the composite layout area (ty_of_ast, the union
                      formula). Shared internals live in codegen_internal.h.

   Evaluation is memory-first and fully deterministic: every expression node
   owns one fixed stack slot computed by the static pre-pass, and nothing
   lives in a register across nodes or calls (backend.md §4). The program
   handed in is assumed sema-clean (architecture.md §1: stage 4 runs only
   after zero diagnostics); every violation of that contract is still a
   fail-fast error, never a guess. */
#include "codegen.h"
#include "codegen_internal.h"

static _Alignas(8) u8    cg_text_mem[CG_TEXT_BYTES];


static _Alignas(8) u8    cg_rodata_mem[CG_RODATA_BYTES];


static _Alignas(8) u8    cg_data_mem[CG_DATA_BYTES];


static Fixup cg_fixup_mem[CG_FIXUP_CAP];


static Label cg_label_mem[CG_LABEL_CAP];

   /* 512-bit two's complement, LE limbs */

/* the static blocks of this stage: the tables behind the pointers in cg
   (docs/ast.md §10.1: one owner per block, untouched pages never resident) */
static CGFn cg_fn_tbl[CG_MAX_TOPS];


static CGGlob cg_glob_tbl[CG_MAX_TOPS];


static CGName cg_name_tbl[CG_MAX_TOPS];


static CGVar cg_var_tbl[CG_MAX_VARS];


static CGTyS cg_ty_tbl[CG_MAX_TYS];


static CGStruct cg_struct_tbl[CG_MAX_STRUCTS];


static CGField cg_field_mem[CG_MAX_FIELDS];


 const CGTyS *cg_pty_tbl[CG_MAX_PARAMS];


 u32 cg_nptys;



/* ---- per-run working state: the single instance behind every table
   pointer, like the memory blocks above; the compiler runs one pipeline
   at a time. The CGState type is shared with codegen_layout.c through
   codegen_internal.h ---- */

CGState cg;



u32 align_to(u32 v, u32 a) { return (v + a - 1) / a * a; }



int fail(Codegen *g, const char *msg)
{
    if (!g->err) {
        g->err = 1;
        g->err_msg = msg;
    }
    return 1;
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
