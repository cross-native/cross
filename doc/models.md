# Compiler models

A model file declares ABIs, link-name manglings, optimization presets, and
target profiles for `cc` and `cpp`. The language is defined in
[spec.md](spec.md) and the compiler options in [invoke.md](invoke.md); this
page defines the model-file syntax and semantics.

Model files are not Cross source; only `--model` loads them. Their names need
no particular suffix, and the shipped files use `.xm`. The format has no
version number and can change between compiler releases; keep custom model
files with the release that reads them. A file starts directly with an entry;
there is no header.

A model file contains entries of these kinds:

- `abi`: a calling convention;
- `mangling`: the rules that form link names;
- `optimization`: a named preset of option values;
- `profile`: a named set of target, ABI, mangling, preset, and option
  defaults;
- `debug`: the contents of debugging information;
- `unwind`: the format of unwind tables;
- `instruction`: a form of a machine instruction;
- `cpu`: a processor's instruction set, instruction costs, caches, and local memory;
- `data_base`: data reached through a base register;
- `init_table`: a table of functions that a program's runtime calls; and
- `address_space`: a pointer representation with a stored width, a base,
  and a byte order.

Models cannot add keywords, expressions, functions, libraries, runtime
helpers, source macros, intrinsics, attributes, compiler options, or
optimization passes. `instruction` entries add instructions that the
assembler accepts and machine instruction built-ins expose, but the compiler
emits only the instructions it selects itself, and models cannot weaken
diagnostics or reorder the compiler's work. Unknown entry kinds,
properties, options, and entry names are errors.

## Loading and selection

The shipped models are built into `cc`, `cpp`, and `as`, so no data files need to be
installed. Their readable sources, in load order under `model/`, are
`common.xm`, `aarch64.xm`, `aarch64_instructions.xm`, `x86_64.xm`,
`x86_64_encodings.xm`, `x86_64_instructions.xm`, `mips.xm`, and
`mips_instructions.xm`. The following options load more files.

```text
--model=FILE          load one model file
--model-path=DIR      add a directory in which to find --model files
```

The shipped models load first, then each `--model` file in command-line
order. A `--model` argument that names an existing file is used as is;
otherwise a relative name is looked up in the `--model-path` directories in
command-line order, wherever those options appear. A `--model-path`
directory is searched only for `--model` names; nothing else in it is
loaded. Loading the same file twice has no further effect. Include paths
(`-I`) play no part in model lookup.

Profiles are read first to resolve the target. Architecture-independent
entries and the selected architecture's ABI, CPU, and instruction entries
then load; other architectures' declarations are indexed by name. This
applies to shipped and user files alike, including files that mix
architectures. An entry may name entries of any loaded file.

Queries that list models or entries across architectures (`--print-targets`,
`--print-models`, `--print-profiles`, `--print-manglings`,
`--print-optimizations`, `--print-data-bases`, `--print-init-tables`, and
`--print-cpus` without an explicit target) load and validate every
architecture. Other invocations defer errors in unselected architectures'
entries and CPU feature modifiers until that architecture is loaded.
Loaded entries are checked except for the properties that a base may omit
([Inheritance](#inheritance)); an error stops the compilation and is
reported at the file and line of the entry or property, the same under
`cc` and `cpp`.

Every named entry kind accepts `replaces = true;`. The replacement must
match a previously loaded entry by kind and canonical name, and by
architecture for an ABI, CPU, or instruction. An omitted architecture on
a replacement takes the previous entry's architecture when the match is
unique. An ABI name shared by widths needs an explicit `address_bits` to
select the previous declaration with that effective width. An alias cannot
be the name of a replacement.
An unmatched or ambiguous replacement is an error. Without `replaces`,
the usual duplicate-name and alias checks apply.

Declarations within each file are read in source order. A replacement
occupies the original slot. Each subsequent replacement sees its immediate
predecessor. Source attributes, profile settings, options, aliases and
ordinary inheritance references use the final definition. In a replacement's
`inherits`, its own canonical name designates the previous definition.
All kinds support this use of `inherits`. Ordinary base names and lists
follow the rules in [Inheritance](#inheritance).

A replacement with no base supplies a new body. Omitted ABI aliases and
`private_carrier_bits` retain their previous values even in a new body.
An explicit `aliases` list replaces all aliases, including `[]` to clear
them. A replacement may set `private_carrier_bits` or relinquish the role
with `remove private_carrier_bits;`. The usual identity uniqueness checks
apply. Self inheritance also retains the previous ABI's selectability
flags and ELF tag. The following declarations raise the stack alignment
of `o32` and select a tuning CPU for the `n64` profile that uses it.

```text
abi "o32" { replaces = true; inherits = "o32"; stack_alignment = 16; }
profile "n64" { replaces = true; inherits = "n64"; m.tune = "r4300"; }
```

Mangling, optimization, profile, debug, data-base, init-table, and
address-space names are unique within their kind across all architectures.
CPU and instruction names are unique within their kind and architecture.
ABI names and aliases are unique per
`architecture` and address width, so ABIs with different address widths may
share a name. A shared name resolves to the entry with the address width of
the target triple's objects: 32 bits for `mips`, `mipsel`, and
`mipsallegrexel` triples, the MIPS Linux `gnuabin32` triples and
`mips64r5900el-ps2-elf`. Other `mips64` and `mips64el` triples, x86-64 and
AArch64 have 64-bit addresses. An entry without `address_bits` ([Entry
properties](#entry-properties)) has every address width of its
architecture's triples. One of its aliases may also name an entry of the
same file that states `address_bits`; at that width, the alias denotes the
entry that states it. On MIPS, `x` therefore denotes `x32` for 32-bit
triples and `x64` for 64-bit triples.

`-mprofile=NAME`, `-O=NAME`, `-mabi=NAME`, and `-mmangling=NAME` select
entries; `-mabi` also accepts an alias. Naming an entry that is not loaded
is an error; nothing falls back to another entry. Without `-mprofile`, or
with `-mprofile=default`, the profile whose `default_for` pattern matches the
target triple most specifically applies: a pattern with more non-`*`
characters is more specific, and two profiles with equally specific matches
are an error that names them, even when `-mprofile` names a profile, because
the default profile also fixes the triple's default ABI. A profile supplies its `optimization` only when no `-O` option
is given. Explicit `-f` and `-m` options override profile and preset values
wherever they appear relative to `-O`.

`cpp` reads the same models, so the queries `$::has_abi`, `$::has_mangling`,
and `$::has_profile` ([Queries and inspection](#queries-and-inspection)) see
the entries that `cc` uses. Objects that call each other or share mangled
names must be compiled with compatible ABI, target-option, and mangling
entries.

## Syntax

Model files are UTF-8. An entry is a kind, a quoted name, and a body in
braces:

```text
kind "name" {
    property = value;
    block "name" {
        property = value;
    }
}
```

The kinds are `abi`, `mangling`, `optimization`, `profile`, `debug`, `unwind`,
`instruction`, `cpu`, `data_base`, `init_table`, and `address_space`. Only `abi` entries (`bank`, `rule`, `variadic_state`, and
`variadic_shadow`), `cpu` entries (`instruction`, `cache`, and `memory`), and `unwind` entries (`field`) contain blocks, and a
block has no `;` after its closing brace. Every
property and every mangling rule ends in `;`. `#` and `//` start comments
that end at the end of the line.

Property names are identifiers: ASCII letters, digits, `_`, `-`, and `.`,
starting with a letter or `_`. A value is:

- a string in double quotes, with the escapes `\"`, `\\`, `\n`, `\r`, and
  `\t`; a string cannot span lines;
- an identifier other than `true` and `false`, which stands for the string
  with the same spelling;
- a decimal integer, which may start with `-` only where a property says
  so;
- `true` or `false`; or
- a list of strings or identifiers, such as `["a0", "a1"]`; `[]` is empty.

Names and string comparisons are case-sensitive. A property may appear only
once in an entry or block.

### Option properties

Properties of `optimization` and `profile` entries whose names begin with
`f.`, `m.`, or `w.` set the `-f`, `-m`, and `-W` options that
`cc --print-options=all` lists ([invoke.md](invoke.md),
[targets.md](targets.md)): `f.tree-ccp = true` means `-ftree-ccp`,
`m.red-zone = false` means `-mno-red-zone`, and `w.all = true` means
`-Wall`. Models use canonical option names. `f.inline` gates discretionary inlining;
`f.inline-functions` and `f.inline-functions-called-once` independently
select the small-callee and single-call rules. For a single call,
`f.inline-once-insns` sets the estimated result size above which
`f.inline-once-growth` limits the percentage growth of the largest original
body at the call. Presets cannot set warnings.

A value must suit its option: `true` or `false` for an on/off option, an
integer in the option's range, or one of the option's text values. An
integer option also accepts `true`, which selects the option's default, and
`false`, which selects `0`; `f.align-loops = true` aligns loops to the
default 16 bytes.

Profiles may set `f.unwind-model = "platform"` and `f.unwind-tables = true`
for platforms whose unwinder must walk Cross frames; the defaults are
`"none"` and `false`. Presets cannot set these two options but may set
`f.elide-noreturn-saves`. A profile's `unwind` property selects the format
of the tables ([Unwind entries](#unwind-entries)).

### Inheritance

An `abi`, `profile`, `unwind`, `optimization`, or `cpu` entry can name one base with
`inherits = "name";` or several with `inherits = ["first", "second"];`.
Each base must be distinct, including when named by an alias, and must be
an entry of the same kind in a loaded file. It may be declared later.
An inheritance cycle is an error.
CPUs and ABIs share their bases' architecture. An ABI base may be named
by an alias. State `architecture` if the base names leave several
architectures possible, and `address_bits` if the spelling denotes several
entries of that architecture. An entry fixed at that width takes precedence
over an alias whose width follows the triple. A profile may change its
target triple within its bases' architecture. A profile with no target
in its ancestry can supply settings to any architecture.

An entry starts from its bases in list order and applies its own settings.

- A property or block that the entry sets replaces what its bases give.
- Any other property, and any block of a given name such as
  `instruction "mult"`, comes from the nearest bases that set it. Direct
  bases have depth 1, their bases depth 2, and so on; a base reached along
  several paths counts once, at its smallest depth. Nearest bases that set
  different values are an error that the entry resolves by setting the
  property or block itself; deeper bases do not take part.
- A set-valued list takes the union of the bases' effective lists, keeping
  the first occurrence of each element. An explicit list replaces the
  union, including when it is empty. These lists are CPU `features`, ABI
  `features`, `call_clobbers`, `pic_call_clobbers`, `call_preserved_views`,
  and `reserved_registers`, and profile `default_for`, `reserved_registers`,
  `known_registers`, `tls_models`, and `fp_traps`. Order is significant for properties such as ABI
  `stack_order` and `variadic_save_banks` and profile `data_bases`. Each
  such list comes intact from its nearest definition.
- In an ABI, profile, or unwind entry, `remove property;` clears an inherited property
  to its default. In an ABI or unwind entry, `remove kind "name";` drops an inherited
  block, as in `remove rule "floating-soft";`. The named setting must
  exist in a base. Removal counts as a local definition for descendants
  and resolves competing definitions at the same depth. Every resolved
  entry undergoes the usual checks, including references to its blocks.

A base used only for composition need not be complete: a property that an
entry needs only when it is selected, such as the `targets` of a preset with
`m.*` properties, may come from the selected entry or any of its bases, and
is checked only for the entry that `-O`, `-march`, `-mtune`, a profile, or a
preset selects. Every other check applies to every entry.

In this example, `board` combines the shipped ISA level `isa-mips3`, whose
features are `mips3`, `llsc`, `branch-likely`, and `load-interlocks`, with
an FPU. Its features are the union of its bases' features, and it has the
`div.d` costs of `fpu-board`; if `isa-mips3` also described `div.d`, with
other costs, `board` would have to describe it too:

```text
cpu "fpu-board" {
    architecture = "mips";
    features = ["hard-float", "fp32"];
    instruction "div.d" { latency = 58; issue = 58; }
}

cpu "board" {
    architecture = "mips";
    inherits = ["isa-mips3", "fpu-board"];
    instruction "mult" { latency = 5; issue = 5; }
}
```

## ABI entries

An ABI entry describes a calling convention: its register banks, the ordered
rules that place each argument and result in registers or on the stack, the
stack layout, the storage that a call may change, and how variadic functions
work. ABI names have no built-in meaning; shipped and user entries are
interpreted the same way. A hardware entry may specify an exception return.
An entry cannot contain arbitrary code or runtime calls.

Banks, rules, variadic states and variadic shadows are replaced as whole
blocks by kind and name. Two nearest definitions of a bank, state, or
shadow agree when they set the same properties to the same values, in
any property order. Feature-guarded variants of the same variadic
state are inherited, replaced or removed together. A replaced block
keeps its position. New banks, states and shadows follow inherited ones.

ABI rules are tried in order. The first match wins. Join the bases' rule
lists in `inherits` order, taking each name's first position. Two distinct
nearest bases defining the same rule name are ambiguous even if their
rule bodies agree. The child can replace or remove that rule. A new rule
precedes the inherited list unless it sets `before = "name";` or
`after = "name";` to place it next to a surviving inherited rule. Only a
new rule can set one of these properties. New rules at the same position
keep their declaration order.

The following simplified entry passes integers, pointers, `f32`, and `f64`
in the registers that the System V AMD64 ABI uses for them, passes every
other argument on the stack, and rejects other result types. It is not the
System V ABI, which the shipped `sysv_abi` entry in `model/x86_64.xm`
describes.

```text
abi "example-regs" {
    architecture = "x86-64";
    address_bits = 64;
    aliases = ["example"];

    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    call_clobbers = [
        "rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11",
        "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7",
        "memory", "flags"
    ];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["rdi", "rsi", "rdx", "rcx", "r8", "r9"];
        results = ["rax", "rdx"];
    }

    bank "floating" {
        class = "simd";
        register_bits = 128;
        arguments = [
            "xmm0", "xmm1", "xmm2", "xmm3",
            "xmm4", "xmm5", "xmm6", "xmm7"
        ];
        results = ["xmm0", "xmm1"];
    }

    rule "zero" {
        match = ["zero"];
        action = "ignore";
    }

    rule "integer" {
        match = ["integer", "pointer"];
        action = "split";
        bank = "integer";
        min_bits = 1;
        max_bits = 128;
        unit_bits = 64;
        carrier_bits = 32;
    }

    rule "floating" {
        match = ["floating"];
        action = "direct";
        bank = "floating";
        min_bits = 32;
        max_bits = 64;
    }

    rule "argument-memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}
```

### Entry properties

| Property | Type | Default | Required |
| --- | --- | --- | --- |
| `inherits` | text or list | none | no |
| `architecture` | text | inherited | yes, after inheritance |
| `address_bits` | integer | the triple's | no |
| `stack_alignment` | integer | | yes |
| `stack_slot_bytes` | integer | | yes |
| `promote_stack` | boolean | `true` | no |
| `aliases` | list | `[]` | no |
| `no_caller` | boolean | `false` | no |
| `interrupt` | list | none | no |
| `interrupt_return` | list | ordinary return | no |
| `interrupt_parameters` | list | `[]` | no |
| `entry_stack_residue` | integer | unknown | no |
| `requires_features`, `forbids_features` | list | `[]` | no |
| `save_exception_state` | boolean | `false` | no |
| `compilation_selectable` | boolean | `true` | no |
| `function_selectable` | boolean | `true` | no |
| `stack_layout` | text | `"packed"` | no |
| `stack_order` | list | `["arguments"]` | no |
| `writable_stack_arguments` | boolean | `false` | no |
| `argument_stack_base` | integer | `0` | no |
| `link_word` | integer | none | no |
| `back_chain` | integer | none | no |
| `return_address_bytes` | integer | `0` | no |
| `argument_register_failure` | text | `"stack"` | no |
| `result_register_failure` | text | `"error"` | no |
| `call_clobbers` | list | `[]` | no |
| `pic_call_clobbers` | list | `[]` | no |
| `call_preserved_views` | list | `[]` | no |
| `reserved_registers` | list | `[]` | no |
| `elf_abi_tag` | text | none | no |
| `bare_elf_traditional_format` | boolean | `false` | no |
| `features` | list | `[]` | no |
| `private_carrier_bits` | integer | none | no |
| `natural_alignment_limit` | integer | the target's | no |
| `vector_alignment_limit` | integer | the target's | no |
| `llvm_calling_convention` | text | `""` | no |
| `gcc_calling_attribute` | text | `""` | no |
| `type.NAME` | text | none | no |

Except for hardware entries without inputs, each resolved entry needs
at least one `bank` and one `rule` block. It may
have `variadic_state` and `variadic_shadow` blocks and the properties
described in [Variadic functions](#variadic-functions).

- `architecture` is an architecture name that `cc --print-targets` prints:
  `x86-64`, `mips`, `aarch64`, `arm`, or `powerpc`. Any other name is an error.
- `address_bits` is the nonzero width of addresses: of pointers, of the
  addresses passed for `out` and `inout` parameters, and of the addresses
  that `indirect` rules pass. Without it, the entry takes the address width
  of each target triple of its architecture
  ([Loading and selection](#loading-and-selection)), and loading checks the
  entry at each of those widths.
- `aliases` lists further names for this entry. It and `private_carrier_bits`
  are local to the declaration because each alias and private convention
  identifies one ABI for a data model.
- `elf_abi_tag` is local because a distinct calling convention must claim
  object compatibility explicitly. The two selectability flags are local
  because they govern use of the entry's own public name. An omitted tag
  uses the triple's normal object tag and each omitted flag defaults to
  `true`.
- `compilation_selectable` allows `-mabi` and a profile's `abi` to make the
  entry the ABI of a compilation. `function_selectable` allows
  `[[abi("name")]]` to name it on a function or function-pointer type. The
  ABI that a compilation selects serves its functions and function pointers
  either way.
- `stack_alignment` is the alignment of the outgoing argument area, and
  `stack_slot_bytes` is the size of one stack slot; both are powers of two.
  Every value on the stack starts on a slot boundary and fills at least one
  slot.
- `promote_stack = false` limits the widening requested by a rule's
  `promotion` to registers. A narrow value on the stack keeps its own
  width. For example, use this with `stack_slot_bytes = 1` to pack
  successive byte arguments while passing register arguments as words.
- `stack_layout` is `"packed"` or `"slots"`. With `"packed"`, stack values
  follow one another. With `"slots"`, argument position `n` owns the slot at
  `n * stack_slot_bytes`, but not below `argument_stack_base`, and a value
  that finds no register goes to the slot of its position; all banks used
  for arguments must then share one cursor (see
  [Register banks](#register-banks)).
- `stack_order` orders the stack regions `"arguments"` (stack-passed
  arguments), `"results"` (stack-passed results), and `"argument_spills"` (a
  reserved slot for each register argument). It must include `"arguments"`
  when a rule can place an argument on the stack, and `"results"` when a
  rule can place a result there. Go's internal register ABI, for example,
  uses `["arguments", "results", "argument_spills"]`.
- With `writable_stack_arguments`, the callee may use the incoming stack
  bytes of a direct by-value argument as private writable storage for the
  duration of the call. The caller must preserve any value it needs later
  elsewhere. For an indirect argument the rule's `copy` property governs
  the pointed-to storage.
- `argument_stack_base` is the number of bytes reserved at the start of the
  outgoing argument area: 32 in the shipped `ms_abi`, and 16 in `o32`.
- `link_word` and `back_chain` are offsets within these bytes: of the word
  where a function keeps its return address, in its caller's area, and of
  the word at its own stack pointer that holds its caller's stack pointer.
  The PowerPC System V ABI has them at 4 and 0. Without them a function
  keeps its return address in its own frame, and frames are not chained.
- `return_address_bytes` is the size of the return address that a call
  pushes: 8 on x86-64 and 0 on MIPS.
- `argument_register_failure` and `result_register_failure` are `"stack"`,
  `"partial"`, `"exhaust"`, or `"error"`; see [Rules](#rules).
- `llvm_calling_convention` and `gcc_calling_attribute` name the convention
  that `-emit-llvm` and `-emit-gimple` output uses. They do not affect native
  code and may be empty.
- `type.NAME` names a scalar arithmetic type of the ABI, such as `i64` or
  `f80`, for translation-time code: `$::meta::abi_type` gives the type that
  the ABI of a checked call names `NAME`
  ([spec.md](spec.md#call-checkers)). `NAME` is any property-name text after
  `type.`. The shipped C ABIs name the C types `char`, `short`, `int`, `long`,
  `long_long`, `size_t`, `ptrdiff_t`, `intmax_t`, `wchar_t`, `wint_t`,
  `float`, `double`, and `long_double` ([targets.md](targets.md)), which the
  format checkers read; the Cross ABIs name none.

`call_clobbers` lists the storage that a call under the ABI may change; the
callee preserves everything else. An item is a register name, which stands
for the whole register it belongs to (`xmm0` covers `ymm0` and `zmm0`, and
`eax` covers `rax`), or `memory` or `flags`, which stand for memory and the
condition flags. When a function's own ABI preserves storage that a callee's
ABI may change, the compiler saves and restores that storage in the calling
function. Of a general register that the list omits, other than the stack
and frame pointers, a call preserves only as many low bits as the
`register_bits` of the entry's narrowest `"integer"` bank: on a MIPS CPU with
64-bit registers, a call under `o32` or `x32` may change the upper 32 bits
of `s0`-`s7`. `pic_call_clobbers` lists, in the same form, the storage that
a call may also change in position-independent code, such as MIPS
`-mabicalls` code, where a callee computes its own GOT pointer: `o32` lists
`gp`. `call_preserved_views` lists preserved register views, each register
once: a call preserves only the bits of the named view and may change the
rest of the register. A view is an exception to `call_clobbers` when both
lists name the same storage. A function's explicit `clobber` overrides that
exception. AAPCS64 preserves only the low 64 bits of `v8`–`v15`, so the
shipped AArch64 ABIs list `d8`–`d15`. Win64 lists `xmm6`–`xmm15`, preserving
their low 128 bits while the upper YMM/ZMM bits remain volatile.

`elf_abi_tag` sets the ELF ABI tag of objects compiled with the entry as
their ABI (`-mabi` or the profile's `abi`); without it, objects get the tag
implied by the triple and `address_bits`. Each architecture defines the tags
it accepts, and any other tag is an error when the file loads. x86-64 and
AArch64 define none. MIPS defines `"eabi32"`, which requires
`address_bits = 32` and writes `EF_MIPS_ABI_EABI32` and GNU's
`.mdebug.eabi32` and `.gcc_compiled_long32` marker sections. The MIPS tag
`"n32"` also requires 32-bit addresses. It selects `EF_MIPS_ABI2`, RELA,
the `.mdebug.abiN32` marker and the same assembler register names and
call frame register widths as ELF64.

With `bare_elf_traditional_format = true`, the standalone assembler defaults
to `--traditional-format` on triples ending in `-elf`. On MIPS ELF32 this
selects the native GNU section order, string tables, and IRIX symbol split.
The shipped `o32` ABI sets it to `true`. Like `elf_abi_tag`, the property
is local to the declaration. A derived ABI or full replacement that omits
it uses `false`.

`features` selects target extensions for compilations that use this ABI.
Each extension uses its name from `cc --print-features` and replaces
conflicting features from the `-march` CPU entry. A feature whose
prerequisites the CPU lacks, or that conflicts with a CPU fact that options
cannot select, is not selected, and `-m` options override the list. Each
name may appear once, the listed features and their prerequisites may not
conflict, and a CPU fact that options cannot select, such as `allegrex`, is
an error. The shipped MIPS `o32`, `x32`, and `eabi32` list `fp32` and `n32` and `n64`
list `fp64`, as GCC derives the FPR width from the ABI's general registers;
`x64` keeps the CPU's, and so does every ABI on a Release 6 CPU, whose
`mips32r6` or `mips64r6` conflicts with `fp32`.

`private_carrier_bits` marks the entry as the convention that
`-fprivate-abi` uses on MIPS for calls to functions defined without `global`
in the same compilation
([language.md](language.md#abis-and-interoperability)). It applies on CPUs
whose general registers have that many bits: the shipped `x32` sets 32 for
MIPS I and II, and `x64` sets 64 for MIPS III and later. At most one entry
per `architecture`, address width, and register width may set it. A
function whose signature the entry cannot place keeps its normal ABI.
x86-64 and AArch64 ignore the property.

With `-fipa-ra` on MIPS III and later, outside abicalls code and without
unwind tables, the entry is only the base of such a function's interface
when direct calls alone reach the function and it is outside call cycles:
the function receives each integer or pointer parameter that the entry
passes in one GPR in a register chosen for its body (one of `s0`-`s7` when
it reads the parameter after a call to a function with a registered ABI, the
register a direct call or its result needs, the register in which most of
its callers' arguments arrive as results or returned cells of other calls
when no other parameter's argument arrives there, or the first free one of
`a0`-`a3`, `t4`-`t9`, `v0`, and `v1`), or in none when its body does not
read it, passes and returns single-register 32-bit integers and pointers
sign-extended, returns the 32-bit cell of an `out` or
`inout` parameter in a register rather than its channel when its body and
every caller only copy the cell in and out around the call (an `inout` cell
leaves in the volatile register it arrives in, the others in `v0` and `v1`
beside the result, then `a0`-`a3` and other temporaries, and such an `out`
parameter takes no register), and preserves `sp` and `fp`. The compiler
weighs saves of integer and floating registers in the function against
saves and spills in the callers. For speed it uses sample counts when
available and static frequency estimates otherwise. A planned function can pass on a
callee's narrower preserved width for those s-registers and, with 32-bit
addresses, for `fp`. It can instead preserve a whole s-register when its
callers need the high bits. Callers keep across a call only what the
compiled body leaves unchanged.

A hard-bound local constrains register placement for the function's own
interface and for calls it makes. It does not reserve that register for
unrelated interfaces in the compilation group. A binding in a naked body
therefore imposes no preservation requirement on unrelated private calls.
Model and command-line register reservations still apply throughout.

`natural_alignment_limit`, a power of two, is the largest alignment in bytes
that a scalar type has by its size in compilations with the entry as their
ABI; records, arrays, and alignment requests follow from it. Without it the
target's applies: 8 on MIPS and 16 on x86-64 and AArch64. The shipped
`n32`, `n64` and `x64` set 16, so `i128` and `u128` have the 16-byte alignment of
GCC's `__int128`. `vector_alignment_limit` is the same for fixed vectors.
Without it the target's applies: 16 on AArch64, 8 on ARM, and none elsewhere,
where a vector is aligned to its size.

On MIPS, every entry with 64-bit addresses, shipped or user-defined, produces
ELF64 objects as described in [targets.md](targets.md#mips).

### Register banks

A `bank` block names registers of one class:

| Property | Type | Default | Required |
| --- | --- | --- | --- |
| `class` | text | | yes |
| `register_bits` | integer | | yes |
| `backfill_units` | integer | `0` | no |
| `cursor` | text | the bank's name | no |
| `arguments` | list | `[]` | no |
| `results` | list | `[]` | no |

`class` is the register class that `cc --print-registers` shows:
`"integer"`, `"simd"`, `"x87"`, or `"mask"` on x86-64, `"integer"`,
`"floating"`, or `"special"` on MIPS, `"integer"`, `"simd"`, or
`"special"` on AArch64, and `"integer"`, `"floating"`, `"condition"`, or
`"special"` on PowerPC. Every register in `arguments` and
`results` must have that class and at least `register_bits` bits, the width
that the bank uses.

`arguments` and `results` list the registers for arguments and results in
order. An empty or omitted list leaves the bank unused in that direction,
and no rule may use the bank there: the shipped x86-64 entries give their
`x87` bank `arguments = []`, because `f80` arguments travel on the stack.

On x86-64 a bank with `results = ["st0", "st1"]` can return a flattened
pair of `f80` values. The first member is at the top of the x87 stack.
Uniform floating members may include the tail padding of their scalar
storage slots. A SIMD bank can also transport an eight-bit integer in
the low byte of a register. Only that byte belongs to the value.

For an AVX-512 target a call whose ABI may change opmask registers
preserved by the caller saves and restores those registers. The width
is 16 bits with AVX-512F and 64 bits with AVX-512BW.

For overlapping register banks, give each bank the same cursor and
set `backfill_units` to the number of units occupied by one register.
For example, the ARM `aapcs_vfp` banks count a single register as one
unit and a double as two. Each bank lists a register once. The
classifier chooses the first unused, aligned run that holds the entire
value, including holes below the cursor. The unit count must divide
`register_bits` and be at most 64. Banks on that cursor must agree on
unit width and total argument capacity. A value using this convention
must take all its pieces from the same bank. Use
`register_failure = "exhaust"` to close all views of the bank if a value
does not fit.

With the default `backfill_units = 0`, a cursor counts argument
positions. `cursor` names the bank's cursor and
defaults to the bank's name. An argument at position `n` of a cursor uses
the register at index `n` of its bank's `arguments`, so a register may
appear more than once: the shipped `o32` entry lists `["f12", "f14", "f14"]`
because an `f32` takes one position and an `f64` two, so the second floating
argument uses `f14` after either. Banks that share a cursor share its
positions: the Microsoft x64 ABI gives its integer and floating banks one
cursor, so the third argument uses `r8` or `xmm2` according to its type,
while the System V ABI gives each bank its own cursor.

### Value kinds

Rules match a value by its kind:

- `"integer"`: integer types, `bool`, and enumerations;
- `"floating"`: `f32`, `f64`, `f80`, `f128`, and `fptr`;
- `"pointer"`: pointers, including function pointers, and `label` values;
- `"aggregate"`: structures and unions;
- `"structure"` and `"union"`: structures only and unions only;
- `"array"`: arrays;
- `"vector"`: vector types;
- `"zero"`: values without bits, such as `void`;
- `"pair"`: no value on x86-64 or MIPS, so it matches nothing there; and
- `"any"`: every value.

A value's width is its size in bits; a pointer's width is the entry's
address width. An `out` or `inout` parameter passes the address of its value,
so rules see it as a `"pointer"` of that width.

### Rules

A `rule` block places values:

| Property | Type | Default | Required |
| --- | --- | --- | --- |
| `match` | list | | yes |
| `action` | text | | yes |
| `bank` | text | none | see below |
| `applies_to` | list | all | no |
| `variadic_functions` | boolean | `true` | no |
| `min_bits` | integer | `0` | no |
| `max_bits` | integer | `0` (no limit) | no |
| `max_elements` | integer | no limit | no |
| `element_kinds` | list | all | no |
| `min_alignment` | integer | `0` | no |
| `argument_limit` | integer | `0` (no limit) | no |
| `requires_unused_banks` | list | `[]` | no |
| `requires_features` | list | `[]` | no |
| `forbids_features` | list | `[]` | no |
| `unit_bits` | integer | see below | no |
| `short_unit_first` | boolean | `false` | no |
| `carrier_bits` | integer | `0` | no |
| `extension` | text | `"none"` | no |
| `promotion` | text | `"none"` | no |
| `copy` | text | `"caller"` | no |
| `register_failure` | text | the entry's | no |
| `cursor_alignment` | integer or `"value"` | `1` | no |
| `cursor_advance` | integer | `0` | no |
| `stack_alignment` | integer or `"value"` | `0` | no |
| `stack_size` | integer | `0` | no |
| `stack_low_bytes` | boolean | `false` | no |
| `max_stack_alignment` | integer | `0` (no limit) | no |
| `merge_banks` | list | `[]` | no |
| `member_banks` | list | `[]` | no |
| `members` | text | `"any"` | no |
| `merge_full_chunk_banks` | list of texts | empty | no |
| `padding_bank` | text | none | no |
| `require_natural_alignment` | boolean | `false` | no |
| `require_result_bank_capacity` | boolean | `false` | no |
| `require_argument_bank_capacity` | boolean | `false` | no |
| `required_member_bank` | text | none | no |
| `uniform_members` | boolean | `false` | no |
| `partial_before_stack` | boolean | `false` | no |
| `max_members` | integer | no limit | no |

Rules are tried in order. The first rule whose filters all match and whose
action can carry the value places it. An action that cannot carry a value,
such as a `"direct"` rule whose registers are narrower than the value or a
`"flatten"` rule that meets a field it cannot place, leaves the value to the
next rule. If registers run out during placement, `register_failure`
decides what happens.

The filters are:

- `match`: a nonempty list of [value kinds](#value-kinds);
- `applies_to`: a nonempty subset of `"arguments"`, `"fixed_arguments"`,
  `"variadic_arguments"`, and `"results"`. `"arguments"` stands for both
  kinds of argument; the named arguments of a function are fixed, and the
  unnamed arguments of a variadic call are variadic;
- `variadic_functions`: when `false`, only the arguments of functions
  without `...`; it does not filter results;
- `min_bits` and `max_bits`: inclusive limits on the value's width, where a
  `max_bits` of `0` sets no limit;
- `max_elements`: the largest element count of an `"array"` value, lane count
  of a `"vector"`, and member count of a structure or union; it does not
  filter other kinds;
- `element_kinds`: the [value kinds](#value-kinds) that the elements of an
  `"array"` value or the lanes of a `"vector"` may have; it does not filter
  other kinds. The shipped `o32` entry returns a vector of at most 16 bytes in
  registers when its lanes are integers and in memory otherwise, as GCC does;
- `min_alignment`: the smallest alignment of the value, in bytes. The shipped
  `eabi32` entry passes a record of eight bytes by value only if it is
  aligned to eight;
- `members`: `"only"` limits the rule to the fields and elements that a
  `"flatten"` rule places, `"none"` to whole values, and the default
  `"any"` matches both;
- `argument_limit`: when nonzero, only arguments whose zero-based position
  in the parameter list is below it;
- `requires_unused_banks`: banks that no earlier argument and no hidden
  result pointer may have used. The shipped `o32` entry combines it with
  `argument_limit = 2` and `variadic_functions = false`, so floating-point
  registers carry only the first two arguments of a function without
  `...`, and only when no integer argument precedes them; and
- `requires_features` and `forbids_features`: target features that must be
  enabled or disabled. Feature names are the target extensions that
  `cc --print-features` lists, without the `$::feature::` prefix, such as
  `avx`, `avx512f`, `mips3`, and `hard-float`; other names are errors. To
  accept any of several
  feature combinations, repeat the rule once per combination. The features
  are those of the compilation (`-march` and `-m` options), so objects that
  call each other through such a rule must be compiled with the same
  features.

The actions are:

- `"direct"`: the whole value in one register of `bank`;
- `"split"`: the value cut into `unit_bits` pieces, each in its own register
  of `bank` and at its original bit offset;
- `"coerce"`: the value's bits, whatever its kind, in `unit_bits` pieces of
  `bank`, as when a small structure travels in integer registers;
- `"flatten"`: each field, element, or lane placed by the rules on its own,
  then merged as described below;
- `"indirect"`: the value in memory and its address in a register of
  `bank`. With `unit_bits`, which must be a multiple of 8, each `unit_bits`
  piece gets its own address. For a result, the caller passes the address
  as a hidden argument before all other arguments;
- `"stack"`: the whole value in its stack region; and
- `"ignore"`: nothing.

`"direct"`, `"split"`, `"coerce"`, and `"indirect"` need `bank`; the other
actions must not name one. `unit_bits` defaults to the bank's
`register_bits` for `"split"` and `"coerce"`, and an `"indirect"` rule
without it passes one address for the whole value. A hidden result pointer
takes the first position of its bank's cursor, so it moves the arguments of
every bank that shares that cursor. The caller's memory for a result holds
nothing else that the callee can reach, and has the alignment of the
result's type.

A `"split"` or `"coerce"` value whose size is not a multiple of `unit_bits`
leaves its last unit short. With `short_unit_first = true`, it leaves the
first unit short on a big-endian target, so the registers hold the value
like one integer, as GCC returns records of five to seven bytes under the
MIPS and PowerPC embedded ABIs.

`copy`, on an `"indirect"` rule that applies only to arguments, says who
copies the value. With `"caller"`, the caller passes the address of a copy
that the callee owns and may modify. With `"callee"`, the caller passes the
address of memory that holds the value as the call starts, which may be
the argument's own object; the callee must not modify it and makes its own
copy as it starts, as GCC's MIPS EABI does for named arguments.

`carrier_bits` is the smallest register width that a piece occupies: a
narrower piece fills the low part of a `carrier_bits`-wide carrier, and the
carrier bits above the piece are undefined unless `promotion` defines them.
In an `"integer"`-class bank, a
`"direct"`, `"split"`, or `"coerce"` rule may set `extension` to `"zero"` or
`"sign"`, which fills the register bits above `carrier_bits` by zero- or
sign-extending the carrier; the default `"none"` leaves them undefined.
An automatic register argument keeps this rule beside a manual endpoint.
Extension belongs to the transfer, not to the source type: the shipped
`o32` entry sign-extends every 32-bit integer, signed or not, and every
word of a floating value that it passes in integer registers, which matters
on 64-bit CPUs. Stack pieces and the copies made by a `variadic_shadow` are
not extended, and a `"flatten"` rule does not extend fields; use `"direct"`
or `"coerce"` for an aggregate that needs extension.

A rule that may set `extension` may also set `promotion`, which fills the
carrier bits above a narrower integer or pointer piece: `"zero"` and
`"sign"` extend the piece, `"type"` extends a signed integer with its sign and
any other value with zeros, and the default `"none"` leaves those bits
undefined. The sender fills them in a register and in memory, and the
receiver may rely on them. Of the pieces of a `"split"` value, only the one
that holds its top bits is promoted. The shipped `o32` entry promotes
integers narrower than 32 bits by type, and `sysv_abi` only such arguments.

When a value's bank has too few registers left, `register_failure`, which
defaults to the entry's `argument_register_failure` or
`result_register_failure`, decides: `"stack"` passes the whole value on the
stack and frees the registers already given to it, `"partial"` keeps the
pieces that found registers and passes the rest on the stack (each such piece
takes at least one slot and the bytes of its carrier, and in a `"packed"`
area is aligned to that size, up to `stack_alignment`), `"exhaust"` passes
the whole value on the stack as `"stack"` does and moves each cursor that
the value would have used past the last register of its banks, so no later
value takes a register of them, as AAPCS64 does, and `"error"` rejects the
function's signature. A `"flatten"` value counts as one value.

With `partial_before_stack = true`, a rule using `"partial"` can split
an argument between registers and the stack only if the stack argument
area is still empty. If a previous argument used stack space or no piece
fits in registers, the rule uses `"exhaust"` and aligns the whole value
on the stack.

A `"flatten"` rule with `required_member_bank` must list that bank in
`member_banks`. At least one piece of the complete value must use that
bank. Otherwise classification continues with the next rule.

With `require_argument_bank_capacity`, a rule for a whole argument
tests the pieces against the current argument cursors after alignment.
Each piece must fit the corresponding bank. Failure skips the rule
without consuming registers or stack space. This test precedes
`register_failure` and counts consecutive positions on each cursor.

A result's `"flatten"` rule can set `require_result_bank_capacity = true`.
After flattening and merging, the rule applies only if every piece fits
when placed from the start of its bank's result cursor. A later rule can
then pass a result whose pieces exceed the banks' capacity through a hidden
pointer. The ordinary `register_failure` policy still governs placement
when other results have already used part of a bank.

`cursor_alignment` aligns the position of every cursor that the rule uses
before the value is placed: to a power of two of positions, or, with
`"value"`, to the alignment of the value the rule places (for an
`"indirect"` rule, an address), at most the entry's `stack_alignment`,
counted in positions of `stack_slot_bytes` and at least one. A nonzero
`cursor_advance` makes the value use exactly that many positions of each such
cursor; a value that needs more is an error. Without them, a value starts at
the next position and uses one position per register. The shipped `o32`
entry aligns its arguments to the value, so 64-bit scalars and records with
8-byte alignment start at an even slot and an `f64` in floating-point
registers takes two positions; `eabi32` aligns its 64-bit values and its
128-bit integers to two positions, and so its `f32` values on an FPU without
odd single-precision registers.

`stack_alignment`, a power of two, and `stack_size`, both in bytes,
override the alignment and the minimum size of a value that the rule places
on the stack. A value whose rule uses `"partial"` and that finds no register
starts at the next slot unless the rule states an alignment; there `"value"`
stands for the value's own, at most the entry's `stack_alignment`, as for the
16-byte-aligned structures of the shipped `n64` entry. For an argument passed
through one indirect pointer, the pointer determines the slot size and
alignment. The argument copy has its own storage. `max_stack_alignment`, a
power of two in bytes, caps that alignment, as AAPCS64 starts an argument
aligned above 16 bytes at a 16-byte boundary. The outgoing argument area is aligned to the largest of the
entry's `stack_alignment` and the alignments of the values on the stack,
and its size is rounded up to that alignment.

With `stack_low_bytes`, a record or vector argument or the carrier of
a direct integer or pointer argument smaller than one slot and passed
entirely on the stack occupies the least significant bytes of the slot.
This advances its address by the unused bytes on big-endian
targets. The slot size and subsequent offsets stay the same.

A `"flatten"` rule may set `require_natural_alignment`, `member_banks`,
`merge_banks`, `padding_bank`, `uniform_members`, and `max_members`. With
`require_natural_alignment = true`, the rule does not apply unless
every field offset and array stride meets the alignment of the nested
value. `merge_banks`, which requires `unit_bits`, divides the value into
`unit_bits` chunks and places each chunk in one register of the first bank
in the list that a field in the chunk uses, as when the System V ABI passes
a chunk that holds an `i32` and an `f32` in an integer register. A field
whose bank is not in the list makes the rule not apply, so a later rule such
as `"indirect"` or `"stack"` handles the value. A chunk that no field
overlaps takes no register, as in the System V ABI, unless `padding_bank`
names the bank whose register carries it, as GCC's n64 ABI does with every
64-bit word of a structure. A field that by itself fits one register of a
listed bank, such as a 128-bit vector, stays in one register. Banks in
`merge_full_chunk_banks` participate only when a field piece starts at the
chunk boundary and fills the entire chunk. They must appear in
`merge_banks`, and `padding_bank` must name the fallback for chunks with
no eligible field pieces. `member_banks` lets the rule apply only when every field and
element takes one of the listed banks, and keeps one piece for each, as when
GCC's n64 ABI returns a structure of two `f32` members in `f0` and `f2`. A
flexible array member takes no bank, so such a rule does not apply to a
structure that has one.
With `uniform_members = true`, the rule applies only when the fields and
elements that it places, counting those at one offset once, as the members
of a union, have one value kind and width and fill the value without gaps,
padding, or overlap; each takes a register of its own. `max_members` is the
largest number of fields and elements that the rule places, so that, with
`member_banks`, a rule can state AAPCS64's homogeneous floating-point and
short-vector aggregates of up to four members. Such a rule cannot also have
`merge_banks`. A `"flatten"` value's cursors are those of the banks its
pieces use; its `cursor_alignment` and `cursor_advance` apply to each of
them.

Loading checks each ABI entry against its architecture, whatever the
selected target: register names, classes, and widths; feature names; the
ELF ABI tag; references to banks, cursors, and stack regions; the directions
that rules use; bit ranges; clobbers; and alignments. An error in any entry
stops the compilation.

### Variadic functions

| Property | Type | Default | Required |
| --- | --- | --- | --- |
| `variadic_supported` | boolean | `false` | no |
| `variadic_stack_slot_bytes` | integer | `0` | no |
| `variadic_count_cursor` | text | none | no |
| `variadic_count_register` | text | none | no |
| `variadic_count_bits` | integer | `0` | no |
| `variadic_save_banks` | list | `[]` | no |
| `variadic_save_alignment` | integer | `1` | no |
| `variadic_home_bank` | text | none | no |
| `variadic_home_base` | integer | `0` | no |
| `variadic_home_stride` | integer | `0` | no |
| `variadic_va_list_bytes` | integer | see below | no |
| `variadic_va_list_alignment` | integer | `1` | no |

`variadic_supported = true` allows variadic functions (`...`) under the
entry; the variadic blocks, the count, the save banks, and the home bank
require it. The ordinary banks and rules place named and unnamed arguments
alike, and `applies_to` can tell them apart. These properties add the rest
of the convention:

- A nonzero `variadic_stack_slot_bytes` places all unnamed arguments on
  the stack. The rules still determine whether a value travels indirectly.
  Both the call and `$::variadic_next` align each argument to at least
  this many bytes and round its size up to a whole number of these slots.
  The first slot follows the named stack arguments at the next slot
  boundary. Use a power of two at least `stack_slot_bytes`, with
  `variadic_supported = true`, `stack_layout = "packed"` and no home
  bank. Zero keeps ordinary argument placement.
- `variadic_count_cursor`, `variadic_count_register`, and
  `variadic_count_bits` go together. At each call to a variadic function,
  the number of positions of that cursor that all arguments use, named and
  unnamed, is written to the register as a `variadic_count_bits`-bit value,
  or the largest such value when there are more.
- `variadic_save_banks` makes a variadic function store the argument
  registers of the listed banks, in list order, into one area aligned to
  `variadic_save_alignment`, a power of two, with one slot of the bank's
  `register_bits` per register.
- `variadic_home_bank` makes a variadic function store its incoming argument
  registers of that bank at `variadic_home_base + index *
  variadic_home_stride`, counted like a `"cursor_address"` state from the
  start of the caller's argument area; the stride must not be 0. A negative
  `variadic_home_base` places the slots in the function's own frame directly
  below the incoming stack arguments, which every slot must precede, and
  stores only the registers of unnamed arguments there, so that they and the
  stack arguments form one sequence.
- A `variadic_shadow` block copies each argument passed in its
  `source_bank` into the register at the same position of its
  `target_bank`. Both banks must share a cursor, and `target_bank` needs at
  least as many argument registers. `fixed_arguments` and
  `unnamed_arguments`, both `true` by default and not both `false`, select
  named and unnamed arguments.

The shipped `sysv_abi` entry uses, among others, these properties for the
vector-register count in `al` and the register-save area:

```text
variadic_supported = true;
variadic_count_cursor = "floating";
variadic_count_register = "al";
variadic_count_bits = 8;
variadic_save_banks = ["integer", "floating"];
variadic_save_alignment = 16;

variadic_state "gp_offset" {
    type = "u32";
    kind = "cursor_offset";
    cursor = "integer";
    base = 0;
    stride = 8;
}
```

The shipped `ms_abi` entry uses these for the home area and for copying
floating arguments into integer registers:

```text
variadic_supported = true;
variadic_home_bank = "integer";
variadic_home_base = 0;
variadic_home_stride = 8;

variadic_shadow "floating-integer" {
    source_bank = "floating";
    target_bank = "integer";
    fixed_arguments = true;
    unnamed_arguments = true;
}
```

A variadic definition reads its unnamed arguments through the bindings of
a `[[variadic(...)]]` attribute
([spec.md](spec.md#variadic-calls-and-implementation)); each binding names
a `variadic_state` block of the function's ABI:

| Property | Type | Default | Required |
| --- | --- | --- | --- |
| `type` | text | | yes |
| `kind` | text | | yes |
| `cursor` | text | none | see below |
| `base` | integer | `0` | no |
| `stride` | integer | `0` | see below |
| `limit` | integer | none | no |
| `alignment` | integer | `1` | no |
| `llvm_va_list_offset` | integer | none | no |
| `fields` | list | none | see below |
| `requires_features` | list of texts | empty | no |
| `forbids_features` | list of texts | empty | no |

A binding selects the state whose required features are all enabled and
whose forbidden features are all disabled. Blocks with the same name must
have disjoint feature predicates. A record state must require or forbid
every feature that each referenced field state requires or forbids.

With `n` the number of positions of `cursor` that the named arguments use,
but no more than `limit`, or 0 without `cursor`, the kinds are:

- `"cursor_offset"`: the integer `base + n * stride`;
- `"cursor_address"`: the address `base + n * stride` in the incoming stack
  arguments, counted from the start of the caller's argument area, including
  its `argument_stack_base` bytes;
- `"register_save_address"`: the address `base + n * stride` in the area of
  `variadic_save_banks`, which must not be empty; and
- `"stack_address"`: the address just past the stack arguments of the named
  parameters, rounded up to `alignment`, plus `base`; and
- `"record_address"`: the address of a record in the definition's frame
  that holds the values of the states that `fields` lists, in list order,
  each at the next offset that its type's alignment allows; the record is
  aligned to the larger of `alignment` and its members' alignments.

A state with `cursor` needs a nonzero `stride`, and one without `cursor`
has neither `stride` nor `limit`; `base` and `stride` may be negative.
`fields` is required by and valid only for a `"record_address"` state,
which names in it other states of the entry, each once and none of kind
`"record_address"`; such a state has a pointer `type` and none of
`cursor`, `base`, `stride`, `limit`, and `llvm_va_list_offset`. The shipped
C ABIs define a state `va_list` that exposes the argument list: in `sysv_abi` a `"record_address"` state
of `gp_offset`, `fp_offset`, `overflow_arg_area`, and `reg_save_area`, the
address of a `__va_list_tag`, and in `ms_abi`, `o32`, `n32`, and `n64` the address
of the next argument slot. In MIPS EABI32 it is the address of the next
argument slot without a double-precision FPU, or the address of a record
containing `overflow_arg_area`, `gpr_top`, `fpr_top`, `gpr_offset`, and
`fpr_offset` with one.
`cursor` names a cursor, which need not be the name of a bank. `alignment`
is a power of two. `type` is the exact Cross scalar or pointer type, without
qualifiers, that the binding must have: typedefs and generic arguments are
resolved first, and no conversion applies. The names of a definition's
bindings must be unique. A definition without bindings
reserves no storage for them.

The traversal operations use the active state of the binding or, for a
pointer, the state named `va_list`. The unnamed argument rules determine the
pieces, cursor alignment and advance, register failure policy, indirect
transport, and stack layout. A rule requiring call history absent from the
cursor cannot be traversed. The following states support traversal.

- A `stack_address` points to the next slot for stack-only arguments.
- A `cursor_address` with the home bank's cursor, base and slot stride
  walks a continuous sequence of home and stack slots. A register shadow
  in the home bank supplies the same slot as its source.
- A `record_address` contains a stack address and, for each register cursor
  used, an integer `cursor_offset` and an area address. Each offset must
  distinguish the positions up to the end of that bank. The address of a
  saved bank is relative to a cursorless `register_save_address`, or for a
  home bank to a cursorless `cursor_address`. A field at the bank's end
  designates its top. Otherwise a field at its start or the common base
  addresses the bank. A list without such a fixed address can instead
  store the current address with the same cursor and the bank's slot
  stride. That address advances with its offset. The order of
  `variadic_save_banks` determines the displacements independently of
  field order. A read updates the offsets
  and stack address in place. A copy duplicates the record, sharing the
  underlying argument areas.

`llvm_va_list_offset` describes serialization only.
`-emit-llvm` describes the `llvm.va_start` area with
`variadic_va_list_bytes`, `variadic_va_list_alignment`, and each state's
`llvm_va_list_offset`, which must be less than `variadic_va_list_bytes`.
Without `variadic_va_list_bytes`, the area is a record of the entry's
variadic states in order, each of its `type`: a state with
`llvm_va_list_offset` at that offset, any other at the next offset after the
state before it that its alignment allows; its size is the end of the last
field, rounded up to the larger of `variadic_va_list_alignment` and the
largest field alignment, and 0 without states. Its pointer fields follow the
entry's address width. These properties do not affect native code.

### Entries without a caller

`no_caller = true` describes a transfer to a function with an initialized
stack and no return address. The incoming stack pointer is aligned to
`stack_alignment`. The first stack argument starts at `argument_stack_base`
relative to that pointer. The entry preserves no incoming registers and
ends the call chain. Outgoing calls follow their own ABIs.

Such an entry is never compilation-selectable. It cannot specify
`interrupt`, `private_carrier_bits`, a `link_word` or nonzero
`return_address_bytes`. It may omit all banks when its rules use none.
See [function attributes](spec.md#attributes-and-code-generation-control) for the source restrictions.

The shipped `linux-start` entries use 16-byte alignment, zero argument
base, and a single stack rule for integers and pointers of the address
width. Each occupies one slot of that width. The only variadic state,
`va_list`, is a `void*` of kind `stack_address`. No register save area
is allocated. On MIPS and RISC-V the name is an alias of `linux-start32`
or `linux-start64` according to the triple.

### Interrupt entries

`interrupt` lists one or more nonempty names for `[[interrupt("name")]]`.
It disables both ordinary selectability flags. Exactly one entry must
match the name, architecture, address width and processor features.
`requires_features` lists features that must be present and
`forbids_features` those that must be absent. These tests select the
entry without enabling features.

The entry preserves the state it changes except for `call_clobbers`,
including changes made by calls. Include banked registers available as
scratch in that list. `entry_stack_residue` gives the incoming stack
pointer modulo `stack_alignment`. When the residue is unknown the
handler must establish the alignment it needs. `interrupt_return`
names the return instruction and its operands in order.

On x86-64 the return is `["iretq"]`. `interrupt_parameters` may be
`["frame"]` or `["frame", "error"]`. The latter specifies an extra
eight-byte word below the frame even when the function omits the
corresponding parameter. Bank rules place the requested inputs in
integer registers after saving their incoming contents.

```text
abi "timer_gate" {
    inherits = "hardware";
    interrupt = ["timer"];
}
```

ARM accepts `["movs", "pc", "lr"]` and `["subs", "pc", "lr", "4"]`
or `"8"` as the last operand. AArch64 and MIPS use `["eret"]`, older
MIPS uses `["jr", "k0", "rfe"]` and PowerPC uses `["rfi"]`.
RISC-V accepts `["mret"]` and `["sret"]`.
`save_exception_state = true` requests the saved return PC and status
registers on AArch64, MIPS and PowerPC. A body that enables nested
exceptions must mask them again before returning so the exit sequence
can restore the return state without interruption.

Omit `interrupt_return` when the processor implements exception entry
with an ordinary calling convention, as on Cortex-M. These entries
take no arguments.

### Shipped ABIs

The shipped x86-64 model defines the default Cross ABI `x` and the C ABIs
`sysv_abi` and `ms_abi`. The shipped MIPS model defines the Cross ABIs `x32`,
with 32-bit registers and addresses, and `x64`, with 64-bit registers and the
address width of the triple, and the C ABIs `o32`, `n32`, `n64`, and `eabi32`.
The shipped AArch64 model defines the Cross ABI `x` and the C ABIs `aapcs64`
and `aapcs64_darwin`. The latter uses byte slots for named arguments,
`promote_stack = false`, eight-byte variadic slots and one `stack_address`
state. Profiles can set `m.red-zone` and `m.stack-probe-interval` as
described under [AArch64 frames](targets.md#aarch64-frames-and-memory).
[targets.md](targets.md) describes them.

## Mangling entries

A mangling entry computes the link names of the functions, objects, and
global labels that the linker sees. Mangling names have no built-in meaning;
shipped and user manglings follow the same rules. The shipped `cross` and
`simple` manglings are:

```text
mangling "cross" {
    entity = name;
    label = name;
    generic = concat(entity, "::<", arguments(",", text, text), ">");
}

mangling "simple" {
    entity = concat(
        "_XN",
        path("", concat(decimal(bytes(text)), text))
    );
    label = concat(
        "_XL",
        path("", concat(decimal(bytes(text)), text))
    );
    generic = concat(
        entity,
        "G",
        decimal(count),
        arguments(
            "",
            concat("_t", decimal(bytes(text)), text),
            concat("_v", decimal(bytes(text)), text)
        )
    );
}
```

A mangling has three required rules and one optional rule, which must produce
text: `entity` gives the link name of a function or object, `label` that of a
global label, `generic` that of one instance of a generic function, and
`local` that of a `static` definition or a definition that stays within the
compilation group, from the same values as `entity`. Without `local`, such a
definition is named after its source unit, so that local definitions of
several source units never share a name. With it, a name that a local
definition shares with a definition named otherwise, with an undefined
reference, or with an earlier local one, takes the first free suffix `.1`,
`.2`, ..., as C compilers number repeated local statics; names count over all
compilation groups of an output.
An entry may also set `debug_linkage_names`, described below; other rule
names are errors. The shipped `plain` mangling is `cross` with
`local = name;`, which names local definitions as C compilers do, and the
`n64` profile selects it.

`debug_linkage_names = true;` states that debuggers demangle the names of
the entry's rules into qualified names and signatures, as they demangle the
Itanium C++ names of the shipped `itanium` mangling, the only shipped entry
that sets it. Debugging information then also gives each function definition
whose link name differs from its source name that link name (DWARF
`DW_AT_linkage_name`), except a local definition of an entry without a
`local` rule. With the default, `false`, a definition carries only its source
name within its namespaces, from which C++ debuggers derive the qualified
name. The declaration of a function that the output calls but does not define
always carries its link name. The value is `true` or `false`.

A `helper` is a named expression with a result type and typed parameters;
the types are `text`, `integer`, and `boolean`. This helper, written inside
a mangling entry, encodes pointer prefixes recursively:

```text
helper text type_code(text value) = select(
    starts_with(value, "P"),
    concat(
        "P",
        type_code(slice(value, 1, subtract(length(value), 1)))
    ),
    lookup(value, concat("u", decimal(bytes(value)), value), "i32", "i")
);
```

A helper may call any helper of its entry, including itself, and cannot be
named `entity`, `label`, or `generic`. A helper body sees its parameters and
the declaration values `name`, `kind`, `result`, `variadic`, and
`parameter_count`, but not mapper values such as `text`. Helper calls nest
at most 128 deep; deeper nesting makes the link name fail.

The expression grammar is:

```text
expression =
    string | unsigned-integer | true | false
  | name | entity | kind | result | variadic | parameter_count
  | text | mode | index | count | substitution_index
  | helper-name(expression, ...)
  | concat(expression, ...)
  | decimal(integer-expression)
  | hex(integer-expression)
  | radix(integer-expression, radix)
  | bytes(text-expression)
  | length(text-expression)
  | path(separator, item-expression[, reverse-boolean])
  | arguments(separator, type-item-expression, value-item-expression)
  | parameters(separator, item-expression)
  | select(boolean, when-true, when-false)
  | equal(expression, expression)
  | not(boolean) | and(boolean, ...) | or(boolean, ...)
  | add(integer, integer) | subtract(integer, integer)
  | slice(text, offset, count)
  | replace(text, sought, replacement)
  | lookup(key, default, match, result, ...)
  | lower(text) | upper(text)
  | starts_with(text, prefix) | ends_with(text, suffix)
  | contains(text, fragment)
  | substitute(key, expansion, reference)
```

Every expression has the type text, unsigned integer, or boolean. The
branches of `select` and the operands of `equal` must have the same type.
Arithmetic saturates: `subtract` stops at zero. Text positions and lengths
count UTF-8 bytes. `slice` clamps to the available text, `replace` replaces
all nonoverlapping occurrences, and `lookup` returns the result of the first
exact match or the default. Case conversion is ASCII-only. `radix` accepts
bases 2 through 36 and uses lowercase digits. A wrong operand type, an
unavailable value or helper, a wrong number of helper arguments, an unknown
operation or rule, a duplicate or missing rule, and nesting deeper than 64
expressions are errors.

The values and operations mean:

- `name` is the qualified source name, such as `net::send`.
- `entity` is the result of the `entity` rule; only `generic` can use it.
- `kind` is `"function"`, `"object"`, or `"label"`.
- `result` is the type of a function's result or of an object, spelled as
  in [Type spellings](#type-spellings); it is empty for labels.
- `variadic` tells whether a function takes `...`, and `parameter_count`
  gives its number of parameters.
- `text`, `index`, `count`, and `mode` describe the current item of a
  mapper (`path`, `arguments`, or `parameters`): `index` is zero-based, and
  `count` is the number of items. At the root of `generic`, `count` is the
  number of generic arguments. `mode` exists only in `parameters`.
- `substitution_index` exists only in the `reference` operand of
  `substitute`.
- `concat` joins one or more texts.
- `decimal`, `hex`, and `radix` render an integer.
- `bytes` returns the UTF-8 byte count of a text.
- `path(separator, item[, reverse])` splits `name` at `::`, evaluates
  `item` with each component as `text`, and joins the results with
  `separator`; a true third operand visits the components in reverse order.
- `arguments(separator, type-item, value-item)` evaluates `type-item` for
  each type argument and `value-item` for each value argument, in order and
  with the argument's spelling as `text`, and joins the results.
- `parameters(separator, item)` evaluates `item` for each parameter in
  order, with its type spelling as `text` and its mode as `mode` (`"in"`,
  `"out"`, or `"inout"`, and `"in"` when no mode is written), and joins the
  results. The spelling omits a top-level `const` of an `in` parameter but
  keeps a `const` on a pointee, and an `out` or `inout` parameter is spelled
  with its declared type.

Mapper items may use every value of the enclosing rule. The `generic` rule
receives the generic arguments in order, whether they were written `name<...>`
or `name::<...>` or deduced. The link name of a generic instance does not
depend on that spelling, on a top-level `const` of an `in` parameter, or on the
names of the generic function's type parameters. In the `generic` rule,
`result` and the parameters' `text` spell the instance's types: each generic
argument replaces its parameter.

### Type spellings

`result`, the `text` of `parameters`, and type arguments spell types as
follows:

- Qualifiers come first, in the order `K` (`const`), `V` (`volatile`), `R`
  (`restrict`), and `A` (atomic).
- A scalar type is spelled by its name: `void`, `bool`, `i8` to `i128`, `u8`
  to `u128`, `iptr`, `uptr`, `f32`, `f64`, `f80`, `f128`, `fptr`, or
  `label`.
- `struct`, `union`, or `enum`, a space, and the qualified name spell a
  record or enumeration, as in `struct net::packet`; an instance of a generic
  record or union appends `<`, its argument spellings separated by `,`, and
  `>`, as in `struct list<u32>`.
- An anonymous record, union, or enumeration at file or namespace scope
  takes the qualified name of the first declarator in its defining
  typedef that names the type itself. Pointer, array, and function
  declarators do not supply that name. When definitions merge within a
  compilation group, the first definition in input order supplies the
  spelling. The spelling of a type without such a typedef is unspecified
  and may differ between source units.
- A type that an instance of a `global` generic function defines in its
  header or body is qualified by the instance: the function's qualified
  name, its argument spellings in `<` and `>`, `::`, and the tag, as in
  `struct make_pair<u64>::Pair`. The anonymous records and unions that the
  member list of a generic record or union defines are qualified the same
  way by its instance, as in `union variant<u64>::{0}`. Within one instance,
  in source order, the N-th anonymous type is `{N}` and the N-th repetition
  of a tag appends `#N`, counting from zero. The spelling of another type
  defined inside a function identifies its source unit and is otherwise
  unspecified.
- `P` followed by the pointee spells a pointer, as in `PKu8` for
  `const u8 *`. A pointer into address space `N` other than 0 is `PU`, `N`,
  `_`, and the pointee. A named space spells `PUn`, the name's byte
  length, `_`, the name, and the pointee, as in `PUn6_flat32u8`.
- `Eb_` or `El_` followed by the underlying type spells a big- or
  little-endian type qualifier. A record definition with a byte order keeps
  its nominal spelling. A distinct view that inherits its order from a
  containing record prefixes that nominal spelling with the qualifier.
- `A`, the element count, `_`, and the element spell an array, as in
  `A4_u32`; `A*_` starts an array of unknown length.
- `Dv`, the lane count, `_`, and the element spell a vector, as in
  `Dv4_u32`; `Ds` starts a scalable vector.
- A function type is `F`, its ABI, result, result location, stack cleanup,
  clobbers, and parameters, and then `zE` when it is variadic or `E`
  otherwise. A text field is its byte length, `_`, and the text. The ABI
  is its canonical name, or that of the compilation's ABI when the type
  names none; the result location is a register name or `auto`; the stack
  cleanup is `caller` or `callee`. The clobbers are their count, `_`, and
  the sorted names. The parameters are `_`, their count, `_`, and for each
  parameter `i`, `o`, or `b` (`in`, `out`, or `inout`), its type, and its
  location. For example, `u32 (*)(in u32 x, out u32 y)` under the `x` ABI
  is `PF1_x3_u324_auto6_caller0__2_i3_u324_autoo3_u324_autoE`.

A value argument is spelled as its value followed by its type, as in
`4uptr` and `-3i32`; a `bool` is spelled `0u8` or `1u8`. A value of an
enumeration type is preceded by the type and `=`, as in `enum color=1u8`,
and an address constant is its pointer type, `=&`, the object's name, `+`,
and a byte offset, as in `Pu32=&table+4`.

These spellings are the input of a mangling, not a platform's link names; a
mangling maps them with operations such as `lookup` and `replace`. Types
spelled with the same qualified name can produce the same link name. A
mangling can also map different spellings to one link name. In both cases
the usual rules for link-name collisions apply.

### Substitutions

`substitute(key, expansion, reference)` is the only operation with state.
Each evaluation of `entity`, `label`, or `generic` starts with an empty,
ordered substitution table. For a new key, the operation records the key
with the next zero-based index and then evaluates and returns `expansion`.
For a key already in the table, it evaluates only `reference`, in which
`substitution_index` is the key's index. Keys and the produced text are
independent.

Evaluation has no other state and no input or output, so a link name
depends only on its declaration. An empty result from a root rule makes the
link name fail.

### Shipped manglings and link names

The shipped profiles all select `cross`, which keeps the qualified source
name, as in `net::send` and `larger::<u64>`. `simple` prefixes each name
component with its byte length, as in `_XN3net4send`. `itanium` and `msvc`
produce Itanium C++ and Microsoft C++ names for functions and objects whose
types are scalars and pointers to scalars, using `substitute` for the
back-references of those schemes. For records, arrays, vectors, function
pointers, `out` and `inout` parameters, and generic value arguments they
produce names that no C++ compiler produces, and `itanium` mangles objects
of the global namespace, such as `_Z7counter`, which C++ leaves unmangled. The
object format may prefix every link name; Mach-O adds `_`.

`[[link_name("...")]]` ([language.md](language.md)) gives one symbol an
exact link name and replaces its mangling. Assembly output quotes a link
name where its characters require it. `static` definitions, and definitions
without `global` that stay within the compilation group
([invoke.md](invoke.md#output)), get local names that no mangling affects.
Changing the mangling changes link names, not the lookup of source names.

The ABI and the mangling are independent: the ABI determines how a call
passes values, and the mangling determines symbol names. A profile may
combine any ABI of its target with any mangling, and `[[abi("name")]]` on a
function does not change its mangling.

## Optimization entries

An optimization entry is a named preset of option values, not a list of
passes. This example preset takes every value of `O2`, raises two limits,
and tunes for Zen 3; `-O=O2-tuned` selects it on x86-64:

```text
optimization "O2-tuned" {
    inherits = "O2";
    targets = ["x86-64"];
    f.inline-limit = 60;
    f.unroll-factor = 4;
    m.tune = "znver3";
}
```

| Property | Type | Default | Required |
| --- | --- | --- | --- |
| `inherits` | text or list | none | no |
| `targets` | list or `none` | `[]` | with `m.*` |
| `f.*`, `m.*` | option value | | no |

`inherits` names the entry's bases ([Inheritance](#inheritance)). The entry
replaces individual option values of its bases, and options that neither the
entry nor a base sets keep their defaults.

A preset may set only the options that `cc --print-options` marks
`presettable: yes`. `targets` is a list of architecture names as printed by
`cc --print-targets`; each `m.*` property of the entry must be an option of
every listed architecture, or without `targets` of some architecture.
`targets = none;` restricts a preset to no architecture. This can also
arise when inherited target lists have an empty intersection.
Selecting a preset for an architecture that it or one of its bases does not
list is an error, and so is selecting a preset whose settings include `m.*`
properties when neither it nor a base has `targets`. The presettable target
options are
`m.tune` and `m.risc-cisc-balance`, and on x86-64 also
`m.prefer-vector-width`; `m.arch`, `m.cmodel`, `m.red-zone`, and the
instruction-set features belong in a profile or on the command line.

A preset only sets options: it cannot change the order of passes or skip
required compilation steps. Numeric settings such as `f.ccp-rounds`,
`f.unroll-factor`, `f.vector-interleave`, and `m.risc-cisc-balance` are
ordinary options; there is no separate level number.

The shipped presets `O0`, `Og`, `O1`, `O2`, `O3`, `Os`, and `Oz` are in
`model/common.xm` and set no `m.*` options; `-O` means `O1`.
`cc --print-optimizations` lists their settings, and
[invoke.md](invoke.md#optimization) describes how explicit options override
them. User models may add presets under other names, selected by
`-O=NAME` or a profile's `optimization`.

## Profiles

A profile inherits property by property, including individual option
settings such as `m.tune`. Given an ABI named `board-calls`, this profile
changes the calling convention of `n64` and keeps its target, mangling
and floating-point environment.

```text
profile "board" { inherits = "n64"; abi = "board-calls"; }
```

Use `default_for = [];` for an explicitly selected profile whose base
claims default triples. This example profile configures kernel code:

```text
profile "x86_64-kernel" {
    target = "x86_64-unknown-elf";
    abi = "x";
    mangling = "cross";
    optimization = "O2";

    f.omit-frame-pointer = false;
    f.function-sections = true;
    f.data-sections = true;
    m.arch = "x86-64";
    m.tune = "generic";
    m.red-zone = false;
    m.cmodel = "kernel";
}
```

| Property | Type | Default | Required |
| --- | --- | --- | --- |
| `inherits` | text or list | none | no |
| `default_for` | list | `[]` | no |
| `known_registers` | list | `[]` | no |
| `minimum_protection_unit` | integer | 32 | no |
| `tls_models` | list | target models | no |
| `reserved_registers` | list | `[]` | no |
| `target` | text | none | no |
| `abi` | text | none | no |
| `mangling` | text | none | no |
| `optimization` | text | none | no |
| `f.*`, `m.*` | option value | | no |
| `debug` | text | `dwarf` | no |
| `unwind` | text | `cfi`, or `seh` on COFF | no |
| `data_bases` | list | `[]` | no |
| `constructors` | text | none | no |
| `destructors` | text | none | no |
| `fp_traps` | list | `[]` | no |
| `fp_denormal_operand` | text | `ieee` | no |
| `fp_denormal_result` | text | `ieee` | no |

`minimum_protection_unit` is a power of two in bytes. It gives a lower
bound on the size of a naturally aligned block within which an ordinary
read licenses a wider fetch (see [the memory rules](spec.md)). The
platform must guarantee that such a fetch cannot fault. Use a smaller
value for a board with finer protection regions. The setting follows
profile inheritance, including `remove minimum_protection_unit;` to
restore the default. Changing the target of a selected profile leaves
the setting intact.

Hosted profiles use 4096. So do the console profiles with page-sized
or coarser protection or contiguous RAM in blocks of that size. The
generic embedded profiles and `nds9` retain the conservative default.

`tls_models` restricts the target's TLS models to the listed names.
An empty list means the profile has no thread-pointer contract. It rejects
`[[thread_local]]` even on an unused declaration. If only one static
model (`local-exec` or `initial-exec`) is listed, it is the default.
The dynamic models (`local-dynamic`, `global-dynamic`) always require
an explicit `tls_model` and target support for descriptor access.

`known_registers` states which registers the program keeps at fixed values
while compiled code runs. For example, `known_registers = ["gqr0=0",
"gqr2=0x00040004"];` describes two PowerPC quantization registers. Use a
name from `--print-registers` once and an unsigned decimal or hexadecimal
value of up to 64 bits that fits that view. This does not initialize or reserve a register.
Reserve allocatable registers explicitly; the compiler rejects a fact about
a register it can assign, including through another view.

`reserved_registers`, in a profile or ABI entry, lists target register views.
Every view of the same storage is reserved from automatic register assignment.
The effective set is the union of the profile, the function's ABI entry,
`-ffixed-REG` options, and registers the target reserves for compiler use.
Unknown register names are errors. A reservation does not change ABI argument
or result transport, explicit register bindings, or instruction operands that
require a particular register. A backend that cannot implement an operation
without a reserved temporary shall diagnose that operation.

`default_for` lists target-triple patterns in which `*` matches any
sequence of characters; the profile is the default for the triples it
matches (see [Loading and selection](#loading-and-selection)). `target` is
a target triple of a compiled-in architecture, `abi` an ABI name or alias,
`mangling` a mangling name, and `optimization` a preset name; an `m.*`
property must be an option of `target`'s architecture or, without `target`,
of some compiled-in architecture. The option properties are defaults:
explicit `-f` and `-m` options override them.

With `-mprofile=NAME`, the profile's `target` applies only when the command
line has no `-target`. A profile chosen by `default_for` never changes the
target. The target is fixed before the profile's `m.*` options are checked.

`debug` names the entry `-g` selects, `unwind` the entry of unwind tables,
and `data_bases` the `data_base`
entries in use ([Data-base entries](#data-base-entries)). `constructors`
and `destructors` name the `init_table` entries that `[[constructor]]` and
`[[destructor]]` use ([Initializer-table entries](#initializer-table-entries));
without one, the attribute is an error. `fp_traps` lists the distinct
floating-point exceptions the program runs with enabled, from `invalid`, `divide-by-zero`,
`overflow`, `underflow`, and `inexact`; `fp_denormal_operand` is `ieee` or
`trap`; `fp_denormal_result` is `ieee` or `flush`. The language specification
defines what the compiler may and may not do under each environment and each
floating exception behavior, which a profile selects with
`f.fp-exception-behavior`.

`-O` replaces the profile's `optimization` but not its `f.*` and `m.*`
settings, which override the preset's values. Explicit `-f` and `-m`
options override both, wherever they appear; when one option is given more
than once, the last one counts.

## Debug entries

A `debug` entry describes the debugging information a compilation emits with
`-g`. `format` names an emitter the compiler implements; the other properties
select the contents the emitter supports:

```text
debug "dwarf" {
    format = "dwarf";
    version = 5;
    frame_section = "debug_frame";
    lines = true;
    frames = true;
    variables = true;
    types = true;
}
```

| Property | Type | Default | Meaning |
| --- | --- | --- | --- |
| `format` | text | none | `dwarf` is the only shipped emitter; it implements version 5. |
| `version` | integer | emitter default | The format version. |
| `frame_section` | text | `debug_frame` | Where call-frame information goes: `debug_frame` (not loaded) or `eh_frame` (loaded; `-funwind-tables` emits the latter independently). |
| `lines` | bool | `true` | Line tables and inlining origins for every emitted function, including clones. |
| `frames` | bool | `true` | Call-frame information for every emitted function. |
| `variables` | bool | `true` | Locations of parameters, including the pointer channels of `out` and `inout` parameters at ABI boundaries, and of locals. |
| `types` | bool | `true` | Type descriptions, namespaces, and generic instances. |

`-g=NAME` selects an entry; `-g` selects the profile's `debug` entry, or the
shipped `dwarf` when the profile names none; `-g0` emits nothing. The shipped
`dwarf-lines` entry enables only `lines` and `frames`. A `debug` entry contains
no block.

## Unwind entries

An `unwind` entry selects the tables emitted by `-funwind-tables` and
`-fasynchronous-unwind-tables`. Select an entry with a profile's `unwind`
property or `-funwind-format=NAME`. This choice leaves the frames of
`debug` entries unchanged.

The `format` field names a built-in emitter or a table layout.

* `cfi` emits DWARF call-frame information and is the default on ELF and Mach-O.
* `ehabi` emits synchronous unwind tables for 32-bit ARM ELF.
* `seh` emits Win64 unwind data and is the default on COFF.
* `records` emits a table whose rows the entry lays out.

The following entry describes a table for a MIPS stack walker.

```text
unwind "crash-frames" {
    format = "records";
    section = "crash_frames";
    granularity = "function";
    registers = ["s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "fp", "ra"];
    save_order = "descending";
    save_stride = 4;
    field "start" { value = "start"; width = 4; }
    field "length" { value = "length"; width = 4; }
    field "frame" { value = "cfa_offset"; width = 2; }
    field "ra" { value = "ra_offset"; width = 2; signed = true; absent = 0; }
    field "mask" { value = "saved_mask"; width = 2; }
    field "base" { value = "save_base"; width = 2; signed = true; absent = 0; }
}
```

| Property | Type | Default | Meaning |
| --- | --- | --- | --- |
| `format` | text | none | Required: `cfi`, `seh`, or `records`. The other properties and the `field` blocks apply to `records`. |
| `section` | text | none | Required with `records`: the section of the rows, in the object format's spelling, as for `init_table` entries. |
| `granularity` | text | `function` | `function`: one row per function part. `range`: one row per range. |
| `cfa_registers` | list | the stack pointer | The registers a canonical frame address may be based on. |
| `frame_registers` | list | `[]` | The registers a function may use as its frame register. |
| `registers` | list | `[]` | The preserved registers whose homes the rows record, in `saved_mask` bit order. |
| `all_saves` | bool | `true` | A described function saves only the listed preserved registers. |
| `save_order` | text | none | `ascending` or `descending`: the listed saves of a function are contiguous in list order at ascending or descending addresses. |
| `save_stride` | integer | none | Required with `save_order`: the bytes between consecutive listed saves. |

A function's *state* at an instruction is the frame description that `cfi`
gives there: the canonical frame address (CFA) as a register plus an offset,
the frame register and its distance from the CFA, and the CFA-relative home
of each preserved register whose incoming value is not in that register,
including the return address while it is saved. A *range* is a maximal run
of a function part's instructions with one state.

With `records`, the rows of a described function part follow it in `section`,
in address order: one row with `granularity = "function"`, describing the
state at the part's calls, or after its prologue when it makes none, and one
row per range with `"range"`. Under `-funwind-tables` a range without a call
may share the row of an adjacent range. A row is its fields in block order,
in the target's byte order, without padding. The section is allocated,
read-only, and aligned to the largest field width. Naked functions have no
rows. Each `field` block writes one value:

| Property | Type | Default | Meaning |
| --- | --- | --- | --- |
| `value` | text | none | Required: one of the facts below. |
| `width` | integer | none | Required: 1, 2, 4, or 8 bytes. |
| `signed` | bool | `false` | Write a two's-complement value. |
| `scale` | integer | 1 | Write the fact divided by this; the fact must be a multiple of it. |
| `absent` | integer | none | The value written when the fact does not exist; may start with `-`. Without it, an absent fact is an error. |
| `address` | text | `absolute` | For `start` and `end`: `absolute`, or `pc_relative`, the address minus the field's own address. |

- `start` and `end` are the address of the row's first instruction and the
  address after its last. Both address fields require `scale = 1`. The
  `length` field is their difference and may be scaled.
- `cfa_register` is the index in `cfa_registers` of the register the CFA is
  based on, and `cfa_offset` the CFA minus that register's value.
- `frame_register` is the index in `frame_registers` of the frame register,
  and `frame_offset` the CFA minus its value; both are absent without one.
- `ra_offset` is the CFA-relative home of the return address, absent while
  the return address is in its register.
- `saved_mask` has bit `i` set when `registers[i]` is saved, and `save_base`
  is the home of the first saved register in list order, absent when none
  is saved.
- `save:REG` is the CFA-relative home of `REG`, absent while it is not saved.

A described function stays within what its entry can express, or its
compilation reports an error at the function:

- With `granularity = "function"`, every call in a function part has the
  same state, so such parts are not shrink-wrapped across calls, and
  `-fasynchronous-unwind-tables` is an error.
- The CFA is based on a register in `cfa_registers`, and a frame register is
  one in `frame_registers`. A frame whose CFA would have to be loaded from
  memory, such as a dynamically realigned frame without a listed frame
  register, is an error.
- With `all_saves`, a described function saves only listed preserved
  registers. With `save_order`, its frame places the listed saves
  `save_stride` bytes apart in that order.
- Every value fits its field after `scale`.

On ELF, a function's rows are in a section linked to the function's section
(SHF_LINK_ORDER); on COFF, in an associative COMDAT section; on Mach-O, in a
section with the live-support attribute. A linker that removes a function
removes its rows. Rows follow link order. An `unwind` entry contains only
`field` blocks. An inherited field keeps its position when overridden.
New fields follow the inherited ones in declaration order.

## Instruction entries

An `instruction` entry describes one form of a machine instruction: how the
assembler, `as` and `cc -c` alike, parses and encodes it; the effects that
the assembler's reordering and the compiler follow; its default costs; and
the machine instruction built-in (`$::_NAME`,
[spec.md](spec.md#machine-instruction-built-ins)) that exposes it. The entries of
an architecture form its instruction table, which the assembler, the
built-ins, `cpu` entries, `cc --print-instructions`, and `cc --print-costs`
share. The shipped MIPS, AArch64, ARM, PowerPC, and x86-64 tables are
`model/mips_instructions.xm`, `model/mips_mmi.xm`, `model/mips_vu0.xm`, `model/mips_rsp.xm` and `model/mips_vfpu.xm`,
`model/aarch64_instructions.xm`,
`model/arm_instructions.xm` and `model/arm_thumb.xm`,
`model/powerpc_instructions.xm`, and
`model/x86_64_instructions.xm` with `model/x86_64_encodings.xm`.

```text
instruction "addu" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 100001";
    reads = ["rs", "rt"];
    writes = ["rd"];
}
```

| Property | Type | Default | Meaning |
| --- | --- | --- | --- |
| `architecture` | text | none | Required. |
| `mnemonic` | text | the entry name | The assembler spelling: lower-case letters, digits, `.`, and `_`. |
| `operands` | list | `[]` | The operands in the order defined by the architecture. |
| `encoding` | text | none | The instruction word or x86-64 encoding description. Required except on aliases and macros. |
| `features` | list | `[]` | The form exists on a CPU with any one of these features, or on every CPU of the architecture without any. |
| `excludes` | list | `[]` | A CPU with any one of these features lacks the form. |
| `reads`, `writes` | list | `[]` | The operands, registers, and other resources that the form reads and writes ([Effects](#effects)). |
| `distinct` | list of lists | `[]` | Each group names at least two different register operands whose physical storage shall differ pairwise; a memory operand names its base register. |
| `keeps` | list | `[]` | Register operands that the form writes only in part or only on a condition, keeping the rest of their value. |
| `hazards` | list | `[]` | The target's hazard classes of the form. |
| `control` | text | none | A control transfer: `jump`, `branch`, `exit`, or `trap`. |
| `condition` | text | none | The comparison of a `branch`: of its one register operand with zero, `equal`, `not-equal`, `less-than-zero`, `greater-equal-zero`, `less-equal-zero`, or `greater-than-zero`, an ordering as a signed integer; or of its two, `equal`, `not-equal`, `less-than` and `greater-equal` as signed integers, or `less-than-unsigned` and `greater-equal-unsigned`. |
| `delay_slot` | bool | `false` | The next instruction executes before the transfer. |
| `likely` | bool | `false` | A `branch` whose delay slot executes only when it is taken. |
| `privileged` | bool | `false` | The form executes only in a privileged mode. |
| `volatile` | bool | `false` | Every execution is observable: the compiler does not merge, remove, or reorder the form across another effect. |
| `undefines` | list | `[]` | Resources in `writes` that the form does not read and leaves with undefined contents ([Effects](#effects)). |
| `hazard_uses`, `hazard_writes` | list | `[]` | Pipeline facts of resources that the hardware does not interlock ([Effects](#effects)). |
| `latency`, `issue` | integer | `1` | The default costs, from 0 and from 1 to 65535, that `cpu` entries replace. |
| `constraints` | list | `[]` | Relations that operands keep, immediates by value and general registers by number, such as `"pos+size <= 32"` or `"rt-rs > 0"`: a sum of operands and integers compared with an integer by `<=`, `<`, `>=`, `>`, `==`, or `!=`. |
| `builtin` | text or `false` | the mnemonic | The name of the form's built-in, `$::_NAME` ([Machine instruction built-ins](#machine-instruction-built-ins)); `false` gives it none. |
| `alias` | text | none | Another entry, which this one spells under its own mnemonic ([Aliases and macros](#aliases-and-macros)). |
| `macro` | text | none | A macro of the target's assembler that the form expands to. |
| `expands`, `otherwise` | list | `[]` | The instructions that the form expands to. |

Entry names are unique per architecture. Declarative encodings of a mnemonic are tried
in table order among forms of matching operand size: a statement assembles as the first form whose operands it
has and that the current CPU has, and is an error, naming the ISA level,
when the CPU has none of the forms whose operands it has. A file loaded
later can add instructions and forms but cannot replace an entry. The
instructions that the compiler itself emits keep their shipped forms. For
fixed-width targets, the compiler checks their operands and effects after
loading. On x86-64, the shipped assembler tables supply the compiler's
encodings. An entry of another file that adds a form to a selected mnemonic
is an error.

### Operands

The following operand and encoding rules describe fixed-width instructions.
The x86-64 rules are described [below](#x86-64-instructions).

An operand is `NAME:TYPE`. `NAME:TYPE=DEFAULT` makes the operand, and every
operand after it, optional; the default is an integer or the name of an
earlier register operand, whose value it takes. A literal register such as
`$zero` is an operand that a statement spells as that register and that the
encoding does not hold. The operand types are those that the architecture
lists below; another type is an error.

A statement separates its operands with commas. A form takes the statement
when it has at least the form's required operands and at most all of them,
a register where the form has a register operand, and no register where the
form has an immediate. Of several such forms that the CPU has, the
statement assembles as the first whose immediate operands, where their
values are known when it is assembled, hold those values and whose
constraints those values and its registers satisfy; when none does, the
first reports the values that do not fit.

### Encodings

An encoding lists the bits of the instruction word from the most significant
down, in runs of `0` and `1` and in fields:

- `EXPR:WIDTH`, the low `WIDTH` bits of `EXPR`: an operand name, a part of a
  memory operand (`NAME.base`, `NAME.offset`), or a sum of names and
  integers with `+` and `-`, such as `size-1` or `pos+size-1`;
- `NAME[HIGH:LOW]` or `NAME[BIT]`, those bits of an operand's field value,
  or of a memory operand's part (`NAME.offset[8:4]`); and
- `REGISTER:WIDTH`, the number of a register, such as `zero:5`, which counts
  as a register that the instruction uses.

Spaces separate the runs and fields, whose widths add up to the
architecture's instruction width. Each operand appears in a field, a memory
operand with its base and its offset, except a literal register and an
operand or offset whose type has one value. A field holds the low bits of
its value. A field of one operand must tell the operand's field values
apart, as a field as wide as the values in two's complement does, and so
does `-shift:6` for shifts from 0 to 63, which holds 64 minus the shift; the
slices of an operand, or of a part of a memory operand, hold each bit of its
field values once; and a field of several operands must hold their value
when an instruction is assembled. A value that a relocation gives or layout
settles goes into fields of its own in the bits that the architecture names
for the operand's type. Fields cannot overlap.

### Encoders

An operand type gives each value of its operands a field value: a
register's number, the value itself, or what an encoder makes of the value.
The encoders are general, and an architecture's operand types name the ones
they use. A form takes a value only where its encoder encodes it, so the
forms of one mnemonic may divide its values among them.

| Encoder | Values | Field value |
| --- | --- | --- |
| `bitmask` | A value of N bits, 32 or 64, that repeats an element of 2, 4, 8, 16, 32, or 64 bits holding one rotated run of ones; not 0 or all ones. | N:immr:imms in 13 bits: N is 1 for an element of 64 bits, immr the rotation, and imms the element's size and the run's length. |
| `fp8` | A floating value of ±(16 + m)/16 × 2^e, with m from 0 to 15 and e from −3 to 4. | Its sign, exponent, and mantissa in 8 bits. |
| `shifted` | A value of B bits, or one shifted left by S bits. | shift:value in B + 1 bits; unshifted where both apply. |
| `wide` | A value of N bits, 32 or 64, whose set bits lie within one 16-bit piece at a multiple of 16. | hw:imm16: the piece's number and its bits. |
| `scaled` | A multiple of a scale whose quotient lies within a range. | The quotient. |
| `page` | An address. | Its distance in 4 KiB pages from the page of the instruction. |

### Effects

`reads` and `writes` name register operands, registers as
`cc --print-registers` lists them, and other resources: any other name,
such as `memory` or a coprocessor's state. A memory operand's base register
is read. The effect `NAME.base` names that register explicitly, including
in `writes` for a writeback form. A `clobber` attribute ([spec.md](spec.md)) may name a resource that
the entry of a built-in names. A register operand in `keeps` is one that
`writes` names and whose old value can survive the form, such as the
destination of a conditional move or of a load that merges into its
register: its built-in reads it, and the assembler's reordering, as GNU as
does, does not count that as a read.

`undefines` lists resources that the form writes, does not read, and leaves
with undefined contents, as a cache operation does that claims a line for
data to come. An item followed by ` if OPERAND=V|V...` holds only while that
immediate operand has one of those values. Where a form undefines `memory`, a
load after it may give the value that its location had before: the compiler
reuses values that it read or stored before the form, and moves later loads
before it. Accesses before the form stay before it, and later stores stay
after it.

`control` makes the form a control transfer: `jump` transfers
unconditionally, calls included, and `branch` conditionally; `exit` leaves
the function, as a return or a jump through a register does; and `trap` has
no next instruction. The built-in of a control transfer is usable only in a
naked function. A `branch` with a `condition` branches within it. A `jump`
can also leave it when its operand admits external targets. An `exit` or
`trap` form leaves it.

`hazard_uses` and `hazard_writes` list facts `RESOURCE@STAGE`. A form that
writes a resource makes it available at its stage, and a form that uses it
reads it at its stage; a use needs the writer's stage minus the user's stage
minus one instructions after the write. `RESOURCE[OPERAND]@STAGE` names the
resource with an immediate operand's value: `cp0[rd]@7` names `cp0.12` for
`rd` 12. A fact followed by ` if OPERAND=V|V...` applies only while the
operand has one of those values.

A stage can be a number from 0 to 255 or `NAME:DEFAULT`. In the second
form, the architecture CPU's `hazard_stages` supplies the number for
`NAME`, with `DEFAULT` as the fallback. For example, `cp0.10@probe-hi:3`
reads EntryHi at stage 3 unless the CPU assigns another stage to
`probe-hi`. A CPU inherits these settings by name and can replace them
individually. Selecting another tuning CPU leaves them unchanged.

### Aliases and macros

An entry with `alias` names an entry that is not an alias and takes only
`architecture` and `mnemonic`: it spells that entry, with its operands,
encoding, features, effects, and costs, under its own mnemonic.

An entry with `macro` names a macro of the target's assembler, and its
operands suit the macro. An entry with `expands` or `otherwise` lists the
lines it expands to: a mnemonic and operands, each an operand of the entry,
an immediate operand negated (`-value`), or a register (`$zero`). A line
emits the first form of its mnemonic that takes those operands, and may
leave out optional operands. The lines of `expands` apply when every
immediate fits the operand that takes it, and those of `otherwise` apply
otherwise: before them, the assembler loads the entry's one `imm` operand
into the target's scratch register, as wide as the operand of `otherwise`
that the register takes. Macro entries have no encoding and no effects of
their own; their instructions have theirs.

### Costs

`cpu` entries and `cc --print-costs` name instructions by mnemonic, in table
order, aliases aside. The first form of a mnemonic gives its default costs;
a later form cannot state costs.

### Machine instruction built-ins

MIPS built-ins that read or write `hi` or `lo` use the operand named
by their effects. On every path to a built-in read, any intervening use of
that register by compiler-generated code preserves the value visible to the
built-in, including across calls.

Each form gives a machine instruction built-in, named `$::_` and its
mnemonic with `_` for each `.`, as `$::_add_s` for `add.s`, or `$::_NAME`
with `builtin = "NAME"`; an alias gives the forms of the entry that it
spells under its own mnemonic. The built-in's operands are the form's
operands in the order defined by the architecture, omitting literal registers: a
register operand that the form writes is an output, one that it also reads
or keeps, or whose value an omitted operand takes as its default, is both,
and the others are inputs. An input accepts an expression of a type the
register class can carry at the selected width. A zero constant can use a
view that the register model marks as reading zero. An output requires a
writable object. An immediate operand is a constant in the range of its
type that satisfies the form's constraints. A memory operand is an lvalue,
which must be writable where the form writes `memory`. A label operand is
a label of the function unless its type also accepts external entries.
A form of the built-in exists for each feature in `features`, for each
register width that its operand types
take, one width for all of them, with the features those types need, and
for each number of its optional operands. The forms of one built-in may
differ in their operand types and immediate ranges; two that take the same
operands under the same features are an error, unless both are branches
that compare and branch alike, such as forms whose register constraints
choose an encoding, and the first stands for both.

`distinct = [["rt", "rn"], ["rt", "rt2"]]` requires `rt` to differ
from `rn` and `rt2`; it imposes no relation between `rn` and `rt2`.
Each name shall identify a register or memory operand of the instruction.
A group with fewer than two names, a repeated name, or an unknown name is an
error. Assemblers check these relations on physical operands. MIPS
built-ins keep these relations through allocation. A register-number
equality between two fields of the same register type gives one built-in
operand, with the combined effects of both fields. The assembler spelling
repeats that register.

No built-in is given by a macro or an expansion; by a form whose operand
types cannot be built-in operands; by a fixed-width `jump` or `branch` without a label
operand, with effects other than reading the registers it compares or
writing a link register on a direct jump to an entry, or, for
a `branch`, without a `condition`; by a form for a target whose allocator cannot accept its register-number
constraints; or by a form with
`builtin = false`. Built-in lookup omits the names of those forms.
A fixed-width branch built-in compares and transfers control to its label. An
integer comparison may lower to other branch instructions. A form with
`fcc-true`, `fcc-false`, `fpr-bit-zero`, `fpr-bit-nonzero`, `overflow`,
or `no-overflow` uses the encoding of its instruction. Register constraints
of equivalent branch encodings select the encoding after allocation. Calling a name that no form gives is an
error that says why, and so is `builtin = "NAME"` on such a form.
`cc --print-instructions` lists each form's built-in or why it has none.

### x86-64 instructions

x86-64 instruction operands are listed in Intel order, destination first.
Intel assembler syntax uses that order and AT&T syntax reverses it.
Built-ins use Intel order in either case. Each operand is a named
`NAME:TYPE` with no default. The types have these spellings.

| Type | Assembler operand | As a built-in operand |
| --- | --- | --- |
| `gpr8`, `gpr16`, `gpr32`, `gpr64` | A general register of that width. | A register of that width. |
| `xmm`, `ymm`, `zmm`, `k`, `st` | A SIMD, opmask, or x87 stack register. | A register of that class and width. |
| `al`, `ax`, `eax`, `rax`, `cl`, `dx`, `st0`, `xmm0` | The specified register. | A register operand bound to that physical register. |
| `mem`, `memN` | A memory operand, of any width or of width `N`, one of 8, 16, 32, 48, 64, 80, 128, 256, and 512 bits. | A memory lvalue of that width, or of any width for `mem`. |
| `rm8`, `rm16`, `rm32`, `rm64` | A general register or memory of the given width. | Either operand. |
| `xm8`, `xm16`, `xm32`, `xm64`, `xm128`, `ym64`, `ym128`, `ym256`, `zm128`, `zm256`, `zm512`, `km8`, `km16`, `km32`, `km64` | An XMM, YMM, ZMM, or opmask register, respectively, or memory of the named width. | Either operand. |
| `i8`, `i16`, `i32`, `i64` | An immediate field of that width. An assembler constant may be written using the corresponding signed or unsigned range. | An unsigned immediate of that width. |
| `s8`, `s32` | An immediate field sign-extended from that width. For `s8`, a constant can also spell that signed byte as its sign extension to a `size` of 16 or 32 bits. | A signed immediate of that width. |
| `one`, `three` | The constant 1 or 3, implied by the opcode. | The same constant. |
| `rel8`, `rel32` | A target of a short or near relative branch. | A label in the same function. |
| `r32m16` | A 32-bit general register or 16-bit memory. | Either operand. |
| `moffs` | An absolute offset. | None. |
| `vsibx`, `vsiby`, `vsibz` | VEX or EVEX memory indexed by an XMM, YMM, or ZMM register, respectively. A ZMM index requires EVEX. | None. |
| `mm`, `mm-mem32`, `mm-mem64`, `seg`, `control`, `debug`, `es`, `cs`, `ss`, `ds`, `fs`, `gs` | An MMX register, an MMX register or memory of the given width, a segment or system register, or the named segment register. | None. |

A register type can end in `@REGISTER` to bind its physical storage.
A declarative encoding with such a binding must use a fixed register
from the table. A register type ending in `*` prints an indirect-register
operand in AT&T syntax. Replace `mem` with `atomic` to admit an atomic
lvalue. A memory-only type can end in `@in`, `@out`, or `@inout` to
give the built-in operand a role independently of the instruction's
implicit memory effects.

An entry with `encoding = "forms"` uses the encodings for its assembly
mnemonic in the instruction table. Its named operands describe the
built-in interface and may span several assembler alternatives. These entries also accept `reg64`,
`reg128`, `reg256`, and `reg512` for registers of the given width in
any class, `s16` for a signed 16-bit immediate, and
`REGISTER-TYPE+IMMEDIATE-TYPE` for a register or immediate.
`patch64(TYPE,...)` admits a patch value of the listed 64-bit source types.
A selected cost key may use `"forms"` with `builtin = false` and no operands.

An assembler-only family uses a `forms` list. Each row gives the
mnemonic, its operand types in Intel order, a colon, and the same encoding
as an individual entry. A zero-operand row starts with the mnemonic and colon. Fixed operands such as `cl`, `dx`, and the accumulator can be
explicit in the syntax while occupying no encoding field. The memory
types `source-index` and `dest-index` specify the implicit string
source and destination addresses at the current address size. A `tmm` operand selects tile register 0 through 7.
A `sibmem` operand requires a SIB byte and excludes RIP-relative addressing.
A `target64` operand emits an absolute 64-bit immediate or symbol address.
AT&T syntax takes an immediate. Intel syntax also accepts a bare target label.

```text
instruction "example.branches" {
    architecture = "x86-64";
    forms = [
        "jumpzero rel8 : legacy one 74 d near=0f84",
        "jumpnonzero rel8 : legacy one 75 d near=0f85"
    ];
}
```

The assembler tries the exact spelling and then applicable size suffixes.
Encodings of a spelling have declaration and list order. Among eligible
forms matching the inferred size, the first has priority. A VEX form
may specify a shorter register encoding as described below. Family
rows contribute only to assembler lookup. A separate signature can
expose a built-in and costs for the same mnemonic. The instruction and
cost listings describe those interfaces. User models may define new
mnemonics and built-ins. Shipped assembler spellings, their suffix forms
and the instructions selected by the backend are reserved.

A declarative encoding for a new mnemonic has four space-separated fields
followed by optional modifiers.

```text
instruction "swapword" {
    architecture = "x86-64";
    operands = ["value:gpr64"];
    encoding = "legacy 0f c8 o w";
    reads = ["value"];
    writes = ["value"];
    latency = 3;
}
```

This defines `swapword %r9` (Intel syntax `swapword r9`) as
`49 0f c9` and makes `$::_swapword(value)` available in a naked function.
A built-in requires an encoding usable in 64-bit AT&T assembly.
A declaratively encoded mnemonic uses its declared spelling. AT&T
permits a size suffix for a form with `size=`, or a vector-length
suffix for a form with `vector-suffix`.
Its encoding can be reused by an `alias` unless it requires the
`lock` built-in prefix. Assembler matching and encoding use the
same operand and field rules as the shipped forms.

- **Space** is `legacy`, `vex`, or `evex`. **Map** is `one`, `0f`,
  `0f38`, `0f3a`, `4`, `5`, `6`, or `7`. The `one` map takes legacy encodings.
  Map `4` takes extended EVEX APX encodings. Maps `5` and `6` take EVEX encodings. Map `7` takes
  VEX and EVEX encodings. The map supplies legacy
  escape bytes or the VEX or EVEX map field.
- **Opcode** is one two-digit hexadecimal byte. Layout `o` adds the
  register number's low three bits to its opcode, which must end in
  three zero bits. `modrm=HH` adds a fixed ModRM byte on a legacy
  layout `none`. An x87 stack register of type `st` adds its index
  to that byte.
- **Layout** assigns operands to fields. The remaining operands are
  immediates in operand order. Their types select the number of
  little-endian bytes, including fields sign-extended by the hardware.

| Layout | Field assignment in operand order |
| --- | --- |
| `none` | No variable register or memory fields. |
| `o` | Register in the opcode's low bits. An accumulator operand can be present for an exchange form. |
| `m` | ModRM.r/m, with ModRM.reg set by `digit=0` through `digit=7`. |
| `im` | A trailing immediate field named as operand 0 and ModRM.r/m as operand 1, with ModRM.reg set by `digit`. |
| `rm`, `mr` | ModRM.reg then ModRM.r/m, or the reverse. |
| `rvm`, `rmv`, `mvr`, `vrm`, `vmr`, `mrv` | ModRM.reg (`r`), VEX or EVEX.vvvv (`v`), and ModRM.r/m (`m`), in the named order. |
| `vm` | VEX or EVEX.vvvv and ModRM.r/m, with ModRM.reg set by `digit`. |
| `rvmr` | VEX `rvm` with a fourth register in bits 7:4 of a trailing byte. |
| `a` | Fixed accumulator and `moffs`, in either order. |
| `d` | One relative target and a legacy opcode in map `one`. |

The ModRM.r/m field takes a register or an effective address. The
assembler derives ModRM.mod, SIB scale, index and base, displacement fields,
and address-size and segment prefixes from the address. RIP-relative
fixups account for trailing immediate bytes. The assembler derives R
from ModRM.reg, B from ModRM.r/m, the SIB base or the opcode register, and
X from the SIB index. For EVEX it also derives the fifth register bits of
ModRM.reg, a register ModRM.r/m, and vvvv. VEX and EVEX use the inverted
register fields. When the map is `0f` and W, X, and B are zero, VEX uses
two bytes unless the statement requests a three-byte prefix. Unused
extension fields take their default values.

| Encoding modifier | Meaning |
| --- | --- |
| `pp=66`, `pp=f2`, `pp=f3` | Mandatory legacy prefix byte or VEX or EVEX prefix field. The default has no mandatory prefix. |
| `w` | Set REX.W, VEX.W, or EVEX.W. |
| `operand16`, `operand32` | Emit a legacy operand-size override outside or inside 16-bit code, respectively. |
| `size=8`, `size=16`, `size=32`, `size=64` | Operand width used by layouts that depend on it, including near branch displacement selection with `d`. |
| `l256`, `l512` | Set the vector length to 256 or 512 bits. The default length field is zero. VEX takes at most 256 bits. |
| `mask`, `zero` | Allow an EVEX writemask on the destination, and also allow zeroing with `zero`. |
| `mask-required` | Require a nonzero EVEX writemask. The form also needs `mask`. |
| `distinct-vsib` | Warn when a gather destination and its vector index have the same register number. |
| `vector-suffix` | Allow AT&T `x`, `y`, or `z` to specify 128, 256, or 512 encoded vector bits. |
| `att-default32` | When AT&T gives neither a size suffix nor an operand width, use the 32-bit form. |
| `broadcast16`, `broadcast32`, `broadcast64` | Allow EVEX memory broadcast at the given element width. The count is the memory operand's unbroadcast width divided by the element width. |
| `rounding`, `sae` | Allow EVEX embedded rounding or suppression of all exceptions. |
| `tuple=TYPE` | Select EVEX compressed displacement scaling. Types are `full`, `half`, `quarter`, `full-mem`, `scalar`, `fixed`, `tuple2`, `tuple4`, `tuple8`, `half-mem`, `quarter-mem`, `eighth-mem`, `mem128`, and `dup`. |
| `element8`, `element16`, `element32`, `element64` | Element width for the EVEX tuple. The default is 32 bits unless the broadcast specifies another width. |
| `lock` | Allow the legacy LOCK prefix on a memory form. |
| `legacy-mode`, `long-mode` | Restrict a form to 16- and 32-bit code or to 64-bit code. |
| `address-count` | Key a legacy branch's counter width to the address size. |
| `att-only`, `intel-only` | Restrict a form to the named assembly syntax. |

| Additional encoding modifier | Meaning |
| --- | --- |
| `default-size`, `long-default32` | For an unsized operand, select the form at the statement's operand width or the mode width. With `long-default32`, the default in 64-bit mode is 32. |
| `near=HH`, `near=0fHH` | Near alternative for a short `d` branch. Layout chooses the short opcode when the displacement fits and otherwise uses this opcode with a 16- or 32-bit displacement. |
| `commute` | For VEX `rvm`, swap the two register sources when that permits two-byte VEX. |
| `reverse`, `reverse-only` | For a VEX register copy, try the same family's matching store direction for two-byte VEX. A `reverse-only` store participates in that choice or in explicit `{store}` selection. |
| `apx=rex2`, `apx=promoted`, `apx=ndd`, `apx=conditional`, `apx=push2`, `apx=pop2` | Require APX-F in long mode. Select mandatory REX2, extended EVEX, its new-data-destination or conditional form, or paired stack operands. Each row specifies its own map, opcode and operands. |
| `apx=evex`, `apx=zu` | Require APX-F and extended EVEX even with low registers. The zero-upper form sets ND without a vvvv destination. |
| `nf`, `nf=1`, `cc=N` | Allow `{nf}` on a promoted, NDD or zero-upper form. With `nf=1` the encoding sets the NF bit unconditionally. A conditional form requires a condition field from 0 through 15 and accepts `{dfv=...}` for its default flag values. |
| `requires=FEATURE`, `no-rex2` | Require the named feature for this row, or exclude REX2 for this opcode. |
| `exclude-eax-pair` | Exclude the EAX/EAX accumulator exchange from the short `o` encoding. |

With register operands, `{load}` prefers the direction with the destination in
ModRM.reg and `{store}` prefers the direction with it in ModRM.r/m.
A single matching direction remains available with either prefix.

Every instruction, including its prefixes, must fit in 15 bytes.
Zeroing requires a register destination with a nonzero writemask.
In Intel order, an explicit rounding or SAE operand follows the vector
operands and precedes trailing immediates and general-register sources.
AT&T syntax reverses this order. Bare `{sae}` requires `sae`.

An ELF symbolic disp32 is unsigned with 32-bit addressing and signed with
64-bit addressing. An eligible GOTPCREL load, arithmetic operation, test,
or indirect branch uses the relaxation relocation for its actual prefix.
Other GOT references retain GOTPCREL.

Let `L` be the vector length in bytes, 16 by default, and `E` the
element width in bytes. An EVEX tuple defines the scale of a signed
one-byte displacement. An offset that is a multiple of the scale and
whose quotient fits in a signed byte can use the one-byte field.
Other offsets take the ordinary displacement form.

| Tuple | Displacement scale |
| --- | --- |
| omitted | 1 |
| `full`, `half`, `quarter` | `L`, `L/2`, or `L/4`, respectively, and `E` with a broadcast. |
| `full-mem`, `dup` | `L` |
| `half-mem`, `quarter-mem`, `eighth-mem` | `L/2`, `L/4`, `L/8`, respectively. |
| `scalar` | `E` |
| `fixed` | 8 for `element64`, otherwise 4. |
| `tuple2`, `tuple4` | 8 or 16, respectively, doubled when W is set. |
| `tuple8`, `mem128` | 32 or 16, respectively. |

| x86-64 entry property | Meaning |
| --- | --- |
| `requires` | List of features that must all be enabled, in addition to one of `features` when that list is nonempty. `excludes` rules out any of the listed features. The assembler uses these properties when matching declarative encodings. |
| `stack_delta`, `x87_stack_delta` | Signed changes in stack-pointer bytes and in x87 stack depth, respectively. Both default to zero. |
| `x87_stack_reset` | Boolean. The instruction empties the ordered x87 stack. |
| `lock` | Boolean. The built-in emits the LOCK prefix. CPU costs for a form with this property use the prefixed mnemonic, such as `lock xaddq`. |
| `mask`, `zeroing` | Name a `k` operand to print as the destination's mask and optionally set `zeroing = true`. The mask operand is counted by the built-in and omitted from the encoding's operand list. |
| `broadcast`, `broadcast_count` | Name the memory operand to print with `{1toN}` and specify its count `N`. The built-in takes an element-width lvalue. |
| `rounding` | The built-in prints `rn-sae`, `rd-sae`, `ru-sae`, `rz-sae`, or `sae` as an EVEX decorator. |

x86-64 control built-ins use the declared instruction, including when
they branch on flags. A jump or branch built-in takes a single label,
or, for an indirect jump, a single indirect register operand. Fixed-word
field expressions, optional operands, operand-number constraints,
`condition`, delay slots, hazards and macro expansions are for the
architectures that define them below.

### MIPS instructions

A pure integer form can declare `operation = "add"`, `subtract`, `and`,
`or`, `xor`, `shift-left`, `shift-right`, or `shift-right-signed`.
The form takes an output register, an input register, and a second input
register or immediate. Its register operands have the same value width.
The operation uses that width, addition and subtraction wrap, and shifts
reduce their count modulo the width. `shift-right-signed` extends the sign
bit. Managed integer calls to the built-in can fold or combine this
operation with the same arithmetic elsewhere in the function.

The `pipe0` and `pipe1` hazard classes name the logical issue pipe on
the Emotion Engine. A wide operation enters through pipe 0 even when it
uses both integer execution pipelines.

Standard MIPS instructions have 32 bits. The operand types:

| Type | Assembler operand | Field value | As a built-in operand |
| --- | --- | --- | --- |
| `gpr`, `gpr32`, `gpr64` | A general register, such as `$4` or `$a0`. | Its number. | A general register of 32 or 64 bits, 32 bits, or 64 bits; 64 bits need `mips3`. |
| `gpr128`, `gpr128b`, `gpr128h`, `gpr128w`, `gpr128d` | A general register. | Its number. | A 128-bit vector with `mmi`. The suffix describes byte, halfword, word or doubleword lanes. The register holds the bits of any such vector. |
| `fpr32`, `fpr64` | `$f0` to `$f31`. An odd register holds a 32-bit value only where odd single-precision registers exist, and a 64-bit value only with 64-bit FPRs. | Its number. | A floating register of 32 or 64 bits; needs `hard-float`, and for 64 bits not `single-float`. |
| `cpr`, `cpr64` | As `fpr32` and `fpr64`, or a coprocessor register `$0` to `$31`, which counts in no register mask and no hazard. | Its number. | As `fpr32` and `fpr64`. |
| `fcc` | `$fcc0` to `$fcc7`. | Its number. | An integer constant from 0 to 7. It needs `hard-float`. |
| `cp2`, `cp2c` | A data or control register `$0` through `$31`, or a name from the architecture CPU. | Its number. | An integer constant from 0 to 31. |
| `cp0`, `hwr`, `fcr` | A coprocessor 0 register `$0` to `$31`; a hardware register of `rdhwr` `$0` to `$31`; an FPU control register `$0` to `$31` or `$f0` to `$f31`. | Its number. | A constant written in register syntax; `fcr` needs `hard-float`. |
| `vf`, `vi`, `vic` | VU0 floating, integer or control register. | Register number. | Constant from 0 to 31, or 0 to 15 for `vi`. |
| `rspv` | An RSP vector register. | Its five-bit number. | A vector of eight halfwords. |
| `rspgroup` | An RSP register in a group of eight. | Its five-bit number. | The first of eight consecutive, aligned vector objects in DMEM for `ltv` or `stv`. |
| `rspcp0`, `rspflag` | RSP control register. | Its number. | A constant in 0 to 15 or 0 to 2 respectively. |
| `vudest` | Destination suffix on a VU0 mnemonic. | Four bits from X (high) to W (low). | First operand, a constant from 0 to 15. |
| `vlane` | A single component after a `vf` register. | Two bits. | Following operand, a constant from 0 (X) to 3 (W). |
| `vs`, `vp`, `vt`, `vq` | VFPU scalar, pair, triple, quad. | Encoded register number. | Integer constant, 0–63 for quads and 0–127 otherwise. |
| `vmp`, `vmt`, `vmq` | VFPU matrix of order 2, 3 or 4. Replace `m` with `e` for a transposed source field. | As for vectors, with bit 5 inverted for a transposed field. | Encoded number, including that inversion. |
| `vcond`, `vconstant`, `vcontrol` | VFPU condition, constant, control register. | Four, five, seven bits. Control numbers 128–255 also spell 0–127 in assembly. | Integer constant of the field width. |
| `vpfx`, `vpfxd`, `vrotation`, `vhalf` | Input prefix, output prefix, rotation list or binary16 immediate. | 24, 24, 5 or 16 bits. | Encoded bits. |
| `vmem`, `vmem32`, `vmem128` | `offset(base)`, signed 16-bit byte displacement, multiple of four (sixteen for `vmem128`). | Base number and signed 14-bit word offset. | Lvalue of any, 32 or 128 bits at a computed base. |
| `dspacc` | `$ac0` to `$ac3`. | Its number. | An integer constant from 0 to 3. |
| `uimmN`, `simmN` | An unsigned or signed integer of `N` bits, from 1 to 32. | The value. | A constant of `N` bits. |
| `LOW..HIGH` | An integer from `LOW` to `HIGH`. | The value. | A constant. |
| `imm` | An integer of up to 64 bits. | Macros only. | None. |
| `mem`, `mem8`, `mem16`, `mem32`, `mem64`, `mem128` | `offset(base)`, `(base)`, or an absolute `offset`, whose base is `$zero`; the offset is signed 16 bits. | Parts `.base` and `.offset`. | An lvalue of any width, or of that width. |
| `mem_simmK`, `memN_simmK` | As `mem` and `memN`, with a signed offset of `K` bits, from 1 to 16, that takes no relocation operator. | Parts `.base` and `.offset`. | As `mem` and `memN`. |
| `mem_base`, `memN_base` | A base register in parentheses. | Part `.base`. | An lvalue at the base address. |
| `mem_index`, `memN_index` | An indexed address `$index($base)`. | The register numbers in parts `.base` and `.offset`. | None. |
| `branch` | A label reached PC-relative in 16 bits. | The relocated value. | A label of the function. |
| `jump` | A target in the current 256 MB region in 26 bits. | The relocated value. | A function designator, a global label, or a label of the function. |
| `branch21`, `branch26` | A label, reached PC-relative in 21 or 26 bits, as a `branch` counting words from the next instruction. | The relocated value. | A label of the function. |
| `pcrel19s2`, `pcrel18s3` | A label, or a byte offset that is a multiple of 4 or 8, reached from the instruction in 19 bits of words or 18 bits of doublewords; the doubleword's counts from the instruction's doubleword. | The relocated value, or the offset in words or doublewords. | A label of the enclosing function. |

`simm16`, `uimm16`, and memory offsets also take `%hi`, `%lo`, `%gp_rel`,
`%higher`, and `%highest` and values that only layout settles; their field
is bits 15-0, that of a `branch` too, that of a `jump` bits 25-0, and those
of `branch21`, `branch26`, `pcrel19s2`, and `pcrel18s3` their low bits.

A condition `fcc-true` or `fcc-false` reads one condition resource, named
in `reads`. An immediate selects the condition code, or code zero if
omitted. For COP1 use `fcsr` and an `fcc` operand, for the VFPU use
`vcc` and a three-bit selector. VU0 uses `vu-condition` without a selector.
`fpr-bit-zero` and `fpr-bit-nonzero` test bit zero of a floating register.
`overflow` and `no-overflow` test the signed addition of the two integer
register operands for overflow. A likely branch annuls its delay slot
when the branch is untaken.

To describe a coprocessor, derive a CPU from the host CPU. MIPS looks
up an immediate by type and lower-case spelling. A CP2 name may have
a leading `$`. Give each operation an instruction entry with a fixed
opcode and fields for the variable operands. Use `reads` and `writes`
to name the same state resource on the operations and transfers,
`volatile` for observable effects, and `latency` for the result cost.

This example adds a command to a model of an R3000 system.

```text
cpu "geometry" {
    architecture = "mips";
    inherits = "r3000";
    operand_names = ["cp2.vertex=4", "cp2c.scale=4"];
    hazard_stages = ["cp2-write=4"];
}
instruction "project" {
    architecture = "mips";
    operands = ["axis:uimm2"];
    encoding = "0100101 00000000 00000000 0000000 axis:2";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazard_uses = ["cp2-input@1"];
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    latency = 6;
}
```

With `--model=geometry.xm -target mipsel-unknown-elf -march=geometry`,
`mtc2 $4,vertex` writes data register 4 and `ctc2 $5,scale` writes
control register 4. The transfers write `cp2-input` at the CPU's
`cp2-write` stage. Stage 4 for the write and stage 1 for the command
require two intervening instructions. The compiler supplies them for
`$::_mtc2(x,"vertex"); $::_project(3);`. An interlocked result needs only its
latency. The instruction entry applies to all MIPS CPUs in the loaded
model unless its `features` or `excludes` restrict it.

In `.set reorder` code `coprocessor-command` requires two instructions
after an uninterlocked coprocessor move or load. Other hazard classes
follow GNU as.

For the VFPU, a hazard use of `vcc` marks a control read that needs a
VFPU instruction between it and the preceding comparison. For example,
`hazard_uses = ["vcc@1 if c=3"]` applies to control register 3 alone.
The compiler issues `vnop` before such a read.

`load`: a load's register is ready one instruction late without
`load-interlocks`. `coprocessor-load`: so is a loaded coprocessor register.
`from-coprocessor` and `to-coprocessor`: so is the destination of a transfer
to or from a coprocessor without `fpu-transfer-interlocks`, or for
coprocessor 0 `load-interlocks`. `coprocessor`: a coprocessor instruction
that waits one instruction after such a transfer that writes no FPR.
`condition-read` and `condition-write`: the coprocessor condition, which a
reader uses two instructions after a transfer that writes it and one after a
compare without `fpu-compare-interlocks`. `no-delay-slot`: never moved into
a delay slot. Without `hilo-interlocks`, a write of `hi` or `lo` follows a
read of it by two instructions. The resource `cp0` marks a coprocessor 0
instruction. A `branch` without a delay slot, a Release 6 compact branch,
has a forbidden slot: in `.set reorder` code a `nop` follows it before a
control transfer, data, an alignment, and the end of the input, and an
instruction in it does not move into a later delay slot.

The shipped `dext` and `dins` also spell `dextm` and `dextu`, and `dinsm`
and `dinsu`, so that a field that ends or starts above bit 31 assembles as
the instruction that takes it, as in GNU as. The forms that Release 6
removes or re-encodes exclude `mips32r6` and `mips64r6`, and its own forms
need them. The macros `li` and `dli` take
a register and an `imm` operand and expand to the table's `addiu`, `ori`,
`lui`, `dsll`, and `dsrl32` as GNU as expands 32- and 64-bit constants. The
scratch register of `otherwise` is `$at`, which a macro under `.set noat`
cannot use. Under `.set nomacro` a statement that expands to several
instructions draws a warning.

This user model adds a coprocessor 2 instruction that `as` assembles, and
that code calls as `$::_vmix(d, a, b)`:

```text
instruction "vmix" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "010010 1 0000 rs:5 rt:5 rd:5 000000";
    reads = ["rs", "rt", "cop2"];
    writes = ["rd"];
    volatile = true;
    latency = 4;
}
```

#### Compressed MIPS instructions

An instruction with `isa_mode = "mips16"` or `isa_mode = "micromips"`
is available in that assembly mode. It uses the same instruction entries,
features, exclusions, and bit slices as standard MIPS. Compressed forms
are assembler forms. They have no machine instruction built-ins or CPU
cost entries. The encoding has 16 or 32 bits. A 32-bit encoding emits
its most significant halfword first, with each halfword in the target
byte order. `extend = true` marks a 32-bit MIPS16 form with the five-bit
`11110` prefix. Its bit slices place the operand bits in both halfwords.
`gp64 = true` requires 64-bit general registers. `delay_slot_size`
can be `"short"` (16 bits), `"long"` (32 bits), or `"either"`.
Omitting it gives no delay slot.

A compressed operand has a name and a type. An encoding field names an
operand or memory operand part, in full or by bit slice, or uses an
integer expression over the encoded values. Operands with fixed values
omit their fields. Assembly constraints use register numbers and the
values before immediate encoding. A memory type `mem(BASE,OFFSET)` takes
`offset(base)` or `(base)`. The encoding names those fields as `.offset`
and `.base`.

| Type | Assembler operand and field value |
| --- | --- |
| `gpr`, `nonzero`, `split_gpr` | A general register. `nonzero` excludes register zero. The field value is the register number, also when slices split it. |
| `tied_gpr` | A general register constrained to equal another GPR operand, with no separate field. |
| `fcc` | An FP condition code written `$fcc0` through `$fcc7`. |
| `fpr`, `fpr64`, `cp0`, `cp1`, `cp2` | A floating-point or coprocessor register. `fpr64` requires an even register when the FPRs are 32 bits. |
| `compact`, `store`, `move_source` | The encoded index in register sets (16, 17, 2–7), (0, 17, 2–7), and (0, 17, 2, 3, 16, 18, 19, 20), respectively. |
| `pair_first`, `pair_second` | The first two operands of a microMIPS move pair. The first holds the index of the ordered pair in the ISA's move-pair map. |
| `zero`, `sp`, `gp`, `ra`, `pc` | One fixed register, with no field. |
| `uN`, `sN` | An unsigned or signed N-bit immediate. A suffix `x2`, `x4`, or `x8` divides the byte value by that scale before encoding and requires exact divisibility. |
| `onebasedN`, `lengthN` | A value from 1 through 2 to the power N. `onebasedN` subtracts one before encoding. A `lengthN` field uses an expression over the length, such as `size-1:5`. |
| `mem(gpr,index5)`, `mem(gpr,u0)` | An indexed address `$index($base)` or a base-only address `($base)`. The index occupies `.offset` as a register number. |
| `shift3`, `microshift3` | The shift counts 1 through 8, with 8 encoded as zero. |
| `microbyte4`, `microli7`, `microand4`, `microadd3`, `microstack9x4` | The immediate maps of the microMIPS short forms. The first two encode −1 as all ones. The others encode the ISA's AND mask, add, and stack-adjustment sets. |
| `branchNx2`, `pcaddrNx4`, `pcaddrNx8`, `pcrelNx4`, `pcrelNx8` | PC-relative operands. The encoding uses the ISA's field positions and PC base for the operand. |
| `jump26x2`, `jump26x4`, `exchange26x4` | A direct target with the specified scaling. An exchange changes instruction mode. |
| `save7`, `save18`, `restore7`, `restore18` | A MIPS16e frame size and register list. The 18-bit field uses the EXTEND prefix. |
| `reglist2`, `reglist5` | The register list of a 16-bit or 32-bit microMIPS load or store multiple, followed by its memory operand. |

This model adds an assembler spelling for a short microMIPS word load
from the stack pointer.

```text
instruction "stack_word" {
    architecture = "mips";
    isa_mode = "micromips";
    operands = ["rt:gpr", "address:mem(sp,u5x4)"];
    excludes = ["mips32r6", "mips64r6"];
    encoding = "010010 rt:5 address.offset:5";
}
```

### AArch64 instructions

AArch64 instructions are A64 words of 32 bits. An immediate may be written
with or without `#`. The operand types:

| Type | Assembler operand | Field value | As a built-in operand |
| --- | --- | --- | --- |
| `x`, `w` | A general register: `x0` to `x30` or `xzr`, and `w0` to `w30` or `wzr`; `fp` and `lr` name `x29` and `x30`. | Its number, 31 for the zero register. | A general register of 64 or 32 bits. |
| `x_pair_even`, `w_pair_even` | An even general register starting a pair. | Its number. | None. |
| `x_pair_next`, `w_pair_next` | The successor of the preceding pair's first register. | An implied operand with no encoding field. | None. |
| `xsp`, `wsp` | `x0` to `x30` or `sp`, and `w0` to `w30` or `wsp`. | Its number, 31 for `sp`. | None. |
| `b`, `h`, `s`, `d`, `q` | A view of a SIMD and floating-point register, such as `d0` to `d31`. | Its number. | A floating register of 8, 16, 32, 64, or 128 bits; needs `fp`. |
| `v8b`, `v16b`, `v4h`, `v8h`, `v2s`, `v4s`, `v1d`, `v2d`, `v2h` | A vector register with that arrangement, such as `v0.4s` for `v4s`. | Its number. | None. |
| `lane_b`, `lane_h`, `lane_s`, `lane_d` | A lane of a vector register, such as `v0.s[1]`, of an index below 16, 8, 4, or 2. | The index times 32 plus the register's number, whose slices place the register (`rn[4:0]`) and the index (`rn[6:5]` for `lane_s`). | None. |
| `lane_h_low`, `lane_h2_low`, `lane_h4_low` | A halfword lane in `v0` through `v15` with an index below 8, 2, or 4. | The index times 16 plus the register's number. | None. |
| `lane_4b`, `lane_2h`, `lane_s2` | A four-byte or two-halfword group with an index below 4, or a word group with an index below 2. | The index times 32 plus the register's number. | None. |
| `list_v8b` to `list_v2d`, `list_lane_b` to `list_lane_d` | A list of vectors or lanes of that arrangement, with an optional `_2`, `_3`, or `_4` suffix on the type for a list of that many consecutive registers. | The first register's number, plus the index times 32 for lane lists. | None. |
| `rotation90` | An angle of 0, 90, 180, or 270 degrees. | The angle divided by 90. | None. |
| `uimmN`, `simmN`, `LOW..HIGH` | An integer, as for MIPS. | The value. | A constant. |
| `bitmask32`, `bitmask64` | An integer that `bitmask` encodes for 32 or 64 bits; a 32-bit one may be written signed or unsigned. | `bitmask`, without N for 32 bits: 12 and 13 bits. | None. |
| `fp8` | A floating constant or an integer, such as `#-1.5`. | `fp8`. | None. |
| `fzero` | `#0.0` or `#0`. | None. | None. |
| `uimm12_lsl12` | An integer that `shifted` encodes with 12 bits and a shift of 12, or `#IMM, lsl #12`. | sh:imm12. | None. |
| `uimm12_lsl12_neg` | A negative integer whose negation `uimm12_lsl12` takes. | That of the negation. | None. |
| `movw32`, `movw64` | `#IMM` of 16 bits and an optional `lsl #16`, `#32`, or `#48`, the larger shifts for 64 bits only. | hw:imm16 in 17 and 18 bits. | None. |
| `wide32`, `wide64` | An integer that `wide` encodes for 32 or 64 bits. | `wide`. | None. |
| `wide32_inverted`, `wide64_inverted` | An integer whose complement `wide` encodes. | `wide` of the complement. | None. |
| `shift32`, `shift64` | `lsl`, `lsr`, or `asr` and an amount below 32 or 64, such as `lsl #3`. | type:amount in 8 bits, `lsl` 0, `lsr` 1, `asr` 2. | None. |
| `shift32_ror`, `shift64_ror` | As `shift32` and `shift64`, or `ror` (3). | type:amount. | None. |
| `extend32` | `uxtb`, `uxth`, `uxtw`, `uxtx`, `sxtb`, `sxth`, `sxtw`, or `sxtx`, or `lsl` for `uxtw`, and an optional amount from 0 to 4. | option:amount in 6 bits. | None. |
| `extend64_w`, `extend64_x` | As `extend32`: `uxtb` to `sxtw` but `uxtx` and `sxtx`; and `uxtx`, `sxtx`, or `lsl` for `uxtx`. | option:amount. | None. |
| `cond`, `cond_inverted` | A condition: `eq`, `ne`, `cs` or `hs`, `cc` or `lo`, `mi`, `pl`, `vs`, `vc`, `hi`, `ls`, `ge`, `lt`, `gt`, `le`, `al`, or `nv`; not `al` or `nv` for `cond_inverted`. | Its number, or for `cond_inverted` that of the opposite condition. | None. |
| `sys_cr` | `c0` through `c15` in `sys` or `sysl`. | The number. | None. |
| `kw_NAME` | The keyword `NAME`, matched without regard to case. | An implied operand with no encoding field. | None. |
| `sysreg` | A system register by name, such as `tpidr_el0`, or as `sOP0_OP1_cN_cM_OP2`. | op0:op1:CRn:CRm:op2 in 16 bits. | A constant from 0x8000 through 0xffff. |
| `pstate` | A PSTATE field of `msr`: `spsel`, `daifset`, `daifclr`, `uao`, `pan`, `dit`, `ssbs`, or `tco`. | op1:op2 in 6 bits. | None. |
| `barrier` | `sy`, `st`, `ld`, `ish`, `ishst`, `ishld`, `nsh`, `nshst`, `nshld`, `osh`, `oshst`, `oshld`, or an integer from 0 to 15. | CRm. | None. |
| `prfop` | A prefetch operation from `pldl1keep` to `pstslcstrm`, or an integer from 0 to 31. | type:target:policy. | None. |
| `mem` | `[BASE]` or `[BASE, #0]`; every base is `x0` to `x30` or `sp`. | Part `.base`. | None. |
| `mem8` to `mem128` | `[BASE]` or `[BASE, OFFSET]`, a multiple of the access size of that many bits from 0 to 4095 times it. | Parts `.base` and `.offset`, `scaled` in 12 bits. | None. |
| `mem_base` | `[BASE]`. | Part `.base`. | None. |
| `mem_post_structN` | `[BASE], Xm` with `x0` to `x30`, or `[BASE], #N` with the transfer size in bytes. | Parts `.base` and `.offset`, 31 for the immediate. | None. |
| `mem_auth`, `mem_auth_pre` | `[BASE, OFFSET]` or `[BASE, OFFSET]!` with an offset of −4096 through 4088 in multiples of 8 bytes. An omitted offset is zero. | Parts `.base` and `.offset`, scaled in 10 bits. | None. |
| `mem_simm9` | `[BASE]` or `[BASE, OFFSET]`, from −256 to 255. | Parts `.base` and `.offset`. | None. |
| `mem_pre`, `mem_post` | `[BASE, OFFSET]!` and `[BASE], OFFSET`, from −256 to 255. | Parts `.base` and `.offset`. | None. |
| `mem8_reg` to `mem128_reg` | `[BASE, Xm{, lsl #A}]`, `[BASE, Xm, sxtx {#A}]`, or `[BASE, Wm, uxtw` or `sxtw {#A}]`, the shift A 0 or the access size's logarithm (only 0 for bytes). | Parts `.base` and `.offset`, Rm:option:S in 9 bits. | None. |
| `pair32`, `pair64`, `pair128` | `[BASE]` or `[BASE, OFFSET]`, a multiple of 4, 8, or 16 bytes from −64 to 63 times it. | Parts `.base` and `.offset`, `scaled` in 7 bits. | None. |
| `pairN_pre`, `pairN_post` | As `pairN`, as `[BASE, OFFSET]!` and `[BASE], OFFSET`. | As `pairN`. | None. |
| `branch26`, `call26`, `branch19`, `branch14`, `literal19` | A label, or an offset from the instruction that is a multiple of 4. | The offset in words. | None. |
| `adr21` | A label, or an offset from the instruction. | The offset in bytes. | None. |
| `adrp21` | A label, or an offset from the instruction that is a multiple of 4096. | `page` of the label, or the offset in pages. | None. |

A statement takes a form when each operand has the form's shape: a register
of the operand's type, a memory operand of its addressing, a modifier such
as `lsl #3` where it has one, and otherwise an immediate or a label. The
forms of a mnemonic divide its values: the shipped `mov` takes an immediate
as `movz`, then as `movn`, then as `orr` of a logical immediate; `ldr` and
the other loads and stores take an offset that their scaled form cannot hold
as `ldur`, and `prfm` as `prfum`; and `add`, `sub`, `adds`, `subs`, `cmp`,
and `cmn` take a negative immediate as the opposite instruction. A
conditional branch is spelled `b.eq` or `beq` (`b.al` and `b.nv` only so).

These types take relocation operators, written before the symbol, as
`:lo12:symbol` or `#:lo12:symbol`, whose relocations fill the bits that the
table lists; the instruction's other bits hold the operator's shift or
piece, `lsl #12` for `:tprel_hi12:` and `:dtprel_hi12:`, and the piece of a
`_g` operator. The operand of `:lo12:` and of the `:abs_g` operators other
than the `_s` ones may be a constant, which gives the operator's bits of it;
the other operators need a symbol.

| Type | Operators | Relocated bits |
| --- | --- | --- |
| `branch26`, `call26` | None: `R_AARCH64_JUMP26` and `R_AARCH64_CALL26`. | 25-0 |
| `branch19`, `literal19`, `branch14` | None: `R_AARCH64_CONDBR19`, `R_AARCH64_LD_PREL_LO19`, and `R_AARCH64_TSTBR14`. | 23-5, 23-5, and 18-5 |
| `adr21` | None. | 1-0 in 30-29 and 20-2 in 23-5 |
| `adrp21` | None, `:pg_hi21:`, `:pg_hi21_nc:`, `:got:`, `:gottprel:`, `:tlsdesc:`, and `:tlsgd:`. | As `adr21` |
| `uimm12_lsl12` | `:lo12:`, `:tprel_hi12:`, `:tprel_lo12:`, `:tprel_lo12_nc:`, `:dtprel_hi12:`, `:dtprel_lo12:`, `:dtprel_lo12_nc:`, `:tlsdesc_lo12:`, and `:tlsgd_lo12:`. | 21-10 |
| `mem8` to `mem128` | `:lo12:`, `:tprel_lo12:`, `:tprel_lo12_nc:`, `:dtprel_lo12:`, and `:dtprel_lo12_nc:`; for `mem64` also `:got_lo12:`, `:gottprel_lo12:`, and `:tlsdesc_lo12:`. | 21-10 |
| `movw32`, `movw64` | `:abs_g0:` to `:abs_g3:`, `:abs_g0_nc:` to `:abs_g2_nc:`, `:abs_g0_s:` to `:abs_g2_s:`, `:tprel_g0:` to `:tprel_g2:`, `:tprel_g0_nc:`, `:tprel_g1_nc:`, `:dtprel_g0:` to `:dtprel_g2:`, `:dtprel_g0_nc:`, `:dtprel_g1_nc:`, `:gottprel_g1:`, and `:gottprel_g0_nc:`; pieces 2 and 3 need `movw64`. | 20-5 |

Immediates of `uimm12_lsl12`, `movw32`, and `movw64`, and offsets of `mem8`
to `mem128`, may be values that only layout settles; such an immediate is
shifted only as the statement writes.

This user model adds `cfinv`, which the shipped table lacks:

```text
instruction "cfinv" {
    architecture = "aarch64";
    encoding = "11010101000000000100 0000 000 11111";
    features = ["flagm"];
    writes = ["nzcv"];
}
```

### ARM instructions

An A32 encoding is a 32-bit word. The first operand supplies bits 31 to 28.
A `cond` operand is the unified-syntax condition suffix before any type
suffix, with values 0 through 14 in ARM condition order. An omitted suffix
means AL (14). The types `al` and `uncond` accept no other condition and
encode 14 and 15 respectively. Machine instruction built-ins use the
unconditional spelling and omit the condition and optional shift or
rotation. Register forms include integer arithmetic and bit operations,
extensions, byte reversals and scalar VFP arithmetic. For example,
`$::_rev(result, value)` reverses four bytes on ARMv6 and later.
`$::_ret()` in a naked function returns with `bx r14`. Query the selected
CPU with `cc --print-instructions` for the available built-ins.

| Type | Encoded value |
| --- | --- |
| `gpr`, `sreg`, `dreg` | Register number in r0–r15, s0–s31 or d0–d15. |
| `pair`, `spair` | First of two consecutive core or single registers. A core pair starts at an even register below r14. |
| `uimmN`, `half` | Unsigned field of 1 to 24 bits, or a 16-bit MOVW/MOVT operand. A field width is encoded minus one for extracts and as the last bit for inserts. A signed saturation limit is encoded minus one. |
| `modified` | Eight-bit number below a four-bit right rotation in units of two bits. |
| `shift`, `rotation` | A32 shifter bits 11–4, or the number of bytes rotated right. |
| `satshift`, `lsl`, `asr` | Shift count modulo 32, followed for `satshift` by one low bit selecting arithmetic right shift. |
| `branch`, `exchange` | Signed offset from PC in words or halfwords. |
| `base`, `multiple` | Bracketed base alone, or a base with a writeback bit in `.offset`. |
| `addr`, `extra` | Base and 12 or 8 low offset bits. The four high offset bits are I,P,U,W for ordinary transfers and P,U,I,W for extra transfers. I selects a register in the former and an immediate in the latter. |
| `vaddr`, `caddr` | Base and eight-bit displacement magnitude in words, preceded by U for VFP or P,U,W for coprocessor transfers. |
| `list` | Core register mask with the user-mode or status-restore bit above bit 15. |
| `slist`, `dlist` | First register number above an eight-bit count of words. |
| `vimm`, `zero` | Eight-bit VFP expanded immediate code, or zero for comparison. |
| `lane`, `fixed16`, `fixed32` | Word lane above a four-bit D number, or fixed width less the number of fractional bits. |
| `coproc`, `creg`, `vfpsys` | Coprocessor, coprocessor register or VFP system register number. |
| `status`, `mask`, `banked` | Saved-status bit alone, above a four-bit field mask, or above the five-bit banked register selector. |
| `barrier`, `endian`, `interrupts` | Barrier option, big-endian bit or A,I,F mask. |

For memory operands `.base` gives the core register number. P selects
pre-indexing, U adds the displacement magnitude, and W is the instruction's
writeback or unprivileged-access bit. Omitted shifts, rotations and the
last opcode of a coprocessor transfer default to zero in the shipped
forms. A barrier with no option uses SY (15).

In `model/arm_thumb.xm`, `isa_mode = "thumb"` selects a Thumb form.
The encoding gives either one 16-bit halfword or two, first halfword
first. Each halfword is little-endian. The prefixes `11101`, `11110` and
`11111` indicate a wide instruction. The assembler tries forms in table
order, with narrow encodings first. Thumb entries have no built-in form.

In Thumb state the first operand usually describes a condition supplied
by an IT block. The two narrow forms of a shift, for instance, have the
same encoding. Outside IT the flag-setting form writes `apsr`. Inside IT
the other form reads `apsr` for the condition and leaves it unchanged.
These are the additional operand types.

| Type | Value |
| --- | --- |
| `itcond`, `then`, `outside` | Implicit condition. `itcond` accepts the current IT condition or AL outside IT. `then` requires an IT block and `outside` excludes one. |
| `mspecial`, `mspecial_mask` | Eight-bit M-profile SYSm register selector. The masked form adds the two-bit MSR mask above it. |
| `itstate`, `bcond` | First condition above the four-bit IT mask, or an explicit branch condition from 0 to 13 outside IT. |
| `low`, `treg`, `core_sp` | r0–r7, r0–r12 or LR, and r0–r14 respectively. |
| `sp`, `lr`, `pc` | Fixed register r13, r14 or r15. |
| `tied` | Register with no field of its own. A constraint such as `rd-rn == 0` must tie it to another register. |
| `tmodified`, `tshift` | Twelve-bit input to ThumbExpandImm, or five-bit shift count above the two-bit shift type. |
| `right`, `words7`, `words8` | Right shift of 1–32 modulo 32, or unsigned word count in seven or eight bits. |
| `jump8`, `jump11`, `jump19`, `jump24` | Signed displacement in halfwords. The wide conditional form splits 20 bits. The wide unconditional form encodes bits 22 and 21 as J1 and J2 after combining them with the sign. |
| `cb`, `adr8`, `adr12` | Forward halfword count, forward word count or byte magnitude with the direction selected by the opcode. |
| `lowbase`, `lowreg`, `lowaddr` | Low base alone, with a low register index, or with a five-bit offset in units of the access size. |
| `stack`, `pclit` | SP or PC with an eight-bit forward offset in words. |
| `lowlist`, `stacklist`, `tlist` | Low register mask, low mask with bit 8 for LR or PC, or 16-bit register mask. |
| `taddr`, `tuser`, `texcl` | Base with unsigned displacement in bytes (12 or 8 bits) or words (8 bits). |
| `tindex`, `table` | Base and index register. `tindex` includes a two-bit left shift above the index. For a table branch the opcode determines the shift. |
| `tupdate`, `tdual` | Base with P,U,W above an eight-bit magnitude in bytes or words. Post-indexing sets W. |
| `tliteral` | PC with U above a 12-bit byte magnitude. |

### PowerPC instructions

PowerPC instructions are words of 32 bits. The operand types:

| Type | Assembler operand | Field value | As a built-in operand |
| --- | --- | --- | --- |
| `gpr` | A general register: `%r0` to `%r31`, `r0` to `r31`, `sp` for `r1`, or a number. | Its number. | A general register of 32 bits. |
| `base` | As `gpr`, where 0 stands for the number zero instead of `r0`. | Its number. | None. |
| `fpr`, `ps` | A floating-point register: `%f0` to `%f31`, `f0` to `f31`, or a number. `ps` needs `paired`. | Its number. | None. |
| `crf` | A condition register field: `%cr0` to `%cr7`, `cr0` to `cr7`, or a number. | Its number. | None. |
| `crb` | A condition register bit from 0 to 31, or a sum such as `4*cr1+eq`, with `lt`, `gt`, `eq`, and `so` or `un` for the bits of a field. | Its number. | None. |
| `uimmN`, `simmN`, `LOW..HIGH` | An integer, as for MIPS. | The value. | A constant. |
| `simm16`, `uimm16` | A signed or an unsigned halfword. | The value. | A constant. |
| `simm16_high` | An integer from −32768 to 65535 that the instruction shifts left by 16. | The value modulo 65536. | A constant from 0. |
| `byte_count` | An integer from 1 to 32. | The value. | None. |
| `mem16`, `mem12` | `OFFSET(BASE)` with a signed offset of 16 or 12 bits, where a `BASE` of 0 stands for the number zero. | Parts `.base` and `.offset`. | None. |
| `mem16_update`, `mem12_update` | As `mem16` and `mem12`, with a base other than `r0`, which the instruction advances. | As `mem16`. | None. |
| `branch26`, `branch16` | A label, or an offset from the instruction that is a multiple of 4. | The offset in words. | None. |
| `absolute26`, `absolute16` | An address that is a multiple of 4. | The address in words. | None. |

A relocation operator follows its symbol or expression, as in `name@ha` or
`name+4@l`: `@l`, `@h`, and `@ha` for `simm16`, `simm16_high`, `uimm16`, and
`mem16`, also of constants, and `@sda21` and `@sdarel` for small data. An
immediate or offset of these types can also be a value that only layout
settles.

The conditional mnemonics are not entries: the assembler forms them from
`bc`, `bclr`, and `bcctr`, and from `tw` and `twi`
([invoke.md](invoke.md#assembling)).

### RISC-V instructions

An encoding has 16 or 32 bits. `gpr` and `fpr` encode x0 through x31
and f0 through f31. `cgpr` and `cfpr` restrict these ranges to 8 through
15 and encode the low three bits. `sreg` encodes s0 through s7 in order.
`uN` and `sN` denote unsigned and signed fields of N bits. `bN` is a
signed PC-relative field in halfwords. `mem` is an integer base with
a signed 12-bit byte displacement, `base` an address with displacement
zero, and `prefetch` a signed seven-bit displacement in 32-byte units.
`cm1`, `cm2`, `cm4` and `cm8` use compact base registers. `sp4` and
`sp8` fix the base to x2. Their suffix is the displacement unit in bytes.

`rm`, `csr`, `fence` and `fli` encode rounding modes, CSR numbers,
predecessor or successor masks, and floating-point constant indices.
`rlist` and `spimm` encode the Zcmp register list and stack adjustment
above the space needed to save the list. The atomic `order` operand
encodes the acquire and release suffixes in bits one and zero.

## CPU entries

A `cpu` entry describes a processor: the instruction-set features it
implements, which decide what the compiler may emit, and the cost of its
instructions, which guides the compiler's choice among correct instruction
sequences and their order. An entry states which of the architecture's
instructions, those of its instruction table
([Instruction entries](#instruction-entries)) or on x86-64 those the
compiler implements, a processor has and what they cost. This entry
describes part of the VR4300:

```text
cpu "vr4300" {
    architecture = "mips";
    features = ["mips3", "hard-float", "fp32", "llsc", "branch-likely",
                "load-interlocks", "fpu-transfer-interlocks",
                "fpu-compare-interlocks"];
    instruction "c.lt.s" { latency = 2; }
    instruction "div.s" { latency = 29; issue = 29; }
    instruction "mul.s" { latency = 5; }
    instruction "div" { latency = 37; issue = 37; }
}
```

| Property | Type | Default | Required |
| --- | --- | --- | --- |
| `architecture` | text | none | yes |
| `inherits` | text or list | none | no |
| `features` | list | `[]` | no |
| `operand_names` | list of distinct `TYPE.name=0..65535` settings, inherited by key | `[]` | no |
| `hazard_stages` | list of distinct `NAME=0..255` settings | `[]` | no |
| `issue_width` | integer | `1` | no |
| `in_order` | bool | `false` | no |
| `schedule` | list of target settings | `[]` | no |
| `per_site_indirect_prediction` | bool | `false` | no |
| `indirect_miss_cost` | integer | none | no |
| `switch_dispatch_cost` | integer | `0` | no |
| `switch_dispatch_growth` | integer | `0` | no |
| `function_alignment` | integer | the target's | no |

`architecture` names a compiled-in architecture as `cc --print-targets`
prints it; CPU names are unique per architecture. `inherits` names the
entry's bases ([Inheritance](#inheritance)), whose properties and blocks the
entry starts from; the entry replaces individual properties and
`instruction`, `cache`, and `memory` blocks by name, and its `features`
replace its bases' union.

`operand_names` gives names to immediate operands. Each string pairs the
operand type from an `instruction` entry and a name with a decimal value
from 0 through 65535. For example, `"csr.mhartid=3860"` lets RISC-V
assembly use `csrrsi a0,mhartid,0`. Machine instruction built-ins on
every target accept the name as a string literal in an operand of that
type, as in `$::_csrrsi(id,"mhartid",0)`. The value must fit that operand.
Lookup uses the `-march` CPU and its bases, with a nearer definition
taking precedence for the same type and name. The MIPS and RISC-V
assemblers use the same tables.

`features` lists target extensions and CPU facts by their names in
`cc --print-features`, without the `$::feature::` prefix. Extensions enable
their prerequisites as their `-m` options do. CPU facts such as MIPS `mips32r6`
and `load-interlocks` and PowerPC `dcbst-before-stwcx` are properties of
the architecture CPU. They have no
`-m` switch. Both kinds can be queried with `$::has_feature`. Two features
that conflict, directly or through what they enable, are an error. `issue_width`, from 1 to 65535, is the number of instructions the
processor starts per cycle. `in_order` says whether the tuning model
covers processors that issue instructions in program order or whose
window is too short to overlap two iterations of a small loop.
`per_site_indirect_prediction` says whether the `-mtune` CPU predicts
indirect branch targets separately at different branch addresses.
With this property enabled, `indirect_miss_cost` (1 to 65535 cycles)
estimates the penalty of a wrong indirect target. At speed goals the
compiler limits the cost of copying instructions leading to a computed
jump to this estimate and `-fthread-jumps-limit`, whichever is lower.
Omitting the estimate leaves the option as the only per-path limit for
computed gotos.

On AArch64, `switch_dispatch_cost` limits the issue cost of the path
leading to a switch table jump, including any conditional branches.
The cost must also fit twice `-fthread-jumps-limit` and, if set,
`indirect_miss_cost`. Each copy reserves its instruction count, including
the jump, against `switch_dispatch_growth` for the function. Both
properties take values from 0 to 65535. Zero for either disables these
copies. They require `per_site_indirect_prediction` and a speed goal.

`function_alignment`, a power of two from 1 to 65536, is the alignment
in bytes that functions compiled for speed get when the entry is the
`-mtune` CPU; `-falign-functions` overrides it, and size goals keep the
target's smaller alignments.

The tuning CPU's `schedule` supplies scheduling costs independently of
`instruction` blocks. It replaces the whole inherited list. An empty list
removes these costs. A nonempty list contains each required target setting once as
`"NAME=NUMBER"` in any order. AArch64 defines the following settings.

* `alu`, `shift` (including shifted arithmetic and bit fields), `rotate`
  (immediate), `variable` (register shifts), `multiply` (including multiply-add),
  `fadd` and `load` give result latencies in cycles from 1 to 255.
  `multiply.issue` gives the issue interval in the same range.
* `load.address` and `load.store` replace `load` for address operands
  and store data respectively, also from 1 to 255. `address.extra` adds
  0 to 255 cycles for address uses of arithmetic results.
* `pair.alu`, `pair.memory`, `pair.branch` and `pair.multiply` enable
  dual issue for independent ALU pairs, an ALU with a memory operation,
  a branch with an ALU or memory operation, and a multiply with one of
  those other classes respectively. The ALU class includes immediate
  shifts and bit fields. `pair.compare` allows a comparison and its
  conditional branch to issue together. Each takes 0 or 1.

AArch64 distinguishes `madd/w` for 32-bit factors (including widening
products) and `madd/x` for 64-bit factors when pricing integer products.
For in-order scheduling, `madd/w` overrides the latency and issue interval of
`multiply` for W factors. The schedule still supplies the X timings.
The optional `madd/w-acc` and `madd/x-acc` latencies apply when the
next multiply-add takes the result as its accumulator alone.

On AArch64 with `in_order`, both schedulers also use the
instruction latencies and issue intervals of floating-point and SIMD
operations. The scalar `fadd` schedule setting takes precedence for scalar
addition and subtraction. A nonzero `smull/acc` or `fmul/acc` gives the
delay from a widening integer or floating-point product to an immediately
following accumulation. Without a schedule list, only independent runs
of floating-point and SIMD operations are considered.

ARM requires `alu` (1 to 32), `load` and `multiply` (1 to 64) for dependent
result latency in cycles, `branch-penalty` for a misprediction and
`multiple-setup` for starting a multiple transfer (both 0 to 64).

The following ARM settings are optional. Specifying positive `load.use`
and `load.address` enables scheduling at speed in A32 and Thumb-2.
Unless indicated otherwise, costs range from 0 to 64 cycles. An omitted
setting is zero. A missing latency for an operation class such as VFP
arithmetic keeps those instructions in place.

* `load.use`, `load.address` and `load.store` distinguish data, addresses
  and store data. `load.narrow` (1 to 64) overrides the data latency for
  byte and halfword loads. `load.double` and `load.multiple` give the
  latency of the first pair. `load.pipeline` (0 or 1) reserves the cycle
  after a load for another memory operation.
* `address.extra` and `shift.extra` add time for an ALU result used in
  an address and for a shifted source. `multiply.use` and
  `multiply.issue` (1 to 64) override the product latency and single-cycle
  issue interval. `multiply.accumulate` gives the bypass latency for an
  accumulator input.
* `vload`, `vmov.in` and `vmov.out` cover VFP loads and transfers into
  and out of the floating-point register bank. `fadd`, `fmul`, `fmla`,
  `simd` and `simd.mul` give scalar floating-point and vector integer
  latencies. `fmul.accumulate` (1 to 64), `fmla.accumulate` and
  `simd.accumulate` give accumulator bypass latencies.
  `fp.double.extra` (0 or 1) adds a cycle to both latency and issue
  interval for double-precision products. `pair.fp` (0 or 1) enables
  two independent scalar floating-point operations per cycle.

MIPS describes two logical issue pipes. Each `pipe.CLASS` gives the
allowed pipes as a bit mask, 1 for pipe 0, 2 for pipe 1 and 3 for either.
The classes are `alu`, `branch`, `memory` (including quadword transfers),
`sync`, `lzc`, `eret`, `sa`, `cop0`, `cop1`, `cop2`, `move1`, `move2`,
`mac0`, `mac1` and `wide`. The two move classes include loads and stores
of the respective coprocessor. The MAC classes include transfers to and
from their accumulator pair. `wide` covers packed integer operations.

Two independent instructions need different pipes to issue together.
For `pair.branch.branch`, `pair.branch.eret`, `pair.cop1.move1`,
`pair.cop2.move2`, `pair.wide.alu`, `pair.wide.lzc` and `pair.wide.mac1`,
0 forbids the pair, 1 allows it and 2 charges one extra cycle. The order
of the instructions makes no difference. All other combinations that
fit the pipes have cost 1. These costs describe timing only. Restrictions
on the contents of a delay slot still apply.

The following MIPS settings are optional and default to zero.

* With `pair.lockstep=1` a pair waits together for either input. Otherwise
  the first instruction can issue while the second waits. With
  `pair.branch-last=1` a branch closes the cycle and its slot issues alone.
* `store.load-distance` (0 to 31) blocks a store exactly that many cycles
  after a load. Zero disables the restriction. With `store.cop-moves=1`
  moves in the `cop0` and `move2` classes count as both loads and stores.
* `taken.delay` (0 to 31) counts extra cycles after a taken branch's slot.
  The first instruction at its destination must issue alone unless the
  address is a multiple of 2 to the power `taken.pair-align` (0 to 6)
  bytes. A value of 3 requires eight-byte alignment.

On the RSP only vector computations use pipe 1. Vector loads and stores
use `memory`, and vector register and flag transfers use `move2`. The
first word of a pair cannot write a vector or flag register that the
second reads or writes. A partial vector write preserves the other lanes
without waiting for them. Accumulator and flag dependencies constrain
motion independently of the latency of a vector result.

PowerPC defines the following settings, from 1 to 255 unless stated
otherwise.

* `integer-units`, 1 or 2, is the number of units that execute integer
  instructions. Only one of them multiplies and divides.
* `alu`, `load`, `store`, `multiply`, `multiply-high-unsigned`,
  `multiply-immediate`, `divide`, `float` (every floating-point operation
  without a setting of its own), `double-multiply`, `float-divide`,
  `double-divide`, `special` (condition register logic and moves from that
  register), and `to-counter` (`mtctr`) give result latencies in cycles. An
  integer multiply and any divide keep their unit busy for the whole latency.
* `double-interval` is the number of cycles before the floating-point unit
  accepts another instruction after a double-precision multiply.
* Optional `multiply-bits` (1 to 32) gives the number of multiplier bits
  processed per cycle. For `mulli`, `multiply-immediate` is then the time
  for the first group, including the sign bit. Each further group costs
  one cycle. For register multiplies, a narrower multiplier can finish
  earlier. When the operand widths are known the compiler places the
  operand requiring fewer groups on the right. Without this setting
  all immediates take the same time and the operand order is unchanged.
* Optional `store-data` (0 to 255, default 0) allows the data to arrive
  this many cycles after issuing a store address. With a completion queue,
  `store-entries` (1 to 64) limits the number of outstanding stores.
  A store drains `store-readback` cycles (0 to 255, default 0) after it
  completes. Loads with overlapping displacements from the same unchanged
  base wait for the store to drain. Without `store-entries` the scheduler
  does not track pending stores.
* Optional `carry` gives the latency of instructions that read the carry,
  with `alu` as the default. They wait for earlier instructions to finish,
  as do condition register operations and transfers to special registers.
  Optional `convert-interval` gives the issue interval after a floating
  comparison or conversion to integer. It defaults to 1.
* Optional `completion-entries` (1 to 64) limits the number of dispatched
  instructions waiting to complete. Instructions can wait for operands in
  their execution units. They complete in order at up to `completion-width`
  (1 to 64, default 1) per cycle. The first slot accepts any instruction.
  For later slots, enable the corresponding `second.integer`, `second.load`,
  `second.store`, `second.float` or `second.system` setting (0 or 1, default
  0). Integer operations include multiplies and divides. System operations
  include condition register logic and moves to and from special registers.
  Without a queue, the scheduler waits for inputs before issuing an
  instruction and imposes no completion limit.
* Optional `float-completion` (0 to 255, default 0) adds cycles between
  forwarding a floating-point result and completing the instruction.
* `branch-lookahead` is the number of cycles that the condition or the
  counter of a branch must be ready before the end of the block, so that the
  processor continues past the branch without waiting.

An `instruction "NAME"` block describes one instruction, named as
`cc --print-costs` lists the target's instructions. A cost for a specific
encoding can use its form name where the target lists one, such as
`udiv/w` or `udiv/x` on AArch64. The mnemonic controls instruction availability.

| Property | Type | Default | Meaning |
| --- | --- | --- | --- |
| `latency` | integer | the target's | Cycles, from 0 to 65535, from the start of the instruction until a dependent instruction can use its result. |
| `issue` | integer | the target's | Cycles, from 1 to 65535, before the processor can start another instruction of the same kind. |
| `available` | bool | `true` | `false` removes an instruction that the features would allow. |
| `minimum_latency` | integer | none | Lower end of a latency range, from 0 through the block's explicit `latency`. |
| `minimum_issue` | integer | none | Lower end of an issue range, from 1 through the block's explicit `issue`. |

The instruction table gives each instruction a default latency and issue
cost, 1 unless it states otherwise; an instruction that neither the entry
nor a base describes, or a property that its block omits, has the default. `cc --print-costs` shows
the costs in effect and prints a range when a lower bound is specified.
On AArch64, a mnemonic shared with integer instructions has a separate
`/v` cost for Advanced SIMD, or `/d` and `/q` costs for the 64- and 128-bit
vectors. For a vector-only mnemonic, the unsuffixed cost applies to the
128-bit form and also to the 64-bit form unless a `/d` cost is given.
`tbl` and `tbl/q` describe a single table register with a 64- and 128-bit
result respectively. `/s` distinguishes a single-precision scalar from the
double-precision default. `/2s`, `/4s` and `/2d` select lane arrangements.
`dup/lane` and `ins/gpr` distinguish the source operands from the defaults
of a general register for `dup` and a lane for `ins`. `fmov/in` and
`fmov/out` transfer to and from the floating-point bank. `reduce/4`
and `reduce/8` give integer reduction costs by lane count. `/acc` gives
the latency from one accumulation to the next in a chain. Issue intervals
are whole cycles, at least one even where independent instructions can
issue together.
For x86-64, the `movzbl.2`, `movzwl.2`, `movl.2`, and `movq.2` costs
describe integer loads of 8, 16, 32, and 64 bits separately from register
moves. A zero latency leaves the load cost unspecified. On MIPS, the issue
cost of a load or store is the time for which it keeps the data cache from
the next load or store, and that of another instruction holds the pipeline.
For two logical pipes with a schedule, the final ordering pass uses
`issue` as the interval between instructions of the same class.

A CPU entry can specify `address_bits` to limit its use as an architecture
CPU to triples of that width. A CPU can also give a list of strings
`feature_spelling`. Its name then serves as a prefix for compact feature
selections. An exact CPU name takes precedence. With several matching
prefixes the longest wins. Each list item names a target feature,
optionally followed by colon-separated versions. A leading `!` marks a
base. The first feature must be a base and the others must be non-base
features. Single letters may run together in list order. A longer name
starts after `_`. Names must be distinct. The longest matching name wins.
A version suffix is a decimal major number or a major and minor number
separated by `p`. It must match a listed version, ignoring the minor
number when omitted. For example, `["!i:2p1", "m:2p0", "zba:1p0"]`
accepts the suffix `i2p1m_zba`. Each selection enables the named feature
and its prerequisites in addition to the prefix CPU's features.

`-march=NAME` (`m.arch`) selects the entry whose `features` and `available`
properties decide which instructions are legal; explicit `-mFEATURE` and
`-mno-FEATURE` options adjust its features. `-mtune=NAME` (`m.tune`) selects
the entry whose costs guide instruction selection and scheduling; without it
the `-march` entry's costs apply. Costs never change which instructions are
legal or what a program computes. An operation with an inline alternative,
such as `$::clz`, uses the instruction only where the `-march` entry has it
and the `-mtune` costs favor it; a machine instruction built-in (`$::_name`)
that needs an unavailable instruction is an error, and so is an operation
that the target implements only with one. The `m.arch` and `m.tune`
properties of profiles and presets name `cpu` entries of their
architectures. `m.arch`, like `-march`, may follow the name with `+FEATURE`
and `+noFEATURE` modifiers ([invoke.md](invoke.md#targets-abis-and-profiles)),
which change the entry's features in order.

The shipped CPUs are `cpu` entries in `model/mips.xm`, `model/x86_64.xm`,
`model/aarch64.xm`, `model/arm.xm`, and `model/powerpc.xm`.

### Caches and local memory

A CPU may declare named `cache` and `memory` blocks. Names are unique within
one block kind in a CPU. Each block is complete: a declaration replaces the
whole inherited block of that name, without inheriting individual fields.
Nearest bases must agree on all fields of a block unless the CPU replaces it
([Inheritance](#inheritance)). No declaration means no known facts; it does
not assert that the processor lacks caches or local memory.

```text
cpu "buffer-core" {
    architecture = "mips";
    inherits = "mips3";
    cache "l1i" {
        level = 1; kind = "instruction";
        size = 16384; line = 32; ways = 1;
    }
    cache "l1d" {
        level = 1; kind = "data";
        size = 8192; line = 16; ways = 1;
    }
    memory "local" { size = 16384; holds = ["data"]; }
}
```

A `cache "NAME"` block has these properties. Sizes and line lengths are in
bytes; integers are unsigned.

| Property | Type | Default | Meaning |
| --- | --- | --- | --- |
| `level` | integer | required | A level from 1 to 4294967295; lower levels are nearer the processor. |
| `kind` | text | required | `instruction`, `data`, or `unified`. |
| `size` | integer | required | Positive capacity, at most 18446744073709551615. |
| `line` | integer | required | A power of two from 1 to 2147483648. |
| `ways` | integer | none | Positive number of ways, at most 18446744073709551615; 1 means direct mapped. |
| `fully_associative` | bool | none | `true` specifies a single set containing every line. |
| `replacement` | text | `unknown` | `unknown`, `lru`, `pseudo-lru`, `fifo`, `random`, or `lrf`. |

Exactly one of `ways` and `fully_associative = true` is required. A size must
be a multiple of line length times ways; a fully associative cache's size
must be a multiple of its line length, and its effective ways is size divided
by line length. The resolved CPU cannot have two caches with the same level
and kind, including declarations inherited under different names.
`lru` means least recently used, `fifo` first in first out, and `lrf` least
recently filled. `pseudo-lru` describes an approximation to LRU without
specifying its algorithm. `unknown` makes no replacement-policy assertion.

A `memory "NAME"` block describes scratchpad or tightly coupled memory:

| Property | Type | Default | Meaning |
| --- | --- | --- | --- |
| `size` | integer | required | Positive size in bytes, at most 18446744073709551615. |
| `address` | integer | absent | Fixed byte address, from 0 to 18446744073709551615. |
| `holds` | list | required | A nonempty subset of `code` and `data`, each at most once. |

The last byte of a fixed address range must fit in an unsigned 64-bit address.
An absent address leaves mapping unspecified. These facts do not reserve
storage, map memory, or place objects. The `$::target::data_cache_line`
predefined macro exposes the resolved `-march` CPU's data-cache line length
(see [spec.md](spec.md#predefined--macros)), independently of `-mtune`, and
`ld -march` orders hot code for the level-1 instruction cache
([invoke.md](invoke.md#linking)).

## Data-base entries

A `data_base` entry describes data that code reaches through a register
holding a fixed base address, with one instruction and a short offset,
instead of a full address, such as MIPS small data. This is the shipped
`mips-gp`:

```text
data_base "mips-gp" {
    base = "gp";
    sections = [".sdata", ".sbss"];
    max_size = 8;
    kinds = ["writable"];
    external = true;
}
```

| Property | Type | Default | Meaning |
| --- | --- | --- | --- |
| `base` | text | none | Required: the register that holds the base address, by a name `cc --print-registers` lists. |
| `sections` | list | none | Required: one or two sections the base reaches; the first holds objects with initial values and, without a second section, also objects that start as zero. |
| `max_size` | integer | `0` | Definitions of one to this many bytes that have no `section` attribute are placed in those sections; thread-local, weak, `noinit`, alias, and `weakref` objects are not. |
| `kinds` | list | `["writable"]` | Which objects `max_size` places: `writable` objects, `readonly` objects (defined `const`), and `literal` constants that the compiler creates for string and byte-sequence literals and for constant pools. |
| `external` | bool | `false` | Objects that the compilation group declares without defining, of the kinds and sizes that `max_size` places, are in the sections too, as the group that defines them places them. |

A profile's `data_bases` property or `-mdata-bases=NAME[,NAME...]` selects
entries; `-mdata-bases=none`, the default, selects none. While an entry is
selected, the compiler does not allocate its base register, places the
qualifying objects defined in the compilation group in its sections (in the
first listed entry that admits them), and reaches those objects, and every
object defined or declared with a `section` attribute naming one of its
sections, through the base. An object defined in another group is reached by
its full address unless its declaration names such a section or a selected
`external` entry admits it, as GCC's `-mextern-sdata` assumes of small
objects, so `section` opts an object in or out; groups that share objects
select the same entries, and a link that finds such an object out of the
base's reach fails. With `-fdata-sections` a placed object's section is
the entry's section followed by `.` and its link name, such as
`.sdata.counter`; the first section is writable unless the entry admits only
`readonly` and `literal` objects. A target accepts as `base` only the
registers it can address data from (on MIPS `gp`, and `zero` for the RSP with
`-mcmodel=tiny`; on PowerPC `r13` and `r2`); a target without
base-relative data addressing, such as x86-64 or AArch64, rejects every
entry, and two selected entries cannot name the same section. No ABI that the compilation
uses may carry arguments or results in the base register, and no manual
location may name it. Only a naked function may bind it to a register object;
that function reaches every object at its full address. A profile's
`data_bases` sets `-mdata-bases` (`[]` selects none); a profile cannot also
set `m.data-bases`. The program sets
the base register before such code runs, and the linker keeps the sections
within the base's reach; on MIPS, `$gp` holds the address the linker gives
`_gp` and reaches 32 KiB on either side of it. On the RSP, whole vectors reach
the first 1,024 bytes of data memory from `zero`, and an entry that names
`.rodata.cst16` covers the 16-byte constants that the compiler keeps there. On
PowerPC `ppc-sda` and
`ppc-sda2` have the same reach from `_SDA_BASE_` and `_SDA2_BASE_`.

## Initializer-table entries

An `init_table` entry describes a table of functions that the startup or
exit code of a program's runtime calls, and in which `[[constructor]]` and
`[[destructor]]` place entries ([spec.md](spec.md#initializer-tables)), as
a profile's `constructors` and `destructors` properties select. This is the
shipped table that MinGW-w64 calls at exit:

```text
init_table "x86_64-mingw-fini" {
    section = ".dtors";
    priority_section = ".dtors.";
    invert_priority = true;
    abi = "ms_abi";
}
```

| Property | Type | Default | Meaning |
| --- | --- | --- | --- |
| `section` | text | none | Required: the section of the entries with priority 65535 and of those without a priority. |
| `priority_section` | text | none | The start of the section names of the other entries: the name of an entry with priority `P` follows it with `P` as five decimal digits, such as `.init_array.00101`. Without it, such priorities are errors. |
| `invert_priority` | bool | `false` | With `priority_section`: the five digits are 65535 minus `P`. |
| `abi` | text | the compilation's | The function-selectable ABI with which the runtime calls the entries; with a profile's `target`, an ABI of its architecture. |

Each entry is a pointer to a function without parameters or result under
`abi`, at the alignment of a pointer, in a section that holds writable
data. Section names have the object format's spelling of `section` names,
and the section takes the type that the format gives its name, as GNU `as`
does: on ELF, `.init_array`, `.fini_array`, and their prioritized forms are
SHT_INIT_ARRAY and SHT_FINI_ARRAY sections, and a Mach-O name such as
`__DATA,__mod_init_func,mod_init_funcs` gives its type. Section names are
not checked when the file loads but where an entry uses them, as `section`
names are. An `init_table` entry contains no block. The shipped tables are
listed in [targets.md](targets.md#object-formats).

## Address-space entries

An `address_space` entry declares a pointer representation that
`[[address_space("NAME")]]` selects ([spec.md](spec.md)): pointers into the
space are stored in `bits` bits as the distance of their target from a base.
This entry describes an arena of 32-bit offsets kept in big-endian order:

```text
address_space "arena32" {
    bits = 32;
    base_object = "game_arena";
    byte_order = "big";
}
```

| Property | Type | Default | Meaning |
| --- | --- | --- | --- |
| `bits` | integer | none | Required: 8, 16, 32, or 64 bits, at most the target's pointer width. |
| `base` | integer | `0` | A constant base address. |
| `base_object` | text | none | The link name of a `global` object of pointer type that holds the base at run time; it excludes `base`. |
| `byte_order` | text | the target's | `big` or `little`: the order of the stored pointer's bytes. |

The shipped `flat32` entry has 32 bits and base 0; on a 32-bit target its
pointers have the native representation. An `address_space` entry contains
no block. The source declaration for a `base_object` must name a `global`
object of generic pointer type. Calls carry the unsigned distance at its
declared width. Both sides use the same named entry and representation.

## Queries and inspection

The preprocessor queries `$::has_abi("NAME")`, `$::has_mangling("NAME")`,
and `$::has_profile("NAME")` expand to `1` when the loaded models define
the entry, for ABIs as a name or alias of the selected target, and to `0`
otherwise. They work in `#if` and `#require` and anywhere else in source
([language.md](language.md#preprocessor)):

```x
#if $::has_abi("sysv_abi") && $::has_mangling("cross")
[[abi("sysv_abi")]]
global i32 add(i32 a, i32 b) {
    return a + b;
}
#endif

#if $::has_profile("x86_64-kernel")
global u32 kernel_profile_loaded = 1;
#endif
```

These options list what the loaded models define:

- `--print-models` lists the loaded model sources: `shipped:NAME` for each
  shipped file and the path of each `--model` file.
- `--print-abis` lists the ABIs of the selected target with the aliases
  that name them for its triple and whether they are selectable, and the
  target's default ABI; it does not reflect `-mabi`.
- `--print-model-entry=KIND:NAME` writes a complete replacement declaration
  in model source for any loaded entry. Use `-target` to select the
  architecture and address width. ABI aliases select their canonical entry.
  Bases and rule positions are resolved, strings are escaped, and omitted
  defaults retain their usual meanings, including triple-dependent ABI
  widths. Repeating the option prints entries in argument order. Load the
  output with `--model`, or rename the entry and remove `replaces = true;`
  to begin a new definition. A new name must also have distinct aliases and
  private-convention roles.
- `--print-manglings` lists the manglings.
- `--print-profiles` lists each profile's target, ABI, mangling, preset,
  tables, and option settings.
- `--print-optimizations` lists each preset, its bases, and its own
  settings.
- `--print-cpus` lists the selected target's `cpu` entries with their
  original declaration locations and bases, effective features, and resolved cache and local-memory blocks (sizes, lines,
  ways, replacement policy, and any fixed addresses), and `--print-costs` prints the latency, issue cost,
  and availability of every instruction for the selected `-march` and
  `-mtune`.
- `--print-instructions` lists the selected target's machine instruction
  built-ins, then each form of an instruction table that models give, with
  its operands, the features of which it needs one and those it excludes,
  whether it is an alias or a macro, and the file and line of its entry.
- `--print-data-bases` lists the `data_base` entries, and
  `--print-init-tables` the `init_table` entries.
- `--print-options[=all|optimization|common|target|warning]` lists each option
  with its value for the compilation, its origin (`default`, `preset`,
  `profile`, or `command-line`), whether presets may set it, and the model
  file and line that set it.

Only `--print-options` shows the values in effect for a compilation.
Dependency output (`-M`, `-MD`) does not list model files; add them to the
dependencies of your build.
