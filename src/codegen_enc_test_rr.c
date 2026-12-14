/* codegen_enc: test_rr. */

#include "codegen_enc_priv.h"

/* test r/m, r (64-bit only: canonical values keep upper bits significant) */
void test_rr(Codegen *g, int a, int b)
{
    rex(g, SEC_TEXT, 1, b, 0, a);
    e8(g, SEC_TEXT, 0x85);
    e8(g, SEC_TEXT, (u8)(0xC0 | ((b & 7) << 3) | (a & 7)));
}
