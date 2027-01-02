# The Cross Programming Language

Draft language specification, version 0.9

This is a pre-1.0 draft. Drafts do not promise source or binary compatibility
with one another; an implementation targets its advertised draft, not a mixture
of drafts. The compiler implements part of this draft; [targets.md](targets.md)
lists its current limitations.

## Scope and conformance

Cross (**x**) is a low-level ahead-of-time language. Source files use `.x`;
the public tools are `cpp` (Cross preprocessor) and `cc` (Cross compiler).
*Must*, *must not*, *shall*, and *shall not* are normative.

Cross resembles C, but no C or C++ standard is incorporated by reference. This
document defines source semantics, and [models.md](models.md) defines the
compiler-model format; together they are the Cross specification. The
compiler's options are described in [invoke.md](invoke.md). Syntax or behavior
not defined by the specification, a selected target description, or an explicit
implementation extension is invalid; familiarity with another language never
fills a gap.

Cross has no hosted environment or C++ object model. A target description is a
normative part of an implementation and supplies only the facts explicitly
delegated to it: ABIs, register files, instructions, object format, address
spaces, and data-layout details. For the shipped targets, the target description
consists of [targets.md](targets.md), the shipped models described in
[models.md](models.md), and the output of `cc --print-features`,
`--print-instructions`, `--print-registers`, and `--print-abis`.

### Core invariants

These rules override any less-specific text:

1. **Strictly standalone.** Cross supplies no header, library, runtime, startup,
   entry point, or reserved external symbol. Generated code requires no
   undefined symbol that the source does not name. For an operation without
   a machine instruction, the compiler may define and call a private routine
   in the same object, shared across expressions and functions. A `naked`
   function contains no such call.
2. **One compiler namespace, one attribute context.** Compiler callables,
   instructions, macros, queries, types, and stream markers are rooted at
   `$::`. Attributes are contextual names inside `[[...]]` and never use that
   prefix.
3. **Cross-to-Cross preprocessing.** `cpp` performs lexical inclusion,
   conditionals, and source-macro expansion. It preserves namespace and
   `using` syntax; semantic resolution and link-name construction belong to
   `cc`. Its output is Cross, never C.
4. **Forward by default.** A file-scope declaration allocates nothing unless it
   has an initializer/body or is a `static` or `global` object definition.
5. **Result-bearing parameters.** An omitted parameter mode is `in`. `in`,
   `out`, and `inout` select boundary copy-in/copy-out; `const` controls local
   immutability. Each parameter is a distinct cell and copy-out occurs only on
   normal return.
6. **Cross-first external ABI.** Dynamic ABIs exist only within a compilation
   group. Global, unresolved, and indirect calls use the target's stable Cross
   ABI by default. A platform C ABI or complete manual ABI is explicit.
7. **Typed machine access.** Hardware built-ins expose target semantics and
   constraints to optimization. Runtime-free intrinsics use a documented
   instruction sequence. Only numerical operations may use the private
   routines of rule 1.
8. **Target facts are normative.** Unsupported target-dependent operations are
   diagnosed; they are not implemented by hidden runtime fallback.
9. **Stage-polymorphic functions.** An ordinary visible call may be evaluated
   during translation when its inputs and effects permit; otherwise it remains
   a runtime call. `$::eval`, `$::runtime`, `eval_only`, and
   `runtime_only` make that choice mandatory.
10. **Explicit generation.** Source generation occurs at a visible `name!`
    invocation or a lexically activated syntax prefix. `$::quote` and
    `$::unquote` construct a replacement inside its declared boundary; they
    do not perform ambient rewriting.
11. **No host ambient state.** Translation-time code has no implicit access to
    files, environment variables, clocks, randomness, processes, networks, or
    compiler-private state. `$::embed` is the sole core operation that reads one
    explicitly named, dependency-tracked host file, and `$::io::write` the sole
    operation with an effect: it writes standard output or an output that the
    command declares, and only while an evaluation item runs.
12. **Generated code layout.** The compiler may reorder or share blocks
    and function tails and give equivalent functions one body whenever
    the program cannot observe the difference. Only an explicit option
    can waive an observable distinction. A `naked` body stays as written.

### Terms

| Term | Meaning |
| --- | --- |
| primary input | One `.x` file named to `cc`, including textually included files. |
| source unit | One primary input after preprocessing; bounds `static` visibility. |
| compilation group | The source units of one `cc` command, or of one group that the command names; bounds dynamic ABI and undecorated-definition visibility. |
| visible implementation | A compatible definition resolvable for a direct call in the compilation group. |
| normal return | Return through the managed Cross epilogue, including fallthrough from `void`; excludes traps, non-local transfers, and raw returns. |
| translation-time value | A typed value known by `cc` without executing the output program. |
| translation-only function | An explicit `eval_only` function, procedural macro, syntax expander, or translation-only helper (a function whose signature uses a `$::meta` type); it runs only during translation. |
| runtime expression | An expression emitted into the output program rather than executed by `cc`. |
| token tree | A balanced delimiter group and its contents; each construct specifies its permitted outer delimiters. |
| compiler model | A declarative ABI, mangling, optimization, profile, or debug entry loaded from a model file ([models.md](models.md)); never Cross source or executable code. |
| registered ABI | An ABI defined by a loaded compiler model, as opposed to a dynamic or manual ABI. |
| target registry | The facts about the selected target that `cc` and the loaded models provide: register views, instruction forms and their effects, address spaces, ABIs, and options. `cc --print-registers`, `--print-instructions`, `--print-abis`, and `--print-options=target` list them. |

### The language in one page

This example uses no implicit library or runtime:

```x
static u64 square(in u64 value) {
    return value * value;
}

global u64 answer = square(6) + 6; // `cc` stores 42

global u64 calculate(in u64 input) {
    u64 known = square(8);          // normally becomes 64
    u64 later = square(input);      // remains a call when `input` is unknown
    return known + later;
}
```

These rules explain most Cross code:

| Source form | Meaning |
| --- | --- |
| `static` / `global` | Select source-unit-private / linker-visible linkage. Either spelling defines an object even without an initializer; a function still needs a body to be a definition. |
| `in` / `out` / `inout` | Copy a parameter in / out / both. An omitted mode means `in`; top-level `const` makes the callee's cell immutable. |
| `$::name` | Use a compiler-owned feature. Cross itself provides no ordinary function or library name. |
| `[[name(args)]]` | Apply a contextual compiler attribute; attribute names omit `$::`. |
| `$::eval(x)` / `$::runtime(x)` | Require translation-time evaluation / keep the operand as runtime code. Ordinary calls choose automatically. |
| `$::eval(f());` at file scope | Run `f()` once during translation, for its effects, such as `$::io::write`. |
| `transform! { tokens }` | Give one explicit token tree to a user procedural macro and splice its result at that position. |
| `syntax flow::unless;` | Activate a declared syntax prefix for subsequent source in this lexical scope. |
| `$::embed("asset.bin")` | Read one declared file into translation-only bytes; materialize them in an eligible static byte array. |

Types say their size: `i32`, `u64`, `f32`, and so on. `iptr` and `uptr` are
pointer-width integers. `fptr` is the pointer-width *numeric floating type*; it
is not a pointer and does not mean “stored in a floating-point register.”
Physical register placement is an ABI/location choice independent of value
type.

### Canonical spelling for readers and generators

The following style is non-normative, but examples, formatters, and
source generators should follow it:

- write the parameter mode when an interface's dataflow should be immediately
  visible, especially for `out` and `inout`;
- use exact-width types and suffix interface-sensitive literals (`4u32`,
  `0iptr`);
- put one declaration or statement on a line and always use braces for a
  controlled statement;
- qualify expression/type compiler facilities with their complete `$::` name,
  but write contextual attributes without `$::`;
- use `$::eval` only when failure must stop translation and `$::runtime` only
  when the call must remain in emitted code; and
- keep generated syntax inside a visibly named `macro! { ... }` or explicitly
  activated syntax boundary.

These four forms make file-scope ownership explicit:

| Form | Meaning |
| --- | --- |
| `u64 next(in u64 value);` | Forward declaration; defines no function. |
| `u64 next(in u64 value) { ... }` | Definition visible within the compilation group. |
| `static u64 next(in u64 value) { ... }` | Definition private to one source unit. |
| `global u64 next(in u64 value) { ... }` | Definition exported to the linker. |

C syntax that this document does not define is not inherited. When adapting C or
generating Cross, use this direct mapping:

| Familiar spelling | Cross spelling |
| --- | --- |
| `char`, `short`, `int`, `long`, signed/unsigned combinations | An exact type such as `i8`, `u16`, `i32`, or `u64`. |
| `float`, `double`, `_Bool` | `f32`, `f64`, `bool`. |
| `extern T name;` | `T name;`; forward declarations need no storage keyword. |
| `__builtin_name(...)` | The documented `$::name(...)`, if Cross defines an equivalent. |
| `__attribute__`, `__declspec`, `_Alignas` | `[[attribute(...)]]`, for example `[[aligned(16)]]`. |
| `asm` / compiler-specific computed goto | Typed `$::_instruction` calls / a `label` value and `goto value;`. |
| An assumed libc or compiler helper | An explicit user declaration and definition or linked library. |

`cc --print-keywords`, `--print-builtins`, `--print-attributes`,
`--print-features`, `--print-instructions`, and the model and target queries
listed in [invoke.md](invoke.md#inspecting-the-compiler) provide the exact
implemented surface to tools. A generator should query a target-dependent
facility instead of guessing from the target triple.

### Grammar notation

Grammar uses EBNF: `[ x ]` is optional, `{ x }` repeats, `|` separates
alternatives, lowercase names name rules defined in this document, quoted text
is literal source, and `/* ... */` is descriptive text.

## Source text and lexical structure

Cross source is UTF-8. A compiler may ignore one UTF-8 byte-order mark at the
start of a file and must reject a byte-order mark elsewhere. NUL bytes are not
permitted. CRLF and CR are normalized to LF. Space, horizontal tab, vertical
tab, form feed, and newline are whitespace.

`//` begins a comment through the next newline. `/*` begins a comment through
the next `*/`; block comments do not nest. A comment is replaced by one space
before tokens are formed, except that its newlines remain newlines. Comments
are not recognized inside string or character literals.

After preprocessing directives are handled, source is a sequence of:

- identifiers;
- compiler built-in names beginning `$::`;
- integer, floating, character, and UTF-8 string literals;
- punctuators; and
- whitespace, which only separates tokens.

An identifier starts with an ASCII letter or `_` and continues with ASCII
letters, digits, or `_`. Unicode may occur in comments and strings, but not in
identifiers. Adjacent characters form the longest valid token. The punctuators
are:

```text
[ ] ( ) { } . -> ++ -- & * + - ~ ! / % << >> < <= > >=
== != ^ | && || ? : ; ... = *= /= %= += -= <<= >>= &= ^= |=
, # ## ::
```

`#` and `##` are valid only while processing source macros. A source character
that begins no token is an error.

Two consecutive `[` tokens, with or without whitespace between them, open an
*attribute bracket* `[[`, and the two consecutive `]` tokens that balance it
close it as `]]`; every other bracket token is an ordinary `[` or `]`. Thus
`a[b[i]]` closes two subscripts, `[ [packed] ]` is the attribute specifier
`[[packed]]`, and the `[` that delimits a procedural invocation `name![...]`
does not pair with a following `[`. An attribute bracket is valid only where
the grammar admits an attribute specifier or inside balanced tokens; elsewhere,
as in `a[[i]]`, it is an error.

Character and string escapes are `\'`, `\"`, `\\`, `\?`, `\a`, `\b`, `\f`,
`\n`, `\r`, `\t`, `\v`, one to three octal digits, and `\x` followed by one or
more hexadecimal digits. An escape value must fit the destination character
unit. A raw newline cannot occur inside a literal. Backslash immediately
followed by a normalized newline removes both characters before tokenization.

The following list is the complete set of reserved keywords:

```text
bool      break     case      const     continue   default    do
else      enum      f32       f64       f80        f128       for        fptr
global    goto      i8        i16       i32        i64        i128       if
in        inline    inout     iptr      label      namespace out
register  restrict  return    sizeof    stack      static    struct
switch    syntax    typedef   typeof    u8         u16       u32       u64
union     u128      uptr      using     void       volatile  while
```

A reserved keyword cannot name a declared entity, member, parameter, generic
parameter, tag, enumerator, label, or namespace. Neither can `_`, which is not
a keyword but the discard of an `out` argument (see “Abstract parameter
cells”). No other word is reserved. In particular, `auto`, `char`, `double`,
`extern`, `float`, `int`, `long`, `short`, `signed`, `unsigned`, and every
underscore-prefixed compatibility spelling are ordinary identifiers, not type
specifiers or keywords. In particular, `__typeof__` and `typeof_unqual` are
ordinary identifiers. Compiler built-ins use `$::` names. Attribute names
are contextual and consume no keywords either.

The punctuators `::` and `->` have Cross meanings described in this document.
`->` accesses a member through a pointer, as in C; after a function declarator
it introduces a result location.

### The built-in namespace

A built-in name has this lexical form:

```text
builtin_name = "$" "::" identifier { "::" identifier } .
```

Examples are `$::_movabs`, `$::_add`, `$::expect`, and
`$::target::special_operation`. `$::` is a compiler-owned root namespace, not
an ordinary namespace declaration. Every entry has a compiler-defined
category: hardware instruction, runtime-free intrinsic, predefined macro,
compile-time query, target-defined scalar type, compile-time meta type, call
checker, or preprocessed-stream marker. A full name has exactly one category
and shall not collide with an entry in another category.

Every compiler-provided callable operation, macro, query, and
compile-time/target type is named below `$::`. Attributes occupy only the
`[[...]]` grammar context and are listed separately. Core runtime types,
keywords, and punctuation remain language syntax rather than namespace
entries.

A core full name is never shadowed by a target entry. The final component of a
machine-instruction built-in begins with `_`, for example `$::_add`; compiler
intrinsics, queries, and macros do not use that prefix. Machine
built-ins remain instruction-category entries reported by
`$::has_instruction`.

Built-in names are reserved and cannot be declared, defined or redefined as
source macros, imported with `using`, or have their address taken. A program
shall not declare or reopen namespace `$`, and `using $;` is ill-formed. A
target may use nested names below `$::`, but all built-ins remain rooted there.

Cross defines no `__builtin_*` function namespace and reserves no identifier
merely because it begins with one or two underscores. Compiler-owned source
names use `$::` instead.

No other source identifier may contain `$`.

## Core program syntax and execution

This section defines the C-shaped part of Cross. Later sections refine it for
namespaces, parameter modes, ABIs, labels, translation-time execution, and
machine operations.

### Declarations and declarators

A declaration introduces one or more names with a type. A name is visible from
the end of its declarator; Cross has no implicit declarations. The common
forms read as follows:

```x
u32 value;                         // object
const u8 *text;                    // pointer to const u8
u8 buffer[256];                    // array
u64 hash(in const u8 *text);       // function
u64 (*operation)(in u64 value);    // pointer to function
typedef u64 word;                  // type alias
```

Parentheses in a declarator override binding. Postfix `[]` and `()` bind more
tightly than prefix `*`, so `T *a[N]` is an array of pointers and
`T (*p)[N]` is a pointer to an array. Every array bound except an omitted first
bound must be a positive integer expression. An omitted first bound in an
initialized array is inferred from the initializer; in a file- or
namespace-scope declaration without an initializer it declares an incomplete
array type, which indexing and decay may use, which `sizeof` may not, and
which a definition of the same object in the compilation group completes.
File-scope array bounds are translation-time values. A runtime block-scope
bound creates a variable-length array under the managed-frame rules.

The type specifier `typeof(expression)` denotes the type of the operand
before lvalue conversion, array decay or conversion of a function designator
to a pointer. `typeof(type_name)` denotes the named type. Either form may
stand wherever a typedef name may supply a type, including in another type
name. Further qualifiers, attributes and declarators apply as to a typedef
name. The usual adjustments of array and function parameters still apply.

The operand is unevaluated as in `sizeof`. Names must resolve and the
expression must be well typed. The operand makes no call, reads or writes no
object, requires no prior assignment and performs no parameter transfer.
Naming an object or function this way does not require a definition. The
declarator being introduced is outside the operand's scope. In particular,
`typeof(x) x` cannot refer to the new `x`. A visible outer declaration
remains visible.

An array retains its bound. A function retains its callable interface,
including the ABI. An object retains its type's `const`, `volatile`, atomic and
`restrict` qualification, pointer address space, byte order, aliasing attribute
and alignment requested by a typedef. Attributes of the declaration alone,
including object or member alignment, storage and linkage, do not follow.
A value has its expression's type, including the conversions within that
expression. Thus `typeof(1)` is `i32` and `typeof(a + b)` includes the usual
arithmetic conversions.

A void expression, a function designator and an incomplete type are valid
operands. A bit-field designator is invalid. Unary `+` or a cast gives a
value instead, as in `typeof(+s.f)`. A variable-length array may supply its
saved extent for a new automatic array or a size query. A use that would
have to evaluate a runtime bound again, or requires an unavailable extent,
is invalid.

`const`, `volatile`, and `restrict` qualify the type immediately built at their
declarator position. A record member inherits the record lvalue's `const`
and `volatile`. On an array these qualifiers apply to its element type
through every array dimension, including when a typedef names the array.
A `const` object cannot be changed through that qualified
lvalue, and modifying an object whose definition has a `const`-qualified type
is undefined. `volatile` and `restrict` have the contracts defined later.
`typedef` declares aliases, not objects. An alias does not create a distinct
type, except that an alias declared with `aligned` is distinct for layout only,
as described under alignment and packing.

`struct`, `union`, and `enum` tags occupy a tag-name space; a record or union
tag may carry a generic parameter list (see “Generic records and unions”). A
structure stores members in declaration order; a union overlays all members at
offset zero. Members may be objects, arrays, records, or bit-fields, but not
functions, incomplete objects, or variable-length arrays; the last member of a
structure may omit its array bound (see “Flexible array members”). A record is
complete after its closing `}`. A pointer may refer to an incomplete type.
Defining an object or accessing its value requires a complete type; a
file-scope object forward declaration need not have one.

```x
struct point {
    i32 x;
    i32 y;
};

union bits {
    u64 integer;
    f64 floating;
};
```

Objects have size, alignment, storage duration, lifetime, and a sequence of
`u8` object-representation bytes. Distinct live non-bit-field objects occupy
disjoint bytes unless they are union members. Padding bytes have unspecified
values. Reading an indeterminate non-byte value is undefined. Copying its
representation through `u8` is permitted. A machine instruction that writes
its destination only in part or on a condition starts with the destination
object's value. This is not a read of an indeterminate value. Bytes the
instruction leaves unchanged retain their previous state, including any
indeterminate bytes.

### Definitions and initialization

A block-scope object declaration is a definition. Its lifetime begins when
execution reaches the declaration and ends when its block exits. A file-scope
definition and a block-scope `static` definition have static duration.
Linkage and the exact file-scope definition rules appear under
“Declarations, definitions, and linkage.”

A scalar initializer is one assignment expression. An aggregate initializer is
a brace-enclosed, comma-separated list. Entries initialize successive members
or elements; `.member = value` and `[constant_index] = value` select a
destination and reset the successive position after it. A nested brace list
initializes a nested aggregate. An entry whose value is an expression rather
than a brace list initializes a record, union, or array destination as a whole
with that value; an array value, other than a string for a `u8` array, has the
destination's array type and is not converted to a pointer. Entries are
evaluated in source order, each once.
Missing members/elements and padding are zero initialized, except that a brace
initializer of a structure declared `exhaustive` must initialize each member
other than an unnamed bit-field, by position, by designator, or through a
base; an embedded member is initialized by an entry for it or for a member
promoted from it.

A nested aggregate needs braces or a value of its type: a flat list is not
spread over it. The one exception is the list whose only entry is the literal
`0`, which for an aggregate whose first member or element is itself an
aggregate or a vector means `{ {} }`. So `{0}` zero initializes every
aggregate, as in C.

An array designator `[first ... last]` selects every element in the inclusive
range. Both bounds shall be nonnegative translation-time integer constants,
`first <= last`, and within the array's bound; an omitted outer bound is
inferred through `last`. A range may occur at any array step of a designator
chain and combines with member and other array designators. The next
positional entry follows the last selected outer element. The initializer
value is evaluated once, including its effects in an automatic initializer,
and copied to every selected destination. For a brace-list value, each
explicit value within that list is evaluated once. Overlapping ranges follow
the duplicate and overlap rules below, as other designators do.

```x
u32 weights[8] = { [1 ... 3] = 5, [6] = 9 };
struct cell { i32 value; };
struct cell grid[4] = { [0 ... 2].value = 7, [3] = { 11 } };
```

The first entry of a brace list, without a designator, whose value is not a
brace list and has the list's own record, union, or array type, qualifiers
aside, is the list's *base*: it initializes the whole destination, and only
designated entries may follow it. An array base is not converted to a pointer
and gives an omitted outer bound. In a brace list that initializes a `u8`
array, a string literal as the first entry, without a designator, is the base:
it initializes the array as that string does and gives an omitted bound. A
variable-length array has no base.

A later entry may initialize a part of an object that an earlier entry of the
same list initialized from a value, the base or an entry whose value is an
expression: that part takes the later entry's value, the rest keeps the earlier
value, and a union whose member the later entry initializes takes that member,
its other bytes zero. A zero-initialized union with no explicit member
selection has its first initializable member active. An entry with a range designator likewise acts as a base
for each element its ranges select: a later entry of the same list may
initialize such an element or a part of it, and the rest of the element keeps
the range entry's value, also when that value is a brace list. Excess entries,
invalid member names, and out-of-range indices are errors, as is any other
entry that initializes an object, or part of one, that an earlier entry of the
same initializer initialized: a repeated designator, a part of an object that
an earlier nested brace list initialized (the list initializes its whole
destination), an object a part of which an earlier entry initialized, and a
second member of one union.

```x
struct point { i32 x; i32 y; };
struct segment { struct point from; struct point to; };

static const struct segment base = { { 1, 2 }, { 3, 4 } };
static const struct segment moved = { base, .to.y = 8 };         // { 1, 2 }, { 3, 8 }
static const struct segment reset = { base, .to = { .x = 9 } };  // { 1, 2 }, { 9, 0 }
static const struct segment start = { .from = base.to, .from.x = 0 };
u8 name[8] = { "abc", [1] = 'X' };                               // "aXc"
u8 levels[8] = { [0 ... 7] = 1, [5] = 4 };                       // 1, 1, 1, 1, 1, 4, 1, 1
// path[1] is { 1, 2 }, { 0, 5 }; route[1] is { 0, 7 }, { 6, 0 }.
static const struct segment path[3] = { [0 ... 2] = base, [1].to = { .y = 5 } };
static const struct segment route[2] = { [0 ... 1] = { .to.x = 6 }, [1].from.y = 7 };
```

A brace list initializes a fixed vector as it would an array of the vector's
lanes: entries fill successive lanes from lane 0, index and range designators
select lanes, the remaining lanes are zero, and a first entry of the vector's
own type is the list's base. A later entry may also replace a lane of a vector
that an earlier entry initialized from a value. A scalable vector has no brace
list.

```x
typedef i32 word4 [[vector_size(16)]];
static const word4 steps = { 0, 1, 2, 3 };
static const word4 moved = { steps, [3] = 9 };       // 0, 1, 2, 9
word4 tail(word4 x) { return x * (word4){ [1 ... 3] = 1 }; }
```

Braces may also enclose an initializer that is one expression, at the top
level or as an entry. `{ value }` initializes a scalar, an object of a scalar
keyword, pointer, `label`, enumeration, or target-registered scalar type, as
`value` does; these braces hold exactly one entry, without a designator, that
is not itself a brace list.

For an automatic variable-length array, the bound is evaluated once before
initialization. The runtime bound must include every explicitly initialized
element (including the terminating zero of a direct `u8` string initializer);
otherwise execution traps before initializer expressions are evaluated. The
whole runtime extent is zero initialized before explicit entries are applied
in source order.

```x
struct point { i32 x; i32 y; };
struct point origin = { .x = 0, .y = 0 };
u32 powers[4] = { 1, 2, [3] = 8 };
u32 answer = { 42 };
struct point unit = { { 1 }, { 0 } };
u8 greeting[] = { "hi" };          // three elements
```

An array of `u8` may be initialized by a UTF-8 string, optionally enclosed in
braces, when the array is large enough for its bytes and terminating zero; an
omitted bound is inferred.
Static-duration initializers must be translation-time values or
target/object-format relocatable address expressions. A subscript in an
address constant may be a translation-time integer expression, including
in an aggregate initializer. A pointer derived from
an integer translation-time value initializes static storage with its address
bits, without a relocation. In a static initializer, an explicit conversion
of a relocatable pointer to a signed or unsigned integer of address width
preserves its relocation, as does conversion back to a pointer. This rule
also applies to the address of a string literal. No initializer invokes a
hidden initialization routine. A static-duration object whose value is all
zero bits may be placed in storage the loader zeroes; `-fzero-init-in-data`
places every such object, including a thread-local one, with the initialized
data instead, so an image patcher can change it.

A *constant object* is a static-duration object defined in the compilation
group with a translation-time initializer, whose type is const-qualified (for
an array, its element type at every level) and neither volatile nor atomic,
and that no declaration makes `weak`, an `alias`, located at a fixed `address`,
or `noinit`. Translation-time evaluation may read a constant object, any
subobject of it, and it through any pointer that designates it; the value read
is the one its initializer gives. The function, object, label, and string
addresses in that value remain relocatable: evaluation may copy, store, and
compare them (see “The translation-time sandbox”), and a static initializer
may use them, but evaluation cannot depend on their emitted values. An
initializer that depends on the value of its own object, directly or through
other constant objects, is an error.

```x
static const u32 widths[] = { 8, 16, 32 };
static const u32 widest = widths[2];
static u8 buffer[widest / 8];
$::static_assert(sizeof(buffer) == 4, "a bound from a constant object");
```

A compound literal `(T){ entries }`, where `T` is a type name, designates an
unnamed object of type `T` initialized as a declaration of `T` with that brace
initializer would be. An omitted first array bound is taken from the
initializer; `T` cannot be a variable-length array type. A compound literal is
an lvalue, modifiable unless its type is `const`, and its address may be taken.
In a block it has automatic storage duration: the object belongs to the
enclosing block and lives until that block exits, and each evaluation of the
compound literal initializes it anew. In the initializer of a static-duration
object outside a function body it has static storage duration, and that
initializer may use its address or its initial value. Elsewhere outside a
function body, as in a static assertion, it exists only during translation.

```x
struct point { i32 x; i32 y; };

static i32 norm1(in struct point p) { return p.x + p.y; }

global const u8 *digits = (const u8[]){ '0', '1', 0 };   // a static object

global i32 shifted(in i32 dx) {
    struct point *p = &(struct point){ .x = dx, .y = 2 };
    p->y += 1;
    return norm1(*p) + norm1((struct point){ 1, 1 });
}
```

### Assignment of objects

The *assignment proof* determines which leaves of an object a function has
assigned at each point of its control flow. A leaf is a member or element of
a type other than a record or array, an array element counting separately
when a translation-time index selects it; a bit-field is assigned per bit.
The proof covers a function's `out` parameter cells, with the rules of
“Parameter modes,” and its automatic objects; its other parameters are
assigned when it starts.

- Each execution of a declaration leaves its object unassigned, and an
  initializer then assigns the whole object. The end of an object's lifetime
  leaves it unassigned.
- A leaf is assigned by an assignment to it or to an enclosing object, by
  passing it or an enclosing object as an `out` argument, or by a store
  through a pointer that the function derived from the object's address. A
  union is assigned by any member.
- A `$::_mnemonic` form assigns its output operand as a whole. A part that
  the instruction keeps, as a load into some lanes of a vector does, is not
  read.
- Where control flow joins, a leaf is assigned if it is assigned on every path
  into the join.

The control flow is that of the statements, `goto` included: a computed
`goto` can reach each label that “Direct and computed goto” admits as its
target. It also follows the operators that select what they evaluate, as in
C# and Java: a leaf is assigned after a condition *when true* or *when false*
if every evaluation that gives the condition that value assigns it. After
`a && b` when true, and before `b`, everything assigned after `a` when true is
assigned; after `a && b` when false, what is assigned both after `a` when
false and after `b` when false. `a || b` is the dual, `!a` exchanges the two
states, and after `c ? x : y` with a given value what is assigned after `x`
and after `y` with that value, where `x` starts from `c` when true and `y`
from `c` when false. Statements branch on these states, so in
`if (!s || parse(s, v) || v < 0) { ... }` the read `v < 0` and the code after
the `if` see `v` assigned by `parse`. Another expression has one state for
both values, except that no evaluation gives a translation-time constant its
other value: after `while (1) { ... }`, only what each `break` leaves
assigned counts. The truth of a stored value, such as `bool ok = get(v);`, is
not tracked.

For an automatic object, a store that may designate more than one object or
position, as through a run-time index, counts as assigning each object it may
designate, and an address that escapes to a call, into memory other than a
pointer object of the function, or into an integer counts as assigning the
object and each object whose address it holds. Copying a record or array as a
whole reads none of its leaves. A read of a leaf that the proof shows
unassigned on every path reads an indeterminate value.

### Values, conversions, and casts

An **lvalue** designates an object or function. Except as the operand of `&`,
`sizeof`, `typeof`, `$::alignof`, or assignment's destination, an object lvalue is read
and becomes a value of the unqualified version of its type: `const`,
`volatile`, `restrict`, and atomic qualification belong to objects, so no
value, arithmetic result, or variadic actual carries them. An array lvalue
becomes a pointer to its first element except under `sizeof`, `typeof`,
`$::alignof`, `&`, and string-array initialization. A function name becomes a
function pointer except under `&` and `typeof`.

Assignment converts the source to the destination type. A cast `(T) value`
requests the same conversion explicitly. Conversions are permitted between
arithmetic types, between compatible pointer types, between `void *` and
object pointers, and between pointers to a record or union and to a type
embedded in it. An explicit cast may also convert between pointers and
sufficiently wide integers as specified below, between any two object pointer
types, including one that discards pointee qualifiers, and between any two
function-pointer types. The result keeps the address; an access through it
follows the alignment, effective-type, and qualifier rules of “Pointer and
object-access model”, and calling through a pointer whose callable interface
differs from the called function's own is undefined unless the target
documents that the two interfaces are physically identical. Apart from a null
pointer constant, function and object pointers convert to each other only where
the target defines it. A scalar converts to `bool` as false when it is numeric zero
or null and true otherwise. Converting to a narrower integer keeps the low
bits; converting an unsigned integer wider zero-extends it; converting a signed
integer wider sign-extends it. Floating/integer conversion truncates toward
zero and is undefined when the finite result is not representable.

An expression of type `void` has no value. It cannot supply an initializer,
assignment source, value-producing cast, argument, or unnamed variadic
argument. If either arm of `?:` has type `void`, both must have type `void`
and the expression has type `void`. A call to a `noreturn` function keeps
its declared result type for this check. A void expression statement and
void return forwarding keep their effects without a value. A cast to `void`,
`(void)expression`, evaluates its operand of any type for its effects and
discards the value. These source constraints also apply in untaken branches
and unevaluated operands.

Initialization, including each entry of a brace initializer, assignment,
arguments, return, and parameter copy-out all use assignment conversion and
permit arithmetic narrowing. Assignment conversion converts a null pointer
constant (see “Pointer and object-access model”) to any pointer type, a
function-pointer type included, and a pointer to an integer only when the
integer type is `bool`; every other conversion between a pointer and an
integer requires a cast. A `label` converts implicitly only to `label` and
`bool`. An implicit pointer conversion may add pointee qualifiers but
cannot discard `const` or `volatile`, change atomic qualification, or convert
unrelated pointee types except through `void *` or to an embedded member's
type (see “Embedded members”). Adding nested pointee qualifiers requires
`const` on every intervening destination pointer; for example, `T **` cannot
become `const T **`.

```x
typedef void (*handler)();

global u32 counter;
global handler on_error = (void *)0;   // C's `NULL` is a null pointer constant

global uptr address(in const u8 *text) {
    const u8 *cursor = 0;              // a null pointer
    if (text != 0) cursor = text;
    bool present = cursor;             // a truth value
    uptr bits = (uptr)cursor;          // not `uptr bits = cursor;`
    u32 *device = (u32 *)0x1000uptr;   // not `u32 *device = 0x1000;`
    if (on_error != (void *)0) on_error();
    return present ? bits + (uptr)device + (uptr)&counter : 0;
}
```

An assignment, initializer, base, or entry whose value is read from an
object of record, union, or array type copies that object into its
destination: the assigned object, or the object or part of one that it
initializes. If the two objects share storage, they must be the same object;
a copy between objects that overlap only partly is undefined. Thus
`*p = *p` is defined. A compound literal is an object of its own:
`*p = (T){ *q }` copies `*q` into the literal and the literal into `*p`, and
neither copy overlaps.

### Conditional pointer result types

After ordinary value conversions, if one arm of `condition ? yes : no` is a
null pointer constant (see “Pointer and object-access model”) and the other has
pointer type, the result is the pointer arm's unqualified value type, and the
constant yields that type's null pointer. Otherwise two pointer arms have the
least qualification-preserving common pointer type described below. The
result type does not depend on the condition's value or arm order; both arms
must satisfy its source constraints even when one is not evaluated.

- Corresponding pointee types must have the same structure, nominal identity
  and array/vector bounds. A genuinely incomplete array is not a wildcard for
  a fixed bound. An extent that requires an expansion context defers only the
  dependent compatibility check; independently different types still fail.
- At corresponding pointee levels, `const` and `volatile` are combined. If a
  deeper qualification is added, every intervening destination pointer is also
  `const`, as required by implicit qualification conversion. Thus `T **` and
  `const T **` join as `const T *const *`, not `const T **`. Atomic
  qualification must agree. No new `restrict` contract is inferred: nested
  `restrict` is retained only where both types have it; top-level value
  qualifiers do not qualify the result pointer value.
- If an arm is already a pointer to `void`, an object-pointer arm may join it
  as a pointer to correspondingly qualified `void`. This bridge applies only
  at the immediate pointee level, never between function and object pointers
  or recursively between `T **` and `void **`. Unrelated object pointers do
  not implicitly become `void *`; an explicit cast can request that choice.
- Function-pointer arms must have the same complete canonical callable
  interface, including ABI, modes, endpoints, cleanup and clobbers. A
  conditional does not choose a function adapter or erase an interface
  difference.
- The outer address space must be the same, or the selected target registry
  must provide a unique least common destination through its declared implicit
  conversions. Nested address spaces must agree. Equal pointer widths alone
  never establish a conversion or common space. Ambiguous or unavailable joins
  require an explicit cast; representability and supported lowering remain
  target requirements.

With one pointer arm and one integer arm, the integer arm must be a null
pointer constant. A nonzero or runtime integer does not establish a common
pointer type, nor does a cast of one to `void *` join a function-pointer arm.

### Expressions and sequencing

The following table is ordered from tightest to loosest binding. Operators on
the same row associate left-to-right except unary, conditional, and assignment,
which associate right-to-left.

| Class | Forms |
| --- | --- |
| primary/postfix | `name`, literal, `(e)`, `(T){...}`, `e[a]`, `e(args)`, `e.m`, `e->m`, `e++`, `e--`, generic `name<...>` or `name::<...>` |
| unary | `++e`, `--e`, `&e`, `*e`, `+e`, `-e`, `~e`, `!e`, `(T)e`, `sizeof e`, `sizeof(T)` |
| multiplicative | `* / %` |
| additive | `+ -` |
| shift | `<< >>` |
| relational | `< <= > >=` |
| equality | `== !=` |
| bitwise AND/XOR/OR | `&`, then `^`, then `|` |
| logical AND/OR | `&&`, then `||` |
| conditional | `condition ? yes : no` |
| assignment | `= *= /= %= += -= <<= >>= &= ^= \|=` |

The six unary operators `&`, `*`, `+`, `-`, `~` and `!` accept a cast expression
as their operand, so `-(u32)value` and `*(u32 *)address` need no extra grouping.
Prefix `++`/`--` and expression-form `sizeof` still take unary expressions.
This grammar does not make a cast result an lvalue or relax operand type rules.

Comma separates declarations, arguments, initializers, generic parameters, and
the expressions of a `for` clause; it is not a Cross expression operator.

Operands and call arguments are evaluated left-to-right. Assignment first
evaluates and remembers its destination, then evaluates its source, then
stores. `&&` evaluates its right operand only when its left operand is true;
`||` only when its left operand is false; `?:` evaluates only its selected
arm. A completed full expression is sequenced before the next full expression.
No operand or argument evaluation is unsequenced.

Arithmetic uses the promoted common type. Integer division truncates toward
zero and remainder has the dividend's sign. Bitwise operators require
integers. A shift requires integer operands; its result has the promoted left
type. Comparisons and logical operators produce `bool`. Prefix update returns
the new value; postfix update returns the old value. Assignment and compound
assignment return the stored lvalue value.

`sizeof(T)` and `sizeof expression` produce `uptr` and do not evaluate the
expression, except that a runtime variable-length-array bound is evaluated when
its type is formed. `sizeof(void)`, `sizeof(function)`, and `sizeof` an
incomplete or scalable-vector type are invalid.

### Operator binding

Cross has no function overloading. A uniquely named ordinary function may bind
one operator spelling to one exact nominal signature:

```x
enum Count [[underlying(u32)]] {
    count_zero,
};

[[operator("+")]]
global enum Count add_counts(
    in enum Count left, in enum Count right) {
    return left;
}

global enum Count combine(
    in enum Count left, in enum Count right) {
    return left + right; // exactly add_counts(left, right)
}
```

The binding key is the operator token, unary/binary arity, and the exact
adjusted operand types. At least one operand must be a direct nominal record,
union, or enumeration type. A pointer to a nominal type is still a pointer, so
a binding cannot replace arithmetic on core scalars or pointers. All operands
are ordinary automatic `in` parameters; the ordinary function result is the
operator expression's result.

Cross permits unary `+ - ~ !` and binary
`+ - * / % << >> & ^ | == != < <= > >=`. It does not bind assignment or
compound assignment, `&&`, `||`, `?:`, address-of, dereference, update,
subscript, call, member access, comma, or any control operation. A binding
function is nonvariadic and nongeneric and has no manual parameter/result
location. It remains directly callable, addressable when its linkage permits,
and compatible with `eval_only`, `runtime_only`, `always_inline`, or ordinary
automatic evaluation.

There is no conversion ranking, fallback candidate set, argument-dependent
lookup, hidden namespace search, or declaration-name overload set. Two
different functions cannot bind the same exact key. Operator binding resolves
before translation-time evaluation and lowers as an ordinary direct call, so
argument order, ABI, effects, standalone rules, and diagnostics are exactly
those of that call. If no exact binding exists, the built-in operator rules
apply.

### Statements and control flow

A function body and every explicit block are compound statements:

```text
{ declaration-or-statement* }
```

A declaration is permitted wherever a statement is permitted. Its name is
visible through the end of that block. Inner declarations may shadow ordinary
outer names; labels use their function-wide label space and are not shadowed.

The statements are:

```text
;
expression ;
{ ... }
if (expression) statement [ else statement ]
switch (expression) statement
while (expression) statement
do statement while (expression) ;
for ([declaration-or-expression-list] ; [expression] ; [expression-list]) statement
break ;
continue ;
return [expression] ;
goto target ;
label:
case constant_expression:
default:
```

Conditions use scalar truth conversion. `while` tests before its body;
`do` tests after it; `for` executes initializer once, then test, body, and
increment in that order. The initializer and increment clauses of `for` may
list several expressions separated by commas, evaluated left to right. `break` exits the nearest loop or switch. `continue`
starts the next iteration of the nearest loop. A non-`void` return requires a
convertible value; a `void` return has none. Falling off a `void` function is a
normal return. Other fallthrough from a value-returning function is undefined.

A switch controlling value is promoted to an integer or enumeration type.
Each case is a distinct representable translation-time constant; at most one
`default` occurs. In a translation-only function, a case value that depends on
the invocation is computed, and checked against the other cases, each time the
switch executes. Control transfers to the selected label and then proceeds
normally until another transfer. A case/default label belongs to the nearest
enclosing switch. A switch shall not transfer control into the scope of a
variably modified object: when a case or default label lies in such a scope,
the switch statement lies in it too.

The selector is evaluated once. If no case matches, control enters `default`,
or leaves the switch if no default exists. These semantics apply at every
optimization setting. A compiler may omit a jump-table range check only when
it proves the index valid or the excluded path undefined. Use
`$::assume(op < 10u32)` for an externally established unsigned range, or
`default: $::unreachable();` when every unmatched value violates the contract.
Neither form inserts a runtime check; a false promise is undefined behavior.

`[[likely]]` and `[[unlikely]]` may precede a statement other than a
declaration, or a label. They take no arguments. They hint that a path
which executes the statement is more or less frequent, respectively, than
one that skips it. For a label, only a jump to that label counts, including
selection by a `switch`. Falling through the label does not count. These
hints do not affect evaluation or require any outcome.

A *fallthrough statement*, `[[fallthrough]];`, is an empty statement that
states that control is meant to continue into the next `case` or `default`
label. It shall be the last statement before such a label of the innermost
enclosing switch: the statement that precedes the label in the switch's
compound body or, recursively, the last statement of a compound statement, a
branch of an `if` statement, or a labeled statement in that position. It has
no other effect.

`goto` and label values have the additional rules in “Labels, code addresses,
and computed goto.” Cross has no `asm`, exception, class, method-call, general
function overload, or implicit coroutine statement.

### Invalid and undefined programs

A **constraint violation** is a source error and requires a diagnostic.
**Undefined behavior** is reached only by executing a well-formed operation
whose stated runtime precondition is false, such as an invalid dereference,
division by zero, signed overflow, or invalid shift. `cc` must diagnose
undefined behavior that it necessarily reaches during required
translation-time evaluation. At runtime the compiler may assume it is not
reached. A target-defined behavior must be documented by the selected target;
an unspecified value may vary without documentation but still obeys every
stated type and safety constraint.

## Types and object model

Cross has records, arrays, pointers, functions, labels, enumerations, and these
scalar keywords. One byte is eight bits.

| Types | Representation |
| --- | --- |
| `bool` | Eight bits; values 0 and 1. |
| `i8/u8`, `i16/u16`, `i32/u32`, `i64/u64`, `i128/u128` | Exact width, no padding; signed range -2^(N-1)..2^(N-1)-1, unsigned range 0..2^N-1. |
| `iptr/uptr` | Signed/unsigned object-pointer width; alias an exact-width type when equal. |
| `f32/f64` | IEC 60559 binary32/binary64. |
| `f80` | x87 extended format: 1 sign bit, 15-bit biased exponent, and an explicit 64-bit significand. |
| `f128` | IEC 60559 binary128: 1 sign bit, 15-bit biased exponent, and 113 bits of precision. |
| `fptr` | Pointer-width numeric floating type: exactly `f32` for 32-bit object pointers and `f64` for 64-bit object pointers; another pointer width requires a target-defined format or a diagnostic. |

A target-registered scalar built-in name, such as
`$::target::patch_address`, is also a type specifier and may appear wherever a
scalar `type_name` is accepted. Its target entry defines representation,
alignment, conversions, permitted operations, and ABI classification. Merely
registering another kind of built-in below `$::target` does not make that name
a type.

Integers are two's-complement; unsigned arithmetic is modulo 2^N. Signed
overflow, minimum/-1 division, invalid shift counts, and unrepresentable signed
left shifts are undefined; right shift of a negative value is target-defined.
The x86-64, MIPS, and AArch64 targets define it as arithmetic (sign-extending)
right shift, including during translation-time evaluation.
Wrapping/saturating/checked operations require user code or instructions. The
registered option `-fwrapv` instead makes signed `+`, `-` (binary and unary),
`*`, and `<<` wrap modulo 2^N, at runtime and during translation-time
evaluation alike; division of the minimum value by -1 and invalid shift counts
remain undefined.

`bool`, 8-bit, and 16-bit integers promote to `i32`. Other integer ranks
increase with width; equal-width signed/unsigned types have equal rank;
pointer-width integers use the rank of their resolved width. Two integer
operands choose a common type as follows:

1. after promotion, equal types remain unchanged;
2. equal signedness selects the higher rank;
3. if the unsigned type's rank is at least the signed type's rank, select the
   unsigned type;
4. otherwise select the signed type when it represents every value of the
   unsigned type, or the corresponding unsigned type when it does not.

Floating rank is exactly `f32 < f64 < f80 < f128`; `fptr` is resolved to its
target numeric type before ranking. Two floating operands use the higher rank.
Mixed integer/floating operands first convert the integer to the floating
operand's type. An implementation shall diagnose an operation for which the
target has no runtime-free lowering.

`i128` and `u128` are ordinary scalar integers, not SIMD vectors. Their object
representation, arithmetic, conversions, comparisons, atomics when registered,
and ABI classification follow the ordinary integer rules. A target without a
single 128-bit arithmetic instruction shall implement the operation under
core invariant 1 or diagnose it. Cross defines
no scalar 256-bit integer. Data-parallel 128/256/512-bit operations use fixed
vector types.

`f80` is the x87 binary extended value format, not a spelling for a platform C
`long double`. Its normal exponent range is -16382 through 16383 and its
precision is 64 bits. It has signed zeros, subnormals, infinities, and NaNs. A
target registers object allocation size, alignment, and padding independently
of the 80 value bits. Noncanonical x87 encodings are not `f80` values.

Ordinary floating expressions round to their nominal result type using
round-to-nearest, ties-to-even; Cross grants no implicit excess precision. The
floating environment is a property of the selected profile
([models.md](models.md#profiles)): which exceptions trap, whether a denormal
operand traps, and whether a denormal result flushes to zero. A masked
environment with gradual underflow is not source observable; the shipped
`n64` profile enables the invalid-operation trap, traps on denormal operands,
and flushes denormal results. Under every profile, translation-time
evaluation follows the declared environment: a result flushes to zero where
the profile says so, and an operation that would trap is not folded, so a
mandatory evaluation of it is diagnosed. `-ffast-math` never introduces an
operation that can trap where the source has none.

What happens to an operation that may raise an enabled trap is the floating
exception behavior of the function that contains it: that of its
`[[fp_exceptions(behavior)]]` attribute, or else the option
`-ffp-exception-behavior=behavior` (`f.fp-exception-behavior`, which a
profile may set and the command line overrides):

- `ignore`, the default: no operation raises an enabled trap. An execution in
  which one does has undefined behavior.
- `maytrap`: the operation is never executed where the source does not
  execute it. When it traps relative to other operations, memory accesses
  included, is unspecified, and one whose result is unused need not execute.
- `strict`: the operation is executed exactly where the source executes it,
  never speculatively and even when its result is unused.

`strict` is stricter than `maytrap`, which is stricter than `ignore`. Where
the environment enables a trap, a function is not inlined into one whose
behavior is less strict, an `always_inline` call that would need that is an
error, and an inlined function's operations take the behavior of the
function they are inlined into.
Floating operations raise the exceptions IEC 60559 specifies: `<`, `<=`, `>`,
and `>=` are signaling comparisons, `==` and `!=` quiet ones, and the truth
value of a floating operand is its quiet comparison with zero; unary `-`,
`$::fabs`, and `$::copysign` raise none; a conversion to an integer that
discards a fraction raises inexact. Under `fp_denormal_operand = "trap"`, an
arithmetic operation, comparison, or conversion with a denormal operand traps.
A literal denotes its rounded value; flushing applies to the results of
arithmetic, square roots, and conversions, not to operations that copy an
operand such as unary `-` and `$::fmin`, and whether tininess is detected
before or after rounding is target-defined. Which NaNs are signaling, the NaN
that an invalid operation produces, and the NaN that an operation or
conversion with a NaN operand produces are target-defined, except that an
operation with more than one NaN operand may produce the NaN that the target's
rule gives for another order of those operands, a multiplication or
division by one, an addition of negative zero, or a subtraction of positive
zero may produce its NaN operand unchanged, and a NaN that comes from a
negated operand may keep the sign it had before the negation;
translation-time evaluation uses
the target's rules. Where a target's FPU may trap on a NaN operand or
leaves the result to the implementation, translation-time evaluation does not
evaluate the operation, so a mandatory evaluation of it is diagnosed. Machine operations that change x87 precision,
rounding, or control state must restore the target default before ordinary
floating code or a managed call. Cross never inserts a hidden
floating-environment helper.

`f128` always denotes binary128, independently of a platform `long double`.
Its literals, object layout, conversions, and ABI classification are available
when the target registers them. Arithmetic is available only when the selected
target supplies a finite inline implementation and
`$::feature::binary128_arithmetic` is present. Storage and bit-preserving copy
do not by themselves require that feature.

### Literal types

| Literal | Type |
| --- | --- |
| Unsuffixed decimal integer | First representable of `i32, i64, i128`. |
| Unsuffixed binary/octal/hex integer | First representable of `i32, u32, i64, u64, i128, u128`. |
| Integer with a `u` or `U` suffix | First representable of `u32, u64, u128`. |
| Integer with `i8/u8/i16/u16/i32/u32/i64/u64/i128/u128/iptr/uptr` suffix | Named type; value must fit. |
| Unsuffixed floating | `f64`; suffix `f32`, `f64`, `f80`, `f128`, or `fptr` selects exactly, and `f` or `F` is `f32`. |
| Character | One character/escape, type `u32`; multicharacter is invalid. |
| UTF-8 string | `const u8[N]`, including zero terminator; adjacent strings concatenate. |

Adjacent string literals also form one where the grammar calls for a
`string_literal`, as in an attribute, a location or the message of
`$::static_assert`. The escapes of each are decoded first. `$::embed`,
`#require` and the clauses of a `syntax` declaration take one token.

A string literal designates a constant array object. Whether distinct string
literals share storage, including one whose contents end another's, is
unspecified.

A decimal floating literal has a decimal point, an exponent, or a floating
suffix; the digits on either side of its point may be omitted, but not on
both, so `.5`, `1.`, and `1e3` are floating literals. In a hexadecimal literal
`f` is a digit before the exponent and a suffix after it. C's suffixes with
`l` (such as `l`, `ul`, and `ull`) and prefixed or wide strings do not exist.
Numeric literals in a generic body must be valid at definition time,
even when the generic is never instantiated.

`true` and `false` are predeclared constants of type `bool` with the values 1
and 0. They are ordinary identifiers: an unqualified use names the constant
only where lookup finds no declaration, so a program may declare either name
or define it as a macro.

### Enumerations

Omitting a record, union, or enumeration tag name requires a definition body.
Such a definition introduces a distinct nominal type without a lookup name
and cannot have a generic parameter list.
Declarators sharing that definition share its type; a separate definition is
distinct even if its members and representation are identical. A typedef may
name the type. Omitting an enumeration's tag does not suppress its enumerator
names: they bind in the declaration's ordinary scope.

An enumeration uses `i32` unless `[[underlying(T)]]` selects another
non-`bool` integer type. Values must fit; constants have the enumeration type;
all declarations agree. The first implicit value is zero and later implicit
values increment the predecessor; duplicates are allowed. Representation,
promotion, arithmetic, bit-fields, and ABI follow the underlying type.

### Bit-fields

A bit-field base is `bool`, an integer, or an enumeration. Width is a
nonnegative integer constant no greater than the base width; zero width requires
an unnamed field. Its declared type fixes signedness and shall not request
alignment. Atomic bit-fields are invalid; allocation, ordering, crossing,
zero-width effects, and whether an unnamed bit-field counts for the alignment
of its structure are target ABI facts.

### Flexible array members

The last member of a structure, after at least one other named member, may be
an array whose first bound is omitted:

```x
struct message {
    u32 length;
    u8 kind;
    u8 text[];
};

$::static_assert($::offsetof(struct message, text) == 5, "after the last member");
$::static_assert(sizeof(struct message) == 8, "without the elements");

u32 sum(in const struct message *m) {
    u32 total = 0;
    for (u32 i = 0; i < m->length; ++i) total += m->text[i];
    return total;
}
```

The array begins at the first offset after the other members that satisfies
its alignment. The size of the structure is that offset rounded up to the
structure's alignment, to which the array's alignment contributes. The
elements are not part of the structure: they may be accessed where the storage
that holds the structure extends over them, and an access to one accesses an
object of the element type, not the structure.

The member designates an array without a bound. It may be indexed, becomes a
pointer to its first element, and may be the operand of `&` and
`$::alignof`, but not of `sizeof`; `$::offsetof` accepts any nonnegative
constant index into it.

Initializing, assigning, copying, passing, or returning the structure covers
none of its elements. Elements that begin within the structure's size lie in
its final padding, and a store to the whole structure leaves them with
unspecified values. An initializer cannot name the member, and an
`exhaustive` structure does not require a value for it. A structure with a
flexible array member cannot be a member of a structure or union or the
element of an array.

### Embedded members

A member declared with a record or union type and no declarator embeds that
type: an anonymous definition such as `struct { i32 a; i32 b; };`, or a named
type such as `struct base;`, a typedef name of a record or union, or a generic
instance. An embedded member is laid out, initialized, and copied like any
member. A named one is designated by its tag or typedef name, which must
differ from the names of the other members, so `w.base` and
`$::offsetof(struct outer, base)` denote it; an anonymous one has no name.

A member access `x.m` or `p->m` that finds no member `m` in its record or
union searches the embedded members breadth first: the shallowest depth at
which a member `m` exists decides, and more than one such member at that
depth is an error at the access. A designator in an initializer may name a
promoted member the same way.

A pointer to a record or union converts implicitly to a pointer to a type
embedded in it at any depth when exactly one member at the shallowest depth
that embeds that type exists; the result points to that member, pointee
qualifiers carry over, and a null pointer converts to a null pointer. An
explicit cast performs the same conversion. A cast from a pointer to an
embedded type to a pointer to a type that embeds it yields a pointer to the
enclosing object; the behavior is undefined unless the operand points to such
an embedded member. Embedding adds no methods, interfaces, or dispatch.

```x
struct entity { f32 x; f32 y; };
struct enemy { struct entity; u32 health; };

f32 advance(struct entity *e, in f32 dx);

global f32 step(struct enemy *foe) {
    return advance(foe, 1.0f32) + foe->y;   // converts foe; promotes y
}
```

### Byte order

`[[byte_order("big")]]` or `[[byte_order("little")]]` on a typedef of an
integer or floating type, or on a record or union definition, declares the
order in which objects of the type store the bytes of their scalars; without
it, scalars use the target's order. The order qualifies the type like an
address space:

- A load through such a type converts the stored bytes to an ordinary value of
  the unqualified type, and a store converts back; both remain single accesses
  for volatility, atomicity, and effective type. On a `bool` or 8-bit
  integer typedef the attribute has no effect. A typedef of an enumeration
  or vector does not accept the attribute. An `f80` object's declared byte
  order applies to its ten-byte value, which precedes its storage padding.
- On a record or union, the order applies to every scalar member, bit-field
  container, and nested record or array member whose type declares no order
  of its own, and bit-fields are allocated as the target's ABI for that byte
  order allocates them (most significant bit first for big-endian ABIs).
  Bit-fields whose effective byte orders differ cannot share a byte.
  Member offsets and sizes do not change. An enumeration member inherits
  the order for its underlying integer representation. Pointer members
  take their representation from their address space. Vectors retain
  their target layout.
- A pointer to a type in one order is not a pointer to the type in another
  order, and taking the address of a scalar member of an ordered record yields
  a pointer to the member's ordered type. An explicit cast between such
  pointers reinterprets the bytes.
- Translation-time evaluation and static initializers use the declared order,
  and lowering uses byte-reversing loads and stores or a finite inline
  sequence.

### Size, alignment, and translation checks

Layout and aggregate passing are target properties. `sizeof` returns `uptr`;
`$::alignof` returns an unevaluated `uptr`; `aligned` requests minimum
alignment. `$::static_assert(constant, string);` requires a nonzero scalar constant and
emits no code. At file or namespace scope and in an ordinary function it is a
declaration-time check: parameter and local values are unavailable, untaken
branches and unused nongeneric functions do not suppress it, and a generic
function's
assertions are checked for each instance. In a translation-only function (an
explicit `eval_only` function, procedural macro, syntax expander, or
translation-only helper) it is instead a statement that executes each time it
is reached,
with that invocation's parameters, locals, and generic arguments, under the
invocation's resource limits; an unreached assertion keeps its source
constraints but is not evaluated.

Atomic and thread-local facilities are attributes;
generic selection and underscore-prefixed compatibility aliases do not exist.

### Function types

A function type includes result/parameter types, each fixed parameter mode and
manual endpoint, result location, stable ABI, clobbers, and cleanup ownership;
parameter names are excluded. Differences are incompatible after ABI aliases
are canonicalized. `()` and `(void)` both mean a zero-parameter prototype;
unprototyped and identifier-list functions do not exist.

After its complete declarator is formed, a parameter of array type adjusts
to a pointer to its element type. The first bound may be omitted. Written
bounds must be positive integer translation-time values, including the
first bound, which does not become part of the function type or constrain
the number of elements passed. Thus `T a[]`, `T a[4]`, and `T *a` declare
the same parameter type, and `T a[][4]` declares a pointer to an array
of four `T`. A parameter of function type adjusts to a pointer to that
function type.

A named ordinary parameter becomes visible after its declarator, including in
later parameters, following result-declarator suffixes and header attributes,
and the body of a definition. Each function declarator has its own parameter
scope; nested callable parameters do not enter the surrounding declarator's
scope, and comma-separated sibling declarators do not share parameter names.
Unevaluated type queries such as `sizeof(input)` may use an earlier parameter's
type in a fixed bound. This does not make that parameter's runtime value a
translation-time constant, or give ordinary parameters the header-wide scope
of generic parameters. Identifiers taken from a macro or syntax-extension input
keep the lookup context they were captured with.

Top-level `const` on an `in` parameter qualifies only the callee's local
parameter cell and is omitted from callable identity, ABI classification, and
mangling descriptors. The defining declarator supplies that cell's local
qualification; another declaration may spell it differently. Qualification of
a pointed-to type remains part of parameter type and compatibility. Other
qualifiers retain their ordinary type and access rules. Likewise, the `aligned`
request of a typedef used as a parameter or result type applies only to the
parameter's callee cell or to the object that receives the result: callable
identity, ABI classification, mangling descriptors, deduction, and
function-pointer compatibility use the base types.

Declarations, definitions, and pointer-to-function declarators can state the
same complete callable contract. A parameter location follows its declarator;
`-> "location"` follows the function suffix to which it belongs. `abi`,
`clobber`, and `stack_cleanup` on a function type describe that callable
component, including when it is nested under a pointer or `typedef`. When
multiple callable components are nested, an attribute after a function suffix
binds to that suffix; a leading callable attribute is valid only when it
selects one unambiguous callable component. Function-only body/code-generation
attributes do not become part of a pointer type. The location strings and
clobber resources are validated against the selected target and ABI model,
never assumed to name a default-profile register.

```x
typedef i32 (*transform_fn)(
    in u64 source "rdi",
    out u64 flags "rdx"
) -> "eax" [[abi("sysv_abi"), clobber("memory")]];
```

The spellings in this example are target-dependent. A target may instead
transport the ordinary result through any declared register, stack endpoint,
or indirect-memory channel. A fixed or address-observable callable interface
is not rewritten by dynamic-ABI optimization. A complete type permits
compatibility checking; it does not imply that an unavailable adapter or tail
transfer can be synthesized.

### Storage selection

| Form | Storage contract |
| --- | --- |
| `T x;` | Compiler-selected automatic storage; may spill. |
| `register T x;` | Register-class while live; no address; cannot spill merely for pressure. |
| `stack T x;` | Distinct addressable managed-frame slot with automatic lifetime. |
| `register T x "reg";` | Hard-bound target register view. |

`register` and `stack` are block-only; `stack` cannot combine with `register`,
`static`, or `global`.
Intersecting hard bindings may not overlap. A hard binding affects storage, not
the function ABI. Impossible register allocation is diagnosed.

A managed local may bind a target's zero register, stack pointer, frame
pointer, or data-base register for reading. Each read observes the value
of that register at that point, including any adjustment of the stack.
An initializer, assignment, update, copy-out, or instruction output that
writes such a binding is an error. This permission does not make the
register available for allocation, clobbers, or interface locations.

## Pointer and object-access model

`&lvalue` produces a pointer to the designated object or function; `*pointer`
designates its target. Object-pointer addition/subtraction scales by the
complete pointed-to type; the integer of a subscript or pointer offset
converts to `iptr` before scaling. Within one array object, pointers may range from its
first element through one past its last element. The one-past pointer may be
formed, compared, and subtracted but not dereferenced. Subtracting two pointers
to versions of one object type that may differ in `const`, `volatile`, and
`restrict` qualification, as comparison also permits, requires positions in
the same array and yields `iptr`. Relational pointer comparison orders the
positions in one object, its one-past position included, by address, as for
its array elements and record members; it has no defined order between
distinct objects. Equality also compares null pointers and the addresses of
distinct objects.

Unary `*` requires a pointer to an object or function type, not `void`. Forming
an incomplete object designator does not read its representation; for example,
`&*p` may retain an incomplete-record pointer. An object value read requires a
complete object type. Function designators remain usable as callees or under
address-taking without an object read. Subscript selection requires a complete
object element type because its offset scales by that type, even when the
selection appears under `&`, `sizeof`, or `$::alignof`. These source constraints
apply before execution, including untaken branches and unevaluated operands.

A **null pointer constant** is a source-constant integer zero (see “Automatic
and explicit evaluation”), or such an expression cast to `void *`, as in C. It
converts implicitly to every pointer type, function-pointer types included,
and the result is that type's null pointer; an integer constant zero cast
explicitly to a pointer type is a null pointer too. A `void *` value that is
not a null pointer constant, such as `(void *)x` for a variable `x` or a
`void *` object holding null, does not convert to a function pointer. `==` and
`!=` permit a pointer operand and a null pointer constant in either order; the
constant is converted to the pointer operand's type before comparison. Other
mixed pointer/integer comparisons are invalid, and two pointer operands
require a common pointer type (see “Conditional pointer result types”). A null
pointer compares unequal to every pointer to an object/function. Object
pointers convert to/from `void *` without changing their address and recover
their original value when converted back. Function and object pointers are
distinct; apart from a null pointer constant, conversion between them, and
explicit conversion between a function pointer and `uptr`, exist only when the
target defines them. The shipped x86-64, MIPS, and AArch64 targets define the
`uptr` conversion as the code address, like `label`.

An object's lifetime begins after its storage and initialization are
established and ends when its block exits, its dynamic stack region is
restored, or program execution ends for static storage. Using a pointer to
access storage outside the pointee object's lifetime is undefined.

An object pointer contains a target address and an address-space identity.
Converting an object pointer to `uptr` produces its target address. Converting
that value, or any representable integer value, to an object pointer produces
an address-derived pointer in the destination type's address space. At translation
time this conversion requires only the integer value and the destination
address-space representation. Cross does
not attach hidden allocation provenance to an address-derived pointer and an
optimizer shall not assume that two pointers with the same address and address
space cannot alias merely because they were derived differently. A pointer to
integer type narrower than `uptr`, or an integer to pointer conversion whose
value is not representable, has target-defined results.

Dereferencing a pointer is valid only when all of the following hold:

- the address range is mapped for that access by a live Cross object or by a
  target, linker-script, operating-system, or device-memory contract;
- the pointer satisfies the pointee type's alignment, unless the access is
  explicitly declared unaligned by a target built-in; a typedef `aligned`
  request that lowers the alignment lowers this requirement, and one that
  raises it neither raises the requirement nor asserts pointee alignment;
- the address space permits the requested read, write, or instruction fetch;
- the access follows the effective-type and qualifier rules below.

An implementation may fetch more bytes than an ordinary read names when
they lie in the same naturally aligned block and that block is no larger
than the smallest unit of memory protection of the target. Such a fetch
is not an access: it cannot fault, it takes no part in a data race, and
the values of the additional bytes do not affect the program. Device
registers need volatile accesses, which cover exactly their object.

Thus forming a pointer such as `(volatile u32 *)0x40001000` is defined; whether
reading it is valid is a property of the selected platform. Forming or
comparing an invalid address is not itself an access. Null representations and
the effect of dereferencing a null pointer remain target-defined only where the
target contract explicitly maps address zero; otherwise null dereference has
undefined behavior.

### Effective type and aliasing

An object declared with a type has that effective type for its lifetime. Raw
allocated storage acquires an effective type when written through a non-byte
lvalue. Storage written only through `i8` or `u8`
lvalues has no acquired effective type; for a later non-modifying access its
effective type is the lvalue type used for that access. An lvalue access must
otherwise use a compatible type, the corresponding signed or unsigned type,
an aggregate containing such a type, or an `i8` or `u8` type. The byte types
may inspect or modify any object representation. For these rules an
enumeration type stands for its underlying integer type, and a type in a
declared byte order is compatible with the same type in any other order.

An object definition with `[[storage]]` provides raw storage with no declared
effective type, so its bytes acquire effective types by the rules above.
The declared type determines its size and alignment (subject to alignment
attributes) and the types of accesses that name it, and the usual alignment,
lifetime, address-space, atomic, and volatile rules apply.

```x
struct point { i32 x; i32 y; };
[[storage, aligned(4)]] static u8 arena[8];

global i32 set_point() {
    struct point *p = (struct point *)arena;
    *p = (struct point){ .x = 1, .y = 2 };
    return p->y;
}
```

A member access `s.m` or `p->m` accesses, besides the member, the record or
union object that its operand designates: `s`, or the object of the type that
`p` points to, also after a pointer conversion, as in `((struct r *)q)->m`. A
chain of member accesses and subscripts of array members, as in `p->a[i].b`,
accesses the object that its outermost operand designates, and a subscript
whose element is a record or union, as in `a[i]` or `p[i]`, accesses that
element. A subscript of an array member selects one of the member's elements,
so `p->a[i] = v;` changes no other member of `*p`. The accessed object must
have the record or union type of the access or a type that may share storage
with it. A record or union type may share storage with itself; with the types
that it holds and those that hold it, as a member or as the element type of an
array member, directly or through such members at any depth; and with the
types that a member of a union holding it holds or is, other than the member
through which the union holds it. Objects of types that may not share storage
do not overlap, and objects of types that may share storage overlap only where
one is a subobject of the other, a member or an array element, directly or at
any depth, or both are subobjects of members of one union; the object that a
definition names is no other object's subobject. A `[[storage]]` definition
names the storage itself, in which objects of other types may reside. A member
access whose operand designates an object of another type accesses an object
of its record or union type at that place, to which this also applies. A
member of byte type accesses its record like any other member: `p->c` for a
`u8` member `c` accesses `*p`, while a byte lvalue that is not a member
access, as in `((u8 *)p)[i]`, may access any object. The rule does not apply
to accesses through a `may_alias` record or union or through its members and
elements. Storage that follows a record object, such as a payload after a
header or the elements of a flexible array member, is not part of it. For
example, given `struct a { u32 tag; f32 x; }` and
`struct b { u32 tag; i16 y; }`, which no union holds,
`p->tag = 1u32; q->tag = 2u32; return p->tag;` returns 1 for `struct a *p` and
`struct b *q` unless `p->tag` and `q->tag` designate the same bytes, which is
undefined. Likewise, given `struct v { i32 x; i32 y; }` and
`struct w { struct v v; i32 z; }`, which no union holds, `q->z = 0;` does not
change `p->y` for `struct v *p` and `struct w *q`, since a `struct v` overlaps
a `struct w` only as its member `v`, and a store to a defined `i32` object
does not change `p->x`.

Reading a non-active union member through the union, in a member access such
as `u.m` or `p->m` whose operand designates the union, is a defined
representation reinterpretation when the bytes form a valid value of that
member and its alignment is satisfied; otherwise the read has undefined
behavior. Any other access to a union's bytes, such as one through a pointer
to a member, must use a type that the rules above allow for one of the
union's members: a store makes that member active, and a read must use a
type that they allow for the active member. User code may instead copy
object-representation bytes through `u8` arrays; no library routine has special
effective-type status merely because it is named `memcpy` or similarly.

During each execution of a block in which a `restrict`-qualified pointer is
declared, if an object that is accessed through a value based on that pointer
is also modified, by any means, every access to it in that block must use a
value based on that pointer; otherwise behavior is undefined. “Based on”
includes copies, pointer arithmetic, and conversions that preserve the
address. For a restricted parameter, the block is that call and the contract
concerns the copied parameter value; it does not grant exclusivity over the
caller object used only as an `out` or `inout` result destination.
`[[may_alias]]` disables effective-type alias assumptions for accesses through
the attributed type, but does not relax alignment, lifetime, address-space,
atomic, or volatile rules.
The attribute follows a typedef's declarator or a record's tag in its
definition, or qualifies a type in a declaration specifier or type name; on a
record definition it qualifies every use of that record type, and accesses to
members and elements of a `may_alias` aggregate are accesses through it. It does not make a distinct
type: compatibility, callable identity, deduction, and mangling ignore it.

A typed memory operand of a `$::_mnemonic` form performs an access through that
operand's lvalue type. An instruction form explicitly documented as a raw or
unaligned memory operation instead uses its target-defined byte access and
does not establish an effective type. Its volatile, atomic, ordering, and
fault behavior must be present in the target registry.

## Atomic and concurrent access

Cross itself creates no threads, but user or platform code may execute Cross
functions concurrently. Within one thread, the expression/statement sequencing
rules establish **sequenced-before**. Two memory accesses **conflict** when
their byte ranges overlap and at least one writes. A release operation
synchronizes with an acquire operation that reads its value (or its release
sequence). **Happens-before** is the transitive closure of sequenced-before and
synchronizes-with. Conflicting accesses in different threads form a data race
when at least one is non-atomic and neither happens before the other; a data
race is undefined behavior. `volatile` does not prevent it.

An atomic-qualified type is written `T [[atomic]]`. An atomic object has one
per-object modification order observed consistently by all threads and shall
be accessed only by atomic operations, except during initialization before it
is published. Its lvalue-to-value conversion is a sequentially consistent
atomic load; simple assignment is a sequentially consistent atomic store; and
compound assignment or increment/decrement is a sequentially consistent atomic
read-modify-write.

The following compiler constants select ordering:

| Order | Contract |
| --- | --- |
| `$::memory::relaxed` | Atomicity and modification order only. |
| `$::memory::acquire` | Later operations cannot move before a successful load/read. |
| `$::memory::release` | Earlier operations cannot move after a store/write. |
| `$::memory::acq_rel` | Both acquire and release; read-modify-write only. |
| `$::memory::seq_cst` | Acquire/release as applicable plus one total order of all sequentially consistent operations. |

Portable runtime-free atomic intrinsics are:

```text
$::atomic_load(pointer, order)
$::atomic_store(pointer, value, order)
$::atomic_exchange(pointer, value, order)
$::atomic_compare_exchange(pointer, expected_pointer, desired,
                            success_order, failure_order)
$::atomic_fetch_add(pointer, value, order)
$::atomic_fetch_sub(pointer, value, order)
$::atomic_fetch_and(pointer, value, order)
$::atomic_fetch_xor(pointer, value, order)
$::atomic_fetch_or(pointer, value, order)
$::atomic_thread_fence(order)
$::atomic_signal_fence(order)
$::atomic_is_lock_free(type-or-expression)
```

The pointer shall point to a suitably aligned atomic-qualified scalar.
`$::atomic_load` returns the read value; `$::atomic_store` returns `void`;
`$::atomic_exchange` and fetch operations return the value before modification.
Fetch arithmetic/bitwise operations require integer objects.
Returned scalar values have the object's unqualified value type; store and
desired-value arguments use ordinary assignment conversion to that type.
Argument counts, pointer/value types and order constraints apply in untaken
branches and unevaluated operands without executing an atomic access.

Compare-exchange compares the object with `*expected_pointer` bit-for-bit. On
success it writes `desired` and returns true. On failure it writes the observed
object value to `*expected_pointer` and returns false. Failure ordering cannot
be `release` or `acq_rel` and cannot be stronger than success ordering.
The expected pointer designates a modifiable, non-atomic object of the same
unqualified value type; it may retain volatile qualification.
A load accepts relaxed/acquire/seq_cst; a store accepts
relaxed/release/seq_cst; read-modify-write accepts every order.

`$::atomic_thread_fence` orders thread-visible memory according to its order.
`$::atomic_signal_fence` is a compiler ordering barrier and emits no instruction
unless the target requires one. `$::atomic_is_lock_free` is a translation-time
`bool` query for the selected type, size, alignment, and target.
Its operand is a type name or one unevaluated scalar expression; no object read,
array/function decay or call execution occurs. Ordinary type-name lookup,
qualification, generic substitution and custom-syntax precedence apply.

Every accepted atomic operation lowers to one instruction or a finite inline
sequence. It never calls a helper, allocates a lock, or refers to hidden state.
If an operation is unavailable for the selected type/alignment/address space,
`cc` diagnoses it. Target-specific coherence scopes and operations remain
available through typed `$::_mnemonic` forms.

An atomic object passed by value follows the normal Cross parameter-cell
model. Copy-in is an atomic load and copy-out is an atomic store, both
sequentially consistent. Operations on the callee's atomic-qualified parameter
cell do not operate directly on the caller's shared object. Pass an atomic
pointer as an `in` parameter to operate on shared storage:

```x
void increment(in u32 [[atomic]] *counter) {
#if $::has_intrinsic($::atomic_fetch_add)
    $::atomic_fetch_add(counter, 1u32, $::memory::relaxed);
#else
#error selected target has no implementation for increment
#endif
}
```

Combining `[[atomic]]` and `volatile` retains both contracts. Atomic object
size, required alignment, lock-free widths, cache-coherence scope, and any
address-space restrictions are target properties. Packed members cannot have
atomic type unless their actual offset satisfies the atomic type's required
alignment.

## Vectors and address spaces

Cross defines fixed and scalable vector types through type attributes. For
example:

```x
typedef u32 u32x4 [[vector_size(16)]];
typedef f32 float4 [[ext_vector_type(4)]];
typedef u32 scalable_u32 [[scalable_vector(4)]];
```

`vector_size(B)` creates a fixed vector whose total size is `B` bytes;
`ext_vector_type(N)` creates a fixed vector of `N` elements. The element type
must be a non-atomic integer, floating, or target-supported scalar type, and
the resulting size must be representable on the target. A fixed vector
can span multiple registers or use scalar lanes. Its size is that of its
lanes, and its natural alignment is the largest power of two that divides the
size, up to the limit of the target or the ABI model. A vector's lane type carries
no `aligned` request; a vector's alignment is its natural one unless the vector
type itself is declared with `aligned`.

Arithmetic, bitwise, shift, and comparison operators apply lane-wise when
meaningful for the element type. Lanes are not promoted: the operators keep
the lane type, so the sum of two vectors of `u8` has `u8` lanes. An integer
lane narrower than 32 bits computes like `i32`, or like `u32` if it is
unsigned, and keeps the low bits of the result. Two vectors whose lanes differ
in type meet in the common floating type by the scalar rules if either is
floating; otherwise in the wider lane type, and in the unsigned one if both
have the same width. A shift has the lane type of its left operand. Its count
may be a scalar or vector of any integer type; a count that is negative or not
below the width of a lane has undefined behavior. A comparison gives signed
integer lanes of the operands' width, with all zero bits for false and all one
bits for true.

A fixed integer vector can select between two fixed vectors with `?:`.
One arm may be a scalar that fills the lanes of the other arm. The
selector and result have the same lane count and lane width. Evaluate
the selector and both arms in order. Each nonzero lane chooses the
first arm, each zero the second.
For example, `a > b ? a : b` selects the larger of each pair.

A scalar beside a vector, also as the left operand of a shift or as an arm of
`?:`, takes the type of the lanes and fills them. It must be known to keep its
value there. An integer does in an integer lane of at least its width, whatever
the signs, and in a floating lane whose significand holds every value of its
type; a floating scalar does in a floating lane of at least its precision. An
integer constant expression whose value the lane type, or the integer type of
its width with the other sign, represents and a floating literal that converts
exactly are accepted too. Any other scalar requires a cast. Scalar-to-vector
conversion otherwise splats the scalar only when the conversion is permitted
by the scalar rules. Assigning or casting
one fixed vector to another converts corresponding lanes. The lane counts
must match even when the two vectors occupy different numbers of bytes.

`scalable_vector(N)` creates a target-scalable vector with at least `N` lanes.
It has no compile-time `sizeof`, cannot be a structure or union member, cannot
be an array element, and cannot be passed through an unprototyped or variadic
interface. It may cross a call only through a stable ABI that explicitly
supports that scalable type or through compatible manual locations.

Lane indexing is zero-based. An out-of-range fixed-vector constant index is
ill-formed; an out-of-range runtime index has undefined behavior.
Target-specific vector element types are advertised
through feature queries rather than assumed by portable Cross code.

An address-space-qualified pointee type uses
`[[address_space(N)]]`, where `N` is an address-space number from the target
registry, or `[[address_space("NAME")]]`, where `NAME` is an
`address_space` model entry ([models.md](models.md#address-space-entries)):

```text
volatile u32 [[address_space(1)]] *device_status;
```

Address space is part of the pointer type and function type. Implicit
conversion between distinct non-generic address spaces is not permitted.
Conversions involving a target-declared generic address space follow the
target registry; all other conversions require an explicit cast and remain
valid only if the target declares the address representable in the destination
space. Each address-space entry specifies pointer width, null representation,
permitted operations, volatility defaults if any, and ABI lowering. Dynamic
ABI allocation may use such a type only when caller and callee use the same
address-space entry.

A model entry may give its space a stored width, a base, and a byte order.
A pointer into such a space is stored in that width and byte order as the
distance of its target from the base, and a stored zero is its null pointer.
It converts implicitly to a pointer to the same pointee in the generic space
by adding the base; a pointer in the generic space converts into the space
only by an explicit cast, which subtracts the base. A distance the width
cannot represent is an error in translation-time evaluation and undefined at
run time, where optional instrumentation may check it and execute
`$::trap()`. Arithmetic, comparison, and subtraction of such pointers work on
distances, and an access through one converts it first. Conversion
preserves null. A non-null address equal to the base has no representation
in the space, because zero is reserved for null. Integer casts into a named
space express distances. Static initializers can store such a distance
directly, including in a space whose base is read at run time. An initializer
that needs to compute a distance must be able to do so at translation time.

## Volatile access and data layout

### Volatile

A read or write through a volatile-qualified lvalue is a **volatile access**;
taking its address, `sizeof`, and `$::alignof` are not. Each scalar
non-bit-field access emits one target sequence covering exactly that object's
bytes. It is never deleted, duplicated, combined, or widened. A target lacking
the required width may split the access only with documented widths and order.

Aggregate and bit-field accesses may use multiple operations; a bit-field write
may touch its allocation unit. Volatile accesses preserve Cross sequencing,
including left-to-right argument order and ordering against instructions or
calls with a `"memory"` effect. `volatile` alone supplies no atomicity,
inter-thread synchronization, fence, cache maintenance, or device barrier.

Parameter copy-in/out performs the corresponding volatile access. A top-level
volatile parameter qualifies only its callee cell and changes no ABI rule. Each
source access to a hard-bound `volatile register` reads or writes that register;
other volatile objects may use any storage preserving these rules.

### Alignment and packing

| Attribute | Valid on | Effect |
| --- | --- | --- |
| `aligned(N)` | Objects, record definitions/members, typedefs, function definitions | Minimum alignment; on a typedef, the alignment, which may be lower than natural; on a function, entry alignment only. |
| `packed` | Complete record definitions and record members | Reduces each affected non-bit-field member's alignment to one byte unless raised by `aligned`. |

`N` is a positive power-of-two integer constant expression, and repeated
requests, including those of an aliased typedef, take their maximum. On an
object, record, or member, the effective alignment is the maximum of the
natural and requested alignments. On a typedef, the request is the type's
alignment and may be lower than its natural alignment. A type whose effective
alignment exceeds its size has its size rounded up to that alignment, so arrays
and record members of the type keep every element aligned; `sizeof` reports
the rounded size. A typedef declared with `aligned` denotes a type that is
distinct for layout only: its size and alignment follow the request, and
objects, arrays, members, and pointer targets of it use that layout; its
values convert, compare, and are passed and returned like the base type, and
the request qualifies storage only. An access through a type whose request
lowers its alignment assumes only that alignment and uses an unaligned-safe
sequence, as a packed member access does; a request that raises the alignment
does not assert a pointer's pointee alignment. `aligned` is invalid on
parameters. The frame, object writer, and linker must preserve every accepted
request or diagnose it.

```x
typedef u32 u32_any [[aligned(1)]];   // a u32 at any address

$::static_assert(sizeof(u32_any) == 4uptr && $::alignof(u32_any) == 1uptr, "lowered");

struct header { u8 tag; u32_any length; };   // length at offset 1, size 5

global u32 read_word(in const u8 *bytes) {
    return *(const u32_any *)bytes;
}
```

A packed record treats each non-zero-width member as packed, but keeps the
alignment that a member's type requests, including a typedef request and the
request of an array member's element type. Members appear in declaration order
at the first offset satisfying effective alignment. Record alignment is the
maximum of one, member alignments, and explicit record alignment; size
includes required tail padding. Union members remain at offset zero and union
size is its largest member rounded to union alignment.

Packing is not recursive: a nested record keeps its internal layout even if its
containing member is under-aligned. Such rooted member access is valid and uses
an unaligned-safe sequence. Packed non-zero-width bit-fields have one-bit
minimum allocation alignment, and one-byte alignment under rules that give
bit-fields whole units of their type; zero-width fields and all allocation-unit
details follow the target bit-field ABI.

`packed` and `aligned(N)` may be combined: packing controls members while
alignment controls the completed record. Repeated `packed` is idempotent;
it is invalid on standalone objects, functions, parameters, pointers, typedefs,
or incomplete records.

Direct packed-member access is valid. Forming a pointer to a potentially
under-aligned member requires a diagnostic; dereferencing it is undefined
unless the actual address satisfies the pointed-to type. A volatile packed
access obeys both contracts and may split, so it does not promise one bus
transaction.

Type-level layout attributes participate in compatibility and external ABI
classification. Interoperating declarations must agree exactly on size,
alignment, offsets, bit-fields, and packing.

## Namespaces and lookup

Objects, functions, typedefs and enumerators share one ordinary name space
in each scope. A name cannot designate different kinds of declarations
in that scope. A conflict is an error with a note at the other declaration.
Tags have a separate name space. File-local `static` declarations in
different source units denote distinct entities.

### Qualified names

Namespace components use portable ASCII identifier spelling:

```text
identifier       = letter { letter | decimal_digit } .
letter           = "A" ... "Z" | "a" ... "z" | "_" .
decimal_digit    = "0" ... "9" .
namespace_name   = identifier { "::" identifier } .
qualified_name   = identifier "::" namespace_name .
absolute_name    = "::" namespace_name .
```

Qualified names are accepted in type names, expressions, tag references,
namespace-member declarations and declarators, and supported macro directives.

An absolute reference such as `::state` or `::device::state` starts in the
global namespace. It skips lexical declarations, enclosing namespaces, and
imports. Absolute references are accepted in expressions, type names, tag
references, and macro uses. Declarators, tag declarations, namespace headers,
and macro definitions use the relative spelling. A macro definition writes
its name without spaces around `::`.

The lexer takes the longest punctuator. `a ::b` is a qualified name, and a
conditional such as `cond ? a : ::b` needs whitespace between `:` and `::`.
The built-in root `$::` retains its own spelling and lookup.

For a relative qualified reference, the first component is resolved from the current
namespace context. Lookup tries the current namespace from innermost to
outermost, then active imports, then the written global spelling. Once a
complete qualified name matches, its final component is not subjected to a
second unqualified lookup. If preprocessing knows no matching declaration, it
preserves the written components as a global qualified spelling; semantic
analysis may subsequently diagnose the reference as undeclared.

### Namespace declarations and membership

```text
NamespaceDeclaration
    = "namespace" namespace_name "{" { ExternalDeclaration } "}" .
```

A namespace declaration is permitted only at file scope. A qualified header is
shorthand for nested namespaces, so `namespace device::uart { ... }` is
equivalent to nested `device` and `uart` blocks. Inside another namespace, all
header components append to the current namespace. Reopening a namespace adds
declarations to the same qualified namespace, but every reopened block is a
new lexical scope.

The current namespace qualifies these file- or namespace-scope names:

- functions and objects;
- typedef names;
- `struct`, `union`, and `enum` tags;
- enumeration constants;
- user-defined macros.

Parameters, block-scope declarations, and record members take unqualified
names. Labels and field designators follow their own grammar. A parameter or
member remains local even when an imported entity uses the same spelling.

There are no anonymous or inline namespaces and no namespace aliases, and a
namespace block cannot appear inside a function.

### Scopes and `using`

Every namespace component creates a lexical scope. Its scope begins after the
opening brace and ends at the matching closing brace. Namespace braces and
`using` declarations remain in preprocessed Cross so later procedural
expansion and semantic lookup retain the exact call-site scope. An included
file is textual input, creates no scope, and inherits the namespace, block, and
import context at its include site.

```text
UsingDeclaration = "using" namespace_name ";" .
```

`using` imports one namespace, not one entity. Its operand is interpreted as a
complete global namespace spelling; a nested namespace must be written in full.
The import is visible from the end of the declaration through the end of its
file, namespace, or compound-block scope. Closing the scope discards it.
Reopening the same namespace does not restore imports from an earlier block.

### Unqualified lookup

For an unqualified identifier at a use site, lookup proceeds in this order:

1. parameters and declarations visible in the current lexical scope;
2. the current namespace, from innermost component to outermost;
3. active imports, from innermost lexical scope to outermost and in source
   declaration order within each scope;
4. the global namespace;
5. the predeclared constants `true` and `false`;
6. no rewrite, leaving the spelling unresolved for semantic analysis.

The first match wins. A later import does not override an earlier import.
Labels, members, field designators, macro parameters, and other grammar-local
names suppress namespace rewriting in their respective roles. Declarations
later in the same fully expanded primary input may participate in namespace
lookup, but this does not waive Cross declaration-before-use requirements.

Cross has no implicit function declarations. Every ordinary call must resolve
to a compatible declaration or visible definition.

## Preprocessing and preserved scopes

`cpp` emits preprocessed Cross accepted by `cc`; integrated preprocessing is
identical. It performs lexical inclusion/conditional/macro work and the limited
scope tracking required for namespace-qualified user macros, but it does not
perform semantic name resolution. Neither tool runs another program or
targets another compiler.

### Processing order

Each primary input has an independent macro environment and is processed in
this fixed order:

1. `-D` and `-U` options and the predefined `$::` macros are applied, `-imacros`
   files are processed, and `-include` files are placed before the input;
2. lines are processed in order: conditional directives are evaluated, an
   `#include` in an active group is replaced by the lines of the file it
   names, which are processed in turn, namespace/`using` syntax is tracked for
   user-macro lookup while its tokens and lexical scopes are preserved, and
   macros are expanded;
3. active `$::embed` forms are recognized and their file dependencies recorded;
4. line markers and preprocessed Cross tokens are emitted.

This order is normative. Macro output and token pasting become ordinary
preprocessed Cross tokens and are parsed by `cc` together with written source.
Only explicit procedural and activated-syntax boundaries execute
translation-time Cross code. Preprocessing does not execute asset transforms.

### Includes

Quoted includes search the including directory, then explicit `-I`/`-isystem`;
angle includes search only explicit directories. An operand in another form is
macro-expanded first and must then have one of the two. Inclusion is textual and
tracked as a dependency. As in C, the directives of a skipped group are
examined only to track conditional nesting, so an `#include` there opens no
file. A file whose `#pragma once` has been processed in an active group is
not included again. Includes nest at most 200 files deep; a deeper nest, such
as an include cycle that no guard ends, is diagnosed.
There are no implicit include directories or deferred unresolved includes.

### User macros

Cross preprocessing supports object-like, function-like, and variadic macros;
argument prescan and rescanning; recursive-expansion prevention;
stringification with `#`; token pasting with `##`; `#define`, `#undef`,
`#if`, `#elif`, `#else`, `#endif`, `#ifdef`, `#ifndef`, `defined`, `#error`,
`#warning`, `#require`, `#line`, and active pragmas. The special replacement token
`$::macro::args`, or C's `__VA_ARGS__`, denotes the variadic arguments of a
variadic macro.

Argument expansion and replacement-list rescanning follow the C rules. Each
parameter uses its fully expanded argument except under `#` or beside `##`,
where it uses the argument's original preprocessing tokens. Stringification
trims surrounding whitespace and replaces each internal whitespace run with
one space. Empty paste operands are placemarkers; pasting one with a token
produces that token, and pasting two produces no token. A pasted token is
rescanned for macro expansion. In a replacement list, each identifier
component of a qualified name is a token of its own for parameter
replacement: after `#define HOOK(fn) dbg::hook::fn`, `HOOK(dprintf)` produces
`dbg::hook::dprintf`. A paste that spells identifiers and `::` in
alternation, such as `dbg::hook::` pasted with `fn`, produces that qualified
name, which is rescanned like written text; any other paste must form one
preprocessing token.

The invoked macro remains enabled during argument expansion and is suppressed
during rescanning of its substituted replacement list. A name suppressed by
that rescan remains unexpanded if its token is substituted or rescanned later.
A function-like name without a following `(` is not an invocation.

Compiler-provided file and line macros are `$::source::file` and
`$::source::line`. No date, time, hosted-environment, or vendor-identity macro
is generated. An unknown active directive is an error unless the target
documents it as a Cross pragma. Redefinition of a user macro replaces its prior
definition; redefining or undefining a compiler-owned `$::` macro is an error.

A macro name is recognized wherever its identifier appears outside a literal,
whatever token follows it, so `case K1:` expands an object-like macro `K1`;
labels are a parser concept. Only `::` followed by an identifier continues a
qualified macro name.

A macro definition's name is relative to the current namespace. For example,
`#define RATE 2` inside `namespace net` defines `net::RATE`, and
`#define net::RATE 2` at file scope defines the same macro before or after a
`namespace net` declaration. Redefinition replaces that namespace member.
Macro uses, `defined`, `#ifdef`, `#ifndef`, and `#undef` use the namespace and
import lookup order above. `#undef` removes the first match, if any. Macro
definitions persist when their namespace closes. Imports expire with their
lexical scope. Replacement text is rescanned in the invocation's scope;
ordinary Cross identifiers in it are unchanged by preprocessing, and macro
parameters are replacement-list locals.

Preprocessing conditions implement unary `+ - ! ~`, multiplicative `* / %`,
additive `+ -`, shifts, relational/equality, bitwise, and logical operators
with the precedence listed for ordinary expressions, over `i64` and `u64`
values. Undefined identifiers evaluate to zero, except `true`, which is one.
Unsigned operations use
modulo 2^64 arithmetic; signed overflow yields the corresponding
two's-complement bit result. Preprocessing expressions have no `?:` operator.

Cross syntax in a branch disabled by a literal `#if 0` or `#if 1` is not
diagnosed. Other conditions are evaluated after namespace tracking, so malformed
Cross syntax in a branch that a macro-dependent condition disables may still be
diagnosed.

`#require condition` asserts one preprocessing condition. Its optional
top-level `, "reason"` follows the condition after macro expansion; the reason
must be one final string literal. Commas nested inside a query's parentheses
are part of that query, not the reason separator. The directive ends at its
logical newline and has no trailing semicolon. It uses exactly the `#if`
expression evaluator and the same resolved target/model queries; it does not
evaluate ordinary Cross functions. A zero result is an error at the directive,
including the reason
when supplied. An inactive branch neither evaluates nor diagnoses its
`#require`. The directive emits no source tokens.

```x
#require $::has_feature($::feature::integer128), "requires 128-bit integers"
#require $::has_abi("sysv_abi")
```

A `$::feature::name` is an argument to `$::has_feature`, not by itself a
Boolean preprocessing macro. Unknown or unavailable queried features return
zero according to the compile-time query contract.

### Preprocessed scope output

Preprocessed output preserves namespace braces, `using` declarations, and
ordinary qualified/unqualified Cross spellings. Consequently an explicit
procedural invocation retains the namespace and active imports of its call
site, and copied call-site identifiers can undergo the same lookup as written
tokens. `cc`, not `cpp`, resolves ordinary declarations/references and assigns
object-file symbols. `link_name` is preserved unchanged.

Macro state and semantic source-unit identity do not leak between primary
inputs. In a multi-input stream, `cpp` emits a compiler-generated
`#$::source::unit "path"` boundary before each primary input, where `path`
is the input's source-unit identity, followed by its normal line marker. `cc`
accepts this boundary in preprocessed Cross verbatim and uses it for `static`
visibility. It is not a source directive and is
rejected when written in a `.x` file. Duplicate global definitions and
conflicting type or tag definitions remain semantic errors (see “Compilation
and separate compilation”); preprocessing does not rename them.

### Source positions and dependency output

`#line N` sets the presumed line number of the next source line in the
current file. `#line N "file"` also sets its presumed file name to the
contents of the string literal. `N` is a sequence of decimal digits with a
value from 1 to 2147483647 inclusive. If the written operands match neither
form, they undergo ordinary macro expansion and must then match one of the
two forms. A skipped group ignores the directive.

`$::source::line`, `$::source::file`, diagnostics, debug line tables, and
the `#line` markers in preprocessed output use presumed positions.
`-ffile-prefix-map` applies to the file macro and debugging information.
Include lookup, dependencies, and primary source-unit identity use the
actual files. Each included file starts at line 1 under its own name and
the including file resumes its own numbering on return.

Diagnostics include file, line, column when known, and reason. A token that
a source-macro expansion produces is located at the macro's invocation, and every
other token keeps its own position, unaffected by comments, line splices, and
expansions earlier on its line.

Dependencies come from the files that active `#include` directives open and
from active, declared `$::embed` operations and never contain temporary paths. `-M` and `-MM`
emit dependencies instead of source; `-MD` and
`-MMD` emit source and a dependency file; `-MF`, `-MT`, and `-MQ` select the
file and target spelling. Spaces and `#` are escaped and `$` is doubled for
Make. `cpp` emits one rule per input; `cc` emits one rule whose targets are its
output and the outputs it declares for `$::io::write`, and whose
prerequisites are every input, response file, included file, and embedded
file of the command.
`-MP` adds a phony target for each prerequisite other than a primary input.
Because there are no implicit system directories, `-MM` is equivalent to
`-M`, and `-MMD` to `-MD`.

### Restrictions

- identifiers and namespace components use portable ASCII identifier spelling;
- macro output is parsed as Cross only after preprocessing and cannot introduce
  new preprocessing directives into the completed directive stream;
- Cross syntax in a branch disabled by a macro-dependent condition may be
  diagnosed;
- there are no trigraphs, and namespace components cannot use universal
  character names.

C++ constructs, C++ namespace variants, and single-entity `using` are rejected
rather than reinterpreted.

## Compile-time execution and generation

`cpp` never executes Cross functions. After preprocessing, `cc` performs
generic instantiation, constant evaluation, and explicit procedural expansion
before generating code. Generated or instantiated Cross is subject to the same
lookup, type, ABI, standalone, and diagnostic rules as written source.

### Automatic and explicit evaluation

Ordinary functions are **stage-polymorphic**. For each visible direct call,
`cc` tries to compute the call while translating. It succeeds when the complete
called path has translation-time inputs and permitted effects. When it cannot,
the unchanged call is emitted for runtime:

```x
u64 hash40(in const u8 *text) {
    u64 value = 0;
    for (uptr i = 0; text[i] != 0; ++i)
        value = (value * 40) + text[i];
    return value;
}

global u64 greeting_hash = hash40("Hello"); // required; stored as a constant

u64 lookup(in const u8 *runtime_text) {
    u64 a = hash40("known");                 // normally computed by `cc`
    u64 b = hash40(runtime_text);            // emitted for runtime
    return a ^ b;
}
```

An opportunistic attempt stops at a call to a weak definition or one the
dynamic loader may replace. Required evaluation uses the visible
definition. A failed opportunistic attempt leaves the runtime
expression in place without a diagnostic.

Evaluation is mandatory in an enumerator, case label, fixed array bound,
attribute constant, static-duration non-relocatable initializer,
generic value argument,
`$::static_assert`, and every other translation-time-only context. A
source-constant check such as a fixed-vector index bound or an
integer-zero-to-null conversion also accepts a direct call to a visible
ordinary helper with constant inputs whose sandboxed evaluation proves the
result, independently of `-fno-eval-calls` and without a purity attribute.
Caller runtime values are never inputs; a call that is not proved leaves the
expression non-constant, but exhausting a budget during the proof is an error.

The staging controls are:

| Form | Meaning |
| --- | --- |
| `$::eval(expression)` | Require the complete expression to become one translation-time value; failure is an error. |
| `$::runtime(expression)` | Do not enter or translation-time-fold any call in the enclosed expression; emit the operand as runtime code. |
| `[[eval_only]]` on a function | Every call must evaluate; the function has no runtime symbol or address. |
| `[[runtime_only]]` on a function | The evaluator never enters the function; direct calls remain runtime calls. |

The two intrinsics each take exactly one expression, have its type and value,
and emit no call themselves; their argument-count constraints apply in untaken
branches and unevaluated operands. `$::runtime` is invalid where a
translation-time-only context evaluates it, cannot have an opaque meta result
even when unevaluated, and its operand cannot evaluate `$::eval` or an eval-only
call; a well-typed occurrence in an unselected branch or unevaluated operand is
permitted. A `$::runtime` operand is a runtime value: a call that takes it as
an input is not computed during translation, and an evaluation that reaches
it fails. `$::eval` may call ordinary or eval-only visible definitions but
fails when it reaches a runtime-only call. Staging is not an optimization
barrier: after `$::runtime` lowers its operand, ordinary runtime constant
folding and inlining may still transform it. The two attributes are mutually
exclusive.

An eval-only function has a visible definition, only `in` parameters, a
non-pointer, non-atomic, non-volatile result, and no `global` linkage. Its name
is valid only as the direct callee of a translation-time call; taking its
address is invalid. A runtime-only function is otherwise ordinary and may have
any supported linkage.

An evaluated ordinary call uses the abstract parameter-cell semantics of
“Functions and result-bearing parameters”: cells are distinct, `out` starts
uninitialized, and normal return saves the ordinary result and then performs
assignment conversion and left-to-right copy-out. A copy-out destination must
be translation-time automatic or allocated storage, including its subobjects;
the discard `_` receives a hidden cell whose value is dropped. Evaluation
failure or a non-normal exit performs no copy-out.

#### The translation-time sandbox

Translation-time execution uses target widths, layout, integer behavior, and
floating formats, never host-language values. It may use scalar and aggregate
values, local objects, pointers to translation-time objects, structured control
flow, recursion, other evaluable calls, and deterministic runtime-free
intrinsics documented as evaluator-capable, and it may modify its own automatic
objects and allocated translation-time buffers. It cannot read runtime or
static state other than constant objects (see “Definitions and
initialization”) or modify either; escape a translation-time pointer; access
volatile or atomic storage; use a machine instruction, patch site,
runtime-only, unresolved, or indirect call, raw label, or explicitly located
local; depend on emitted object addresses; or use any host service other than
the declared `$::embed` file read and, in an evaluation item, `$::io::write`
(see “Evaluation items and output”).

A *translation-time string* is a pointer to `u8` that translation-time
evaluation reads as text. A pointer into a string literal, however the program
obtained it, stands for the rest of that literal without its terminating
zero. A pointer into any other object stands for the bytes before the first
zero.

Translation-time evaluation compares addresses by what the program fixes,
never by emitted addresses. Pointers into one object, its one-past position
included, compare by their positions under `==`, `!=`, `<`, `<=`, `>`, and
`>=`, and subtract as at run time. Pointers into distinct objects compare
unequal, as do pointers to distinct functions; two label values compare equal
when they name one label; and a pointer to an object or function compares
unequal to a null pointer, so it is true as a condition. A comparison that the
layout or linking decides is an error: an order or a difference between
distinct objects; equality between the one-past pointer of one object and a
pointer into another; two distinct string literals, which may share storage;
two distinct labels, which may share a code address; an address-derived
pointer and the address of an object or function; and the address of an
entity that a declaration makes `weak`, an `alias`, or located at a fixed
`address`, or of an object whose size the compilation group does not know,
compared with another entity, or for a weak entity with null.

```x
static const u32 table[4] = { 1, 2, 3, 4 };
static const u32 *const last = &table[3];
$::static_assert(last - table == 3 && last > &table[0], "one object");
```

Source legality is separate from execution effects. Every concrete body is
source-checked: uncalled definitions, untaken branches, and unevaluated
operands keep every name, type, and constraint rule, including meta-intrinsic
argument types and counts and unquote operand types. A well-typed
sandbox-forbidden operation is an error only when execution reaches it;
inherently invalid types or storage, such as static storage for an opaque meta
value, are source errors. Source checking does not execute meta operations to
validate their values, such as a field name, child index, token spelling, or
parsed text.

A source constraint in a translation-only function whose constant depends on
the invocation, such as an integer-zero proof over quoted tokens or an inferred
array extent, is checked by each invocation in its real expansion context
before the body executes, including in untaken branches; a constraint
independent of the invocation is checked at definition, and an unavailable
context never yields an invented constant. Deferral does not widen the
source-constant expression categories. Block assertions in such a function
instead execute when reached (see “Size, alignment, and translation checks”).

Undefined behavior reached by mandatory evaluation is diagnosed. Diagnostics
show the failing expression followed by the translation-time call chain.
Recursion and loops are permitted within documented, adjustable budgets:
`-feval-byte-limit=N` (bytes in one sequence or buffer),
`-feval-memory-limit=N` (total memory of one evaluation),
`-feval-step-limit=N` (evaluated instructions), and `-feval-depth-limit=N`
(call depth), with defaults 16777216, 67108864, 1000000, and 256. Token
provenance, original macro input, embedded file backing, buffers, and
constructed output count toward the memory bound without depending on host
object sizes. Exceeding a budget in a mandatory evaluation or procedural
expansion is an error; an opportunistic attempt may defer to runtime, and it
does after `-feval-opportunistic-step-limit=N` evaluated instructions (default
100000) when that is smaller than the step budget.
`-fno-eval-calls` disables only opportunistic ordinary-call evaluation.

#### Evaluation items and output

At file or namespace scope, `$::eval(expression);` is an *evaluation item*.
It takes no attributes and declares nothing. Its expression is evaluated
during translation as the operand of `$::eval` is, may have type `void`, and
its value is discarded. Names in it are looked up from the item's position
with its namespace and active imports, and it is evaluated after every
declaration of its compilation group is complete, so it may call a function
defined later:

```x
$::eval(report());

[[eval_only]] static void report() {
    $::io::write("-", "generated\n");
}
```

The items of a command run once each, after every source unit of every
compilation group of the command has been analyzed without error: primary
inputs in command-line order, whatever their groups, and the items of one
input in source order. An item that a procedural macro or syntax expansion
produces runs at its invocation's position. An item whose evaluation fails is an error, and
later items do not run.

`$::io::write(name, bytes)` has type `void`. Each argument is a
translation-time string or `$::meta::bytes`. It appends the bytes, unchanged,
to the output `name`: `"-"` is standard output, and any other name is an output
that the command declares (see “`cc`: Cross compiler driver”); writing to an
undeclared name is an error.

An evaluation item reports diagnostics with `$::meta::error`,
`$::meta::warning`, and `$::meta::note`, at spans such as
`$::meta::span(path, line, column)` for a row of a file it reads. An error
fails the item, so later items do not run and the command writes none of
its declared outputs; warnings and notes do not.

An effectful built-in may be called only in the expression of an evaluation
item and in the body of an eval-only function, including an implicitly
eval-only translation-only helper; an ordinary function whose body calls one
is an error at its definition. An effect runs only while an evaluation item is
evaluated: reaching one in another evaluation, such as a required call of an
eval-only function from runtime code, a static initializer, a constant
expression, a procedural expansion, or an opportunistic evaluation, is an
error. Opportunistic evaluation therefore never runs an effect.

### Contexts, hygiene, and identities

Every token and syntax node carries an immutable lexical context: the name
bindings, namespace and `using` imports, and syntax activations visible where
it was written or constructed. Except as the binder rule below and the reparse
of deferred nodes (see “Patterns and captures”) provide, lookup of a name uses
the context its token carries, wherever the token is placed, and later
declarations, imports, or activations never change an existing context.

- **Definition context.** Identifiers written literally in a `$::quote` and
  identifiers constructed by `$::meta::token` or `$::meta::parse` use the
  definition context of the executing macro, expander, or helper at the
  construction site, including a helper's block-scope typedefs and tags: a
  quoted name bound to one denotes that type wherever the output is placed,
  and in a generic helper these are the typedefs and tags of the instance that
  runs.
- **Call-site context.** Tokens copied or unquoted from an invocation's input
  keep the context they were captured with. `$::meta::call_site(identifier)`
  takes a one-identifier token value and returns a token with the same
  spelling, span, and identity whose lookup uses the current invocation's
  call-site context.
- **Fresh identity.** `$::meta::gensym(prefix)` takes a translation-time string
  and returns a one-identifier token with a fresh private identity shared by its
  copies: declarations and references spelled with that token bind to each
  other and collide with nothing else in the compilation group, even when
  prefixes or visible spellings match. The visible spelling is `prefix` with each character that cannot
  appear in an identifier replaced by `_`; an empty result becomes `_`, and `_`
  is prepended to a result that starts with a digit or is a keyword.
- **Construction is not copying.** A constructed token receives a new identity
  and the definition context; text cannot recover a private identity or an
  earlier binding. A copied token keeps its identity, context, and span.
  Constructed tokens default to the enclosing invocation's span; an explicit
  span is kept whole and changes diagnostics only.
- **Binders.** When generated or spliced source is first parsed, its
  declarations bind in the destination scope and bind that fragment's own uses
  of them; free names keep the lookup of their carried context, and unrelated
  destination
  declarations never capture a generated use. Once parsed, bindings are fixed
  through copying, token projection, and relocation.
- **Expansion identity.** Every expansion receives a fresh identity. A
  `$::patch` expression copied from input keeps its identity; one constructed
  by an expansion receives an identity derived from that expansion and its
  output position. Textually including a file in two primary source units
  creates distinct source-unit identities.

### Generic functions and exact inference

A generic function places type and value parameters after its declared name.
A bare identifier declares a type parameter; a typed identifier declares a
value parameter. The parameter list is nonempty and has no trailing comma:

```x
static T choose<T>(in bool first, in T left, in T right) {
    return first ? left : right;
}

static T add_count<T, uptr N>(in T value) {
    $::static_assert(N != 0, "N must be nonzero");
    return value + N;
}

u32 a = choose<u32>(1 == 1, 10u32, 20u32);
u64 b = add_count<u64, 4>(7u64);
```

The generic parameters are in scope throughout the complete declared function
type and definition, including the result type before the name; this does not
make undeclared ordinary type names valid. In a comma-separated declaration,
each declarator has its own generic scope: shared declaration specifiers are
interpreted independently for each declarator, and one declarator's generic
parameters are not visible in its siblings. A macro or syntax invocation in
the shared specifiers still expands once, in source order. Every macro or
syntax invocation in a generic definition expands once, where the definition
appears, with the generic parameters abstract, so a type reflection that
needs a complete type cannot inspect them there; expressions that depend on
generic parameters, such as `sizeof(T)`, are evaluated for each used
instance after substitution.

A generic redeclaration matches type parameters by position, not by name, and
has the same surrounding types and complete callable contract. An array or
vector extent that depends on generic parameters is compared for each used
instance after substitution, so `N + N` and `2uptr * N` agree when their
evaluated extents agree; an omitted extent is incomplete, not a dependent
wildcard.

Record, union, and enumeration definitions in a generic function's header
belong to that function: their tags and enumerators are visible after their
declaration in the header and in the body, do not enter the enclosing
namespace, and each instance owns distinct nominal types even when their
layouts do not depend on generic arguments. A reference without a new
definition selects an already visible outer tag. A redeclaration repeats each
header definition with the same kind, tag, members or enumerators, types, and
attributes, in the same order, and then denotes the same per-instance types.

A value parameter has integer, enumeration, `bool`, `label`, or pointer type,
and its argument is a representable translation-time constant; its type may
be a type parameter of the same list, which each instance checks after
substitution. Value
parameters are never deduced. Type parameters may be deduced at a direct call;
an explicit application supplies all arguments, or an initial sequence of type
arguments with the remaining type arguments deduced. A missing value
argument, an undeduced type
argument, or a conflicting deduction is an error.

An operand of `typeof` is a non-deduced context. An operand that depends on
generic parameters is resolved separately in each instance, including in
record members and function headers. Earlier parameters are visible as for
`sizeof`. In `T pick<T>(T x, typeof(x) y)`, only the first parameter deduces
`T`, then the second takes the type of `x`.

Deduction first resolves the named generic entity, applies the ordinary
array/function parameter adjustments, and obtains each fixed actual's type: for
an `out` or `inout` argument the designator's type, without reading an `out`
value; the discard `_` supplies no type, so a parameter that only `_` would
supply is not deduced. The adjusted formal and actual types are then matched
structurally: every
occurrence of an unbound type parameter must yield the same canonical type,
retaining nominal enumeration and label identity, address spaces, pointer
qualifications, and complete stable callable interfaces; the actual of an `in`
parameter is its argument's value, so its top-level qualifiers are ignored, as
in lvalue conversion. No conversion chooses a deduction. After all arguments
are fixed, ordinary call conversion and mode checks apply, and an explicitly
bound parameter may accept such a conversion. Deduction uses neither an
expected result type nor overload ranking, specialization ranking,
argument-dependent lookup, default generic arguments, best-common-type search,
or implicit selection of a default-profile function-pointer ABI. A callback or
function pointer deduced with a manual or registered stable interface keeps
that interface; an unavailable adapter is diagnosed after deduction. An
actual whose type is an instance of a generic record binds the type parameters
in the formal's argument list structurally, `T` to `u32` for a formal
`struct list<T>` and an actual `struct list<u32>`.

```text
u64 left, right;
u64 selected = choose(1 == 1, left, right); // T = u64
u32 small;
choose(1 == 1, small, right);               // conflicting T deductions
```

After lookup selects a generic entity, `name<...>` is a generic application
wherever the core grammar permits a function designator; otherwise `<` keeps
its comparison meaning. A selected generic commits to parsing its argument
list. `name::<...>` is always a generic application. A top-level `>` ends an
argument list and `>>` closes two; comparisons or shifts inside a value
argument must be parenthesized. This rule is syntactic and independent of
whitespace.

Each used argument list creates one monomorphized instance after substitution
and semantic checking; two identical normalized argument lists denote the same
instance. Declaration-time `$::static_assert` checks and the ordinary
constraints of the substituted
body diagnose invalid instances. Recursive instantiation of the same argument
list denotes the in-progress instance; creating more instances than the
documented, adjustable budgets allow (`-fgeneric-instance-limit=N` and
`-fgeneric-depth-limit=N`) is diagnosed.

A generic declaration has no runtime address, link symbol, or ABI, and its
address cannot be taken without an argument list. An instance is an ordinary
function with the linkage of its declaration, and its address may be taken.
The generic's definition must be visible in every compilation group that uses
it. An instance of a `global` generic is emitted by each such group as a
mergeable definition (the object format's COMDAT group or weak definition), so
separately compiled groups may each instantiate it.

An instance without `link_name` is named by the `generic` rule of the selected
mangling model (see [models.md](models.md#mangling-entries)), which receives
the result of the model's `entity` rule and the ordered, typed generic-argument
descriptors after explicit arguments and deduction have been normalized;
surface spelling does not affect instance identity or its link name. The
shipped `cross` model produces the qualified source name followed by the
readable argument list, for example `mod::choose::<u32>`; assembly syntax
quotes that name when required, and the quotes are not part of the symbol. The
shipped `simple` model uses the `_XN` path encoding followed by `G`, the
decimal argument count, and `_tLspelling` for each type or `_vLspelling` for
each value argument, where `L` is the decimal UTF-8 byte length of the
canonical spelling: `mod::choose::<u32>` begins `_XN3mod6chooseG1_t3u32`.
Mangling model names and rules are unversioned data with no compiler-internal
meaning. A model shared as an external ABI must pin its complete rules and the
descriptor grammar it consumes; an externally consumed instance may use an
explicit `link_name` instead.

### Generic records and unions

A record or union definition may place a generic parameter list after its
tag. The parameter forms and constraints are those of generic functions, and
the parameters are in scope in the member list. A forward declaration of a
generic tag repeats the same parameter list, and a generic tag is declared
before its first use. An anonymous definition and an enumeration cannot be
generic. The member list of a generic record or union may define anonymous
records and unions, which each instance copies, but no named record, union,
or enumeration.

```x
struct list<T> {
    T *items;
    uptr count;
};

static T first<T>(in struct list<T> values) {
    return values.items[0];
}

global u32 use(in u32 *words, in uptr n) {
    struct list<u32> list = { words, n };
    return first(list);
}
```

Every use of a generic tag names all of its arguments, as in `struct list<u32>`
or `struct list<struct list<u8>>`; a type use has no deduction, default
argument, or partial application. After a tag keyword, `name<...>` is always a
generic type application. Each normalized argument list denotes one distinct
nominal type: two spellings of the same canonical arguments denote the same
type, and different argument lists denote unrelated types even when their
layouts agree. An instance is laid out and classified like a written record
with the substituted member types, is complete when its substituted member
list is complete, and may refer to itself through a pointer as an ordinary
record may. Attributes on the definition apply to every instance.

A generic function may use a generic tag with its own parameters, as in
`struct list<T>` above; substitution instantiates the record, and deduction
binds the arguments structurally from an actual's type. The descriptor of an
instance is the record's descriptor with its argument list spelled as in
[models.md](models.md#type-spellings).

### Procedural token macros

A procedural macro generates source at one visible splice point. It has one
token-tree input and returns tokens; callers write `name!`:

```x
[[macro]]
static $::meta::tokens twice(in $::meta::tokens statement) {
    return $::quote {
        $::unquote(statement)
        $::unquote(statement)
    };
}

[[macro]]
static $::meta::tokens checked_item(in $::meta::tokens item) {
    return item;    // a real macro would inspect or rewrite the item
}

global i32 add_two(i32 value) {
    twice! {
        value = value + 1;
    }
    return value;
}

checked_item! {
    static void operation() { /* a complete item can be transformed too */ }
}
```

`[[macro]]` implies `eval_only`. The function is `static`, nongeneric, has
exactly one `in $::meta::tokens` parameter, returns `$::meta::tokens`, and has
no runtime symbol or address. The meta types below `$::meta` (`tokens`, `span`,
`context`, `syntax_match`, `syntax`, `bytes`, and `buffer`) exist only during
translation and have no runtime size, layout, address, or ABI. Any function
with one of them in its signature is a translation-only helper: it must be
declared `static` and is implicitly `eval_only`, with only `in` parameters and
no runtime symbol or
address. Helpers are called directly, may recurse within the evaluation
budgets, and may hold meta values in automatic cells and pass or copy them by
value; pointers, arrays, records, and runtime callable types containing meta
values have no representation, and no runtime or static storage may hold one.
Automatic meta cells may use `maybe_unused`, which does not request storage.

Expansion functions (macros and syntax expanders) and translation-only
helpers accept the hints
`always_inline`, `noinline`, `hot`, `cold`, `no_stack_protector`, and
`no_sanitize`, and redundant `eval_only`, under their ordinary argument and
conflict rules; they create no runtime code.
`noreturn` remains binding: reaching a normal return or fallthrough during
evaluation is an error. Attributes that require an emitted symbol, physical
ABI transport, or machine entry/exit machinery (`abi`, `alias`, `aligned`,
`clobber`, `interrupt`, `link_name`, `naked`, `raw_inline`, `retain`,
`returns_twice`, `section`, `stack_cleanup`, `used`, `variadic`, `visibility`,
`weak`, and `weakref`) are invalid on them.

An invocation is a qualified macro name, `!`, and one balanced `(...)`, `[...]`,
or `{...}` token tree; the delimiters group the input and are not part of it.
A reserved keyword never names a macro, so a keyword followed by `!` never
starts an invocation: `return !(x);` returns the negation of `x`.
The result replaces the complete invocation as a token sequence in the
surrounding source, without an implicit grammar boundary, scope, or
parentheses: it may be empty, contain several items, or supply operators and
other fragments that compose with adjacent tokens, so output `1 + 2` followed
by caller tokens `* 3` means `1 + 2 * 3`. An invocation may also supply a
declarator fragment such as pointer parts, the declared name, an array or
function suffix, or result-location tokens. Token identities, spans, and
contexts are retained; splicing never pastes spellings. The result may contain
further invocations. Expansion order is outermost invocation first, then source
order; cyclic or nonterminating expansion is diagnosed. Macros cannot intercept
an ordinary operator, call, or type outside an explicit `name!` boundary; a
framework defines a private sublanguage inside an explicit token tree or
declares a syntax prefix under the rules below.

`$::quote { ... }` constructs tokens written as Cross source, and
`$::unquote(value)`, valid only inside a quote, inserts a token value or a
syntax node.
Quotation does not splice by itself: there is no `$::emit`, `$::expand`, or
attribute-macro facility. To transform a declaration or statement, put that
complete source inside `name! { ... }`.

The `$::meta` token operations are translation-only. `one` is a
`$::meta::tokens` value with exactly one top-level element; a balanced group or
a structured syntax-node splice counts as one, and empty or multi-element
values are errors where `one` is required. Inspection never executes an
expansion or reparses a structured splice. Every operation in the following
table is required; `concat` and `parse` are the minimum constructors, and
`$::has_intrinsic` reports every additional operation separately.

| Operation | Result and contract |
| --- | --- |
| `$::meta::len(tokens)`, `at(tokens, index)`, `slice(tokens, offset, length)`, `concat(tokens, tokens)` | Count, select, slice, and join top-level elements; `at` returns a one-element `tokens` value. |
| `$::meta::is_kind(one, kind)` | `bool` testing the element's lexical category. This overload does not change syntax-node `is_kind`. |
| `$::meta::spelling(one)` | Immutable `$::meta::bytes` containing a lexical leaf's exact UTF-8 spelling, without a terminator or literal decoding. Groups and structured splices are errors. |
| `$::meta::children(one)` | `$::meta::tokens` containing a balanced group's contents without its delimiters. Nongroups are errors; children retain identities, spans, contexts, and structured splices. |
| `$::meta::delimiter(one)` | A translation-time string: `"()"`, `"[]"`, `"{}"`, or `"[[]]"`. Nongroups are errors. |
| `$::meta::span(one)` | An opaque `$::meta::span`, including a group's delimiters or a structured splice's retained node span. |
| `$::meta::span(path, line, column)` | A `$::meta::span` at a position of any file, such as a row of data read with `$::embed`. `path` is a translation-time string or `$::meta::bytes`, reported as given; `line` counts from 1 or is 0 for the whole file, and `column` counts from 1 or is 0 for none; a span without a line has no column. |
| `$::meta::token(kind, text[, span])` | One lexical leaf, validated against `kind`. `text` is a translation-time string or immutable bytes value. Group delimiters and structured splices cannot be forged. |
| `$::meta::group(delimiters, contents[, span])` | One balanced group around `$::meta::tokens` contents, using one of the four delimiter strings above. Contents retain their provenance and grouping. |
| `$::meta::parse(text)` | Tokens lexed from a translation-time string or a complete immutable bytes value read as UTF-8 source. |
| `$::meta::error(span, message)`, `warning(span, message)`, `note(span, message)` | Translation diagnostics returning `void`; `span` is a `$::meta::span` and `message` a translation-time string or `$::meta::bytes`. An error stops the expansion, while warnings and notes do not. Outside expansions and checkers they report only while an evaluation item is evaluated (“Evaluation items and output”). |

`kind` is one of `"identifier"`, `"builtin"`, `"integer"`, `"floating"`,
`"character"`, `"string"`, `"punctuation"`, `"group"`, and `"splice"`; an
unknown category is an error, and a recognized category different from the
element's yields false. Keywords are lexical identifiers, which does not make
them legal declaration names; `"builtin"` denotes a `$::`-qualified name; grammar
classification is not a token property. `token` accepts only the seven leaf
categories and text that spells exactly one leaf of that kind without
surrounding whitespace or comments; delimiters are constructed only through
`group`, whose contents must already be a balanced sequence. `parse` rejects
zero bytes, invalid UTF-8, invalid lexical input, and unbalanced groups; empty
input yields an empty sequence, and no implicit bytes/string conversion exists.
When an evaluation item calls `$::meta::parse(text)`, the resulting tokens
have the span of the call.
Spelling is public lexical text and never carries private identity; formatting
a literal value is ordinary helper code or quotation, not a conversion by
`token`. To inspect a splice's leaves, project its node with
`$::meta::tokens(node)` first; group extraction does not flatten it. Counts and
indices use target `uptr` under the index rules of “Embedded assets and
translation-time bytes”, and these operations count against the evaluation
budgets.

`$::meta::tokens` and `$::meta::span` name both a type and an operation. Where
the grammar permits either a type or an expression, either name immediately
followed by `(` is the operation call, including in expression statements,
parenthesized and cast probes, layout-query operands, and generic arguments; in
a position that requires a type, and in a named declaration, the name denotes
the type, so `$::meta::span saved;` declares a span and `($::meta::span)value`
is a cast. Parenthesizing the whole call does not make it a type name.

A parsed outer capture does not execute a nested invocation merely to classify
a declarator: when the declarator's structure depends on the fragment, the
bounded capture is deferred until the owner has expanded, as described under
“Patterns and captures”.

A diagnostic in generated source first points to the most specific generated
token, then prints the expansion chain of invocations and definitions; the
chain is part of the diagnostic contract.

### Type reflection

Translation-time code inspects types through `$::meta::type`, an opaque
translation-time value: it may be copied, assigned, and passed between
translation-time functions, and it cannot be stored at run time, converted, or
emitted except through `type_tokens`. Like `$::meta::tokens`, the name denotes
the type in a type position and the operation when followed by `(`.
The tokens may name a type with `typeof`. In particular,
`$::meta::type($::quote { typeof($::unquote(input)) })` reflects the type
of a macro's input expression at the invocation without evaluating it.

| Operation | Result |
| --- | --- |
| `$::meta::type(tokens)` | The type that `tokens` name, resolved where the tokens carry their meaning: tokens copied from a macro's input resolve at the invocation, and tokens written in a quote where the quote is written. Tokens that do not name a type are an error. |
| `$::meta::same_type(a, b)` | `bool`: whether `a` and `b` are the same type; a typedef name denotes the type it aliases. |
| `$::meta::is_type_kind(t, kind)` | `bool` testing whether `t` is a `"void"`, `"bool"`, `"integer"`, `"floating"`, `"pointer"`, `"array"`, `"struct"`, `"union"`, `"enum"`, `"vector"`, `"function"`, or `"label"` type; another kind is an error. |
| `$::meta::size(t)`, `$::meta::align(t)` | `sizeof` and `$::alignof` of a complete type, as `uptr`. |
| `$::meta::bits(t)`, `$::meta::is_signed(t)` | The width in bits, as `u32`, and the signedness of a scalar or enumeration type. |
| `$::meta::member_count(t)` | The number of members of a complete record or union, as `uptr`, counting embedded members and unnamed bit-fields. |
| `$::meta::member_name(t, i)` | The name of member `i` in declaration order as an identifier token, or no tokens for an anonymous embedded member or an unnamed bit-field. |
| `$::meta::member_type(t, i)`, `$::meta::member_offset(t, i)` | Its type and byte offset as `uptr`. For a bit-field, the offset is that of its storage unit as described below. |
| `$::meta::member_bit_offset(t, i)`, `$::meta::member_bit_width(t, i)` | For a bit-field, the position of its least significant bit in the storage unit and its width, both as `u32`. Other members have width zero. |
| `$::meta::element(t)`, `$::meta::count(t)` | The element type and length of an array, which is 0 for an array without a bound, the lane type and lane count of a fixed vector, the pointee of a pointer with count 1, or the underlying type of an enumeration with count 0; `count` is a `uptr`. |
| `$::meta::enumerator_count(t)`, `$::meta::enumerator_name(t, i)` | The enumerators of an enumeration in declaration order; the name is an identifier token. |
| `$::meta::type_tokens(t)` | Tokens that denote `t` wherever they are spliced, with the hygiene of a name written in a quote. |
| `$::meta::type_spelling(t)` | The spelling of `t` for messages, such as `const u8 *`, as `$::meta::bytes`. |

For these queries, read the storage unit as one integer in the field's
byte order. Under [Microsoft's rules](targets.md#bit-fields), the unit is
the whole allocation unit of the declared type, even for a packed field.
Under the other rules, use the naturally aligned unit of the declared
type that contains the field. If the field is packed or that unit would
extend past the end of the record, use only the bytes containing bits of
the field, starting at the first such byte.

A query sees a type as complete where the evaluation runs, so an item macro
invoked after a record's definition can inspect it. An incomplete type where
completeness is needed, an index out of range, and a type of the wrong kind are
errors. Indices follow the index rules of “Embedded assets and
translation-time bytes”. A generic instance is an ordinary type.

```x
[[macro]]
static $::meta::tokens swap_members($::meta::tokens input) {
    $::meta::type t = $::meta::type(input);
    $::meta::tokens body = $::meta::parse("");
    for (uptr i = 0; i < $::meta::member_count(t); ++i) {
        $::meta::type m = $::meta::member_type(t, i);
        $::meta::tokens name = $::meta::member_name(t, i);
        if ($::meta::is_type_kind(m, "integer") && $::meta::size(m) > 1) {
            body = $::meta::concat(body, $::quote {
                p->$::unquote(name) = $::bswap(p->$::unquote(name));
            });
        }
    }
    return $::quote {
        static void to_native($::unquote($::meta::type_tokens(t)) *p) {
            $::unquote(body)
        }
    };
}
```

### Embedded assets and translation-time bytes

`$::embed("path")` names one external input file and yields `$::meta::bytes`
during translation. Ordinary Cross functions may inspect or transform that
value before it initializes an eligible static byte array:

```x
static $::meta::bytes prepare_asset(in $::meta::bytes source) {
    return source; // a real transform would compress or validate the bytes
}

static const u8 logo[] =
    prepare_asset($::embed("assets/logo.png"));
```

This operation is the only core exception to translation-time code's lack of
host-file access. The file is read byte-for-byte; it is not Cross source, is
never preprocessed or decoded, and receives no implicit terminator.
Translation-time code receives bytes, not a resolved host path or a file
handle. Directory enumeration, globs, recursive trees, URLs, and implicit
decompression have no `$::embed` form.

After source-macro expansion, an embed expression is exactly
`$::embed(string_literal)`: one final string-literal token, which a source
macro may supply, not an expression or adjacent literals. The operation has
type `$::meta::bytes` and is mandatory evaluation: it cannot be enclosed by
`$::runtime`, lowered to a call, or used through a runtime function pointer.
An inactive preprocessing branch creates no operation and no dependency.

A relative path uses the quoted-include search order: the directory of the
expression's logical source location, then `-I` directories, then `-isystem`
directories, each in order; an absolute path names one candidate. There are no
implicit asset directories, and these options configure lookup, not evaluator
I/O or model search paths. The directories are lookup bases, not a confinement
boundary: `$::embed` grants authority only to the file its written path
selects, and a build that needs a narrower sandbox provides one externally.
The selected path is normalized with symbolic links resolved for dependency
identity; diagnostics show the written path and logical location.
`$::has_include("path")` tests availability under the same environment. Only a
readable regular file is accepted; a missing or nonregular file is a
preprocessing error when dependency output is requested and a translation
error otherwise.

`cpp` recognizes completed embed forms after source-macro expansion and before
procedural or syntax expansion, so its dependency set, emitted with include
dependencies in `-M`, `-MM`, `-MD`, and `-MMD` output using the same target
spelling and escaping, can include a file that a later expansion discards.
`-E` preserves the expression; `cpp` never reads or substitutes asset bytes.
Integrated `cc` keeps the preprocessor's selected path and reads the bytes only
for mandatory evaluation. Each occurrence has an immutable dependency identity
tied to its expression and logical origin: an expander may copy the expression,
and every copy keeps the identity and the same file snapshot, but constructing
an embed expression anew, changing its path, or emitting one without that
identity is forbidden generated output. Tokens inside a quote template or a
syntax pattern are not operations merely because they spell `$::embed`. A
separately supplied `.i` file is a new primary source for discovery.

`$::meta::bytes` is an immutable owned byte sequence; `$::meta::buffer` is
mutable fixed-capacity translation-time storage. Neither may enter runtime
storage, runtime calls, relocations, patch values, or integer representations.
Ordinary runtime-capable functions may process translation-time byte pointers
when their complete evaluated call path has permitted effects.

The `$::meta` sequence operations are:

| Operation | Translation-time result and constraint |
| --- | --- |
| `len(bytes)` | Length as target `uptr`. |
| `at(bytes, index)` | One `u8`; invalid index is an error. |
| `slice(bytes, offset, length)` | Immutable bounded view; overflow or out-of-range is an error. |
| `concat(bytes, bytes)` | New immutable concatenated bytes. |
| `data(bytes)` | Read-only translation-time `const u8 *` view. |
| `alloc(capacity)` | New unassigned `buffer` of target-`uptr` capacity, including zero. |
| `data(buffer)` | Mutable translation-time `u8 *` view of its capacity. |
| `cap(buffer)` | Capacity as target `uptr`. |
| `freeze(buffer, length)` | Consume its initialized prefix as `bytes`. |

`len`, `at`, `slice`, and `concat` are exact-type overloads shared with
`$::meta::tokens`; no mixed tokens/bytes operation is implicit. `==` and `!=`
compare `$::meta::bytes` by contents with another `$::meta::bytes` or with a
translation-time string; they apply to no other meta value. File length,
capacity, and materialized size must fit target `uptr`; length and capacity
queries return target `uptr`, and a count that does not fit is an
error, not a wrapped value. An index is a nonnegative integer within the
sequence's bounds; a negative signed value is not reinterpreted as unsigned.

A `buffer` value is a handle to one allocation: copying or passing it does not
duplicate the allocation. `freeze` consumes the allocation exactly once,
requires `length <= cap` with every byte of the prefix assigned, and
invalidates all aliased handles and derived pointers; reads of unassigned
bytes, use after freeze, and a second freeze are errors. The returned bytes own
their prefix independently. `alloc(0)` is valid, but its data pointer cannot be
dereferenced.

Translation-time storage is modeled as target objects. Immutable byte backing,
including temporaries and slices, stays live for the complete containing
mandatory evaluation; buffer storage is live until frozen and bounded by its
capacity. One bounded view is the array object for pointer arithmetic,
ordering, and subtraction: a pointer may travel through evaluated calls, form a
one-past pointer, and compare equal to another pointer with the same backing
and absolute offset, but cannot be dereferenced outside its view or used after
the evaluation ends. Accesses through other object-pointer types obey target
alignment at the absolute backing offset (every fresh backing is aligned for
every scalar type the target supports), effective-type, width, and byte-order
rules; non-byte writes acquire effective type as in ordinary raw storage, and
byte writes do not erase it. Conversion through `void *` preserves backing and
view. Pointers into translation-time storage are opaque capabilities: they
cannot be cast to integers, inspected through byte or
non-pointer lvalues, frozen as bytes, or placed in runtime storage, including
inside an aggregate result. Typed pointer loads, stores, and containing-object
copies preserve them; a byte overwrite invalidates the stored value until a
complete replacement is stored. Symbolic addresses of runtime entities are
transported as relocations instead, without inspecting emitted addresses.

Processing is ordinary Cross evaluation, not a callback registry:

```x
namespace codec {
    uptr max_size(in uptr source_size) { return source_size; }

    uptr encode(in const u8 *source, in uptr source_size,
                in u8 *destination, in uptr capacity) {
        uptr count = source_size < capacity ? source_size : capacity;
        for (uptr i = 0; i < count; ++i) {
            destination[i] = source[i];
        }
        return count;
    }
}

static $::meta::bytes compress_asset(in $::meta::bytes source) {
    uptr size = $::meta::len(source);
    $::meta::buffer output = $::meta::alloc(codec::max_size(size));
    uptr written = codec::encode(
        $::meta::data(source), size,
        $::meta::data(output), $::meta::cap(output));
    return $::meta::freeze(output, written);
}

static const u8 packed_logo[] = compress_asset($::embed("assets/logo.bin"));
```

The codec may also be called at runtime with ordinary runtime pointers. It
cannot acquire ambient host I/O during translation. A transform may return its
input unchanged, an empty value, or a differently sized result.

One `$::meta::bytes` expression may initialize a static-duration array whose
element type is `u8` or `const u8`, including a block-scope `static` array. An
omitted first bound is inferred from the final byte count; an explicit bound
must equal that count. Empty bytes cannot initialize an array, because array
bounds must be positive. The object is writable only when declared `u8[]`.
Ordinary linkage, alignment, section, visibility, retention, and address-space
rules apply; `noinit` and another initializer are incompatible. `sizeof` the
object is its final byte count. Materialization emits no runtime code or
helper; a block static is initialized during translation, not on first
runtime entry, so its initializer cannot depend on runtime parameters or
automatic local values, although unevaluated queries of their fixed types are
permitted. No implicit conversion permits a meta value to initialize a pointer,
scalar, record, runtime slice, or other object.

An implementation may cache evaluated transforms only when it can validate the
ordered path search, selected normalized path and file contents, the complete
evaluated call graph and source constants, explicit arguments, queried target
facts, language, model, and evaluator options, and resource limits. A newly
appearing file earlier in search order invalidates a previous selection; one
translation uses a consistent snapshot of each selected file. A cache hit
reproduces output, diagnostics, and resource accounting as if evaluation ran.
Input size, meta memory, evaluator work and depth, and output are bounded;
exhaustion is a diagnostic, never runtime fallback. A reported failure
identifies the embed expression and the evaluated call chain.

### User-defined syntax extensions

A library may declare an item, statement, or expression syntax prefix and an
ordinary translation-time Cross function that expands one matched use to
Cross. An extension is inactive until a lexical `syntax` activation selects
it. Recognition occurs in `cc` after preprocessing. Runtime facilities needed
by an extension remain ordinary explicit Cross declarations or calls; names
such as `async`, `go`, `try`, and `catch` have no compiler-owned runtime
meaning.

`syntax` is a reserved keyword. Definitions, activations, and regions are
visible source constructs. Syntax entities inhabit a namespace separate from
ordinary types, values, labels, and procedural macros. A declaration has an
unqualified nonreserved entity name and one of five kinds:

| Kind | Match and replacement |
| --- | --- |
| `item` | Match at file/namespace item position; emit zero or more complete external items. |
| `statement` | Match at statement position; emit exactly one complete statement. |
| `expression` | Match a primary expression; emit one assignment expression without a semicolon. |
| `rule` | Define reusable pattern fields; create no invocation prefix. |
| `bundle` | Name one or more activations; create no invocation prefix. |

The five kind words are contextual only after the declaration colon. A prefix
is one ordinary nonreserved identifier, never punctuation, a qualified path, a
core keyword, or a `$::` built-in.

```x
namespace flow {
    [[syntax_expander]]
    static $::meta::tokens expand_unless(
        in $::meta::syntax_match input
    ) {
        $::meta::syntax condition = $::syntax::node(input, "condition");
        $::meta::syntax body = $::syntax::node(input, "body");
        return $::quote {
            if (!$::unquote(condition))
                $::unquote(body)
        };
    }

    syntax unless : statement {
        prefix "unless";
        match "(" condition:expr ")" body:stmt;
        expand expand_unless;
    }
}

void perform(in bool ready) {
    syntax flow::unless;
    unless (ready) return;
}
```

An expander is `static`, nongeneric, nonvariadic, has exactly one
`in $::meta::syntax_match` parameter, and returns `$::meta::tokens`;
`[[syntax_expander]]` implies `eval_only`, so it has no runtime symbol or
address and cannot fall back to runtime execution. A definition of kind `item`,
`statement`, or `expression` has one `prefix`, one `match`, and one `expand`
clause, in that order; `rule` has one `match` clause; `bundle` has one or more
`use` clauses. Duplicate or missing clauses are errors.

```text
syntax_declaration =
    "syntax" identifier ":" syntax_kind "{" syntax_body "}" ;
syntax_kind =
    "item" | "statement" | "expression" | "rule" | "bundle" ;
syntax_body =
      "prefix" string_literal ";" "match" pattern ";"
          "expand" qualified_name ";"
    | "match" pattern ";"
    | "use" activation_entry ";" { "use" activation_entry ";" } ;
activation_entry = qualified_name [ "as" identifier ] ;
syntax_activation =
    "syntax" activation_entry { "," activation_entry } ";" ;
syntax_region =
    "syntax" "(" activation_entry { "," activation_entry } ")"
    "{" { external_item } "}" ;
```

#### Activation and scope

A declaration is checked locally when parsed: clause order, terminal and
delimiter shape, duplicate fields and choice tags, and progress or fence
conflicts provable without resolving rule names. Rule references stay opaque
until activation, which resolves the selected definitions, bundles, expanders,
and all transitive rules in their definition namespaces and import scopes and
validates the complete graph (left recursion, nullable cycles, rule-dependent
progress, repetition continuations, and expression and type fences) before
committing any binding. Forward references and productive mutual recursion are
permitted; unresolved names and rule-graph errors are diagnosed only when an
activation needs the graph. The first successful activation fixes the rule and
expander identities, which later declarations do not retarget; a failed
activation installs nothing and does not prevent a later valid activation.

`as` replaces one definition's installed prefix; a bundle cannot be renamed. A
bundle may refer to definitions and other bundles, not to rules; cyclic bundle
graphs are errors. One directive resolves, validates, and installs its
flattened entries atomically: any error installs none and leaves earlier
bindings unchanged. Lists are nonempty and have no trailing comma.

An unqualified syntax entity is sought in enclosing non-global namespaces from
nearest outward, then active `using` imports from nearest scope outward, then
the global syntax namespace; multiple candidates at one tier are ambiguous. A
qualified activation names one complete global syntax path without a leading
`::`. Resolution produces a stable entity identity before the binding is
installed.

An activation takes effect after its semicolon until the enclosing file,
namespace body, or compound block ends. Nested scopes inherit it and restore
the outer environment when closed; reopening a namespace does not restore an
earlier body's activations; textual includes inherit the include-site
environment; primary inputs are independent. A `syntax (...) { ... }` region is
allowed only at item position and is a transparent declaration group: its
declarations belong to the enclosing scope, while activations and imports
established inside it end with it. Block activation does not permit nested
function definitions.

At an applicable position, an active prefix commits to its grammar: failure is
a syntax-match error, and ordinary identifier parsing is not retried. An
existing `name!` invocation, `name::member` path, or `name:` label takes
precedence. Item prefixes form one dispatch family; statement and expression
prefixes share another. Two distinct bindings cannot claim one prefix in a
family, including across inherited scopes; an alias resolves the conflict, and
repeating the same binding is harmless. Where the grammar permits either a type
name or an expression (cast and parenthesized probes, `sizeof`, `typeof` and `$::alignof`
operands, generic arguments, and declaration/expression-statement
classification), an active expression prefix takes precedence over type-name
classification, including typedef and generic-parameter names; a qualified
name keeps the qualified-name precedence; a position that requires a type does
not dispatch expression syntax; statement prefixes never override type probes.

Only preprocessed source introduces definitions, rules, bundles, activations,
and regions: source macros finish before recognition and their output counts
as preprocessed source, while expander or macro output cannot register syntax
and `$::meta::parse` cannot change the activation environment.

#### Patterns and captures

A pattern starts immediately after its active prefix. Its grammar is:

```text
pattern = element { element } ;
element = string_literal | capture | rule_reference ;
capture = identifier ":" capture_spec ;
rule_reference = "rule" "(" qualified_name ")" ;
capture_spec =
      "ident" | "name" | "literal"
    | "paren" | "bracket" | "block" | "group"
    | "tokens_until" "(" string_literal ")"
    | "function" | "function_raw"
    | "expr" | "stmt" | "type" | "declaration"
    | "function_header" | "function_decl" | "function_def"
    | rule_reference
    | "optional" "(" pattern ")"
    | "repeat0" "(" pattern ")" | "repeat1" "(" pattern ")"
    | "separated0" "(" pattern "," string_literal ")"
    | "separated1" "(" pattern "," string_literal ")"
    | "choice" "(" alternative { "|" alternative } ")" ;
alternative = identifier ":" "(" pattern ")" ;
```

| Capture | Meaning |
| --- | --- |
| `ident`, `name`, `literal` | One identifier, qualified user name without generic arguments, or literal token; a sign is separate. |
| `paren`, `bracket`, `block`, `group` | One raw balanced group including delimiters. |
| `tokens_until(";")` | Nonempty raw tokens before the next top-level semicolon. |
| `function`, `function_raw` | Direct core function header followed by an opaque brace body. |
| `expr`, `stmt`, `type` | One bounded assignment expression, complete statement, or core type name. |
| `declaration` | One complete core declaration other than a namespace or function body, including ordinary `using`, global-label, and `$::static_assert` declarations where valid. |
| `function_header`, `function_decl`, `function_def` | Direct function header before body/semicolon, whole prototype, or definition with a parsed body. |
| `rule(name)` | One reusable rule's child record. |
| `optional`, `repeat0/1`, `separated0/1`, `choice` | Nested child records, with a choice's selected tag. |

`function` aliases `function_raw`. Raw groups are opaque to the core parser and
may contain a library-owned sublanguage. A raw-group capture accepts written
delimiters or a structured splice of a `group` node with matching delimiters
(`paren` `()`, `bracket` `[]`, `block` `{}`, and `group` any of those or
`[[]]`): the splice is consumed as one element and retained as the original
group node, and the capture exposes its
tokens with nested splice boundaries intact and the original group's span.
Quoted delimiter terminals do not open a structured group; project it
explicitly to match its interior as separate elements. A named rule reference
exposes its fields as one child record; an unnamed reference consumes input
without exposing them. Field names are unique within a record. A separator is
one token, never a delimiter; each repeated body is independently balanced,
and trailing separators are not accepted.

Matching is deterministic and executes no user code:

1. A quoted terminal matches one token by kind and spelling. Quoted delimiters
   may enter a balanced group, but the alternative must balance and exhaust it.
   The whole invocation and its enclosing group must match.
2. There is no longest-match or declaration-order priority: if two complete
   derivations succeed, even of different lengths, the invocation is ambiguous.
3. Optional, repeated, separated, and recursive bodies must consume input when
   selected. Left recursion, nullable cycles, and a repetition whose possible
   starts conflict with its continuation after nullable elements are rejected
   at declaration when locally provable and otherwise at activation.
4. Once a repeated element or separator begins, malformed input is an error for
   that derivation rather than the end of the repetition; independent
   alternatives remain eligible, and several surviving derivations are still
   ambiguous.
5. `expr` and `type` are fenced by `;`, `,`, or their matched closing
   delimiter, whether the fence comes from the enclosing pattern, a rule, or a
   combinator, and every possible continuation must satisfy it; a fragment
   parsed by `$::meta::parse` may instead end at its input boundary. Other
   parsed captures consume one complete core unit.
6. `tokens_until(";")` is followed immediately by the terminal `";"` and stops
   only outside balanced groups. A pattern such as `value:expr "+" other:expr`
   cannot inject infix precedence and is invalid.
7. Rule depth, matching work, and output are bounded. Exhausting a bound is an
   error for the invocation, not a failed alternative, including a bound
   reached inside a nested invocation or a boundary probe; a successful
   independent alternative cannot hide it.

Identical spelling with different carried contexts or private identities does
not by itself make a recursive expansion cycle.

Parsed captures preserve nested procedural and syntax invocations as opaque
nodes without executing them. When recognizing a core capture depends on a
nested invocation, the public tree holds a category-tagged `deferred` node with
the complete bounded tokens and their context; it is opaque to child traversal
and may be copied or replaced as one node. After the owning extension and the
remaining nested invocations have expanded, a surviving deferred node is
reparsed in its carried lexical environment, with the completed generic
bindings of its original header when it belongs to one; a procedural fragment
later in a header may introduce generic parameters whose scope includes earlier
parts of that header, and a capture that depends on them is deferred rather
than executed ahead of its owner. Recognition may leave an independently
bounded parameter, attribute, generic parameter list, dependent result-array
suffix, or
inline tag group opaque while classifying a declarator, but never guesses from
delimiters: parentheses in a macro invocation are not evidence of a function
declarator, a function-pointer object does not match a direct-function
category, and when an opaque fragment leaves the boundary or the
classification undecidable, the match is invalid and the pattern must use a
raw bounded capture instead. Boundary recognition never skips a possible body
to find a semicolon in later source; written inline tag definitions, macro
input groups, quotation, and initializers keep their own boundaries; expression
syntax in an expression or initializer position keeps its own matched input;
an expression prefix that could be a declarator name does not by itself prove
ownership of a following body. The brace body of `function`/`function_raw` is
never parsed to validate the header. A nested invocation inside balanced
attribute arguments does not by itself defer the containing statement or
declaration; name-sensitive attributes that introduce bindings follow the
header rules.

Lookup for a reparsed deferred node follows the carried-context rule.
Declarations introduced by earlier surviving expansions in its original block
are visible to it; copying that block preserves the association, moving the
node into another block does not make that block's declarations visible, and a
declaration placed after the captured position is not made visible by an
expansion that emits it earlier. When several surviving copies of the original
block are equally associated with the node, a name that needs those copies'
declarations is ambiguous and diagnosed rather than resolved to the first or
latest copy; already captured bindings and names that do not depend on the
copies remain usable. A node associated with one copy is never supplied a
declaration omitted from that copy by another copy. Value, alias, and tag
lookup follow the same rule. An
unresolved `struct` or `union` type use introduces its implicit forward tag in
its carried scope, repeated uses in that scope share it, and moving the use
neither merges the tag with a destination tag nor binds it there; explicit tag
declarations and definitions are declarations and bind in the destination
scope.

#### Syntax values, the public tree, and expansion

`$::meta::syntax_match` and `$::meta::syntax` are translation-only values. A
syntax node is an immutable, lossless concrete syntax tree, not the compiler's
internal representation. Its kinds are `token`, `group`, `core`, `extension`,
`macro`, and `deferred`. Each occurrence of a grammar-summary nonterminal is
one `core` node named for that production; its children are the terminals, as
`token` leaves including punctuation and written parentheses, and the
nonterminal occurrences of the selected alternative in source order; absent
optionals contribute no child, and repetitions contribute their occurrences in
order. A raw balanced capture is a `group` node with its delimiter tokens and
ordered contents, inspected without parsing or expanding them; a structured
splice inside it is the original node as one child, keeping its kind, identity,
span, and context, and that boundary survives copying and child replacement
(replacing an interior raw token with a core or opaque node introduces such a
boundary; the delimiter children remain matching lexical tokens). `extension`,
`macro`, and `deferred` nodes are opaque leaves for traversal; an extension node
retains its resolved definition, input, context, span, and match record, and
dedicated accessors expose bounded input without classifying it. Every node
carries its span and lexical context, and a child's kind, production name, and
position are part of the public schema.

The `$::syntax::` operations are:

| Operation | Result |
| --- | --- |
| `input(match)` | Complete matched tokens, including the actual prefix. |
| `capture(match, field)` | Primitive captured tokens, including a raw balanced group. |
| `node(match, field)` | One parsed syntax node, or a `group` tree for a raw balanced-group capture. |
| `count(match, field)`, `at(match, field, index)` | Number of nested child records and one such record. |
| `is_variant(record, label)` | Test the selected choice tag. |
| `span(match)`, `capture_span(match, field)` | Original source spans as `$::meta::span` values; an empty capture's span is anchored at its input boundary. |
| `context(match_or_node)` | Immutable lexical name-binding, namespace/import, and syntax-activation context. |
| `error(span, message)`, `warning(span, message)`, `note(span, message)` | Translation diagnostics with the argument types of `$::meta::error`, returning `void`; an error stops the current expansion, while warnings and notes do not fail translation. |

`context` returns an opaque `$::meta::context` value: it may be copied,
assigned, or selected by a scalar conditional whose alternatives have that same
type, cannot be inspected or converted as a scalar or emitted as tokens, and
shares one immutable environment among its copies. For a complete extension
match it is the context retained by the invocation prefix; captured fields and
nested records retain their own input contexts.

The `$::meta` public-tree operations are `parse(category, tokens, context)`,
`tokens(node)`, `node_span(node)`, `is_kind(node, kind)`,
`is_production(node, name)`, `child_count(node)`, `child(node, index)`,
`replace_child(node, index, replacement)`, `is_extension(node, definition)`,
and `extension_match(node)`. The parse categories are the translation-time
strings `expr`, `stmt`, `type`, `declaration`, `function_header`,
`function_decl`, and `function_def`; the other arguments are
`$::meta::tokens` and `$::meta::context`. Parsing consumes the complete
bounded input in the explicit context and cannot execute nested expansions or
register syntax. Replacement is structurally validated. Invalid fields, tags,
indices, categories, and replacement shapes are errors. Counts return target
`uptr` and reject unrepresentable values; child, replacement, and record
indices are nonnegative integers within bounds, whatever their integer type.
For `is_extension`, `definition` is a translation-time string naming a syntax
entity, resolved in the node's retained syntax lookup context; the operation
compares that entity identity with the node's definition and returns `bool`
(false for a non-extension node), and an invalid, ambiguous, or invisible name
is an error rather than a false comparison.

A `$::quote` value is a structured token sequence. A syntax node spliced with
`$::unquote` stays indivisible and category-aware through quotation, copying,
concatenation, and parsing: an expression node for `amount + 1` spliced before
`* scale` means `(amount + 1) * scale`. `$::meta::tokens(node)` projects it
to plain tokens and gives up that guarantee; an operation that cannot preserve
a splice requires the explicit projection instead of flattening silently.

A spliced node occupies exactly one unit of its category at its destination
and keeps its public-tree root; where the destination grammar needs wrapper
productions (`statement` and `unattributed_statement` around a statement or a
block declaration, `type_specifier` around a type, `primary_expression` around
an expression, `declaration` or `function_definition` around a composed
header), they are added around the retained node. In particular:

- A statement splice occupies one statement of the destination block under
  ordinary lexical scope: a direct declaration statement binds in that block,
  declarations in a nested compound or loop scope do not leak, and the splice
  cannot attach to an outside `else`. A spliced compound statement keeps its
  `compound_statement` root at a function-body position.
- A declaration splice occupies one complete declaration at item scope or one
  declaration statement in a block, in the forms valid for its captured
  context (block-local storage specifiers, `using`, global-label declarations,
  and `$::static_assert`), keeping their `using_declaration`,
  `global_label_declaration`, and `static_assert_declaration` roots. A spliced
  `using` at block scope is a block item, never an unbraced `if` or loop body.
  Inspection neither imports nor asserts; effects and validation apply when the
  declaration survives expansion. A settled declaration still obeys the
  requested category's file or block grammar, including when parsed inside a
  statement.
- A `function_definition` splice occupies one definition at item scope. A
  `function_header` splice followed by `;` or by a compound statement composes a
  `declaration` or `function_definition` root whose children are the header
  node and the semicolon token or body node; attribute specifiers before or
  after the header belong to that function, are validated together with the
  header's own attributes without overriding conflicts, and stay separate
  children in written order. A prototype is a `declaration` node, accepted as
  `function_decl` only with a direct-function declarator. Parsing a decorated
  header splice as `function_header` yields a header root whose children are
  those attributes and the original header node; a bare header splice parses
  to itself. If the header is deferred, the composed unit is deferred without
  executing the header or body.
- A type splice denotes its complete captured type and composes with
  surrounding qualifiers and declarators like a type alias; it does not
  redistribute pointer or array tokens into a neighboring declarator.

In every case the declared names and tags of a spliced node bind in the
destination scope, while identifier uses already inside it keep their carried
lookup (see “Contexts, hygiene, and identities”); a spliced header's
parameters and generic declarations provide the normal body bindings. Nested
deferred nodes keep their own categories and contexts. Splicing does not drop
generic assertions or change the destination source unit's linkage rules.

The logical order is preprocessing, lexical activation and declaration
parsing, recognition of one bounded invocation, execution of its expander,
parsing of its replacement, expansion of the remaining invocations outermost
first and then in source order, and ordinary category and semantic validation.
The owner expands before the nested invocations in its input, and inspecting a
public tree never executes it. Attributes, `case`/`default` labels without an
enclosing switch or with duplicate defaults, and object declarations whose
omitted bound is not yet completed remain inspectable: their placement,
argument, conflict, control-flow, initializer, and completeness constraints
apply to source that survives
expansion, not to discarded or repaired syntax, and an owner may discard a
captured statement or supply its receiving switch without changing captured
lookup. A replacement occupies only its matched subtree: it cannot consume
adjacent source, attach to an outside `else`, or register syntax, and
expression output remains a subtree. These boundaries hold even when the
output contains token macros, and a structured node containing a macro
invocation likewise keeps its boundary and category.

The procedural sandbox and its budgets govern matching, tree construction,
expander execution, and replacement. Diagnostics identify the invocation,
definition, rule, and expansion ancestry for definition, activation, match,
ambiguity, meta-API, output, effect, or limit failures. Cyclic or
nonterminating expansion is diagnosed.

This facility exposes syntax, not resolved types, binding identities,
control-flow graphs, liveness, closure conversion, coroutine lowering, cleanup,
or unwinding. A library that advertises exceptions, suspension, or structured
cleanup must implement and validate its own subgrammar and runtime protocol, or
reject unsupported input. Wrapping a statement can retarget `break`,
`continue`, or `else`; outward `return` or `goto` can bypass generated cleanup;
nonlocal transfer performs no automatic copy-out.

## Declarations, definitions, and linkage

Cross separates declaration, definition, and linker visibility. At file or
namespace scope, an undecorated declaration without an initializer or function
body is a forward declaration, not a C tentative definition. An object forward
declaration allocates no storage and may name an incomplete record type; taking
its address does not require completeness, but reading or copying it does.
An unreferenced object forward declaration introduces no undefined symbol.
Object forwards are linkage-neutral: a definition supplies the linkage, and a
`static` definition can satisfy forwards in its own source unit. Writing
`T object;` before `static T object = value;` is therefore valid; writing two
`static` object declarations defines the object twice.

```x
namespace mod {
    i32 state;             // object forward declaration; allocates no storage
    i32 update(i32 value); // function forward declaration
}
```

Definitions have one of three linkage classes:

| Source form | Linkage | Visible from | Linker-visible |
| --- | --- | --- | --- |
| undecorated definition | compilation-group | every source unit in the group | no |
| `static` definition | source-unit | its source unit only | no |
| `global` definition | external | all compatible compilations | yes |

An undecorated function with a body or object with an initializer is a
compilation-group definition:

```x
i32 mod::helper(in i32 x) { return x + 1; }
i32 mod::seed = 7;
```

Such a definition may satisfy references anywhere in the same compilation
group. If emitted, its symbol has non-external binding and cannot satisfy a
reference from a separately produced object.

`static` gives source-unit linkage. A `static` object declaration
without an initializer allocates zero-initialized storage. A `static` function
declaration without a body declares a function that must be defined in the same
source unit if it is used.

`global` gives external linkage. A `global` object declaration without an
initializer is a zero-initialized definition. A `global`
function with a body is an exported definition. A `global` function declaration
without a body is an external declaration and does not itself define a symbol.

```x
global i32 mod::state;

global
i32 mod::update(in i32 value) {
    return value + mod::state;
}
```

At block scope, ordinary Cross rules decide whether a declaration defines an
automatic or static object. The forward-declaration rule above applies only at
file and namespace scope.

### Whole-program linkage

When whole-program compilation is selected, the command's inputs are
taken to contain every reference to a `global` function or object
definition except the external interfaces described below. An eligible
definition takes compilation-group linkage for code generation. It keeps
its resolved link name with local symbol binding if emitted. Functions
may use a dynamic ABI, and function or object definitions may be removed
under the same rules as other compilation-group definitions. A
zero-initialized `global` object remains a definition.

A `global` definition retains external linkage in any of these cases.

- Its exact link name is the default linker entry `_start` or appears in
  the command's whole-program export list.
- Any declaration of the entity has `export`, `used`, or
  `retain`.
- It is weak, has non-default symbol visibility, is an alias, or is the
  target of an alias. An exported label also keeps its owning function
  external.
- It is a function with an explicit ABI, manual argument or result
  locations, or a naked or interrupt entry.
- A reference from another compilation group of the command resolves
  to the definition's link name.

Taking a function address or an interior label address fixes the
function's interface even when the definition takes local binding.
An object whose address can escape the group also takes local binding
when eligible. The compiler preserves its storage and may conservatively
treat addresses stored, returned, passed to calls, or used in raw code
as escaping.

The `export` attribute takes no arguments and may appear on a
function declaration or a file- or namespace-scope object declaration. It preserves the entity's
external linkage and fixed interface when whole-program compilation would
otherwise make its `global` definition private. Other declarations
and compilations may carry the attribute without changing linkage.

### Resolution at the end of a compilation group

After all source units have been parsed, each referenced forward declaration is
resolved as follows:

1. A compatible `static` definition may satisfy a reference in its own source
   unit.
2. A compatible compilation-group or `global` definition in the group may
   satisfy a reference visible to the caller.
3. Otherwise, the declaration is an external import. Functions use the
   selected registered ABI unless their declaration provides an ABI attribute
   or manual locations.

Whole-program compilation applies after source resolution and does not
change declaration compatibility. References between groups still use
external link names and their fixed transport. A separately produced
object cannot resolve a reference to an internalized definition. The
user supplies custom entry names and symbols named by startup objects,
other external objects, or linker scripts through the whole-program
export rules.

Conflicting definitions, linkage decorators, types, modes, manual locations,
link names, or ABI clauses that select different registered entries (an
alias names its entry) for the same entity are diagnosed.

### Link names

An external declaration or definition may specify an exact link name:

```x
global i32 app::start() [[link_name("_start")]];
global i32 c::puts(in const u8 *s) [[link_name("puts")]];
```

`link_name` names a `global` or unresolved external entity, or the file-local
symbol of a `static` function or object. It does not change linkage.
Its string must be nonempty and exactly representable by the selected object
format. Two different Cross entities in one compilation group shall not select
the same link name.

Without that attribute, `cc` derives a deterministic link name after
preprocessing and semantic analysis using the selected mangling model.
The shipped default `cross` model preserves the qualified source spelling:

```text
app::read    -> app::read
counter      -> counter
run::resume  -> run::resume    /* global label */
```

GNU and LLVM assembly printers quote a spelling containing `::`; object files,
linker diagnostics, and map files retain the unquoted name. Quoting is an
assembly serialization rule, not part of mangling. The object format maps a
link name to its object-file symbol: Mach-O prefixes `_`, as C compilers for
that format do, so `[[link_name("write")]]` names the C function `write`
(symbol `_write`); ELF and COFF on the current targets use the link name
unchanged. Like quoting, this mapping is not part of mangling.

Nothing is implicitly encoded merely because it appears in a declaration.
The model receives entity kind, qualified name, result/object type, ordered
parameter types and modes, variadic state, and explicit generic arguments; its
rules choose which descriptors affect the linker spelling. ABI names, manual
locations, and operator-binding keys are not mangled.

Mangling rules may define typed recursive helpers and may use their one ordered
per-symbol substitution table explicitly (see
[models.md](models.md#mangling-entries)). Substitution indices and
back-reference spellings are rule output, not compiler policy. The shipped
Itanium-style and MSVC-style mangling models use the same evaluator as `cross`,
`simple`, and user models; no mangling model name selects hard-coded behavior.

ABI and mangling are independent selections. The ABI controls value placement
and machine state at a call boundary; the mangling model controls only external
linker spelling. Any ABI model compatible with the target may therefore be
paired with any mangling model. A function-level `abi` attribute does not
implicitly select or restrict a mangling model.

An object and function cannot share one ordinary Cross name. Under a mangling
model that does not distinguish entity kinds, a global label and any other
external entity must also produce distinct link names or the compiler diagnoses
the collision.
Source-unit and compilation-group entities have no externally observable link
name and may use implementation-internal object symbols. `link_name`
replaces the complete encoding rather than being appended to it. Mangling
model syntax, loading, and compatibility are defined in [models.md](models.md).

## Functions and result-bearing parameters

### Parameter modes

Every fixed function parameter has one of three modes:

| Mode | Initial value available | Assignment allowed | Value copied back |
| --- | --- | --- | --- |
| `in` | yes | yes, unless the local cell is `const` | no |
| `out` | no | yes | yes |
| `inout` | yes | yes | yes |

If no mode is written, the mode is `in` regardless of type qualification.
`in` selects copy-in without copy-out; it does not imply immutability.
`in const T` makes a scalar `T` parameter cell immutable within the defining
function. A pointer parameter's top-level `const` likewise makes that pointer
cell immutable; `const` on its pointee instead protects the pointed-to object
through that pointer. Casting away a local cell's top-level `const` and
modifying the cell is undefined. `out` is uninitialized, cannot be read before
assignment, and must be assigned on every normal return. `out const T` and
`inout const T` are invalid when `const` qualifies the parameter cell.
Result-bearing mode is unrelated to `volatile`.

The assignment proof (“Assignment of objects”) decides the assignment of an
`out` cell. A store through a pointer assigns the cell only when the function
derived the pointer from the cell's address without passing that pointer to
a call or storing it in another object, and an address that escapes to a
call or to storage neither assigns nor reads the cell. Reading a leaf that
the proof does not show assigned, including through such a pointer, and a
normal return on a path where a leaf remains unassigned are errors.

Function declarations and their callers must agree on the normalized
mode and ABI contract across separate compilations.

Variadic arguments and every fixed parameter of a variadic function are `in`.
Such a function requires a stable standard or complete manual ABI.

### Variadic calls and implementation

An ellipsis follows the named parameters, of which a variadic function may
have none, as in `f(...)`. Variadic actuals are values, so they have
unqualified types, and undergo array/function decay;
`bool`, 8/16-bit integers, and eligible enumerations promote to `i32`; `f32`
promotes to `f64`. The selected ABI model defines all remaining
classification, placement, register/overflow areas, hidden state, supported
types, and named incoming-state resources.

A definition may bind ABI state into local cells. A binding can expose a
complete cursor or one component of it.

```x
[[variadic(u32 gp "gp_offset", void *overflow "overflow_arg_area")]]
global i32 log(in const u8 *format, ...) {
    // gp and overflow expose two components of the cursor.
    return 0;
}
```

Exactly zero or one `variadic` attribute is allowed, only on a variadic
definition. Bindings are not parameters or outputs; their unique identifiers,
types, mutability, alignment, locations, and meanings must match the selected
ABI model. Reading an incompatible promoted type is undefined. Aggregates the
ABI model forbids, unrepresentable address spaces, and scalable vectors are
invalid. A complete manual variadic ABI must expose iterable state; a definition
that ignores unnamed arguments may omit bindings.

An ABI model may define a state that holds the value C passes for a
`va_list` argument, built from the other states, so that a definition can
forward its unnamed arguments to a C function that takes a `va_list`. The
shipped C ABIs that have one name it `va_list`
([targets.md](targets.md)):

```x
[[abi("sysv_abi")]] i32 vprintf(in const u8 *format, in void *arguments);

[[abi("sysv_abi"), variadic(void *arguments "va_list")]]
global i32 print(in const u8 *format, ...) {
    return vprintf(format, arguments);
}
```

Like a C `va_list` after `va_start`, the value designates the unnamed
arguments from the first one on, until the definition returns. A callee that
reads arguments through it may change what it designates, as `va_arg` does
in C, so after such a call it designates unspecified arguments.

`$::variadic_next(cursor, T)` evaluates the cursor once, fetches the next
unnamed argument as a value of type `T`, and advances the cursor past that
argument. `T` is a type name. Its top-level qualifiers are discarded. An
enumeration designates its promoted underlying integer type. A request for
`bool`, an 8- or 16-bit integer, or `f32` is invalid. Use `i32` for the first
two groups and `f64` for the last. The type must be a value type that the
ABI can pass as an unnamed argument. Reading past the end or reading an
argument of a different promoted type has undefined behavior.

The cursor may be a binding of an iterable state of the enclosing
definition or a pointer to the argument list in the representation of
the ABI's `va_list` state. For a record address the operation changes the
record. For a linear list it replaces the pointer itself, which must be a
modifiable lvalue. An `in` parameter in the latter case advances locally.
A pointer uses the enclosing function's ABI unless the operation names an
ABI in a final string literal, as in
`$::variadic_next(ap, i64, "sysv_abi")`. A binding uses its own ABI.
The pointer must designate a live cursor with that representation.

`$::variadic_copy(cursor)` evaluates the cursor once and returns a `void *`
that traverses the same remaining arguments independently. It accepts the
same optional ABI name. For a linear list the result is the current
pointer value. For a record the operation copies the fields into an
unnamed automatic object with the lifetime of a compound literal at the
call site. Repeating the operation there reinitializes that object.
No cursor or copy may be used after the variadic definition that received
the arguments returns. Neither operation executes during translation-time
evaluation.

Each binding is a separate cell initialized when the definition is entered,
and a state may be bound more than once. A state built from other states,
such as `va_list`, is built for each of its bindings, so two `va_list`
bindings designate the unnamed arguments independently, like two `va_start`
calls in C:

```x
[[abi("sysv_abi")]] i32 vsnprintf(in u8 *buffer, in uptr size, in const u8 *format,
                                  in void *arguments);

// Writes the text only when all of it fits.
[[abi("sysv_abi"), variadic(void *measure "va_list", void *write "va_list")]]
global i32 format_whole(in u8 *buffer, in uptr size, in const u8 *format, ...) {
    const i32 length = vsnprintf((u8 *)0, 0, format, measure);
    if (length < 0 || (uptr)length >= size) return -1;
    return vsnprintf(buffer, size, format, write);
}
```

`$::variadic_start(binding)` initializes a binding of the enclosing
definition again as on entry, like `va_start` in C: a state built from other
states is built again, so a `va_list` binding again designates the unnamed
arguments from the first one. Its operand is the binding's name, its result
is `void`, and it cannot execute during translation-time evaluation. A loop
that formats until its buffer fits starts its binding on each pass:

```x
[[abi("sysv_abi")]] {
    i32 vsnprintf(in u8 *buffer, in uptr size, in const u8 *format, in void *arguments);
    void *realloc(in void *block, in uptr size);
}

struct text { u8 *bytes; uptr used; uptr capacity; };

// Appends formatted text, growing the buffer until the text fits; returns
// its length, or -1.
[[abi("sysv_abi"), variadic(void *arguments "va_list")]]
global i32 append(in struct text *text, in const u8 *format, ...) {
    for (;;) {
        $::variadic_start(arguments);
        const uptr room = text->capacity - text->used;
        const i32 length = vsnprintf(text->bytes + text->used, room, format, arguments);
        if (length < 0) return -1;
        if ((uptr)length < room) {
            text->used += (uptr)length;
            return length;
        }
        const uptr capacity = text->used + (uptr)length + 1;
        u8 *const grown = (u8 *)realloc(text->bytes, capacity);
        if (!grown) return -1;
        text->bytes = grown;
        text->capacity = capacity;
    }
}
```

Manual locations on a variadic interface overlay the automatic classification
of the complete call as at any mixed boundary: unnamed arguments, the count
register, and the `variadic` state follow the automatic classification, and a
fixed location that overlaps a position the model can give an unnamed
argument, or the count register, is invalid.

### Abstract parameter cells

Each parameter denotes a distinct automatic **parameter cell** in the callee.
Its source semantics do not depend on whether that cell is later allocated to a
register, a stack slot, or an indirect ABI channel.

For a call, the following abstract steps occur:

1. Argument designators and input values are evaluated from left to right.
2. One distinct parameter cell is created for each fixed parameter.
3. Each `in` or `inout` cell is initialized by assignment conversion from its
   argument. An `out` cell is left uninitialized.
4. The function body executes.
5. The ordinary return expression, if any, is evaluated and saved.
6. On normal return, `out` and `inout` cells are copied to their destinations
   from left to right in parameter declaration order.
7. The saved ordinary result is delivered to the caller.

The argument of an `out` or `inout` parameter is a modifiable lvalue, whose
object and address step 1 captures as the destination; for `out`, without
reading its value. The argument of an `out` parameter may instead be `_`,
which designates no object: nothing is evaluated for it, and the cell's final
value is discarded. Any other argument, such as a constant, an rvalue, or a
`const` or array lvalue, is an error, so a result is never discarded
silently; a value for an `inout` parameter whose result is not wanted is
copied into an object first.

```x
void normalize(inout i32 status);
void measure(out i32 width, out i32 height);

global i32 example(in i32 a) {
    i32 status = a;
    normalize(status);  // status receives the result
    i32 width;
    measure(width, _);  // the height is discarded
    return width + status;
}
```

Copy-out applies the assignment conversion back to the captured destination.
Writing a `volatile` actual is therefore a volatile access. Copy-out does not
occur after a trap, non-local jump, process termination, or raw `$::_ret`.

### Aliasing and order

Distinct parameter cells never alias even when actuals do. Copying two outputs
to the same object is deterministic: the later parameter wins. Coalescing is
valid only when this behavior is unchanged. Pointee writes occur immediately;
only assignment to the pointer cell waits for copy-out.

### Ordinary results

A function may also return an ordinary result with `return expression;`.
Ordinary results are independent of parameter results. The return expression
is saved before parameter copy-out so that aliasing cannot change the returned
value.

Reaching the end of a non-`void` function is undefined. Reaching the end
of a `void` function performs normal copy-out.

### `inline` semantics

`inline` is a code-generation permission and does not alter Cross linkage or
definition rules. A definition's `static`, compilation-group, or `global`
decorator alone determines whether an out-of-line copy is visible and emitted.
The compiler may inline a function without the keyword and may retain an
out-of-line copy of an `inline` function when needed. Cross has one inline
emission model and no `extern inline` form.

## Labels, code addresses, and computed goto

### Label values

`label` is a scalar code-address type; size, alignment, representation, null,
relocation, signing, and tagging are target properties. It supports assignment,
storage, aggregates, parameters/results, and `==`/`!=`, but not dereference,
call, or arithmetic. It converts implicitly only to `bool`, as a truth value.
Explicit `uptr` conversion is target-defined; where the
target defines it, `(uptr)function::label` is a relocatable address
expression in static initialization. Passing a
`label` through a registered ABI requires the ABI model to classify code
addresses; otherwise it needs a complete manual location.

Each function label is an address constant `qualified_function::label`, valid
in static initialization without `&`. Labels remain in their own namespace:

```x
void scan() { digit: ; other: ; }
label first = scan::digit;
global label targets[2] = { scan::digit, scan::other };
```

For a generic function, `name<arguments>::label` (or `name::<arguments>::label`)
denotes the label in that instance.

Taking/exporting an address requires a canonical non-inlined function instance;
`always_inline` then conflicts. Direct `goto name` imposes no such rule.

### Label linkage

An ordinary label address has compilation-group visibility through its visible
implementation. An externally linkable label requires a `global` stable-ABI
function:

```x
global void run() {
    global label resume:
    // ...
}
```

A separate source or header declares that address without allocating an
object:

```x
global void run();
global label run::resume;
```

Declarations/definition must agree. The selected mangling model supplies the
default link name; matching `link_name` attributes override it. A global label
is a raw alternate address, not a generated function entry/prologue.

### Direct and computed goto

`goto name;` is direct; `goto expression;` evaluates one `label` expression:

```x
global i32 dispatch(in bool condition) {
    label destination = condition ? dispatch::left : dispatch::right;
    goto destination;
left:
    return 1;
right:
    return 2;
}
```

Null/invalid/unavailable targets are undefined. A bare identifier matching both
a local label and object is direct; parentheses select the object expression.

A jump past the declaration of a fixed-size automatic object leaves the
name in scope at the destination. It skips the initializer. The ordinary
assignment rules apply to reads after the jump.

Without `naked`, source and target must share the canonical function,
managed-frame state, raw-stack depth, and active VLA scopes: a computed `goto`
can reach only the labels of its function whose address the compilation group
takes, in code or in static data, and the function's `global` labels.
Computed goto does no copy-out or dynamic-stack cleanup; provable violations
are diagnosed and runtime violations are undefined. Direct goto retains
managed VLA cleanup.

In a `naked` function, `goto F;` with a named function designator jumps
directly to the entry of `F`. A local label of that name still takes
precedence. The jump passes the current machine state without setting up
arguments, saving a return address, or adapting the interface. The
programmer must supply the state required on entry and honor the source
function's contract. A managed function uses a `[[musttail]]` return for
a required tail transfer.

The address of a label of a `naked` function can leave the function in a
register, in memory or in static data, for example as the return address
of a function that it enters with `goto F;`. Control can then reach the
label from outside. The code behind each label whose address the
compilation group takes stays, and a register object read there has the
contents of the machine register at that time.

A goto to a label of another function requires `naked` at both ends, a
`global label`, and compatible interface, stack, and machine-state
contracts. For a known
target the parameters, result, endpoints, ABI and cleanup must match, and
the target's declared clobbers must be permitted by the source. The transfer
enters a global label with its required stack state. All computed goto lowering is inline; unavailable code-address or
indirect-branch support is diagnosed.

## The ABI model

An ABI maps logical inputs, logical outputs, the ordinary result, machine-state
effects, and stack ownership to physical locations.

| Kind | Use | Stability |
| --- | --- | --- |
| dynamic | Direct call to a visible non-`global` definition unless overridden | Compilation-group only. |
| registered | Loaded ABI model entry | Stable across compatible compilations using the same model contract. |
| manual/mixed | Explicit parameter/result locations over a dynamic or standard base | Stable only when every unresolved part has a stable base. |

A **complete manual ABI** fixes every input/output, ordinary result, stack
layout/ownership, clobber/preservation rule, entry alignment, and return
mechanism without dynamic allocation.

### Dynamic ABI

The compiler may assign registers, stack slots, memory channels, or coalesced
caller locations per call graph, including mutually recursive functions. Call
edges and callee entries in one output must agree; only values live across an
edge are preserved. A dynamic ABI has no linker contract and is never used by a
separately compiled, unresolved, or indirect caller.

`noinline` and `-fno-inline-functions` disable discretionary inlining;
`always_inline` remains mandatory. A clone made by the compiler is private and
has its own dynamic interface; the original function keeps the interface its
other callers use. Disabling an optimization may make a local call use the
selected registered ABI, but never changes a stable external contract. A
dynamic interface never invalidates a `[[musttail]]` return that the
registered ABIs of its caller and callee allow.

### ABI models and selection

`cc` constructs the ABI registry from declarative model files
([models.md](models.md)). The file format has no version header. Shipped models
are embedded in the compiler and also available as
readable source; user files pass through the same parser and validation. ABI
models are not Cross includes, are never searched with `-I`, and cannot inject
code or a runtime.

Every ABI model entry defines:

- a nonempty case-sensitive ASCII canonical name and aliases;
- compilation/function selection permission and availability conditions;
- architecture and address width, which an entry may instead take from each
  target triple of its architecture; data-model constraints are explicit
  model properties, never inferred from an ABI name;
- ordered register banks and value-classification rules;
- argument/result exhaustion, stack-region order, clobbers, alignment, and
  return-address facts; and
- compatibility with every other entry.

`-mabi=name` selects a compilation entry before type layout. `[[abi("name")]]`
selects a function entry or asserts the active compilation-only entry.
`default` denotes the selected profile/target default; the empty name is
invalid. A function attribute never changes the compilation's pointer width,
`iptr`/`uptr`, aggregate layout, or object-file class.

A model is declarative and cannot supply executable compiler code. The generic
ABI interpreter applies its ordered first-match rules to scalar, pair,
aggregate, array, vector, pointer, and zero-size values; recursively flattens,
splits, coerces, or indirects them; allocates named bank cursors; handles
whole-value rollback or partial exhaustion; and lays out configured stack
regions. A rule may distinguish fixed arguments, unnamed variadic arguments,
and results, and may require enabled target features or forbid them; caller and
callee classification use the same resolved subtarget. The compiler does not
recognize ABI names or dispatch to an
ABI-specific code path. An unknown register, action, value kind, bank,
direction, stack region, or unsupported field combination is an error.

An implementation exposes every platform ABI and stable calling convention its
backend can produce, under conventional names and aliases; the shipped models
define those listed in [targets.md](targets.md), and `cc --print-abis` lists the
selected target's. User models may add noncolliding project ABIs expressible by
the common rule language and the target's register inventory.

A function-selectable ABI must share the compilation data model. An ABI changing
pointer/layout/object properties is compilation-selectable; its function
attribute is valid only as an assertion of the active `-mabi`, unless the target
defines a bridge. Cross never silently marshals incompatible data models.

Shipped generic profiles select the target's Cross ABI (`x` on x86-64, `x32`
or `x64` on MIPS) for their data model. A platform profile may select its
platform ABI instead, as the PSP
profile selects `eabi32`. The selected entry applies, unless an `abi` attribute
or manual locations override it, to functions that retain external linkage,
unresolved declarations, indirect calls, and dynamic functions whose address
is taken. A C interface requires the platform ABI. Independently produced
callers and definitions must use the same ABI model, target features that
affect ABI rules, and data model.

The shipped x86-64 Cross entry preserves RBX, R12-R15, and compiler-owned
stack/frame state; its other GPR, SIMD, mask, and x87 resources are
caller-clobbered. This is a model property, not a universal Cross rule. When a
function with a stronger registered contract calls such an entry, the caller
preserves the difference with ordinary target save/unwind machinery.

For a MIPS ELF32/address32 data model, the shipped `x32` entry always uses
32-bit integer carriers, independent of the selected ISA, and preserves
`s0`-`s7`. The separate `x64` entry requires MIPS III or later and uses
64-bit GPR carriers; it takes its address width from the target triple and
so leaves pointer width, aggregate layout, and object class to it. Selecting a
wider ISA never mutates an already selected registered contract; the compiler
may nevertheless choose 64-bit carriers for a dynamic local interface. For
the MIPS ELF64/address64 data model, `x64` uses 64-bit carriers and pointers
and preserves `s0`-`s7`. `x` names the target's Cross ABI: `x` itself on
x86-64, `x32` for a 32-bit MIPS triple, and `x64` for a 64-bit one. A name
shared by entries of different data models denotes the entry of the target
triple's data model.

A source primarily implementing a platform interface may select its C ABI for
the whole compilation with `-mabi=name`. Mixed source normally keeps the Cross
default and marks only C-facing declarations with `[[abi("sysv_abi")]]`,
`[[abi("ms_abi")]]`, or a target alias such as `linux` or `windows`.
Explicitly requested missing model files or entries are diagnosed; the
compiler never silently falls back to a similarly named ABI.

### Registered parameter lowering

The ordinary result follows the registered ABI. `in` is passed by adjusted Cross
value. Each `out`/`inout` parameter becomes a pointer to a distinct channel
object of its adjusted type. The caller performs required copy-in, passes the
channel address, then performs ordered copy-out; a Cross callee loads/stores its
logical cell at entry/normal return. Thus C-facing by-value parameters must be
`in`; output-capable parameters correspond to pointer channels.

### Manual locations and clobbers

A parameter location fixes its input/output endpoint; `-> "location"` fixes the
ordinary result. Unfixed parts remain dynamic for visible local definitions and
use the selected or explicit `abi` base at stable boundaries.

At a stable mixed boundary, the selected ABI model first classifies the complete
logical signature, including every fixed parameter, and then overlays fixed
locations. A fixed location therefore does not compact or renumber later
automatic locations. A collision between an overlaid location and a still-live
base-ABI location is diagnosed rather than repaired by inventing a different
stable ABI.

```x
void normalize(i32 status "eax") [[clobber()]];
i32 transform(in u64 source "rdi", out u64 flags "rdx") -> "eax" [[clobber()]];
```

A direct manual endpoint on `out`/`inout` replaces standard channel lowering;
an indirect endpoint such as `"*rdi"` retains it. Input endpoints may not
overlap, nor may simultaneously live outputs overlap each other or the ordinary
result, unless the target defines one indivisible multi-result location.

`[[clobber("flags", "rcx", "memory")]]` adds effects not already named as
inputs/outputs. Standard ABIs contribute their clobbers; dynamic ABIs infer
them. A stable definition must preserve every undeclared resource or be
diagnosed, never silently widen its contract. A declaration is fully custom
when it names no `abi` and every parameter and its non-`void` result have a
manual location; a fully custom declaration of a function without a
definition in the compilation group requires `clobber(...)`, where empty
arguments mean no extra clobber.
`"memory"` covers externally reachable memory and `"flags"` the ordinary
condition-code resource.

### Function pointers

A function has one stable address for its lifetime. Under the
[code layout rule](#core-invariants), distinct functions may share an
entry address when the program cannot tell them apart. Calling through
a pointer and testing it for null alone do not observe identity.
Comparing non-null pointers, examining their representation, or
passing them to code outside the program can observe it. An explicit
option can let the programmer waive this distinction. A function
declared with `unique_address` keeps a distinct entry address even under
such an option. A declared symbol alias still designates the same function.

A function pointer always has a stable interface. A dynamic function whose
address becomes a pointer with the selected registered ABI takes that ABI as
its own, so the pointer designates the function itself and the function is
no longer dynamic. Converting a named function to a pointer type whose
interface differs from the function's own creates an adapter when the target
can synthesize one; an implicit conversion of one function
pointer to another function-pointer type with a different interface is an
error, and an explicit cast reinterprets the pointer. Indirect calls use the
pointed-to modes/ABI
and never infer a dynamic ABI. Adapters may bridge function-selectable ABIs,
but never incompatible data models without an explicit target marshaling
contract.

## Manual ABI locations

Location annotations are string literals; target register names are not
identifiers. The string is parsed by `cc`, not by the preprocessor.

### Core location forms

Every conforming target accepts the applicable forms below:

| Form | Meaning |
| --- | --- |
| `"auto"` | compiler-selected endpoint |
| `"reg"` | the target register view named `reg`, such as `eax` |
| `"stack"` | next compiler-laid-out manual argument slot |
| `"stack+N"` | byte offset N in the logical manual argument area |
| `"*reg"` | channel memory addressed by register `reg` |
| `"push"` | LIFO input slot with mode-selected output handling |
| `"push=>pop"` | caller pushes input and pops the final value after return |
| `"push=>discard"` | caller pushes input and discards the slot after return |
| `"reserve=>pop"` | caller reserves an uninitialized slot and pops its output |
| `"A=>B"` | input endpoint A and output endpoint B |

`N` is a nonnegative decimal byte offset. `stack+0` begins at the target-defined
logical argument base, excluding return addresses, linkage records, and
mandatory home areas. The target maps that logical base to its physical entry
stack pointer.

A single endpoint on an `inout` parameter is both its input and output endpoint.
On `in` it is input-only; on `out` it is output-only. In a pair, `A` is ignored
for `out` and `B` is ignored for `in`, but writing an irrelevant endpoint is
discouraged and may be diagnosed.

`*reg` passes a channel address in `reg`. The source-level parameter remains a
distinct cell; the indirection describes transfer at the boundary, not an
implicit reference or alias to the caller object.

Targets may add forms for register pairs, vector lanes, banked registers,
addressing modes, special registers, or capability locations. Target-added
forms must have documented input/output, size, alignment, overlap, and clobber
rules.

### Register views

Register names denote target-defined views, not merely textual names. The
compiler knows that, for example, `eax` overlaps `rax` on x86-64 and that a
write may zero or preserve other bits. A type must fit the selected view and
must satisfy its register-class constraints. Conversions not defined by the
location contract occur in compiler-selected temporary storage.

### Register reservation

A profile or ABI model may reserve registers with `reserved_registers`.
The invocation option `-ffixed-REG` adds the register named by `REG` to that
set. A reservation applies to all views of its physical storage and excludes
that storage from automatic register assignment. It does not alter the
function's ABI transport or an explicit register binding or instruction
operand. Unknown register names are errors. If target lowering requires a
reserved temporary and cannot use another register, it shall diagnose the
operation.

### Value type and register class

A value's numeric type and its physical register class are independent.
`fptr` means pointer-width floating arithmetic; it never means an object
pointer and never promises a floating/SIMD register.

A target register view may instead advertise **bit transport** for scalar
types outside its usual arithmetic class. A direct parameter/result endpoint
or hard-bound `register` object may then place an integer, object pointer, or
`label` in a floating/SIMD register view:

```x
global void receive(in void *context "xmm0") [[clobber()]];

global void forward(in void *context) {
    register uptr opaque_bits "xmm3" = (uptr)context;
    receive((void *)opaque_bits);
}
```

Transfer into or out of such a view preserves the declared value's object bits;
it performs no integer/floating conversion and does not change the source type.
If the register view is wider, the value occupies its target-defined scalar
lane and all other bits are unspecified. Arithmetic still follows the declared
type and the compiler may move the bits to another register class to perform
it.

The target registry lists supported transported types, lane positions, widths,
feature gates, and upper-bit effects. x87 numeric stack locations do not imply
bit transport. On x86-64, an enabled XMM scalar view may transport a 32- or
64-bit scalar in its low lane, including a 64-bit object pointer.

### Ordered register stacks

A target may expose an ordered register-stack class. On x86-64, `st0`
through `st7` denote the nonempty x87 values at `(TOP + N) mod 8` at the
interface boundary; they are relative stack positions, not eight stable local
object locations.

All direct x87 inputs of one interface must be unique and form the dense prefix
`st0` through `st(I-1)`. All direct x87 parameter outputs plus the ordinary
result must independently be unique and form `st0` through `st(O-1)`. Entry
depth is exactly I and normal-return depth is exactly O. Input and output phases
are independent, so a position may be reused across the call.

The caller loads inputs from highest index to zero. A managed definition
captures and pops inputs from zero upward before executing its body, then loads
outputs from highest index to zero immediately before return. The caller
captures and pops returned outputs from zero upward. Compiler-generated managed
code therefore has no undeclared live x87 stack entries across the boundary.
Binding `f32` or `f64` to an x87 endpoint rounds when the value is captured into
its nominal cell; `f80` preserves the extended value. Hard-bound local objects
cannot use an ordered register-stack position.

The x87 register stack is unrelated to RSP-based `stack`, `push`, `pop`, and
manual argument-area forms. Its depth/TOP resource is modeled separately.

### Stack slots

Manual stack slots contain the parameter value, not a pointer, unless the
source type itself is a pointer. The compiler checks size, alignment, and
overlap. `stack` slots are packed in declaration order using target alignment;
fixed `stack+N` slots reserve their exact ranges.

An ordinary result may also use `stack` or `stack+N`. It is written before
cleanup and read by the caller as the call's result. It counts as a stack output
for cleanup-ownership validation.

The caller owns the logical manual argument area unless a
`[[stack_cleanup("callee")]]` attribute says otherwise. Output values are
collected before caller cleanup.

### Push and pop endpoints

LIFO endpoints describe a precise call sequence. Parameters using LIFO input
endpoints are pushed in reverse parameter-declaration order, so their outputs
can be popped in declaration order after the call.

The shorthand `"push"` expands by mode:

| Parameter mode | Expansion |
| --- | --- |
| `in` | `push=>discard` |
| `inout` | `push=>pop` |
| `out` | `reserve=>pop` |

For `push=>pop`, the caller initializes a stack slot, transfers control, reads
the callee's final value from that same slot after return, and then releases the
slot. `reserve=>pop` reserves the slot without reading the actual's old value.
The target may use a native push/pop instruction or an equivalent stack
adjustment and load/store sequence unless the code is in an exact machine
region supplied by a target extension.

```x
void normalize(inout i32 status "push=>pop") [[clobber()]];

global i32 update() {
    i32 status = 0;
    normalize(status); // push status; call; pop final status
    return status;
}
```

`[[stack_cleanup("caller")]]` is the default. A declaration may request callee
cleanup:

```text
[[abi("stdcall"), stack_cleanup("callee")]]
global void notify(in u32 code "push");
```

With callee cleanup, stack output endpoints are forbidden because the caller
cannot collect them after the callee releases the area. All declarations of the
function must agree on cleanup ownership.

## Stack and frame management

Cross distinguishes the managed frame, manual ABI argument area, and raw
instruction stack effects.

### Managed frames and `stack` objects

For an ordinary function, `cc` owns the prologue, epilogue, stack alignment,
saved registers, fixed `stack` objects, spills, and outgoing call areas. A
`stack` object's address is stable for its lifetime even if the physical stack
pointer moves.

```x
void encode(in u64 input, out u64 output) {
    stack u8 scratch[32];
    stack u64 word = input;
    // scratch and word have distinct frame slots
    output = word;
}
```

The compiler may use a frame pointer or another stable base. Source programs
shall not assume an offset for a managed object unless a target-specific hard
location explicitly provides one.

### Managed dynamic stack objects

A variable-length array uses managed dynamic frame storage. Its bound is
evaluated once when its declaration is reached, must be greater than zero, and
its storage is released when control leaves the declaring block. `stack` may
be combined with a variable-length array and a constant alignment request:

```x
void work(in uptr bytes) {
    [[aligned(64)]] stack u8 temporary[bytes];
    // temporary exists until this block is left
}
```

This declaration syntax is Cross's managed replacement for an `alloca`
function. Cross defines no `alloca`, stack-mark, stack-restore, or portable
push/pop function. A user header may provide block macros around stack object
declarations, but an ordinary called function cannot allocate storage in its
caller's managed frame.

A direct `goto` shall not enter the scope of a variably modified object. A
direct jump out of such a scope performs compiler-managed release. A computed
goto must remain at an identical active VLA state as specified by the label
rules. Stack probing, realignment, and restoration must be emitted as inline
instruction sequences; the compiler shall diagnose a function whose managed
frame would require an undeclared probing, growth, or cleanup helper call.

### Native raw stack effects

Raw stack manipulation uses target instructions, commonly `$::_push`,
`$::_pop`, or an arithmetic instruction on the target stack-pointer register.
Their stack
effects come from the target registry. `cc` tracks those effects through
the control-flow graph. At each ordinary control-flow join, incoming raw stack
depth must agree. Before an ordinary call, target alignment and reserved areas
must be satisfied. At every normal return, the raw stack must be balanced to
the managed-frame baseline.

A fixed, tracked imbalance may cross a call; the compiler accounts for it when
forming the outgoing area. An unknown or inconsistent imbalance is an error.
Manual ABI `push`, `pop`, and `reserve` endpoints remain declarative call
lowering and do not create portable stack-operation functions.

### User-defined non-local control and frame inspection

Cross defines no `setjmp`, `longjmp`, frame-address, or return-address
function. A user may implement or link such facilities with ordinary
declarations. A set-jump-like entry is marked `[[returns_twice]]`; a
non-returning transfer is marked `[[noreturn]]`. Both require a stable
or complete manual ABI, and a raw implementation normally uses target
control-transfer `$::_mnemonic` forms.

A call to a `returns_twice` function may resume its caller again. A naked
definition may carry this attribute. Every return uses the stable interface,
even when the definition is visible in the compilation group. In addition
to the interface registers and declared clobbers, the call may change every
register or part of a register that the ABI does not require a second return
to restore. A non-volatile automatic object modified after
the first return has an indeterminate value on a later resumption unless the
declared facility specifies a stronger user contract. A non-local transfer is
not a normal Cross return and performs no parameter copy-out or lexical stack
cleanup. Frame and return-address inspection is target-specific and uses
documented register/resource locations or hardware instructions.

### Naked functions

`[[naked]]` suppresses the managed prologue, epilogue, automatic copy-out,
unwind description, and frame allocation:

```x
[[naked, clobber("memory", "flags")]]
static void context_restore(in uptr frame "rsp") {
    // target instruction built-ins only
    $::_ret();
}
```

A naked function's parameter or result with a register location travels in
that register as raw bits. One without a location, or with `"auto"`, travels
where the function's registered ABI places it, in the ABI's representation
such as the extension of a narrow integer: an `out` or `inout` parameter then
travels as its channel's address. The unnamed arguments of a variadic naked
function also travel where the ABI places them. Callers follow this interface
and the ABI's stack contract, and a call keeps every register outside the
interface and the `clobber` contract, except for the additional clobbers of
a [second return](#user-defined-non-local-control-and-frame-inspection).
Preservation applies to the ABI's register view. The stack pointer and a
frame pointer in use as such are preserved in full.
In the body, a parameter that one
register holds in a mode of its type's width names that register like a
hard-bound register object. Any other parameter, such as a record, a channel
address, a value on the stack or in several registers, or a value that its
register holds only in a wider mode, has no name in the body.

A naked function may use constants, hard-bound register objects, labels, structured `if`/loop control
over values that can be legalized without a spill, and machine built-ins.
`break` and `continue` retain their ordinary nearest-loop meaning; the compiler
checks every resulting join and back edge. It may not use ordinary automatic or
`stack` objects, dynamic stack allocation, variable length arrays, an ordinary
`return`, or an ordinary call that survives raw-compatible inlining. Every
reachable exit must be an explicit target control-transfer built-in, a
`goto` to an external entry, or a `[[musttail]]` return.

A hard-bound object keeps the value last written to it in its register
until the next write or the end of its lifetime, including where control
leaves the function.

A naked function can read and write a local bound to the stack pointer,
including as an instruction operand, and the compiler keeps live values
in registers across a change of stack. Adding or subtracting a constant
from the current stack pointer adjusts the tracked depth by that many
bytes, including when an instruction forms the new address. Any other
write makes the depth unknown on that path and at subsequent joins, so
the compiler stops checking that depth and reports the known peak with
the dynamic stack usage flag. An addition that passes the entry depth does
the same: it takes over bytes that another function left on the stack. An
instruction that only pops is an error there. A `goto` to another function
passes the stack on at any depth. A `goto` to a label of another function
requires the entry depth.

In a naked function, `[[musttail]] return callee(arguments);` jumps to
`callee`'s entry and moves no value. `callee` is named directly, its
parameters are all `in`, and the call passes no unnamed arguments. Each
argument names a hard-bound register object, or a parameter without a name in
the body, that already holds the corresponding parameter in the register where
`callee` receives it, with a type of the same size, class, and signedness; a
parameter without a name passes to an automatic parameter only when both
functions have the same ABI. A result is returned in the naked function's
result register with an agreeing type; where that register holds the type
only in a wider mode, the naked function's result has a register location, or
`callee`'s result is automatic under the same ABI. `callee` receives the stack
that the naked function's callers provide: a `callee` that needs more incoming
stack space or a stronger entry alignment, or that the jump reaches only
through a table such as a GOT, is a required diagnostic. The argument
registers keep their values up to the jump.

A naked function and each of its declarations describe one interface. A
declaration places each endpoint in the register in which the definition
receives or returns it, an automatic endpoint taking the declaration's ABI
placement. For an endpoint whose register holds its type only in a wider mode,
or that is a record, a parameter with a register location in a declaration has
one in the definition, and a result with a register location in the
definition has one in each declaration. A `naked` declaration requires a
naked definition. For a function that can return, a `naked` declaration
repeats the definition's `clobber` list. A call through a declaration without
`naked` may change the definition's interface registers, the declaration's
clobbers, and, unless the declaration is a complete manual interface, the
registers that its ABI lets calls change. A naked definition that may change
another register on return is a required diagnostic. For a `[[noreturn]]`
function the clobber lists may differ, including when a plain declaration
omits the list. The definition's own list still governs its use of scratch
registers.

Because `[[naked]]` functions have no Cross epilogue, parameter copy-out occurs
only through their declared physical output locations. The programmer is
responsible for satisfying the declared stack and preservation contract. The
compiler still diagnoses statically contradictory locations and known invalid
instruction operands.

### Raw-compatible managed inlining

`[[raw_inline]]` marks a managed function that may be called from a naked
function only as a mandatory compile-time inline operation:

```x
[[raw_inline]]
static u64 mix(in u64 value) {
    u64 x = value;
    x ^= x >> 17;
    return x * 0x9e3779b97f4a7c15u64;
}

[[naked, clobber("r10", "r11", "flags")]]
static void entry(inout u64 value "rax") {
    value = mix(value);
    $::_ret();
}
```

`cc` inlines the callee into the naked caller and simplifies the combined code;
no call may remain. The compiler then diagnoses the call if any path would
require:

- a runtime call, managed prologue/epilogue, parameter channel, or copy-out;
- an automatic spill, stack object, VLA, address-taken local, or hidden helper;
- unwind, returns-twice, indirect control, TLS resolution, or another
  managed-only operation; or
- a register, flag, memory, or other resource not permitted by the naked
  function's interface and `clobber` contract.

Temporaries, scalar locals whose addresses are not taken, structured
control flow, pointer accesses, and recursively eliminated `raw_inline`
calls are permitted. Compatibility is checked after optimization, so dead
managed-only code does not invalidate a call. Register allocation may use resources explicitly named by `clobber` and,
while the bound object's value is not needed, a hard-bound register that the
function writes; it shall not create a spill. A `raw_inline` function remains
an ordinary callable function in managed contexts unless `always_inline`
also requires inlining. Taking its address is permitted, but such an indirect
call is never raw-compatible.

## Machine instruction built-ins

Every instruction family available under the selected target/`-march` has one
or more typed, non-linker built-in forms named `$::_mnemonic`, with `_` for each
`.` of the mnemonic, as `$::_add_s` for `add.s`; the target's instruction table
may give a form another name. Conceptual forms:

```text
void $::_movabs(out u64 destination, in u64 source);
void $::_add(inout u64 destination, in u64 source);
void $::_cmp(in u64 left, in u64 right);      // defines condition flags
void $::_push(in u64 value);                  // changes stack depth
void $::_pop(out u64 value);                  // changes stack depth

register u64 value "rax";
register volatile u64 *device "rdi";
$::_mov(value, *device);                      // target load form
$::_mov(*device, value);                      // target store form
$::_mov(value, device[index]);                // target indexed load form
```

Source never redeclares these forms; modes, constraints, and implicit resources
come from the target registry.

### Selection and effects

A mnemonic may have several forms. Selection uses:

- operand count and fixed-width types;
- parameter modes;
- constant ranges and immediate classes;
- current or manually fixed physical locations;
- selected architecture features.

A register input accepts an expression of the operand's type. The compiler
evaluates it into a register of the required class. A constant zero uses
the target's zero register when that register satisfies the input field.
An encodable immediate or memory operand takes precedence over forming a
register temporary. Output and input-output operands still require writable
destinations. An instruction form may require an exact physical register.
The register and spill restrictions of a `naked` function still apply.

No/ambiguous best form is an error. A form whose only effect is its register
result is pure; a form without a result is preserved. A selected form denotes
the instruction's
typed semantics and operand constraints, not an opaque exact-opcode barrier.
The compiler may fold it, combine it with surrounding operations, choose an
equivalent instruction or sequence, or delete it when its result and effects
are unobservable.

An lvalue accepted by an instruction memory operand keeps its pointee width,
`const`, `volatile`, and `atomic` qualification. A form that writes rejects a
`const` lvalue. An ordinary non-atomic form rejects an atomic lvalue; volatile
access remains observable even if the chosen instruction spelling is otherwise
identical to a non-volatile access. Addressing forms and displacement ranges
are selected-target constraints, not portable properties of the lvalue.
For a typed pointer `base`, `base[index]` is also an instruction memory operand.
The target accepts it directly only when the index has an encodable integer
register location and `sizeof(*base)` is an encodable scale; otherwise the
program must form the address explicitly with ordinary arithmetic or another
machine built-in.

Each instruction form declares all register, flag, memory, stack, control, trap,
privilege, volatile, and atomic effects. Those effects and implicit resources
create optimization dependencies. A pure form such as integer `$::_add` can be
optimized like the corresponding language operation; an observable effect is
preserved and ordered exactly as its declared effects require.
Ordered register-stack effects additionally declare their depth change or a
complete reset. The compiler rejects underflow, overflow, mismatched depths
at control-flow joins, and any normal return whose depth differs from the
function's declared interface.

### Patchable values and operand fields

`$::patch(initial, site)` is a runtime scalar expression whose encoded source
field may be rewritten after image loading. The patch cell is initialized to
the statically relocated value of `initial`. Evaluation before an allowed
update yields that value; evaluation after an update permitted by a
target-defined dynamic protocol yields the scalar value decoded from the
current cell. The expression retains the type of `initial`, but it is not a
compile-time constant and shall not be propagated as one:

```x
struct relocation {
    u64 encoded_tag;
    uptr operand_address;
    u32 checksum;
};

u64 encode_tag(in u64 tag) { return tag ^ 0x5a5a5a5a5a5a5a5au64; }
u32 checksum(in u64 tag) { return (u32)(tag ^ (tag >> 32)); }

[[section(".data.private"), used]]
static struct relocation record = {
    .encoded_tag = encode_tag(0xb002ca11u64),
    .checksum = checksum(0xb002ca11u64)
};

global u64 patched() {
    u64 key = $::patch(0xb002ca11u64, record.operand_address);
    u64 result = key + 123u64;
    return result;
}
```

`initial` is a compile-time or link-time scalar value accepted by a
target-declared patch materializer. `$::eval` may compute it, and a relocatable
address plus constant addend is permitted when the target/object format can
encode it. A runtime value, volatile/atomic access, or another patch value is
not a valid initial value.

In an ordinary runtime expression, `cc` creates one site-unique patch-value
operation. Machine selection shall either:

1. absorb that operation into one registered patchable field of a consuming
   instruction without changing replacement-value semantics; or
2. emit a target-declared materializer containing one contiguous patch cell
   and use its result in the surrounding expression.

For example, x86-64 can materialize a `u64` with a patchable `movabs`
immediate. A target with fragmented immediate instructions may instead use a
nearby literal cell; if it has no conforming contiguous representation for the
type, the expression is diagnosed. Target-specific source can retain exact
control by placing the same expression directly in an instruction operand:

```x
struct relocation { uptr operand_address; };
[[used]] static struct relocation record;

global void load_key() {
    register u64 value "rax";
    $::_movabs(value, $::patch(0xb002ca11u64, record.operand_address));
}
```

When it is the complete direct operand of a registered patchable instruction
form, that selected operand field is the patch cell and no separate
materializer is introduced. The initial's scalar type shall be one of that
field's registered exact types; an ordinary immediate's value-fit conversion
does not implicitly change a patch cell's replacement-value type. Use an
explicit cast inside `$::patch` when a different field type is intended. The
same registered type set governs `$::has_patch_operand`; equal bit width alone
does not make an integer field accept floating-point or pointer values.
An enumeration remains nominally distinct from its underlying integer type;
cast explicitly when the field registers that integer type rather than the
enumeration. Ordinary typedef aliases do not introduce a distinct type.

`site` shall be a static sink designator. Its grammar is a static-duration
object followed by zero or more `. member` selections or
`[integer_constant_expression]` selections. It shall designate one complete,
addressable, non-bit-field subobject whose address is a link-time constant.
Calls, dereferences, runtime subscripts, pointer arithmetic, and conditional
lvalues are not static sink designators.

The default sink type is unqualified, non-atomic `uptr` when the target declares
every supported patch-cell address representable by it. A target with separate
code/data spaces, capabilities, tags, or wider patch addresses shall instead
register a scalar built-in patch-address type below `$::target` and require that
type for the affected materializer. No conversion may discard patch-address
information.

`cc` initializes the designated sink with an object-format relocation to the
first byte of the exact contiguous patch cell. It shall not be `volatile`,
atomic, or explicitly initialized by source. Implicit zero initialization from
omission in an aggregate initializer is replaced by the compiler relocation
and does not count as a competing initializer. The containing record, its other
fields, its section, ordering, tag encoding, checksums, visibility, and
retention are entirely user-defined. `$::patch(initial)` omits the address
sink.

The target entry specifies cell width, byte order, encoding, alignment,
permitted replacement values, instruction-cache requirements, and whether
concurrent rewriting can be atomic. The compiler pins the patch-value
operation and field identity: it shall not treat `initial` as the runtime
value, fold surrounding transformations into the cell, merge, resize,
duplicate, or move the cell to a different encoding. In
`$::patch(initial) + 123`, replacement bits always denote the value before
addition; a patcher never has to pre-apply `+ 123`.

The expression is siteful but otherwise side-effect-free. Distinct patch
identities are not known equal even when their initial expressions are equal,
because a loader may patch them independently. Multiple uses of the result of
one evaluation share that one materialized value. Ordinary consuming
operations remain optimizable, including register allocation, scheduling,
algebraic simplification independent of the unknown value, and dead removal of
an unreachable/unobservable site.

A patch identity consists of source-unit identity, procedural-expansion
identity, lexical patch-expression identity, and the concrete generic instance.
Each emitted concrete function instance contains at most one cell for each
identity. Different generic instances therefore receive distinct identities
and cells. Function/block inlining, cloning, tail duplication, and unrolling
shall preserve one cell for an identity or be suppressed.

A `raw_inline` or `always_inline` function shall not contain a
sink-bearing patch expression. A sinkless patch is permitted only when, after
the required inlining, exactly one emitted function contains its identity;
copies in that function share one cell. Otherwise compilation is diagnosed. No facility generates per-expansion sinks. `used` or `retain`
may make a containing definition and record observable.

Each `site` lvalue is written by at most one live patch expression and shall
not have another initializer. A patch site has a stable address only in the
final linked image; ordinary relocation, section movement, or image rebasing
may change it. Patch records, their relocations, and patched instructions remain
visible in the object file.

A conforming materializer shall emit object-format information that prevents
instruction/data relaxation, section merging, identical-code/COMDAT folding,
thunk substitution, or another final-link transform from changing or sharing
the patch cell. When a selected object format or linker cannot express them,
that materializer is unavailable and `cc` diagnoses its use. If an unobservable
site is removed, its unobservable sink relocation is removed with it; an
observable sink makes the associated site observable.

Evaluating `$::patch` is not permitted in `$::eval`, procedural-macro execution,
a static-duration initializer, array bound, attribute, case label,
`$::static_assert`, or another translation-time context.
As with other sandbox-forbidden operations, a well-typed patch expression may
occur in an unselected branch or unevaluated operand. Its source constraints
still apply, and its type is the type of `initial`; querying that type does not
create a patch cell or initialize an address sink.

In the absence of a target-defined dynamic-patching protocol, a patch cell may
be modified only after final image layout and before the first dynamic
execution of its containing site. It is immutable for the remainder of that
program execution. A target may separately provide
`$::feature::repeatable_patch` and `$::feature::concurrent_patch`. Those
features define optimizer visibility, synchronization, atomicity, permitted
execution/update overlap, and required data/instruction-cache maintenance;
neither is implied by ordinary patchable values or operands.

### Output operands

`out`/`inout` operands use parameter-cell semantics:

```x
void advance() {
    register u64 value = 0;
    $::_movabs(value, 0x123456789abcdef0);
    $::_add(value, 4);
}
```

A constant output actual is allowed only when a valid temporary satisfies the
constraints; its result is discarded.

### Memory, flags, and control flow

Memory effects state exact width, alignment, ordering, and atomicity; a pointer
operand grants nothing broader. Branches accept `label` and distinguish direct,
register, and memory classes. A direct jump field that accepts external
entries can also name a function or a visible global label. A jump to a
label in another function has the same contract checks as a `goto`.
Raw branches perform no cleanup, ABI adaptation,
or copy-out. Terminators end the block; raw returns require `naked`.
Privileged/trapping/system instructions remain exposed but unavailable uses are
diagnosed.

### Inline assembly and raw jumps

Cross has no inline-assembly or `goto *expression` syntax. Instructions use
typed built-ins; placement/emission uses attributes; computed goto uses a typed
`label`. Declared instruction effects replace assembly constraint strings.

## Standalone execution and feature detection

Ordinary operations lower to data, relocations, loops and target instruction
sequences. Arithmetic, comparisons and numeric conversions may share code
under core invariant 1. A private call may increase stack use, add a return
address and expose a local symbol in a debugger. It obeys the same rounding
and exception rules as the original operation. The routine has no source
identity or externally usable ABI. A function's `section` attribute places
its own code and does not constrain a shared routine.

Aggregate copy and return, atomics, VLAs, TLS addressing and initialization
itself keep their inline lowering requirements. An unavailable lowering is
an error. Optimizers may transform explicit calls while
preserving behavior, but a link name such as `memcpy` grants no special
semantics. Taking a function address authorizes only the stable adapter defined
by this specification.

### Runtime-free compiler intrinsics

A compiler intrinsic has no linker symbol, hidden state, or library dependency.
Required intrinsics are:

| Intrinsic | Contract |
| --- | --- |
| `$::return_address()` | Runtime-only `uptr` address to which the current machine frame returns; the frame is the containing function after inlining, including in leaves, with no frame or frame pointer required. Only level zero exists; there is no frame walk. |
| `$::stack_address()` | Runtime-only `uptr` value of the stack pointer at this expression, sequenced with variable-length allocations and stack restoration; no frame or frame pointer is required. |
| `$::variadic_next(cursor, T)` | Read the next promoted argument and advance the cursor. An optional final string literal names its ABI. |
| `$::variadic_copy(cursor)` | Return an independent `void *` cursor at the current position. An optional final string literal names its ABI. |
| `$::variadic_start(binding)` | Runtime-only `void` operation that initializes the named variadic binding of the enclosing definition again, as on entry (see “Variadic calls and implementation”). |
| `$::expect(value, constant)` | Evaluate `value` once; return its unchanged boolean/integer/enumeration type; use the converted integer constant only as a frequency hint. |
| `$::assume(condition)` | Type-check but do not evaluate a side-effect-free, non-volatile scalar condition; reaching it false is undefined. |
| `$::unreachable()` | Emit no required instruction; terminate the block; execution is undefined. |
| `$::trap()` | When available, emit a documented inline abnormal transfer; preserve prior sequenced effects; never return normally. |
| `$::alignof(type-or-expression)` | Unevaluated compile-time `uptr` alignment query. |
| `$::offsetof(type, designator)` | Unevaluated compile-time `uptr` offset of a member designator (a member name followed by `.member` and `[constant]` steps) within a complete record type. |
| `$::sqrt(x)`, `$::fabs(x)`, `$::copysign(x, y)`, `$::fmin(x, y)`, `$::fmax(x, y)` | Floating operations whose operands have one floating type, the result type: correctly rounded square root, absolute value, sign transfer, and IEEE 754 `minNum`/`maxNum`, where a NaN operand yields the other operand and operands that compare equal, such as zeros of opposite sign, yield the first; each follows core invariant 1 or is diagnosed. |
| `$::clz(x)`, `$::ctz(x)`, `$::popcount(x)` | Leading zero bits, trailing zero bits, and one bits of the integer `x` at the width of its type, as a `u32`; a zero `x` gives the width for the first two. |
| `$::rotl(x, n)`, `$::rotr(x, n)` | The integer `x` rotated left or right by the integer `n` modulo the width of `x`'s type, so a negative `n` rotates the other way; the result has `x`'s type. |
| `$::bswap(x)` | The integer `x`, whose width is a multiple of 8 bits, with its bytes in reverse order; the result has `x`'s type. |
| `$::memcpy(destination, source, count)` | Copy `count` bytes of the source's object representation to the destination; overlapping ranges are undefined. Return `destination` with its type. |
| `$::memmove(destination, source, count)` | Copy `count` bytes as if through a temporary, allowing overlap. Return `destination` with its type. |
| `$::memset(destination, value, count)` | Store `value` converted to `u8` into `count` bytes of the destination. Return `destination` with its type. |
| `$::static_assert(constant, string)` | Compile-time declaration requiring nonzero `constant`. |
| `$::patch(initial[, site])` | Siteful runtime scalar source with the lifecycle, identity, sink, and lowering contract defined under patchable values. |

Argument counts, operand types and required constant arguments remain source
constraints in untaken branches and unevaluated expressions. In particular,
`expect`'s integer expectation is checked by required translation-time
evaluation, independently of optional ordinary-call folding. Context-dependent
checks in translation-only bodies follow the definition/invocation rule above.

The address intrinsics cannot execute during translation-time evaluation,
including within `$::eval`. `return_address` yields the address that the
frame's return goes to as the frame was entered, whatever calls or stack
adjustments precede the read. A `naked` body has no managed entry state, so
`return_address` is invalid there. `stack_address` is valid in a `naked` body
when its result can be read into the body's declared registers without a
managed temporary, spill, or frame; otherwise it is diagnosed. The existing
target restrictions on `naked` functions still apply.

An assumption condition may use non-volatile object projections, dereferences,
address formation and layout queries. Address formation does not read the
designated object; a layout query does not evaluate its expression operand.
Potentially effectful calls or writes, and volatile/atomic value reads, are
invalid in the condition's potentially evaluated parts. Unevaluated operands
still retain their ordinary source constraints. An assumption never executes
its condition merely to validate it.

`$::trap` and `$::unreachable` perform no copy-out or managed-stack cleanup.
An implementation may offer optional instrumentation that inserts inline
checks ending in `$::trap()`, such as array-bound and output-channel checks
under `-fbounds-trap`; an array-bound check traps when a subscript of an
array with a known bound is negative or not less than the bound, where the
operand of `&` may equal the bound. An output-channel check traps on a
null channel or captured destination before copy-in, copy-out, or forwarding
the channel to a tail call. `no_sanitize("name")` suppresses the
named instrumentation per function, optional instrumentation never applies to
`naked` functions, and no instrumentation calls a helper.
The bit intrinsics `$::clz` through `$::bswap` evaluate at translation time
like operators and, on every target, lower to an instruction or a finite
inline sequence.
The memory intrinsics take object pointers of any pointee type, including
`void *`, an arithmetic `count` converted to `uptr`, and, for `memset`, an
arithmetic `value`. A function pointer is invalid. A const destination or a
pointer to a volatile or atomic pointee is invalid; array qualification is
checked through its element types. Arguments evaluate once, in source order.
The bytes are accessed as `u8` lvalues, with the effective-type rules for byte
types. A zero count accesses no memory and requires no accessible storage.
For nonzero counts each range must designate accessible bytes. Each pointer
may be assumed aligned for its pointee type, including a type's requested
alignment when that request lowers alignment; `void` and byte types give
alignment 1.

Memory intrinsics never call a function: on every target they lower to
inline loads, stores, and loops.

The memory intrinsics also execute during translation-time evaluation,
including `$::eval`, when the evaluator can access the specified bytes under
the same byte-lvalue rules. An inaccessible range, an uninitialized source
byte, or a source byte containing an opaque pointer or code-label
representation is diagnosed when evaluation is required. No runtime storage
or symbolic address is inspected to obtain unavailable bytes. Optional
constant evaluation may instead leave such an expression for runtime.

```x
void copy_matrix(in f32 (*destination)[4], in const f32 (*source)[4]) {
    $::memcpy(destination, source, sizeof(f32[4][4]));
}
```

The atomic intrinsics are listed under “Atomic and concurrent access.”
`$::eval`, `$::runtime`, `$::quote`, and `$::unquote` are translation
intrinsics and therefore emit no runtime operation. Additional intrinsics must
document types, evaluation, effects, feature gates and lowering.

### User-provided libraries

Libraries are ordinary declarations/definitions explicitly linked by the user;
no link spelling has intrinsic meaning. Optional nonconforming modes may add
runtime calls only when explicitly enabled and when every required symbol is
documented.

### Compile-time queries

The preprocessor recognizes these integer queries, including in `#if`:

```text
$::has_builtin($::qualified_name)
$::has_intrinsic($::qualified_name)
$::has_instruction($::qualified_name)
$::has_patch_value(type_name)
$::has_patch_operand($::_instruction, zero_based_operand_index, type_name)
$::has_attribute("qualified_name")
$::has_feature($::feature::qualified_name)
$::has_extension($::extension::qualified_name)
$::has_abi("abi-name")
$::has_mangling("mangling-name")
$::has_profile("profile-name")
$::has_include(<header>)
$::has_include("header")
```

Each returns `1` iff the named category entry is usable under the current
language, target, features, and ABI; otherwise `0`. A positive name query does
not validate a particular operand form.
`$::has_patch_value(T)` tests a generic contiguous materializer for exactly
`T`. `$::has_patch_operand(I, N, T)` tests whether zero-based operand `N` of a
selectable form of instruction `I` accepts a patch cell with exactly type `T`;
it does not assert that unrelated instruction forms are patchable. ABI and
model aliases resolve before testing; unknown features/extensions produce zero;
`has_include` only searches configured paths. Core feature names include
`runtime_free_intrinsics`,
`control_intrinsics`, `atomics`, `variadics`, `fixed_vectors`,
`scalable_vectors`, `address_spaces`, `thread_local`, `integer128`,
`binary128_storage`, `binary128_arithmetic`, `evaluation`,
`automatic_evaluation`, `generics`, `generic_types`, `procedural_macros`,
`syntax_extensions`,
`embedded_assets`, `patchable_values`, `patchable_operands`, `repeatable_patch`,
`concurrent_patch`, `raw_inline`, `contextual_attributes`,
`external_models`, and `operator_binding`, each below `$::feature::`.
`patchable_values` reports a generic materializer for at least one core scalar
type; `patchable_operands` reports at least one explicit instruction field.
The two dynamic-patching features are absent unless their stronger lifecycle
contract is registered. This specification defines no `$::extension::` names; an
implementation documents any extension it provides.

### Predefined `$::` macros

Target-aware `cpp` and `cc` provide at least:

```text
$::language::version          900i64
$::language::version_major    0
$::language::version_minor    9
$::target::triple             "canonical-target-triple"
$::target::abi                "canonical-abi-name"
$::target::mangling           "canonical-mangling-name"
$::target::profile            "canonical-profile-name"
$::target::byte_bits          8
$::target::pointer_bytes      /* target value */
$::target::order_little       1234
$::target::order_big          4321
$::target::byte_order         /* one of the order macros */
$::target::data_cache_line    /* first data or unified cache's line bytes, or 0 */
```

These immutable object-like macros may be tested with `defined`; source cannot
define or undefine them. `$::source::file` and `$::source::line` are also
predefined. `$::source::layout` is never defined for source; a linker defines
it as `1` while it preprocesses a layout script. Targets may add structured
`target::arch`, `os`, `feature`, and
`object_format` names; unselected facts are absent, not zero. No hosted or
other-compiler compatibility aliases exist. `cpp` accepts model, profile,
target, ABI, mangling, and feature options so its environment matches `cc`.

`$::target::data_cache_line` is the line length in bytes of the lowest-level
declared data or unified cache, preferring data at the same level. It uses
the selected `-march` CPU's model, including inherited facts, independently
of `-mtune`, and is zero without facts. This is a model fact, not runtime
hardware discovery or a guarantee about cache sharing between cores. A
buffer can use it as its alignment:

```x
#if $::target::data_cache_line
[[aligned($::target::data_cache_line)]]
#endif
global u8 transfer_buffer[256];
```

## Attributes and code-generation control

Attributes use `[[qualified_name(arguments)]]`; comma-separated entries may
precede a declaration, follow its declarator, or precede a statement when the
target is unambiguous. `[[...]]` is an isolated grammar context, so its names
are compiler attributes without a `$::` root. `[[$::name]]` is invalid and
receives no compatibility interpretation.

A leading attribute applies to the subjects of the declaration that can carry
it: each declared entity, or the type it declares or defines inline. When an
inline record or enumeration definition and a declared
entity could both carry it, for example `aligned` on an inline record
followed by an object, typedef, member, or function definition, or `packed`
on an inline nested record inside a member declaration, the placement is
ambiguous and is an error; it is never applied to both. Put type layout
attributes after the tag name (after `struct`/`union` for an anonymous
definition), before `{`, and entity attributes after the declarator:

```x
struct Record [[aligned(16)]] { u8 byte; } object;
struct Small { u8 byte; } separately_aligned [[aligned(16)]];
struct Outer { struct Inner { u8 byte; u32 word; } member [[packed]]; };
```

An explicit entity-side placement never falls back to the inline type when it
is invalid for the entity. These ownership constraints are checked when the
declaration survives expansion; captured syntax preserves the written
placement.

An attribute region, one or more attribute specifiers followed by a braced
group of external items, applies its attributes to each declaration and
definition in the group for which they are valid, as leading attributes: an
attribute is valid for a declaration when its subject matches, so function
attributes apply to functions (`abi`, `clobber`, and `stack_cleanup` also to
typedefs and objects of function or function-pointer type), symbol attributes
as the declaration's definition status and linkage allow, `constructor` and
`destructor` to function definitions and to initialized objects of
function-pointer type or arrays of it, layout attributes to typedefs and
record definitions, and `underlying` to enumerations. An attribute written
on a declaration inside takes precedence over a region attribute of the same
name, regions nest, and a region attribute valid for none of the region's
declarations is an error. Like a `syntax` region, an attribute region is a
transparent declaration group that creates no namespace or scope.

```text
[[abi("sysv_abi")]] {
    i32 c_read(in i32 fd, in void *buffer, in uptr count);
    i32 c_close(in i32 fd);
}
```

Core attributes use one identifier, for example `[[interrupt("irq")]]`. A target
may define qualified contextual names. Unknown attributes are errors.
Cross has no user-defined attributes or ignored annotation namespace;
procedural macros and activated syntax declarations provide explicit
user-defined source transformation.
`$::has_attribute("qualified_name")` tests the contextual spelling.

The following object, type, and symbol attributes are normative:

| Attribute | Contract |
| --- | --- |
| `aligned(N)` | Minimum alignment already specified by this document. |
| `packed` | Packed record or member layout already specified by this document. |
| `atomic` | Gives the attributed object or pointed-to type the atomic access contract. |
| `underlying(T)` | Selects the exact integer representation of an enumeration. |
| `may_alias` | Accesses through the attributed type may alias incompatible effective types. |
| `storage` | On an object definition of any type: provides raw storage with no declared effective type. |
| `address_space(N)`, `address_space("NAME")` | Selects a target or model address-space-qualified type. |
| `byte_order("order")` | On a typedef of an integer or floating type or on a record or union definition: the stored byte order, `big` or `little`. |
| `vector_size(B)` | Defines a fixed vector of total size B bytes. |
| `ext_vector_type(N)` | Defines a fixed vector with N lanes. |
| `scalable_vector(N)` | Defines a target-scalable vector with at least N lanes. |
| `section("name")` | Places a definition in the named object-file section. |
| `used` | Requires emission when a definition is otherwise emit-capable. |
| `retain` | Requires the object format/linker retention flag as well as emission. |
| `export` | Preserves a `global` definition's external linkage in whole-program compilation. |
| `weak` | Gives an external definition weak binding. |
| `weakref("name")` | Emits a weak undefined reference to the given link name. |
| `alias("name")` | Defines the entity as an alias of a compatible definition with that link name. The alias declaration determines the linkage of the alias regardless of the order of compatible declarations in the group. |
| `visibility("kind")` | Selects `default`, `hidden`, `protected`, or `internal` visibility when supported. |
| `noinit` | Places an uninitialized static-duration object in non-zeroed storage. |
| `address(N)` | On a declaration without an initializer or body: the entity is at the fixed address `N`, a nonzero `uptr` value; it has no link symbol, no storage is emitted, and references use that address. A definition of it in the group, or `alias`, `weakref`, or `thread_local` with it, is an error. |
| `exhaustive` | On a structure definition: a brace initializer of the structure must initialize each member other than an unnamed bit-field. |
| `thread_local` | Gives a static-duration object thread-local storage. |
| `tls_model("model")` | Selects a target TLS model for a thread-local entity. |
| `link_name("name")` | Names a function, object, or global label. A `static` function or object keeps local linkage. |
| `maybe_unused` | On a function, an object, a local variable, or a parameter: the entity may be unused, and no warning says that it is. |

`section`, symbol binding, aliasing, visibility, retention, TLS, and `noinit`
are valid only where the selected object format can represent them. An alias
must have compatible type, size, alignment, address space, and ABI and must
resolve within the same final link. A `noinit` object shall not have an
initializer and its initial value is indeterminate. `used` prevents compiler
elimination but does not by itself stop section garbage collection; `retain`
does both when supported. A TLS model whose access sequence requires a resolver
call is unavailable in standalone translation; user code may instead declare
and call its own resolver explicitly.

### Processor features of a function

`target` takes one or more nonempty string literals. Each names a selectable
feature of the translation target, with an optional `no-` prefix to disable
it. Unknown names are errors. The function starts with the translation's
resolved features. Apply the selections as explicit target switches,
including their prerequisites, conflicts and dependent features. There
shall be at most one such attribute per function declaration. Declarations
and definitions of one entity shall agree on its presence and resolved
selection. Instances of a generic function inherit the selection.

The selection controls instruction availability and code generation for the
body. Preprocessing queries in a body enclosed by a written `target`
selection use that selection, including in conditional directives. A later
syntax expansion does not repeat preprocessing.

The attribute is outside the function type. Argument and result transport
use the translation's target settings. Disabling a register required by
that interface is an error. Calls through names and pointers impose no
feature check. Executing an instruction requires a processor and execution
environment that support it. Inlining requires the caller to have every
feature of the callee and the same instruction state. A required inline
call that fails this condition is an error.

### Named sections

`[[section("name")]]` places a `static` (including a function-local static),
compilation-group, or `global`
object/function definition in the exact object-file section named by the
nonempty string. Declarations and definitions of one entity must agree.

```x
[[section(".boot"), used, aligned(16)]]
global void boot_entry() {
    // No startup or entry semantics are implied by the section name.
}
```

It implies no linkage, retention, entry-point, or section flags. Those come
from other attributes, the target/object format, or a user linker script. A
global label remains in its function's section. Unrepresentable names or
placements are diagnosed. The definitions a source unit places in one named
section are emitted into that section contiguously in definition order, with
only the padding their alignments require; `-ffunction-sections` and
`-fdata-sections` affect only definitions without an explicit section, which
they place in a section named after the definition's link name in the object
format's convention. Where the object format retains whole sections, a
`retain` definition retains the named section that holds it, with every
definition placed there. A section has the properties that all of its objects
need together: it is writable when it holds an object that is not constant,
and it starts in storage the loader zeroes only when each of its objects may.
Functions and objects, or thread-local and other objects, share a section only
where the object format gives them the same flags.

### Initializer tables

`[[constructor]]` on a function definition places an entry for the function
in the initializer table of the selected profile, whose entries a C runtime
calls before `main`, as it does for GCC's `constructor` attribute.
`[[destructor]]` places an entry in the profile's finalizer table, whose
entries the runtime calls when the program exits normally. Cross adds no
code that calls either table: the startup and exit code that the program is
linked with does, and an entry that nothing calls never runs. The model
entry of each table ([models.md](models.md#initializer-table-entries))
gives its sections and the ABI of its calls; under a profile without the
table, the attribute is an error.

The function takes no parameters and returns `void`, and may have any
linkage; its entry calls it through an adapter when its ABI differs from the
table's. On a static-duration object with an initializer, the attribute
places the object itself in the table. The object's type is the table's
entry type, a pointer to a function without parameters or result under the
table's ABI, or an array of such pointers. The attribute implies `used`. It
is invalid on a function declaration without a body, a generic function, and
a translation-only function, with `section`, `thread_local`, `noinit`,
`address`, `alias`, or `weakref` on the object, and as both `constructor`
and `destructor` on one object. Entries follow one another without padding,
so an entry object cannot be aligned beyond its type.

An optional priority, an integer constant expression from 0 to 65535, orders
the entries of a table: constructors with lower priorities run first, and
destructors with lower priorities run last. An entry without a priority has
priority 65535. The order of entries with equal priorities is unspecified. A
priority other than 65535 is an error for a table without prioritized
sections.

```x
[[constructor]]
static void set_up() {
}

[[constructor(101), destructor(101)]]
static void logging() {
}
```

The following function and statement attributes are normative:

| Attribute | Contract |
| --- | --- |
| `noreturn` | The function has no normal return. |
| `returns_twice` | One invocation can resume its caller more than once. |
| `abi("name")` | Selects or asserts a registered ABI. |
| `clobber("resource", ...)` | Declares additional machine-state effects. |
| `naked` | Suppresses the managed frame; endpoints without locations take the registered ABI's placement. |
| `raw_inline` | Permits mandatory inline-and-verify use from naked code. |
| `eval_only` | Requires every direct call to evaluate and gives the function no runtime symbol/address. |
| `runtime_only` | Prevents translation-time entry into the function. |
| `macro` | Defines a one-token-tree procedural macro and implies `eval_only`. |
| `syntax_expander` | Defines a one-match syntax expander and implies `eval_only`. |
| `operator("token")` | Binds one exact unary or binary operator signature to this ordinary function. |
| `stack_cleanup("caller" or "callee")` | Selects ownership of a manual stack argument area. |
| `variadic(binding, ...)` | Names incoming ABI state used to traverse variadic arguments. |
| `constructor`, `constructor(P)` | Places the function in the profile's initializer table, which the program's runtime calls before `main`; see [Initializer tables](#initializer-tables). |
| `destructor`, `destructor(P)` | Places the function in the profile's finalizer table, which the program's runtime calls at normal exit. |
| `target("feature", ...)` | Selects processor features for this function. |
| `always_inline` | Every call that can legally be inlined must be inlined; otherwise diagnose. |
| `noinline` | Calls to the function are not inlined. |
| `unique_address` | Keep the function's entry address distinct from every other function's. |
| `cold` / `hot` | Supplies a layout and optimization-frequency hint. |
| `interrupt("name")` | Selects a registered interrupt ABI of the target. |
| `no_stack_protector` | Suppresses stack-protector instrumentation for this function. |
| `no_sanitize("name")` | Suppresses the named optional instrumentation for this function. |
| `musttail` | On a `return` statement, requires a tail transfer or a diagnostic. |
| `likely` / `unlikely` | On a statement or label, hints at relative path frequency. See [Statements and control flow](#statements-and-control-flow). |
| `fallthrough` | On an empty statement, `[[fallthrough]];`: control continues into the next label on purpose; see [Statements and control flow](#statements-and-control-flow). |
| `effects(...)` | Declares the memory accesses and return behavior of a call. See [Declared effects](#declared-effects). |
| `expand(name)` | Runs a [call expander](#call-expanders) at each direct call. |
| `check(name)` | Runs the call checker `name` at each direct call of the function; see [Call checkers](#call-checkers). |
| `fp_exceptions(behavior)` | On a function definition: the floating exception behavior of its operations, `ignore`, `maytrap`, or `strict`; see [Types and object model](#types-and-object-model). |
| `checker`, `checker("warning")` | Defines a call checker, controlled by the named warning when one is given; implies `eval_only`. |

Compatible function attributes accumulate over the declarations and definition
of a function. In particular, `returns_twice` and `noreturn` each apply to the
function if any declaration or its definition specifies the attribute.

`[[noreturn]]` is the sole no-return declaration spelling. Its calls perform
no copy-out. Output-capable parameters are permitted but warned as unobservable.
No caller resumes after such a call, so its clobbers impose no preservation
requirements on the caller. Declarations of a `[[noreturn]]` function may
differ from its definition in clobbers. Each list must name valid resources.
The ABI, endpoint and other redeclaration checks still apply.
A `return` statement in such a function is an error, even if unreachable.
If control can reach the closing brace, the compiler warns by default
(`-Winvalid-noreturn`). Returning at run time has undefined behavior.
Mandatory translation-time evaluation diagnoses a reached normal return or
fallthrough from a `noreturn` function, including an ordinary helper. Failed
evaluation retains its original failure; it is not a normal return.
`[[returns_twice]]` requires a stable ABI and only `in` parameters.
An ABI with `no_caller` designates an entry function. It requires
a managed `[[noreturn]]` function returning `void`, with only `in`
parameters in automatic locations. It may be variadic. A `return`
statement or a reachable closing brace is an error. If the compiler
cannot determine reachability and execution reaches the brace, it traps.
The entry also traps if a direct call to an external `noreturn` function
returns unexpectedly.
The entry has no return address. Using `$::return_address()` in its
body, calling the entry, taking its address or using its ABI on a
function pointer is an error. Its link name has no effect on these rules.

`interrupt` uses the complete entry and exit contract of its registered
ABI. All declarations of the function must select the same interrupt name.
The function is managed, nonvariadic and returns `void`. Its parameters
must match the entry's inputs in order. It cannot use a dynamic ABI,
an explicit ordinary ABI, physical endpoints or additional clobbers.
Taking its address is permitted. A direct call is an error. Entering it
without establishing the machine state required by its ABI has undefined
behavior.

Function declarations cannot carry the object-storage attributes `noinit`,
`thread_local`, or `tls_model`, or the return-statement attribute `musttail`.
The pairs `always_inline`/`noinline`, `eval_only`/`runtime_only` (including
implicit eval-only meta signatures), `hot`/`cold`, and `raw_inline`/`naked` are
conflicting contracts. These declaration constraints apply even to unused
functions, uninstantiated generic declarations, and translation-only helpers;
erasure or non-execution does not waive them. Parsed captures may retain such
declarations for inspection and discard; surviving declarations receive the
ordinary checks.

Managed stack allocation, alignment, saves, and restores are compiler-generated
instructions. Unwind tables (CFI, SEH, or the records of an `unwind` model
entry, see [models.md](models.md#unwind-entries)) describe those
instructions; they neither allocate the frame nor supply an unwind
runtime. Unwind tables are emitted only with
`-funwind-tables` or `-fasynchronous-unwind-tables`. Under the default
`-funwind-model=none`, without unwind tables, `-felide-noreturn-saves` lets a
function omit the save of an incoming preserved register if it changes only
on paths that cannot return. This includes the return address when only
such paths overwrite it. Local storage, call alignment, and values live
across calls are always kept. `-fno-elide-noreturn-saves` keeps the saves.
`-funwind-model=platform` keeps incoming frame state intact for a platform
unwinder. See [targets.md](targets.md#object-formats).

A function's inferred register clobbers account only for paths that can
return to its caller. This applies to dynamic interfaces, `-fipa-ra` and
`[[musttail]]` compatibility regardless of the save or unwind options.
A tail transfer to a function that may return counts as a returning path.

`[[musttail]] return callee(arguments);` is valid only when caller and
callee have compatible physical ABI, stack cleanup, result locations, and
clobber contracts. Any caller parameter outputs must either have been delivered
before the transfer or be forwarded in exactly the locations from which the
tail callee will deliver compatible results: a caller output passed directly
as an `out` or `inout` argument of the same type is forwarded, and the caller
delivers its other outputs, and the current value of an output forwarded to an
`inout` parameter, before the transfer. Destruction of managed dynamic
storage and restoration of the caller frame must also be expressible before
the tail transfer. Failure of any condition is a required diagnostic.
The returned expression, after ignoring redundant parentheses, must be a call.
This source-shape constraint applies even in untaken branches, unused helpers,
and uninstantiated generic definitions. A parsed capture may retain the source
for inspection or discard; surviving source receives the check.
During translation-time execution, a `[[musttail]]` return releases the
caller's frame before the callee runs, so a chain of tail calls does not count
against the evaluation depth limit. The physical requirements above apply only
to emitted functions; a translation-only function needs only the call shape.

Target descriptions may add qualified contextual attributes and must document
their contracts. Cross does not recognize `__attribute__`, `__declspec`, or
vendor-qualified compatibility aliases.

### Declared effects

A function declaration or definition may carry one `effects` attribute.
All declarations of the same function must either omit it or specify the
same form. The attribute applies to the function, including calls through a
pointer. It is independent of the ABI and of the function's spelling.
Without the attribute a declaration makes no such guarantees.

The read and write sets are independent. The grammar is

```text
effects     = "effects" "(" ( "none" | read-clause [ "," write-clause ] | write-clause ) ")" .
read-clause = "reads" [ "(" locations ")" ] .
write-clause = "writes" "(" locations ")" .
locations   = "arguments" [ "," "inaccessible" ] | "inaccessible" .
```

An omitted clause permits no access of that kind. `none` specifies two
empty sets. Bare `reads` permits reads of any memory, including
inaccessible state. A list permits access only to the union of its
locations. Writing storage does not imply permission to read it.

* `arguments` denotes the objects into which the call's pointer arguments
  point, including subobjects. This includes pointer arguments passed
  through `...`. A pointer loaded from one of these objects does not by
  itself add its destination to the set.
* `inaccessible` denotes state that the program reaches only through calls
  that may access such state, such as state outside the program and a
  function-local `static` object, not located at a fixed `address`, whose
  address does not leave the invocations of its function. Each generic
  instance has its own such object. Objects declared outside a function
  are not inaccessible state. All calls that access such state may access
  the same state.

A thread-local function-local `static` object qualifies separately for
each thread. A named section is permitted. Once the object's address
leaves those invocations, including through section boundaries, the
object is not inaccessible state.

For example, `effects(writes(arguments))` permits filling argument storage
without reading memory. `effects(reads, writes(arguments))` also permits
reading any memory. `effects(reads(arguments, inaccessible), writes(inaccessible))`
permits reading argument storage and updating inaccessible state.

The limits include accesses by callees. They exclude the invocation's
private automatic storage, parameter cells and result transport, and
reads of string literals and of objects whose definitions have
`const`-qualified, non-`volatile` types. This exclusion covers subobjects.
For an `alias` the target's definition decides. An unknown target does
not qualify. The type of the accessing lvalue does not determine the
exclusion. A read through a `const T *` argument counts as an argument
read. Evaluation of arguments and copy-out to the caller follow the
ordinary call rules.

Every form promises that the call returns normally exactly once and
performs no volatile access, atomic operation or I/O. It is incompatible
with `noreturn` and `returns_twice`. For a form without writes the result
depends only on argument values and the permitted reads. In particular
`effects(none)` makes the result a function of the argument values alone.
An unused such result may be discarded and equal calls may share a result
while their inputs remain unchanged. Accesses may move across a call when
the declared effects cannot interfere with them.

A call that violates its declaration has undefined behavior. A provable
contradiction in a visible definition is diagnosed.

### Call expanders

`[[expand(name)]]` names a translation-only function resolved at the
declaration like a call checker. It must be a static, nongeneric,
nonvariadic definition with one `in $::meta::call` parameter and result
`$::meta::tokens`. A declaration can name one expander. Declarations that
name one must agree on its name.

At each direct call, after validation of the original source and any call
checkers, before translation-time folding of the call or its arguments,
the expander receives the call. An empty token sequence leaves the call
unchanged. Otherwise the complete sequence must parse as one expression
of the call's result type. Failure of expansion or invalid output is an
error. The replacement is checked as source and can itself make direct
calls. An expander is inactive within its own replacement, including nested
expansions. Taking a function's address does not expand it.

At execution of the replacement all arguments are evaluated exactly once
in the original left-to-right order, with the original parameter conversions
and cell semantics. The expression then executes with those bindings.
`$::meta::argument(call, i)` returns tokens naming the private binding of
argument `i`. Repetition, omission and conditional use of these tokens have
no effect on argument evaluation. They cannot be captured by a source name.
Other tokens retain their quotation and splice contexts.

### Call checkers

`[[check(name)]]` on a function declaration names a *call checker*, a
translation-only function that checks the arguments of each direct call of
the declared function. `name` is resolved as a function name where the
declaration is, and must name a function defined with `[[checker]]`;
`$::format::printf` and `$::format::scanf` name the checkers built into the
compiler; their implementation names have private identities and do not merge
with user declarations. A declaration may name several checkers, and every
checker that a declaration of the function names checks each call.

A checker is a `static`, nongeneric definition with one `in $::meta::call`
parameter and a `void` result. At each direct call of a checked function,
including calls in file-scope initializers and assertions, in generated code,
in generic instances, and in translation-only functions, the compiler evaluates
the checker with that call after source validation and before translation-time
evaluation folds the call or its arguments; an instance of a generic function
reports a diagnostic at one source position once. A checker reports with `$::meta::warning`,
`$::meta::note`, and `$::meta::error` at the spans the call provides. An
error, or a failed evaluation, is an error at the call. `[[checker("warning")]]`
names a warning that the implementation documents
([invoke.md](invoke.md#warnings)); the checker then runs only while that
warning is enabled, and its warnings are that warning. Without a name, the
checker always runs and its warnings are not selectable.

A `$::meta::call` value is an opaque translation-time value that describes one
call:

| Operation | Result |
| --- | --- |
| `$::meta::argument_count(call)` | The number of arguments, as `uptr`. |
| `$::meta::argument_type(call, i)` | The type of argument `i`'s value: unqualified, with an array or function converted to a pointer, before conversion to a parameter type or variadic promotion. |
| `$::meta::argument_span(call, i)` | The span of argument `i`. |
| `$::meta::argument_string(call, i)` | The bytes of argument `i`, including the terminating zero, when it is a string literal, possibly parenthesized or cast; otherwise empty bytes. |
| `$::meta::argument_is_constant(call, i)` | `bool`, whether argument `i` has a source arithmetic constant value after parameter conversion. |
| `$::meta::argument_integer(call, i)`, `$::meta::argument_float(call, i)` | That integer value converted to `u128`, or floating value converted to `f128`, respectively. An absent value or wrong kind is an error. |
| `$::meta::argument(call, i)` | In a call expander, the argument binding as `$::meta::tokens`. |
| `$::meta::parameter_count(call)`, `$::meta::parameter_type(call, i)` | The number of the callee's named parameters, as `uptr`, and the adjusted type of parameter `i`. |
| `$::meta::is_variadic(call)` | `bool`: whether the callee takes unnamed arguments. |
| `$::meta::call_span(call)` | The span of the call. |
| `$::meta::abi_type(call, name)` | The scalar type that the callee's ABI model names `name` with a `type.name` property ([models.md](models.md#entry-properties)), or `void` when the model names none. |

Source arithmetic constants include evaluable numeric and character
literals, enumerators and constant layout queries, and their arithmetic,
logical, conditional and cast expressions. A call, variable or object read
does not qualify. A failed constant probe yields false. Indices follow
the index rules of “Embedded assets and translation-time bytes”. An index
out of range is an error.

`$::format::printf` and `$::format::scanf` check a call's format string
against its arguments as the C printf and scanf functions read them, with the
conversions, flags, length modifiers, `*` operands, and `N$` operand numbers
of C and POSIX. The format is the callee's last named parameter that points to
an 8-bit integer. A format that is not a string literal is not checked. When
the callee is variadic, its unnamed arguments are the format's operands,
starting after all named parameters, including any after the format;
otherwise only the format is checked. The C types that conversions and length
modifiers name are the types that the callee's ABI names `char`, `short`,
`int`, `long`, `long_long`, `size_t`, `ptrdiff_t`, `intmax_t`, `wchar_t`,
`wint_t`, `float`, `double`, and `long_double`; an integer argument matches
the width of its type after the default argument promotions, whatever its
signedness. When the ABI names no `int`, only the format and the number of
arguments are checked. Their diagnostics are warnings of the format warning
(`-Wformat`). The printf `%m` conversion consumes no value operand, but its
width and precision stars consume integer operands. Destinations of printf
`%n` and scanf conversions must be writable. Allocating scanf `%ms`, `%mc`,
and `%m[` conversions require a pointer to a pointer to the ABI's `char`;
their `l` forms require a pointer to a pointer to the ABI's `wchar_t`.

```x
[[abi("sysv_abi"), check($::format::printf)]]
i32 printf(in const u8 *format, ...);

global void show(in i64 count, in const u8 *name) {
    printf("%s: %ld\n", name, count);   // long is 64 bits in this ABI
}
```

## Compilation and separate compilation

`cc` preprocesses each primary input independently, preserves its namespace and
import structure, collects visible procedural macros, expands explicit `name!`
regions, parses the resulting Cross, collects declarations, instantiates
explicit generics, resolves the target data model and applicable names/types,
and validates source constraints before replacing evaluated expressions.
Required and opportunistic evaluation use that target's conversion and
arithmetic rules; staging cannot suppress constraint diagnostics. The compiler
then completes group-wide checking, call-graph construction, ABI
allocation, optimization, and code generation. Macro state never crosses a
primary-input boundary; compatible declarations and undecorated definitions do
cross source units in the same group. File order does not affect semantic
resolution. A procedural invocation requires its macro definition to be
visible through its primary input, normally by textual inclusion.

The output of a compilation is a function of its inputs, options, loaded
models, and compiler build: the same command on the same files produces
byte-identical preprocessed, assembly, object, and dependency output
regardless of the working directory, environment, host, thread count, or
allocator behavior. A source unit is identified by its primary input's path as
written on the command line, after `-ffile-prefix-map=OLD=NEW` replaces a
leading `OLD` with `NEW` (when several mappings match, the last one applies);
`$::source::file`, source-unit identities,
implementation-internal symbol names, and debugging information use that
spelling, never a path the compiler resolved, and record `.` as the
compilation directory. Source units of separate commands with the same
identity have the same implementation-internal names, including the link
names of `global` entities named with `$::meta::gensym`. For fixed inputs and options, source-unit identity and emission order
are deterministic. Units follow command-line order. The offsets of symbols
in shared sections may change when any input changes.

The inputs of one `cc` command form one compilation group, unless the command
names groups (see “`cc`: Cross compiler driver”): then the inputs of each
named group, and the inputs without a group, form one compilation group each,
and one native object holds them all. Objects produced by separate commands belong
to separate groups. A `global` entity may be defined in only one group of a
command, and no call is inlined from one group into another.
At the end of a group:

1. a visible compatible definition resolves the reference and may use a
   dynamic ABI;
2. otherwise a declared function becomes an external reference using its
   complete stable manual ABI or the selected registered ABI;
3. an undeclared call is an error.

Consequently, an undecorated `mod::foo2` definition can satisfy calls when
`mod.x` and `app.x` are compiled together. When compiled separately, the caller
emits an external reference but the defining object exposes no external symbol,
so linking fails. Marking the definition `global` makes separate linking valid.

Types have no linkage: each source unit sees the tags, typedefs, and
enumerators that it declares or includes. File- and namespace-scope
definitions of a record, union, or enumeration with the same tag and the same
token sequence after preprocessing, including the attributes that apply to
them, in several source units of a group denote one type, so a header that
defines types may be included by several inputs; the `n`-th anonymous
definition with a given token sequence in one unit and the `n`-th in another
also denote one type. The enumerators of such definitions are one entity each,
and a typedef names the merged type in every unit that declares it. Two
definitions of a tag with different token sequences, and two enumerators of
the same name in different enumerations, are errors.

## Interoperation

### C interfaces

A C-facing function shall be `global`, explicitly select the platform ABI,
have a C link name when required, and use `in` for every parameter passed by C
value. The default Cross ABI is not a C ABI:

```x
[[abi("sysv_abi"), link_name("write")]]
global i32 c::write(in i32 fd, in const void *buffer, in uptr count);
```

An `out T` or `inout T` platform-ABI parameter is compatible with a C `T *`
channel, not a C `T` parameter. The C implementation receives a pointer to a
temporary channel, so it may store the result through that pointer.

Structures, unions, enumerations, bit-fields, variadic arguments, and ordinary
results are interoperable only when their Cross declarations match the selected
C ABI's layout and promotion rules.

Cross type spellings do not depend on a C implementation's source keywords.
At an interface, `iN` and `uN` match a C integer type only when that type has
the same N-bit representation and the ABI gives it the same classification;
`i128/u128` require a C extended integer with the same representation and ABI
classification. `f32` and `f64` analogously require binary32 and binary64
representation and classification. `f80` or `f128` matches a C extended
floating type only when its value format, object layout, and ABI classification
all agree; the spelling `long double` alone establishes none of these facts.
`iptr` and `uptr` match suitable pointer-width C integer types,
not object pointers themselves. `fptr` matches a C floating type only when its
registered format and ABI class agree. `bool` is an eight-bit Cross integer and
is not assumed to match any particular C boolean type. Headers shared across
languages should define their C-facing spellings explicitly and verify layout.

The `abi` name should match the producing toolchain's conventional name.
For example, an x86-64 interface may use `abi("sysv_abi")` or
`abi("ms_abi")`, while a MIPS interface may use `abi("o32")` or `abi("n64")`.
Aliases resolve to the same canonical function type.

### Assembly interfaces

Assembly-facing functions should declare every fixed operand location, ordinary
result location, clobber, stack-cleanup rule, and exact link name. Omitted
information is filled from the named registered ABI; use a target-defined
`abi("none")` or equivalent only when that entry exists and the interface is
fully specified.

An assembly implementation of a result-bearing parameter must place the final
value at its output endpoint. For `*reg` or standard pointer-channel lowering,
it stores the final value through the supplied address before normal return.

### Cross version compatibility

Pre-1.0 drafts do not promise source or binary compatibility with one another.
A compiler need not accept source or objects of another draft. Every source unit
in one compilation group uses the compiler's advertised draft, and separately
compiled objects must agree on every interface they share.

A global interface's parameter modes and ABI contract are part of its binary
interface even though the default Cross link-name encoding does not encode
them. Changing a mode, location, cleanup rule, target data model, target
features used by ABI classification, or selected registered ABI requires
recompiling callers or changing the link name.

`$::language::version` lets source test the draft it is compiled under; it does
not adapt an existing binary interface.

## Toolchain interface

### `cpp`: Cross preprocessor

```text
cpp [options] input.x ...
```

`cpp` implements this document's preprocessing pipeline and emits Cross
accepted directly by `cc`.

The core options are:

```text
-Dname[=value]  define a macro
-Uname          undefine a macro
-Ipath          add an include/embedded-asset search directory
-isystem path   add an include/embedded-asset search directory
-include file   force an include
-imacros file   process a file for macro definitions only
-o file         select output
-M/-MM          emit dependencies
-MD/-MMD        emit source and dependencies
-MF/-MT/-MQ     control dependency output
-MP             add phony targets for prerequisites
-ffile-prefix-map=OLD=NEW
                spell source paths starting with OLD as NEW
-target triple  select the target macro and feature environment
-march=name     select target instruction compatibility
-mtune=name     select target scheduling and cost preferences
-moption/-mno-option/-moption=value
                set a registered target option
-mabi=name      select the target ABI macro and registry environment
-mmangling=name select the name-mangling model
-mprofile=name  select a compiler-model profile
--model=file    load one explicit compiler-model file
--model-path=dir
                add a compiler-definition search directory
--help          show command help
--version       show tool version
```

`.i` denotes saved canonical Cross. `cc` accepts it without preprocessing and
recovers source units/positions from compiler-generated markers.

Joined and separated option arguments are accepted where shown; unknown options
are rejected. Options and macro state apply independently to each primary
input. `-include` precedes that input; `-imacros` retains only definitions.

Inputs are emitted in command-line order with unit boundaries and line markers,
to standard output or the single `-o` file. `-E` is the explicit/default
standalone `cpp` mode.

### `cc`: Cross compiler driver

```text
cc [options] [group=]input.x ... [[group=]@file ...]
```

The required core options are:

```text
-E              preprocess only
-S              emit assembly
-c              emit object code
-o file         select the output
-o name=file    declare the output name of $::io::write
-I/-D/-U        pass preprocessing controls
-target triple  select the target
-march=name     select target instruction compatibility
-mtune=name     select target scheduling and cost preferences
-mabi=name      select the default compilation ABI from loaded models
-mmangling=name select a loaded name-mangling model
-mprofile=name  select a loaded compiler-model profile
--model=file    load one explicit compiler-model file
--model-path=dir
                add a compiler-definition search directory
-O0/-Og/-O1/-O2/-O3/-Os/-Oz
                select a loaded standard optimization preset
-O=name         select any loaded optimization preset
-g[=name]       emit debugging information per a loaded debug entry
-g0             emit no debugging information
-foption/-fno-option/-foption=value
                set a registered target-independent compiler option
-moption/-mno-option/-moption=value
                set a registered target option
-Wname/-Wno-name
                enable or disable a registered warning or warning group
-Werror, -Werror=name, -Wno-error=name
                make warnings errors
-w              report no warnings
--print-abis    list the selected target's ABI registry
--print-models  list loaded model sources
--print-profiles list loaded profiles
--print-manglings list loaded name-mangling models
--print-optimizations list loaded optimization presets
--print-options[=category]
                list registered options, values, availability, and origins
--print-keywords list every reserved source keyword
--print-builtins list all $:: built-ins and their category
--print-attributes list contextual [[attribute]] names
--print-instructions list hardware instructions and their feature gates
--print-features list language and target feature-query names
```

Every `-O` spelling selects a preset, defined by an optimization model (see
[models.md](models.md#optimization-entries)), that sets `-f` options and, in a
target-specific preset, the `-m` options the target allows presets to set. A
preset only sets options: every effect of a preset can be reproduced or
overridden with explicit `-f` and `-m` options, and `cc --print-options` shows
each resolved value and its origin. Work required for correctness, such as ABI
conformance and `always_inline`, does not depend on options.

The standard presets are target-independent and never imply `fast-math`,
function/data sections, a required ISA, a different selected registered ABI or
external calling convention, a code model, or a runtime contract.
`cc --print-options` lists every option, and [invoke.md](invoke.md) describes
the commonly used ones.

Resolution uses registered defaults, then the selected optimization preset,
then the profile's option settings, then explicit command-line `-f`/`-m`
settings. A direct option therefore overrides a preset independently of its
position relative to `-O`; repeated direct settings use the last occurrence.
An impossible explicit value and every unknown `-f`/`-m` name are errors rather
than ignored requests.

Model loading and profile resolution precede target queries and preprocessing.
Source `-I` paths are never model paths. A command-line `-O` replaces the
profile's default optimization entry without erasing the profile's deliberate
option overrides. Explicit command-line target, ABI, mangling, and `-f`/`-m`
settings override their corresponding profile defaults independently of
argument order. Duplicate model names/aliases (for ABIs, within one
architecture and address width) and explicitly requested missing entries are
errors.

`-mabi=help` is accepted as an alias for `--print-abis`. ABI discovery occurs
after model, profile, `-target`, `-march`, and `-mtune` selection. For every
entry, the listing shows its canonical name, aliases, bank/rule counts, whether
it is compilation-selectable and/or function-selectable, and relevant target
constraints. The output identifies the target/profile default and currently
selected entry. The model syntax and lookup order are defined in
[models.md](models.md).

An argument `name=path` whose `name` is an identifier puts the input `path` in
the compilation group `name`; inputs without a name form the default group.
`@file` reads arguments from `file` as GCC does: whitespace separates them,
single and double quotes group characters, a backslash escapes the next
character, a response file may name further response files, and paths are
relative to the working directory. `name=@file` reads input paths from `file`
into the group `name`. One native object holds every group. The sections of each
group are its own, distinct from same-named sections of the other groups, and
the object lists the sections of each named group for the linker.
LLVM and GIMPLE text output writes a separate module for each group.
In these modes `-o name=file` selects the module for a group named `name`,
and plain `-o file` selects the default group or the only group.

For other output names, `-o name=file` declares the output `name` for `$::io::write`; `file` receives
the bytes written to `name`, in order, when the command succeeds, and is
written even when nothing writes to it. A plain `-o file` without `-S` or `-E`
selects object output, as `-c` does.

`cc` does not link. It writes preprocessed Cross, assembly, or object files
that the target's assemblers and linkers accept; the user links them with the
startup objects, libraries, linker scripts, and entry symbol they choose.
Without `-E`, `-S`, `-c`, or a plain `-o file`, `cc` translates its inputs
through semantic analysis, runs their evaluation items, and writes no other
output; its exit status reports whether an error occurred.
Linker options such as `-e`, `-L`, and `-l`, and options conventionally named
`-nostdlib`, `-nodefaultlibs`, `-nostartfiles`, `-ffreestanding`, and
`-fno-builtin`, have no Cross contract and are rejected with an explanatory
diagnostic rather than silently accepted as no-ops.

The names `cpp` and `cc` also commonly name host C tools. Builds should use an
explicit Cross toolchain path when both are installed.

### Program entry

`main` has no special semantics. The user gives the linker a `global`
function's exact link name as the entry symbol or links a startup object; Cross
supplies no adapter. The entry may be a `global label`, but the user must
establish its required stack and machine state. Under whole-program
compilation, export a custom entry using the whole-program export rules.

## Diagnostics and conformance

A compiler shall diagnose every violated *shall*, *must*, unavailable target
facility, and constraint stated by this specification. In particular, it shall
reject:

- malformed or unresolved names, declarations, attributes, locations, queries,
  labels, calls, or definitions;
- invalid scalar, enumeration, bit-field, vector, address-space, alignment,
  packing, atomic, or volatile use;
- invalid generic declarations/arguments/instances, failed constant
  evaluation, unhygienic or cyclic procedural expansion, and forbidden
  compile-time access to host or runtime state;
- reads of unassigned `out` cells, writes to `const` parameter cells, missing
  `out` assignment on normal return, `out` and `inout` arguments that are not
  modifiable lvalues (or `_` for `out`), and incompatible copy-out
  destinations;
- unknown, unavailable, mismatched, or data-model-incompatible ABIs; incomplete
  custom contracts; invalid variadic state; overlapping locations; and illegal
  stack-cleanup/output combinations;
- register-class violations, inconsistent raw-stack depth, unbalanced returns,
  illegal VLA entry, invalid computed goto, forbidden `naked` behavior, and
  a `raw_inline` call that cannot be completely legalized without a spill;
- unknown, unavailable, ambiguous, or ill-typed instructions/intrinsics and any
  failed mandatory optimization such as `always_inline` or `musttail`;
- an unavailable, duplicated, resized, constant-propagated, or otherwise
  unstable `$::patch` value/cell; invalid/static-inexpressible address sink;
  sink reuse across concrete generic instances; forbidden patch-bearing
  `raw_inline`/`always_inline`; or unavailable final-link preservation;
- incompatible linkage, section, layout, or object-format requirements; and
- any lowering that requires an undefined symbol absent from the source.

Forming a potentially misaligned pointer to a packed member requires at least a
warning. A warning never changes the output of a translation. An
implementation that warns about unused entities does not warn about an entity
declared `maybe_unused`, and one that warns about control that continues into
a `case` or `default` label does not warn about a fallthrough statement.
Unsupported foreign syntax is rejected. Recovery is permitted after a
diagnostic, but the compiler shall not silently change a declared interface.
For generated source, the primary diagnostic identifies the generated token
and is followed by the complete procedural-expansion chain, including each
invocation and definition. For translation-time execution, notes identify each
active evaluated call. These origin notes use original source paths.

### Implementation-defined target contract

Each target description shall document:

- scalar, 128-bit integer/binary128, pointer, label, and floating
  representations; alignments;
  endianness; nulls; address spaces; and mapped-address assumptions;
- record/bit-field packing, unaligned access, volatile access granularity,
  atomic widths/orderings, and vector types/operations;
- registers, views, overlaps, classes, stack layout/alignment, red zones, home
  areas, and all manual location strings;
- every ABI name/alias, selection scope, data model, availability predicate,
  compatibility relation, variadic state, and complete lowering contract;
- link-name/object-format capabilities, relocations, sections, visibility,
  binding, retention, TLS models, and linker/assembler limits;
- every instruction and intrinsic form, operands, effects, feature gates,
  patch-value materializers, patchable operand fields, and runtime-free
  lowering; and
- predefined macros/queries plus trap, privilege, unwind, exception, and exact
  machine-region behavior; and
- the debugging-information formats its `debug` entries may name.

Delegated behavior is implementation-defined by that target description, not
undefined merely because this common document delegates it.

## Grammar summary

This grammar is a compact, self-contained description of Cross source after
lexical preprocessing. Semantic restrictions in the preceding sections still
apply; for example, accepting an attribute's balanced arguments does not make
an unknown attribute valid.

```text
translation_unit
    = { external_item } ;

external_item
    = namespace_declaration
    | using_declaration
    | declaration
    | function_definition
    | global_label_declaration
    | static_assert_declaration
    | eval_item
    | syntax_declaration
    | syntax_activation
    | syntax_region
    | attribute_region
    | syntax_invocation
    | macro_invocation ;

attribute_region
    = attribute_specifier { attribute_specifier }
      "{" { external_item } "}" ;

namespace_declaration
    = "namespace" namespace_name "{" { external_item } "}" ;
using_declaration
    = "using" namespace_name ";" ;
namespace_name
    = identifier { "::" identifier } ;

declaration
    = { attribute_specifier }
      declaration_specifiers [ init_declarator_list ]
      { attribute_specifier } ";"
    | { attribute_specifier } structured_function_header_splice
      { attribute_specifier } ";" ;

function_definition
    = { attribute_specifier }
      declaration_specifiers declarator
      { attribute_specifier }
      compound_statement
    | { attribute_specifier } structured_function_header_splice
      { attribute_specifier } compound_statement ;

function_header
    = { attribute_specifier }
      declaration_specifiers declarator
      { attribute_specifier }
    | { attribute_specifier } structured_function_header_splice
      { attribute_specifier } ;

declaration_specifiers
    = declaration_specifier { declaration_specifier } ;
declaration_specifier
    = "typedef" | "static" | "global" | "register" | "stack" | "inline"
    | type_qualifier | type_specifier | attribute_specifier ;
type_qualifier
    = "const" | "volatile" | "restrict" ;
type_specifier
    = scalar_type | struct_or_union_specifier | enum_specifier
    | typedef_name | target_scalar_builtin_name | structured_type_splice
    | "typeof" "(" ( expression | type_name ) ")" ;
typedef_name
    = qualified_name ;
scalar_type
    = "void" | "bool"
    | "i8" | "i16" | "i32" | "i64" | "i128" | "iptr"
    | "u8" | "u16" | "u32" | "u64" | "u128" | "uptr"
    | "f32" | "f64" | "f80" | "f128" | "fptr" | "label" ;

struct_or_union_specifier
    = ("struct" | "union")
      [ qualified_name [ generic_parameter_list | generic_arguments ] ]
      { attribute_specifier } [ "{" { member_declaration } "}" ] ;
member_declaration
    = { attribute_specifier } declaration_specifiers
      [ member_declarator { "," member_declarator } ] ";" ;
member_declarator
    = [ declarator ] [ ":" constant_expression ]
      { attribute_specifier } ;

enum_specifier
    = "enum" [ qualified_name ] { attribute_specifier }
      [ "{" enumerator { "," enumerator } [ "," ] "}" ] ;
enumerator
    = identifier [ "=" constant_expression ] ;

init_declarator_list
    = init_declarator { "," init_declarator } ;
init_declarator
    = declarator [ object_location ] { attribute_specifier }
      [ "=" initializer ] ;

declarator
    = { pointer_part } direct_declarator ;
pointer_part
    = "*" { type_qualifier | attribute_specifier } ;
direct_declarator
    = (qualified_name [ generic_parameter_list ] | "(" declarator ")")
      { array_suffix | function_suffix } ;
array_suffix
    = "[" [ assignment_expression ] "]" ;
function_suffix
    = "(" parameter_list ")" [ result_location ]
      { attribute_specifier } ;
generic_parameter_list
    = "<" generic_parameter { "," generic_parameter } ">" ;
generic_parameter
    = identifier | type_name identifier ;

parameter_list
    = /* empty */ | "void"
    | parameter_declaration { "," parameter_declaration } [ "," "..." ] ;
parameter_declaration
    = { attribute_specifier } [ parameter_mode ]
      declaration_specifiers [ declarator | abstract_declarator ]
      [ location ] { attribute_specifier } ;
parameter_mode
    = "in" | "out" | "inout" ;
location
    = string_literal ;
object_location
    = string_literal ;
result_location
    = "->" string_literal ;

abstract_declarator
    = { pointer_part }
      [ "(" abstract_declarator ")" { array_suffix | function_suffix }
      | array_suffix { array_suffix | function_suffix }
      | function_suffix { array_suffix | function_suffix } ] ;
type_name
    = declaration_specifiers [ abstract_declarator ] ;

initializer
    = assignment_expression
    | "{" [ initializer_entry { "," initializer_entry } [ "," ] ] "}" ;
initializer_entry
    = { designator } [ "=" ] initializer ;
designator
    = "." identifier | "[" constant_expression [ "..." constant_expression ] "]" ;

attribute_specifier
    = "[[" attribute { "," attribute } "]]" ;
attribute
    = attribute_name [ "(" [ balanced_token_sequence ] ")" ] ;
attribute_name
    = identifier { "::" identifier } ;

global_label_declaration
    = { attribute_specifier } "global" "label"
      qualified_label_name { attribute_specifier } ";" ;
qualified_label_name
    = qualified_function_name "::" identifier ;
static_assert_declaration
    = "$::static_assert" "(" constant_expression ","
      string_literal ")" ";" ;
eval_item
    = "$::eval" "(" assignment_expression ")" ";" ;

statement
    = { attribute_specifier } unattributed_statement ;
unattributed_statement
    = labeled_statement | compound_statement | expression_statement
    | selection_statement | iteration_statement | jump_statement
    | declaration | static_assert_declaration | syntax_activation
    | syntax_invocation | macro_invocation ;
compound_statement
    = "{" { statement | using_declaration } "}" ;
expression_statement
    = [ expression ] ";" ;
labeled_statement
    = identifier ":" statement
    | "label" identifier ":" statement
    | "global" "label" identifier ":" statement
    | "case" constant_expression ":" statement
    | "default" ":" statement ;
selection_statement
    = "if" "(" expression ")" statement [ "else" statement ]
    | "switch" "(" expression ")" statement ;
iteration_statement
    = "while" "(" expression ")" statement
    | "do" statement "while" "(" expression ")" ";"
    | "for" "(" for_initializer ";" [ expression ] ";"
      [ expression_list ] ")" statement ;
for_initializer
    = /* empty */ | expression_list | declaration_without_final_semicolon ;
expression_list
    = expression { "," expression } ;
jump_statement
    = "break" ";" | "continue" ";"
    | "return" [ expression ] ";"
    | "goto" assignment_expression ";" ;

expression
    = assignment_expression ;
assignment_expression
    = conditional_expression
      [ assignment_operator assignment_expression ] ;
assignment_operator
    = "=" | "*=" | "/=" | "%=" | "+=" | "-="
    | "<<=" | ">>=" | "&=" | "^=" | "|=" ;
conditional_expression
    = logical_or_expression
      [ "?" expression ":" conditional_expression ] ;
logical_or_expression
    = logical_and_expression { "||" logical_and_expression } ;
logical_and_expression
    = inclusive_or_expression { "&&" inclusive_or_expression } ;
inclusive_or_expression
    = exclusive_or_expression { "|" exclusive_or_expression } ;
exclusive_or_expression
    = and_expression { "^" and_expression } ;
and_expression
    = equality_expression { "&" equality_expression } ;
equality_expression
    = relational_expression { ("==" | "!=") relational_expression } ;
relational_expression
    = shift_expression { ("<" | "<=" | ">" | ">=") shift_expression } ;
shift_expression
    = additive_expression { ("<<" | ">>") additive_expression } ;
additive_expression
    = multiplicative_expression { ("+" | "-") multiplicative_expression } ;
multiplicative_expression
    = cast_expression { ("*" | "/" | "%") cast_expression } ;
cast_expression
    = unary_expression | "(" type_name ")" cast_expression ;
unary_expression
    = postfix_expression
    | ("++" | "--") unary_expression
    | ("&" | "*" | "+" | "-" | "~" | "!") cast_expression
    | "sizeof" unary_expression
    | "sizeof" "(" type_name ")" ;
postfix_expression
    = primary_expression
      { "[" expression "]"
      | "(" argument_list ")"
      | "." identifier | "->" identifier
      | "++" | "--"
      | generic_arguments } ;
argument_list
    = /* empty */ | assignment_expression
      { "," assignment_expression } ;
primary_expression
    = qualified_name | builtin_name | literal
    | "$::alignof" "(" (type_name | expression) ")"
    | "$::offsetof" "(" type_name "," member_designator ")"
    | "$::atomic_is_lock_free" "(" (type_name | argument_list) ")"
    | "(" expression ")" | compound_literal | embed_expression
    | quote_expression | syntax_invocation | macro_invocation
    | structured_expression_splice ;
compound_literal
    = "(" type_name ")"
      "{" [ initializer_entry { "," initializer_entry } [ "," ] ] "}" ;

member_designator
    = identifier { "." identifier | "[" constant_expression "]" } ;
generic_arguments
    = [ "::" ] "<" generic_argument { "," generic_argument } ">" ;
generic_argument
    = type_name | constant_expression ;
constant_expression
    = conditional_expression /* required to evaluate during translation */ ;
embed_expression
    = "$::embed" "(" string_literal ")" ;
quote_expression
    = "$::quote" "{" balanced_tokens "}" ;

macro_invocation
    = qualified_name "!" balanced_token_tree ;
balanced_token_tree
    = "(" balanced_tokens ")" | "[" balanced_tokens "]"
    | "{" balanced_tokens "}" | "[[" balanced_tokens "]]" ;
balanced_tokens
    = { preprocessing_token | balanced_token_tree } ;

syntax_declaration
    = "syntax" identifier ":" syntax_kind "{" syntax_body "}" ;
syntax_kind
    = "item" | "statement" | "expression" | "rule" | "bundle" ;
syntax_body
    = "prefix" string_literal ";" "match" pattern ";"
      "expand" qualified_name ";"
    | "match" pattern ";"
    | "use" activation_entry ";" { "use" activation_entry ";" } ;
activation_entry
    = qualified_name [ "as" identifier ] ;
syntax_activation
    = "syntax" activation_entry { "," activation_entry } ";" ;
syntax_region
    = "syntax" "(" activation_entry { "," activation_entry } ")"
      "{" { external_item } "}" ;
syntax_invocation
    = /* active prefix and its definition's uniquely matched tokens */ ;
pattern
    = pattern_element { pattern_element } ;
pattern_element
    = string_literal | identifier ":" capture_spec
    | "rule" "(" qualified_name ")" ;
capture_spec
    = "ident" | "name" | "literal" | "paren" | "bracket" | "block"
    | "group" | "function" | "function_raw"
    | "expr" | "stmt" | "type" | "declaration"
    | "function_header" | "function_decl" | "function_def"
    | "tokens_until" "(" string_literal ")"
    | "rule" "(" qualified_name ")"
    | ("optional" | "repeat0" | "repeat1") "(" pattern ")"
    | ("separated0" | "separated1") "(" pattern "," string_literal ")"
    | "choice" "(" identifier ":" "(" pattern ")"
      { "|" identifier ":" "(" pattern ")" } ")" ;

qualified_name
    = identifier { "::" identifier } ;
qualified_function_name
    = qualified_name ;
builtin_name
    = "$::" identifier { "::" identifier } ;
target_scalar_builtin_name
    = builtin_name ;
literal
    = integer_literal | floating_literal | character_literal | string_literal ;
```

`declaration_without_final_semicolon` is `declaration` with its final `;`
supplied by the `for` syntax. `balanced_token_sequence` follows the same
balancing rule as `balanced_tokens` but excludes its outer delimiter.
In this grammar, `"[["` and `"]]"` denote the attribute brackets of “Source
text and lexical structure”; an attribute bracket pair is one
balanced-token-tree occurrence, not two nested bracket groups. A procedural
invocation's outer token
tree is still restricted to `(...)`, `[...]`, or `{...}`; the attribute
alternative describes groups inside balanced sequences such as quote contents
and attribute arguments. `structured_expression_splice` is a translation-only
public-tree alternative, not a source token spelling. Its `primary_expression`
node has exactly one child: the original category-compatible expression node.
The splice keeps that child's root and lexical identity; it does not project or
re-associate its contents with surrounding operators.
`structured_function_header_splice` likewise contributes the original
category-compatible `function_header` node, and `structured_type_splice`
contributes the original type node under a `type_specifier`. Neither denotes
a source token spelling. These alternatives preserve node identity during
composition rather than flattening the retained subtree into terminals.
The `function_header` parse category has a `function_header` public-tree root
and excludes the following body or semicolon. The `function_decl` category
uses a `declaration` root restricted to a direct function prototype, and
`function_def` uses `function_definition`. These categories require a direct
function declarator, not an object containing a function-pointer type.
At file or namespace scope, a prototype accepted by `function_decl` is also
accepted by `declaration`, including when its header must remain deferred for
pending generic bindings. Choosing the broader category does not bind earlier
type names before those bindings are known.
`preprocessing_token`, literal spelling, `identifier`, and `builtin_name` are
defined by the lexical section. A typedef name or target scalar built-in is
accepted as a type specifier only after semantic lookup confirms that category.

Declaration specifiers may be separated by whitespace/newlines and appear in
any unambiguous order. `global` is permitted only at file/namespace scope.
`static` at block scope selects static storage; at file/namespace scope it
selects source-unit linkage. `object_location` is valid only on a hard-bound
`register` object.

`generic_parameter_list` is valid only on a direct function declaration or
definition and on the tag of a record or union definition or forward
declaration. Its parameters are in scope for the preceding result type as
specified under Generic functions. A `generic_arguments` form without `::`
is selected only when lookup finds a generic entity, and always after a tag
keyword. `syntax_invocation`
is determined by the active lexical syntax bindings and their bounded
patterns; its output must satisfy the declared item, statement, or
expression category.

For `goto`, a bare identifier found in the current function's label namespace
is a direct target; every other assignment expression must have type `label`.
Macro invocations are expanded before their surrounding grammar production is
finally parsed, so their output—not the placeholder nonterminal—must be valid
at that position.

At file or namespace scope, `global label q::name;` is a global-label
declaration only when `q` resolves to a previously declared function;
otherwise the tokens follow ordinary qualified object-declaration rules. A
header should therefore declare the enclosing function before its global
labels.
