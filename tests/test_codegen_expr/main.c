/* test_codegen_expr: main. */

#include "suite.h"

int main(void)
{
    test_min();
    test_rich();
    test_fold();
    test_narrow();
    return g_fail ? 1 : 0;
}
