/* test_codegen_sizeof: main. */

#include "suite.h"

int main(void)
{
    test_size_of();
    return g_fail ? 1 : 0;
}
