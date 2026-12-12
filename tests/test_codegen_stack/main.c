/* test_codegen_stack: main. */

#include "suite.h"

int main(void)
{
    check_descriptors();
    /* 7-argument call: uefi passes 3 stack arguments, linux 1 */
    run_program("p1", p1_src, &c_p1_uefi, &c_p1_linux);
    /* 5-argument call: uefi passes 1 stack argument, linux none */
    run_program("p2", p2_src, &c_p2_uefi, &c_p2_linux);
    if (g_fail == 0) {
        printf("test_codegen_stack: all byte patterns match\n");
        return 0;
    }
    printf("test_codegen_stack: %d checks failed\n", g_fail);
    return 1;
}
