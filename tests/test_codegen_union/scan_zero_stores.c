/* test_codegen_union: scan_zero_stores. */

#include "suite.h"

/* immediate-to-memory zero stores: mov r/m, imm with all-zero immediates,
   counted by width class z[0..3] = 8/4/2/1-byte stores (48 C7 / C7 /
   66 C7 / C6, reg field 0, memory operand). The union zeroing pass
   (codegen.h union block) is the only source of such stores in the
   union test programs: member values travel through registers, globals
   fold into section images, pure literals load via registers. */
void scan_zero_stores(const u8 *t, u32 used, u32 z[4])
{
    u32 i = 0;
    z[0] = z[1] = z[2] = z[3] = 0;
    while (i < used) {
        u32 moff = 0, wcls = 4;
        if (t[i] == 0x48 && i + 2 < used && t[i + 1] == 0xC7) { moff = 2; wcls = 0; }
        else if (t[i] == 0xC7) { moff = 1; wcls = 1; }
        else if (t[i] == 0x66 && i + 2 < used && t[i + 1] == 0xC7) { moff = 2; wcls = 2; }
        else if (t[i] == 0xC6) { moff = 1; wcls = 3; }
        if (wcls == 4) { i++; continue; }
        {
            u32 m = t[i + moff], mod = (m >> 6) & 3, immlen, pos;
            if (((m >> 3) & 7) != 0 || mod == 3 ||
                (mod == 0 && (m & 7) == 5)) { i++; continue; }  /* /0, memory, not RIP-rel */
            immlen = (wcls <= 1) ? 4 : (wcls == 2 ? 2 : 1);
            pos = i + moff + 1;
            if ((m & 7) == 4) pos++;            /* SIB byte follows */
            if (mod == 1) pos += 1;             /* disp8 */
            else if (mod == 2) pos += 4;        /* disp32 */
            if (pos + immlen > used) break;
            {
                u32 k, zero = 1;
                for (k = 0; k < immlen; k++)
                    if (t[pos + k] != 0) { zero = 0; break; }
                if (zero) z[wcls]++;
            }
            i = pos + immlen;                   /* skip the whole store */
        }
    }
}
