/* main: cmd_build. */

#include "main_priv.h"

/* T13/T15: --target build — parse, sema, codegen on the given target
   descriptor, then the target writer (pe_write for uefi, elf_write for
   linux); the image file write is this file's IO (codegen.h: the writers
   do no file IO). Same single-error exit-1 path as the dump command.
   T79: a uefi build rejects builtin declarations after a clean sema
   run, before stage 4 (docs/syntax.md §6.4). */
int cmd_build(const char *path, const char *outpath, const Target *tgt,
                     ImageWriter writer)
{
    u8 *src;
    u32 len;
    int toolarge;
    Parser ps;
    Sema sm;
    Codegen cg;
    const Program *prog;
    const Decl *d;
    u32 i;
    u8 *image;
    u64 size;
    const char *err_msg;
    FILE *f;

    src = read_file(path, &len, &toolarge);
    if (!src) {
        if (toolarge)
            fprintf(stderr, "error: %s: file larger than 2^32-1 bytes\n", path);
        else
            fprintf(stderr, "error: cannot read %s\n", path);
        return 1;
    }
    parser_init(&ps, 0, src, len);
    prog = parser_run(&ps);
    if (!prog) {
        fprintf(stderr, "%s:%u:%u: error: %s\n", path, ps.err_line,
                ps.err_col, ps.err_msg);
        free(src);
        return 1;
    }
    sema_init(&sm, src);
    if (sema_run(&sm, prog)) {
        fprintf(stderr, "%s:%u:%u: error: %s\n", path, sm.err_line,
                sm.err_col, sm.err_msg);
        free(src);
        return 1;
    }
    /* T79: the --target dispatch is the driver's job (architecture.md §2;
       stage 4 never branches on the target), so the uefi rejection of the
       Linux-only 'fn builtin' form runs here. The declaration alone
       triggers it, called or not; the first one in declaration order is
       reported, with nothing on stdout and no image written. */
    if (strcmp(tgt->name, "uefi") == 0) {
        for (i = 0; i < prog->ndecls; i++) {
            d = &prog->decls[i];
            if (d->kind == DE_FN && d->is_builtin == 1) {
                fprintf(stderr, "%s:%u:%u: error: %s\n", path,
                        d->span.line, d->span.col,
                        "builtin syscall is only available on the linux target");
                free(src);
                return 1;
            }
        }
    }
    codegen_init(&cg, prog, tgt, src);
    /* stage 4 consumes the sema layout-fact rows (backend.md §2) */
    codegen_set_sema(sm.stbl, sm.nstbl);
    if (codegen_run(&cg)) {
        fprintf(stderr, "error: %s\n", cg.err_msg);
        free(src);
        return 1;
    }
    if (writer(&cg, &image, &size, &err_msg)) {
        fprintf(stderr, "error: %s\n", err_msg);
        free(src);
        return 1;
    }
    f = fopen(outpath, "wb");
    if (!f) {
        fprintf(stderr, "error: cannot write %s\n", outpath);
        free(src);
        return 1;
    }
    if (fwrite(image, 1, (size_t)size, f) != (size_t)size) {
        fclose(f);
        fprintf(stderr, "error: cannot write %s\n", outpath);
        free(src);
        return 1;
    }
    if (fclose(f) != 0) {
        fprintf(stderr, "error: cannot write %s\n", outpath);
        free(src);
        return 1;
    }
    free(src);
    return 0;
}
