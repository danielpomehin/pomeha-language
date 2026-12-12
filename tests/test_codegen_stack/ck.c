/* test_codegen_stack: ck, ck_bytes, check_descriptors, check_case, run_program. */

#include "suite.h"

int g_fail = 0;

void ck(int ok, const char *name)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_fail++;
    }
}

/* compare n bytes of .text at off against want; the first differing byte
   is reported with its absolute offset, so a mismatch names itself */
void ck_bytes(const Codegen *g, u32 off, const u8 *want, u32 n,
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
void check_descriptors(void)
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

/* ---- one (program, target) run: labels, fixups, then every byte ---- */
void check_case(const char *tag, const Codegen *g, const Case *c)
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
void run_program(const char *tag, const char *src,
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
