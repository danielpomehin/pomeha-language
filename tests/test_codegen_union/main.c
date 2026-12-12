/* test_codegen_union: main. */

#include "suite.h"

int main(void)
{
    test_union();
    test_union_mix();
    test_union_facts();
    return g_fail ? 1 : 0;
}
