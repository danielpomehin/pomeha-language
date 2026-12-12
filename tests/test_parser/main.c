/* test_parser: main. */

#include "suite.h"

int main(void)
{
    test_decls();
    test_types();
    test_structs();
    test_statements();
    test_lvalues();
    return g_fail ? 1 : 0;
}
