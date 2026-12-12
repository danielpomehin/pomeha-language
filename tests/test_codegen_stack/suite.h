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

#ifndef POMEHA_TEST_CODEGEN_STACK_SUITE_H
#define POMEHA_TEST_CODEGEN_STACK_SUITE_H

#include <stdio.h>

#include <string.h>

#include "../../src/parser.h"

#include "../../src/sema.h"

#include "../../src/codegen.h"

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

void ck(int ok, const char *name);

void ck_bytes(const Codegen *g, u32 off, const u8 *want, u32 n,
                     const char *name);

void check_descriptors(void);

void check_case(const char *tag, const Codegen *g, const Case *c);

void run_program(const char *tag, const char *src,
                        const Case *uefi, const Case *lin);

extern int g_fail;

#include "data1.h"
#include "data2.h"

#endif
