/* main: main. */

#include "main_priv.h"

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "--dump-ast") == 0)
        return cmd_dump_ast(argv[2]);
    if (argc == 6 && strcmp(argv[1], "--target") == 0 &&
        strcmp(argv[4], "-o") == 0) {
        if (strcmp(argv[2], "uefi") == 0)
            return cmd_build(argv[3], argv[5], &target_uefi, pe_write);
        if (strcmp(argv[2], "linux") == 0)
            return cmd_build(argv[3], argv[5], &target_linux, elf_write);
        fprintf(stderr, "error: unknown target '%s'\n", argv[2]);
        return 1;
    }
    fprintf(stderr, "usage: pomeha --dump-ast FILE.pomeha\n");
    fprintf(stderr, "       pomeha --target uefi FILE.pomeha -o IMAGE.efi\n");
    fprintf(stderr, "       pomeha --target linux FILE.pomeha -o EXE\n");
    return 1;
}
