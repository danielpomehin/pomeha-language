/* test_parser_expr: main. */

#include "suite.h"

int main(void)
{
    test_expressions_primary();
    test_size_of();
    test_unary_cast();
    test_precedence();
    test_const_init();
    return g_fail ? 1 : 0;
}
