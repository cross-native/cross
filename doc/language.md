# The Cross language

Cross keeps C99's statements, expressions, declarators, and preprocessor, and
changes the parts that C leaves implicit: type widths, linkage, parameter
dataflow, evaluation order, ABIs, and every compiler-provided facility. This
guide assumes knowledge of C and describes the differences; the language
specification, [spec.md](spec.md), is the complete reference.

A Cross program gets no library, runtime, startup code, or entry point. The
compiler introduces no undefined symbol for an operation. When the machine
lacks an instruction, several expressions and even several functions can
call one private routine in the same object. This can use stack space, add
a return address and show a symbol in a debugger. A `naked` function never
makes such a call. See [shared operations](targets.md#shared-operations).

## Lexical structure

Source files are UTF-8 and use the `.x` extension. Comments, identifiers
(ASCII only), and punctuation follow C. As in C23, two consecutive `[` tokens
open an attribute specifier where one may appear and are an error elsewhere,
so `a[b[i]]` closes two subscripts. Compiler-provided names live under
`$::`, such as `$::alignof` or `$::_add`; no other identifier contains `$`,
and no identifier is reserved for its leading underscores.

The keywords are:

```text
bool break case const continue default do else enum f32 f64 f80 f128 for fptr
global goto i8 i16 i32 i64 i128 if in inline inout iptr label namespace out
register restrict return sizeof stack static struct switch syntax typedef typeof
u8 u16 u32 u64 union u128 uptr using void volatile while
```

A keyword cannot name anything a program declares, and neither can `_`,
which discards an `out` argument. `int`, `char`, `long`, `float`, `double`,
`extern`, and `auto` are ordinary identifiers. So are `true` and `false`, but
where a program does not declare them they name constants of type `bool`.

| Literal | Type |
| --- | --- |
| `42` | First of `i32`, `i64`, `i128` that fits. |
| `0xff`, `0b1010`, `017` | First of `i32`, `u32`, `i64`, `u64`, `i128`, `u128` that fits. |
| `4u`, `0xffu` | First of `u32`, `u64`, `u128` that fits. |
| `4u32`, `0iptr`, `255u8` | The suffixed type; the value must fit. |
| `1.5`, `.5`, `1.5f32` | `f64`, or the suffixed `f32`, `f64`, `f80`, `f128`, or `fptr`. |
| `1.5f` | `f32`. |
| `'a'` | `u32`. |
| `"text"` | `const u8[N]`, UTF-8 with a terminating zero. |

Append the type name to a number to give it that type, as in `1u64` or
`0.5f32`. C's suffixes `u` and `f` work too. Those with `l`, such as `ul` and
`ll`, do not exist, because the size of `long` differs between systems.
Strings have no prefix or wide form.

A sign belongs to an exponent after `e` in decimal or `p` in hexadecimal.
In `0x1e+2` the `e` is a digit and the `+` is addition.
A minus sign is an operator, so `-128i8` negates `128i8`, which does not fit;
write `(i8)-128` or `-127i8 - 1i8`.

## Types

| Type | Meaning |
| --- | --- |
| `i8` ... `i128`, `u8` ... `u128` | Two's-complement integers of exactly that width. |
| `iptr`, `uptr` | Pointer-sized integers. `sizeof` yields `uptr`. |
| `f32`, `f64` | IEEE binary32 and binary64. |
| `f80`, `f128` | x87 extended and IEEE binary128, where the target supports them. |
| `fptr` | Pointer-sized floating type (`f32` or `f64`); not a pointer. |
| `bool` | Eight bits holding 0 or 1. Comparisons and `!` produce `bool`. |
| `label` | A code address; see [Labels](#labels-and-computed-goto). |

Pointers, arrays, `struct`, `union`, `enum`, bit-fields, `typedef`, and
`const`/`volatile`/`restrict` work as in C. Integer promotion and the usual
arithmetic conversions follow C's rules applied to exact widths: `bool`, 8-bit,
and 16-bit values promote to `i32`. A value read from a `const` or
`volatile` object has the unqualified type, so it is promoted and passed to a
variadic function like any other value. Signed overflow, division by zero, and
out-of-range shifts are undefined. Floating expressions round to their own
type; there is no excess precision. The selected profile declares which
floating exceptions trap and whether denormal results flush to zero
([models.md](models.md#profiles)). By default the compiler assumes that no
operation raises an enabled trap; `-ffp-exception-behavior=maytrap` or
`[[fp_exceptions(maytrap)]]` on a function never runs one where the source
does not, and `strict` also keeps it where the source runs it, even when its
result is unused ([spec.md](spec.md#types-and-object-model)). Compile-time
evaluation flushes as the profile says and does not evaluate an operation
that would trap.

```x
enum color [[underlying(u8)]] {
    red,
    green = 5,
    blue,
};

struct pixel {
    u16 x;
    u16 y;
    enum color shade;
};

typedef u32 u32x4 [[vector_size(16)]];   // four u32 lanes
```

An enumeration uses `i32` unless `[[underlying(T)]]` selects another integer.
Write an [atomic object](#atomics) as `T [[atomic]]` and an address space
as `T [[address_space(N)]] *`. Records support `[[packed]]`. `[[aligned(N)]]`
raises the alignment of an object, record, or member, and sets the alignment
of a typedef, which may also lower it, as GCC's typedef `aligned` does. A
typedef's request applies to storage of its type: every object, member, array
element, and pointer target of the type has that alignment, and the type's
size rounds up to it. Values of the type convert, compare, and are passed and
returned like the base type, and function types and pointer conversions use
the base type. A dereference through a type whose request lowers its
alignment is unaligned-safe, like a packed member access; a raised request
does not make a dereference assume more alignment. Packing does not lower a
member below the alignment its type requests. A bit-field cannot have such a
type, and a vector's lanes carry no request, although a vector typedef can
request alignment for the whole vector.

```x
typedef u32 line_u32 [[aligned(64)]];   // sizeof and $::alignof are both 64

struct counters {
    line_u32 hits;                      // offset 0
    line_u32 misses;                    // offset 64
};

$::static_assert(sizeof(struct counters) == 128uptr, "one line per counter");
$::static_assert($::offsetof(struct counters, misses) == 64uptr, "second line");

typedef u32 u32_any [[aligned(1)]];     // a u32 at any address

global void put_word(in u8 *bytes, in u32 value) {
    *(u32_any *)(bytes + 1) = value;   // an unaligned store where required
}
```

`$::offsetof(type, member)` is a member's byte offset as a compile-time
`uptr`; the member may be followed by `.member` and `[index]` steps, as in
`$::offsetof(struct frame, lanes[2].low)`. It cannot name a bit-field.

As in C, the last member of a structure may be an array without a bound, whose
elements follow the structure. `sizeof` leaves them out, and copies and
initializers of the structure do not cover them. Such a structure cannot be a
member of another record or an array element:

```x
struct packet {
    u16 kind;
    u16 count;
    u32 words[];
};

global uptr packet_size(in u16 count) {
    return sizeof(struct packet) + count * sizeof(u32);
}

global u32 checksum(in const struct packet *p) {
    u32 sum = p->kind;
    for (u32 i = 0; i < p->count; ++i) sum += p->words[i];
    return sum;
}
```

`[[exhaustive]]` on a structure definition requires every brace initializer of
the structure to initialize each member, by position, by designator, or
through a base (see [Declarations and linkage](#declarations-and-linkage)), so
adding a member finds every initializer to update:

```x
struct version [[exhaustive]] {
    u16 major;
    u16 minor;
};

global struct version current = { .major = 1, .minor = 4 };
// { .major = 2 } is an error: member 'minor' is not named
```

A member with a record or union type and no name embeds that type: an
anonymous definition, as in C11, or a named type, designated by its tag or
typedef name. The members of an embedded record can be used as if they were
declared in the enclosing record, in accesses, initializer designators, and
`$::offsetof`, unless a member at a shallower depth has the same name; two
candidates at the same depth make that access an error. A pointer to the
record converts implicitly to a pointer to an embedded type at any depth, and
an explicit cast converts it back; a null pointer stays null. Embedding adds
no methods or dispatch, and the layout and ABI are those of ordinary members.
An embedded member counts as one member of an `[[exhaustive]]` structure.

```x
struct entity { f32 x; f32 y; };

struct enemy {
    u32 flags;
    struct entity;                // designated `entity`
    struct { u16 hp; u16 mp; };   // anonymous
};

static f32 sum(in const struct entity *e) { return e->x + e->y; }

global f32 update(struct enemy *foe) {
    foe->hp = 3;                                 // promoted from the anonymous member
    struct entity *self = foe;                   // points to foe->entity
    struct enemy *back = (struct enemy *)self;   // back to foe
    return sum(foe) + back->y + foe->entity.x;
}

global struct enemy boss = { .x = 1.0f32, .hp = 50, .flags = 1 };
$::static_assert($::offsetof(struct enemy, y) == 8, "promoted member offset");
```

`[[may_alias]]` exempts a type from the effective-type aliasing rules, which
otherwise follow C: any object may be accessed through `u8` or `i8`, a
member access `p->m` accesses the record `*p` as well as the member, so the
storage must hold a record of that type or of one that may share storage
with it, and a union reinterprets a member that another member stored only
when read through the union. During translation-time evaluation a read
through a pointer to a member must be compatible with the active member,
including after the pointer was saved and another member was written.
Optimization relies on these rules at `-O2`,
`-O3`, `-Os`, and `-Oz`; `-fno-strict-aliasing` turns that off
([invoke.md](invoke.md#optimization)).
Write the attribute after a typedef's name, after a record's tag in its
definition (`struct bits [[may_alias]] { ... }`), or as a qualifier, as in
`u32 [[may_alias]] *`. An explicit cast converts between unrelated pointer
types:

```x
typedef u32 any_u32 [[may_alias]];

u32 float_bits(in f32 value) {
    f32 copy = value;
    return *(any_u32 *)&copy;   // the representation of value
}
```

Use `[[storage]]` on an object definition to provide raw storage for other
types. A plain array, including one of `u8` or `i8`, keeps its declared
effective type. Choose a size and alignment that fit the objects placed
in the storage:

```x
struct entry { u32 key; u32 value; };
[[storage, aligned(4)]] static u8 arena[16];

global u32 set_entry() {
    struct entry *p = (struct entry *)&arena[8];
    *p = (struct entry){ .key = 1u32, .value = 9u32 };
    return p->value;
}
```

### Pointer casts and byte buffers

A pointer cast changes neither alignment nor effective type. To read a
word in native byte order from a byte array, even at an unaligned offset,
copy its bytes into a word. For a store, swap the source and destination.

```x
global u64 read_word(const u8 *p) {
    u64 word;
    $::memcpy(&word, p, sizeof(word));
    return word;
}
```

### Atomics

Ordinary reads and assignments of atomic objects are sequentially
consistent. Use `$::atomic_load` and `$::atomic_store` to choose an order.
Here a reader that sees the release store can read the data published
before it. The writer publishes once and leaves the data unchanged.

```x
static u32 value;
static u32 [[atomic]] ready;

global void publish(u32 n) {
    value = n;
    $::atomic_store(&ready, 1u, $::memory::release);
}

global u32 wait_for_value() {
    while (!$::atomic_load(&ready, $::memory::acquire)) {}
    return value;
}
```

See [Atomic and concurrent access](spec.md#atomic-and-concurrent-access)
for the other orders and operations.

### Byte order

Use `[[byte_order("big")]]` or `[[byte_order("little")]]` to describe the
in-memory representation of integers, floating-point numbers, and records.
Loads and stores convert between that representation and ordinary values.
An ordered record supplies its order to fields that have no order of their
own. A pointer to one of its ordered fields carries the field's storage order.

```x
typedef u32 network_word [[byte_order("big")]];

struct header [[byte_order("big")]] {
    u32 length;
    u16 kind;
};

u32 payload_length(in const struct header *packet) {
    const network_word *length = &packet->length;
    return *length;
}
```

### Named address spaces

A model can specify the width, byte order, and base of an address space.
A pointer in that space stores a distance from the base. You can pass
it to code that takes a generic pointer. A conversion into the space
requires an explicit cast and the address must fit the stored distance.

```x
typedef const u32 [[address_space("flat32")]] *flat_word;

u32 read_word(in flat_word p) {
    const u32 *address = p;
    return *address;
}

$::static_assert(sizeof(flat_word) == 4, "flat32 stores four bytes");
```

See [Compiler models](models.md#address-space-entries) for how to declare
a space with a constant base or a global pointer object.

### Naming an expression's type

Use `typeof(expr)` wherever you would use a typedef name. It checks the
expression without evaluating it. For example, `typeof(a[i++]) item` leaves
`i` alone. You can also write a type name inside the parentheses.

```x
static u16 samples[8] = {1, 2};
typedef typeof(samples) block;           // u16[8]
static typeof(samples[0]) first = 1;     // u16
static const typeof(first) *p = &first;
```

An object keeps its qualifiers and an array keeps its bound. A function
keeps its ABI, so `typeof(f) *callback = f` declares a function pointer.
For a bit-field, use `typeof(+s.f)` to get the promoted type or cast to the
type you want. A void expression or an incomplete type is allowed.

## Declarations and linkage

A declaration can supply a link name, section or storage attribute for
a later definition. Repeated names and sections must agree and cannot
be empty. Function attributes such as `noinline`, `retain` and
`no_sanitize("bounds")` also apply when written on a prototype.
Conflicting attributes on separate declarations are errors.

At file and namespace scope, a declaration without an initializer or body
declares only; there are no tentative definitions and no `extern`. A
definition has one of three linkages:

| Form | Visible to | Exported to the linker |
| --- | --- | --- |
| `static` | Its input file and that file's includes | No |
| no keyword | Every input of the same `cc` command | No |
| `global` | Everything it is linked with | Yes |

```x
u32 counter;                    // declaration only
static u32 hidden;              // zero-initialized, private to this file
global u32 exported = 7;        // exported definition

u32 helper(u32 x) {             // shared with the other inputs of this command
    return x + hidden;
}
```

A declaration without `static`, `global`, or an initializer may omit an
array's first bound, as a header declares a table defined elsewhere. Such an
array can be indexed and decays to a pointer, but `sizeof` needs a definition
of the object in the same compilation to complete it; without one, the
declaration refers to an external symbol:

```x
u32 primes[];                          // usually from a header

global u32 primes[] = {2, 3, 5, 7};    // completes the type

global uptr prime_count() {
    return sizeof(primes) / sizeof(primes[0]);
}
```

A declaration ahead of a `static` definition is written without the keyword,
since `static` alone already defines the object. The object stays private:

```x
const u32 weights[4];                       // declared ahead

u32 weight(in u32 i) { return weights[i & 3]; }

static const u32 weights[4] = {8, 4, 2, 1};
```

Types have no linkage. Each input sees the types and enumerators it declares
or includes, and a record, union, or enumeration defined with the same tokens
in several inputs of one command, as by a shared header, is one type; defining
a tag differently in two inputs is an error.

A `static` or `global` object without an initializer is zero-initialized; it
and an object whose initializer is all zero bits start in zero-filled storage
such as `.bss`, unless `-fzero-init-in-data` keeps them with the initialized
data.
Exported names are the qualified source names (`net::send`) unless
`-mmangling` selects another encoding or `[[link_name("send")]]` gives an exact
spelling. On a `static` function or object, `link_name` names the file-local
symbol without exporting it. With `-fwhole-program`, eligible `global` definitions become
private. Mark an interface used by outside objects with
`[[export]]` or supply its link name in a
[whole-program export file](invoke.md#whole-program-compilation).
Initializers support C99 designators; missing members are zero, and
static initializers must be constants or relocatable addresses. A function
computed during translation may return a string address for a pointer
initializer or a member of a constant record. As in C,
braces may enclose a scalar's initializer, `u32 n = { 5 };`, and the string
that initializes a `u8` array, `u8 name[] = { "abc" };`. No initialization
code runs before your entry point.

An entry whose value is a record, union, or array, rather than a brace list,
initializes that member or element as a whole, and later entries of the same
list may replace parts of it, as in C. A list may also start from a value of
its own type, its base: the first entry, without a designator, after which
only designated entries may follow; a variable-length array has no base. Any
other overlap, such as naming one member twice, is an error. Interface records
that differ from a common one in a few function pointers derive from it:

```x
struct entity { i32 hp; i32 x; };

struct receiver {
    i32 (*harm)(struct entity *self, i32 amount);
    void (*push)(struct entity *self, i32 dx);
};

static i32 hero_harm(struct entity *self, i32 amount) { return self->hp -= amount; }
static i32 partner_harm(struct entity *self, i32 amount) { return self->hp -= amount / 2; }
static void hero_push(struct entity *self, i32 dx) { self->x += dx; }

static const struct receiver hero = { .harm = hero_harm, .push = hero_push };
static const struct receiver partner = { hero, .harm = partner_harm };

global i32 hit(struct entity *e, bool by_partner) {
    const struct receiver *r = by_partner ? &partner : &hero;
    r->push(e, 1);
    return r->harm(e, 10);
}
```

A path designator replaces one member of a nested record and keeps the
others, while a nested brace list initializes the whole member:

```x
struct motion { i32 dash; i32 jump; };
struct row { i32 weight; struct motion motion; };

static const struct row normal = { .weight = 4, .motion = { 3, 2 } };
static const struct row hard = { normal, .motion.dash = 6 };          // jump stays 2
static const struct row still = { normal, .motion = { .jump = 1 } };  // dash is 0
$::static_assert(hard.motion.jump == 2 && still.motion.dash == 0, "rows");
```

The base is evaluated once, before the other entries, so a compound literal
with a base is a functional update at run time. A `u8` array's leading string
is its base too:

```x
struct point { i32 x; i32 y; };

global struct point with_y(const struct point *p, i32 y) {
    return (struct point){ *p, .y = y };
}

global u8 code[8] = { "abc", [1] = 'X' };   // "aXc"
```

An array designator `[first ... last]`, as in GNU C, gives every element of
the inclusive range the same value, evaluated once. Each element a range
selects acts as a base: later entries may replace the element or a part of
it, so a range sets a default and later entries list the exceptions:

```x
struct pad { u8 mode; u8 level; };

static const u8 weights[8] = { [0 ... 7] = 1, [5] = 4 };  // 1, 1, 1, 1, 1, 4, 1, 1
static const struct pad pads[4] = { [0 ... 3] = { 1, 5 }, [2].level = 7 };
$::static_assert(weights[5] == 4 && pads[2].mode == 1 && pads[2].level == 7, "defaults");
```

Each nested record, union or array takes its own brace list or a value
of its type. Cross does not spread a flat list over nested aggregates
(C brace elision). `{}` and `{0}` zero any aggregate.

```x
struct row { u32 cells[4]; u32 used; };

global struct row empty = {0};
global struct row pair = { {1, 2}, 2 };
```

A brace list fills a vector's lanes like the elements of an array, with the
same designators and base:

```x
typedef f32 vec4 [[vector_size(16)]];

global vec4 homogeneous(vec4 point) {
    return (vec4){ point, [3] = 1 } * (vec4){ 2, 2, 2, 1 };
}
```

Operators work lane by lane as in GCC and Clang. Lanes are not promoted: a sum
of `u8` lanes has `u8` lanes and wraps, and a cast to wider lanes keeps the
carry. A scalar beside a vector takes the type of the lanes; one that may not
fit, such as an `i32` variable beside `u8` lanes, needs a cast. A comparison
gives lanes of all ones or all zeros.

```x
typedef u8 u8x8 [[vector_size(8)]];
typedef u16 u16x8 [[vector_size(16)]];

global u8x8 average(u8x8 a, u8x8 b, i32 bias) {
    const u16x8 sum = (u16x8)a + (u16x8)b;      // no lane overflows
    return (u8x8)(sum >> 1) + (u8)bias;
}
```

A vector is aligned to its size, but to at most 16 bytes on AArch64 and 8 on
ARM.

Local storage can be constrained: `register T x;` has no address and never
spills, `stack T x;` always gets an addressable frame slot of its own, which
objects with disjoint lifetimes otherwise may share (`-fstack-reuse`), and
`register T x "rax";` binds a register by name; the function still restores a
bound register that its ABI preserves. In managed code you can also read
the target's stack pointer, frame pointer, zero register, and data-base
registers. For example, on MIPS, `register uptr cursor "sp";` lets you read
the current stack pointer as `cursor`. Leave the declaration uninitialized
and use the binding only as an input.

Arrays with runtime bounds are
allocated in the frame and released when their block exits; there is no
`alloca`.

## Functions and parameters

Each parameter has a mode that states its dataflow:

| Mode | Meaning |
| --- | --- |
| `in` (default) | Copied in. The callee may modify its own copy; add `const` to forbid that. |
| `out` | Uninitialized on entry, must be assigned, copied back on normal return. |
| `inout` | Copied in and copied back on normal return. |

```x
global void divide(in u32 a, in u32 b, out u32 quotient, out u32 remainder) {
    quotient = a / b;
    remainder = a % b;
}

global u32 digits(u32 value) {
    u32 count = 1;
    divide(value, 10, value, _);   // copy-out writes `value`; `_` discards
    while (value != 0) {
        divide(value, 10, value, _);
        count += 1;
    }
    return count;
}
```

Every parameter is a distinct copy, so modes never create aliases. Copy-out
happens left to right after the return value is computed. An `out` or `inout`
argument must be a modifiable lvalue; `_` discards an `out` result. The
compiler rejects a read of an `out` parameter before it is assigned and a
return that leaves it unassigned. Assigning any member assigns a union.
A store to one fixed-vector lane leaves the other lanes as they were.
The assignment proof follows `&&`, `||`, `!`, and `?:` as
C# does: after `if (!p || !parse(p, v)) return -1;`, `v` is assigned.

Other rules:

- `f()` and `f(void)` both declare a function with no parameters. There are no
  unprototyped functions, no implicit declarations, and no overloading.
- A function can return a pointer to a function or array. The compiler
  rejects a function or array returned by value, including through a typedef.
- `inline` permits inlining; it never changes linkage. `[[always_inline]]`,
  `[[noinline]]`, `[[hot]]`, `[[cold]]`, and `[[noreturn]]` work as in GCC.
  A path that must call a `[[cold]]` function is unlikely. Without
  a sample profile, the optimizer can also treat a
  private function as cold when all its calls are on rare paths.
  A `[[noreturn]]` function cannot contain a `return` statement. The compiler
  warns by default if control can reach the closing brace.
  A `noreturn` call performs no copy-out, so the compiler warns about each
  `out` or `inout` parameter even on a declaration without a body.
  A call to an `[[always_inline]]` function that cannot be inlined is an error
  that names the reason: a recursive or `[[musttail]]` call, or a callee that
  is variadic or `[[naked]]`, takes a label's address, contains `$::patch` or a
  `[[musttail]]` return, places a parameter or local at an explicit location,
  or has `out` or `inout` parameters and an explicit result location.
- `[[musttail]] return f(x);` requires a tail call or fails to compile. At
  runtime the transfer releases the caller's frame and reuses its incoming
  argument area. Argument placement, results, and register preservation must
  satisfy the physical ABI of both functions, including any explicit locations.
  In a `[[naked]]` function the transfer is a jump that passes each argument
  in the register that already holds it.
  An `out` or `inout` caller parameter passed directly as an output argument
  can be delivered by the tail callee through a compatible channel. During
  compile-time evaluation the transfer replaces the caller's frame, so tail-call
  chains do not count toward the recursion limit.
- A variadic parameter list ends in `...`. It can consist of `...` alone,
  as in `i32 count(...)`. In that case the default argument promotions
  apply from the first argument, and a call may pass no arguments.
  Bind `void *ap "va_list"` to start at the first unnamed argument.
  `$::variadic_next(ap, T)` reads one value and advances `ap`, like C's
  `va_arg`. Match the promoted type. Read a character as `i32` and a
  single-precision number as `f64`. This formatter handles `%d` and `%s`.

```x
void emit_byte(in u8 c);
void emit_decimal(in i32 n);
void emit_text(in const u8 *s);

[[variadic(void *ap "va_list")]]
global void print(in const u8 *format, ...) {
    while (*format) {
        if (*format != '%') {
            emit_byte(*format++);
            continue;
        }
        ++format;
        if (*format == 'd') emit_decimal($::variadic_next(ap, i32));
        else if (*format == 's') emit_text($::variadic_next(ap, const u8 *));
        else return;
        ++format;
    }
}
```

  Each binding starts independently. `$::variadic_start(ap)` restarts a
  binding. To save the current position, write
  `void *saved = $::variadic_copy(ap);` and read from `saved`. This also
  works when `ap` is a parameter. With a C ABI the binding is the value C
  passes to a function taking a `va_list`. Use the same ABI in the reader,
  or give the operation an ABI name, as in
  `$::variadic_next(ap, i32, "sysv_abi")`. You can also forward the list.

```x
[[abi("sysv_abi")]] i32 vprintf(in const u8 *format, in void *arguments);

[[abi("sysv_abi"), variadic(void *arguments "va_list")]]
global i32 log_line(in const u8 *format, ...) {
    return vprintf(format, arguments);
}
```

- A function may define an operator for a nominal record, union, or enum type
  with `[[operator("+")]]`. There are no other overloads and no user-defined
  conversions. An enumeration with an underlying type is a distinct integer
  type, so bindings give it its own arithmetic, such as saturation:

```x
enum sample [[underlying(i16)]] { sample_zero };

[[operator("+")]]
global enum sample add_samples(in enum sample a, in enum sample b) {
    i32 sum = (i32)a + (i32)b;
    if (sum > 32767) sum = 32767;
    if (sum < -32768) sum = -32768;
    return (enum sample)sum;
}

global enum sample mix(in enum sample a, in enum sample b) {
    return a + b;   // add_samples(a, b)
}

$::static_assert((i32)((enum sample)30000 + (enum sample)10000) == 32767,
                 "bindings evaluate at translation time too");
```

## Expressions and statements

Use `[[likely]]` or `[[unlikely]]` on the statement that a branch enters.
The same hints work on loop bodies. On a label they describe jumps to
that label, including switch dispatch. Falling through from a previous
case does not count.

```x
global i32 classify(i32 x) {
    if (x < 0) [[unlikely]] return -1;
    switch (x) {
    [[likely]] case 3: return 1;
    default: return 0;
    }
}
```

The first test gives the same hint as `if ($::expect(x < 0, 0))`.
Neither form changes the result. The compiler warns when hints on
the same branch favor opposite outcomes.

Expressions differ from C99 in the following ways.

- Operands, arguments, and both sides of an assignment are evaluated left to
  right. Nothing is unsequenced.
- There is no comma operator. Commas separate declarators, arguments,
  initializers, and the expressions of a `for` loop's first and last clauses,
  which run left to right: `for (i = 0, j = n; i < j; ++i, --j)` is valid, but
  `i = 0, j = 1;` as a statement is not.
- Pointer comparisons with integer constant zero, differences of pointers
  that differ only in qualification, such as `const u8 *` minus `u8 *`,
  conversions through `void *`, casts, and `(void)expression` follow C: an
  explicit cast converts between any two object pointer types and may drop
  `const` or `volatile`, while an implicit conversion only adds qualifiers.
  Function pointers and object pointers, including `void *`, do not convert,
  apart from a null pointer constant such as `(void *)0`. The same cast
  constraint applies in static initializers. During translation-time
  evaluation a cast may restore write access to a mutable object. See
  [Function pointers](#function-pointers) for their casts.
- A pointer and an integer convert into each other only by a cast, as
  standard C and C++ require: `u32 n = p;`, `u8 *q = n;`, and
  `u8 c = "abc";` are errors in initializers, assignments, arguments, and
  returns alike. Two implicit conversions remain: a null pointer constant,
  an integer constant zero or one cast to `void *` as C's `NULL` is, becomes
  a null pointer of any pointer type, function pointers included (`p = 0`,
  `f(NULL)`, `c ? p : NULL`), and a pointer becomes a `bool` truth value,
  including in a static initializer. A `label` likewise converts implicitly only to `bool`; `(uptr)f::label`
  gives its address.
- A compound literal `(T){ ... }` is an unnamed object initialized like a
  declaration of `T`, as in C99; an omitted array bound comes from the
  initializer. In a function it lives until its enclosing block exits and is
  initialized anew each time it is evaluated. In a file-scope static
  initializer it has static storage duration, and in a file-scope assertion it
  exists only during translation. `T` is an array, record, or union type, or a
  scalar type whose value the braces enclose: `(u32){ x }`.

```x
struct range { u32 low; u32 high; };

static u32 sum(in const u32 *values, in uptr count) {
    u32 total = 0;
    for (uptr i = 0; i < count; ++i) total += values[i];
    return total;
}

static u32 width(in const struct range *r) { return r->high - r->low; }

global const u32 *primes = (const u32[]){ 2, 3, 5, 7 };   // a static object

global u32 weigh(in u32 scale) {
    u32 *cell = &(u32){ scale };
    *cell += 1;
    return sum((u32[]){ scale, *cell }, 2) + width(&(struct range){ 1, 9 });
}
```

- `$::assume(condition)` and `$::unreachable()` state facts the optimizer may
  use; neither adds a check.
- `$::return_address()` returns the caller's return address as `uptr`, for
  the containing machine frame after inlining. `$::stack_address()` returns
  the current stack pointer as `uptr`, ordered with variable-length array
  allocation and scope cleanup. Neither forces a frame or frame pointer, and
  neither executes at translation time. A `naked` function cannot use
  `return_address`; it can use `stack_address` where its declared registers
  suffice without managed storage.
- `$::sqrt`, `$::fabs`, `$::copysign`, `$::fmin`, and `$::fmax` take operands
  of one floating type and return that type: the correctly rounded square
  root, the absolute value and sign transfer, which change only the sign bit,
  and IEEE minNum and maxNum, where a NaN operand yields the other operand and
  equal operands, such as `0.0` and `-0.0`, yield the first. They evaluate at
  translation time like operators; a target without an inline form reports
  an error, and `$::has_intrinsic` tells whether it has one.

```x
f64 distance(in f64 x, in f64 y) {
    return $::sqrt(x * x + y * y);
}

f32 clamp(in f32 value, in f32 low, in f32 high) {
    return $::fmin($::fmax(value, low), high);   // a NaN value yields low
}

$::static_assert($::sqrt(2.25) == 1.5, "evaluated at translation time");
$::static_assert($::copysign(3.0, -0.0) == -3.0, "the sign of -0.0");
```

- `$::clz`, `$::ctz`, and `$::popcount` count the leading zero bits, the
  trailing zero bits, and the one bits of an integer at the width of its type
  and return a `u32`; zero gives the width. `$::rotl(x, n)` and
  `$::rotr(x, n)` rotate `x` by `n` modulo its width, so a negative `n`
  rotates the other way, and `$::bswap(x)` reverses the bytes of `x`; these
  three return the type of `x`. They evaluate at translation time like
  operators and compile to an instruction where the CPU has one, otherwise to
  a short inline sequence, never to a call
  ([targets.md](targets.md#bit-intrinsics)).

```x
// The lowest free slot of a 64-slot pool, or 64 when the pool is full.
u32 first_free(in u64 used) {
    return $::ctz(~used);
}

u32 hash_step(in u32 hash, in u32 word) {
    return $::rotl(hash ^ word, 5) * 0x9e3779b9u32;
}

$::static_assert($::clz(1u16) == 15u32 && $::popcount(0xf0u8) == 4u32, "counts");
$::static_assert($::rotl(0x81u8, -1) == 0xc0u8, "a negative count rotates right");
$::static_assert($::bswap(0x1234u16) == 0x3412u16, "bytes in reverse order");
```

- `$::memcpy(destination, source, count)`, `$::memmove(destination, source,
  count)`, and `$::memset(destination, value, count)` copy or fill bytes and
  return the destination pointer with its type. `memmove` allows overlap;
  `memcpy` requires nonoverlapping ranges. `memset` converts its value to `u8`,
  and each converts its count to `uptr`. Object pointers, including `void *`,
  are accepted; const destinations and volatile or atomic pointees are errors.
  Zero counts access no memory. They compile to inline loads, stores, and
  loops, and also evaluate at translation time when their bytes are accessible.

```x
void initialize_bytes(in void *storage, in uptr size) {
    $::memset(storage, 0, size);
}
```

## Namespaces

```x
namespace geometry {
    struct point {
        i32 x;
        i32 y;
    };

    i32 dot(struct point a, struct point b) {
        return a.x * b.x + a.y * b.y;
    }
}

using geometry;   // import every name of the namespace into this scope

global i32 length_squared(struct point p) {
    return dot(p, p);
}
```

Objects, functions, typedefs and enumerators share one name space per
scope. Tags have their own name space. Separate source files can each
declare a `static` entity of the same name.

Functions, objects, types, tags, enumerators, and macros declared inside
`namespace a::b { ... }` are named `a::b::name`. A qualified name may be used
or declared at file or namespace scope, for example `u32 mod::seed = 7;`.
Parameters, block-scope declarations, and record members take unqualified
names. Unqualified lookup searches the local scope, the
enclosing namespaces from the innermost, `using` imports, and then the global
namespace. `using` imports a whole namespace for the rest of the enclosing
block, namespace body, or file. There are no anonymous namespaces, namespace
aliases, or single-name imports.

Use `::name` or `::ns::name` to start lookup in the global namespace. The root
applies to expressions, type names, tag references, and macro uses. Leave it
off names you declare. Spaces around `::` are optional, so `a ::b` means
`a::b`. Write `cond ? a : ::b` with a space between the two punctuators.
Compiler built-ins still use `$::`.

```x
global i32 rate(void) { return 4; }
namespace sampling {
    i32 rate(void) { return 8; }
    global i32 combined_rate(void) { return rate() + ::rate(); }
}
```

## Preprocessor

The preprocessor is C99's with these changes:

- `$::macro::args` names a variadic macro's arguments, as `__VA_ARGS__`
  also does, and `$::source::file` and `$::source::line` replace `__FILE__`
  and `__LINE__`. An unresolved C spelling gives the corresponding Cross
  spelling in a diagnostic note. There are no date or time macros.
  `#line 200 "grammar.y"` makes the next line appear as line 200 of
  `grammar.y` in `$::source::line` and `$::source::file`, diagnostics,
  and debug line tables. Omitting the file name keeps the current name.
- A macro defined in a namespace is a member, so `#define RATE 2` inside
  `namespace net` defines `net::RATE`. Macro uses, conditional checks and
  `#undef` search the enclosing namespaces, active `using` imports, and the
  global namespace. Macro definitions persist across reopened namespaces.
- A parameter can be a component of a qualified name in a replacement list,
  as in `#define HOOK(fn) dbg::hook::fn`, and `##` can join identifiers and
  `::` into one qualified name, as in `dbg::hook:: ## fn`.
- Includes search only the including file's directory and explicit `-I` and
  `-isystem` directories. `#pragma once` is supported.
- `#require condition, "reason"` fails translation when the condition is
  false. `#if` expressions do not support `?:`.
- Predefined macros describe the target, for example `$::target::triple`,
  `$::target::pointer_bytes`, `$::target::byte_order`, and
  `$::language::version`.
- Queries test what the compiler and target provide: `$::has_feature`,
  `$::has_builtin`, `$::has_intrinsic`, `$::has_instruction`,
  `$::has_attribute`, `$::has_abi`, `$::has_mangling`, `$::has_profile`, and
  `$::has_include`.

```x
#require $::has_abi("sysv_abi"), "needs the System V ABI"

#if $::has_feature($::feature::integer128)
global u128 wide_product(u64 a, u64 b) {
    return (u128)a * (u128)b;
}
#endif
```

## Compile-time evaluation

Any ordinary function can run during compilation. `cc` tries each call whose
arguments are known and keeps the call for runtime when it cannot finish it.
Initializers of static objects, array bounds, case labels, enumerator values,
and generic arguments require evaluation.

```x
static u64 hash(const u8 *text) {
    u64 value = 0;
    for (uptr i = 0; text[i] != 0; ++i) {
        value = value * 31 + text[i];
    }
    return value;
}

global u64 greeting_hash = hash("hello");   // computed by cc

global u64 lookup(const u8 *name) {
    return hash(name) ^ $::eval(hash("salt"));
}
```

| Form | Effect |
| --- | --- |
| `$::eval(expr)` | Compute during compilation or fail. |
| `$::runtime(expr)` | Never compute during compilation; an error if a constant expression evaluates it. |
| `[[eval_only]]` | The function only runs during compilation and has no symbol. |
| `[[runtime_only]]` | The function never runs during compilation. |
| `$::static_assert(condition, "message");` | Compile-time assertion of a scalar condition. An object or function pointer may be used directly. |
| `$::eval(expr);` at file scope | Run `expr` once during compilation, for its effects. |

Compile-time code uses the target's type sizes and arithmetic. It cannot
change static storage, access volatile storage, call through pointers,
execute machine instructions, or read host files other than through
`$::embed`, and it reads static storage only from constant objects: objects
defined with an initializer whose type is `const` (for an array, its
elements), neither volatile nor atomic, and not `weak`, an `alias`, at a fixed
`address`, or `noinit`. It reads them, their parts, and them through
pointers, so a compile-time function can work from a constant table. It can
copy addresses into other static data and compare them: positions in one
object compare by offset and distinct objects compare unequal, but a
comparison that the emitted layout decides, such as the order of two objects,
is an error. The `-feval-*-limit` options bound its work, and
`-fno-eval-calls` disables the optional evaluation of ordinary calls.

```x
static const u8 weights[] = { 3, 1, 4, 1, 5 };
static const u8 count = sizeof(weights);

[[eval_only]] static u32 weighted(u32 n) {
    u32 total = 0;
    for (uptr i = 0; i < count; ++i) total += weights[i] * n;
    return total;
}

global u32 score = weighted(2);   // 28, computed by cc
static u32 history[count];
$::static_assert(weights[2] == 4 && sizeof(history) == 20, "constant objects");
static const u8 *const heaviest = &weights[4];
$::static_assert(heaviest - weights == 4 && heaviest != weights, "addresses");
```

### Scripts and generated files

A file-scope `$::eval(expr);` item runs `expr` once during compilation, after
every declaration is known; the items of a command run in the command-line
order of their files, then in source order. An item acts through
`$::io::write(name, bytes)`, which writes a string or `$::meta::bytes`
unchanged to standard output when `name` is `"-"`, and otherwise to the file
that the command declares with `-o name=FILE`. Only items and `eval_only`
functions may call it, and it runs only within an item, never when `cc` folds
a call. Without `-S`, `-c`, `-E`, or `-o FILE`, `cc` runs a file as a script
and emits no code ([invoke.md](invoke.md#scripts)): `cc hello.x` prints
`hello`.

```x
[[eval_only]] static void print(const u8 *text) {
    $::io::write("-", text);
}

$::eval(print("hello\n"));
```

`cc table.x -o table=table.bin` writes a 256-byte table that a build can
embed or load:

```x
[[eval_only]] static void table() {
    $::meta::buffer data = $::meta::alloc(256);
    u8 *bytes = $::meta::data(data);
    for (uptr i = 0; i < 256; ++i) {
        bytes[i] = (u8)((i * i) >> 8);
    }
    $::io::write("table", $::meta::freeze(data, 256));
}

$::eval(table());
```

Use `$::meta::error`, `$::meta::warning`, or `$::meta::note` to report a
problem on standard error. Each takes a span and a message. For example, a
table reader can point to a row of its input file.

```x
[[eval_only]] static void check_row(uptr row, uptr fields) {
    if (fields != 3) {
        $::meta::error($::meta::span("table.tsv", row, 1), "expected three fields");
    }
}

$::eval(check_row(67, 3));
```

`$::meta::span(path, line, column)` uses the path as supplied, without
opening the file. Lines and columns start at 1. Use column 0 to omit the
column, and line 0 with column 0 for a problem with the whole file, which
is reported as `path: error: message`.
Both the path and the message can be strings or `$::meta::bytes`. To refer
to the script itself, use `$::meta::span($::source::file, $::source::line, 0)`.
An error stops the item, skips later items and leaves all declared outputs
untouched. Warnings and notes let evaluation continue. With `-Werror`, a
warning fails the command and prevents publication of the outputs.

## Generics

When checking an instantiated function body or a block assertion, the
compiler can point back to the first use that requested that instance.
The note includes deduced type arguments.

Type and value parameters follow the function name. Type arguments are
deduced from the call arguments; value arguments are always explicit.

```x
static T larger<T>(T a, T b) {
    if (a > b) {
        return a;
    }
    return b;
}

static T scaled<T, uptr N>(T value) {
    $::static_assert(N != 0, "N must be nonzero");
    return value * (T)N;
}

global u64 pick(u64 x) {
    return larger(x, 10u64) + scaled<u64, 4>(x);
}
```

Deduction requires every use of a type parameter to agree exactly: there is no
conversion, ranking, or default argument. `name::<u64>` is an unambiguous
alternative spelling of `name<u64>`. Each argument list produces one instance,
whose default link name is `name::<u64>`.

An occurrence inside `typeof` does not deduce a type. For example, in
`T pick<T>(T x, typeof(x) y)` the first argument determines `T` and the second
converts to that type. The compiler resolves the operand for each instance.

Prefer a generic function for ordinary values, especially when an argument
has side effects. A macro can work directly on the caller's declarations.
This swap macro takes two simple variable names of the same assignable type.
It repeats both names, so use the generic form for indexed expressions.

```x
static void swap<T>(inout T a, inout T b) {
    T temp = a;
    a = b;
    b = temp;
}

#define SWAP(a, b) do { typeof(a) swap_temp = (a); (a) = (b); (b) = swap_temp; } while (0)

global void sort_pair(u32 *p) {
    if (p[0] > p[1]) swap(p[0], p[1]);
}

global u32 smaller(u32 a, u32 b) {
    if (a > b) SWAP(a, b);
    return a;
}
```

A record, union, or enumeration defined in a generic function's header belongs
to that function: each instance has its own type, and the tag and enumerators
are visible only in the header and the body. A redeclaration repeats each such
definition with the same tag, members or enumerators, types, and attributes,
in the same order, and then denotes the same types. Type parameters correspond
by position, so a redeclaration may rename them.

```x
struct Pair { T first; T second; } make_pair<T>(T a, T b);

global u64 pair_sum(u64 a, u64 b) {
    return make_pair(a, b).first + make_pair(a, b).second;
}

struct Pair { U first; U second; } make_pair<U>(U a, U b) {
    struct Pair result;
    result.first = a;
    result.second = b;
    return result;
}
```

A record or union definition may also take a parameter list after its tag,
and every use names all of its arguments. Each argument list is one distinct
type, laid out and passed like a record written with those member types;
`struct buf<u8, 2 + 2>` and `struct buf<u8, 4>` are the same type, and
`struct list<u32>` and `struct list<i32>` are unrelated. A forward
declaration repeats the parameter list. A generic function can take an
instance, and deduction reads the arguments from it:

```x
struct list<T>;

struct list<T> {
    T *items;
    uptr count;
    struct list<T> *next;
};

struct buf<T, uptr N> { T data[N]; uptr used; };

static T first<T>(in struct list<T> *values) {
    return values->items[0];
}

global u32 head(in struct list<u32> *words, in struct buf<u8, 4> *bytes) {
    return first(words) + bytes->data[bytes->used - 1];
}
```

An instance is designated by its tag when embedded, and its descriptor in
mangling input appends the argument spellings, as in `struct list<u32>`.
A pointer may name an instance whose substituted members require a forward-declared
record. Defining an object of the instance requires those members to be complete.
Anonymous records and unions in a generic record's member list are copied for
each instance; named records, unions, and enumerations cannot be defined
there. Enumerations and anonymous definitions cannot be generic, and a generic
tag is declared before its first use.

## Metaprogramming

A procedural macro is a Cross function that runs during compilation and
returns tokens. It is invoked explicitly with `name!(...)`, `name![...]`, or
`name! { ... }`, and its result replaces the invocation; a keyword never names
a macro, so `return !(x)` is an ordinary negation:

```x
[[macro]]
static $::meta::tokens twice($::meta::tokens input) {
    return $::quote { (($::unquote(input)) * 2) };
}

global u32 doubled(u32 x) {
    return twice!(x + 1);
}
```

`syntax` declarations add new statement, expression, and item forms that are
active only where a `syntax` directive enables them. `$::embed("file")` reads a
file during compilation as bytes, which ordinary code can transform before
they initialize a static `u8` array. See
[metaprogramming.md](metaprogramming.md) for these facilities.

## Labels and computed goto

`label` values hold code addresses. `function::name` denotes a label in a
function (`function<u32>::name` in a generic instance), and
`goto expression;` jumps to a label value:

```x
global u32 parity(u32 n) {
    label targets[2] = { parity::even, parity::odd };
    goto targets[n & 1];
even:
    return 0;
odd:
    return 1;
}
```

Computed jumps must stay within one function, where they can reach only the
labels whose address the program takes, as `function::name` in code or data,
and its `global` labels. `global label name:` exports a label for use as a
symbol. `(uptr)function::name` is the label's address, also in a static
initializer. [metaprogramming.md](metaprogramming.md#example-resumable-functions)
builds resumable functions on label values.

## ABIs and interoperability

Calls to functions defined without `global` in the same compilation may use a
convention the compiler chooses. Global functions, calls to functions defined
elsewhere, and calls through pointers use the compilation's ABI, which is the
target's Cross ABI unless a profile or `-mabi=` selects another; `x` names it
on every target. The Cross ABI is not a C ABI. To call C or be called from C,
select a platform ABI per declaration or for the whole compilation:

```x
[[abi("sysv_abi"), link_name("write")]]
global i32 c::write(in i32 fd, in const void *buffer, in uptr count);

[[abi("sysv_abi")]]
global i32 add(i32 a, i32 b) {   // int add(int, int) in C
    return a + b;
}
```

Under a platform ABI, `in` parameters are passed by value and `out` and
`inout` parameters as pointers. `cc --print-abis` lists the ABIs of a target.
All declarations of a function select the same ABI; an alias such as `linux`
for `sysv_abi` names the same one.

Attributes followed by braces form an attribute region: they apply to each
declaration and definition inside for which they are valid, and an attribute
written on a declaration takes precedence. Regions nest and create no scope:

```x
[[abi("sysv_abi")]] {
    i32 c_close(in i32 fd);
    typedef i32 (*c_compare)(in const void *left, in const void *right);
    global i32 c_twice(in i32 value) { return value * 2; }
    global i32 c_win(in i32 value) [[abi("ms_abi")]] { return value; }
}
```

### Calling C

Omit `extern` on a C prototype. Use `global` on a definition that C calls
by name. The callback, its function pointer type and `qsort` below all
use the C ABI. On x86-64 Linux, `size_t` is `uptr`, the type of `sizeof`.
The example sorts a nonempty array and returns its first struct by value.

```x
struct item { u32 key, value; };

[[abi("sysv_abi")]] {
    typedef i32 (*compare)(const void *, const void *);
    void qsort(void *base, uptr count, uptr size, compare cmp);

    static i32 by_key(const void *a, const void *b) {
        u32 x = ((const struct item *)a)->key;
        u32 y = ((const struct item *)b)->key;
        return (x > y) - (x < y);
    }

    global struct item sort_items(struct item *items, uptr count) {
        qsort(items, count, sizeof(*items), by_key);
        return items[0];
    }
}
```

Compile with `cc -c items.x -o items.o` and link with the C driver,
for example `gcc -no-pie main.c items.o -o program`. For a variadic
definition, see [Functions and parameters](#functions-and-parameters).

The format checkers built into `cc` check calls of C's printf and scanf
families: with `-Wformat`, which `-Wall` enables, each call with a literal
format is checked against the C types of the function's ABI, so `%ld` takes
an `i64` under `sysv_abi` and an `i32` under `ms_abi`:

```x
[[abi("sysv_abi"), check($::format::printf)]] {
    i32 printf(in const u8 *format, ...);
    i32 snprintf(in u8 *buffer, in uptr size, in const u8 *format, ...);
}
[[abi("sysv_abi"), check($::format::scanf)]]
i32 sscanf(in const u8 *text, in const u8 *format, ...);

global f64 parse(in const u8 *text) {
    f64 value = 0.0;
    sscanf(text, "%lf", &value);   // %f would expect an f32 pointer
    return value;
}
```

### Manual locations

Parameters and results can also be pinned to registers, which is useful for
assembly interfaces (x86-64):

```x
global i32 transform(in u64 source "rdi", out u64 flags "rdx") -> "eax" {
    flags = source >> 1;
    return (i32)source;
}
```

`[[clobber("rcx", "flags", "memory")]]` declares additional effects, and
`[[stack_cleanup("callee")]]` makes the callee pop its stack arguments.

### Function pointers

A function pointer type includes the parameter modes and the ABI. A pointer
uses the compilation's ABI unless its type names another one, such as
`[[abi("ms_abi")]] typedef u32 (*operation)(u32 x);`. Like a function
declaration, the type can also pin parameters and the result to registers or
stack slots, declare clobbers, and select callee stack cleanup; calls through
the pointer follow that complete interface.

```x
typedef u32 (*operation)(u32 x);

static u32 increment(u32 x) {
    return x + 1;
}

global u32 apply(operation op, u32 x) {
    return op(x);   // (*op)(x) is equivalent
}

global u32 example() {
    return apply(increment, 41);   // &increment is equivalent
}
```

A `static` function whose address is taken as a pointer of the default ABI
uses that ABI itself, as C compilers compile address-taken static functions,
so the pointer designates the function with no wrapper. When a named
function is converted to a pointer whose ABI, register or stack locations,
clobbers, or stack cleanup differ from the function's, `cc` emits a small
wrapper with the pointer's interface:

```x
typedef u64 (*hash_fn)(in u64 value);

static u64 mix(in u64 value "rdi") -> "rax" {
    return value * 31;
}

global hash_fn hasher() {
    return mix;   // a wrapper with the plain hash_fn interface
}
```

Parameter types, modes, and result must match exactly, and an existing
function-pointer value is never implicitly converted to another interface. A
conditional never selects a wrapper either: both of its function-pointer
operands must already have the same interface. A null pointer constant, `0`
or C's `(void *)0`, converts to every function-pointer type and may be the
other operand of such a conditional.

An explicit cast reinterprets a function pointer as any other function-pointer
type, with no wrapper; calling through it with an interface that differs from
the function's own is undefined. The cast preserves the selected entry address
in translation-time and runtime comparisons. A cast to `uptr` gives the code address, also
in a static initializer, and a cast back from `uptr` restores the pointer:

```x
typedef void (*handler)();
typedef u32 (*counter)(in u32 x);

static u32 next(in u32 x) {
    return x + 1;
}

global handler table[1] = { (handler)next };   // a type-erased entry
global uptr entry_point = (uptr)next;         // the code address

global u32 call_entry(in u32 x) {
    counter typed = (counter)table[0];        // recover the original type
    return typed(x) + ((counter)entry_point)(x);
}
```

### Machine code

There is no inline assembly. Each target instruction is a typed built-in named
`$::_mnemonic`, and the compiler allocates, schedules, and optimizes it like
any other operation (x86-64):

```x
global u64 load_constant() {
    register u64 value "rax";
    $::_movabs(value, 0x123456789abcdef0u64);
    $::_add(value, 4);
    return value;
}
```

`cc --print-instructions` lists a target's instructions. You can pass an
expression directly to a register input, for example
`$::_mtc0(bits & mask, 12);` with two `u32` values on MIPS. The compiler
chooses a register. An instruction that changes an operand needs a writable
destination.

`[[naked]]` functions have no prologue or epilogue. They can leave through a
target instruction, a `[[musttail]]` return, or a direct jump. In a naked
body, `goto handler;` jumps to the named function with the registers and
stack as they stand. Supply the entry state yourself. Use `[[musttail]]`
when you want the compiler to check the arguments and result. A jump
cannot restore registers on the way back. If the callee's contract allows
it to change a register the naked function promises to keep, the compiler
warns under `-Wnaked-tail-clobbers`. For registers listed by the ABI,
the warning considers only those available to the caller's target.

A naked function can read and write the stack pointer. This x86-64 System V
context switch saves the preserved integer registers on the current stack
and stores its new top through `save`. It then resumes the call that saved
the stack at `next`. The two stacks must use the same register order and
each must have a return address above the saved registers.

```x
[[naked, abi("sysv_abi"), clobber("memory")]]
global void swap_stack(uptr *save, uptr next) {
    register uptr sp "rsp", bp "rbp", bx "rbx";
    register uptr a "r12", b "r13", c "r14", d "r15";
    $::_push(bp);
    $::_push(bx);
    $::_push(a);
    $::_push(b);
    $::_push(c);
    $::_push(d);
    *save = sp;
    sp = next;
    $::_pop(d);
    $::_pop(c);
    $::_pop(b);
    $::_pop(a);
    $::_pop(bx);
    $::_pop(bp);
    $::_ret();
}
```

On [AArch64](targets.md#aarch64), a naked function that restores
registers by assignment lists the destinations in `clobber`, apart
from its outputs and the stack pointer. Include `"memory"` for stores.

What you write to a bound object stays in its register until you write it
again or its scope ends, also when control leaves the function. The
compiler takes temporaries from the other registers in `clobber`. Close the
scope to give a register back.

A naked function cannot make an ordinary call. A `goto` to another
function pushes no return address and leaves the stack as it is. The other
function gets what you pushed, such as an interrupt frame or a return
address of your own. Restore the entry stack depth before `$::_ret()`. The
compiler tracks constant adjustments to the stack pointer. To take over
what another function left on the stack, add its size to the stack pointer:
`$::_pop` stops at the entry depth. After a switch, you are responsible for
the contents and alignment of the new stack.

A parameter or result without a location, or with `"auto"`, uses the
function's registered ABI. An input that fits one register in a mode of
its type's width names that register in the body. A stack argument, a
value split across registers, and an automatic `out` or `inout` channel
have no such binding. A naked tail jump cannot move an argument into a
register or build a new stack argument area.

The compiler drops statements after a raw return or unconditional jump
until control can enter again at a label. `-Wunreachable-code` reports
the first unreachable statement.

A label of a naked function can also be entered from outside once you take
its address, for example as the return address of a function that you jump
to. The code behind such a label stays. On MIPS:

```text
[[naked, clobber("ra")]]
global void entry() {
    register label ra "ra";
    ra = entry::resume;
    goto work;               // work returns to resume
resume:
    $::_eret();
}
```

`[[raw_inline]]` functions can be inlined into naked functions. `$::patch(value, site)`
creates a value that a loader can rewrite after linking.

### Processor features

`[[target("avx2", "no-fma")]]` enables AVX2 and disables FMA for one
function. Write the names as in `-mavx2` and `-mno-fma`, dropping `-m`.
See [Targets](targets.md) and `cc --print-features`. Repeat the selection
on forward declarations. Generic instances inherit it. Inside the body
instruction built-ins and queries such as `$::has_feature($::feature::avx2)`
use the local features.

Any caller can call the function or take its address. The ABI stays the
same, including for vectors. The function must still have the registers
that carry its arguments and results. The compiler can inline a call only
when the caller has all the callee's features and uses the same instruction
set state. This rule also applies to `always_inline`.

Choose a compatible function before calling it. This x86-64 example checks
CPUID for AVX and OSXSAVE before reading XCR0. The operating system must
save XMM and YMM state for AVX2, plus the mask and additional vector state
for AVX-512. The result of `choose()` is an ordinary function pointer.
Keep the translation at the baseline supported by every machine that will
run it.

```x
typedef u32 block [[vector_size(64)]];
typedef void (*adder)(block *a, block *b);

static void basic(block *a, block *b) { *a = *a + *b; }
[[target("avx2")]]
static void wide(block *a, block *b) { *a = *a + *b; }
[[target("avx512f")]]
static void widest(block *a, block *b) { *a = *a + *b; }

[[naked, clobber("rax", "rbx", "rcx", "rdx")]]
static u32 max_leaf() -> "eax" {
    register u32 a "eax" = 0;
    register u32 b "ebx";
    register u32 c "ecx" = 0;
    register u32 d "edx";
    $::_cpuid();
    $::_ret();
}

[[naked, clobber("rax", "rbx", "rcx", "rdx")]]
static u32 cpuid(u32 leaf "eax") -> "ecx" {
    register u32 b "ebx";
    register u32 c "ecx" = 0;
    register u32 d "edx";
    $::_cpuid();
    $::_ret();
}

[[naked, clobber("rax", "rbx", "rcx", "rdx")]]
static u32 extensions() -> "ebx" {
    register u32 a "eax" = 7;
    register u32 b "ebx";
    register u32 c "ecx" = 0;
    register u32 d "edx";
    $::_cpuid();
    $::_ret();
}

[[target("xsave"), naked, clobber("rax", "rcx", "rdx")]]
static u32 xcr0() -> "eax" {
    register u32 a "eax";
    register u32 c "ecx" = 0;
    register u32 d "edx";
    $::_xgetbv();
    $::_ret();
}

global adder choose() {
    if (max_leaf() < 7) return basic;
    if ((cpuid(1) & 0x18000000) != 0x18000000) return basic;
    u32 state = xcr0();
    u32 flags = extensions();
    if ((state & 0xe6) == 0xe6 && (flags & 0x10000)) return widest;
    if ((state & 6) == 6 && (flags & 32)) return wide;
    return basic;
}

global void add_block(block *x, block *y) {
    adder add = choose();
    add(x, y);
}
```

### Other attributes

| Attribute | Effect |
| --- | --- |
| `section("name")` | Place a definition in a named section. Constant, initialized, and zero objects can share one, which is then writable and stored in the file; functions and objects, or thread-local and other objects, only where their section flags agree. |
| `used`, `retain` | Always emit; `retain` also keeps it through linker garbage collection. |
| `export` | Keep a `global` function or object external under [`-fwhole-program`](invoke.md#whole-program-compilation). |
| `weak`, `alias("name")`, `weakref("name")` | Weak definitions, aliases, and weak references. |
| `visibility("hidden")` | Symbol visibility, where the object format has it. |
| `thread_local`, `tls_model("model")` | Thread-local storage. |
| `noinit` | Leave a static object uninitialized. |
| `aligned(N)` | On a function definition, its entry alignment. |
| `address(N)` | Place a declared object or function at the fixed address `N`; no storage or symbol is emitted. |
| `constructor`, `destructor`, with an optional priority | Add a function, or an object holding function pointers, to the table that the C runtime calls before `main` or at exit, as GCC's attributes do. |
| `maybe_unused` | On a function, object, variable, or parameter: no warning says that it is unused ([invoke.md](invoke.md#warnings)). |
| `likely`, `unlikely` | Hint at the frequency of a statement or jump to a label. See [Expressions and statements](#expressions-and-statements). |
| `fallthrough` | `[[fallthrough]];` as the last statement before a `case` or `default` label: falling into the label is intended. |
| `check(name)` | Check each call of the function with a call checker, such as `$::format::printf` ([metaprogramming.md](metaprogramming.md#call-checkers)). |
| `effects(...)` | Specify the memory that a call can read or write. |
| `expand(name)` | Give a direct call a translation-time replacement ([call expanders](metaprogramming.md#call-expanders)). |

A memory-mapped device is an object at a fixed address (the register layout
here is illustrative):

```x
struct uart {
    volatile u32 data;
    volatile u32 status;
};

struct uart console [[address(0x10000000)]];

global void put(in u8 byte) {
    while ((console.status & 1) == 0) {}
    console.data = byte;
}
```

Constructors with lower priorities run first and destructors with lower
priorities last; without a priority, an entry runs after the prioritized
constructors and before the prioritized destructors. The profile's model
names the tables (`cc --print-init-tables`), such as `.init_array` on ELF
and `.CRT$XCU` for MinGW-w64, and the ABI the runtime calls them with; a
function of another ABI is called through a wrapper. Cross itself adds no
startup code: the runtime the program links with calls the tables. GCC
reserves the priorities 0 to 100 for its own runtime libraries.

```x
[[abi("sysv_abi")]] typedef void (*initializer)();

global u32 calls;

[[constructor]]
static void set_up() {
    calls += 1;
}

[[abi("sysv_abi")]]
static void set_up_first() {
    calls += 1;
}

[[constructor(200)]] static initializer first = set_up_first;
```

`cc --print-attributes` lists every attribute, and [targets.md](targets.md)
describes which object formats support each one.

### Declaring call effects

```x
[[effects(none)]] u32 mix(u32 x);
[[effects(reads)]] u32 current_limit();
[[effects(reads(arguments))]] u32 inspect(const u32 *p);
[[effects(reads(arguments), writes(arguments))]] void increment(u32 *p);
[[effects(writes(arguments))]] void fill(u32 *p, u32 value);
[[effects(reads, writes(arguments))]] void copy_settings(u32 *p);
[[effects(reads(inaccessible), writes(inaccessible))]] u32 next_number();
```

Give the read set first, then the write set. Omit an empty set or use
`none` when both are empty. Bare `reads` allows any read. Use
`arguments` for objects the pointer arguments point into, `inaccessible`
for state reached only through calls that may access it, or
`arguments, inaccessible` for both. A read-only call can reuse an earlier
result across branches if its inputs remain unchanged on every path.

Reading a string literal or any part of an object defined with a
`const`-qualified, non-`volatile` type does not count, even under
`effects(none)`. An `alias` needs a known target with such a definition.
Reading through a `const u32 *` parameter still requires `reads(arguments)`
or a broader read set.

For example, `next_number` can keep its state in a function-local `static`
whose address stays within invocations of that function. Each generic
instance has its own object, and a thread-local object qualifies per
thread. A named section is fine as long as its boundaries do not expose
the address. Fixed-address objects and objects declared outside functions
cannot serve as inaccessible state. Calls that access inaccessible state
may share it.

Each form promises normal return and excludes volatile accesses, atomics
and I/O. Repeat the same effects on every prototype and definition.
Exceeding them is undefined behavior. Leave the attribute off if a call
can write an error variable whose address the program can obtain.

## Program entry

`main` and `_start` are ordinary names. On Linux use
`[[abi("linux-start"), noreturn]]` on the function the kernel enters.
Give it the link name `_start`, or select a different symbol with
`ld -e`. The initial stack is aligned and has no return address. An
ordinary x86-64 function expects one, so merely naming it `_start`
misaligns the stack at calls.

This complete program prints its argument list, one argument per line,
including the program name. The system call numbers and registers depend
on the target. The entry and its stack traversal are the same everywhere.
For brevity the example assumes successful, complete writes.

```x
#if $::has_abi("sysv_abi")
#define WRITE 1
#define EXIT 60
[[naked, clobber("rax", "rcx", "r11", "flags", "memory")]]
static void sys(uptr n "rax", uptr a "rdi", const u8 *p "rsi", uptr len "rdx") {
    $::_syscall();
    $::_ret();
}
#elif $::has_abi("aapcs64")
#define WRITE 64
#define EXIT 93
[[naked, clobber("x0", "memory")]]
static void sys(uptr n "x8", uptr a "x0", const u8 *p "x1", uptr len "x2") {
    $::_svc(0);
    $::_ret();
}
#elif $::has_abi("aapcs")
#define WRITE 4
#define EXIT 1
[[naked, clobber("r0", "memory")]]
static void sys(uptr n "r7", uptr a "r0", const u8 *p "r1", uptr len "r2") {
    $::_svc(0);
    $::_ret();
}
#elif $::has_abi("sysv_ppc")
#define WRITE 4
#define EXIT 1
[[naked, clobber("r3", "cr0", "memory")]]
static void sys(uptr n "r0", uptr a "r3", const u8 *p "r4", uptr len "r5") {
    $::_sc();
    $::_blr();
}
#elif $::has_abi("rvx64") || $::has_abi("rvx32")
#define WRITE 64
#define EXIT 93
[[naked, clobber("a0", "a1", "memory")]]
static void sys(uptr n "a7", uptr a "a0", const u8 *p "a1", uptr len "a2") {
    $::_ecall();
    $::_ret();
}
#else
#if $::target::pointer_bytes == 8
#define WRITE 5001
#define EXIT 5058
#elif defined(LINUX_N32)
#define WRITE 6001
#define EXIT 6058
#else
#define WRITE 4004
#define EXIT 4001
#endif
[[naked, clobber("v0", "a3", "memory")]]
static void sys(uptr n "v0", uptr a "a0", const u8 *p "a1", uptr len "a2") {
    register void *link "ra";
    $::_syscall();
    $::_jr(link);
}
#endif

[[always_inline]]
static void print(const u8 *s) {
    uptr len = 0;
    while (s[len]) len++;
    sys(WRITE, 1, s, len);
    u8 nl = '\n';
    sys(WRITE, 1, &nl, 1);
}

[[always_inline, noreturn]]
static void exit(uptr status) {
    sys(EXIT, status, (const u8 *)0, 0);
    $::trap();
}
[[abi("linux-start"), noreturn, link_name("_start"), variadic(void *ap "va_list")]]
global void start(uptr argc, ...) {
    for (uptr i = 0; i < argc; i++) print($::variadic_next(ap, const u8 *));
    exit(0);
}
```

Save it as `args.x`. On MIPS Linux n32, add `-DLINUX_N32` to select
the n32 system call numbers. For example, on x86-64 Linux run

```sh
cc -target x86_64-unknown-linux-gnu -O2 -c args.x -o args.o
ld -static -e _start args.o -o args
./args red blue
```

Use `uptr` even for the count. The initial `va_list` points at `argv[0]`.
After the last argument, read and discard one null pointer. Then read
environment strings until the next null pointer. The auxiliary vector
follows as pairs of `uptr` words, a type and a value, ending with type zero.
A program that needs none of this can define `global void start()`.

End the entry with a nonreturning call, trap or infinite loop. A return
or fallthrough is an error. Use an ordinary helper for code you need to
call. `naked` still leaves all frame management to the programmer.
See [Linux process entry](targets.md#linux-process-entry) for the machine
state and [console images](consoles.md) for other loaders.
