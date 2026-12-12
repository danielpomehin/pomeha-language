/* main.c — pomeha compiler entry point.
   Two commands, one per run (pipeline order lexer, parser, semantic,
   codegen, architecture.md §1; CLI per architecture.md §2: --target NAME,
   input paths, -o PATH, all required, no defaults):

     build/pomeha --dump-ast FILE.pomeha
     build/pomeha --target uefi FILE.pomeha -o IMAGE.efi
     build/pomeha --target linux FILE.pomeha -o EXE

   --dump-ast (T9/T11): lex+parse a given .pomeha file, run the sema stage
   after parsing and print a readable AST dump of the checked program.
   Flag name and dump format are this file's choice, documented here:

   Dump format: one line per node, children indented two spaces per level.
   Every node line ends with @line:col, the node's start span (docs/ast.md
   §2; the file index is omitted — the command parses a single file, so it
   is always 0). Types print inline as written: u8, *u8, **u8, [4]u8,
   [2][3]u8, *[4]u8. List-bearing nodes print their count on the node line
   and their children below. Parens, whitespace and comments leave no
   trace; a parenthesized expression prints as its inner expression.

   --target uefi|linux (T13/T15): after a clean sema run, run the codegen
   stage on the target descriptor (codegen_init/codegen_run) and serialize
   the image with pe_write (uefi, PE32+) or elf_write (linux, ELF64 SysV),
   per the entry-stub contract fn main() -> i32 (docs/backend.md §6/§7).
   Both writers serialize in memory only; the output file is written here
   (codegen.h). Only these two targets exist (backend.md §6, §7); any
   other --target name is an error, and compilation has no default target
   (architecture.md §4). One input file until source.c lands
   (architecture.md §2). The diagnostic format is architecture.md §3,
   printed here until diag.c lands: a failed run exits 1 and prints
   nothing on stdout; each stage prints its one sticky first error, and
   codegen/writer failures carry no source position (codegen.h), so their
   location is omitted. Success prints nothing; the image is written only
   after every stage succeeded (§1). AST dump mode is unchanged. Reading
   the input is source.c's job in the full pipeline (architecture.md §2);
   until that file exists the read and the output write happen here. */

#ifndef POMEHA_MAIN_PRIV_H
#define POMEHA_MAIN_PRIV_H

#include <stdio.h>

#include <stdlib.h>

#include <string.h>

#include "parser.h"

#include "sema.h"

#include "codegen.h"

/* Largest type text: parser.h caps nesting at PARSER_MAX_NEST per construct,
   so a type is at most 128 array levels of 22 characters plus 128 stars per
   level; the buffer holds that, and every append is bounded anyway. */
#define TYPE_BUF 32768u

/* Target image writer: pe_write for uefi, elf_write for linux; identical
   signatures (codegen.h), both serialize in memory only, so the whole
   build path below is shared and only the descriptor and writer differ. */
typedef int (*ImageWriter)(Codegen *cg, u8 **image, u64 *size,
                           const char **err_msg);

u8 *read_file(const char *path, u32 *len_out, int *toolarge_out);

const char *name_of(Slice s, const u8 *src);

void indent(int depth);

void type_cat(char *buf, const char *s);

void print_type(const Type *t, char *buf);

void dump_expr(const Expr *e, const u8 *src, int depth);

void dump_stmt(const Stmt *s, const u8 *src, int depth);

void dump_block(const Block *b, const u8 *src, int depth);

void dump_decl(const Decl *d, const u8 *src, int depth);

void dump_program(const Program *p, const u8 *src);

int cmd_dump_ast(const char *path);

int cmd_build(const char *path, const char *outpath, const Target *tgt,
                     ImageWriter writer);

static const char *const PRIM_NAME[9] = {
    "bool", "i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64",
};

static const char *const UNARY_NAME[5] = { "-", "~", "!", "*", "&" };

static const char *const BINARY_NAME[16] = {
    "+", "-", "*", "/", "%", "<<", ">>",
    "<", "<=", ">", ">=", "==", "!=",
    "&", "|", "^",
};

#endif
