Status: v0.4 (2026-12-06; v0.2 by task T21, union by task T23, size_of by task T27; each under the §13 process)

# pomeha v0.4 — Language Syntax

Normative syntax definition for pomeha (task T1; revised by T21, T23 and T27). One choice per construct, no alternatives. Compile target: x86_64. Compiler targets, stated identically in all design docs: first target UEFI x86_64 (PE32+), second Linux x86_64 (ELF64), QEMU+OVMF test-only (docs/backend.md, docs/testing.md). Source files: ASCII, extension `.pomeha`.

v0.2 added exactly one construct to locked v0.1: `struct` (addition A1, docs/selfhosting.md §3, accepted as decision D1). v0.3 added exactly one construct to v0.2: `union` (addition A2, docs/selfhosting.md §3, accepted as decision D2). v0.4 adds exactly one construct to v0.3: `size_of` (addition A3, docs/selfhosting.md §3, accepted as decision D3), specified in §8.8. Everything else is unchanged v0.3 text. No other construct (builtin, ...) is added or specced (§13).

## 1. Design rules

Priorities, in order (PROJECT.md): 1 minimal memory, 2 speed, 3 explicitness, 4 AI-assisted development, 5 minimal core.

- R1 — One obvious way per construct. No alternatives, no sugar, no overloading.
- R2 — Fully explicit. No implicit conversions, no implicit initialization, no implicit dereference, no implicit address-of, no array decay, no truthiness, no inference for typed values. The checklist in §11 is binding.
- R3 — Small regular keyword set: 14 keywords, 9 reserved type names (§3.3).
- R4 — Control flow exists only in `if`, `while`, `break`, `continue`, `return`. Operators never branch: no short-circuit, no reordering (§8.3, §8.4).
- R5 — Core semantics are fully defined; nothing is unspecified or undefined. The only platform-dependent behaviors are listed in §8.5 and are fixed for x86_64.

## 2. Program structure and entry point

- A program is the set of `.pomeha` files passed to one compiler invocation. They share one flat namespace for all functions, globals and struct and union types (§4.6, §4.7). Declaration order is irrelevant; the compiler resolves names in two passes. Duplicate top-level names are a compile error.
- A file is a sequence of top-level items: function definitions (§6), global `let` declarations (§5), and struct (§4.6) and union (§4.7) declarations. Nothing else may appear at top level. Functions cannot be nested; struct and union declarations cannot be nested.
- Entry point: the program contains exactly one function named `main`, with exactly the signature `fn main() -> i32`. Its result is the exit code. Otherwise `main` is an ordinary function.
- There is no startup code written in pomeha and no initialization phase: globals are compile-time initialized data (§5), and the first pomeha code that executes is `main`.

## 3. Lexical syntax

### 3.1 Whitespace and comments

- Whitespace: space, tab, CR, LF. Any run of it separates tokens and is otherwise ignored.
- Comment: `//` up to the next LF or the end of file. Comment contents are ignored. There are no block comments.

### 3.2 Identifiers

- Syntax: `[A-Za-z_][A-Za-z0-9_]*`, ASCII only, case-sensitive, no length limit.
- Reserved: the 14 keywords and 9 type names of §3.3 cannot be used as identifiers.
- Conventions (not enforced): `snake_case` for functions, variables, parameters and mutable globals; `UPPER_SNAKE_CASE` for immutable globals; `PascalCase` for struct types.

### 3.3 Reserved words

- Keywords: `as break continue else false fn if let mut return struct true union while`
- Primitive type names: `bool i8 i16 i32 i64 u8 u16 u32 u64`
- `true` and `false` are the boolean literals (§8.2).

### 3.4 Integer literals

- Decimal: `[0-9]+`. Hexadecimal: `0x` followed by `[0-9a-fA-F]+`. Binary: `0b` followed by `[01]+`. At least one digit is required after `0x` and `0b`; the prefixes are lowercase, hex digits may be either case.
- No sign (unary `-` is an operator), no suffixes, no underscores, no octal.
- A literal has no type of its own; §8.6 fixes how literals are typed.

### 3.5 Symbols

`( ) { } [ ] , ; : . -> = == != < <= > >= + - * / % << >> & | ^ ~ !`

### 3.6 Token rules

- Maximal munch: the longest match wins. `->` is one token; `a>>b` lexes `a`, `>>`, `b`.
- Keyword and type-name recognition precedes identifier classification (exact match).
- A character that cannot start any token is a lexical error.

## 4. Types

### 4.1 Integer types

Fixed width, two's complement, little-endian target.

| type | bytes | align | signed range | unsigned range |
|---|---|---|---|---|
| i8 | 1 | 1 | -128 .. 127 | — |
| i16 | 2 | 2 | -32768 .. 32767 | — |
| i32 | 4 | 4 | -2147483648 .. 2147483647 | — |
| i64 | 8 | 8 | -9223372036854775808 .. 9223372036854775807 | — |
| u8 | 1 | 1 | — | 0 .. 255 |
| u16 | 2 | 2 | — | 0 .. 65535 |
| u32 | 4 | 4 | — | 0 .. 4294967295 |
| u64 | 8 | 8 | — | 0 .. 18446744073709551615 |

### 4.2 bool

1 byte, alignment 1. Values `false` (byte 0) and `true` (byte 1). Typed operations produce only 0/1. A byte written through a cast pointer can be anything; then: a byte of 0 means false, anything else means true when used as a condition or by `!`; `==` and `!=` compare bytes; `&`, `|`, `^` combine bytes bitwise.

### 4.3 Pointer `*T`

8 bytes, alignment 8, for any T. A raw address: no metadata, no null value of its own (§9), no lifetime tracking, no const/mut qualification.

### 4.4 Fixed-size array `[N]T`

N is an integer literal >= 1; T is any type. Size N·size(T), alignment of T, elements contiguous with no padding between them, no length field. Array-of-array types compose (`[2][3]u8`).

### 4.5 Nothing else

Apart from the struct types of §4.6 and the union types of §4.7: no usize/isize, no floats, no char, no strings, no enums, no type aliases, no slices, no function pointers, no tuples (§13).

### 4.6 struct — named composite record (v0.2)

- Declaration, top level only: `struct Name { field: T, field2: T2 }` — a comma-separated field list, each field `identifier ":" type`, at least one field. There is no trailing comma and no empty struct. Struct names live in the one flat namespace of §2; a duplicate is a compile error.
- A struct type is named by its identifier wherever a type is written (`let p: Point`, `param: *Point`, `field: [4]Point`). Position decides: after `:`, `->` and `as` an identifier is a named type (§12.3). Two struct types are the same type exactly when they have the same name; there is no aliasing.
- Layout is fully determined and admits no packing options. Fields are laid out in declaration order, each at its natural alignment: 1/2/4/8 by primitive width (§4.1, bool 1), 8 for pointers and for nested composites (struct fields, union fields and array fields of composites); an array field `f: [N]T` occupies N·size(T) with the alignment of T. The struct's alignment is the maximum field alignment; its size is the final offset rounded up to that alignment. Example: `struct S { a: u8, b: u32, c: u16 }` places a at 0, b at 4, c at 8; alignment 4; size 12.
- Layout arithmetic does not wrap: a composite — struct or union (§4.7) — whose size, or any field offset within it, exceeds the u32 offset range (§4.1, 0 .. 4294967295) is rejected with a positioned compile error.
- A struct type must not contain itself, directly or indirectly, through value fields: every chain of value fields — through structs and unions alike (§4.7) — must reach a primitive, a pointer or an array of those. A struct may contain pointers to itself and to other structs; declaration order and mutual references are fine (two-pass resolution, §2). A recursive value chain is a compile error.
- Composites are storage, not values. A struct value cannot be assigned, passed as an argument, or returned (§5, §6.4, §7.2); every whole-struct copy is a compile error. Pass a pointer instead: `&p` is `*Point`, and `&p.x` is `*u32` for a field x.
- Field access is written `x.f` on a struct-typed binding or expression, and `(*p).f` through a pointer (the dereference is always written; there is no `->`, no implicit dereference — §11.3). `p.f` on a pointer is a compile error. Access chains compose: `x.f.g`, `x.f[i]`, `a[i].f`, `(*p).f.g`.
- Assignment to a field, `x.f = expr;` (§7.2), stores exactly the field's type at the field's address; it is allowed on `mut` bindings and through pointers, like every assignment (§5). Fields of an immutable binding cannot be assigned.
- Initializers are full explicit field lists: `{ field: expr, field2: expr2 }` with every field of the struct named exactly once, in declaration order, each value of exactly the field's type (literals fit per §8.6). No zero-fill, no partial initialization, no positional literals. A struct literal is allowed only as the initializer of a struct-typed binding (local or global), exactly like array literals (§10); a struct literal with a missing, extra, unknown or out-of-order field is a compile error.
- A struct global's initializer is a constant initializer (§6.3): every field value is a constant. There is no runtime initialization pass; the image holds the fields' bytes at their layout positions with the padding bytes present (written as 0, never read).

### 4.7 union — untagged variant storage (v0.3)

- Declaration, top level only: `union Name { member: T, member2: T2 }` — a comma-separated member list, each member `identifier ":" type`, at least one member. There is no trailing comma and no empty union. Union names live in the one flat namespace of §2, together with functions, globals and struct types; a duplicate is a compile error. Member names must be unique within one union; a duplicate member name is a compile error.
- A union type is named by its identifier wherever a type is written (`let c: Cell`, `param: *Cell`, `field: [4]Cell`, a struct field, a union member, an array element). Two union types are the same type exactly when they have the same name; there is no aliasing between distinct declarations.
- Layout is fully determined and admits no packing options. All members start at offset 0 and overlap: every member occupies the union's first byte. A member's alignment follows the struct field rule (§4.6): 1/2/4/8 by primitive width (bool 1), 8 for pointers and composites. The union's alignment is the maximum member alignment; its size is the largest member size rounded up to that alignment; the bytes between the largest member's end and the union's end are padding (written as 0, never read). Example: `union V { a: [3]u8, b: u16 }` places a at 0..2 and b at 0..1; alignment 2; size 4, byte 3 is padding.
- Member types follow the struct field rules (§4.6): any type is allowed — primitives, bool, pointers, arrays, structs, unions. A union type must not contain itself, directly or indirectly, through value members: every chain of value fields and members — through structs and unions alike — must reach a primitive, a pointer or an array of those. A union may contain pointers to itself, to structs and to other unions; declaration order and mutual references between structs and unions are fine (two-pass resolution, §2). A recursive value chain is a compile error.
- Unions are storage, not values. A union value cannot be assigned, passed as an argument, or returned (§5, §6.4, §7.2); every whole-union copy is a compile error. Pass a pointer instead: `&c` is `*Cell`, and `&c.m` is `*T` for a member m of type T — the same address for every member of the union.
- Member access is written `c.m` on a union-typed binding or expression, and `(*p).m` through a pointer (the dereference is always written; there is no `->`, no implicit dereference — §11.3). `p.m` on a pointer is a compile error. Access chains compose with field access and indexing in both directions: `n.u.num` (a struct field of union type), `c.halves[i]` (a member of array type), `u.s.f` (a member of struct type).
- The language adds no discrimination: there is no tag, no checking, no "current member". All members share one storage; reading any member is defined and loads the bytes at its position with its type (a bool member applies §4.2). Which member is meaningful is decided by the program's own tag — a kind or op field stored beside the union — fully explicit, in the programmer's hands.
- Assignment to a member, `c.m = expr;` (§7.2), stores exactly the member's type at the union's address; it is allowed on `mut` bindings and through pointers, like every assignment (§5). Members of an immutable binding cannot be assigned.
- Initializers are explicit and mandatory (§11.2): `{ member: expr }` — exactly one member, named, with a value exactly of the member's type (literals fit per §8.6). The initializer defines every byte of the union's storage: the member's bytes at offset 0, and 0 for the remaining bytes, for locals and in the image alike; this written-as-0 rule is part of the explicit initializer's defined effect, the same discipline as composite padding (§4.6), never a default value. A union literal is allowed only as the initializer of a union-typed binding (local or global), exactly like array literals (§10) and struct literals (§4.6). The expected type decides the reading of a `{ ... }` literal: full field list for a struct (§4.6), exactly one member for a union.
- A union global's initializer is a constant initializer (§6.3): the member value is a constant. There is no runtime initialization pass; the image holds the member's bytes at offset 0 and 0 for every remaining byte of the union's size.
- Rejected programs (each a compile error), by class. Declaration: an empty union, a trailing comma, a duplicate union name in the flat namespace, a duplicate member name, a recursive value chain, a composite layout overflow (§4.6: a size or field offset beyond the u32 offset range). Literal: zero members, two or more members, an unknown member name, a member value of the wrong type, a union literal outside a union-typed initializer. Access and copy: an unknown member in access or assignment, member syntax on a non-union expression, `.m` on a union pointer without an explicit dereference, whole-union assignment, argument passing or return.

## 5. Variables and bindings

- Local binding: `let name: T = expr;` (immutable) or `let mut name: T = expr;` (mutable). The type annotation and the initializer are both mandatory. The initializer's type must be exactly T (literal fit per §8.6 applies). A struct-typed binding takes a struct literal (§4.6); a union-typed binding takes a union literal (§4.7); an array-typed binding takes an array literal (§10).
- An immutable binding can never be assigned after initialization. Assignment (§7.2) is allowed only to `mut` locals, `mut` globals, and through pointers.
- Scope: from the declaration to the end of the enclosing block.
- No shadowing: inside one function all local names — parameters included — are unique. Redeclaration in any nested block is a compile error.
- Parameters are immutable bindings; `mut` on a parameter does not exist.
- Globals use the same syntax at top level. The initializer must be a constant initializer (§6.3): computed at compile time, stored as initialized data. There is no zero-fill, no BSS, no default values, no runtime initialization pass.
- Unused bindings are allowed; v0.1 defines no warnings.

## 6. Functions

### 6.1 Definition

`fn name(p0: T0, p1: T1) -> R { ... }`. The parameter list may be empty. Omitting `-> R` makes the function void. A body is a block of statements (§7).

### 6.2 Return

- `return expr;` in a value-returning function, with expr type exactly R; `return;` in a void function. The other form is a compile error in each case.
- Body termination (checked by the compiler, purely structural): a block is terminated if its last statement is a `return`, or an `if` statement with an `else` where both blocks are terminated. A function body must be terminated. A `while` never terminates a body. There is no reachability analysis; unreachable code is allowed.
- Reaching the closing brace of a terminated body is impossible; there is no implicit return anywhere.

### 6.3 Constant initializer (globals)

An expression built only from: integer literals, `true`/`false`, unary `-` and `~`, parentheses, binary `+ - * / % << >> & | ^`, `as` casts, array literals of constant initializers, struct literals (§4.6) whose every field value is a constant initializer, and union literals (§4.7) whose single member value is a constant initializer. It is evaluated at compile time in unbounded integer arithmetic; each `as` applies the §8.7 rule; division or modulo by zero and a negative shift count are compile errors. The result must fit the declared global type; an array global requires exactly N constant elements of its element type; a struct global requires exactly its fields, in declaration order, each a constant of the field's type; a union global requires exactly one member, by name, a constant of the member's type.

### 6.4 Calls

`name(expr0, expr1)`. Argument types must exactly match parameter types (literals fit per §8.6). Arguments evaluate left to right (§8.3). Only top-level function names are callable; functions are not values.

### 6.5 Call statement

`name(expr, ...);` used as a statement. A returned value, if any, is discarded. A void function can appear only as a call statement, never inside an expression.

### 6.6 Recursion

Allowed by name, including mutual recursion; no syntax is involved.

## 7. Statements

The complete statement set: `let`, assignment, `if`, `while`, `return`, `break`, `continue`, call statement. There are no expression statements, no bare blocks, no labels.

### 7.1 if

`if cond { ... } else { ... }`. `else` is optional and must be followed by a block. `cond` must be bool. Braces are always mandatory. There is no `else if`; write a nested `if` inside the `else` block.

### 7.2 Assignment

`lvalue = expr;`. Lvalue forms: a variable name, `*p`, `a[i]`, `x.f`, and compositions with explicit parentheses (`**p`, `(*p)[i]`, `*a[i]`, `a[i][j]`, `(*p).f`, `a[i].f`, `x.f.g`, `x.f[i]`, `*x.f`; grammar §12.2, rule `lvalue`). A field target assigns exactly that field, never the whole composite (§4.6, §4.7). The lvalue type must be exactly the expr type. Assignment is a statement, not an expression: it yields no value and cannot chain.

### 7.3 while

`while cond { ... }`. `cond` must be bool; braces mandatory. `break` exits the innermost `while`; `continue` jumps to its condition. Both are compile errors outside a loop.

### 7.4 return

See §6.2.

## 8. Expressions and operators

### 8.1 Precedence (highest first)

| level | construct | associativity |
|---|---|---|
| 1 | postfix: `e[i]`, `f(args)`, `x.f` | left |
| 2 | prefix unary: `- ~ ! * &` | — |
| 3 | cast: `e as T` | left (chains) |
| 4 | `* / %` | left |
| 5 | `+ -` | left |
| 6 | `<< >>` | left |
| 7 | `< <= > >=` | left |
| 8 | `== !=` | left |
| 9 | `&` | left |
| 10 | `^` | left |
| 11 | `\|` | left |

`as` binds tighter than every binary operator and looser than prefix unary. `&`, `^`, `|` sit below the comparisons, so combined conditions must be parenthesized: `(a < b) & (c < d)`. This table is the complete precedence story; there is no other rule.

### 8.2 Typing of every operator

- `+ - * / %`: two operands of the same integer type; result is that type. Not defined for bool or pointers.
- `& | ^`: two operands of the same type, integer or bool; result is that type. On integers: bitwise. On bool: logical, eager (§8.4).
- `<< >>`: two operands of the same integer type; result is that type.
- `< <= > >=`: two integer operands of the same type; result bool.
- `== !=`: two operands of the same type — both integer, both bool, or both pointer with the same pointee type; result bool. On bool the raw bytes are compared (§4.2).
- Unary `-`: signed integer only. Unary `~`: any integer, bitwise complement. Unary `!`: bool only, negation per §4.2. Unary `*`: pointer only, result is the pointee type. Unary `&`: lvalue only, result is `*T` for an operand of type T; applied to an array `a` it gives `*[N]T`.
- `e[i]`: e is an array-typed expression; i is exactly u64 (an integer literal fits per §8.6); result is the element type. No bounds check (§8.5).
- `x.f`: x is a struct-typed (§4.6) or union-typed (§4.7) expression; f names a field of that struct or a member of that union; result is the field's or member's type. No implicit dereference: through a pointer write `(*p).f`; `p.f` on a pointer is a compile error.
- `f(args)`: §6.4.
- Mixing bool with integers in any operator, assignment, argument, return or condition is a compile error. There is no truthiness: test integers with an explicit comparison (`x != 0`).

### 8.3 Evaluation order

Defined, always left to right. Binary operator: left operand, then right. Assignment: the right side, then the store. Call: arguments left to right. No operator skips, reorders, or short-circuits its operands.

### 8.4 No short-circuit

`&` and `|` on bool always evaluate both operands. Guarded access is written with nested ifs:

```text
if p == (0 as *u8) {
    return -1;
} else {
    if *p == wanted {
        return 1;
    }
}
return 0;
```

### 8.5 Defined behavior (no undefined behavior)

The complete list of runtime edge rules; everything else is mathematically defined.

- Integer arithmetic, unary minus and casts wrap modulo 2^width (two's-complement wraparound). Overflow never traps.
- Shift counts are taken modulo the operand width: `x << 40` on a u32 shifts by 8. This is the x86_64 `shl`/`shr` behavior.
- `/` or `%` with a zero divisor, and `i64 minimum / -1`, raise the x86_64 `#DE` hardware fault. Division truncates toward zero; `%` takes the sign of the dividend (`idiv`).
- Dereferencing an invalid pointer faults via the platform. Indexing is unchecked; an out-of-range index corrupts memory.
- Unaligned access through pointers is allowed; the language enforces no alignment.

### 8.6 Integer literal typing

The only context-driven typing rule. It applies to literal constants, never to typed values.

- L1 Fit: in a position with an expected type T — initializer, assignment right side, argument, return value, array index — a literal must fit T and takes type T; otherwise compile error.
- L2 Neighbor: in a binary operator, if one operand is a typed expression, a literal operand takes that operand's type (must fit).
- L3 Constant folding: a subexpression containing only literals, unary `-`/`~`, the constant operators `+ - * / % << >> & | ^`, parentheses and `as` casts is evaluated in unbounded integers (each `as` applies §8.7) and must fit the expected type of the whole subexpression; with no expected type it is i64 and must fit.
- L4 Default: a literal with no expected type and no typed neighbor is i64.
- A `-` immediately before an integer literal forms a negative constant; the negated value must fit. This is the only way to write the i64 minimum.

### 8.7 Casts: `expr as T`

- Allowed: T integer or pointer; expr integer or pointer. bool never participates in casts.
- One rule: interpret the source value as an unbounded signed integer; the result is that value modulo 2^width(T), stored in T. A pointer has width 64. Widening from a signed type sign-extends, from an unsigned type zero-extends; narrowing keeps the low bits; integer to pointer takes the value mod 2^64; pointer to integer takes the address; pointer to pointer keeps the bits.
- Examples:

| expression | result on x86_64 |
|---|---|
| `300 as u8` | 44 |
| `-1 as u8` | 255 |
| `-1 as i16` | -1 |
| `65535 as i16` | -1 |
| `0xB8000 as *u8` | pointer to address 0xB8000 |
| `p as u64`, p: *u8 | the address as an integer |
| `x as u64 as *u8` | chained casts, left to right |

- These are the only conversions in the language. Typed values never convert implicitly anywhere (§11).

### 8.8 `size_of(T)` — compile-time byte size of a type (v0.4)

- Syntax: `size_of(T)` — the name `size_of`, then `(`, then exactly one type T (§4), then `)`. It is written like a call but is not one (§6.4): `size_of` is a construct of the language, not a function, and functions are not values. `size_of` is not a keyword and §3.3 is unchanged; the name is reserved for this construct and cannot be used as an identifier — not as a function, local, parameter, global, struct field or union member name (§3.2). Any such use is a compile error.
- Parsing: after `size_of(` the parser expects a type, exactly like the type positions after `:`, `->` and `as` (§12.3): it reads one `type` (§12.2), then `)`. An identifier in this position names a struct or union type (§12.3), never a variable or parameter. This is the one grammar addition of v0.4; it adds no token and no keyword (§3). `size_of()` and `size_of(Point, Cell)` are syntax errors: the argument list is exactly one type.
- Result: the value of `size_of(T)` is the byte size of the type T, a compile-time constant; its type is u64, exactly, everywhere. The value follows §4 and nothing else: a primitive — its byte width from the §4.1 table, with `size_of(bool)` = 1 (§4.2); a pointer `*T` — 8 for every T, including pointer-to-pointer (`**T` is `*` applied to `*T`, §4.3); an array `[N]T` — N · size_of(T), elements contiguous with no padding between them (§4.4); a struct S — its size per §4.6, the final field offset rounded up to the struct's alignment, padding bytes included; a union U — its size per §4.7, the largest member size rounded up to the union's alignment, padding bytes included. §4.4 and §4.6 write this value as `size(T)` in prose; the expression form is the `size_of(T)` defined here. The value is a property of the type alone: the same T has the same size everywhere in the program (types are global, §2, §4.6, §4.7).
- Evaluation: the checker computes the value from the layout rules of §4 at compile time; no runtime code exists for it and nothing is evaluated at run time (§8.3 does not apply — there are no operands to order). Wherever the form appears it is the u64 constant with that value; for constant folding (§8.6 L3) a `size_of(T)` form counts as one more constant leaf, so an expression built from `size_of` forms, literals, unary `-`/`~`, the constant operators and `as` casts folds to a single u64 constant.
- Typing: the result is an ordinary u64-typed expression; every §8.2 rule applies to it unchanged. `n * size_of(Expr)` requires n: u64; a literal operand takes its type by L2 (§8.6); `size_of(S) as u32` follows §8.7. It is not a literal: the fit rules of §8.6 do not retype it, and assigning it to a non-u64 binding (`let m: u32 = size_of(u8);`) is a type error. It is a primary expression (§8.1 level 1): no new operator, no new precedence.
- Where it may be used: anywhere in a function body an expression may be written — a local initializer, an assignment right side, a call argument, a return value, an array index (§8.2 `e[i]`), an array-literal element (§10), an operand of any operator that accepts u64, and a condition through a comparison (§7.1). Where it may not be used: as a statement by itself — `size_of(S);` is rejected (§7: no expression statements); in a constant initializer — the §6.3 list is closed, so globals cannot use it; in a type — an array bound stays an integer literal (§4.4).
- Rejected programs (each a compile error), by class. Form: zero or more than one argument, an argument that cannot start a type (`size_of(0)`). Name: an unknown name in type position (`size_of(Nosuch)`; for a local n, `size_of(n)` is this error — write the type, the argument is never read as a value); any use of `size_of` as an identifier (§3.2). Position: a size_of form in statement position (§7); a size_of form in a constant initializer (§6.3) or in a type (§4.4). Type: the u64 result assigned, passed, returned or compared where another type is required (no conversion, §11.1).
- Examples (each value follows §4; the struct and union values match the examples of §4.6, §4.7 and §15):

| expression | value |
|---|---|
| `size_of(bool)`, `size_of(u8)`, `size_of(i8)` | 1 |
| `size_of(u16)`, `size_of(i16)` | 2 |
| `size_of(u32)`, `size_of(i32)` | 4 |
| `size_of(u64)`, `size_of(i64)`, `size_of(*u8)`, `size_of(**u8)`, `size_of(*Point)` | 8 |
| `size_of([4]u8)` | 4 |
| `size_of([2][3]u8)` | 6 |
| `size_of([10]Point)` with `struct Point { x: u32, y: u32 }` (§15) | 80 |
| `size_of(S)` with the §4.6 struct `S { a: u8, b: u32, c: u16 }` | 12 |
| `size_of(Outer)` with the §15 declarations of `Inner` and `Outer` | 40 |
| `size_of(V)` with the §4.7 union `V { a: [3]u8, b: u16 }` | 4 |
| `size_of(Cell)` with the §15 union `Cell { whole: u64, byte: u8, halves: [2]u32 }` | 8 |

```text
// Arena-style sizing with size_of: strides come from the types themselves.
struct Entry { kind: u8, value: u64 }        // kind@0, value@8; alignment 8; size 16

fn entries_bytes(n: u64) -> u64 {
    let stride: u64 = size_of(Entry);        // the u64 constant, computed by the checker
    return n * stride;                       // stride from the type, not a hand-kept constant
}

fn round_up8(n: u64) -> u64 {                // the multiple-of-8 stride check (selfhosting.md §3 A3)
    if n % 8 == 0 {
        return n;
    }
    return n + (8 - n % 8);
}
```

## 9. Pointers

- `*T` is the only pointer form: no const/mut variants, no references, no function pointers.
- No null literal: write `0 as *T`; test with `p == (0 as *T)`.
- No pointer arithmetic: `p + 1` is a type error. Compute the address in u64 and cast: `(p as u64 + 8) as *T`.
- No implicit dereference: indexing through a pointer to array is written `(*p)[i]`.
- Dereference reads and writes raw memory, unchecked (§8.5). Pointers to dead locals are possible; memory safety is the programmer's job by design.

## 10. Arrays

- `[N]T` is plain contiguous storage (§4.4), created with an array literal: `let a: [N]T = [e0, e1];` — exactly N elements, each exactly T (literals fit per §8.6). Elements may be of any type, including struct types (§4.6) and union types (§4.7); a struct element is written as a struct literal `{ field: expr, ... }`, a union element as a union literal `{ member: expr }`.
- An array literal is allowed only as the initializer of an array-typed binding.
- Element access `a[i]` and element assignment: i is exactly u64, unchecked (§8.5).
- Arrays are storage, not values: they cannot be assigned, passed as arguments, or returned. Pass a pointer instead: `&a` is `*[N]T`, `&a[i]` is `*T`; index through it as `(*pa)[i]`. There is no decay.
- No `.len`, no bounds queries, no slices (§13).

## 11. Zero implicit behavior — binding checklist

Every line is a compiler guarantee; a program relying on anything else is rejected.

1. No implicit conversions — only `as` converts, only where §8.7 allows; typed values never convert in assignments, arguments, returns, comparisons, operators or indices.
2. No implicit initialization — every binding has a mandatory explicit initializer; globals are compile-time data; no zero-fill, no default values (composite padding and the unwritten bytes of a union initializer are written 0 as part of that initializer's defined effect — §4.6, §4.7).
3. No implicit dereference or address-of — `*` and `&` are always written.
4. No truthiness — conditions are bool, exactly.
5. No implicit return — every function body is explicitly terminated (§6.2).
6. No inference — every binding and signature is fully annotated; literal constants follow the defined fit rules of §8.6 and never retype typed values.
7. No overloading — every name and operator has exactly one meaning.
8. No hidden control flow — operators never branch (§8.3, §8.4); control flow is only `if`/`while`/`break`/`continue`/`return`.
9. No unspecified or undefined core behavior — §8.5 lists every runtime edge rule.

## 12. EBNF grammar

Notation: `=` defines, `;` ends a rule, `|` alternates, `{ }` zero-or-more, `[ ]` optional, `( )` grouping, `"..."` terminal, `(* ... *)` comment, `"a".."z"` inclusive character range.

### 12.1 Lexical grammar

```ebnf
(* ---------- lexical ---------- *)
source            = { whitespace | comment | token } ;
whitespace        = " " | "\t" | "\r" | "\n" ;
comment           = "//" { comment_char } ;
comment_char      = ascii_byte - "\n" ;
ascii_byte        = (* any byte 0x00..0x7F *) ;

token             = keyword | primitive_type_name | identifier | integer_literal | symbol ;

keyword           = "as" | "break" | "continue" | "else" | "false" | "fn" | "if"
                  | "let" | "mut" | "return" | "struct" | "true" | "union" | "while" ;
primitive_type_name
                  = "bool" | "i8" | "i16" | "i32" | "i64"
                  | "u8" | "u16" | "u32" | "u64" ;
identifier        = ident_start { ident_char } ;
ident_start       = "A".."Z" | "a".."z" | "_" ;
ident_char        = ident_start | "0".."9" ;

integer_literal   = decimal_literal | hex_literal | binary_literal ;
decimal_literal   = decimal_digit { decimal_digit } ;
hex_literal       = "0x" hex_digit { hex_digit } ;
binary_literal    = "0b" binary_digit { binary_digit } ;
decimal_digit     = "0".."9" ;
hex_digit         = decimal_digit | "a".."f" | "A".."F" ;
binary_digit      = "0" | "1" ;

symbol            = "(" | ")" | "{" | "}" | "[" | "]" | "," | ";" | ":"
                  | "." | "->" | "=" | "==" | "!=" | "<" | "<=" | ">" | ">="
                  | "+" | "-" | "*" | "/" | "%" | "<<" | ">>"
                  | "&" | "|" | "^" | "~" | "!" ;
```

### 12.2 Syntactic grammar

```ebnf
(* ---------- syntactic ---------- *)
program           = { top_level_item } ;
top_level_item    = function_definition | global_let | struct_decl | union_decl ;

function_definition
                  = "fn" identifier "(" [ parameter_list ] ")"
                    [ return_clause ] block ;
parameter_list    = parameter { "," parameter } ;
parameter         = identifier ":" type ;
return_clause     = "->" type ;

struct_decl       = "struct" identifier "{" field_list "}" ;
field_list        = field { "," field } ;
field             = identifier ":" type ;

union_decl        = "union" identifier "{" field_list "}" ;

global_let        = "let" [ "mut" ] identifier ":" type "=" const_initializer ";" ;
const_initializer = const_expression | const_array | const_struct ;
const_array       = "[" const_initializer { "," const_initializer } "]" ;
const_struct      = "{" field_init { "," field_init } "}" ;
field_init        = identifier ":" const_initializer ;
(* const_expression is an `expression` (below) restricted to: integer_literal,
   boolean_literal, unary "-" and "~", parentheses, the binary operators
   "+ - * / % << >> & | ^", and "as" casts. No identifiers, calls, indexing,
   field access, deref or address-of. Evaluated at compile time (Section 6.3). *)
const_expression  = expression ;

block             = "{" { statement } "}" ;
statement         = let_statement | assignment | if_statement | while_statement
                  | return_statement | break_statement | continue_statement
                  | call_statement ;
let_statement     = "let" [ "mut" ] identifier ":" type "=" expression ";" ;
assignment        = lvalue "=" expression ";" ;
if_statement      = "if" expression block [ "else" block ] ;
while_statement   = "while" expression block ;
return_statement  = "return" [ expression ] ";" ;
break_statement   = "break" ";" ;
continue_statement= "continue" ";" ;
call_statement    = identifier "(" [ argument_list ] ")" ";" ;
argument_list     = expression { "," expression } ;

lvalue            = "*" lvalue | lvalue_base { index_suffix | field_suffix } ;
lvalue_base       = identifier | "(" lvalue ")" ;
index_suffix      = "[" expression "]" ;
field_suffix      = "." identifier ;

expression        = bitwise_or ;
bitwise_or        = bitwise_xor { "|" bitwise_xor } ;
bitwise_xor       = bitwise_and { "^" bitwise_and } ;
bitwise_and       = equality { "&" equality } ;
equality          = relational { ( "==" | "!=" ) relational } ;
relational        = shift { ( "<" | "<=" | ">" | ">=" ) shift } ;
shift             = additive { ( "<<" | ">>" ) additive } ;
additive          = multiplicative { ( "+" | "-" ) multiplicative } ;
multiplicative    = cast { ( "*" | "/" | "%" ) cast } ;
cast              = unary { "as" type } ;
unary             = unary_operator unary | postfix ;
unary_operator    = "-" | "~" | "!" | "*" | "&" ;
postfix           = primary { index_suffix | call_suffix | field_suffix } ;
call_suffix       = "(" [ argument_list ] ")" ;
primary           = identifier | integer_literal | boolean_literal
                  | array_literal | struct_literal | parenthesized ;
boolean_literal   = "true" | "false" ;
array_literal     = "[" expression { "," expression } "]" ;
struct_literal    = "{" [ field_init_list ] "}" ;
field_init_list   = field_init { "," field_init } ;
parenthesized     = "(" expression ")" ;

type              = { "*" } type_body ;
type_body         = primitive_type_name | array_type | named_type ;
array_type        = "[" integer_literal "]" type ;
named_type        = identifier ;
```

### 12.3 Parser notes

- The grammar is LL: plain recursive descent works; each rule maps to one function; the §8.1 ladder is encoded by the expression rules.
- Statement dispatch on one lookahead token: `let if while return break continue` start their statements; an identifier followed by `(` is a call statement; an identifier followed by anything else, or a leading `*` or `(` (as in `(*p)[i] = ...`), starts an assignment; anything else is an error.
- `*`, `&`, `-` are prefix unary in expressions; `*` is also a type prefix; position decides (after `:`, `->` and `as` a type is expected). The same rule makes an identifier after `:`, `->` or `as` a named struct or union type (§4.6, §4.7); a named type is the identifier's struct or union, checked by the checker.
- The struct literal `{ ... }` is a primary and starts with `{`, which cannot start any other expression and never follows an expression inside one: the `{` of a block (`if`/`while` body) is never ambiguous with a literal, because a literal appears only where an expression starts. An empty struct literal parses (`{ }`) and is rejected by the checker with its field count, exactly like a wrong field count; a union-typed position reads the same literal form as a union literal and rejects every member count but one (§4.7). An empty array literal `[]` is a grammar error, as in v0.1.
- The grammar deliberately accepts some forms the checker rejects (calling a variable, casting to an array, bool or struct, indexing a non-array, wrong struct or union literal members). The checker rules are §5–§10; the grammar is complete for lexing and parsing, the type system is specified in prose.

## 13. Out of scope for v0.1

Permanently excluded (PROJECT.md): FFI and C interop, inline or external assembly, bindings to other languages, third-party dependencies, implicit conversions in any form.

Deferred (may be proposed later, one construct at a time, each justified against priorities 1–3):

- Types: usize/isize, floating point, char, strings and string literals, enum/named variants and type aliases, slices, function pointers, tuples.
- Conversions: casts to or from bool, any new implicit conversion.
- Control flow: `else if`, `for` and `do-while` loops, goto and labels, `switch`/`match`, expression statements, bare blocks, labeled `break`/`continue`.
- Operators: `&&` and `||` (short-circuit forms), compound assignment (`+=` and friends), `++`/`--`, operator overloading, user-defined operators.
- Functions: overloading, default/named/variadic parameters, multiple return values, closures, first-class functions, attributes, macros.
- Memory: volatile and atomic operations, memory-ordering control, alignment control, allocators, bounds checking modes.
- Organization: modules, imports, namespaces, separate compilation units, headers.
- Misc: `const` items (immutable globals cover constants), `sizeof`/`typeof`, generics, reflection, exceptions/panics/unwinding, defer/RAII, trailing commas, underscore separators, literal suffixes, octal literals, block comments, non-ASCII source, type inference, shadowing, deferred or uninitialized declarations, a null literal, `.len`, array assignment/passing/return, pointer arithmetic, pointer subtraction and ordering.

Record of the §13 checks for the accepted additions (one construct per revision, each its own design task, each justified against priorities 1–3 in §14): v0.2 `struct` — addition A1 (docs/selfhosting.md §3), accepted as decision D1, specced by T21. v0.3 `union` — addition A2 (docs/selfhosting.md §3: untagged, size = largest member, alignment = max member alignment, no tag, no checking, the tag discipline beside the union), accepted as decision D2; the exact syntax was deferred to this design task by D7 and is fixed by §4.7; specced by T23. v0.4 `size_of` — addition A3 (docs/selfhosting.md §3: a compile-time constant for any type, result u64, no runtime code; the priority argument stands in selfhosting.md §3 and decision D3), accepted as decision D3; the exact syntax was deferred to this design task by D7 and is fixed by §8.8 (`size_of(T)`, the call form, the name reserved); specced by T27. A4 `builtin fn` remains a future addition under this rule; with this revision `sizeof` leaves the §13 deferred Misc list (superseded by §8.8; `typeof` stays deferred); no other deferred item is affected by this revision.

## 14. Rationale (priorities 1–3)

Every included construct, against P1 memory, P2 speed, P3 explicitness.

| construct | decision | justification |
|---|---|---|
| integer types | 8 fixed-width primitives only | P1 exact storage; P2 native register arithmetic; P3 width visible at every use |
| bool | distinct 1-byte type | P1 one byte; P3 conditions type-checked, no truthiness |
| pointers | single raw `*T`, unchecked | P1 8 bytes, zero metadata; P2 no checks; P3 deref and address-of always explicit |
| arrays | `[N]T`, no header, no decay | P1 exactly N·size(T); P2 direct indexing; P3 `&` required to make a pointer |
| struct | one form, fixed natural layout, storage semantics | P1 offsets are compile-time constants, no tags or metadata; P2 field access is one base+offset load/store, no ABI change; P3 full explicit initializers, no implicit deref (`(*p).f`, no `->`), composites never copy implicitly |
| union | one form, untagged, members overlap at offset 0, largest-member size | P1 variant payloads overlap instead of stacking, node records keep their designed sizes (selfhosting.md §3 A2); P2 member access is one offset-0 load/store, no tag check, no discrimination code; P3 no hidden behavior — the tag stays an explicit field beside the union, every byte of the initializer's effect is defined |
| initialization | mandatory initializer, no zero-fill | P1 no init code; P2 no hidden startup work; P3 no implicit init |
| mutability | immutable `let`, explicit `mut` | P3 mutability visible at declaration; zero runtime cost |
| casts | one `as`, one modular rule | P3 single defined rule, no UB; P2 maps to mov/movsx/movzx |
| arithmetic | two's-complement wraparound | P2 hardware-native, no traps or checks; P3 fully defined |
| shifts | count modulo width | P2 hardware-native; P3 defined |
| bool logic | eager `&`, `^`, `\|` on bool, no `&&`/`\|\|` | P3 operators never branch; P2 no hidden control flow in codegen; one regular operator set |
| control flow | if/while/break/continue/return, mandatory braces | P3 no dangling-else, no hidden exits; minimal grammar |
| functions | one form, immutable params, no overloading | P3 one meaning per name; small regular shape for AI authors |
| termination | structural return rule (§6.2) | P3 no implicit return; P2 trivial compile-time check |
| globals | constant initializers only | P3 no runtime init phase; P1/P2 data ready in the image |
| namespace | flat, order-independent, two-pass | P3 no headers or prototypes to keep in sync; P2 resolution cost trivial |
| indexing | u64 index, unchecked | P3 access width explicit; P2 native 64-bit addressing, no checks |
| literals | fit-to-context constants (§8.6) | P3 typed values never convert; avoids cast noise; zero runtime cost |
| comments | `//` only | minimal lexer surface |
| identifiers | ASCII rule, 23 reserved words | predictable lexing; small regular set |

## 15. Annotated example program

Every v0.1 construct appears at least once, plus the one v0.2 addition (struct, §4.6) and the one v0.3 addition (union, §4.7). The program parses and type-checks under this document.

```pomeha
// ============================================================
// pomeha v0.3 - annotated example: every construct, one file.
// ============================================================

// ---- globals: "let" at top level, constant initializer only ----

// Immutable global pointer: hex literal, explicit int -> pointer cast.
let FB: *u8 = 0xB8000 as *u8;

// Mutable global: initializer mandatory, no zero-fill.
let mut POKED: u64 = 0;

// Immutable global array: array literal, exactly 4 elements of u8.
let MASK: [4]u8 = [1, 2, 4, 8];

// Array of arrays with nested array literals.
let GRID: [2][3]u8 = [[1, 2, 3], [4, 5, 6]];

// ---- structs: named composite records (v0.2 §4.6) ----

// Declaration: comma-separated fields, at least one, no trailing comma.
struct Point { x: u32, y: u32 }

// Padding is deterministic: a@0, b@4, c@8; alignment 4; size 12.
struct Padded { a: u8, b: u32, c: u16 }

// Nested composites, array fields, self-reference through a pointer.
struct Inner { v: u64 }
struct Outer { tag: u8, in: Inner, rows: [2]Inner, next: *Outer }

// Immutable global struct: constant field values in declaration order.
let ORIGIN: Point = { x: 0, y: 0 };

// Mutable global struct: fields are assigned individually.
let mut CURSOR: Point = { x: 1, y: 2 };

// Immutable struct with interior padding bytes (a@0, b@4, c@8).
let PAD: Padded = { a: 7, b: 9, c: 11 };

// ---- unions: untagged variant storage (v0.3 §4.7) ----

// Declaration: comma-separated members, at least one, no trailing comma.
// All members overlap at offset 0: largest member u64; alignment 8; size 8.
union Cell { whole: u64, byte: u8, halves: [2]u32 }

// Immutable global union: exactly one member named; the remaining bytes
// of the union's storage are written 0 (bytes 1..7 here).
let SEED: Cell = { byte: 7 };

// ---- functions ----

// Void function: no "->" clause; body ends with a bare "return;".
// Parameters are immutable and always annotated.
fn poke(addr: u64, byte: u8) {
    let p: *u8 = addr as *u8;   // int -> pointer cast (value mod 2^64)
    *p = byte;                  // deref as assignment target
    return;
}

// Pointer to pointer: a "**u8" parameter, double deref writes the u8.
fn clear_slot(slot: **u8) {
    **slot = 0;
    return;
}

// Counts set bits.
fn bit_count(x: u32) -> u32 {
    let mut n: u32 = 0;
    let mut v: u32 = x;
    while v != 0 {              // condition must be bool
        n = n + (v & 1);        // & on integers: bitwise AND
        v = v >> 1;             // shift right, count mod 32
    }
    return n;
}

// Signed ops: ~ ^ << on i16, eager | on bool, parens around comparisons.
fn scramble(x: i16) -> i16 {
    let a: i16 = ~x;                    // bitwise NOT, same width
    let b: i16 = x ^ 0x00FF;            // xor with a hex literal
    let c: i16 = x << 2;                // shift left, count mod 16
    let d: bool = (a < 0) | (b > 0);    // eager |, no short-circuit
    if d {
        return c;
    }
    return a - b + c;                   // binary - and +, left-associative
}

// Truncating signed division: % takes the sign of the dividend.
fn divmod(x: i32, y: i32) -> i32 {
    let q: i32 = x / y;         // divisor 0 raises #DE (defined, x86_64)
    let r: i32 = x % y;
    return q + r;
}

// Relational operators with negative literal constants.
fn clamp(x: i32) -> i32 {
    if x <= -10 {
        return -10;
    }
    if x >= 10 {
        return 10;
    }
    return x;
}

// Narrowing and widening casts; all wrapping is mod 2^width.
fn cast_demo(w: u32) -> u8 {
    let small: u8 = w as u8;    // 70000 becomes 112 (mod 256)
    let wide: i64 = w as i64;   // widening keeps the value
    let back: u8 = wide as u8;  // narrowing keeps the low 8 bits
    let mid: u16 = w as u16;    // mod 65536
    let neg: i64 = -1;          // unary minus on a literal
    let tiny: i8 = -128;        // minimum of i8
    let lo: u8 = 0b11110000;    // binary literal
    return small + back + neg as u8 + mid as u8 + tiny as u8 + lo;
}

// Loop with break and continue; indexing through a pointer to array.
fn sum_row(row: *[4]u8) -> u32 {
    let mut total: u32 = 0;
    let mut i: u64 = 0;
    while i < 4 {
        if i == 1 {
            i = i + 1;
            continue;                    // skip element 1
        }
        if i == 3 {
            break;                       // leave the loop
        }
        total = total + ((*row)[i] as u32);   // (*p)[i]: explicit deref
        i = i + 1;
    }
    return total;
}

// ---- entry point ----

// Exactly one main, exactly this signature; the i32 result is the exit code.
fn main() -> i32 {
    let mut cursor: *u8 = 0 as *u8;     // no null literal: cast from 0
    if cursor == (0 as *u8) {           // pointer equality, same pointee
        cursor = FB;                    // read an immutable global
    }
    *cursor = 0x2A;                     // raw store through the pointer

    poke(FB as u64 + 1, 0x41);          // call statement: result discarded
    POKED = POKED + 1;                  // mutable global assignment

    let cell: u8 = 9;
    let p: *u8 = &cell;                 // address-of a local
    clear_slot(&p);                     // &p is **u8; cell is 0 afterwards

    let n: u32 = bit_count(0xF0F0);     // 8 set bits; literal fits u32
    let s: u32 = sum_row(&MASK);        // &MASK is *[4]u8
    let g: u8 = GRID[0][2];             // indexes are u64 (literals fit)
    let c: i32 = clamp(-25);            // -10
    let cd: u8 = cast_demo(70000);

    // v0.2 struct (§4.6): full explicit initializer, field access, (*p).f.
    let pt: Point = { x: 3, y: 4 };     // every field, declaration order
    let pp: *Point = &pt;               // &pt is *Point; &pt.x would be *u32
    CURSOR.x = pt.x + ORIGIN.x;         // field store through a mut binding
    (*pp).y = 5;                        // explicit deref; there is no '->'
    let t: u8 = PAD.a;                  // field read of an immutable global
    let mut o: Outer = { tag: 1, in: { v: 2 }, rows: [{ v: 3 }, { v: 4 }],
                         next: 0 as *Outer };   // nested literals, no zero-fill
    o.next = &o;                        // self-reference through a pointer
    o.rows[0].v = o.in.v;               // field chain over an array field

    // v0.3 union (§4.7): one-member initializer, raw member views, (*p).m.
    let mut u: Cell = { byte: 7 };      // one member; bytes 1..7 are written 0
    let uw: u64 = u.whole;              // same bytes, other member: 7
    u.halves[0] = 9;                    // member store through a mut binding
    let pu: *Cell = &u;                 // &u is *Cell
    (*pu).whole = 0x100000009;          // store through an explicit deref
    let sv: u32 = SEED.halves[0];       // cross-member read of an immutable global

    let mut ok: bool = true;
    while ok {                          // while over a bool binding
        ok = false;                     // runs exactly once
    }

    // Eager &, ! on bool; parentheses are mandatory around comparisons.
    let flags_ok: bool = (n == 8) & (s == 5) & (c == -10) & !(g != 3)
                       & (uw == 7) & (sv == 7) & (u.whole == 0x100000009);

    if flags_ok {
        return 0;
    } else {
        return 1;
    }
}
```
