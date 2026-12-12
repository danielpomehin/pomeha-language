/* test_codegen_comp: main. */

#include "suite.h"

int main(void)
{
    test_struct();
    test_nest();
    test_arr();
    return g_fail ? 1 : 0;
}
