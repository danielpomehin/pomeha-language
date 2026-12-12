/* test_codegen: main. */

#include "suite.h"

int main(void)
{
    test_min();
    test_rich();
    test_fold();
    test_narrow();
    test_struct();
    test_nest();
    test_arr();
    test_union();
    test_union_mix();
    test_union_facts();
    test_size_of();
    return g_fail ? 1 : 0;
}
