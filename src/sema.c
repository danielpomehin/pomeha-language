/* sema.c — pomeha stage 3: semantic checks over the T9 AST. The rule set
   is docs/syntax.md v0.2 §2–§11 plus the struct rules of §4.6 (addition A1,
   task T21: layout facts, storage-only composites, full explicit
   initializers, field access) and the union rules of §4.7 (addition A2,
   task T33: the exact union rule set pinned in sema.h) and the size_of
   rules of §8.8 (addition A3, task T39: the exact size_of rule set pinned
   in sema.h); the AST layouts
   and the memory model are docs/ast.md. Checks only, never rewrites:
   everything the walk computes
   lives in Sema's own structures, never as AST fields.

   Reporting: the same sticky first-error model as the lexer and parser
   (parser.h): once err is 1, later sema_run calls return 1 without side
   effects and the recorded position and message stay unchanged. Errors
   carry the span of the node the failing check rejected; type errors
   report the span of the construct containing the type (docs/ast.md §4).

   No C library: compiler sources call none (architecture.md §2), so all
   formatting into err_buf is manual. */

#include <stddef.h>   /* NULL: freestanding header, no library functions */

#include "sema.h"

/* ---------------- error recording ---------------- */

/* Record the first error; later errors are ignored (fail-fast, one
   diagnostic per run, architecture.md §3). */
static void fail(Sema *sm, Span sp)
{
    if (sm->err)
        return;
    sm->err = 1;
    sm->err_file = sp.file;
    sm->err_line = sp.line;
    sm->err_col = sp.col;
}

static void fail_static(Sema *sm, Span sp, const char *msg)
{
    fail(sm, sp);
    if (sm->err_msg == NULL)
        sm->err_msg = msg;
}

/* Append helpers for err_buf (96 bytes, always truncated at the cap and
   never left unterminated). */
typedef struct { char *b; u32 cap; u32 n; } Buf;

static void buf_init(Sema *sm, Buf *bf)
{
    bf->b = sm->err_buf;
    bf->cap = sizeof sm->err_buf;
    bf->n = 0;
    sm->err_buf[0] = '\0';
}

static void buf_str(Buf *bf, const char *s)
{
    while (*s && bf->n + 1 < bf->cap)
        bf->b[bf->n++] = *s++;
    bf->b[bf->n] = '\0';
}

static void buf_chr(Buf *bf, char c)
{
    if (bf->n + 1 < bf->cap) {
        bf->b[bf->n++] = c;
        bf->b[bf->n] = '\0';
    }
}

static void buf_u64(Buf *bf, u64 v)
{
    char tmp[24];
    u32 i = 0;
    if (v == 0) {
        buf_chr(bf, '0');
        return;
    }
    while (v > 0) {
        tmp[i++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (i > 0)
        buf_chr(bf, tmp[--i]);
}

/* Identifier bytes, capped: names have no length limit (syntax.md §3.2),
   so a long name is truncated in the message. */
static void buf_name(Buf *bf, const u8 *src, Slice name)
{
    u32 i;
    for (i = 0; i < name.len && i < 24; i++)
        buf_chr(bf, (char)src[name.off + i]);
    if (name.len > 24)
        buf_str(bf, "...");
}

static const char *prim_name(u8 prim)
{
    static const char *names[9] = { "bool", "i8", "i16", "i32", "i64",
                                    "u8", "u16", "u32", "u64" };
    return names[prim];
}

static void buf_type(Buf *bf, const Type *t, const u8 *src)
{
    if (t == NULL) {
        buf_str(bf, "void");
        return;
    }
    switch (t->kind) {
    case TY_PRIM:
        buf_str(bf, prim_name(t->prim));
        break;
    case TY_PTR:
        buf_chr(bf, '*');
        buf_type(bf, t->u.inner, src);
        break;
    case TY_ARRAY:
        buf_chr(bf, '[');
        buf_u64(bf, t->u.arr.len);
        buf_chr(bf, ']');
        buf_type(bf, t->u.arr.elem, src);
        break;
    case TY_NAMED:
        buf_name(bf, src, t->u.name);
        break;
    default:
        buf_str(bf, "?");
        break;
    }
}

/* "...'name'..." messages: pre + 'name' + post. */
static void fail_named(Sema *sm, Span sp, const char *pre, Slice name,
                       const char *post)
{
    Buf bf;
    buf_init(sm, &bf);
    buf_str(&bf, pre);
    buf_name(&bf, sm->src, name);
    buf_str(&bf, post);
    fail(sm, sp);
    if (sm->err_msg == NULL)
        sm->err_msg = sm->err_buf;
}

/* "expected X, found Y" with both sides as types. */
static void fail_expected(Sema *sm, Span sp, const Type *want,
                          const Type *found)
{
    Buf bf;
    buf_init(sm, &bf);
    buf_str(&bf, "expected ");
    buf_type(&bf, want, sm->src);
    buf_str(&bf, ", found ");
    buf_type(&bf, found, sm->src);
    fail(sm, sp);
    if (sm->err_msg == NULL)
        sm->err_msg = sm->err_buf;
}

/* "expected X, found Y" with the found side as raw text (an untyped
   integer constant reads "integer literal" at a bare literal node and
   "integer constant" when folded from a larger expression). */
static void fail_expected_str(Sema *sm, Span sp, const Type *want,
                              const char *found)
{
    Buf bf;
    buf_init(sm, &bf);
    buf_str(&bf, "expected ");
    buf_type(&bf, want, sm->src);
    buf_str(&bf, ", found ");
    buf_str(&bf, found);
    fail(sm, sp);
    if (sm->err_msg == NULL)
        sm->err_msg = sm->err_buf;
}

/* "operator 'op' tail" / "unary 'op' tail". */
static void fail_op(Sema *sm, Span sp, const char *kind, const char *op,
                    const char *tail)
{
    Buf bf;
    buf_init(sm, &bf);
    buf_str(&bf, kind);
    buf_chr(&bf, ' ');
    buf_chr(&bf, '\'');
    buf_str(&bf, op);
    buf_chr(&bf, '\'');
    buf_str(&bf, tail);
    fail(sm, sp);
    if (sm->err_msg == NULL)
        sm->err_msg = sm->err_buf;
}

/* "...N...M..." with two numbers. */
static void fail_2u(Sema *sm, Span sp, const char *pre, u64 a,
                    const char *mid, u64 b)
{
    Buf bf;
    buf_init(sm, &bf);
    buf_str(&bf, pre);
    buf_u64(&bf, a);
    buf_str(&bf, mid);
    buf_u64(&bf, b);
    fail(sm, sp);
    if (sm->err_msg == NULL)
        sm->err_msg = sm->err_buf;
}

static void fail_fit(Sema *sm, Span sp, const Type *t, int literal)
{
    Buf bf;
    buf_init(sm, &bf);
    buf_str(&bf, literal ? "literal does not fit " : "constant does not fit ");
    buf_type(&bf, t, sm->src);
    fail(sm, sp);
    if (sm->err_msg == NULL)
        sm->err_msg = sm->err_buf;
}

/* ---------------- type helpers ---------------- */

/* Sema's own singletons for types the AST has no node for (the default
   i64 of syntax.md §8.6 L4, bool results, the u64 index type). */
static const Type T_BOOL = { TY_PRIM, PR_BOOL, 0, 0, { 0 } };
static const Type T_I64  = { TY_PRIM, PR_I64,  0, 0, { 0 } };
static const Type T_U64  = { TY_PRIM, PR_U64,  0, 0, { 0 } };

/* Which construct a checked type belongs to (its span source). CTX_PTR
   marks the target of a pointer: a named type there must exist, but its
   layout is not computed — a self-reference through a pointer is not a
   value cycle (syntax.md §4.6). */
enum { CTX_LET, CTX_PARAM, CTX_RET, CTX_CAST, CTX_PTR };

static int check_type(Sema *sm, const Type *t, Span sp, int ctx);

static int is_int_prim(const Type *t)
{
    return t != NULL && t->kind == TY_PRIM && t->prim != PR_BOOL;
}

static int is_signed_prim(const Type *t)
{
    return t->prim == PR_I8 || t->prim == PR_I16 ||
           t->prim == PR_I32 || t->prim == PR_I64;
}

static u8 prim_width(const Type *t)   /* bytes */
{
    static const u8 w[9] = { 1, 1, 2, 4, 8, 1, 2, 4, 8 };
    return w[t->prim];
}

/* Forward declarations: type_eq compares named types, which resolves
   through the struct table of the name-resolution section. */
static int slice_eq(const u8 *src, Slice a, Slice b);
static SemaStruct *struct_lookup(Sema *sm, Slice name);

/* Is t a struct or union type? Returns its layout row, or NULL for every
   other type (syntax.md §4.6, §4.7); the row's is_union flag selects the
   layout rule. */
static const SemaStruct *as_struct(Sema *sm, const Type *t)
{
    if (t == NULL || t->kind != TY_NAMED)
        return NULL;
    return struct_lookup(sm, t->u.name);
}

/* Structural equality (syntax.md: "the same type", "the same pointee
   type"). Array lengths compare exactly; int_of types are rejected
   before any comparison, so both sides are well-formed here. Named
   (struct or union) types are identical exactly when they resolve to the
   same row — the flat namespace makes the name the identity. */
static int type_eq(Sema *sm, const Type *a, const Type *b)
{
    if (a == b)
        return 1;
    if (a == NULL || b == NULL || a->kind != b->kind)
        return 0;
    switch (a->kind) {
    case TY_PRIM:
        return a->prim == b->prim;
    case TY_PTR:
        return type_eq(sm, a->u.inner, b->u.inner);
    case TY_ARRAY:
        return a->u.arr.len == b->u.arr.len &&
               type_eq(sm, a->u.arr.elem, b->u.arr.elem);
    case TY_NAMED: {
        const SemaStruct *sa = struct_lookup(sm, a->u.name);
        const SemaStruct *sb = struct_lookup(sm, b->u.name);
        if (sa != NULL && sb != NULL)
            return sa == sb;
        return slice_eq(sm->src, a->u.name, b->u.name);
    }
    default:
        return 0;
    }
}

/* One sema type node: the & operator's result needs a fresh *T
   (docs/ast.md §4 allows the semantic stage to canonicalize types into
   its own structures). */
static const Type *mk_ptr(Sema *sm, const Type *inner, Span sp)
{
    Type *t = arena_alloc(&sm->arena, sizeof(Type));
    if (t == NULL) {
        fail_static(sm, sp, "program too large");
        return NULL;
    }
    t->kind = TY_PTR;
    t->prim = 0;
    t->int_of = 0;
    t->pad = 0;
    t->u.inner = (Type *)inner;
    return t;
}

/* ---------------- unbounded integers (constant evaluation) ----------------

   Global initializers and constant subexpressions are evaluated in
   unbounded integer arithmetic (syntax.md §6.3, §8.6 L3), so intermediate
   overflow must never reject a program: 300 / 2 fits u8, and
   18446744073709551615 * 18446744073709551615 / 18446744073709551615
   fits u64. Values are sign-magnitude, little-endian u32 limbs allocated
   from the Sema arena; the arena is the explicit v0.1 bound on how large
   a constant may get, and its exhaustion is a first-error diagnostic,
   not a silent limit (docs/ast.md §10.1).

   Two's-complement operators on unbounded values: unary ~ is -x-1 and
   the bitwise ops extend the sign infinitely, which is the only
   width-free reading of them; >> is floor(x / 2^n), the unbounded form
   of a right shift (for x >= 0 this is the logical shift the backend
   emits; a negative operand keeps only the floor semantics). */

typedef struct { u32 *limbs; u32 n; int32_t sign; } Big;   /* magnitude LE, trimmed */

static Big *big_new(Sema *sm, u32 limbs, Span sp)
{
    Big *b = arena_alloc(&sm->arena, sizeof(Big));
    if (b == NULL) {
        fail_static(sm, sp, "constant expression too large");
        return NULL;
    }
    if (limbs > 0) {
        u32 i;
        b->limbs = arena_alloc(&sm->arena, (u64)limbs * 4);
        if (b->limbs == NULL) {
            fail_static(sm, sp, "constant expression too large");
            return NULL;
        }
        /* the arena is reused across runs and never cleared: every limb a
           routine does not write must still read as 0 */
        for (i = 0; i < limbs; i++)
            b->limbs[i] = 0;
    } else {
        b->limbs = NULL;
    }
    b->n = 0;
    b->sign = 0;
    return b;
}

static u32 mag_trim(const u32 *l, u32 n)
{
    while (n > 0 && l[n - 1] == 0)
        n--;
    return n;
}

static u32 mag_bits(const u32 *l, u32 n)   /* n >= 1, top limb nonzero */
{
    u32 top = l[n - 1];
    u32 b = (n - 1) * 32;
    while (top > 0) {
        b++;
        top >>= 1;
    }
    return b;
}

/* r = a + b, r capacity >= max(na, nb) + 1; returns the trimmed count. */
static u32 mag_add(u32 *r, const u32 *a, u32 na, const u32 *b, u32 nb)
{
    u64 carry = 0;
    u32 n = na > nb ? na : nb;
    u32 i;
    for (i = 0; i < n; i++) {
        u64 s = carry;
        if (i < na)
            s += a[i];
        if (i < nb)
            s += b[i];
        r[i] = (u32)s;
        carry = s >> 32;
    }
    if (carry) {
        r[n] = (u32)carry;
        n++;
    }
    return n;
}

/* r = a - b with a >= b; returns the trimmed count. */
static u32 mag_sub(u32 *r, const u32 *a, u32 na, const u32 *b, u32 nb)
{
    u32 borrow = 0;
    u32 i;
    for (i = 0; i < na; i++) {
        u64 s = (u64)a[i] - borrow - (i < nb ? (u64)b[i] : 0);
        r[i] = (u32)s;
        borrow = (s >> 63) & 1;   /* high bit set when the limb borrowed */
    }
    return mag_trim(r, na);
}

static int mag_cmp(const u32 *a, u32 na, const u32 *b, u32 nb)
{
    if (na != nb)
        return na < nb ? -1 : 1;
    {
        u32 i = na;
        while (i > 0) {
            i--;
            if (a[i] != b[i])
                return a[i] < b[i] ? -1 : 1;
        }
    }
    return 0;
}

/* r = a * b, r capacity >= na + nb; returns the trimmed count. */
static u32 mag_mul(u32 *r, const u32 *a, u32 na, const u32 *b, u32 nb)
{
    u32 n = na + nb;
    u32 i, j;
    for (i = 0; i < n; i++)
        r[i] = 0;
    for (i = 0; i < na; i++) {
        u64 carry = 0;
        for (j = 0; j < nb; j++) {
            u64 s = (u64)a[i] * b[j] + r[i + j] + carry;
            r[i + j] = (u32)s;
            carry = s >> 32;
        }
        {
            u32 k = i + nb;
            while (carry > 0) {
                u64 s = (u64)r[k] + carry;
                r[k] = (u32)s;
                carry = s >> 32;
                k++;
            }
        }
    }
    return mag_trim(r, n);
}

/* Truncating division (toward zero, syntax.md §8.5): q and r limbs hold
   a / b and a % b; b != 0 (the caller reports division by zero). */
static void mag_divmod(const u32 *a, u32 na, const u32 *b, u32 nb,
                       u32 *q, u32 *nq, u32 *r, u32 *nr)
{
    u32 bits = mag_bits(a, na);
    u32 r_n = 0;
    u32 i;
    for (i = 0; i < na; i++)
        q[i] = 0;
    i = bits;
    while (i > 0) {
        u32 hi;
        i--;
        /* r = r * 2 + bit i of a */
        hi = (a[i >> 5] >> (i & 31)) & 1u;
        {
            u32 k;
            for (k = 0; k < r_n; k++) {
                u32 nx = (r[k] << 1) | hi;
                hi = r[k] >> 31;
                r[k] = nx;
            }
            if (hi) {
                r[r_n] = hi;
                r_n++;
            }
        }
        if (mag_cmp(r, r_n, b, nb) >= 0) {
            u32 borrow = 0, k;
            for (k = 0; k < r_n; k++) {
                u64 s = (u64)r[k] - borrow - (k < nb ? (u64)b[k] : 0);
                r[k] = (u32)s;
                borrow = (s >> 63) & 1;
            }
            r_n = mag_trim(r, r_n);
            q[i >> 5] |= 1u << (i & 31);
        }
    }
    *nq = mag_trim(q, na);
    *nr = r_n;
}

static Big *big_copy(Sema *sm, const Big *v, Span sp)
{
    Big *b = big_new(sm, v->n, sp);
    u32 i;
    if (b == NULL)
        return NULL;
    for (i = 0; i < v->n; i++)
        b->limbs[i] = v->limbs[i];
    b->n = v->n;
    b->sign = v->sign;
    return b;
}

static Big *big_u64(Sema *sm, u64 v, Span sp)
{
    Big *b = big_new(sm, 2, sp);
    if (b == NULL)
        return NULL;
    b->limbs[0] = (u32)v;
    b->limbs[1] = (u32)(v >> 32);
    b->n = mag_trim(b->limbs, 2);
    b->sign = b->n ? 1 : 0;
    return b;
}

static Big *big_neg(Sema *sm, const Big *v, Span sp)
{
    Big *b = big_copy(sm, v, sp);
    if (b == NULL)
        return NULL;
    b->sign = -b->sign;
    return b;
}

static int big_is_zero(const Big *v) { return v->sign == 0; }
static int big_is_neg(const Big *v)  { return v->sign < 0; }

static Big *big_add(Sema *sm, const Big *a, const Big *b, Span sp)
{
    Big *r;
    if (a->sign == 0)
        return big_copy(sm, b, sp);
    if (b->sign == 0)
        return big_copy(sm, a, sp);
    if (a->sign == b->sign) {
        r = big_new(sm, (a->n > b->n ? a->n : b->n) + 1, sp);
        if (r == NULL)
            return NULL;
        r->n = mag_add(r->limbs, a->limbs, a->n, b->limbs, b->n);
        r->sign = a->sign;
        return r;
    }
    /* opposite signs: subtract the smaller magnitude from the larger */
    {
        int c = mag_cmp(a->limbs, a->n, b->limbs, b->n);
        if (c == 0) {
            r = big_new(sm, 0, sp);
            if (r == NULL)
                return NULL;
            return r;   /* zero */
        }
        r = big_new(sm, a->n > b->n ? a->n : b->n, sp);
        if (r == NULL)
            return NULL;
        if (c > 0) {
            r->n = mag_sub(r->limbs, a->limbs, a->n, b->limbs, b->n);
            r->sign = a->sign;
        } else {
            r->n = mag_sub(r->limbs, b->limbs, b->n, a->limbs, a->n);
            r->sign = b->sign;
        }
        return r;
    }
}

static Big *big_sub(Sema *sm, const Big *a, const Big *b, Span sp)
{
    Big *nb = big_neg(sm, b, sp);
    Big *r;
    if (nb == NULL)
        return NULL;
    r = big_add(sm, a, nb, sp);
    return r;
}

static Big *big_mul(Sema *sm, const Big *a, const Big *b, Span sp)
{
    Big *r;
    if (a->sign == 0 || b->sign == 0) {
        r = big_new(sm, 0, sp);
        if (r == NULL)
            return NULL;
        return r;
    }
    r = big_new(sm, a->n + b->n, sp);
    if (r == NULL)
        return NULL;
    r->n = mag_mul(r->limbs, a->limbs, a->n, b->limbs, b->n);
    if (r->n == 0)
        r->sign = 0;
    else
        r->sign = a->sign * b->sign;
    return r;
}

static Big *big_divmod(Sema *sm, const Big *a, const Big *b, int want_rem,
                       Span sp)
{
    Big *q, *r;
    u32 nq, nr;
    if (a->sign == 0) {
        q = big_new(sm, 0, sp);
        if (q == NULL)
            return NULL;
        return q;   /* 0 / b = 0, 0 % b = 0 */
    }
    q = big_new(sm, a->n, sp);
    r = big_new(sm, b->n + 1, sp);   /* one spare limb while shifting up */
    if (q == NULL || r == NULL)
        return NULL;
    mag_divmod(a->limbs, a->n, b->limbs, b->n, q->limbs, &nq, r->limbs, &nr);
    q->n = nq;
    r->n = nr;
    if (want_rem) {
        /* % takes the sign of the dividend (syntax.md §8.5) */
        r->sign = nr ? a->sign : 0;
        return r;
    }
    q->sign = nq ? a->sign * b->sign : 0;
    return q;
}

static Big *big_shl(Sema *sm, const Big *a, u64 cnt, Span sp)
{
    Big *r;
    u32 lshift = (u32)(cnt & 31);
    u64 words = cnt >> 5;
    u64 newn64;
    u32 i;
    if (a->sign == 0 || cnt == 0)
        return big_copy(sm, a, sp);
    newn64 = (u64)a->n + words + 1;
    if (newn64 > 0x7fffffffuLL) {
        fail_static(sm, sp, "constant expression too large");
        return NULL;
    }
    r = big_new(sm, (u32)newn64, sp);
    if (r == NULL)
        return NULL;
    for (i = 0; i < (u32)words; i++)
        r->limbs[i] = 0;
    {
        u32 carry = 0;
        for (i = 0; i < a->n; i++) {
            u32 lo = a->limbs[i] << lshift;
            u32 hi = lshift ? (a->limbs[i] >> (32 - lshift)) : 0;
            r->limbs[i + words] = lo | carry;
            carry = hi;
        }
        r->limbs[a->n + (u32)words] = carry;
    }
    r->n = mag_trim(r->limbs, (u32)newn64);
    r->sign = r->n ? a->sign : 0;
    return r;
}

static Big *big_shr(Sema *sm, const Big *a, u64 cnt, Span sp)
{
    /* >> is floor(x / 2^cnt): for a >= 0 the plain shift; for a < 0 the
       value is -ceil(m / 2^cnt), i.e. -(q + 1) when bits drop. */
    Big *r;
    u32 rshift = (u32)(cnt & 31);
    u64 words = cnt >> 5;
    int dropped = 0;
    u32 qn, i, lo;
    if (a->sign == 0)
        return big_copy(sm, a, sp);
    if (words >= (u64)a->n) {
        dropped = 1;            /* the whole magnitude is below 2^cnt */
        qn = 0;
    } else {
        for (i = 0; i < (u32)words; i++)
            if (a->limbs[i] != 0) {
                dropped = 1;
                break;
            }
        if (!dropped && rshift != 0 &&
            (a->limbs[words] & ((1u << rshift) - 1)) != 0)
            dropped = 1;
        qn = a->n - (u32)words;
    }
    r = big_new(sm, qn ? qn : 1, sp);
    if (r == NULL)
        return NULL;
    if (qn == 0) {
        r->n = 0;
        r->sign = 0;
    } else {
        lo = 0;
        for (i = 0; i < qn; i++) {
            u32 src = a->limbs[i + (u32)words];
            u32 nx = (src >> rshift) | (rshift ? (lo << (32 - rshift)) : 0);
            lo = src;
            r->limbs[i] = nx;
        }
        r->n = mag_trim(r->limbs, qn);
        r->sign = r->n ? 1 : 0;
    }
    if (a->sign < 0) {
        if (dropped) {
            Big *one = big_u64(sm, 1, sp);
            if (one == NULL)
                return NULL;
            {
                Big *q1 = big_add(sm, r, one, sp);
                if (q1 == NULL)
                    return NULL;
                r = q1;
            }
        }
        if (r->sign != 0)
            r->sign = -1;
    }
    return r;
}

/* Two's-complement bitwise ops on unbounded values: both operands are
   sign-extended to a common width (their own bits plus one sign limb),
   the op applies limb-wise, and the result is read back with its top
   bit as the sign. */
static Big *big_bitop(Sema *sm, const Big *a, const Big *b, u8 op, Span sp)
{
    u32 w = (a->n > b->n ? a->n : b->n) + 1;
    u32 i;
    u32 *ta = arena_alloc(&sm->arena, (u64)w * 4);
    u32 *tb = arena_alloc(&sm->arena, (u64)w * 4);
    u32 *tr = arena_alloc(&sm->arena, (u64)w * 4);
    Big *r;
    int neg_result;
    if (ta == NULL || tb == NULL || tr == NULL) {
        fail_static(sm, sp, "constant expression too large");
        return NULL;
    }
    for (i = 0; i < w; i++) {
        u32 va = i < a->n ? a->limbs[i] : 0;
        u32 vb = i < b->n ? b->limbs[i] : 0;
        if (a->sign < 0)
            va = ~va;
        if (b->sign < 0)
            vb = ~vb;
        ta[i] = va;
        tb[i] = vb;
    }
    if (a->sign < 0) {          /* ~m + 1: two's complement of -m */
        for (i = 0; i < w && ++ta[i] == 0; i++)
            ;
    }
    if (b->sign < 0) {
        for (i = 0; i < w && ++tb[i] == 0; i++)
            ;
    }
    for (i = 0; i < w; i++) {
        switch (op) {
        case 0: tr[i] = ta[i] & tb[i]; break;
        case 1: tr[i] = ta[i] | tb[i]; break;
        default: tr[i] = ta[i] ^ tb[i]; break;
        }
    }
    neg_result = (tr[w - 1] >> 31) != 0;
    if (neg_result) {           /* read back: -(~tr + 1) */
        for (i = 0; i < w; i++)
            tr[i] = ~tr[i];
        for (i = 0; i < w && ++tr[i] == 0; i++)
            ;
    }
    r = big_new(sm, w, sp);
    if (r == NULL)
        return NULL;
    for (i = 0; i < w; i++)
        r->limbs[i] = tr[i];
    r->n = mag_trim(r->limbs, w);
    r->sign = r->n ? (neg_result ? -1 : 1) : 0;
    return r;
}

/* Does v fit the primitive type t (syntax.md §4.1 ranges)? */
static int big_fits_prim(Sema *sm, const Big *v, const Type *t, Span sp)
{
    Big *bound;
    int fits;
    if (v->sign == 0)
        return 1;
    if (!is_signed_prim(t)) {
        /* unsigned: 0 <= v <= 2^width - 1 */
        u64 maxv = prim_width(t) == 8 ? 0 : ((u64)1 << (8 * prim_width(t))) - 1;
        if (prim_width(t) == 8)
            return v->sign > 0 && v->n <= 2;   /* < 2^64 by construction */
        if (v->sign < 0)
            return 0;
        bound = big_u64(sm, maxv, sp);
        if (bound == NULL)
            return 0;
        fits = mag_cmp(v->limbs, v->n, bound->limbs, bound->n) <= 0;
        return fits;
    }
    /* signed: -2^(w-1) <= v <= 2^(w-1) - 1 */
    {
        u64 half = (u64)1 << (8 * prim_width(t) - 1);
        if (v->sign > 0) {
            bound = big_u64(sm, half - 1, sp);
            if (bound == NULL)
                return 0;
            return mag_cmp(v->limbs, v->n, bound->limbs, bound->n) <= 0;
        }
        bound = big_u64(sm, half, sp);
        if (bound == NULL)
            return 0;
        return mag_cmp(v->limbs, v->n, bound->limbs, bound->n) <= 0;
    }
}

/* An `as` cast on a constant: the value modulo 2^width, read in the
   target type (syntax.md §8.7); pointers have width 64. The result
   always fits the target, so the caller records the cast type instead
   of re-checking a fit. */
static Big *big_cast(Sema *sm, const Big *v, const Type *t, Span sp)
{
    u64 mask, r, mag;
    u32 w;
    Big *b;
    if (v->sign == 0)
        return big_copy(sm, v, sp);
    w = (t->kind == TY_PTR) ? 64 : (u32)(8 * prim_width(t));
    mask = (w == 64) ? ~(u64)0 : (((u64)1 << w) - 1);
    r = 0;
    if (v->n > 0)
        r = v->limbs[0];
    if (v->n > 1 && w > 32)
        r |= (u64)v->limbs[1] << 32;
    r &= mask;
    if (v->sign < 0)
        r = (mask - r + 1) & mask;   /* (-m) mod 2^w */
    if (t->kind == TY_PTR || !is_signed_prim(t))
        return big_u64(sm, r, sp);
    /* signed target: a set high bit reads as negative (syntax.md §8.7) */
    if (((r >> (w - 1)) & 1) == 0)
        return big_u64(sm, r, sp);
    mag = (w == 64) ? ((u64)0 - r) : ((((u64)1 << w) - r) & mask);
    if (w < 64) {
        b = big_u64(sm, mag, sp);
        if (b == NULL)
            return NULL;
        b->sign = -1;
        return b;
    }
    b = big_new(sm, 2, sp);
    if (b == NULL)
        return NULL;
    b->limbs[0] = (u32)mag;
    b->limbs[1] = (u32)(mag >> 32);
    b->n = mag_trim(b->limbs, 2);
    b->sign = b->n ? -1 : 0;
    return b;
}

/* ---------------- constant evaluation ----------------

   A constant is an expression of the §6.3 subset (the parser already
   rejects everything else in const position). The result carries its
   value plus two facts the fit rules need: whether it is a bool constant
   (bool literals are typed, integer literals are not) and, when the
   whole constant is one `as` cast, that cast's target type. */

typedef struct { Big *v; u8 is_bool; const Type *ty; } CVal;

static const char *binop_name(u8 op)
{
    switch (op) {
    case B_ADD: return "+";
    case B_SUB: return "-";
    case B_MUL: return "*";
    case B_DIV: return "/";
    case B_MOD: return "%";
    case B_SHL: return "<<";
    case B_SHR: return ">>";
    case B_LT:  return "<";
    case B_LE:  return "<=";
    case B_GT:  return ">";
    case B_GE:  return ">=";
    case B_EQ:  return "==";
    case B_NE:  return "!=";
    case B_AND: return "&";
    case B_XOR: return "^";
    default:    return "|";
    }
}

static int const_eval(Sema *sm, const Expr *e, CVal *out);

static int const_eval_raw(Sema *sm, const Expr *e, CVal *out)
{
    Span sp = e->span;
    out->ty = NULL;
    out->is_bool = 0;
    switch (e->kind) {
    case EX_INT_LIT:
        if (e->int_of) {
            /* the magnitude is only known modulo 2^64 and fits no type
               (docs/ast.md §3.2): rejected wherever it appears */
            fail_fit(sm, sp, &T_U64, 1);
            return 1;
        }
        out->v = big_u64(sm, e->u.int_val, sp);
        return out->v == NULL;
    case EX_BOOL_LIT:
        out->v = big_u64(sm, e->u.bool_val, sp);
        out->is_bool = 1;
        return out->v == NULL;
    case EX_UNARY: {
        CVal cv;
        if (e->op != U_NEG && e->op != U_BNOT) {
            fail_static(sm, sp, "not a constant expression");
            return 1;
        }
        if (const_eval(sm, e->u.un.operand, &cv))
            return 1;
        if (cv.is_bool) {
            fail_op(sm, sp, "unary", e->op == U_NEG ? "-" : "~",
                    e->op == U_NEG ? " requires a signed integer"
                                   : " requires an integer");
            return 1;
        }
        if (e->op == U_NEG) {
            out->v = big_neg(sm, cv.v, sp);
            return out->v == NULL;
        }
        /* ~x = -x - 1 in unbounded two's complement */
        {
            Big *nv = big_neg(sm, cv.v, sp);
            Big *one;
            if (nv == NULL)
                return 1;
            one = big_u64(sm, 1, sp);
            if (one == NULL)
                return 1;
            out->v = big_sub(sm, nv, one, sp);
            return out->v == NULL;
        }
    }
    case EX_BINARY: {
        CVal lv, rv;
        if (!((e->op <= B_SHR) || (e->op >= B_AND))) {
            fail_static(sm, sp, "not a constant expression");
            return 1;
        }
        if (const_eval(sm, e->u.bin.lhs, &lv) ||
            const_eval(sm, e->u.bin.rhs, &rv))
            return 1;
        if (lv.is_bool != rv.is_bool) {
            fail_op(sm, sp, "operator", binop_name(e->op),
                    " requires two operands of the same type");
            return 1;
        }
        if (lv.is_bool) {
            if (e->op < B_AND) {
                fail_op(sm, sp, "operator", binop_name(e->op),
                        " requires integer operands");
                return 1;
            }
            out->v = big_bitop(sm, lv.v, rv.v,
                               e->op == B_AND ? 0 : e->op == B_OR ? 1 : 2, sp);
            out->is_bool = 1;
            return out->v == NULL;
        }
        switch (e->op) {
        case B_ADD:
            out->v = big_add(sm, lv.v, rv.v, sp);
            return out->v == NULL;
        case B_SUB:
            out->v = big_sub(sm, lv.v, rv.v, sp);
            return out->v == NULL;
        case B_MUL:
            out->v = big_mul(sm, lv.v, rv.v, sp);
            return out->v == NULL;
        case B_DIV:
        case B_MOD:
            if (big_is_zero(rv.v)) {
                fail_static(sm, sp, e->op == B_DIV ? "division by zero"
                                               : "modulo by zero");
                return 1;
            }
            out->v = big_divmod(sm, lv.v, rv.v, e->op == B_MOD, sp);
            return out->v == NULL;
        case B_SHL:
        case B_SHR:
            if (big_is_neg(rv.v)) {
                fail_static(sm, sp, "negative shift count");
                return 1;
            }
            if (rv.v->n > 2) {
                /* a count above u64 shifts everything out of any width */
                if (e->op == B_SHR) {
                    if (big_is_neg(lv.v)) {
                        out->v = big_u64(sm, 1, sp);
                        if (out->v == NULL)
                            return 1;
                        out->v->sign = -1;
                    } else {
                        out->v = big_u64(sm, 0, sp);
                        if (out->v == NULL)
                            return 1;
                    }
                    return 0;
                }
                fail_static(sm, sp, "constant expression too large");
                return 1;
            }
            {
                u64 cnt = (u64)rv.v->limbs[0];
                if (rv.v->n > 1)
                    cnt |= (u64)rv.v->limbs[1] << 32;
                out->v = e->op == B_SHL ? big_shl(sm, lv.v, cnt, sp)
                                        : big_shr(sm, lv.v, cnt, sp);
                return out->v == NULL;
            }
        default:
            out->v = big_bitop(sm, lv.v, rv.v,
                               e->op == B_AND ? 0 : e->op == B_OR ? 1 : 2, sp);
            return out->v == NULL;
        }
    }
    case EX_CAST: {
        CVal cv;
        const Type *tt = e->u.cast.ty;
        if (const_eval(sm, e->u.cast.operand, &cv))
            return 1;
        if (cv.is_bool) {
            fail_static(sm, sp, "cannot cast a bool");
            return 1;
        }
        if (!(tt->kind == TY_PTR ||
              (tt->kind == TY_PRIM && tt->prim != PR_BOOL))) {
            fail_static(sm, sp, "cast target must be an integer or pointer");
            return 1;
        }
        if (!check_type(sm, tt, sp, CTX_CAST))
            return 1;
        out->v = big_cast(sm, cv.v, tt, sp);
        out->ty = tt;
        return out->v == NULL;
    }
    case EX_ARRAY_LIT:
        fail_static(sm, sp, "array literal is only allowed as an initializer");
        return 1;
    default:
        fail_static(sm, sp, "not a constant expression");
        return 1;
    }
}

/* Every intermediate value of a constant expression must stay inside the
   512-bit two's-complement range of stage 4's folder (codegen.c): the
   host-side arithmetic here is unbounded, so the limit is enforced per node
   and reported at the offending expression, never discovered later as a
   position-less stage-4 failure (docs/syntax.md section 8.6). */
static int const_eval(Sema *sm, const Expr *e, CVal *out)
{
    if (const_eval_raw(sm, e, out))
        return 1;
    if (!out->is_bool && out->v != NULL && out->v->n > 0 &&
        mag_bits(out->v->limbs, out->v->n) >= 512) {
        fail_static(sm, e->span, "constant expression exceeds 512 bits");
        return 1;
    }
    return 0;
}

/* Give a constant its type in a position expecting `want` (NULL when the
   position has no expected type). A cast-typed constant already has its
   type and must match exactly (typed values never convert); a bool
   constant is bool; an untyped integer constant must fit `want`, or i64
   when nothing is expected (syntax.md §8.6 L1, L3, L4). */
static const Type *apply_const(Sema *sm, const Expr *e, CVal cv,
                               const Type *want)
{
    Span sp = e->span;
    int literal = e->kind == EX_INT_LIT;
    if (cv.is_bool) {
        if (want != NULL && !type_eq(sm, want, &T_BOOL)) {
            fail_expected(sm, sp, want, &T_BOOL);
            return NULL;
        }
        return want != NULL ? want : &T_BOOL;
    }
    if (cv.ty != NULL) {
        if (want != NULL && !type_eq(sm, cv.ty, want)) {
            fail_expected(sm, sp, want, cv.ty);
            return NULL;
        }
        return want != NULL ? want : cv.ty;
    }
    if (want != NULL && is_int_prim(want)) {
        if (!big_fits_prim(sm, cv.v, want, sp)) {
            if (sm->err)
                return NULL;
            fail_fit(sm, sp, want, literal);
            return NULL;
        }
        return want;
    }
    if (want != NULL) {
        fail_expected_str(sm, sp, want,
                          literal ? "integer literal" : "integer constant");
        return NULL;
    }
    if (!big_fits_prim(sm, cv.v, &T_I64, sp)) {
        if (sm->err)
            return NULL;
        fail_fit(sm, sp, &T_I64, literal);
        return NULL;
    }
    return &T_I64;
}

/* Is e a constant of the §6.3 subset? Parentheses left no node, so the
   tree shape is the whole story. */
static int all_const(const Expr *e)
{
    switch (e->kind) {
    case EX_INT_LIT:
    case EX_BOOL_LIT:
        return 1;
    case EX_UNARY:
        return (e->op == U_NEG || e->op == U_BNOT) &&
               all_const(e->u.un.operand);
    case EX_BINARY:
        return ((e->op <= B_SHR) || (e->op >= B_AND)) &&
               all_const(e->u.bin.lhs) && all_const(e->u.bin.rhs);
    case EX_CAST:
        return all_const(e->u.cast.operand);
    default:
        return 0;
    }
}

/* ---------------- name resolution ---------------- */

static int slice_eq(const u8 *src, Slice a, Slice b)
{
    u32 i;
    if (a.len != b.len)
        return 0;
    for (i = 0; i < a.len; i++)
        if (src[a.off + i] != src[b.off + i])
            return 0;
    return 1;
}

static int name_is(const u8 *src, Slice a, const char *word)
{
    u32 i;
    for (i = 0; i < a.len; i++) {
        if (word[i] == '\0' || src[a.off + i] != (u8)word[i])
            return 0;
    }
    return word[i] == '\0';
}

/* The visible bindings of the current function: entries up to nloc, and
   nloc shrinks back when a block ends (scope runs to the end of the
   enclosing block, syntax.md §5). */
static SemaLoc *loc_lookup(Sema *sm, Slice name)
{
    u32 i = sm->nloc;
    while (i > sm->loc_base) {
        i--;
        if (slice_eq(sm->src, sm->loc[i].name, name))
            return &sm->loc[i];
    }
    return NULL;
}

/* Every binding declared in the current function so far, closed scopes
   included: all local names are unique per function (syntax.md §5). */
static int loc_exists(Sema *sm, Slice name)
{
    u32 i = sm->nloc_all;
    while (i > sm->loc_base) {
        i--;
        if (slice_eq(sm->src, sm->loc[i].name, name))
            return 1;
    }
    return 0;
}

static SemaTop *top_lookup(Sema *sm, Slice name)
{
    u32 i = sm->ntop;
    while (i > 0) {
        i--;
        if (slice_eq(sm->src, sm->top[i].name, name))
            return &sm->top[i];
    }
    return NULL;
}

static Slice decl_name(const Decl *d)
{
    if (d->kind == DE_FN)
        return d->u.fn.name;
    if (d->kind == DE_STRUCT)
        return d->u.strct.name;
    return d->u.let.name;
}

/* Append one local binding; the visible table grows in the arena, and
   nloc_all keeps the function-wide high-water for uniqueness checks. */
static int loc_declare(Sema *sm, Slice name, const Type *ty, u8 mut, Span sp)
{
    if (sm->nloc == sm->loc_cap) {
        u32 ncap = sm->loc_cap ? sm->loc_cap * 2 : 256;
        SemaLoc *nl = arena_alloc(&sm->arena, (u64)ncap * sizeof(SemaLoc));
        u32 i;
        if (nl == NULL) {
            fail_static(sm, sp, "program too large");
            return 0;
        }
        for (i = sm->loc_base; i < sm->nloc; i++)
            nl[i] = sm->loc[i];
        sm->loc = nl;
        sm->loc_cap = ncap;
    }
    sm->loc[sm->nloc].name = name;
    sm->loc[sm->nloc].ty = ty;
    sm->loc[sm->nloc].mut = mut;
    sm->nloc++;
    if (sm->nloc > sm->nloc_all)
        sm->nloc_all = sm->nloc;
    return 1;
}

/* ---------------- struct resolution and layout (syntax.md §4.6) ---------------- */

/* The layout row of a name, or NULL when the name is no struct or union
   type. Rows are created on first use out of pass 1's top-level table;
   their number is bounded by the stbl capacity allocated in sema_run.
   The row's is_union flag selects the layout rule (§4.6 struct, §4.7
   union); members/nmembers stay NULL/0 until the row is computed. */
static SemaStruct *struct_lookup(Sema *sm, Slice name)
{
    u32 i;
    for (i = 0; i < sm->nstbl; i++)
        if (slice_eq(sm->src, sm->stbl[i].name, name))
            return &sm->stbl[i];
    for (i = 0; i < sm->ntop; i++) {
        if (sm->top[i].decl->kind == DE_STRUCT &&
            slice_eq(sm->src, sm->top[i].name, name)) {
            SemaStruct *st = &sm->stbl[sm->nstbl++];
            st->name = sm->top[i].name;
            st->decl = sm->top[i].decl;
            st->size = 0;
            st->align = 1;
            st->state = 0;
            st->is_union = st->decl->is_union;
            st->nmembers = 0;
            st->members = NULL;
            return st;
        }
    }
    return NULL;
}

/* Size and alignment of a well-formed type (syntax.md §4.1–§4.6):
   primitives by width, pointers 8, arrays N*element with the element's
   alignment, named types by their computed facts. A 0 result means the
   size does not fit u32; the caller reports it. Named types must have
   completed layout (state 2); callers run check_type first. */
static void type_size_align(Sema *sm, const Type *t, u32 *size, u32 *align)
{
    switch (t->kind) {
    case TY_PRIM: {
        static const u8 w[9] = { 1, 1, 2, 4, 8, 1, 2, 4, 8 };
        *size = *align = w[t->prim];
        return;
    }
    case TY_PTR:
        *size = *align = 8;
        return;
    case TY_ARRAY: {
        u32 es, ea;
        type_size_align(sm, t->u.arr.elem, &es, &ea);
        if (es == 0 || t->u.arr.len > (u64)(0xFFFFFFFFull / es)) {
            *size = *align = 0;
            return;
        }
        *size = (u32)(t->u.arr.len * es);
        *align = ea;
        return;
    }
    case TY_NAMED: {
        SemaStruct *st = struct_lookup(sm, t->u.name);
        if (st != NULL && st->state == 2) {
            *size = st->size;
            *align = st->align;
        } else {
            *size = *align = 0;
        }
        return;
    }
    default:
        *size = *align = 0;
        return;
    }
}

/* Compute the layout facts of one struct (syntax.md §4.6): fields in
   declaration order, each at its natural alignment (1/2/4/8 by primitive
   width, 8 for pointers and composites); struct alignment is the max
   field alignment; the size is rounded up to it. Checks every field type,
   rejects duplicate field names, and rejects recursive layouts through the
   state machine (state 1 = computing). */
static int struct_layout(Sema *sm, SemaStruct *st, Span sp)
{
    const Decl *d = st->decl;
    u32 off = 0;
    u32 align = 1;
    u32 i;

    if (st->state == 2)
        return 1;
    if (st->state == 1) {
        fail_named(sm, sp, "recursive struct '", st->name, "'");
        return 0;
    }
    st->state = 1;
    for (i = 0; i < d->u.strct.nfields; i++) {
        const Field *f = &d->u.strct.fields[i];
        u32 fs, fa;
        u32 j;
        for (j = 0; j < i; j++) {
            if (slice_eq(sm->src, f->name, d->u.strct.fields[j].name)) {
                fail_named(sm, sp, "duplicate name '", f->name, "'");
                return 0;
            }
        }
        /* the construct name is reserved (syntax.md §8.8): not a field
           name either; member names carry no span, so the report is at
           the declaration's span */
        if (name_is(sm->src, f->name, "size_of")) {
            fail_named(sm, sp, "'", f->name, "' is a reserved name");
            return 0;
        }
        if (!check_type(sm, f->ty, sp, CTX_LET))
            return 0;
        type_size_align(sm, f->ty, &fs, &fa);
        if (fs == 0 || fa == 0) {
            fail_static(sm, sp, "struct type too large");
            return 0;
        }
        if (fa > align)
            align = fa;
        {
            u32 start = off;
            if (start % fa != 0) {
                u32 gap = fa - (start % fa);
                if (start > 0xFFFFFFFFu - gap) {
                    fail_static(sm, sp, "struct type too large");
                    return 0;
                }
                start += gap;
            }
            if (start > 0xFFFFFFFFu - fs) {
                fail_static(sm, sp, "struct type too large");
                return 0;
            }
            off = start + fs;
        }
    }
    {
        u32 size = off;
        if (size % align != 0) {
            u32 gap = align - (size % align);
            if (size > 0xFFFFFFFFu - gap) {
                fail_static(sm, sp, "struct type too large");
                return 0;
            }
            size += gap;
        }
        st->size = size;
    }
    st->align = align;
    st->state = 2;
    return 1;
}

/* Count and field-name checks shared by local and global struct literal
   initializers (syntax.md §4.6: a full explicit field list in declaration
   order — no zero-fill, no partial init). Returns 0 on the first error. */
static int struct_lit_names(Sema *sm, const SemaStruct *st, const Expr *lit)
{
    const Decl *d = st->decl;
    u32 i;
    if (sm->err)
        return 0;
    if (lit->u.slit.ninits != d->u.strct.nfields) {
        fail_2u(sm, lit->span, "struct literal has ", lit->u.slit.ninits,
                " fields, expected ", d->u.strct.nfields);
        return 0;
    }
    for (i = 0; i < lit->u.slit.ninits; i++) {
        const FieldInit *fi = &lit->u.slit.inits[i];
        const Field *f = &d->u.strct.fields[i];
        if (!slice_eq(sm->src, fi->name, f->name)) {
            u32 j;
            int known = 0;
            for (j = 0; j < d->u.strct.nfields; j++)
                if (slice_eq(sm->src, fi->name, d->u.strct.fields[j].name))
                    known = 1;
            if (known)
                fail_static(sm, fi->val->span,
                            "struct literal fields must be in declaration order");
            else
                fail_named(sm, fi->val->span, "unknown field '",
                           fi->name, "'");
            return 0;
        }
    }
    return 1;
}

/* ---------------- union resolution and layout (syntax.md §4.7) ---------------- */

/* Is t a union type? 1 when t names a union declaration: the row's
   is_union flag selects the layout rule (sema.h SemaStruct). */
static int is_union_type(Sema *sm, const Type *t)
{
    const SemaStruct *st = as_struct(sm, t);
    return st != NULL && st->is_union;
}

/* Forward: the union literal check types its entry value like any
   initializer position. */
static const Type *type_expr(Sema *sm, const Expr *e, const Type *want);

/* The front of the union literal reading, shared by the local and the
   global initializer paths (sema.h sema_check_union_lit): the position
   whitelist, the one-entry count with the struct reading's count message,
   and the member lookup. Returns the member fact row, or NULL after
   recording the first error. */
static const SemaMember *union_lit_member(Sema *sm, const SemaStruct *row,
                                          const Expr *lit)
{
    const FieldInit *fi;
    u32 i;
    if (sm->err)
        return NULL;
    if (sm->lit_pos == 0) {
        fail_static(sm, lit->span,
                    "union literal outside a union-typed initializer");
        return NULL;
    }
    if (lit->u.slit.ninits != 1) {
        fail_2u(sm, lit->span, "struct literal has ", lit->u.slit.ninits,
                " fields, expected ", 1);
        return NULL;
    }
    fi = &lit->u.slit.inits[0];
    for (i = 0; i < row->nmembers; i++)
        if (slice_eq(sm->src, row->members[i].name, fi->name))
            return &row->members[i];
    fail_named(sm, lit->span, "unknown member '", fi->name, "'");
    return NULL;
}

/* Compute the layout-facts row of one union (sema.h: the exact checks and
   messages): member facts in declaration order, one arena bump, then size
   and align — every member at offset 0, alignment = max member alignment,
   size = the largest member rounded up to it — with the declaration
   checks: duplicate member names, member type resolution, and the shared
   recursion check. Member names carry no span, so every rejection reports
   the declaration's span (row->decl->span). Member facts recorded before a
   later check here rejects stand; state leaves 1 only when every check
   passed. Returns 0 on success, 1 when the first error was recorded
   here. sp is the span of the construct the check runs for, threaded
   like struct_layout's: the shared recursion check reports the
   re-entered declaration at the span of the computation that walked
   into it. */
static int union_layout(Sema *sm, SemaStruct *st, Span sp)
{
    const Decl *d = st->decl;
    u32 maxs = 0;
    u32 align = 1;
    u32 i, j;

    if (sm->err)
        return 1;
    if (st->state == 2)
        return 0;
    if (st->state == 1) {
        fail_named(sm, sp, "recursive struct '", st->name, "'");
        return 1;
    }
    st->state = 1;
    st->members = NULL;
    st->nmembers = 0;
    if (d->u.strct.nfields > 0) {
        st->members = arena_alloc(&sm->arena,
                                  (u64)d->u.strct.nfields * sizeof(SemaMember));
        if (st->members == NULL) {
            fail_static(sm, sp, "program too large");
            return 1;
        }
    }
    for (i = 0; i < d->u.strct.nfields; i++) {
        const Field *f = &d->u.strct.fields[i];
        u32 fs, fa;
        for (j = 0; j < i; j++) {
            if (slice_eq(sm->src, f->name, d->u.strct.fields[j].name)) {
                fail_named(sm, sp, "duplicate member '", f->name, "'");
                return 1;
            }
        }
        /* the construct name is reserved (syntax.md §8.8): not a member
           name either, reported at the declaration's span */
        if (name_is(sm->src, f->name, "size_of")) {
            fail_named(sm, sp, "'", f->name, "' is a reserved name");
            return 1;
        }
        if (!check_type(sm, f->ty, sp, CTX_LET))
            return 1;
        type_size_align(sm, f->ty, &fs, &fa);
        if (fs == 0 || fa == 0) {
            fail_static(sm, sp, "struct type too large");
            return 1;
        }
        st->members[i].name = f->name;
        st->members[i].ty = f->ty;
        st->members[i].size = fs;
        st->members[i].align = fa;
        st->nmembers = i + 1;
        if (fa > align)
            align = fa;
        if (fs > maxs)
            maxs = fs;
    }
    {
        u32 size = maxs;
        if (size % align != 0) {
            u32 gap = align - (size % align);
            if (size > 0xFFFFFFFFu - gap) {
                fail_static(sm, sp, "struct type too large");
                return 1;
            }
            size += gap;
        }
        st->size = size;
    }
    st->align = align;
    st->state = 2;
    return 0;
}

/* The pinned entry (sema.h): the declaration's own span, like every
   caller that is not in the middle of a type check. */
int sema_check_union_decl(Sema *sm, const SemaStruct *row)
{
    return union_layout(sm, (SemaStruct *)row, row->decl->span);
}

/* Resolve one member access on a union-typed base (sema.h: the exact
   rules). The base expression is already typed; the node's span is its
   base's span (docs/ast.md §5). Accepts exactly when the selector names a
   member of the row; the expression's type is then the member's type at
   offset 0, and &c.m is *T at the union's address. Member assignment
   follows the assignment rules in walk_stmt (mut binding or through a
   pointer, value type exactly the member's type); whole-union assignment,
   argument passing and return stay with the storage rejections. Returns a
   pointer to the member's fact row, NULL when the first error was
   recorded here. */
const SemaMember *sema_check_union_member(Sema *sm, const Expr *fld,
                                          const SemaStruct *row)
{
    u32 i;
    if (sm->err)
        return NULL;
    if (sema_check_union_decl(sm, row))
        return NULL;   /* first use: compute the row; no-op when done */
    for (i = 0; i < row->nmembers; i++)
        if (slice_eq(sm->src, row->members[i].name, fld->u.fld.name))
            return &row->members[i];
    fail_named(sm, fld->span, "unknown member '", fld->u.fld.name, "'");
    return NULL;
}

/* Check one union literal at a position whose expected type resolves to a
   union row (sema.h: the exact rules). Accepts exactly one entry whose
   name is a member of the row and whose value's type is exactly the
   member's type — integer literal fit per the typed-position rules,
   identity by name for TY_NAMED, no implicit conversions. The global
   initializer path keeps the const subset in check_global_init. Returns 0
   on success, 1 when the first error was recorded here. */
int sema_check_union_lit(Sema *sm, const Expr *lit, const SemaStruct *row)
{
    const SemaMember *m;
    const Type *vt;
    u8 saved_pos;
    if (sm->err)
        return 1;
    if (sema_check_union_decl(sm, row))
        return 1;   /* first use: compute the row; no-op when done */
    m = union_lit_member(sm, row, lit);
    if (m == NULL)
        return 1;
    saved_pos = sm->lit_pos;
    if (is_union_type(sm, m->ty))
        sm->lit_pos = 3;   /* entry value of a union-typed member */
    vt = type_expr(sm, lit->u.slit.inits[0].val, m->ty);
    sm->lit_pos = saved_pos;
    if (vt == NULL)
        return 1;
    if (!type_eq(sm, vt, m->ty)) {
        fail_expected(sm, lit->u.slit.inits[0].val->span, m->ty, vt);
        return 1;
    }
    return 0;
}

/* ---------------- type tree checks (syntax.md §4.4) ---------------- */


/* N >= 1 and a length that fits u64 are checker rules (docs/ast.md §4);
   each error reports the span of the construct containing the type
   (docs/ast.md §4). Parameter and result types cannot be arrays, structs
   or unions themselves: composites are storage, not values, and cannot
   be passed or returned (syntax.md §4.6, §4.7, §10); pointers to them
   are fine. Array elements inherit the value-ness of the array, so a
   struct or union element of a value array computes its layout; under a
   pointer nothing does. */
static int check_type(Sema *sm, const Type *t, Span sp, int ctx)
{
    if (sm->err)
        return 0;
    switch (t->kind) {
    case TY_PRIM:
        return 1;
    case TY_PTR:
        return check_type(sm, t->u.inner, sp, CTX_PTR);
    case TY_NAMED: {
        SemaStruct *st = struct_lookup(sm, t->u.name);
        if (st == NULL) {
            SemaTop *tt = top_lookup(sm, t->u.name);
            if (tt == NULL)
                fail_named(sm, sp, "unknown type '", t->u.name, "'");
            else
                fail_named(sm, sp, "'", t->u.name, "' is not a struct type");
            return 0;
        }
        if (ctx == CTX_PARAM) {
            fail_static(sm, sp, "struct type not allowed for a parameter");
            return 0;
        }
        if (ctx == CTX_RET) {
            fail_static(sm, sp, "struct type not allowed for a return type");
            return 0;
        }
        if (ctx == CTX_PTR)
            return 1;   /* existence only: no layout through a pointer */
        if (st->is_union)
            return !union_layout(sm, st, sp);
        return struct_layout(sm, st, sp);
    }
    case TY_ARRAY:
        if (ctx == CTX_PARAM) {
            fail_static(sm, sp, "array type not allowed for a parameter");
            return 0;
        }
        if (ctx == CTX_RET) {
            fail_static(sm, sp, "array type not allowed for a return type");
            return 0;
        }
        if (t->int_of) {
            fail_static(sm, sp, "array length exceeds u64");
            return 0;
        }
        if (t->u.arr.len == 0) {
            fail_static(sm, sp, "array length must be at least 1");
            return 0;
        }
        return check_type(sm, t->u.arr.elem, sp, CTX_LET);
    default:
        fail_static(sm, sp, "not a type");
        return 0;
    }
}

/* ---------------- size_of operand (syntax.md §8.8) ---------------- */

/* Check one size_of form (sema.h: the exact rule set). The operand is
   one Type tree; types have no span, so every operand rejection reports
   the form's span — the size_of token (docs/ast.md §5). Resolution runs
   through check_type at the CTX_LET reading, the same reading as the
   type after ':': named operands resolve through the type table and
   compute their layout row on first use, a pointer operand checks its
   pointee's existence only, an array operand applies the §4.4 length
   rules. On success the form's type is u64 exactly (§8.8): the caller
   returns the stage's u64 singleton — the node stores no resolved size
   and sema records none (docs/ast.md §5: codegen folds the value). */
int sema_check_size_of(Sema *sm, const Expr *e)
{
    if (sm->err)
        return 1;
    if (!check_type(sm, e->u.size_of.ty, e->span, CTX_LET))
        return 1;
    return 0;
}

/* ---------------- expression typing ---------------- */

static int lvalue_form(const Expr *e)
{
    switch (e->kind) {
    case EX_IDENT:
        return 1;
    case EX_UNARY:
        return e->op == U_DEREF && lvalue_form(e->u.un.operand);
    case EX_INDEX:
        return lvalue_form(e->u.idx.base);
    case EX_FIELD:
        return lvalue_form(e->u.fld.base);
    default:
        return 0;
    }
}

/* Type one expression; returns its type, or NULL after recording the
   first error. `want` is the expected type of literal positions
   (syntax.md §8.6 L1: initializer, assignment right side, argument,
   return value, array index, array element) and is NULL elsewhere;
   typed values never take it (L1 applies to literal constants only). */
static const Type *type_expr(Sema *sm, const Expr *e, const Type *want)
{
    Span sp = e->span;
    if (sm->err)
        return NULL;
    /* a constant subexpression folds unbounded first and then takes its
       type from the expected type of its position (syntax.md §8.6 L3);
       array literals are typed against their expected element shapes */
    if (all_const(e)) {
        CVal cv;
        if (const_eval(sm, e, &cv))
            return NULL;
        return apply_const(sm, e, cv, want);
    }
    switch (e->kind) {
    case EX_IDENT: {
        SemaLoc *l = loc_lookup(sm, e->u.name);
        SemaTop *t;
        if (l != NULL)
            return l->ty;
        t = top_lookup(sm, e->u.name);
        if (t == NULL) {
            fail_named(sm, sp, "undeclared name '", e->u.name, "'");
            return NULL;
        }
        if (t->decl->kind == DE_FN) {
            fail_named(sm, sp, "'", e->u.name,
                       "' is a function, not a value");
            return NULL;
        }
        if (t->decl->kind == DE_STRUCT) {
            fail_named(sm, sp, "'", e->u.name,
                       "' is a struct, not a value");
            return NULL;
        }
        return t->decl->u.let.ty;
    }
    case EX_FIELD: {
        const Type *bt = type_expr(sm, e->u.fld.base, NULL);
        const SemaStruct *st;
        const Decl *d;
        u32 i;
        if (bt == NULL)
            return NULL;
        st = as_struct(sm, bt);
        if (st == NULL) {
            /* pointers are not implicitly dereferenced (syntax.md §4.6,
               §9): write (*p).f */
            fail_static(sm, sp, "field access requires a struct");
            return NULL;
        }
        if (st->is_union) {
            const SemaMember *m = sema_check_union_member(sm, e, st);
            return m != NULL ? m->ty : NULL;
        }
        d = st->decl;
        for (i = 0; i < d->u.strct.nfields; i++)
            if (slice_eq(sm->src, d->u.strct.fields[i].name, e->u.fld.name))
                return d->u.strct.fields[i].ty;
        fail_named(sm, sp, "unknown field '", e->u.fld.name, "'");
        return NULL;
    }
    case EX_STRUCT_LIT: {
        const SemaStruct *st;
        const Decl *d;
        u32 i;
        if (want == NULL || (st = as_struct(sm, want)) == NULL) {
            fail_static(sm, sp,
                        "struct literal is only allowed as an initializer");
            return NULL;
        }
        if (st->is_union) {
            /* the union reading of a { ... } literal (sema.h): one member
               entry at a whitelisted position */
            if (sema_check_union_lit(sm, e, st))
                return NULL;
            return want;
        }
        d = st->decl;
        if (!struct_lit_names(sm, st, e))
            return NULL;
        for (i = 0; i < e->u.slit.ninits; i++) {
            const FieldInit *fi = &e->u.slit.inits[i];
            const Field *f = &d->u.strct.fields[i];
            const Type *vt;
            u8 saved_pos = sm->lit_pos;
            if (is_union_type(sm, f->ty))
                sm->lit_pos = 3;   /* entry value of a union-typed field */
            vt = type_expr(sm, fi->val, f->ty);
            sm->lit_pos = saved_pos;
            if (vt == NULL)
                return NULL;
            if (!type_eq(sm, vt, f->ty)) {
                fail_expected(sm, fi->val->span, f->ty, vt);
                return NULL;
            }
        }
        return want;
    }
    case EX_ARRAY_LIT: {
        u32 i;
        if (want == NULL || want->kind != TY_ARRAY) {
            fail_static(sm, sp,
                        "array literal is only allowed as an initializer");
            return NULL;
        }
        if (e->u.arr.nelems != want->u.arr.len) {
            fail_2u(sm, sp, "array literal has ", e->u.arr.nelems,
                    " elements, expected ", want->u.arr.len);
            return NULL;
        }
        for (i = 0; i < e->u.arr.nelems; i++) {
            const Type *et;
            u8 saved_pos = sm->lit_pos;
            if (is_union_type(sm, want->u.arr.elem))
                sm->lit_pos = 2;   /* element of an array of union type */
            et = type_expr(sm, &e->u.arr.elems[i], want->u.arr.elem);
            sm->lit_pos = saved_pos;
            if (et == NULL)
                return NULL;
            if (!type_eq(sm, et, want->u.arr.elem)) {
                fail_expected(sm, e->u.arr.elems[i].span,
                              want->u.arr.elem, et);
                return NULL;
            }
        }
        return want;
    }
    case EX_INDEX: {
        const Type *bt = type_expr(sm, e->u.idx.base, NULL);
        const Type *it;
        if (bt == NULL)
            return NULL;
        if (bt->kind != TY_ARRAY) {
            fail_static(sm, sp, "indexing requires an array");
            return NULL;
        }
        it = type_expr(sm, e->u.idx.index, &T_U64);
        if (it == NULL)
            return NULL;
        if (!type_eq(sm, it, &T_U64)) {
            fail_expected(sm, e->u.idx.index->span, &T_U64, it);
            return NULL;
        }
        return bt->u.arr.elem;
    }
    case EX_CALL: {
        const Expr *callee = e->u.call.callee;
        SemaTop *t;
        const Decl *fn;
        u32 i;
        if (callee->kind != EX_IDENT) {
            fail_static(sm, sp, "only a function name can be called");
            return NULL;
        }
        if (loc_lookup(sm, callee->u.name) != NULL) {
            fail_named(sm, callee->span, "'", callee->u.name,
                       "' is not a function");
            return NULL;
        }
        t = top_lookup(sm, callee->u.name);
        if (t == NULL) {
            fail_named(sm, callee->span, "undeclared name '",
                       callee->u.name, "'");
            return NULL;
        }
        if (t->decl->kind == DE_LET) {
            fail_named(sm, callee->span, "'", callee->u.name,
                       "' is not a function");
            return NULL;
        }
        if (t->decl->kind == DE_STRUCT) {
            fail_named(sm, callee->span, "'", callee->u.name,
                       "' is not a function");
            return NULL;
        }
        fn = t->decl;
        if (fn->u.fn.ret == NULL) {
            fail_static(sm, sp, "void function used in an expression");
            return NULL;
        }
        if (e->u.call.nargs != fn->u.fn.nparams) {
            fail_2u(sm, sp, "expected ", fn->u.fn.nparams,
                    " arguments, found ", e->u.call.nargs);
            return NULL;
        }
        for (i = 0; i < e->u.call.nargs; i++) {
            const Type *pt = fn->u.fn.params[i].ty;
            const Type *at = type_expr(sm, &e->u.call.args[i], pt);
            if (at == NULL)
                return NULL;
            if (as_struct(sm, at)) {
                fail_static(sm, e->u.call.args[i].span,
                            "structs cannot be passed as arguments");
                return NULL;
            }
            if (!type_eq(sm, at, pt)) {
                fail_expected(sm, e->u.call.args[i].span, pt, at);
                return NULL;
            }
        }
        return fn->u.fn.ret;
    }
    case EX_UNARY: {
        const Type *t;
        switch (e->op) {
        case U_NEG:
            t = type_expr(sm, e->u.un.operand, NULL);
            if (t == NULL)
                return NULL;
            if (!is_int_prim(t) || !is_signed_prim(t)) {
                fail_op(sm, sp, "unary", "-",
                        " requires a signed integer");
                return NULL;
            }
            return t;
        case U_BNOT:
            t = type_expr(sm, e->u.un.operand, NULL);
            if (t == NULL)
                return NULL;
            if (!is_int_prim(t)) {
                fail_op(sm, sp, "unary", "~", " requires an integer");
                return NULL;
            }
            return t;
        case U_NOT:
            t = type_expr(sm, e->u.un.operand, NULL);
            if (t == NULL)
                return NULL;
            if (!type_eq(sm, t, &T_BOOL)) {
                fail_op(sm, sp, "unary", "!", " requires bool");
                return NULL;
            }
            return &T_BOOL;
        case U_DEREF:
            t = type_expr(sm, e->u.un.operand, NULL);
            if (t == NULL)
                return NULL;
            if (t->kind != TY_PTR) {
                fail_static(sm, sp, "unary '*' requires a pointer");
                return NULL;
            }
            return t->u.inner;
        default:   /* U_ADDR */
            if (!lvalue_form(e->u.un.operand)) {
                fail_static(sm, sp, "operand of '&' must be an lvalue");
                return NULL;
            }
            t = type_expr(sm, e->u.un.operand, NULL);
            if (t == NULL)
                return NULL;
            return mk_ptr(sm, t, sp);
        }
    }
    case EX_CAST: {
        const Type *tt = e->u.cast.ty;
        const Type *ot;
        if (!(tt->kind == TY_PTR ||
              (tt->kind == TY_PRIM && tt->prim != PR_BOOL))) {
            fail_static(sm, sp, "cast target must be an integer or pointer");
            return NULL;
        }
        if (!check_type(sm, tt, sp, CTX_CAST))
            return NULL;
        ot = type_expr(sm, e->u.cast.operand, NULL);
        if (ot == NULL)
            return NULL;
        if (type_eq(sm, ot, &T_BOOL)) {
            fail_static(sm, sp, "cannot cast a bool");
            return NULL;
        }
        if (ot->kind == TY_ARRAY || ot->kind == TY_NAMED) {
            fail_static(sm, sp, "cast operand must be an integer or pointer");
            return NULL;
        }
        return tt;
    }
    case EX_BINARY: {
        int lc = all_const(e->u.bin.lhs);
        int rc = all_const(e->u.bin.rhs);
        const Type *lt;
        const Type *rt;
        if (rc) {
            /* the typed neighbor fixes a constant operand's type (L2) */
            CVal cv;
            lt = type_expr(sm, e->u.bin.lhs, NULL);
            if (lt == NULL)
                return NULL;
            if (const_eval(sm, e->u.bin.rhs, &cv))
                return NULL;
            rt = apply_const(sm, e->u.bin.rhs, cv, lt);
        } else if (lc) {
            CVal cv;
            rt = type_expr(sm, e->u.bin.rhs, NULL);
            if (rt == NULL)
                return NULL;
            if (const_eval(sm, e->u.bin.lhs, &cv))
                return NULL;
            lt = apply_const(sm, e->u.bin.lhs, cv, rt);
        } else {
            lt = type_expr(sm, e->u.bin.lhs, NULL);
            if (lt == NULL)
                return NULL;
            rt = type_expr(sm, e->u.bin.rhs, NULL);
            if (rt == NULL)
                return NULL;
        }
        if (lt == NULL || rt == NULL)
            return NULL;
        /* operator typing, syntax.md §8.2 */
        if (e->op <= B_SHR) {
            if (!is_int_prim(lt) || !is_int_prim(rt)) {
                fail_op(sm, sp, "operator", binop_name(e->op),
                        " requires integer operands");
                return NULL;
            }
            if (!type_eq(sm, lt, rt)) {
                fail_op(sm, sp, "operator", binop_name(e->op),
                        " requires two operands of the same type");
                return NULL;
            }
            return lt;
        }
        if (e->op <= B_GE) {
            /* < <= > >=: two integer operands of the same type */
            if (!is_int_prim(lt) || !is_int_prim(rt)) {
                fail_op(sm, sp, "operator", binop_name(e->op),
                        " requires integer operands");
                return NULL;
            }
            if (!type_eq(sm, lt, rt)) {
                fail_op(sm, sp, "operator", binop_name(e->op),
                        " requires two operands of the same type");
                return NULL;
            }
            return &T_BOOL;
        }
        /* == !=: both integer, both bool, or both pointer with the same
           pointee type — in every case the same type on both sides */
        if (e->op <= B_NE) {
            if (!type_eq(sm, lt, rt)) {
                fail_op(sm, sp, "operator", binop_name(e->op),
                        " requires two operands of the same type");
                return NULL;
            }
            return &T_BOOL;
        }
        /* & ^ |: same type, integer or bool */
        if ((!is_int_prim(lt) && !type_eq(sm, lt, &T_BOOL)) ||
            (!is_int_prim(rt) && !type_eq(sm, rt, &T_BOOL))) {
            fail_op(sm, sp, "operator", binop_name(e->op),
                    " requires integer or bool operands");
            return NULL;
        }
        if (!type_eq(sm, lt, rt)) {
            fail_op(sm, sp, "operator", binop_name(e->op),
                    " requires two operands of the same type");
            return NULL;
        }
        return lt;
    }
    case EX_SIZE_OF: {
        if (sema_check_size_of(sm, e))
            return NULL;
        return &T_U64;
    }
    default:
        fail_static(sm, sp, "not an expression");
        return NULL;
    }
}

/* ---------------- statements ---------------- */

static void walk_block(Sema *sm, const Block *b);

static void walk_stmt(Sema *sm, const Stmt *st)
{
    Span sp = st->span;
    switch (st->kind) {
    case ST_LET: {
        const Type *it;
        if (loc_exists(sm, st->u.let.name) || top_lookup(sm, st->u.let.name)) {
            fail_named(sm, sp, "duplicate name '", st->u.let.name, "'");
            return;
        }
        /* the construct name is reserved (syntax.md §8.8): size_of is
           not a keyword, but no binding may take it — not a local */
        if (name_is(sm->src, st->u.let.name, "size_of")) {
            fail_named(sm, sp, "'", st->u.let.name, "' is a reserved name");
            return;
        }
        if (!check_type(sm, st->u.let.ty, sp, CTX_LET))
            return;
        /* composites are storage, not values (syntax.md §4.6, §4.7, §10):
           an array binding takes an array literal, a struct or union
           binding a full literal — never a value read of another composite */
        if ((st->u.let.ty->kind == TY_ARRAY &&
             st->u.let.init->kind != EX_ARRAY_LIT) ||
            (as_struct(sm, st->u.let.ty) &&
             st->u.let.init->kind != EX_STRUCT_LIT)) {
            fail_static(sm, st->u.let.init->span,
                        "composites are storage, not values");
            return;
        }
        {
            u8 saved_pos = sm->lit_pos;
            if (is_union_type(sm, st->u.let.ty))
                sm->lit_pos = 1;   /* initializer of a union-typed binding */
            it = type_expr(sm, st->u.let.init, st->u.let.ty);
            sm->lit_pos = saved_pos;
        }
        if (it == NULL)
            return;
        if (!type_eq(sm, it, st->u.let.ty)) {
            fail_expected(sm, st->u.let.init->span, st->u.let.ty, it);
            return;
        }
        {
            if (!loc_declare(sm, st->u.let.name, st->u.let.ty, st->mut, sp))
                return;
        }
        return;
    }
    case ST_ASSIGN: {
        const Expr *target = st->u.assign.target;
        const Type *tt;
        const Type *vt;
        const SemaStruct *ts;
        if (target->kind == EX_IDENT) {
            SemaLoc *l = loc_lookup(sm, target->u.name);
            SemaTop *t;
            if (l != NULL) {
                if (!l->mut) {
                    fail_named(sm, target->span, "cannot assign to immutable '",
                               target->u.name, "'");
                    return;
                }
                tt = l->ty;
            } else if ((t = top_lookup(sm, target->u.name)) != NULL) {
                if (t->decl->kind == DE_FN) {
                    fail_named(sm, target->span, "'", target->u.name,
                               "' is a function, not a value");
                    return;
                }
                if (t->decl->kind == DE_STRUCT) {
                    fail_named(sm, target->span, "'", target->u.name,
                               "' is a struct, not a value");
                    return;
                }
                if (!t->decl->mut) {
                    fail_named(sm, target->span, "cannot assign to immutable '",
                               target->u.name, "'");
                    return;
                }
                tt = t->decl->u.let.ty;
            } else {
                fail_named(sm, target->span, "undeclared name '",
                           target->u.name, "'");
                return;
            }
            if (tt->kind == TY_ARRAY) {
                fail_static(sm, target->span, "arrays cannot be assigned");
                return;
            }
            if (as_struct(sm, tt)) {
                fail_static(sm, target->span, "structs cannot be assigned");
                return;
            }
        } else {
            /* an index chain rooted at a name, a field chain, or a chain
               through a dereference: assignment is allowed to mut bindings
               and through pointers (syntax.md §5, §7.2) */
            const Expr *root = target;
            while (root->kind == EX_INDEX || root->kind == EX_FIELD)
                root = root->u.idx.base;
            if (root->kind == EX_IDENT) {
                SemaLoc *l = loc_lookup(sm, root->u.name);
                SemaTop *t;
                if (l != NULL) {
                    if (!l->mut) {
                        fail_named(sm, root->span, "cannot assign to immutable '",
                                   root->u.name, "'");
                        return;
                    }
                } else if ((t = top_lookup(sm, root->u.name)) != NULL) {
                    if (t->decl->kind == DE_FN) {
                        fail_named(sm, root->span, "'", root->u.name,
                                   "' is a function, not a value");
                        return;
                    }
                    if (t->decl->kind == DE_STRUCT) {
                        fail_named(sm, root->span, "'", root->u.name,
                                   "' is a struct, not a value");
                        return;
                    }
                    if (!t->decl->mut) {
                        fail_named(sm, root->span, "cannot assign to immutable '",
                                   root->u.name, "'");
                        return;
                    }
                } else {
                    fail_named(sm, root->span, "undeclared name '",
                               root->u.name, "'");
                    return;
                }
            }
            /* a deref chain such as **p or *a[i]: through pointers */
            tt = type_expr(sm, target, NULL);
            if (tt == NULL)
                return;
            if (tt->kind == TY_ARRAY) {
                fail_static(sm, target->span, "arrays cannot be assigned");
                return;
            }
            /* composites are storage, not values (syntax.md §4.6, §4.7):
               a whole-composite target is rejected, except a member
               access whose type is a union — that member assign is a
               legal form (sema.h), and its value forms are checked
               against the member's type below */
            ts = as_struct(sm, tt);
            if (ts != NULL &&
                !(target->kind == EX_FIELD && ts->is_union)) {
                fail_static(sm, target->span, "structs cannot be assigned");
                return;
            }
        }
        vt = type_expr(sm, st->u.assign.value, tt);
        if (vt == NULL)
            return;
        /* no whole-composite value is assignable (sema.h union rules) */
        if (as_struct(sm, tt) != NULL && as_struct(sm, vt) != NULL) {
            fail_static(sm, st->u.assign.value->span,
                        "structs cannot be assigned");
            return;
        }
        if (!type_eq(sm, vt, tt)) {
            fail_expected(sm, st->u.assign.value->span, tt, vt);
            return;
        }
        return;
    }
    case ST_IF: {
        const Type *ct = type_expr(sm, st->u.ifsel.cond, NULL);
        if (ct == NULL)
            return;
        if (!type_eq(sm, ct, &T_BOOL)) {
            fail_static(sm, st->u.ifsel.cond->span, "condition must be bool");
            return;
        }
        walk_block(sm, st->u.ifsel.then_blk);
        if (sm->err)
            return;
        if (st->u.ifsel.else_blk != NULL)
            walk_block(sm, st->u.ifsel.else_blk);
        return;
    }
    case ST_WHILE: {
        const Type *ct = type_expr(sm, st->u.wh.cond, NULL);
        u8 saved_loop;
        if (ct == NULL)
            return;
        if (!type_eq(sm, ct, &T_BOOL)) {
            fail_static(sm, st->u.wh.cond->span, "condition must be bool");
            return;
        }
        saved_loop = sm->in_loop;
        sm->in_loop = 1;
        walk_block(sm, st->u.wh.body);
        sm->in_loop = saved_loop;
        return;
    }
    case ST_RETURN:
        if (st->u.ret.value != NULL) {
            const Type *vt;
            if (sm->fn_ret == NULL) {
                fail_static(sm, sp, "void function cannot return a value");
                return;
            }
            vt = type_expr(sm, st->u.ret.value, sm->fn_ret);
            if (vt == NULL)
                return;
            if (as_struct(sm, vt)) {
                fail_static(sm, st->u.ret.value->span,
                            "structs cannot be returned");
                return;
            }
            if (!type_eq(sm, vt, sm->fn_ret)) {
                fail_expected(sm, st->u.ret.value->span, sm->fn_ret, vt);
                return;
            }
        } else if (sm->fn_ret != NULL) {
            fail_static(sm, sp, "return without a value in a non-void function");
        }
        return;
    case ST_BREAK:
        if (!sm->in_loop)
            fail_static(sm, sp, "break outside a loop");
        return;
    case ST_CONTINUE:
        if (!sm->in_loop)
            fail_static(sm, sp, "continue outside a loop");
        return;
    default: {   /* ST_CALL */
        SemaTop *t = top_lookup(sm, st->u.call.name);
        const Decl *fn;
        u32 i;
        if (t == NULL) {
            fail_named(sm, sp, "undeclared name '", st->u.call.name, "'");
            return;
        }
        if (t->decl->kind == DE_LET) {
            fail_named(sm, sp, "'", st->u.call.name, "' is not a function");
            return;
        }
        if (t->decl->kind == DE_STRUCT) {
            fail_named(sm, sp, "'", st->u.call.name, "' is not a function");
            return;
        }
        fn = t->decl;
        if (st->u.call.nargs != fn->u.fn.nparams) {
            fail_2u(sm, sp, "expected ", fn->u.fn.nparams,
                    " arguments, found ", st->u.call.nargs);
            return;
        }
        for (i = 0; i < st->u.call.nargs; i++) {
            const Type *pt = fn->u.fn.params[i].ty;
            const Type *at = type_expr(sm, &st->u.call.args[i], pt);
            if (at == NULL)
                return;
            if (as_struct(sm, at)) {
                fail_static(sm, st->u.call.args[i].span,
                            "structs cannot be passed as arguments");
                return;
            }
            if (!type_eq(sm, at, pt)) {
                fail_expected(sm, st->u.call.args[i].span, pt, at);
                return;
            }
        }
        return;
    }
    }
}

static void walk_block(Sema *sm, const Block *b)
{
    u32 saved = sm->nloc;   /* names of this block end with the block */
    u32 i;
    for (i = 0; i < b->nstmts; i++) {
        if (sm->err)
            break;
        walk_stmt(sm, &b->stmts[i]);
    }
    sm->nloc = saved;
}

/* ---------------- declarations ---------------- */

/* Structural termination (syntax.md §6.2): a block is terminated when
   its last statement is a return, or an if with an else whose blocks
   are both terminated. A while never terminates. No reachability
   analysis; unreachable code is allowed. */
static int term_block(const Block *b);

static int term_stmt(const Stmt *s)
{
    if (s->kind == ST_RETURN)
        return 1;
    if (s->kind == ST_IF && s->u.ifsel.else_blk != NULL)
        return term_block(s->u.ifsel.then_blk) &&
               term_block(s->u.ifsel.else_blk);
    return 0;
}

static int term_block(const Block *b)
{
    return b->nstmts > 0 && term_stmt(&b->stmts[b->nstmts - 1]);
}

/* Global initializer: the declared type and the constant initializer
   must agree exactly (syntax.md §5, §6.3): an array global takes
   exactly N constant elements of its element type, a scalar global
   takes one constant that fits, a pointer global's constant must
   be a cast to that pointer type, and a struct or union global takes
   a full literal whose leaf values are constants (docs/ast.md §8). */
static void check_global_init(Sema *sm, const Type *ty, const Expr *init,
                              Span sp)
{
    u32 i;
    if (sm->err)
        return;
    if (as_struct(sm, ty)) {
        const SemaStruct *st = as_struct(sm, ty);
        u32 k;
        if (init->kind != EX_STRUCT_LIT) {
            /* route a non-literal initializer through the constant rules:
               the mismatch reads "expected Point, found integer literal" */
            CVal cv;
            if (const_eval(sm, init, &cv))
                return;
            apply_const(sm, init, cv, ty);
            return;
        }
        if (st->is_union) {
            /* a union global takes the one-entry literal (sema.h); the
               entry value is a constant initializer of the member's type */
            const SemaMember *m = union_lit_member(sm, st, init);
            u8 saved_pos;
            if (m == NULL)
                return;
            saved_pos = sm->lit_pos;
            if (is_union_type(sm, m->ty))
                sm->lit_pos = 3;
            check_global_init(sm, m->ty, init->u.slit.inits[0].val,
                              init->u.slit.inits[0].val->span);
            sm->lit_pos = saved_pos;
            return;
        }
        if (!struct_lit_names(sm, st, init))
            return;
        for (k = 0; k < init->u.slit.ninits; k++) {
            u8 saved_pos = sm->lit_pos;
            if (is_union_type(sm, st->decl->u.strct.fields[k].ty))
                sm->lit_pos = 3;
            check_global_init(sm, st->decl->u.strct.fields[k].ty,
                              init->u.slit.inits[k].val,
                              init->u.slit.inits[k].val->span);
            sm->lit_pos = saved_pos;
        }
        return;
    }
    if (ty->kind == TY_ARRAY) {
        if (init->kind != EX_ARRAY_LIT) {
            CVal cv;
            if (const_eval(sm, init, &cv))
                return;
            apply_const(sm, init, cv, ty);
            return;
        }
        if (init->u.arr.nelems != ty->u.arr.len) {
            fail_2u(sm, init->span, "array literal has ", init->u.arr.nelems,
                    " elements, expected ", ty->u.arr.len);
            return;
        }
        for (i = 0; i < init->u.arr.nelems; i++) {
            u8 saved_pos = sm->lit_pos;
            if (is_union_type(sm, ty->u.arr.elem))
                sm->lit_pos = 2;
            check_global_init(sm, ty->u.arr.elem, &init->u.arr.elems[i],
                              init->u.arr.elems[i].span);
            sm->lit_pos = saved_pos;
        }
        return;
    }
    if (init->kind == EX_ARRAY_LIT) {
        fail_static(sm, sp, "array literal is only allowed as an initializer");
        return;
    }
    {
        CVal cv;
        if (const_eval(sm, init, &cv))
            return;
        apply_const(sm, init, cv, ty);
    }
}

static void walk_decl(Sema *sm, const Decl *d)
{
    Span sp = d->span;
    if (sm->err)
        return;
    if (d->kind == DE_STRUCT) {
        SemaStruct *st = struct_lookup(sm, d->u.strct.name);
        if (st == NULL)
            return;   /* unreachable: pass 1 registered every top name */
        if (st->is_union)
            sema_check_union_decl(sm, st);
        else
            struct_layout(sm, st, sp);
        return;
    }
    if (d->kind == DE_LET) {
        u8 saved_pos;
        if (!check_type(sm, d->u.let.ty, sp, CTX_LET))
            return;
        saved_pos = sm->lit_pos;
        if (is_union_type(sm, d->u.let.ty))
            sm->lit_pos = 1;   /* initializer of a union-typed binding */
        check_global_init(sm, d->u.let.ty, d->u.let.init, sp);
        sm->lit_pos = saved_pos;
        return;
    }
    /* fn: parameters first, then the result type, then the body */
    {
        u32 i;
        sm->nloc = sm->loc_base;
        sm->nloc_all = sm->loc_base;
        for (i = 0; i < d->u.fn.nparams; i++) {
            const Param *p = &d->u.fn.params[i];
            if (loc_exists(sm, p->name) || top_lookup(sm, p->name)) {
                /* parameters carry no span of their own: the report is
                   at the fn token (docs/ast.md §4) */
                fail_named(sm, sp, "duplicate name '", p->name, "'");
                return;
            }
            /* reserved construct name (syntax.md §8.8), same span rule */
            if (name_is(sm->src, p->name, "size_of")) {
                fail_named(sm, sp, "'", p->name, "' is a reserved name");
                return;
            }
            if (!check_type(sm, p->ty, sp, CTX_PARAM))
                return;
            if (!loc_declare(sm, p->name, p->ty, 0, sp))
                return;   /* parameters are immutable (syntax.md §5) */
        }
        if (d->u.fn.ret != NULL && !check_type(sm, d->u.fn.ret, sp, CTX_RET))
            return;
        sm->fn_ret = d->u.fn.ret;
        walk_block(sm, d->u.fn.body);
        if (sm->err)
            return;
        if (!term_block(d->u.fn.body))
            fail_static(sm, sp, "function body is not terminated");
    }
}

/* ---------------- entry points ---------------- */

/* The stage's own static block (docs/ast.md §10.1): one reservation,
   arena_reset in sema_init is the bulk free between runs. */
static _Alignas(8) u8 sema_mem[SEMA_ARENA_BYTES];

void sema_init(Sema *sm, const u8 *src)
{
    sm->src = src;
    sm->arena.base = sema_mem;
    sm->arena.cap = SEMA_ARENA_BYTES;
    sm->arena.used = 0;
    sm->err = 0;
    sm->err_file = 0;
    sm->err_line = 0;
    sm->err_col = 0;
    sm->err_msg = NULL;
    sm->err_buf[0] = '\0';
    sm->top = NULL;
    sm->ntop = 0;
    sm->stbl = NULL;
    sm->nstbl = 0;
    sm->loc = NULL;
    sm->nloc = 0;
    sm->loc_cap = 0;
    sm->loc_base = 0;
    sm->nloc_all = 0;
    sm->in_loop = 0;
    sm->fn_ret = NULL;
    sm->lit_pos = 0;
}

int sema_run(Sema *sm, const Program *prog)
{
    u32 i;
    const Decl *mainfn = NULL;
    if (sm->err)
        return 1;   /* sticky: no side effects, fields unchanged */
    if (prog == NULL)
        return 1;
    /* pass 1: the flat namespace in source order (syntax.md §2); one
       table for both kinds, since fn and global names collide */
    if (prog->ndecls > 0) {
        sm->top = arena_alloc(&sm->arena,
                              (u64)prog->ndecls * sizeof(SemaTop));
        if (sm->top == NULL) {
            Span sp = { 0, 1, 1 };
            fail_static(sm, sp, "program too large");
            return 1;
        }
    }
    /* struct and union rows: one per struct or union declaration, filled
       on first use (sema.h SemaStruct; layout per syntax.md §4.6, §4.7) */
    {
        u32 nst = 0;
        for (i = 0; i < prog->ndecls; i++)
            if (prog->decls[i].kind == DE_STRUCT)
                nst++;
        if (nst > 0) {
            sm->stbl = arena_alloc(&sm->arena, (u64)nst * sizeof(SemaStruct));
            if (sm->stbl == NULL) {
                Span sp = { 0, 1, 1 };
                fail_static(sm, sp, "program too large");
                return 1;
            }
        }
    }
    for (i = 0; i < prog->ndecls; i++) {
        const Decl *d = &prog->decls[i];
        Slice name = decl_name(d);
        if (top_lookup(sm, name)) {
            fail_named(sm, d->span, "duplicate name '", name, "'");
            return 1;
        }
        /* the construct name is reserved (syntax.md §8.8): no top-level
           binding — fn, global, struct or union — may take it */
        if (name_is(sm->src, name, "size_of")) {
            fail_named(sm, d->span, "'", name, "' is a reserved name");
            return 1;
        }
        sm->top[sm->ntop].name = name;
        sm->top[sm->ntop].decl = d;
        sm->ntop++;
        if (d->kind == DE_FN && name_is(sm->src, name, "main"))
            mainfn = d;
    }
    /* entry point: exactly one fn main() -> i32 (syntax.md §2) */
    if (mainfn == NULL) {
        Span sp = { 0, 1, 1 };
        fail_static(sm, sp, "no 'main' function");
        return 1;
    }
    if (mainfn->u.fn.nparams != 0 || mainfn->u.fn.ret == NULL ||
        mainfn->u.fn.ret->kind != TY_PRIM ||
        mainfn->u.fn.ret->prim != PR_I32) {
        fail_static(sm, mainfn->span, "main must be 'fn main() -> i32'");
        return 1;
    }
    /* pass 2: check every declaration in source order */
    for (i = 0; i < prog->ndecls; i++) {
        walk_decl(sm, &prog->decls[i]);
        if (sm->err)
            return 1;
    }
    return 0;
}
