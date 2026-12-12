/* test_sema: main. */

#include "suite.h"

int main(void)
{
    test_entry();
    test_duplicates();
    test_undeclared();
    test_assign();
    test_calls();
    test_operators();
    test_casts();
    test_arrays();
    test_const();
    test_termination();
    test_sticky();
    return g_fail ? 1 : 0;
}
