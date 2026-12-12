/* test_parser_union: main. */

#include "suite.h"

int main(void)
{
    test_union_tokens();
    test_union_decls();
    test_union_members();
    test_union_type_refs();
    test_union_literals();
    test_union_field_read();
    test_union_field_write();
    test_union_errors();
    test_sticky();
    return g_fail ? 1 : 0;
}
