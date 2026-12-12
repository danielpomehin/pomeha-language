/* test_lexer: main. */

#include "suite.h"

int main(void)
{
    test_keywords();
    test_struct_and_dot();
    test_union();
    test_type_names();
    test_identifiers();
    test_reserved_prefix_identifiers();
    test_integer_literals();
    test_lowercase_prefixes();
    test_munch_splits_after_literals();
    test_single_char_symbols();
    test_two_char_symbols();
    test_symbol_maximal_munch();
    test_whitespace_and_comments();
    test_spans();
    test_errors();
    test_smoke_all_kinds();
    return g_fail ? 1 : 0;
}
