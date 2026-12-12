/* test_elf: main. */

#include "suite.h"

int main(void)
{
    test_min();
    test_globals();
    test_abs64();
    test_errors();
    return g_fail ? 1 : 0;
}
