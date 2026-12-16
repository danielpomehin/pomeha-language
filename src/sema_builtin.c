/* sema_builtin.c — pomeha stage 3, A4 builtin-signature validation (docs/syntax.md §6.4).

   The prototype stands in sema_internal.h (T74); the call site is T81,
   which invokes this check for every function declaration with
   is_builtin == 1. One rule, one message (R1): the declaration must be
   exactly `fn builtin syscall(n: u64, a1: u64, a2: u64, a3: u64,
   a4: u64, a5: u64, a6: u64) -> u64` — the name, the parameter count,
   every parameter type and the result type are compared against that one
   shape, and any deviation records the same single diagnostic at the
   declaration's span; which part deviated is not distinguished. The
   message goes through fail_static (sema_internal.h): sticky first
   error, and the driver's funnel adds the `<file>:<line>:<col>: error: `
   prefix.

   A body cannot occur here (the parser rejects it, T76), so nothing
   beyond the node's structural shape is checked. Type identity uses the
   stage's existing primitive comparison: the u64 singleton T_U64 through
   type_eq, the shared helpers other sema files compare primitive types
   with. Nothing is stored and no state is kept — the builtin is
   stateless, codegen re-reads the flag; a duplicate `syscall` name
   already fails through the existing duplicate-top-level-name error and
   stays untouched here. No new globals, no changes to other files. */

#include "sema_internal.h"

/* The one pinned message, byte-exact (docs/syntax.md §6.4). */
#define BUILTIN_MSG "builtin declaration must have the exact signature fn builtin syscall(n: u64, a1: u64, a2: u64, a3: u64, a4: u64, a5: u64, a6: u64) -> u64"

/* Validate one `fn builtin` declaration against the exact A4 signature
   (sema_internal.h). Called only for declarations with is_builtin == 1. */
void sema_check_builtin(Sema *sm, const Decl *d)
{
    u32 i;
    int ok;

    ok = name_is(sm->src, decl_name(d), "syscall") && d->u.fn.nparams == 7;
    for (i = 0; ok && i < d->u.fn.nparams; i++)
        ok = type_eq(sm, d->u.fn.params[i].ty, &T_U64);
    if (ok)
        ok = type_eq(sm, d->u.fn.ret, &T_U64);
    if (!ok)
        fail_static(sm, d->span, BUILTIN_MSG);
}
