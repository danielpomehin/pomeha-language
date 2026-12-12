/* test_parser_errors: main. */

#include "suite.h"

int main(void)
{
    test_spans();
    test_errors();
    test_sticky();
    test_limits();
    test_arena();
    test_example();
    return g_fail ? 1 : 0;
}
