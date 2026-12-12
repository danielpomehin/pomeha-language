/* test_codegen_align: main. */

#include "suite.h"

int main(void)
{
    test_align_locals();
    test_align_deep();
    test_align_globals();
    return g_fail ? 1 : 0;
}
