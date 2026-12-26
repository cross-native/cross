# Using cc, cpp, as, and ld

```text
cc [options] [GROUP=]input.x ...
cpp [options] input.x ...
as [options] input.s ...
ld [options] file ...
```

`cc` compiles Cross source or runs it as a [script](#scripts).
`cpp` only preprocesses. [`as`](#assembling) assembles hand-written or
compiler output. [`ld`](#linking) links objects and libraries.

```sh
cc -target x86_64-unknown-linux-gnu -O2 -g -Wall -c main.x util.x -o app.o
```

| To | Use |
| --- | --- |
| Choose a [goal](#optimization) | `-Og` to debug, `-O2` for speed, `-Os` or `-Oz` for size |
| Select a [target](#targets-abis-and-profiles) | `-target TRIPLE` and optionally `-march=CPU`, or `-mprofile=NAME` |
| Choose [output](#output) | `-E` for source, `-S` for assembly, `-c` for an object, `-o FILE` to name it |
| [Debug](#debugging-information) | `-g` for full information, `-g=dwarf-lines` for lines only |
| Enable [warnings](#warnings) | `-Wall -Wextra`, optionally `-Werror` |
| Compile a [whole program](#whole-program-compilation) | `-fwhole-program` with `[[export]]` or `-fwhole-program-exports=FILE` |
| Use [execution counts](#sample-profiles) | `-fprofile-sample-use=FILE` when compiling, `--sample-profile=FILE` when linking |
| Check [effective settings](#inspecting-the-compiler) | `cc --print-options` with the same target and options |

Options come first in each reference table. Switches take a negative
form such as `-fno-inline`, `-mno-avx` or `-Wno-format`. A value shown
with `=` belongs to the same argument. Short options such as `-o` and
`-I` also take joined arguments. See [Preprocessing](#preprocessing)
for options shared with `cpp` and [Diagnostics](#diagnostics) for errors.

For switches the default column lists **all** presets that turn them on.
A single **on** or **off** holds at every level. For values, a slash
introduces exceptions to the default. **empty** means no setting supplied.

## Output

| Option | Output | Default name |
| --- | --- | --- |
| `-S` | Target assembly | `input.s` |
| `-c` | Relocatable object (ELF, COFF, or Mach-O, by target) | `input.o` |
| `-E` | Preprocessed Cross, also accepted by `cc` as `.i` input | `input.i` |
| `-emit-llvm` | LLVM IR text of the compiled program, for debugging and comparison | `input.ll` |
| `-emit-gimple`, `-emit-gimple=rtl` | GCC GIMPLE text, for comparison with GCC's back end | `input.gimple.c` |
| `-o FILE`, `-o NAME=FILE` | Main output or a declared [script output](#scripts) | first input's stem for `cc`, standard output for `cpp` |
| `-save-temps` | Keep the assembly with `-c` | object's stem with `.s` |
| `-j [N]` | Code generation jobs per group | 1 |

With no output mode or ordinary `-o`, `cc` runs a [script](#scripts).
An ordinary `-o FILE` alone selects object output. `-o -` writes text
to standard output. Objects need a file. Side files then use their names
as if `-o` were absent. `-jN` also works. Bare `-j` or zero uses hardware
concurrency, falling back to one. The number of jobs leaves decisions
and output order unchanged.

`cc -c` assembles in process on every target. `cc` runs no external
tools and rejects linker options. Supply your own startup code, libraries
and entry symbol to `ld`. `main` has no special meaning. The optional
LLVM and GIMPLE text serializers have [additional limits](targets.md#limits-on-all-targets).
Use `-emit-gimple=rtl` for optimized GIMPLE input to GCC's RTL passes.

| Option | Default | Effect |
| --- | --- | --- |
| `-fstack-usage` | off | With `-S` or `-c` write a GCC-style stack report beside the output with suffix `.su`. |

`-fstack-usage` writes one line per emitted function, in output order:
`FILE:LINE:COLUMN:NAME`, a tab, the bytes, a tab, and `static` or `dynamic`.
`NAME` is the link name. The bytes are the most stack the function itself
uses below its caller's stack pointer: saved registers, locals, and outgoing
arguments, on x86-64 also the return address (as GCC counts), but not the
stack of its callees; a naked function counts what its own instructions
push. `dynamic` marks a function that also allocates variable-length arrays,
whose sizes the bytes do not include.

All inputs of one command form a single compilation group with one output, named
after the first input when `-o` is absent, unless the command names groups
([Compilation groups](#compilation-groups)). Definitions without `static` or
`global` are shared within the group but not exported to the linker. Each
input sees the types it declares or includes, and a type that several inputs
define with the same tokens, as through a shared header, is one type. Compile
separately and link only `global` entities to combine objects. A function that
is not `global` is emitted only when an emitted function or object refers to
it, when it has `[[used]]` or `[[retain]]`, or when an alias names it, so a
function inlined into every caller leaves no copy.

The output depends only on the inputs, options, and models, not on the working
directory or the environment. Internal symbols of `static` entities derive from
each input's path as written on the command line, so the same command in a
copy of the tree produces identical files; `-ffile-prefix-map=OLD=NEW` gives
absolute input paths a location-independent spelling. Two separately compiled
files with the same spelling get the same internal names, so a `global`
entity named with `$::meta::gensym` gets the same link name in both objects;
give such files different spellings, for example with `-ffile-prefix-map`.

### Compilation groups

```sh
cc -c app=main.x app=menu.x lib=@lib.lst util.x -o program.o
```

An input `GROUP=PATH`, where `GROUP` is an identifier, belongs to the
compilation group `GROUP`; inputs without a group form the default group. To
name a file whose name contains `=`, write a path that does not begin with an
identifier, such as `./a=b.x`. By default, each group is compiled as a separate
command would compile it: definitions that are not `global` are private to the group,
so a file compiled into two groups gives each its own copies, and calls
between groups use the `global` entities' link names, without inlining. A
`global` entity defined in two groups is an error.

`GROUP=-OPTION` gives an option to one group, after the options of the whole
command and before those of the group's later arguments:

```sh
cc -c -O2 app=main.x debug=monitor.x debug=-O0 debug=-DTRACE=1 -o program.o
```

A group takes `-D`, `-U`, `-O`, `-mdata-bases`, and the `-f` options that an
optimization preset can set (`presettable: yes` in `cc --print-options`). The
others describe the target or the output, which the groups share.

One object holds every group. The sections of a group keep their usual names
but are distinct from the same-named sections of the other groups (in
assembly, GNU `as`'s `.section NAME,FLAGS,TYPE,unique,N`), and a
`.cross.groups` section lists the sections of each named group
([targets.md](targets.md#object-formats)). The linker reads this table and
attributes assembler-generated unwind and MIPS procedure records to the
groups of their functions. Combining named groups in one native object
requires an ELF target. With `-g`, each group has a compilation unit named
after its first input and its own line program. Patch labels are numbered per
primary input. Primary paths have reserved line-table indices.

The text serializers write one module per group. A named group defaults to
`GROUP.ll` for `-emit-llvm` and `GROUP.gimple.c` for `-emit-gimple` or
`-emit-gimple=rtl`. The unnamed group uses its first input's stem. Use
`-o GROUP=FILE` to choose a named module's path. A plain `-o FILE` selects
the unnamed group, or the sole group when there is only one. Each module
needs a distinct destination. With these modes an output named after an
input group is reserved for its module. Other declared outputs are available
to `$::io::write`. `-MD` lists the module files as targets.

`@FILE` reads arguments from a response file, as GCC does: they are separated
by whitespace, single or double quotes group characters, a backslash escapes
the next character (within double quotes only `"`, `\`, `$`, `` ` ``, and a
newline), and a response file may name others. Paths are relative to the
working directory, not to the response file. `GROUP=@FILE` reads input paths
and options of the group `GROUP`; a path that begins with `-` needs a
directory, such as `./-x.x`. `-M` and `-MD` list the response files with the
inputs.

### Whole-program compilation

| Option | Default | Effect |
| --- | --- | --- |
| `-femit-source-names` | on | Record differing source and link names in ELF assembly and objects for linker source selectors. |
| `-fmark-cross-object` | off | Mark ELF output for `ld --print-export-list`. |
| `-fwhole-program` | off | Make unexported globals private to their compilation group. |
| `-fwhole-program-exports=FILE` | empty | Keep the named symbols external in whole-program mode. Repeat to accumulate lists. |

Use `-fwhole-program` when the inputs contain the Cross code for an entire
program. Eligible `global` definitions become private to their compilation
group. They may be inlined or removed, and direct calls to private functions
may use a dynamic ABI. A separately linked object can use only the
definitions that retain external linkage.

Mark interfaces used by startup code, C or assembly objects, and linker
scripts with `[[export]]`, or list their exact link names with
`-fwhole-program-exports=FILE`. Use one link name per line, before
any object-format prefix. Empty lines are ignored. The option may be repeated,
and the names of every file accumulate. The compiler accepts LF and CRLF and
includes the files in dependency output.

```sh
cc -O2 -c -fwhole-program -fwhole-program-exports=exports.txt app.x library.x -o app.o
```

To generate the list, add `-fmark-cross-object` when separately compiling
the ELF objects that will be compiled as a group, and add
`--print-export-list=exports.txt` to the trial link.
Pass the original objects or archives of those objects to the trial link so
the linker can distinguish Cross output from C and assembly inputs.

For ELF targets, `cc -S` and `cc -c` emit a source-name table when a
definition's source name differs from its link name. The listing uses
ordinary assembler directives. `-fno-emit-source-names` omits the table
from either output. A definition without a record uses its link name
as its source name, including definitions in C and older objects.
Repeated local names within a compilation group use the same `.1`, `.2`,
and later suffixes as unmangled link names. See [Object formats](targets.md#object-formats)
for the table layout.

The default linker entry `_start` is kept automatically. Export a custom
entry selected by the linker script or `ld -e`. References between the
command's groups also keep external linkage and a fixed ABI. A function
whose address is taken can bind locally and still use its fixed ABI.
An object whose address escapes can bind locally while the compiler
preserves its storage. A private call that folds to a constant, or a
store to an unused private object, need not keep an otherwise unused
object alive just because it once took its address. Reads can use an
internal object's initializer when all uses of its address through
private calls and pointer cells preserve the object. See
[the whole-program rules](spec.md#whole-program-linkage) for all exceptions.

#### Incremental compilation

| Option | Default | Effect |
| --- | --- | --- |
| `-fincremental-cache=DIR` | empty | Reuse native function results between builds with `-fwhole-program -ffunction-sections`. |
| `-fincremental-cache-size=BYTES` 0..18446744073709551615 | 4294967296 | Limit disk reuse to this many bytes (4 GiB by default). Zero disables it for this run. |

Use a directory owned by the build user. Linux hosts can reuse managed
MIPS, x86-64 and AArch64 ELF functions and intermediate results, including
during inlining trials. Debug information, probe maps and named groups
use ordinary compilation. The compiler notes an ineffective option once.
Functions sharing a unit literal pool compile afresh. MIPS PIC relaxation
can still require a group retry. Parallel builds without a budget can
take longer with a cache.

Changes to loaded models invalidate results. Missing, incompatible or
unreadable entries cause recompilation. Hits include stack and register
reports. Set `CROSS_VERIFY_INCREMENTAL_CACHE=1` to recompute hits and
diagnose mismatches. Caching leaves the budget search unchanged.

Processes sharing a directory should use the same limit. Each applies
its limit on opening or writing. The limit counts records and manifests
in the current format, excluding directory metadata and older formats.
Verified reads refresh recency. Eviction takes least recently used entries
first and can free extra space. Only lowering the limit can displace
records used by this or the preceding compilation to open the cache.
New entries that do not fit are skipped. Remove the directory between
builds to reclaim all space.

### Scripts

Without `-S`, `-c`, `-E`, or `-o FILE`, `cc` analyzes its inputs, runs their
`$::eval` items ([language.md](language.md#scripts-and-generated-files)), and
writes nothing else; the exit status is nonzero when an error occurs. A
script writes with `$::io::write`: the output `"-"` is standard output, and
`-o NAME=FILE` declares any other output `NAME`, an identifier. A declared output receives
the bytes written to its name, in order, when the command succeeds, and is
written even when nothing writes to it; writing to an undeclared name is an
error. Declared outputs work the same with `-S` and `-c`, and `-MD` names them
as targets.

```sh
cc tables.x -o table=table.h         # runs tables.x, writes table.h
```

## Targets, ABIs, and profiles

Model files use UTF-8 throughout, including comments and entries for
other targets. A malformed sequence is reported at its first byte.

| Option | Default | Effect |
| --- | --- | --- |
| `-target TRIPLE` | build target | Select architecture, object format and default ABI. |
| `-mprofile=NAME` | target profile | Set target, ABI, mangling, optimization preset and options together. |
| `-march=CPU` | generic / PowerPC 750 | Select a [CPU](models.md#cpu-entries) and its instructions. |
| `-mtune=CPU` | generic / PowerPC 750 | Use a CPU's instruction costs for selection and scheduling. Defaults to the `-march` CPU. |
| `-mabi=NAME` | Cross | Choose the ABI for global, unresolved and indirect calls. `x` names the Cross ABI. |
| `-mmangling=NAME` | cross | Choose link-name encoding. |
| `-mdata-bases=NAME[,NAME...]` | none | Place small objects within reach of [base registers](models.md#data-base-entries). `none` clears the selection. |
| `-mms-bitfields` | off | Use [Microsoft layout](targets.md#bit-fields). Windows applies it even when `--print-options` shows `off` with default origin. Use `-mno-ms-bitfields` to override. |
| `-mrisc-cisc-balance=N` 0..100 | 0 / x86-64 100 | Weigh costs from load/store (0) to complex instructions (100). Leaves ISA unchanged. |
| `-ffixed-REG` | none | Reserve a register and all its aliases. Repeat to reserve more. |
| `--model=FILE` | shipped models | Load an additional model file. |
| `--model-path=DIR` | none | Add a directory to search for `--model` names. |

Manglings are `cross`, `plain`, `simple`, `itanium` and `msvc`. The
`n64` profile uses `plain`, like `cross` with source names for static
and group-local definitions. The last two match C++ names only for
scalars and pointers to scalars.

Data bases use `$gp` on MIPS or `r13` and `r2` on PowerPC. A target
without base-relative addressing rejects an entry. See the target
switches for [x86-64](targets.md#x86-64), [MIPS](targets.md#mips),
[AArch64](targets.md#aarch64) and [PowerPC](targets.md#powerpc).

A `-march` modifier enables a feature, as `-mFEATURE` would, or disables
one together with the features that require it, as `-mno-FEATURE` would,
in the order the modifiers appear: `-march=armv8-a+nofp+sve` enables `sve`
and, again, the `fp` and `simd` that it requires. Explicit `-mFEATURE` and
`-mno-FEATURE` options override the CPU's features and the modifiers alike.

Without `-target` or `-mprofile`, `cc` uses the default target configured at
build time; `cc --version` prints it. Explicit options override a profile's
settings, independently of their order. [targets.md](targets.md) describes
each target, profile, and target option.

Profiles, ABIs, link-name encodings, and optimization presets are declarative
models built into `cc`; the readable shipped definitions are in `model/`.
`--model=FILE` loads an additional model file, and `--model-path=DIR` adds a
directory in which to find `--model` names. [models.md](models.md) describes
the model format, which is unversioned and may change before 1.0.

An ABI or profile in that file may inherit a shipped entry. For example,
save the following as `board.xm` and compile with
`cc --model=board.xm -mprofile=board -S unit.x`. The profile keeps the
`n64` target and options and selects the derived ABI for calls.

```text
abi "board-calls" { inherits = "x32"; stack_alignment = 32; }
profile "board" { inherits = "n64"; abi = "board-calls"; }
```

`-ffixed-REG` reserves the storage named by the target register view `REG`
from automatic register assignment, including its aliases. It is repeatable;
its reservations add to `reserved_registers` in the selected profile and the
function's ABI model. An unknown register is an error. It does not change ABI
transport or explicit register operands. If an operation requires a reserved
compiler temporary and cannot use another register, compilation fails.
For example, `-ffixed-x18` reserves both `x18` and `w18` on AArch64.
MIPS can select other general registers for expansion staging when the
preferred registers are reserved. A register may still carry a value at its
fixed ABI endpoint.

| Option | Default | Effect |
| --- | --- | --- |
| `-fcheck-machine-writes` | off | Audit managed AArch64, MIPS and x86-64 register writes. Diagnose undeclared writes outside reserved or compiler-owned storage and, on x86-64, instruction sequences that overwrite another live value. |

## Optimization

Choose one preset. Without a preset or profile, `cc` uses `-O0`. Use
`--print-options` to see the result, including the source of each setting.
A preset changes neither floating-point semantics nor the public ABI or
instruction set.

| Option | Goal |
| --- | --- |
| `-O0` | Debug with local values in frame slots. |
| `-Og` | Debug with register allocation and simple optimizations. Keep ordinary calls, loop invariants and dead stores in place. |
| `-O1` | Optimize for speed with limited inlining and loop changes. |
| `-O2` | Optimize for speed, including scheduling, unrolling and vectorization. Enables strict aliasing. |
| `-O3` | Spend more compile time and code space on speed. |
| `-Os` | Optimize for size. Allow some growth to reduce work in loops. |
| `-Oz` | Minimize size, with tighter inlining and loop budgets. |
| `-O`, `-O=NAME` | Select `-O1` or any loaded [optimization preset](models.md). |

Explicit settings override the preset in either order. For example,
`-fno-inline-functions -O3` leaves called-once inlining on. To disable
both, use `-fno-inline`. A negative switch disables the named optimization.
Other optimizations can produce the same code. A limit by itself does
not enable the optimization it controls.

For options with values, the default column gives the `-O0` value
followed by any exceptions. For example,
**2 / 4 O2 O3** means 4 at `-O2` and `-O3` and 2 elsewhere. The tables
use the default ELF profiles. A value after a target name overrides all
seven presets on that target. Ranges include both ends. **off** for a
numeric budget means unset. Use `-fno-` with its name to unset it again.

- [Program semantics](#program-semantics) and [compile-time evaluation](#compile-time-evaluation)
- [Sections and addresses](#sections-and-addresses)
- [Inlining](#inlining) and [calls between functions](#calls-between-functions)
- [Expressions and memory](#expressions-and-memory), [branches](#branches), [loops](#loops) and [vectors](#vectors)
- [Instructions and registers](#instructions-and-registers), [stack frames](#stack-frames) and [code layout](#code-layout)
- [Sample profiles](#sample-profiles)

| Option | Default | Effect |
| --- | --- | --- |
| `-foptimize-for=GOAL` debug, speed, size, minimum-size | debug / speed O1 O2 O3 / size Os / minimum-size Oz | Change how the compiler weighs speed against code size. This leaves the individual switches and budgets alone. |
| `-fexpensive-optimizations` | O3 | Try more alternatives, including larger loop transformations. This can increase compilation time. |

Speed estimates use the tuning CPU's costs. Size estimates include data
such as jump table entries. Inspect the costs with `--print-costs`.
`cc` always emits freestanding code. It rejects hosted built-in controls
and the combined fast-math optimization level. Use `-O3 -ffast-math`
to request both.

### Program semantics

| Option | Default | Effect |
| --- | --- | --- |
| `-fbounds-trap` | off | Trap on an out-of-range array access or a null `out` or `inout` destination. See below. |
| `-fstrict-aliasing` | O2 O3 Os Oz | Assume accesses obey the [effective-type rules](spec.md#effective-type-and-aliasing). With this off, the optimizer cannot use type alone to rule out overlap. |
| `-fwrapv` | off | Make signed `+`, `-`, `*` and `<<` wrap modulo 2^N at run time and during compilation. Invalid shift counts and division of the minimum by −1 remain undefined. |

Bounds checks cover known fixed and variable array bounds. Pointer
subscripts have no inferred bound. `&a[n]` can
still form a one-past address. A bad access traps in place, after preceding
effects. A null channel or captured destination traps before access or
forwarding. Checks use `$::trap()` inline. `[[naked]]` and
`[[no_sanitize("bounds")]]` functions are exempt.

With strict aliasing, even accesses to members of the same type can be
independent if their enclosing records cannot overlap. Byte accesses
through `i8` or `u8` and types marked `[[may_alias]]` can access any type.
A byte member still belongs to its enclosing record. Signed and unsigned
variants count as one type, as do all pointer types.

#### Floating point

| Option | Default | Effect |
| --- | --- | --- |
| `-ffast-math` | off | Allow reassociation and set `-ffinite-math-only -fno-signed-zeros -ffp-contract=fast`. The negative form resets all three. |
| `-ffinite-math-only` | off | Assume floating values are finite. Code that tests for infinities or NaNs can lose those tests. |
| `-ffp-contract=MODE` off, on, fast | off | Allow a multiply and add to round once on hardware with fused operations. Only `fast` enables this optimization. `on` currently behaves like `off`. |
| `-ffp-exception-behavior=MODE` ignore, maytrap, strict | ignore | Control motion and removal of operations that may raise an exception the profile traps. |
| `-fsigned-zeros` | on | Preserve the distinction between positive and negative zero. |

The last command-line setting wins, including settings implied by
`-ffast-math`. In a [profile](models.md#profiles) individual settings
take precedence. Reassociation requires all exceptions except possibly
division by zero to be masked. Contraction requires masked overflow and
underflow.

The exception modes follow Clang. `ignore` assumes no enabled exception
occurs. `maytrap` forbids running an operation on a new path, but allows
reordering and deletion of unused results. `strict` also keeps order and
unused operations. `[[fp_exceptions(...)]]` overrides this per function.
All three agree when the profile masks all exceptions.

Even without fast math, `-ftree-ccp` can replace `x * 1`, `x / 1`,
`x + (-0.0)` or `x - (+0.0)` with `x`, preserving signed zero but
possibly leaving a signaling NaN unchanged. It can also absorb a negation
into subtraction, changing a NaN's sign. An identity that could trap stays
under `maytrap` or `strict`. With denormal results flushed, replacing
arithmetic by a copy requires a denormal-operand trap and `ignore`.

### Compile-time evaluation

| Option | Default | Effect |
| --- | --- | --- |
| `-feval-byte-limit=N` 0..1073741824 | 16777216 | Maximum bytes in one sequence or buffer. |
| `-feval-calls` | on | Try ordinary calls at compile time. Weak or [interposable](#sections-and-addresses) calls stay at run time. Required evaluation still uses the visible definition, even with this off. |
| `-feval-depth-limit=N` 1..512 | 256 | Maximum call depth and expansion nesting. |
| `-feval-memory-limit=N` 0..1073741824 | 67108864 | Maximum total bytes per evaluation. |
| `-feval-opportunistic-step-limit=N` 1..18446744073709551615 | 100000 | Instruction limit for optional evaluation. At the smaller of the two step limits the computation stays in the program. |
| `-feval-step-limit=N` 1..18446744073709551615 | 1000000 | Instruction limit per evaluation or macro expansion. Increase this for a required evaluation that exceeds its instruction budget. |
| `-fgeneric-depth-limit=N` 1..1024 | 128 | Maximum nesting of generic instantiations. |
| `-fgeneric-instance-limit=N` 1..1048576 | 4096 | Maximum instances of generic functions, records and unions per compilation. |

### Sections and addresses

| Option | Default | Effect |
| --- | --- | --- |
| `-fdata-sections` | off | Give each data object its own section so the linker can discard it separately. |
| `-fdirect-access-external-data` | off | Allow direct references to external data on x86-64 where position-independent code would use the global offset table (GOT). |
| `-ffunction-sections` | off | Give each function its own section. Its jump tables and ordinary constant pools use a corresponding read-only section. |
| `-fmerge-constants` | Og O1 O2 O3 Os Oz | Share equal strings within a source unit and emit mergeable ELF literal pools. COFF and Mach-O keep ordinary literal storage. |
| `-fpic`, `-fPIC` | off | Generate position-independent code for shared libraries. |
| `-fpie`, `-fPIE` | off | Generate position-independent code for an executable. Link it with `ld -pie`. |
| `-fplt` | on | Allow external calls through the procedure linkage table (PLT). On x86-64 and PowerPC, `-fno-plt` permits indirect calls through the GOT instead. |
| `-fsemantic-interposition` | on | With `-fPIC`, allow the loader to replace a default-visible `global` definition. Turning this off permits local binding. PIE assumes local binding. |
| `-fzero-init-in-data` | off | Put zero-valued static objects in initialized data so an image patcher can change them. Even `const` reads then use memory. |

Each uppercase spelling selects the same mode as its lowercase spelling.
Both position-independent modes select MIPS abicalls unless explicitly
disabled. See [Object formats](targets.md#object-formats) for section
names and [Linking](#linking) for section collection and dynamic links.

### Inlining

Inlining replaces a call with the body of its callee. It saves call overhead
and can expose constants, at a cost in code size and sometimes stack space.
Use [`--print-inlining`](#inlining-decisions-and-sizes) to see the decisions.

| Option | Default | Effect |
| --- | --- | --- |
| `-finline` | on | Permit discretionary inlining. Explicit `-finline` also enables `-finline-functions`. |
| `-finline-functions` | O1 O2 O3 Os Oz | Inline small functions under the ordinary budgets. |
| `-finline-functions-called-once` | O1 O2 O3 Os Oz | Inline a private function at its last direct call even beyond the ordinary budget if the original can go away. |
| `-fpartial-inlining` | O2 O3 | Copy a short return path into a loop and call the original helper on a miss. Requires ordinary inlining and scalar replacement. Disabled with sample profiles. |

Weak definitions, aliases and definitions the loader may replace cannot
supply a body for inlining. For other definitions `[[always_inline]]`
still applies with `-fno-inline`. `[[noinline]]` excludes discretionary
inlining. A function with a variable-length array inlines only when
required. A naked caller can
inline only `[[raw_inline]]` and `[[always_inline]]` functions. At minimum
size, both ordinary and called-once inlining together can also eliminate
a private wrapper called several times by one caller.

#### Per-call limits

| Option | Default | Effect |
| --- | --- | --- |
| `-finline-callee-growth=N` 0..1048576 | 0 | Allow growth beyond the per-call limit if inlining all remaining calls adds at most N instructions to the group, counting removal of the original. |
| `-finline-cold-ws-permille=N` 0..1000 | 0 | Restrict growth at profiled calls outside the hottest N thousandths of counts. Zero restricts only calls with zero count. |
| `-finline-growth-outside-loops=N` 0..1048576 | 1048576 / 40 O2 O3 / 0 Os Oz | Maximum growth at an ordinary call outside a loop. Zero requires no growth unless the callee-wide test passes. |
| `-finline-hot-limit=N` 0..1048576 | 0 / 72 O2 / 160 O3 | Raise the ordinary limit for [hot calls](#sample-profiles). Zero leaves the ordinary rules in force. |
| `-finline-large-function=N` 1..1048576 | 1048576 / 2700 O1 O2 O3 Os Oz | Above N instructions, charge a caller its size divided by N times the usual callee size and growth. |
| `-finline-limit=N` 0..1048576 | 36 / 14 O1 / 48 O2 O3 / 10 Os / 4 Oz | Maximum estimated instructions in an ordinary callee. An explicit limit also disables the extra allowance for exposing vector operations. |
| `-finline-once-growth=N` 0..1048576 | 10 | Maximum percentage growth above the largest original body in the inline chain for a large called-once result. |
| `-finline-once-insns=N` 0..1048576 | 2700 | Apply the called-once percentage limit above this result size. |

Counts are estimates after folding the arguments. Growth deducts the
call, argument and result transfers and eliminated local accesses. For
an `inline` callee double the per-call size and growth limits. The ordinary
expansion budget per caller is at least 12 instructions, otherwise 8 times
`-finline-limit` for speed, 4 times for size and twice for other goals.
Nested calls use their new caller's remaining budget and frequency.
Without samples, calls against `$::expect` or on paths ending in a trap
must leave the caller or group no larger.

Calls in loops must fit `-finline-limit` and, at size goals, also
`-finline-callee-growth`. A zero growth limit still allows copies paid
for by removing the original. Called-once inlining has its own rules.

Hot calls bypass these growth limits and the ordinary expansion budget.
Large-caller charges and group budgets still apply. A hot indirect call
can test for a target taken at least half the time and inline it, keeping
the indirect call as fallback. If the site accounts for at least 90% of
that function's executions, the called-once size threshold can apply.

#### Group budgets

| Option | Default | Effect |
| --- | --- | --- |
| `-finline-group-allowance=N` 0..18446744073709551615 | off | Use N estimated bytes without trial assemblies. Overrides growth and seed in either order. Reuse the allowance in an `inline-budget` record to repeat a fit. |
| `-finline-group-growth=BYTES` 0..18446744073709551615 | off | Limit function code growth per compilation group against a baseline with only cost-free discretionary expansions. |
| `-finline-group-seed=N` 0..18446744073709551615 | off | Start a positive byte budget at N estimated bytes. Keep that allowance if it fits, even with space left. Zero is valid. |
| `-finline-unit-growth=N` 0..10000 | off / 30 O2 / 40 O3 | Budget N percent of the estimated group size for ordinary and hot calls. A byte budget or allowance overrides this. |
| `-flarge-unit-insns=N` 0..1048576 | 4096 | Minimum group size in estimated instructions for percentage budgets, including constant specialization. |

The inliner takes calls with no estimated growth first, then ranks
savings by frequency and cost per unit of growth. Zero budget permits
only the first set. Required and called-once inlining have separate rules.
Partial inlining counts against byte budgets only.

A percentage budget takes one pass. A positive byte budget can assemble
the baseline and up to five trials, including a seed. A seed requires a
measurable baseline. Otherwise a group that cannot be assembled alone
uses estimates. The compiler reads no build history. Measured growth
includes cold parts and excludes padding between functions, other
sections and final link layout. Allow for these when sizing an image.

### Calls between functions

| Option | Default | Effect |
| --- | --- | --- |
| `-fipa-cp-clone` | O3 | Specialize private x86-64 functions for constant arguments. Matching calls share a copy. |
| `-fipa-cp-function-growth=N` 0..10000 | 100 | Limit the estimated size of a function's copies to N percent of its original size. |
| `-fipa-cp-unit-growth=N` 0..10000 | 10 | Limit all copies to N percent of group size, subject to `-flarge-unit-insns`. |
| `-fipa-modref` | O1 O2 O3 Os Oz | Track which memory a direct call can read, change or retain and whether the call returns. This can save reloads across calls. |
| `-fipa-pure-const` | O2 O3 Os Oz | Infer when a function has no effects besides its result. A call that always returns can disappear if its result is unused. |
| `-fipa-ra` | O2 O3 Os Oz | Keep values across a direct call in registers the callee leaves unchanged. |
| `-fipa-reference-addressable` | O1 O2 O3 Os Oz | Remove unread private objects and writes to them. Track objects inaccessible through pointers. |
| `-fipa-vrp` | O2 O3 Os Oz | Use integer argument ranges from direct private calls to simplify the callee. |
| `-fprivate-abi` | O2 O3 Os Oz | Choose an interface for functions reached only by direct calls in the group. Explicit and externally visible interfaces stay fixed. |

The compiler cannot infer call effects from weak definitions, aliases,
definitions the loader may replace, naked functions or functions that
can return twice. With `-fipa-pure-const -fipa-modref -ftree-fre`,
repeated calls can share a result when their arguments and the memory
they read stay unchanged.

Together `-fprivate-abi` and `-fipa-ra` can remove constant arguments
and unused results. Private `out` and `inout` results avoid reserved
registers and their aliases. Fixed ABI inputs still use their declared
registers. See [Direct call interfaces](#direct-call-interfaces).

Constant specialization emits at most four copies after the original,
named `NAME.const.I_V` with each argument index `I` and hexadecimal value
`V`. Both limits count entire copies, even if the original disappears.
Zero for either prevents cloning.

### Expressions and memory

| Option | Default | Effect |
| --- | --- | --- |
| `-fccp-rounds=N` 1..16 | 1 / 2 O2 Os Oz / 3 O3 | Limit repeated propagation of constants and the simplifications it makes possible. |
| `-fcode-hoisting` | O2 O3 Os Oz | Compute an expression shared by the arms of a branch once before the branch. |
| `-fdiv-by-constant` | Og O1 O2 O3 Os Oz | Replace integer division and remainder by constants with cheaper arithmetic. Floating division by a power of two can use an exact normal reciprocal. |
| `-ffold-constant-additions` | on | Combine successive additions and subtractions, as in `(x + 12) - 5`. Turning this off leaves other constant and address folding available. |
| `-fstore-merging` | O2 O3 Os Oz | Combine adjacent stores **and loads** into wider accesses in either byte order. Target alignment rules apply. Atomic and volatile widths stay fixed. |
| `-ftree-bit-ccp` | Og O1 O2 O3 Os Oz | Track known bits to remove masks, extensions and unused parts of integer operations. |
| `-ftree-ccp` | Og O1 O2 O3 Os Oz | Propagate constants, fold expressions and branches and resolve known indirect calls. See [Floating point](#floating-point) for identities. |
| `-ftree-copy-prop` | Og O1 O2 O3 Os Oz | Replace copies by their original values. |
| `-ftree-dce` | Og O1 O2 O3 Os Oz | Remove unused computations without side effects. |
| `-ftree-dse` | O1 O2 O3 Os Oz | Remove stores whose results cannot be read. |
| `-ftree-fre` | Og O1 O2 O3 Os Oz | Reuse an expression or load already available on every path. |
| `-ftree-pre` | O2 O3 | Compute missing values on some paths to avoid repeating work on others. A loop can reload only after a possible write. |
| `-ftree-reassoc` | O2 O3 Os Oz | Regroup integer expressions to expose constants or independent work. Signed wrapping uses `-fwrapv`. |
| `-ftree-sink` | O1 O2 O3 Os Oz | Delay computations and loads until the paths that need them. |
| `-ftree-slsr` | O2 O3 Os Oz | Replace multiplication by constants and index scaling with cheaper shifts, additions or subtractions. |
| `-ftree-sra` | O2 O3 Os Oz | Replace local records and arrays by individual values. Read-only initializers can move from the frame to a constant pool. |
| `-fwide-digit-division` | O2 O3 Os Oz | Use narrower hardware division for double-width integers in place of a bit-at-a-time loop. This trades space for speed. |

### Branches

| Option | Default | Effect |
| --- | --- | --- |
| `-fbit-tests` | O2 O3 Os Oz | Test membership in a set of case values with a bit mask. Independent of jump tables and packed results. |
| `-fif-conversion` | O2 O3 Os Oz | Replace branches with conditional values or combine short-circuit tests. This can execute more instructions on a predictable path. |
| `-fif-conversion-limit=N` 0..1024 | 6 / 12 O3 / 2 Os Oz | Limit the cost of operations made unconditional, including selects. |
| `-fif-conversion-memory-limit=N` 0..1024 | 6 / 12 O2 O3 Os Oz | For unpredictable tests of loaded data, allow the larger of the two limits. |
| `-fjump-tables` | Og O1 O2 O3 Os Oz | Dispatch a switch or chain of equality tests by an indirect jump through a read-only table. Disable this to avoid such jumps. |
| `-fthread-jumps` | O2 O3 Os Oz | Bypass branches whose outcome is known on a particular path. This can duplicate code. |
| `-fthread-jumps-limit=N` 0..1024 | 0 / 6 O2 O3 | Limit work copied per path, counting live results. Zero allows threading without estimated growth. |
| `-ftree-cfg-cleanup` | Og O1 O2 O3 Os Oz | Remove unreachable blocks and unnecessary transfers. |
| `-ftree-switch-conversion` | O2 O3 Os Oz | Replace switches selecting integer constants with arithmetic, packed bits or a table of results. Disabling jump tables still permits this. |
| `-ftree-tail-merge` | O2 O3 Os Oz | Share identical ends of paths before instruction selection. |

Preset conversion limits apply where the target can select without a
branch. Explicit limits also apply on other CPUs, including MIPS without
conditional moves. For size, AArch64 and x86-64 count bytes for simple
selections and cap speculation at two operations. Explicit `-fif-conversion`
requests the ordinary cost test. For speed on x86-64, either explicit limit
overrides the preference for a branch over costly selects. Simple range
tests can still combine with conversion off.

For speed on x86-64 and AArch64, a positive threading limit can also
give a hot computed goto its own branch site when the tuning CPU predicts
indirect branches by site.

### Loops

| Option | Default | Effect |
| --- | --- | --- |
| `-fivopts` | O2 O3 Os Oz | Share loop counters and replace repeated index arithmetic with running pointers. |
| `-floop-bounds-from-extents` | O1 O2 O3 Os Oz | Infer a bound from accesses to an array of known size. This relies on out-of-bounds accesses being undefined. |
| `-fmove-loop-invariants` | O1 O2 O3 Os Oz | Compute values that do not change during a loop once before it. A repeatedly updated value can stay in a register until loop exit. |
| `-fpeel-limit=N` 0..4096 | 0 / 72 O2 Os Oz / 192 O3 | Limit the operations left in all copies of a completely peeled loop. |
| `-fpeel-loops` | O2 O3 | Replace a short loop with a copy of its body for each iteration. This can expose constant indices and remove loop control. |
| `-fpeel-times=N` 0..4096 | 16 | Limit the iterations copied by complete peeling, counting accesses for an array-derived bound. |
| `-fsize-loop-growth=N` 0..64 | 0 / 2 Os | For size goals, allow N extra instructions per instruction saved on each iteration by using a running pointer. |
| `-ftree-loop-distribute-patterns` | O2 O3 Os Oz | Recognize fills, bit counts and bounded searches and replace loops with inline operations. No library call is introduced. |
| `-ftree-loop-rotate` | O2 O3 Os Oz | Test continuation at the bottom of the loop. A guard can skip the first pass. Size goals avoid adding the guard. |
| `-funroll-factor=N` 1..16 | 2 / 4 O2 O3 / AArch64 6 | Maximum number of original iterations per unrolled iteration. |
| `-funroll-loops` | O2 O3 | Run several iterations per test. This saves branches and exposes independent work at the cost of larger code and sometimes a remainder loop. |
| `-funroll-register-pressure` | O2 O3 Os Oz | Limit unrolling by the registers the copies need in each register bank. Turning it off can increase spills. |

At size goals with `-mrisc-cisc-balance` above 50, a literal or simple
address moves out only with another computation. This keeps immediate
operands and displacements available in the loop.

Peeling and unrolling are independent. Speed optimizations can exceed
preset peeling limits when the copies simplify or pack well. Explicit
and profile limits are hard bounds. With [samples](#sample-profiles),
speed builds unroll hot loops and require a hot entry for peeling that
adds more than one instruction fetch group.

### Vectors

| Option | Default | Effect |
| --- | --- | --- |
| `-ftree-early-exit-vectorize` | O3 | Search integer arrays a vector at a time and locate the first mismatch with scalar code. Reads stay inside known storage. Searches through arbitrary pointers stay scalar. |
| `-ftree-loop-vectorize` | O2 O3 Os Oz | Process several loop iterations together, including elementwise operations, sums, extrema and bitwise reductions. Short or overlapping ranges can use scalar code. |
| `-ftree-slp-vectorize` | O2 O3 Os Oz | Pack independent straight-line operations into vector instructions. This can apply even with loop vectorization off. |
| `-fvect-cost-model=MODEL` dynamic, very-cheap | dynamic | For contiguous elementwise loops, `dynamic` includes setup, checks and tails in the cost. `very-cheap` requires exact groups and no run-time checks. |
| `-fvector-combine` | O2 O3 Os Oz | Combine vector operations and move repeated vector work out of loops. |
| `-fvector-interleave=N` 1..16 | 2 / 4 O2 O3 / AArch64 4 | Maximum vectors per main iteration of packed reductions and store loops. |
| `-fvector-loop-growth=N` 0..4096 | 96 / 192 O3 | Maximum estimated extra instructions per vectorized elementwise loop, including checks and cleanup. Zero disables these plans. |
| `-fvector-max-alias-checks=N` 0..64 | 4 / 8 O3 | Maximum run-time dependence checks per such loop. Zero requires independence known at compile time. |

The instruction set and tuning costs determine the width. Even without
SIMD, byte and halfword operations can share an integer register.
PowerPC can pack two `f32` values with [paired singles](targets.md#paired-singles).

A loop on an explicitly unlikely path or entered less than once per
eight calls in the [profile](#sample-profiles) stays scalar. With
`dynamic`, checks can select a vector path that skips cleanup when
vectors cover the range. Widening stores that might overwrite later
inputs require disjoint ranges on that path.

Integer reductions preserve the low bits even if partial sums overflow.
A signed 16-bit product shifted right by 15 and narrowed to 16 bits
keeps the low result without rounding or saturation. Floating sums keep
addition order unless reassociation is enabled. Independent floating
accumulators and packed floating extrema require reassociation.

### Instructions and registers

Register pressure is the number of values needed at once. Keeping a
result across a loop or a call can save work but occupy a register for
longer. When too many values compete, the compiler can spill some to the
stack, use another register bank or recompute them. Reserving registers
with `-ffixed-REG` leaves fewer available.

| Option | Default | Effect |
| --- | --- | --- |
| `-fcombine-addresses` | Og O1 O2 O3 Os Oz | Fold address calculations into memory operands. |
| `-fcompare-branch-fusion` | Og O1 O2 O3 Os Oz | Combine comparisons with branches or reuse condition flags. |
| `-fcompare-select-fusion` | O2 O3 Os Oz | Combine comparisons with conditional selects. |
| `-fcprop-registers` | Og O1 O2 O3 Os Oz | Give copies the same register where possible and remove redundant register moves. |
| `-fcrossjumping` | O2 O3 Os Oz | Share identical instruction tails after register allocation. A shared tail can cost an extra jump. |
| `-fdelayed-branch` | O1 O2 O3 Os Oz | Fill MIPS branch, call and return delay slots with useful work. Independent of latency scheduling. |
| `-ffold-frame-offsets` | on | Fold constant offsets into stack addresses after frame layout with `-fcombine-addresses`. Other address folding is independent. |
| `-ffold-memory-operands` | O2 O3 Os Oz | Use an x86-64 memory operand in place of a separate load. |
| `-fmachine-combine` | Og O1 O2 O3 Os Oz | Combine operations into cheaper target instructions. |
| `-fmachine-cse` | O2 O3 Os Oz | Reuse repeated machine computations. |
| `-fmachine-dce` | Og O1 O2 O3 Os Oz | Delete unused machine computations. |
| `-fmachine-load-cse` | O2 O3 Os Oz | Reuse repeated nonvolatile loads after instruction selection. |
| `-fpeephole2` | O1 O2 O3 Os Oz | Simplify short instruction sequences, including [bit operations](targets.md#bit-intrinsics). |
| `-fregister-allocation` | Og O1 O2 O3 Os Oz | Keep local values in registers. With this off, managed code uses frame slots for values between operations. |
| `-frematerialize` | O2 O3 Os Oz | Recompute cheap constants and addresses to save spill traffic. On x86-64 this includes restoring them after calls at size goals. |
| `-frename-registers` | O2 O3 Os Oz | Use a different free register to break false dependencies after allocation, notably on MIPS and AArch64. |
| `-fschedule-insns` | O2 O3 Os Oz | Reorder instructions before register allocation to overlap independent work. On AArch64 this also groups memory accesses for pairing. |
| `-fschedule-insns2` | O2 O3 Os Oz | Reorder instructions after allocation to reduce stalls using the tuning CPU's instruction costs. |
| `-fspill-to-registers` | O1 O2 O3 Os Oz | On MIPS, spill to a free register of another bank when cheaper than a stack slot. Other targets use stack slots. |

On x86-64 ELF at size goals, `-fpeephole2` can use a register save
and restore for call alignment. Without red-zone storage a push and
pop can also shorten a small immediate or a copy between low registers.

Disabling scheduling leaves required hazard separation in place. See
[MIPS](targets.md#mips), [AArch64](targets.md#aarch64-code-generation)
and [PowerPC](targets.md#powerpc) for CPU and instruction restrictions.

### Stack frames

| Option | Default | Effect |
| --- | --- | --- |
| `-felide-noreturn-saves` | O1 O2 O3 Os Oz | Omit saves for register changes confined to paths that cannot return. Unwind tables or platform unwinding keep the saves. |
| `-fomit-frame-pointer` | Og O1 O2 O3 Os Oz | Free the frame pointer for other uses when the target can address the frame without it. |
| `-foptimize-sibling-calls` | O1 O2 O3 Os Oz | Return through a jump to the callee when its interface permits. This can remove a frame from backtraces. `[[musttail]]` applies either way. |
| `-fshrink-wrap` | O1 O2 O3 Os Oz | Set up a frame and save registers only on paths that need them. With this off the prologue runs at entry. |
| `-fshrink-wrap-separate` | O1 O2 O3 Os Oz | With shrink-wrapping, save registers or pairs separately on MIPS and AArch64. x86-64 moves the frame as a whole. |
| `-fstack-reuse=MODE` all, named_vars, none | none / all O1 O2 O3 Os Oz | Share frame storage across disjoint object lifetimes. `all` includes temporaries, `named_vars` only declared objects and `none` neither. |

Block exit or return from an inlined call ends the corresponding lifetimes.
Explicit `stack` objects and objects whose creation a jump bypasses keep
separate storage. A call to a `[[returns_twice]]` function prevents object
sharing. Spill slots can be reused even at `-O0`. See also
[Debugging information](#debugging-information).

### Code layout

| Option | Default | Effect |
| --- | --- | --- |
| `-falign-functions=N` 0..65536 | 0 | Align functions to N bytes. Zero uses the target and tuning policy. |
| `-falign-loops=N` 0..65536 | 0 / 16 O1 O2 O3 | Pad hot x86-64 loop headers to N bytes. Zero disables padding. |
| `-freorder-blocks` | Og O1 O2 O3 Os Oz | Arrange blocks so likely successors follow one another. Profiles guide placement. Without samples the compiler estimates frequencies. |
| `-freorder-blocks-and-partition` | O2 O3 | Split seldom executed blocks into a local `NAME.cold` function in a separate ELF section. Requires a matching sample profile. |

Both alignments must be zero or powers of two. Bare `-falign-loops`
selects 16. Padding takes space even when no instruction executes it.
Partitioning adds jumps between the parts. Named-section, naked, cold,
COMDAT and patched functions stay whole. MIPS also keeps functions
whole with abicalls, PIC, long calls or the large code model.

### Sample profiles

| Option | Default | Effect |
| --- | --- | --- |
| `-fprofile-sample-capture` | off | Emit a non-allocated [probe map](targets.md#elf-sample-probe-map) for managed functions. Requires native MIPS ELF. Compatible with `-g` and either profile format. |
| `-fprofile-sample-module=ID` | empty | Name the module in local probe identities. Use the same ID for capture and use, distinct IDs for modules sharing local symbols. |
| `-fprofile-sample-use=FILE` | empty | Read execution counts from an LLVM line profile or a Cross probe profile. Without a record the compiler uses static estimates. |

Counts guide inlining, loop expansion, block placement and splitting.
On MIPS they also guide register allocation, placement of register saves,
delay slots and private interfaces. Managed ELF functions carry
[block counts](targets.md#object-formats) for the linker, including both
parts of a split function.

To find the hot working set, sort counts across the profile from largest
to smallest until their sum reaches 99% of the total. Include ties at
the cutoff. Zero counts are cold. The cold inlining limit can choose a
different percentile. A call with no matching function record uses the
ordinary budgets. A cold call can inline if it adds nothing to the caller
or the group.

#### Line sample text

A profiler or emulator can use a `-g` build's line table to write LLVM
sample text. Both `cc` and `ld` recognize gzip and zstd by the file's
first bytes. Each function has one record.

```text
NAME:TOTAL:HEAD
 OFFSET[.DISCRIMINATOR]: COUNT [TARGET:COUNT ...]
 OFFSET[.DISCRIMINATOR]: CALLEE:TOTAL
  OFFSET[.DISCRIMINATOR]: COUNT
```

- `NAME` is the function's link name, the symbol its code has; `TOTAL` and
  `HEAD` count all its samples and those at its entry.
- A body line is indented by one space more than the record it belongs to.
  `OFFSET` is a line of the function minus the line it is declared on (the
  line that `DW_AT_decl_line` gives), zero for code written before that line,
  which Cross does not read a count for.
  `DISCRIMINATOR` (zero when left out) tells apart code of different blocks
  on one line; `-g` writes the same numbers in the line table. `COUNT` is how
  often code with that line and discriminator ran; a block counts the largest
  count of its code. `TARGET:COUNT` items name the functions that the code on
  that line called and how often, as a sampling profiler records them for
  indirect calls too; `cc` reads the counts of calls from them, and `ld`
  reads them as calls ([Linking](#linking), code order).
- A line `OFFSET[.DISCRIMINATOR]: CALLEE:TOTAL` holds the counts of the call
  on that line that the function inlined: its lines follow, indented by one
  more space, with offsets from `CALLEE`'s declaration line. They count only
  where the compilation inlines `CALLEE` at that call too.
- Separate items by single spaces. Empty lines and unrecognized metadata
  lines (beginning with `!` after indentation) are ignored. A top-level
  `!CrossProbeVersion` selects [probe sample text](#probe-sample-text)
  for that record and its children.

By default, `cc` matches line records by link name. When a model numbers
repeated local names, adding a header to an earlier source unit can change
which copy of a helper has a given name. To match by identity instead,
write one `!CrossFunctionId: ID` anywhere in the record, indented like its
body lines. Each nested record can independently supply its own identity.

```text
update:300:100
 2: io::put.4:200
  1: 100
  2: 100
  !CrossFunctionId: @inc%2Fio.x/io%3A%3Aput
 !CrossFunctionId: update
```

A local function's ID is `@FILE/NAME`. Use the declaration file
(`DW_AT_decl_file`), as given on the command line or found by inclusion,
after `-ffile-prefix-map`. Normalize the path lexically relative to the
compilation directory `.`, removing redundant `./` components. Use the
link name before the mangling's `local` rule adds a numeric suffix and
omit the default static mangling's `__cross_static_HASH_` prefix.
A global function's ID is its link symbol. Escape each component, including
a global symbol, exactly as for probes. Write each byte outside ASCII
letters, digits, dot, underscore and hyphen as `%HH` with uppercase hex
digits. Compiler-generated copies, including constant specializations and
cold parts, share their origin's ID. These IDs are independent of `-g`.

A top-level ID selects every definition with that identity, including
out-of-line copies of a header definition. A nested ID selects the callee
at the specified call site within its parent's record. Repeated records
with the same key add up, with nested records counted separately per parent
and call site. `TARGET:COUNT` always uses a link name. For line profiles,
`ld` uses the printed link names of the functions in its input objects.

Before optimization, `cc` ignores a stale line record with a note naming
the function (`-Wno-profile-mismatch` silences the note). Count each
distinct positive offset with samples once, including calls. The record
is stale if at least two such offsets lie past the closing brace without
matching code, at most half the sampled offsets match code, and they
cover at most half the function's nonzero code offsets. A sampled direct
call or inline call matching both offset and callee keeps the record.

A malformed line is an error at its line of `FILE`. Unmatched lines and
functions are ignored. Missing block counts are inferred from surrounding
flow. A line sample can cover a whole branch. A block with its own positive
samples stays hot for partitioning. A small positive inferred count can
still move to the cold section.

A call ran as often as its line's `TARGET:COUNT` items give its callee, or
else as the line's largest count, where an inlined call of the callee on that
line counts the count of its first line; a call on a line without a count
never ran. Code that a compilation inlines where the profiled program called
its function counts by the function's own record, in proportion to the
call's count over the record's `HEAD`, and code on a line without a count of
its own, where the profiled program inlined calls, as often as they ran.
If the call has a positive count and neither an inline record nor a
usable record of the callee exists, the inlined body stays unprofiled.
The absence of those samples alone cannot move it to a cold section.

### Probe sample text

Cross accepts version 1 probe records in the same indented text format.
The version applies to the whole tree under a function header.

```text
update:50300:12000
 1.564951817: 12000
 4.3916446811: 300
 7: helper:8000
  1.28190477: 8000
  2.901882364: 250
  !CrossFunctionId: @driver.x/helper
  !CFGChecksum: 178945021154988
 9: 5000 reserve:5000
 !CrossProbeVersion: 1
 !CrossFunctionId: update
 !CFGChecksum: 157147195521107
```

Each body key is a positive probe ID. A block's key may add a dot and the
block's fingerprint, a positive 32-bit integer that `ld
--dump-sample-probes` prints. Blocks and calls share one ID space per
function. Cross numbers the
canonical managed MIR before inlining, starting at the entry and visiting
blocks breadth first in terminator successor order. Each block takes one
ID followed by its calls in instruction order. An inline record's key
names the parent call probe. The root's `HEAD` counts the physical entry.
Probe 1 counts an inline record's entry. Counts and checksums are unsigned
64-bit decimal integers. An omitted observation is unknown. An explicit
zero is an observation.

Each root and inline record supplies exactly one `!CrossFunctionId` and
one `!CFGChecksum`. The version 1 checksum combines the ordered MIR CFG
and probe sites with a normalized fingerprint of the MIR operations and
operands. Source coordinates do not participate. The printed function
name identifies the symbol for display. Cross matches by the logical ID
and checksum. Call target tokens use the callee's logical ID when known.

An external function's ID is its link symbol. A local function's ID has
the form `@MODULE/SYMBOL`. The module defaults to the normalized source
unit path relative to the compiler's working directory. For an absolute
path outside that directory, the default is the file name. Use
`-fprofile-sample-module=ID` to keep the identity stable when compiling
through different directory layouts or when the default would collide.
A named compilation group appends `@GROUP` to the module. The local symbol
leaves out the source-unit hash of the default Cross static mangling.
Each token component escapes bytes outside ASCII letters, digits, dot,
underscore and hyphen as `%HH` using uppercase hex.

Repeated roots add counts only when their IDs and checksums match. Inline
records also require the same parent record and call probe. Different
checksums remain separate variants.

A function that changed since the capture, such as the release version of
a function measured in a debug build, has another checksum. If its record
has fingerprints, Cross uses the counts of the blocks and calls that are
still there. A block is recognized by its fingerprint, which describes the
block's own operations, a call by its callee, and a changed block by its
position between recognized neighbors. Of several records Cross takes
the one with the largest total. A record without fingerprints, or whose
recognized probes hold less than half of its counts, is stale: `cc` and `ld`
ignore it with a note (`-Wno-profile-mismatch` silences that of `cc`). CFG
flow supplies the counts of new blocks.

When a probe count
covers several MIR blocks, counts measured independently at those blocks
or at their straight-line neighbors account for their shares first.
The remaining count is divided among the other copies.

The working set uses the whole profile. Where the compilation defines
a sampled function, its checksum selects the root or inline variant.
Other identities contribute when their variant is unambiguous. A producer
that uses a common sample population across profiles can precede the
records with `!CrossWorkingSet: PERMILLE:COUNT`, once per percentile
from 1 to 1000. Cross uses that cutoff for the corresponding inlining
percentile. The cutoff affects inlining policy and does not supply counts
for any function or call.

A file containing probe records selects probe lookup. To use line
attribution, pass a file containing only line records.

Build the capture with `-fprofile-sample-capture`, keeping the same code
generation flags as the executable to be measured. Keep `-g` to collect
line records from the same build. `ld` writes the profile from how often
each instruction ran, which an emulator or a simulator can count:

```sh
ld --print-sample-profile app.elf --sample-counts=run1.txt \
    --sample-counts=run2.txt > app.prof
```

A line of the counts has a hexadecimal address, a decimal count and any
further fields, which are ignored, as are empty lines and lines that begin
with `#`. A line `CALL->TARGET COUNT` counts how often the call instruction
at one hexadecimal address reached the function at another. `ld` then names
the targets of indirect calls in the profile. The file may be compressed
with zstd or gzip. Counts of several runs add up. If an ELF file contains
overlays that share addresses, name those that were in memory after the
file, `run1.txt,images=main:level1`, as for [cache placement](#linking);
without a name, code at shared addresses gets no counts. A probe of a
function that ran counts zero if its instruction did not run.

To write a profile with other tools, use `ld --dump-sample-probes ELF` for
each resident or overlay ELF and join the anchors to the counts. The [ELF map
and dump format](targets.md#elf-sample-probe-map) define how to group copies.

## Debugging information

| Option | Default | Effect |
| --- | --- | --- |
| `-g`, `-g=NAME` | empty | Emit the profile's debug information (normally `dwarf`) or select a loaded debug entry by name. |
| `-g0` | default | Omit debugging information. |

The last of these options counts. The shipped `dwarf` entry emits DWARF 5:
line tables, call-frame information in the unloaded `.debug_frame` section,
and the compile unit
with its namespaces, functions, the calls inlined into them, variables, and
types. `dwarf-lines` emits only the line tables, the inlined calls, and the
call-frame information, and [models.md](models.md#debug-entries) describes
entries of your own. Unwind tables are independent of these frames. For
example, `-g -funwind-tables -funwind-format=cfi` emits both `.debug_frame`
and `.eh_frame` on ELF.

A variable is described where its current value is. An object in memory,
which every local is at `-O0` and an object whose address is taken is at any
level, has one frame location. A variable whose value the optimizer keeps in
registers is, at each instruction, in the register that still holds its
value, in the frame home of a value without a register or
of one that a call saves around itself, or a known constant; such a variable
has a location list in `.debug_loclists`. A register or frame home can
remain valid past the last use and across a block boundary when all incoming
paths preserve the same value there. A spill or call-save cell is valid once
a store establishes its contents and until another write invalidates it.
On MIPS the cell can remain valid after a reload into either register bank.
An integer literal can remain available after the compiler removes its
unused computation.
For a record returned in registers, each intact result register can
describe all the bytes it carries. After that register is overwritten,
available fields can still have individual locations.

On ELF and COFF, an unmodified by-value parameter passed entirely in
registers can use its incoming register contents when its current location
is unavailable. This also applies to unread parameters and parameters split
across registers. The compiler describes the values of register arguments
at direct calls where it can reconstruct them from constants, incoming
arguments or preserved storage. It can also describe address-sized or
narrower integer arithmetic and bitwise operations on constants and values
that remain readable in the caller's registers or frame cells. A debugger can
use that call-site
information to recover incoming values. Where recovery is unavailable,
the debugger may report a variable as optimized out.

An out-of-line definition and its inlined calls refer to the same abstract
function and source declarations. Each inlined call has its own parameter
and local entries within its concrete scope. They use the caller's frame
and track values across instructions that preserve them. An unchanged
inline parameter supplied by a known constant or an incoming argument can
have a location throughout the inline scope. Split integers and scalarized
records can use composite locations with pieces in object-offset order.
In a copied loop iteration or a threaded branch, assignments describe the
values computed on that path. A packed iteration can leave a scalar local
unavailable when its lanes hold different values. A local name or typedef is
visible from its declaration within its lexical scope. Each inline copy has
its own scopes.

### Unwinding

| Option | Default | Effect |
| --- | --- | --- |
| `-fasynchronous-unwind-tables` | off | Emit unwind tables valid at instruction boundaries. Requires a format that describes ranges. |
| `-funwind-format=NAME` | cfi | Override the profile's [unwind entry](models.md#unwind-entries) for either table option. COFF defaults to `seh`. Selecting a format alone leaves tables off. |
| `-funwind-model=MODE` none, platform | none | With `platform`, preserve frame state for a platform unwinder even without tables. `none` permits elision on nonreturning paths. |
| `-funwind-tables` | off | Emit unwind tables without linking an unwinder. |

With `-felide-noreturn-saves`, a register changed only on a path
that cannot return needs no save, including a link register overwritten
by a nonreturning call. Any returning path or unknown transfer keeps
the necessary saves. For a function with no return, call-frame information
marks omitted values undefined. See [Stack frames](#stack-frames).

### Using a debugger

Debuggers read the compile unit as C++, so qualified names work as in
`break app::run`, which also stops in the inlined copies, and backtraces show
them. A function definition carries its link name only under a mangling that
sets `debug_linkage_names` ([models.md](models.md#mangling-entries)), such as
`itanium`, and the declaration of a called external function always carries
it. Generic instances and the specialized copies of a function carry the
function's own name. Rows of one line
written for different blocks carry different discriminators, which
[sample profiles](#sample-profiles) read. An instruction with a source
position in an inlined call belongs to that call and all its enclosing
calls. When the inline scope changes without a source position, line zero
ends the previous attribution, and the code of a function or of its cold part
starts at line zero when its first instruction has none. `-g` never changes
the generated code.
Paths in the debugging information are the inputs as written,
after `-ffile-prefix-map`, and the compilation directory is `.`, so the
output does not depend on the working directory. `-g` is an error with
`-emit-llvm` and `-emit-gimple`. [targets.md](targets.md) states what each
object format and target describes.

## Warnings

`-WNAME` enables a warning and `-Wno-NAME` disables it. Warnings never change
the output. The groups `-Wall`, `-Wextra`, and `-Wunused` enable several
warnings at once, as in GCC; a warning that the command line names itself
keeps that setting whatever groups it also enables, wherever they appear, so
`-Wno-unused-parameter -Wall -Wextra` leaves parameters unchecked.

| Warning | Default | Enabled by | Reports |
| --- | --- | --- | --- |
| `-Waddress-of-packed-member` | on | — | Taking the address of a packed member that may be under-aligned. |
| `-Waligned-typedef-size` | on | — | A typedef's requested alignment increases its size beyond its record's size; put `[[aligned(...)]]` after the record's tag to align the record itself. |
| `-Wall` | off | — | Enable the warnings marked `-Wall` below, including the unused group. |
| `-Warray-bounds` | off | `-Wall` | A constant subscript outside its array or a nonzero or variable index on a single object such as `(&p->x)[i]`. One-past addresses are allowed. |
| `-Wcast-function-type` | off | `-Wextra` | An explicit cast between function pointers whose callable types are incompatible. This includes differences in result or parameter types, parameter modes, ABI, variadicness, or manual locations, clobbers, and stack cleanup. |
| `-Wconversion` | off | — | An implicit integer conversion that may change a value: in an initializer, an assignment, an argument, or a `return`. |
| `-Wcpp` | on | — | `#warning` directives. |
| `-Wenum-conversion` | off | — | An integer or another enumeration in an initializer, assignment, argument, return, case or comparison expecting this enumeration. |
| `-Werror`, `-Werror=NAME` | off | — | Treat warnings as errors. `-Werror=NAME` also enables NAME. `-Wno-error=NAME` exempts it without enabling it. |
| `-Wextra` | off | — | Enable the warnings marked `-Wextra` below. Combine with `-Wunused` for unused parameters. |
| `-Wfatal-errors` | off | — | Stop at the first error, including a promoted warning. |
| `-Wfloat-conversion` | off | `-Wconversion` | An implicit conversion from a floating type to an integer or to a narrower floating type. |
| `-Wformat` | off | `-Wall` | Arguments that fail a [format check](language.md#abis-and-interoperability) or a [call checker](metaprogramming.md#call-checkers) for this warning. |
| `-Wimplicit-fallthrough` | off | `-Wextra` | A statement that can complete normally before a `case` or `default` label of the same `switch`. |
| `-Wint-to-pointer-cast` | off | — | An explicit cast to an object or function pointer from an integer type other than `uptr` or `iptr`. A source-constant integer zero is exempt. A nonzero literal address is checked. |
| `-Winvalid-noreturn` | on | — | Control may reach the closing brace of a `[[noreturn]]` function. |
| `-Wmaybe-uninitialized` | off | `-Wuninitialized` | A read of a scalar of a local object that some path to the read leaves unassigned. |
| `-Wmissing-field-initializers` | off | `-Wextra` | The first trailing member omitted by a positional structure initializer, at each brace level. An empty list, a single scalar zero, a base, or a designator suppresses the warning for that level. |
| `-Wnaked-tail-clobbers` | on | — | A naked `[[musttail]]` jumps to a returning callee whose interface or declared clobbers allow it to change a register the caller promises to keep. |
| `-Wnamespace-shadow` | off | — | A relative name use resolves to a namespace member that hides a top-level declaration of the same spelling. The diagnostic gives the selected name and the absolute spelling for the top-level declaration. |
| `-Wpointer-to-int-cast` | off | — | An explicit cast from an object or function pointer to an integer type other than `uptr` or `iptr`, even when the integer matches the target's pointer width. |
| `-Wprofile-mismatch` | on | — | Notes about ignored stale line and probe records of a [sample profile](#sample-profiles). These remain notes under `-Werror`. |
| `-Wreturn-type` | off | `-Wall` | Control may reach the closing brace of a non-`void` function. A switch without a default can leave the switch even when every named enumerator has a case. |
| `-Wsign-compare` | off | `-Wextra` | A comparison that converts a signed operand to an unsigned type, unless the operand is known to be nonnegative. |
| `-Wsign-conversion` | off | `-Wconversion` | An implicit integer conversion that may change the sign of a value. |
| `-Wuninitialized` | off | `-Wall` or `-Wextra` | A read of a scalar of a local object that no path to the read assigns. |
| `-Wunreachable-code` | on | — | The first unreachable statement after control ends in a block. A note identifies the exit. A label starts a new run. |
| `-Wunused` | off | `-Wall` | Enable warnings about unused variables and functions. Parameters also require `-Wextra`. |
| `-Wunused-but-set-variable` | off | `-Wunused` | A local assigned after declaration but never read. Assignments, increments and `out` arguments count as writes. |
| `-Wunused-function` | off | `-Wunused` | A `static` function definition that nothing outside its own definition uses. Inline, translation-only, and generic functions do not count. |
| `-Wunused-parameter` | off | `-Wunused` and `-Wextra` | A parameter of a function definition that the body does not use. Unnamed parameters, the parameter of a macro, syntax expander, or call checker, and those of `[[naked]]` functions do not count. |
| `-Wunused-variable` | off | `-Wunused` | A local variable that nothing uses, and a `static` object outside functions that nothing uses; a `const` one only in the input file itself, not in a file it includes. |
| `-Wvarargs` | on | — | Passing a possibly consumed record binding again without assignment or `$::variadic_start`, or directly returning a binding or copy that points into the current frame. |

| Option | Effect |
| --- | --- |
| `-w` | Suppress all warnings. |

Unreachable runs exclude empty statements, static assertions and
declarations without automatic initialization. Exits include jumps,
returns, traps, nonreturning calls or instructions, branches with no
fallthrough and constant-true loops without a break. A switch needs a
default and no escaping break. Array bounds checks skip branches excluded
by a constant condition. A naked function's register write counts as used
if it reaches a raw exit or outgoing jump, even after scope exit.

For enumeration conversions, casts, constant zero and arithmetic or
bitwise `+`, `-`, `|`, `&` and `^` with the enumeration on the left
are accepted. An enumerator can be compared with an integer. Restarting
a variadic binding starts at the first unnamed argument.

For `-Wcast-function-type`, a cast to `void (*)()` may erase the signature if
both types use the same ABI, are nonvariadic, and use automatic locations,
caller cleanup, and no extra clobbers. A cast from that carrier type to a
different callable type is checked normally.

`[[maybe_unused]]` on a variable, parameter, or function and
`[[fallthrough]];` before a label mark the intended cases
([language.md](language.md#other-attributes)). `-Wimplicit-fallthrough`
recognizes only the attribute, as in GCC's strictest mode. Comments
never matter. Conversions of constants are reported only when they change the
value: `u8 x = 200;` is quiet and `u8 x = 300;` is not. Initializers and
assertions outside functions are checked too. A compound assignment checks
the conversion of the operation's result back to its destination type. A
brace initializer checks each entry against the type it initializes.

`-Wuninitialized` and `-Wmaybe-uninitialized` check the automatic objects of
each function with the assignment proof that also checks `out` parameters
([spec.md](spec.md#assignment-of-objects)), before optimization, so `-O` does
not change what they report. A read at a run-time index is reported only when
no path assigns any part of the object. A store at a run-time index counts as
assigning the whole object, as does passing its address to a call or storing
the address in memory, and copying a whole record or array reads none of its
scalars. Like C# and Java, the proof evaluates no condition other than a
translation-time constant, so an object that only a loop assigns is reported
by `-Wmaybe-uninitialized` even when the loop always runs. A register object
bound to a named register is not checked. Each object is reported at its first
such read, with a note at its declaration; when a path on which the read is
unassigned passes through a computed `goto`, notes also show that `goto` and
the label it reaches. A note about code that an expansion generated shows the
source token that the code was copied from, if any, and otherwise the
expansion.

Warnings name their controlling option. A profile can set warnings, for
example `w.all = true`. Use `--print-options=warning` to see the result.
Promotion preserves diagnostic order and lets evaluation and lowering
checks run on valid input. The command fails without publishing assembly,
objects, dependencies or evaluation output. A source or evaluation error
still stops stages that need valid input. Repeated machine selection errors
at one macro invocation are reported once.

An unknown `-WNAME` is an error. As in GCC, an unknown `-Wno-NAME` is accepted
and noted only when the compilation reports a diagnostic that it may have been
meant to silence, so a build can pass the same `-Wno-` options to Cross and to
C compilers.

## Preprocessing

`cpp` and `cc -E` emit Cross. Both tools accept the following options
and share the [target](#targets-abis-and-profiles), model and
[warning](#warnings) settings.

| Option | Effect |
| --- | --- |
| `-D NAME[=VALUE]` | Define a macro. The omitted value is 1. |
| `-U NAME` | Undefine a macro. Macro options apply in order. |
| `-I DIR` | Add an include directory. |
| `-isystem DIR` | Search DIR after all `-I` directories. |
| `-imacros FILE` | Read macros from FILE before the forced includes. Discard its text. |
| `-include FILE` | Process FILE before each input. |
| `-M`, `-MM` | Write Make dependencies only. Both include system headers. |
| `-MD`, `-MMD` | Also write Make dependencies beside the output. Both include system headers. |
| `-MF FILE` | Name the dependency file. Use `-` for standard output. |
| `-MT TARGET`, `-MQ TARGET` | Set the Make target literally or with Make quoting. |
| `-MP` | Add an empty rule for each prerequisite except primary inputs, so deleted headers do not stop Make. |

| Option | Default | Effect |
| --- | --- | --- |
| `-ffile-prefix-map=OLD=NEW` | empty | Replace a file prefix in `$::source::file`, internal symbols and debug information. Last matching map wins. |

Quoted includes search the including file's directory first. Angle
includes use only the explicit search paths. Forced includes and macro
files start in the working directory. No include directories are implicit.

Line markers and diagnostics keep presumed names. Dependencies use
actual paths, including `$::embed` inputs. `cpp` writes one rule per
input. `cc` writes one for its outputs, including declared outputs, with
all inputs and response files as prerequisites. Use `-MF`, `-MP`, `-MT` and `-MQ` only with a dependency mode.
By default `-M` uses `-o` or standard output and `-MD` uses the output
name with suffix `.d`, or the first input stem with `.d` on standard output.

### Preprocessed positions

With a single input, `cpp` and `cc -E` write `#line` directives that can be
read again as Cross source (`.x`). A saved `.i` skips macro expansion and
also accepts the source-unit boundaries emitted for multiple inputs.

Where preprocessing changes positions within a line, the output prefixes
the line with one `/*@c ...*/` comment. Its space-separated runs have the
form `OUTPUT[!][:COLUMN][@LINE][ "FILE"]`. Columns are one-based byte
positions and `OUTPUT` counts from the text after the comment. `COLUMN`
defaults to `OUTPUT`. The presumed line and file default to those of the
output line, as set by `#line`. A file uses the string-literal syntax of
`#line`.

Each run ends at the next run or the end of the line. The source column
advances with the output column unless `!` holds the position fixed,
as for macro expansions. Text before the first run uses its output
columns. For example, `/*@c 12! 20:15*/` fixes columns 12 through 19 at
column 12 and maps column 20 onward starting at column 15.

## Assembling

`as` reads the assembly `cc -S` emits, and writes one relocatable object from
all its inputs (`-` reads standard input). The target selects the syntax and
object format: GNU-syntax MIPS into ELF, AT&T or Intel x86-64 syntax into ELF,
COFF/PE, or Mach-O as the triple names (`x86_64-unknown-linux-gnu`,
`x86_64-w64-windows-gnu`, `x86_64-apple-darwin`), GNU-syntax A64 into
little-endian ELF64 (`aarch64-unknown-linux-gnu`, `aarch64-none-elf`), or
GNU-syntax PowerPC into big-endian ELF32 (`powerpc-unknown-linux-gnu`,
`powerpc-none-eabi`).

| Option | Effect |
| --- | --- |
| `-o FILE` | Name the object. Default `a.out`. |
| `-I DIR` | Search DIR for `.include` and `.incbin`. |
| `-target TRIPLE`, `-mprofile=NAME` | Choose [target and defaults](#targets-abis-and-profiles) as for `cc`. |
| `--model=FILE`, `--model-path=DIR` | Load a model or extend the model search path. |
| `-march=CPU`, `-mtune=CPU` | Select instructions and tuning. AArch64 accepts CPU modifiers. Assembly directives can change the ISA. |
| `-mabi=NAME` | Set ABI flags and ELF class. For an ABI of variable address width such as `x64` the triple sets the class. |
| `-mFEATURE`, `-mno-FEATURE` | Adjust the [target features](targets.md) of the selected CPU. |
| `-g`, `--gdwarf-2`, `--gen-debug` | Generate DWARF lines for assembly source. Off by default. |
| `--fatal-warnings` | Treat warnings as errors. |
| `-W`, `--no-warn` | Suppress warnings. |
| `--help`, `--version` | Print usage or version information. |

### MIPS assembler options

| Option | Effect |
| --- | --- |
| `-mipsN` | Select an ISA level, for example `-mips1` or `-mips64r6`. |
| `-mips16`, `-no-mips16` | Select or leave MIPS16 mode. |
| `-32`, `-64` | Select o32 or n64 as with `-mabi=32` or `-mabi=64`. The latter switches to a 64-bit triple. `-mabi=eabi` selects EABI32. |
| `-EB`, `-EL` | Select big or little endian in place of the triple's byte order. |
| `-G N` | Maximum small common size in bytes (default 8, zero with abicalls). |
| `-mgp32`, `-mgp64` | Override the general-register width for macros and `.MIPS.abiflags`. Default to the narrower of ISA and ABI widths. |
| `-msym32`, `-mno-sym32` | Assume 32-bit symbol addresses or use full addresses, as with `.module sym32` or `nosym32`. |
| `-mnan=2008`, `-mnan=legacy` | Select the NaN encoding. Other floating options follow the [MIPS ABI](targets.md#mips). |
| `-KPIC`, `-call_shared`, `-mabicalls` | Assemble SVR4 PIC code as after `.abicalls`. |
| `-call_nonpic`, `-non_shared` | Use abicalls without PIC, or neither (default). Last PIC mode wins. With `-mno-shared`, `.cpload` uses `__gnu_local_gp`. |
| `-O0`, `-O1`, `-O2`, `-O` | In reorder mode keep all potential hazard nops, drop unnecessary ones, or also fill delay slots (default). `-O` means 1 and higher levels mean 2. |
| `--break`, `-break`, `--no-trap` | Use breakpoints for divide checks (default). |
| `--trap`, `-trap`, `--no-break` | Use traps for divide checks. |
| `--traditional-format` | Use the native embedded MIPS ELF32 layout. |

### Assembly directives

Without `-target` or `-mprofile`, `as` uses the default target of `cc`. Accepted
directives include sections and their flags and COMDAT groups (`.section`,
`.text`, `.data`, `.bss`, `.rdata`, `.sdata`, `.sbss`, `.pushsection`,
`.popsection`, `.previous`), subsections (`.subsection N`, `.text N` and the
other section directives with a number, `.pushsection NAME, N`), symbols
(`.globl`, `.local`, `.weak`, `.hidden`, `.internal`, `.protected`, `.type`,
`.size`, `.set` and `=`, `.equ`, `.equiv`, `.comm`, `.lcomm`), data (`.byte`,
`.2byte`, `.half`, `.hword`, `.short`, `.4byte`, `.word`, `.long`, `.8byte`,
`.dword`, `.quad`, `.uleb128`, `.sleb128`, `.ascii`, `.asciz`, `.string`,
`.float`, `.double`, `.zero`, `.space`, `.fill`, `.incbin`), layout (`.p2align`,
`.balign`, `.align`, `.org`), source structure (`.include`, `.macro`,
`.altmacro` and `.noaltmacro`, `.rept`, `.irp`, `.irpc`, `.if` and its variants, `.error`),
and DWARF (`.file`, `.loc`, and the `.cfi_*` directives, which produce
`.debug_line`, `.debug_frame`, and `.eh_frame`). `.irp name, values` repeats a body for each argument and
`.irpc name, text` for each character. Both end at `.endr` and substitute
`\name` in the body. Within a call frame, `.cfi_personality encoding, routine`
and `.cfi_lsda encoding, table` describe an exception handler and its
language-specific data. Encoding 255 omits the pointer. `as -g` (also `--gdwarf-2`) writes a DWARF line program for assembly
instructions and a compilation unit describing their code ranges. Macro
expansions use the invocation line. Preprocessor line markers set the logical
source position, and numbered `.file` directives select explicit `.loc` rows.
Data emitted in a non-code section does not consume a pending instruction
location.
A `.loc` with `view NAME` emits a row at the current address and gives NAME
the number of earlier rows at that address since the last reset. `view 0`
asserts that the count is zero. `view -0` starts the count again at zero.
A subsection's contents
follow those of the lower-numbered subsections of its section, and `.org`
counts from the section's start. Data, fill counts, `.org`, symbol
assignments, and instruction immediates may use label differences that only
layout settles. A quoted macro argument passes its text without the quotes;
in `.altmacro` mode, an argument `%expr` passes the expression's decimal
value, `<text>` passes text, parameters may be named without a backslash, and
`LOCAL` names labels unique to an expansion.

For ELF output on every target, `.reloc offset, type[, expression]`
emits an explicit relocation. A constant offset counts from the start of
the current section. A label or `.` with an optional displacement selects a
location after layout. Use a target relocation name such as `R_X86_64_PC32`,
`R_AARCH64_ABS64`, or `R_MIPS_32`. The expression supplies the symbol and
addend. Omitting it requests a relocation against symbol zero.

### MIPS assembly

For MIPS, `as` reads the GNU as dialect of GCC output and hand-written
assembly and writes the object GNU as writes for embedded MIPS ELF. The MIPS
directives are `.set` (`push`, `pop`, `reorder`, `noreorder`, `at`, `noat`,
`macro`, `nomacro`, `move` and `volatile`, `mips0` ... `mips64r6`,
`arch=CPU`, `gp=32`, `gp=64`, `fp=32`, `fp=xx`, `fp=64`, `oddspreg`,
`nooddspreg`, and the `default` forms), `.module` before any code (`arch=`,
`mipsN`, `gp=`, `fp=`, `oddspreg`, `nooddspreg`, `softfloat`, `hardfloat`,
`singlefloat`, `doublefloat`), `.abicalls`, `.option pic0` and `pic2`, the
PIC directives `.cpload`, `.cprestore`, `.cpsetup`, `.cplocal`, `.cpreturn`,
and `.cpadd`, `.gpword` and `.gpdword`, `.dtprelword`, `.dtpreldword`,
`.tprelword`, and `.tpreldword`, `.ent`, `.end`,
`.frame`, `.mask`, `.fmask`, and `.nan`. As in GNU as, `.set mipsN` selects
the model's CPU of that name, dropping a CPU extension such as Allegrex's,
and also sets 64-bit general and floating-point registers for a 64-bit ISA
and 64-bit floating-point registers for Release 6;
the PIC directives do nothing outside SVR4 PIC code, `.cpload` and
`.cprestore` nothing in ELF64 objects, and `.cpsetup`, `.cplocal`, and
`.cpreturn` nothing in ELF32 ones; and `.gpword` and `.gpdword` give plain
words outside SVR4 PIC code. In o32, `.cprestore` accepts a word-sized
stack offset and the PIC call reload uses the same offset. In n64,
`.cpsetup` saves the selected gp register on the stack or in another register
and `.cpreturn` restores it. With `-mno-shared` and `-msym32`
(`.set sym32`), `.cpsetup` initializes gp from `__gnu_local_gp`.

The instructions are those of the loaded MIPS instruction table
([models.md](models.md#instruction-entries)), each accepted where the
current ISA and CPU have it, and `cc --print-instructions` lists them. The
shipped table has the integer, multiply and divide, load and store, branch,
jump, FPU, FPU control, CP0, TLB, cache, and `sync` instructions of MIPS
I-V, MIPS32, and MIPS64 Releases 1, 2, and 6, the instructions Release 6
removes rejected there, with multiply-accumulate, `mul`,
`ext`, `ins`, `seb`, `seh`, traps, `pref`, every rounding conversion and FPU
comparison, and the Allegrex instructions (`clz`, `clo`, `max`, `min`,
`bitrev`, `wsbw`, `mfic`, `mtic`, `movn`, `movz`, and its own
multiply-accumulate encodings). Coprocessor 2 supports register and control
transfers, word and doubleword memory transfers, conditional branches
(including the likely and condition-code forms), and `cop2 function`, subject
to the selected ISA. For example, `mfc2 $2,$5,3` selects register 5, select
3. Release 6 uses an 11-bit signed displacement for COP2 memory transfers.
For hand-written assembly, `-mips16` and `-mmicromips` select compressed code.
Use `.set mips16`, `.set nomips16`, `.set micromips`, and `.set nomicromips`
to switch modes in a source file. A single object can pair standard MIPS with
either compressed encoding. Code labels acquire the current ISA mode when
an instruction follows them. Use `.insn` before a manually encoded instruction
or `.mips16 symbol` and `.micromips symbol` to mark a function explicitly.

MIPS16e has short and EXTEND forms, including PC-relative addresses and loads
and stack frame instructions. The suffixes `.t` and `.e` select short or
extended operands. microMIPS has integer, floating-point, memory, coprocessor,
privileged, and cache instructions for Releases 3, 5, and 6. The assembler
selects the microMIPS32 or microMIPS64 forms for the current ISA. The width
suffixes `16` and `32` precede any format suffix. `.set insn32` selects word encodings. In `.set noreorder`, place a
halfword in the delay slot of `jals`, `jalrs`, and `bals`, and a word in
the delay slot of the long-slot calls. Bare `nop` adapts to these slots.
The compiler emits standard MIPS code.

A model may add instructions. As in GNU as, a condition code operand, including
`$fcc0`, needs MIPS IV or MIPS32, and a `sync` type or a coprocessor 0 register
select needs MIPS32 or MIPS64. A floating-point register may be written `$N` in a
load, store, or move (`lwc1 $4, 0($5)`, `mtc1 $2, $6`), where it counts in
no register mask, but not in arithmetic. The relocation operators are
`%hi`, `%lo`, `%gp_rel`, `%higher`, and `%highest`; the GOT and call
operators `%got`, `%call16`, `%got_disp`, `%got_page`, `%got_ofst`,
`%got_hi`, `%got_lo`, `%call_hi`, and `%call_lo`; the TLS operators
`%gottprel`, `%tprel_hi`, `%tprel_lo`, `%tlsgd`, `%tlsldm`, `%dtprel_hi`, and
`%dtprel_lo`; and n64's `%hi(%neg(%gp_rel(SYMBOL)))` and `%lo` form. Labels
in TLS sections are TLS symbols. The shipped macros are
`li` and `dli`, expanded as GNU as expands 32-bit values (a `li` value that
only layout settles becomes one `addiu`, whose immediate must then fit),
`move`, `b`, `bal`, `beqz`, `bnez`, `beqzl`, `bnezl`, `negu`, `neg`, `not`,
`mul` without the MIPS32 instruction (`multu` and `mflo`), shifts and
rotates by a register written with the immediate mnemonic, and
three-register operations and traps whose last operand is a constant: the
immediate instruction when it fits, otherwise the constant loaded into
`$at`. In SVR4 PIC code, as in GNU as, `jal SYMBOL` loads `$t9` from the GOT
(through `%call16`, or in ELF32 objects for a symbol of local binding through
its page entry and `%lo`), calls through `$t9`, and in ELF32 objects reloads
`$gp` from the `.cprestore` slot. `j SYMBOL` becomes a branch. PIC `la`
(`dla` for a 64-bit address) loads a symbol address through the GOT and
accepts a constant offset and an optional base register. Both the call and
the address macro use the symbol's final binding, including for forward
references.

In non-PIC code, `la` and symbolic memory operands use the address halves
or the small-data base. With 32-bit GPRs, `ld` and `sd` access consecutive
words in consecutive registers. Before Release 6, `div`, `divu`, `rem`,
and `remu` accept a destination and a register or immediate divisor.
Register divisors have a zero check and signed division checks for overflow.
`--trap` selects trap instructions where available, and `--break` selects
breakpoints. `.insn` marks an instruction label. `.gnu_attribute` records
MIPS object attributes. The embedded o32 ABI (`-mabi=32`) uses the native
GNU section order, string tables, and IRIX symbol-table split. The Cross
ABI and hosted ELF use the System V symbol split. `--traditional-format`
also selects the native layout for other MIPS ELF32 assembler targets.

In `.set reorder` code, `as` separates each pair of instructions with the
`nop`s the CPU needs unless the CPU model has the interlock: after a load or
a coprocessor 0 move (`load-interlocks`), an FPU move
(`fpu-transfer-interlocks`), an FPU compare (`fpu-compare-interlocks`), or a
HI/LO read (`hilo-interlocks`). A branch takes the place of the instruction
before it, which moves into the delay slot, unless that instruction is in a
`.set noreorder` block or has a label, the branch depends on it, or the move
would create a hazard at either end; otherwise the delay slot gets a `nop`.
On Release 6, `ll`, `sc`, `lld`, `scd`, `cache`, and `pref` expand an
address outside the signed nine-bit field through a temporary register.
`lapc`, `lwpc`, `lwupc`, and `ldpc` take addresses. A numeric `addiupc`
operand is a byte displacement. Use `%pcrel_hi` and `%pcrel_lo` for
paired PC-relative halfwords. `nal` is available from MIPS I.

Branch-likely instructions always get a `nop`. A Release 6 conditional
compact branch gets a `nop` in its forbidden slot before a control transfer,
data, an alignment, or the end of the input, and the instruction in that
slot stays out of a later delay slot. A label before an instruction
that needs hazard `nop`s moves past them, and `.set noreorder` adds the `nop`s
earlier instructions may need, keeping only those the instructions after it
need. With `-mfix-r5900`, a conditional branch back to a label at most five
instructions before it in the same section and fragment, with no branch or
jump between, keeps its `nop`. With `-mfix-loongson3-llsc`, in either reorder
mode, `as` puts a `sync` before every `ll` and `lld` that does not follow
one, and before an instruction at a local label that a branch between an
`ll` and the `sc` after it targets, within the last five instructions.

In ELF32 REL output, an unmatched `%hi` paired with a different `%lo`
addend encodes the rounded high half of the selected low relocation’s addend.

The objects carry the MIPS ELF header flags, `.MIPS.abiflags`, `.reginfo`
(ELF32) or `.MIPS.options` (ELF64), neither loaded into the image, `.pdr`
with a record for each `.end`, and `.gnu.attributes` with the floating-point
ABI. As in GNU as, `.half`, `.word`, `.dword`, `.float`, and `.double` align
their values and move the labels before them to the aligned address, and so
does `.align`, while `.align 0` turns that alignment off until the next
section change. `.lcomm` aligns by size. `-G N` or `-GN` places local commons
of at most N bytes in `.sbss` (default 8, zero with abicalls). Global `.comm`
symbols carry their alignment in `SHN_COMMON`. For MIPS ELF32 and traditional
MIPS ELF64, `ld -G N` assigns eligible common symbols of at most N bytes to
small common storage (default 8), recorded as `SHN_MIPS_SCOMMON` by `ld -r`.
Sections are as aligned as their contents and code sections end padded to their alignment; `.sdata`, `.sbss`,
`.lit4`, and `.lit8` sections are gp-relative (`SHF_MIPS_GPREL`); in ELF32
objects every name starting with `$`, such as GCC's `$L` labels, stays out of
the symbol table unless a relocation must name it, as `.L` names do in every
object. When a relocation needs a local `.set` alias by name, the alias
carries its assigned address and inherits the label's type and size unless
the alias supplies its own. The first `.file` gives the file symbol, and `.file` without `.loc`
gives no line table; `.2byte` or `.half` of a symbol is an error in an o32
object, which has no 2-byte data relocation, and `R_MIPS_REL16` in an n64
object; and in a Release 6 object every PC-relative field, a branch's too,
keeps a relocation against its target, also within its section. Unlike GNU
as:

- the hazard `nop`s follow the CPU model rather than GNU as's tables: the
  `allegrex` model's FPU transfer interlocks, and the load interlocks that
  cover `mfc0` and `mtc0` on MIPS II and MIPS III CPUs, leave out `nop`s that
  GNU as inserts;
- a `%gp_rel` of a local symbol more than 32 KiB into its section names the
  symbol in an o32 object, where GNU as reports a relocation overflow;
- a `li` value that only layout settles must fit 16 bits, where GNU as keeps
  its low half;
- `-march` and `.set arch=` accept the CPUs that `cc --print-cpus` lists
  ([targets.md](targets.md#mips)), with the instructions of their ISA level
  and Allegrex's, but not the instructions that other CPUs add, such as the
  Octeon and Loongson ones;
- `-mfix-loongson3-llsc` does not add the `sync` that GNU as emits before an
  `sc` when a branch between the `ll` and the `sc` targets a label before the
  `ll`, which would put the `sync` inside the sequence.

`cc -c` assembles its own MIPS output with the same assembler and the object
conventions of LLVM MC: `.text`, `.data`, and `.bss` aligned to 16 bytes, an
allocated `.reginfo`, register masks of every operand, no `.gnu.attributes` or
empty `.pdr`, and data that does not align itself; there `.set mipsN` changes
only the ISA level of the selected CPU.

### x86-64 assembly

On x86-64, the default is 64-bit AT&T syntax. Source operands precede the
destination, registers take `%`, immediates take `$`, and memory uses
`disp(base,index,scale)`. The suffixes `b`, `w`, `l`, and `q` select the
operand size. Switch to Intel order (destination first) with
`.intel_syntax noprefix`. Registers then use their bare names. In
`.intel_syntax prefix` they require `%`. Use `.att_syntax` to switch back.

In Intel syntax, `mov rax, QWORD PTR fs:[rbx+rcx*8-16]` loads from memory.
A size qualifier such as `BYTE PTR`, `WORD PTR`, `DWORD PTR`, `QWORD PTR`,
`TBYTE PTR`, `XMMWORD PTR`, `YMMWORD PTR`, or `ZMMWORD PTR` distinguishes
operand widths when the other operands leave them ambiguous. Use
`[rip+symbol]` for RIP-relative memory and `OFFSET symbol` for an immediate
symbol address. Relocation specifiers include `@PLT`, `@GOTPCREL`,
`@GOTTPOFF`, `@TPOFF`, `@tlsgd`, and `@SECREL32` where the object format
supports them.

Both dialects use the same instruction table. It includes integer and string
operations, port I/O, interrupts, descriptor tables, segment, control and
debug register transfers, x87, MMX, SSE through AVX2, FMA, and selected
AVX-512 forms with mask, zeroing, broadcast, and rounding operands. It also
includes BMI1 and BMI2, MOVBE, CRC32, AES-NI, PCLMULQDQ, SHA, RDRAND,
RDSEED, and the XSAVE family. Prefixes include `lock`, `rep`, `repe`,
`repne`, and segment overrides.

Newer vector forms use the ISA features selected by `-march` and the
individual `-m` switches. Use `-mavx512f` for EVEX gather and scatter
and `-mavx512vl` for their 128- and 256-bit forms. Gather, scatter,
and the sparse prefetch forms require a writemask from `k1` to `k7`.
Sparse prefetch requires `-mavx512pf`. Four-register source groups
require `-mavx5124fmaps` or `-mavx5124vnniw`. The source register
selects the containing block of four consecutive registers.

Use `-mavx512fp16` for FP16 forms and `-mavx512vl` for their
packed 128- and 256-bit forms. `-mavx10.1` enables the corresponding
modeled EVEX forms at 128, 256, and 512 bits. `-mavx10.2` also
enables additional BF16, FP8, VNNI, MINMAX, conversion, and partial
vector-copy forms.

`-mapx-f` enables REX2, extended EVEX, and APX integer instructions
in 64-bit code. The extended integer registers use `r16` through
`r31` and the `b`, `w`, and `d` views. The assembler chooses REX2
or EVEX based on the instruction's operands. Use `{rex2}` or
`{evex}` to select the prefix explicitly and `{nf}` to suppress
flags on forms that support it. A new data destination goes first
in Intel syntax and last in AT&T syntax. `pushp`, `popp`, `push2p`,
and `pop2p` encode push/pop acceleration hints.

Conditional compare and test append the condition to `ccmp` or
`ctest`. Use `t` for true or `f` for false. After the mnemonic,
`{dfv=of,sf,zf,cf}` sets the named flags when the condition is
false. The default flags value is zero.

Use `.code16`, `.code32`, and `.code64` to mix instruction modes within an
x86-64 object. These directives set the default operand and address sizes
at the instruction. For example, in `.code16`, `movl (%eax),%ecx` needs both
size overrides. The 16-bit addresses include `(%bx,%si)` and `(%bp,%di)`.
REX registers require 64-bit mode. Local jumps relax to a near form if the
short displacement overflows.

Objects carry call frame tables, line tables, and the relocations of their
format. Win64 `.seh_*` directives produce `.pdata` and `.xdata`. Mach-O
honors `.subsections_via_symbols`, and `.data_region` and `.end_data_region`
mark inline data. An optional `jt8`, `jt16`, or `jt32` identifies the width
of jump-table entries.

### AArch64 assembly

For an AArch64 target `as` reads the A64 syntax of GNU as and LLVM MC: `//`
comments, and `#` comments only at the start of a line; `#` before an
immediate, which may be left out; registers in either case, with `fp` and
`lr` for `x29` and `x30`; memory operands `[base, offset]`, `[base, offset]!`,
`[base], offset`, and `[base, index, extend #amount]`; vector registers by
arrangement (`v0.4s`), their lanes (`v0.s[1]`), and lists of consecutive registers
(`{v0.4s, v1.4s}` or `{v0.4s-v1.4s}`) or lanes (`{v0.s, v1.s}[1]`); and the relocation
operators, written before a symbol as in `adrp x0, :got:name` and `ldr x0,
[x0, :got_lo12:name]`: `:lo12:`, `:pg_hi21:`, `:pg_hi21_nc:`, `:got:`,
`:got_lo12:`, the TLS operators (`:tprel_hi12:`, `:tprel_lo12:`,
`:tprel_lo12_nc:`, `:tprel_g0:` to `:tprel_g2:`, `:gottprel:`,
`:gottprel_lo12:`, `:gottprel_g1:`, `:gottprel_g0_nc:`, `:dtprel_*:`,
`:tlsdesc:`, `:tlsdesc_lo12:`, `:tlsgd:`, and `:tlsgd_lo12:`), and the move
operators `:abs_g0:` to `:abs_g3:` with their `_nc` and `_s` forms
([models.md](models.md#aarch64-instructions)). Symbol operands of `adr`,
`adrp`, and relocation operators may use register names without quotes.
The assembler uses the loaded AArch64 instruction model and its native
extension tables. Each form requires the features of the current architecture.
`cc --print-instructions` lists the forms in the instruction model. The shipped model
has the integer instructions (arithmetic, logical, move wide, bit-field,
extract, shifts, multiply and divide, conditional select and compare, and the
`crc` checksums), the loads and stores of every addressing mode with pairs,
literals, unprivileged, exclusive, and acquire-release forms and the `lse`
atomics, the branches, `adr` and `adrp`, exception generation, hints,
barriers, `mrs`, `msr`, `sys`, `sysl`, and the `dc`, `ic`, `tlbi`, and
`at` aliases. The named hints include `bti`, `csdb`, and the pointer
authentication hints. The `pauth` extension adds authenticated branches,
returns, loads, and register operations. The `lse` extension includes
`casp`, whose two register pairs must each begin at an even register and
name its successor.

The `rcpc` extension enables `ldapr`, `ldaprb`, and `ldaprh`. Armv8.4-A
or `+rcpc2` adds the unscaled `ldapur*` and `stlur*` instructions.
`+rcpc3` adds `ldiapp`, `stilp`, the indexed `ldapr` and `stlr` forms,
SIMD and floating-point unscaled transfers, and the `ldap1` and `stl1`
lane transfers. The `memtag` extension enables tag generation and arithmetic,
single and pair tag stores with offset or writeback, and bulk tag transfers.
`pauth-lr` enables the PC-diversified signing, authentication and return
forms with a PC displacement or register modifier, and the implicit-register
forms `pacia171615`, `pacib171615`, `autia171615` and `autib171615`.
An immediate displacement names a word from the current instruction back
to 262140 bytes before it. A label must resolve in the same section.

The `sve` extension includes predicated and unpredicated arithmetic, logical
operations, compares, reductions, predicate operations and vector-length
arithmetic. It includes contiguous, gather, scatter, non-temporal and
first-fault loads or stores as applicable. Vector registers are `z0` through
`z31` and predicates are `p0` through `p15`. Each form selects its element
size, governing predicate range and merging (`/m`) or zeroing (`/z`) mode.
For example, `ld1w {z3.s}, p1/z, [x0, #-1, mul vl]` addresses the preceding
vector. Vector lists accept comma-separated registers and contiguous ranges.
The instruction following `movprfx` must be a compatible destructive
instruction with the same destination, which cannot also be a separate
source. Predicated prefixes also require the follower's predicate and
element size to match.
The `sve2` extension includes widening, narrowing, rounding, saturating and
pairwise arithmetic. `sve2p1` adds predicate counters and predicate pairs,
multi-vector transfers, quadword memory and vector operations, and
interleaved narrowing.

The `sme` extension enables streaming controls, ZA tile and slice
transfers, and outer products. A slice such as `za0h.s[w12, 1]` specifies
the direction, element size and slice index. `sme2` adds ZA moves and
arithmetic for groups of two or four vectors, strided transfers, and lookup
table transfers and operations on `zt0`. Instructions shared by SVE and
streaming SVE accept either applicable extension. Optional operations take
their own extensions, such as `sve2-aes`, `sve2-bitperm`, `sme-f64f64`
and `sme-b16b16`.

The table includes scalar floating point, with half
precision under `fp16`; Advanced SIMD (`simd`) integer and floating arithmetic,
logic, comparisons, and shifts of vectors, conversions, `xtn`, `uxtl`, and
`sxtl`, `dup`, `ins`, and `umov`, the reductions `addv`, `addp`, `umaxp`, and
`faddp`, `movi` and `fmov` immediates, indexed-element arithmetic, saturating
arithmetic, and the `zip`, `uzp`, `trn`, `ext`, `tbl` and `tbx` permutes.
Structure loads and stores include `ld1`–`ld4`, `st1`–`st4`, and the
replicating `ld1r`–`ld4r` forms. A post-index is either an x register
or the number of bytes transferred. The table also has the aliases of GNU as, among them `mov`, `cmp`, `cmn`,
`tst`, `neg`, `mvn`, `lsl`, `lsr`, `asr`, and `ror` by an immediate, `mul`,
`sxtb` to `uxth`, `cset`, `cinc`, and the bit-field extracts and inserts.
`.arch NAME`, `.cpu NAME` (each with `+FEATURE` and `+noFEATURE`), and
`.arch_extension [no]FEATURE` change the features; `.inst` emits instruction
words and `.xword` 8-byte data. On ELF, `.variant_pcs NAME` sets the
`STO_AARCH64_VARIANT_PCS` bit on the symbol. Put `.tlsdesccall SYMBOL`
immediately before the indirect TLS descriptor call. It records an
`R_AARCH64_TLSDESC_CALL` relocation at the current offset and emits zero
bytes. `ldr REG, =VALUE` loads through a PC-relative
literal pool and accepts W, X, S, D, and Q registers. `.ltorg` and
`.pool` emit the pending pool of the current section and subsection.
Any remaining pools are emitted at the end of assembly. Entries are
aligned to their width. `NAME .req REG` defines a register alias and
`.unreq NAME` removes it. A vector alias names the bare register and
takes its arrangement or lane suffix at each use. A64 instructions
start on a word. One that follows data in its section is preceded by zeros
up to the next word. Unpredictable register overlaps in the shipped
instruction forms produce warnings, including a load pair with equal
registers and a writeback base that overlaps a transfer register.

The objects are little-endian ELF64 with RELA relocations. Code sections are
aligned to 4 bytes and padded with `nop`s; `$x` and `$d` mapping symbols
mark the instructions and the data of sections that hold code, but not the
data of sections without code, as in GNU as. As in LLVM MC, relocations of
GOT and TLS operators name their symbol, also a local one, and a `movz` whose
signed TLS move relocation (`:tprel_g2:`, `:tprel_g1:`, `:tprel_g0:`,
`:dtprel_g2:` to `:dtprel_g0:`, `:gottprel_g1:`) chooses `movz` or `movn` is
written as a `movn`. Unlike GNU as and LLVM MC, `as` takes `:lo12:` and the
unsigned `:abs_g` operators of constants, and `movz` immediates that only
layout settles; `prfm` with an unscaled offset becomes `prfum` as in GNU as.
AArch64 assembler output uses little-endian ELF64 with LP64.

### PowerPC assembly

For a PowerPC target `as` reads GNU as's syntax with `-mregnames`: `#`
comments; registers as numbers or by name, with or without a percent sign;
and the operators `@l`, `@h`, `@ha`, `@sda21`, and `@sdarel` after a symbol
or expression ([models.md](models.md#powerpc-instructions)). TLS offsets
use `@tprel`, optionally followed by `@l`, `@h` or `@ha`. An initial-exec
load uses `@got@tprel` and the following `add` names its third operand
as `symbol@tls` for `r2`. PIC uses `@got`, `@plt`, `@local` and differences from
a local label as in `(_GLOBAL_OFFSET_TABLE_-1b)@ha`. A symbol named
like a register needs quotes. Conditional branches are spelled by condition,
`blt`, `bgt`, `beq`, `bso`, `bun`, `bge`, `bnl`, `ble`, `bng`, `bne`, `bns`,
or `bnu` with an optional condition field before the target, by condition bit,
`bt` and `bf`, or by the count register, `bdnz`, `bdz`, `bdnzt`, `bdnzf`,
`bdzt`, and `bdzf`. A suffix makes the target the link register (`beqlr`) or
the count register (`beqctr`), sets the link register (`beql`, `beqlrl`), or
gives an absolute address (`beqa`, `beqla`). `+` or `-` right after the
mnemonic states that the branch is likely or unlikely. Traps are spelled by
condition, as in `twlt` and `twlgei`. `.machine` has no effect: `-march`
selects the processor. Without a section type, `.sbss` and `.sbss2` hold
zeros.

## Linking

`ld` links ELF and AMD64 COFF objects, indexed archives, raw binary files,
and the symbol addresses of other images into an ELF or PE32+ executable,
laid out by a GNU ld script or an image script. A single top-level image can also
define the output file format. On x86-64 and AArch64, `ld` also produces
ELF shared libraries and links ELF executables against explicitly supplied
shared libraries. It links MIPS objects of either class and byte order
(o32, n64, and EABI32, from `cc -c`, `as`, GNU as, GCC, and Clang) and
little-endian ELF64 x86-64 and AArch64 objects, and big-endian ELF32 PowerPC
objects. AArch64, PowerPC and x86-64 also support
static position-independent executables. x86-64 supports static address, PC-relative,
PLT, and GOT relocations. Eligible GOTPCRELX references to definitions in
the executable relax to direct instructions. Static TLS uses the aligned end of
the TLS block as the thread pointer. Initial-exec loads and the psABI general-
and local-dynamic resolver sequences relax to local-exec addressing. It accepts GNU ld's spelling of the options below,
and runs no other program.

For scripts see [image scripts](#image-scripts), [GNU linker scripts](#gnu-linker-scripts),
[layout](#layout) and [link scopes](#link-scopes). For executable formats
see [Windows](#windows-executables), [static PIE](#static-position-independent-executables),
[dynamic linking](#dynamic-linking-on-x86-64-and-aarch64) and [RPX](#rpx-output).

### Link inputs and symbols

| Option | Effect |
| --- | --- |
| `NAME=FILE` | Read FILE in compilation group NAME when it has no `.cross.groups` table. |
| `-b binary`, `--format=binary` | Read subsequent files as raw data. Use an ELF format such as `-b elf32-bigmips` or `--format=default` to stop. |
| `-D NAME[=VALUE]`, `-U NAME` | Define (default value 1) or remove a script macro. Apply in command-line order. |
| `--defsym SYMBOL=EXPRESSION` | Define SYMBOL with a script expression. |
| `-d`, `-dc`, `-dp` | Allocate common symbols with `-r` too. |
| `-e SYMBOL`, `--entry=SYMBOL` | The entry point, a symbol or an address. The Windows layout defaults to `mainCRTStartup`. Otherwise use `ENTRY` in the script, then `_start`, then the start of `.text` (with a warning). |
| `-G N`, `--gpsize=N` | MIPS small common size limit in bytes. Default 8. |
| `-I DIR`, `--include-path=DIR` | Search DIR for script preprocessor `#include` files. |
| `-L DIR`, `--library-path=DIR` | Add a library and `INCLUDE` search directory. |
| `-l NAME`, `--library=NAME` | Search `-L` and `SEARCH_DIR` for `libNAME.so` on x86-64 and AArch64, then `libNAME.a`. `-l:NAME` requires the exact name. |
| `-R FILE`, `--just-symbols=FILE` | Import global symbol addresses from an ELF file without its contents. |
| `--start-group`, `--end-group`, `-(`, `-)` | Accepted for compatibility. Archives are searched in any order. |
| `-T FILE`, `--script=FILE` | The linker script. Files its `INPUT` and `GROUP` commands name are linked where `-T` stands among the inputs. |
| `-u SYMBOL`, `--undefined=SYMBOL` | Require SYMBOL, pulling an archive member that defines it. |

Each binary input gives writable `.data` and the symbols
`_binary_NAME_start`, `_binary_NAME_end` and `_binary_NAME_size`.
Replace every non-alphanumeric character of the input path by `_` for
NAME. With `-R` and garbage collection, a live relocation keeps bindings
from the same source section. Other section-defined imports become local
absolute symbols unless named as entry or required by `-u` or `EXTERN`.

### Link output and sections

| Option | Effect |
| --- | --- |
| `-o FILE`, `--output=FILE`, `-o NAME=FILE` | Name the result (default `a.out`). Repeat for named images, output blocks or link scopes. An output script without an image layout requires named outputs. |
| `-r`, `-i`, `--relocatable` | Produce a relocatable object. |
| `-pie`, `--pie`, `-no-pie`, `--no-pie` | Write a position-independent executable, or (the default) an executable for its link addresses. |
| `-shared`, `--shared` | Write an x86-64 or AArch64 ELF shared library from PIC objects. |
| `-m EMULATION` | Select the output emulation explicitly. Otherwise the linker can infer it from its inputs. |
| `-EB`, `-EL` | Select big or little endian. |
| `--oformat=FORMAT` | Choose an ELF format, `binary`, `dol` or `rpx`. |
| `-Ttext=ADDR`, `-Tdata=ADDR`, `-Tbss=ADDR`, `--Ttext`, `--Tdata`, `--Tbss` | Place the named section at a hexadecimal address. |
| `--section-start=NAME=ADDR` | Set the hexadecimal address of output section NAME. |
| `--gc-sections`, `--no-gc-sections` | Discard unreachable sections or keep them (default). With `-r`, give a defined root with `-e` or `-u` or use `--gc-keep-exported`. |
| `--gc-keep-exported` | Keep the sections that define global symbols of default or protected visibility. |
| `--print-gc-sections` | List sections removed by garbage collection. |
| `--eh-frame-hdr`, `--no-eh-frame-hdr` | Write, or do not write (the default), an `.eh_frame_hdr` search table and its `PT_GNU_EH_FRAME` header. |
| `-s`, `--strip-all` | Omit the symbol table. |
| `-z dead-reloc-in-nonalloc=GLOB=VALUE` | Replace [removed addresses](#debugging-data-of-removed-code) in matching nonallocated inputs with the low bytes of a nonnegative integer. Last match wins. |
| `-z max-page-size=SIZE` | The alignment of loadable segments in the file: by default 4 KiB on x86-64, 64 KiB on AArch64 and PowerPC, and on MIPS 64 KiB for ELF64, the `ts` emulations and `trad` formats, otherwise 4 KiB. |

| Output | Emulations | Formats |
| --- | --- | --- |
| Windows | `i386pep` | PE32+ |
| x86-64 ELF | `elf_x86_64` | `elf64-x86-64` |
| AArch64 ELF | `aarch64linux`, `aarch64elf` | `elf64-littleaarch64` |
| PowerPC ELF | `elf32ppclinux`, `elf32ppc`, `elf32ppcsim`, `elf32ppceabi` | `elf32-powerpc` |
| MIPS ELF | `elf32btsmip`, `elf32ltsmip`, `elf32ebmip`, `elf32elmip`, `elf64btsmip`, `elf64ltsmip` | `elf32-bigmips`, `elf32-littlemips`, `elf32-tradbigmips`, `elf32-tradlittlemips` and their `elf64-` counterparts |

Raw binary output starts at the lowest load address with allocated,
loadable contents. Gaps read as zero. `NOLOAD`, `NOBITS` and nonallocated
sections add no bytes. [GameCube and Wii](targets.md#gamecube-and-wii)
use `dol` with the embedded `model/dol.ld` or a `-T` image marked
`[[format(dol)]]`. [Wii U](#rpx-output) uses `rpx` with `model/rpx.ld`.

### Shared library options

| Option | Effect |
| --- | --- |
| `-Bstatic`, `-static`, `-dn`, `-non_shared` | Search only archives for subsequent libraries. |
| `-Bdynamic`, `-dy`, `-call_shared` | Allow subsequent shared inputs (default). |
| `--as-needed`, `--no-as-needed` | Record a following shared input when it satisfies a strong undefined reference from an object seen so far or from a retained shared library that needs the dependency. By default record each shared input in `DT_NEEDED`. |
| `--copy-dt-needed-entries`, `--no-copy-dt-needed-entries` | Allow following shared inputs to supply regular-object symbols through their dependencies. Record indirect providers of strong references in `DT_NEEDED`. The default searches direct shared inputs for regular-object symbols. |
| `--allow-shlib-undefined`, `--no-allow-shlib-undefined` | Allow or diagnose unresolved strong references from input shared libraries. Shared outputs allow them by default. Executables diagnose them. |
| `-soname NAME`, `--soname=NAME`, `-h NAME` | Set `DT_SONAME`. |
| `--version-script=FILE` | Set symbol versions and visibility. See [version scripts](#dynamic-linking-on-x86-64-and-aarch64). |
| `--dynamic-linker=PATH`, `-dynamic-linker PATH`, `--no-dynamic-linker` | Set or omit the interpreter. Defaults are `/lib64/ld-linux-x86-64.so.2` and `/lib/ld-linux-aarch64.so.1`. |
| `-rpath PATH`, `--rpath=PATH` | Append colon-separated directories for run time and link-time search for indirect libraries. Repeatable. |
| `-rpath-link PATH`, `--rpath-link=PATH` | Search these directories first for indirect libraries at link time. Repeatable, colon-separated. |
| `--sysroot=DIR` | Use DIR as the target root for indirect shared libraries. In `-L`, `SEARCH_DIR` and `-rpath-link`, start a search directory with `=` or `$SYSROOT` to look under DIR. |
| `-nostdlib` | Omit native system directories from the search for indirect shared libraries. |
| `--enable-new-dtags`, `--disable-new-dtags` | Record runtime search paths as `DT_RUNPATH` (the default) or `DT_RPATH`. |
| `-z now`, `-z lazy` | Resolve dynamic PLT entries at startup or on first call (the default). |
| `-z relro`, `-z norelro` | Emit or disable the GNU RELRO segment for protected data. Dynamic links enable it by default. The last option wins. |
| `-z text`, `-z notext` | Reject PIE text relocations (default) or allow them. |

### Maps and diagnostics

| Option | Effect |
| --- | --- |
| `--dependency-file=FILE` | Write a Make rule for `-o` outputs depending on all files read, including headers, profiles, maps and models. Add an empty rule for each prerequisite. |
| `-Map FILE`, `--Map FILE`, `-Map NAME=FILE` | Write a link map, optionally for scope NAME, including patterns, expressions and final symbol values. |
| `-M`, `--print-map` | Write the map to standard output. |
| `--print-export-list=FILE` | Write the whole-program export list to FILE. |
| `--fatal-warnings` | Treat warnings as errors. |
| `--help` | Print usage. |
| `--version`, `-v`, `-V` | Print the version. |

### Link profiles and placement

| Option | Effect |
| --- | --- |
| `--sample-profile=FILE` | Choose [code order](#code-order) from a line or probe profile. |
| `--dump-sample-probes ELF` | Print the versioned probe map of one linked ELF image to standard output. Give this command the linked resident image or overlay ELF. |
| `--print-sample-profile ELF` | Write a [probe profile](#probe-sample-text) from the specified image and counts. |
| `--sample-counts=FILE[,images=NAME:...]` | Supply execution counts for `--print-sample-profile`. Repeat per run. |
| `-march=CPU`, `--model=FILE` | The CPU whose instruction cache the order follows: a `cpu` model entry of the inputs' architecture, spelled as for `cc`, from the shipped models or a model file of your own. |
| `--temporal-profile=FILE` | Use measured reuse between functions or parts of functions. See [Temporal profiles](#temporal-profiles). |
| `--print-cache-map=FILE` | Write the position of each input section. See [Cache placement](#cache-placement). |
| `--cache-map=FILE` | Give the input sections the places in FILE. With `--cache-trace`, FILE is the map of the captured image. |
| `--cache-trace=FORMAT:FILE[,images=NAME:...]` | Place code and data to avoid the cache misses of a `line` or `run` capture. Repeat it for each capture. Without `--cache-map`, the captured image is the one that this link writes without captures. |
| `--cache-trace-slack=BYTES` | Let each reordered input description grow by up to BYTES. Zero keeps its size. |
| `--verbose` | Report the cache misses of each capture before and after placement. |
| `--profile-link=NAME` | Apply profile, order and cache map options to the named image link scope. Required with cache maps in a script with link scopes. |
| `--print-section-order=FILE` | Write the order to FILE as input section descriptions with a comment giving the cache interference score when cache facts are available. |
| `--section-order-seed=FILE` | Preserve slots from a previous stable or ordinary order fragment. Omit to compute a fresh order. |
| `--section-order-slack=BYTES` | Reserve this many bytes after each newly placed hot cluster. The default is 0. |
| `--section-order-reserve=BYTES` | Reserve space before each fresh ordered range and record its absolute start. The default is 64 bytes. |
| `--section-order-padding=BYTES` | Limit discretionary growth per seeded range when cache facts are available. |
| `--section-order-range-conflicts`, `--no-section-order-range-conflicts` | Weigh cache interference across the linked image against the space used to shift displaced seeded ranges. Off by default. |
| `--section-order-report=FILE` | Write stable order changes and padding totals to FILE. |

See [Stable code order](#stable-code-order) for reusing a layout.

### AMD64 COFF input

A static final link accepts ordinary AMD64 COFF
objects and short import objects, directly or in `ar` archives with GNU
or Microsoft linker members. Use one object format per link. COFF input
also works with ELF and binary output and with image scripts. Use
`-m elf_x86_64` to select the default ELF layout explicitly.
`ld` does not read bigobj files, DLLs, delay imports or COFF for other
machines. The `-r`, `-pie` and `-shared` options require ELF input.

Section names retain their `$` suffixes. For example, `*(.text)` followed
by `*(SORT(.text$*))` puts the plain text section first and sorts the
others by name. COFF section alignment, writable and executable flags,
and uninitialized storage carry over to layout. Link information and
remove-on-link sections contribute no bytes.

External symbols use link names and static symbols stay local. A weak
external uses the default symbol in its auxiliary record if the link
finds no definition. Only `SEARCH_LIBRARY` makes that weak reference
pull a definition from an archive. A common symbol's alignment is its
size rounded up to a power of two and capped at four bytes. A `.drectve`
option `-aligncomm:"NAME",N` raises the alignment to at least 2^N bytes.
Other directives are ignored.

For a repeated COMDAT key, `ANY` selects the first, `NODUPLICATES`
diagnoses duplicates, and `SAME_SIZE` checks that the sizes agree.
`EXACT_MATCH` also checks the contents and relocation targets.
`LARGEST` selects by section size and `NEWEST` by object timestamp,
with the first winning ties. Associative sections follow their leader. With
`--gc-sections`, a live function keeps its `.pdata` record and the
unwind information it references. Records for collected functions
leave the table individually.

`ADDR64` and `ADDR32` write absolute addresses. `ADDR32NB` writes an
offset from `__ImageBase`, which the link must define for any such
field it writes. For example, use `global __ImageBase = 0x140000000;`
in an image script. `REL32` through `REL32_5` measure from the end of the
field plus zero through five bytes. `SECTION` writes the one-based output
section number and `SECREL` the offset within that section. In an image
using a format definition, section numbers count nonempty sections of
that image in placement order.

For import libraries, reference DLL data through `__imp_NAME`. A direct
reference requiring auto-import is an error. A short code import also
defines a jump thunk named `NAME`. Short imports supply the same
`.idata$2` directory entries, `.idata$4` lookup tables, `.idata$5`
address tables, `.idata$6` hint/name records and `.idata$7` DLL names
as ordinary dlltool members. Keep these inputs under `--gc-sections`
and sort each set by file, for example with `KEEP(SORT(*)(.idata$5))`.
The layout supplies a 20-byte zero directory terminator after the
directory entries.

### Windows executables

AMD64 COFF input selects the `i386pep` emulation
and PE32+ output by default. Use `-m i386pep` to select it explicitly.
The default entry is `mainCRTStartup`. Use `-e NAME` for another entry,
including a program with its own startup code. The subsystem option changes
the header and leaves the entry alone. Supply every startup object, library
and search directory. For example, with `main.o` defining an `ms_abi` main
and the MinGW-w64 inputs in the current directory, run

```sh
ld -m i386pep --gc-sections -o app.exe crt2.o crtbegin.o main.o \
    --start-group libmingw32.a libgcc.a libmoldname.a libmingwex.a \
    libmsvcrt.a libkernel32.a --end-group crtend.o
```

For static TLS, ordinary definitions of `_tls_used`, `_tls_index`,
`_tls_start` and `_tls_end` override the compiler's weak defaults.
Cross `ld` also accepts the defaults alone. When using GNU MinGW `ld`
without a runtime that defines `_tls_used`, add
`-u __cross_tls_used --defsym _tls_used=__cross_tls_used` to retain the
default directory and give the PE header writer an ordinary definition.
Omit those options when linking with the MinGW-w64 startup.
If your own startup leaves its directory unreferenced, use
`-u _tls_used` with GNU `ld --gc-sections` to keep it. For a standalone
link with LLVM `lld-link`, use `/include:_tls_used` to keep the directory.

The following options define script macros like `-D`, in command-line order.
Use a space or `=` before a value. Numbers are decimal or hexadecimal with
a `0x` prefix. The defaults in the last column belong to the embedded
`model/windows.ld` layout. A `-T` script replaces that layout and can read
the same command-line definitions.

| Option | Macro | Default |
| --- | --- | --- |
| `--image-base ADDRESS` | `PE_IMAGE_BASE` | `0x140000000` |
| `--subsystem NAME[:MAJOR[.MINOR]]` | `PE_SUBSYSTEM` and the supplied subsystem version fields | `3` (console) |
| `--major-subsystem-version N`, `--minor-subsystem-version N` | `PE_MAJOR_SUBSYSTEM_VERSION`, `PE_MINOR_SUBSYSTEM_VERSION` | `5`, `2` |
| `--major-os-version N`, `--minor-os-version N` | `PE_MAJOR_OS_VERSION`, `PE_MINOR_OS_VERSION` | `4`, `0` |
| `--dynamicbase`, `--disable-dynamicbase` | `PE_DYNAMIC_BASE` | `1` |
| `--high-entropy-va`, `--disable-high-entropy-va` | `PE_HIGH_ENTROPY_VA` | `1` |
| `--nxcompat`, `--disable-nxcompat` | `PE_NX_COMPAT` | `1` |
| `--stack RESERVE[,COMMIT]` | `PE_STACK_RESERVE`, `PE_STACK_COMMIT` | `0x200000`, `0x1000` |
| `--heap RESERVE[,COMMIT]` | `PE_HEAP_RESERVE`, `PE_HEAP_COMMIT` | `0x100000`, `0x1000` |
| `--no-insert-timestamp` | `PE_TIMESTAMP` | `0` |

Subsystems are `native`, `windows`, `console`, `posix`, or a numeric ID.
For example, `--subsystem windows:6.1` sets the GUI subsystem and both
version fields. Stack and heap sizes are bytes. An omitted commit leaves
its macro unchanged. Disabling dynamic base clears the high-entropy flag,
marks relocations stripped and omits the base relocation directory.
A moving 32-bit absolute address is an error with dynamic base enabled.

The layout defines `__ImageBase` and applies the shipped `pe` format to one
image named `app`. It places the following sections in order, omitting
empty sections from the file.

- `.text`, `.data` and `.rdata` collect plain inputs before name-sorted
  `$` groups, with the section defining `_tls_used` kept first in
  `.rdata`. Read-only data contains the empty
  `__RUNTIME_PSEUDO_RELOC_LIST__` to `__RUNTIME_PSEUDO_RELOC_LIST_END__`
  range and MinGW's `__CTOR_LIST__` and `__DTOR_LIST__` arrays, each with
  a leading -1, retained entries and a final null pointer.
- `.pdata` sorts relocated 12-byte entries by the first RVA, the start of
  the function. `.xdata` holds unwind information. `.bss` includes common
  symbols and has no file bytes.
- `.idata` keeps each `.idata$2` through `.idata$7` set in file and archive
  member name order. The directory ends with 20 zero bytes. `__pe_imports`
  and `__pe_imports_end` bound the directory including the terminator.
  `__pe_iat` and `__pe_iat_end` bound the import address table.
- `.CRT` keeps sorted initialization, termination and TLS callback arrays.
  `.tls` starts with the input defining `_tls_start`, followed by remaining
  `.tls$AAA`, `.tls` and `.tls$` inputs, then the other `.tls$*` inputs in
  name order with `.tls$ZZZ` last. The PE TLS directory entry names the
  40-byte `_tls_used` object when defined.
- The format appends `.reloc` for absolute 64-bit address fixups, grouped
  by 4 KiB page, with a zero padding entry for an odd count.

For a custom layout, use `[[format(pe)]]` with AMD64 COFF inputs, define
`global __ImageBase` and supply the directory bounds above when applicable.
The format uses the section named `.pdata` for the exception directory.
Its `base` defaults to `__ImageBase` and must be 64 KiB aligned. To make a
pointer to the base rebase with the image, define the symbol relative to
a section, for example `global __ImageBase = . - 0x1000;` at the start of
the first section at RVA 0x1000. The file and section alignments
(`file_align`, `section_align`) default to 512 and 4096 bytes. Both are
powers of two. File alignment ranges from 512 to 65536 and section
alignment is at least 4096 and at least the file alignment. Up to 96
nonempty sections must follow the headers in placement order with only
alignment gaps. Other parameters have the defaults above and the macro
names in lowercase without `PE_`, for example `dynamic_base` and
`stack_reserve`. The definition is in `model/formats.ld`.

For PE, the linker writes only AMD64 executables. It does not produce DLLs,
exports, delay imports or runtime pseudo-relocations. Auto-import is an
error. The checksum is zero. The file has no debug directory, debugging
sections or COFF symbol table. Section names are limited to eight bytes.
There is no AArch64 PE support or COFF relocatable writer for `ld -r`.

### ELF thread-local storage

A [profile](models.md#profiles) can restrict `tls_models`. An empty
list disables the `thread_local` feature and rejects even unused
`[[thread_local]]` declarations. An explicit `[[tls_model("...")]]`
must be supported by both the target and the profile. If the profile
allows just one static model, that is the default. With only dynamic
models, specify one explicitly.

On x86-64, AArch64 and PowerPC with both static models available,
`-fPIC` defaults to `initial-exec`. Otherwise, including with `-fPIE`,
definitions use `local-exec` and references to definitions outside the
group use `initial-exec`. See [MIPS](targets.md#mips-position-independent-code)
for the effect of `-mabicalls`.

`local-exec` requires an executable. `initial-exec` needs no call but
requires static TLS space from the loader. glibc reserves it for startup
libraries and a small amount for `dlopen`.

Only x86-64 and AArch64 support `global-dynamic` and `local-dynamic`.
Both require an explicit model and a TLS descriptor resolver supplied
by the loader. For `local-dynamic`, define the symbol in the group or
declare it with non-default visibility.

### Whole-program exports

`--print-export-list=FILE` writes one ELF link
name per line, sorted and without duplicates, after a successful link.
It lists global and weak definitions resolved to Cross objects marked by
`-fmark-cross-object` when an unmarked object or an extracted unmarked
archive member refers to them. Undefined global and weak names recorded in
`-R` inputs also count. The link's entry, `EXTERN`, `-u`, and symbols
named in linker-script expressions or by `PROVIDE` count as outside uses.
The scan precedes section garbage collection and leaves the link unchanged.
For references from a separate image that no input records, add those
names with `EXTERN` or `-u`.

### Code order

Use `--sample-profile` with [line or probe samples](#sample-profiles).
Compile with `-ffunction-sections`. In each input description with at least
two sampled sections, hot code goes first. The remaining sections follow
in input order except where cold code fills alignment gaps. Line counts
use `STT_FUNC` names. `NAME.cold` needs a record of its own. Missing
sections count as never run, so include all code that runs.

For a probe profile, a managed function supplies totals, entry counts and
direct call-target observations when a relocatable object descriptor agrees
with its ID and checksum. `ld` reports stale descriptors. Unknown sections
are left out of the cache gap-fill candidates. The link uses compiler
block-range estimates only when the object records the same probe input
signature. Capture PCs belong to their linked capture ELF and are joined
with execution counts before producing the sample text.

The linker groups frequent callers and callees, starting with the most
samples per byte. It estimates unaccounted calls from relocations. Without
cache facts the clusters follow in density order. With `-march` the
linker can shift clusters within one way of the L1 instruction or unified
cache. It weighs conflicts using calls, shared callers and samples per
cache line. Block counts improve the estimate where available.

The order depends only on the inputs, the script, the profile, and the
cache, and is the same on every host. For an unsorted description ordered
with temporal cache facts, placement ties follow input-file name and then
section order within that file. `--print-section-order=FILE` writes
one input section description per line. It writes `*(source("NAME"))`
when a defined function or object identifies the section, including
symbols whose link and source names are the same. It qualifies ambiguous
names with an input file when that identifies one section, and writes
literal section names for other sections. Exact section names containing
`::` are quoted. Seeds accept both source and literal section selectors. Link
profiles accept source names for function and call-target records, with
link names taking precedence at a function's profile lookup.
Each description's order follows a comment naming its output section
and script line. With cache facts, a second comment reports the modeled
score for that description. It sums conflicts between its code and all
profiled code in the same output section, using their final cache sets
and counting each pair once per description. Lower scores indicate less
estimated interference with the same inputs and cache.

In a GNU or image layout, place `INCLUDE FILE` inside the output section immediately before the
descriptions to order. Fragments with source selectors use Cross `ld`.
GNU ld accepts fragments with ordinary section selectors. One INCLUDE can
cover adjacent input section descriptions. Split the generated fragment at
output section boundaries and intervening script commands such as symbol
assignments. Both linkers place each input section at the first description
that matches it. Leave the original descriptions in the script to collect
sections the file omits. While `ld` writes FILE, it reads an `INCLUDE` of
FILE as empty, so linking with the same script regenerates the order.

```text
.text : {
    *(.text .text.boot)
    INCLUDE order.ld
    *(.text.*)
}
```

Section ordering applies to final links. `--print-section-order` requires
a sample profile or a temporal profile.

### Temporal profiles

Pass `--temporal-profile=FILE` to use measured
instruction reuse when placing code. Use it with `--sample-profile=FILE`
to retain function counts, block heat and call-chain information. Alone,
the temporal profile supplies function heat from piece visits. The
`cpu` model selected by `-march` supplies the cache geometry. A link
without cache facts can still order hot sections by density.

The file contains whitespace-separated records, one per line, and may be
compressed like a sample profile. Blank lines and lines whose first
nonblank character is `#` are ignored. Numbers are
unsigned decimal. The first record gives the format version. For example,

```text
temporal 1
piece 0 900 "update"
piece 1 420 "consume" 12 0
location "consume" 12 0 160 32 48
edge 0 1 117
```

- `piece ID VISITS NAME [LINE DISCRIMINATOR]` declares the next vertex
  of the graph. IDs start at zero and increase by one. NAME is a function
  link name. Double quotes support spaces and backslash escapes within
  the name. VISITS counts entries into this piece in the fetch stream.
  A piece without ranges or a line key covers the whole function.
- `range ID BODY_SIZE OFFSET LENGTH` assigns a nonempty byte interval
  relative to the function entry to a previously declared piece without a line key. It
  applies to a function of exactly BODY_SIZE bytes. Ranges for the same
  function and body size must be disjoint. A whole-function vertex is
  exclusive with ranges for the same function. A producer can split large
  bodies into pieces, or describe discontiguous code with several ranges.
- `relative ID DENOMINATOR OFFSET LENGTH` expresses the same half-open
  interval as fractions of the function body. For a body of S bytes
  the endpoints are floor(S × OFFSET / DENOMINATOR) and
  floor(S × (OFFSET + LENGTH) / DENOMINATOR). Empty projections are
  skipped. Use one denominator for all pieces of this function and keep
  them disjoint. This coordinate system estimates where a chunk moves
  when a function grows or shrinks. Use a byte range when an exact
  body extent is required, or a source key when code moves within a body.
- `location NAME LINE DISCRIMINATOR BODY_SIZE OFFSET LENGTH` supplies a
  range by source key. Append these records after the piece declarations.
  The linker joins them by (NAME, LINE, DISCRIMINATOR) and ignores keys
  absent from the graph. Each source key identifies one piece.
  LINE is the offset from the function declaration line and DISCRIMINATOR
  identifies a path on that line, as in a sample profile. For a changed
  build a producer can map that key through its line table and supply
  updated ranges while retaining the measured edges. A line key with
  no matching range is skipped. Size checks detect changed extents.
  A producer reusing byte ranges across builds must also verify that their
  contents still correspond when the extent stays the same.
- `edge A B COUNT` connects two distinct previously declared pieces.
  Each unordered pair occurs at most once. For each pair of consecutive
  visits to a piece, count each distinct intervening piece once if the
  reuse interval fits the producer's working-set window. Sum both
  directions. Choose a window near the instruction-cache capacity in
  distinct code bytes. Start a new history at each independent capture.
  An absent edge between declared, resolved pieces represents zero
  observed co-activity. Omit unobserved pieces to leave their costs to
  the sample profile.

The linker matches unique, sized ELF function definitions by link name
and applies their ranges within the defining input section. Unknown,
ambiguous and stale endpoints supply no placement evidence. A crossing
cache line receives the measured cost in proportion to each piece's
share. When a set holds more distinct lines than it has ways, line pairs
covered by the graph use the observed edge weight. Sections with more measured cross-section reuse
are placed first as independent sections. The remaining sections retain
their call chains. Uncovered pairs use
the ordinary cache model. The same section order can be written with
`--print-section-order` and included in a linker script.

### Cache placement

`ld` can place code and data so that what runs
together does not share cache sets. It takes the misses from captures of
the running program, made by an emulator or a simulator, and the cache
sizes from the `cpu` model of `-march`. Three kinds of link take part:

```sh
# 1. The program as it is, with the place of every input section.
ld -march=vr4300 -T app.x --print-cache-map=captured.map -o app.elf app.o
# 2. The same input with captures of that image: a placed image and its map.
ld -march=vr4300 -T app.x --cache-map=captured.map \
    --cache-trace=line:scene1.bin --cache-trace=line:scene2.bin \
    --print-cache-map=placed.map -o app.elf app.o
# 3. Every later link needs only the placed map.
ld -march=vr4300 -T app.x --cache-map=placed.map -o app.elf app.o
```

The second link takes longer than the others and more memory. It searches for
an order several times and keeps the one with the fewest misses in the complete
captures. A cache whose misses do not fall keeps its order. `--verbose` reports
the counts before and after. Capture each uninterrupted stretch of the program
in a file of its own. Code that the captures never ran counts as unused, so they
should cover what matters; check the result with other work.

The map tells `ld` which sections changed since the capture. If none did, the
second link needs no map: without `--cache-map`, `ld` takes the captures for
those of the image that the same command writes without them.

The third link finds a section by its file, its name and its number among the
equally named sections of the file. A file that is not among the inputs
matches the input with the same name in another directory, so builds with
different output directories can share a map. A section whose old place is
free keeps it. When sections grew, those that the captures visited stay
first, and the others make room. A visited section without room for itself
takes a place with the same cache sets, and new sections fill gaps. If the
start of a description moved by more than the size of a cache way, its
sections move by whole ways and so keep their sets. The same input gives the
same image as the second link. A description whose places fail a check of the
link keeps its order in the script, and a note names it and the check.

Sections move only within the input description that collects them. Sections
of `KEEP` and sorted descriptions, `SUBALIGN` outputs and overlay statements
keep their order, and so does a link that needs branch veneers. With captures,
the entry point and symbols that other link scopes import keep their
addresses. A
description may grow by 1/128 of its size, at least one cache line and at most
4096 bytes, so that gaps can separate sections; `--cache-trace-slack=BYTES`
sets another limit; if the script leaves no room, `ld` places without it. A
description whose new order fails a check of the layout, such as an `assert`,
keeps its order, and a note names it and the check. The options apply to
static final links.

Overlays share addresses, and a capture does not show which of them was in
memory. Name them after the file, as in
`--cache-trace=line:scene1.bin,images=main:level1`. A name stands for the output
section with that name and for those whose name continues it after a dot, as
the sections of an image do. An output section that no name covers was not
there if its inputs share addresses with a named one. Where no name decides,
sections at shared addresses keep their order.

A map is a text file. The first line is `cache-map 1`. A section has its
address, size, code fingerprint (zero for data), visits and number in
hexadecimal, then its file and name in double quotes. Lines that start with `@`
give the address, size and name of an output section, and lines that start
with `=` the address and name of a script symbol. Maps and captures may be
compressed with zstd or gzip.

A capture consists of little-endian 32-bit words. It records physical
addresses below 512 MiB; the linker compares them with the low 29 bits of the
linked addresses, so an image may run in any segment that maps this memory.
In the `line` format, bits 31–30 give the kind of a word:

| Bits 31–30 | Meaning |
| --- | --- |
| 0 | Fetches from one 32-byte line: bits 23–0 are the address divided by 32, bits 29–27 and 26–24 the first and the last word. |
| 1 or 2 | Data reads, or accesses with at least one write, in one 16-byte line: bits 21–0 are the address divided by 16, bits 29–26 and 25–22 the first and the last byte. |
| 3 | If bits 31–25 are all ones, a frame boundary, whose next word is skipped. Otherwise a MIPS `CACHE` instruction with the operation in bits 29–25 and the address divided by 16 in bits 21–0. |

The `run` format has two words per record and holds only fetches: the address
of the first instruction in the MIPS segment `kseg0`, then the number of
instructions in the low half and of repetitions in the high half. Records of
other segments are skipped.

### Stable code order

Pass any of `--section-order-seed`,
`--section-order-slack`, `--section-order-reserve`, or `--section-order-report` with
`--print-section-order` and a sample or temporal profile to generate a
stable fragment. Use the same
GNU or image layout with `INCLUDE order.ld` when generating the order or
linking with it. Start with a fresh order that includes growth room.

```sh
ld -T app.ld app.o -o app.elf --sample-profile=app.prof \
    --print-section-order=order.ld --section-order-slack=32
```

For later builds, pass the previous fragment as the seed. This example
updates the fragment in place and writes a churn report.

```sh
ld -T app.ld app.o -o app.elf --sample-profile=app.prof \
    --print-section-order=order.ld --section-order-seed=order.ld \
    --section-order-slack=32 --section-order-report=churn.tsv
```

Omit `--section-order-seed` when you want the linker to compute a fresh
layout, for example after a major profile update. For cache-aware
placement, use the same `-march` in both steps. Paths in the seed and
report options are relative to the working directory. To link using an
existing fragment, omit the order generation options and the profiles.
Location-counter assignments and ordinary section selectors work with
GNU ld and Cross `ld`. Source selectors use Cross `ld`.

A seed can also be an ordinary fragment from `--print-section-order`.
Import it with its original objects and script to capture their offsets
and sizes. Use `--section-order-slack=0 --section-order-reserve=0` to keep
its packed layout when importing it. A stable fragment records the code ranges, cluster
boundaries, and slots in versioned comments.

A seed keeps its reserves. With both slack and reserve zero, a fresh
fragment records the packed layout of a profile link with an empty
`INCLUDE`. Shrinkage and removal free space. A unique match of contents
and relocation fingerprint can preserve a slot across a rename. Growth,
changed call weights and cache conflicts can move sections.

The linker tries gaps and appends, including line shifts when cache
facts are available. Without cache facts it prefers an outgrown section's
home cluster, then aligned gaps in call-weight order, then a new cluster.

`--section-order-padding=BYTES` sets a cumulative byte budget for each
seeded range. When a gap in the range could hold the section, an append
charges its entire extension against the budget. Otherwise the budget
covers the bytes beyond the minimally aligned append, including any
additional line shift. The default is one cache way multiplied by the combined
heat of the sections seeking placement divided by the hottest linked
section's heat, rounded down and capped at one way and the seed range's
capacity. Heat comes from samples when present and temporal visits
otherwise. A zero budget allows reuse and minimally aligned appends.
The option requires `--section-order-seed`. Use
`--section-order-slack` to set the reserve after a hot cluster.

`--section-order-reserve=BYTES` leaves space before each fresh ordered
description, at least 64 bytes by default. The linker rounds the reserve
up to the range alignment and aligns the start after it. The fragment
records the absolute start and emits location-counter assignments to
the resulting absolute slot addresses. Put the INCLUDE before the
descriptions it represents. Code placed before those descriptions
follows the script.

A seeded link keeps that absolute start while the preceding content ends
at or below it, even if the output section's base changes. If the prefix
grows past the anchor, the range advances by the smallest multiple of
its recorded alignment that clears the overlap. The written fragment
records the new start. Generate a fresh order to restore the reserve.
A zero reserve records the packed start. Older seeds with relative slots
keep their relative placement. When a preceding description overflows into such a
range, the linker can spend padding to preserve its cache sets or, with
temporal visits, try line shifts. The padding budget is one cache way's
size multiplied by the range's heat divided by the hottest section's
heat.

With `--section-order-range-conflicts`, a seeded link with cache facts
compares aligned starts for each displaced range in layout order. It
tries cache-line steps through one way, respecting the range alignment,
the address space, memory regions and script assertions. An explicit
`--section-order-padding=BYTES` also caps the extra shift of each range.
The default shift limit is independent of the range's heat. Ranges that
still fit keep their starts.

The linker weighs interference against the extra padding and displacement
of later ranges. A temporal profile can also move code within a range.
Check the report when addresses must remain fixed.

Stable ranges require explicit code-only input descriptions without
`SUBALIGN`. Regenerate the fragment for changed objects before consuming
it. The link fails if linker-generated thunks overrun a reserved slot.

The fragment reports total padding in bytes. `--section-order-report=FILE`
writes a tab-separated report with the old and new section selectors,
output-relative offsets, sizes, and reasons for changes. For absolute
ranges, a `# start` row gives the old and new absolute starts, the
forward displacement in bytes, and the padding before the range.
A whole-range shift appears in that row. A seed's
literal selector that the new fragment writes as a source selector for the
same section is reported as `respelled` rather than `renamed`. The report
also gives the number of clusters, occupied bytes, and padding bytes per range.
Padding includes ordinary alignment, reserved space, and holes left by
edits. The initial generation has no old offsets or sizes to compare.

### Symbols

Repeated strong definitions of an absolute symbol are accepted
when their values agree. A definition in a section discarded by a symbols-only input
does not cause a multiple-definition error. Other strong definitions must be
unique. A strong definition replaces a weak one in either input order,
including when either or both definitions come from `--just-symbols`.
A common symbol takes precedence over weak definitions and yields to strong
ones. Common symbols of one name merge to the largest size and alignment
and are allocated in an input section named `COMMON` (MIPS small commons
in `.scommon`) of the file that defines them. An undefined ELF weak symbol is zero.
Of several ELF COMDAT groups with one signature, the first is linked. An archive
member is linked when it defines a symbol that a strong reference needs,
wherever the archive and the reference appear on the command line; the first
archive on the command line that defines the symbol provides it. ELF weak
references link no member. A linker-script assignment defines its symbol
even when an object also defines it.

### Image scripts

Scripts pass through the in-process Cross preprocessor,
which supports `#include`, `#define`, and `#if`, with command-line definitions
from `-D` and removals from `-U`. The linker predefines `$::source::layout` as
1 in every script it preprocesses, and `cpp` and `cc` never define it, so a
header shared with source can keep source-only declarations out of layouts
with `#ifndef $::source::layout`. Each script, including one that a `link`
declaration names, is preprocessed on its own: it sees the command-line macros
but not the macros that the naming script defines. Use `-I DIR`, `-IDIR`,
or `--include-path=DIR` to add include
search directories in command-line order. A quoted `#include` also
searches the including file's directory first. Script identifiers and
preprocessor macro names can contain `$`. After preprocessing, a script
containing an `image`, `format`, `output`, `symbols`, `sections`, `fixups`, `relocations` or
`link` declaration uses the image language, as does the default Windows
layout. Other scripts and the default ELF layouts use the GNU language
below. Diagnostics retain the source locations of included and expanded text.

An image layout accepts `INCLUDE FILE` at top level, inside an image,
and in a section body. The linker reads the fragment as commands of the
enclosing context. A section fragment inherits the image group and
section attributes. Quote filenames that contain spaces. The linker
searches the working directory, its library search path (`-L`), then the
including script's directory. Fragments can nest up to 16 levels.
Use `#include` for preprocessor expansion and `INCLUDE` for generated
section orders.

```text
#include "memmap.h"
#define BODY text { *(.text*) }; data { *(.data*) *(.rodata*) };

image app (.v = APP_START, .p = 0) {
    global app_start = .v;
    [[align(16), keep]] text { *(.text.boot) *(.text*) };
    .v = align(.v, 16);
    rodata { *(.rodata*) };
    data { *(.data*) };
    [[noload]] bss { *(.bss*) *(COMMON) };
    global app_end = .v;
    assert(app_end <= APP_LIMIT, "app too large");
}
image overlay1 (.p = 0, .v = OVERLAY_SLOT) { BODY }
image overlay2 (.v = OVERLAY_SLOT) { BODY }
```

`image NAME (.v = EXPRESSION, .p = EXPRESSION) { ... }` starts an image.
The designators may appear in either order; `.v` is required and `.p`
defaults to `.v`. `.v` is the run (virtual) address and `.p` the load
(physical) address. Images may overlap. Statements are evaluated eagerly in
script order. Use preprocessing to define macros and `-e` to select the
layout's entry point.

Inside an image, `NAME { DESCRIPTIONS };` places an output section named
`IMAGE.NAME` at the counters and advances both by its size. `[[noload]]`
creates a NOBITS section and advances `.v` only. `[[align(N)]]` aligns both
counters first and raises the section alignment to N bytes; N must be a
nonzero power of two. `[[keep]]` keeps the section's inputs with
`--gc-sections`. `[[readonly]]` clears the output section's writable flag
even when an input is writable. Attributes may be combined in one
`[[...]]` list or written in successive lists.

Use `[[end_at(TOP)]]` to place a section below an exclusive run-address
limit. With `align(A)`, its start is `(TOP - body_size) & ~(A - 1)`;
A defaults to one. For example, `[[noload, end_at(limit), align(16)]]`
places the body within fifteen bytes of the limit. The load counter follows
the usual alignment and load rules. Both attributes read the incoming
counters. The linker measures the actual body at run address zero, then
at each calculated start until the start repeats on consecutive trials.
Each trial sees the same earlier script values. Only the settled placement
defines symbols, emits data, or checks assertions. A section that cannot fit
or whose start does not settle within 64 trials is an error.

A section body may also contain assignments, assertions, and data
statements, in order with the input descriptions. `.` is the current run
address inside the section, also available as `.v`. Its starting run
address is available as `IMAGE.SECTION.v` throughout the body. For example,
`. = . + 16;` adds sixteen bytes of zero-filled padding. The counter can
only move forward. `.p` tracks the corresponding load address, or stays
fixed in a `[[noload]]` section. Use `u8(EXPR);`, `u16(EXPR);`,
`u32(EXPR);`, and `u64(EXPR);` to write the low 8, 16, 32, or 64 bits of
an expression in the target byte order. Data statements require a loadable
section. Data reserves its width where written. Its value uses the counters
and values already assigned at that point, and can also take addresses
and sizes defined later in the layout.

Each description is GNU's `FILE(SECTION ...)`, with `*`, `?`, and `[...]`
wildcards, `EXCLUDE_FILE` and the GNU sorting wrappers. Prefix a
description with `INPUT_SECTION_FLAGS (SHF_ALLOC & !SHF_STRINGS)` to
require allocated sections and exclude string sections. Flag masks use
the same syntax as in GNU scripts. Use `KEEP(DESCRIPTION)` to keep an
individual description's inputs. An optional `GROUP:` prefix selects a
compilation group. `*:` selects every group available in the link. Inside
a `link` scope a bare description selects that scope's inputs across all
their compilation groups, including in `size(...)`. A layout shared by
several scopes can use the same image name in each. Older scoped layouts
that relied on an image name to narrow a bare selection must write the
intended group prefix explicitly. Outside a scope the bare description
selects the group named like its image, or the default group if no such
group exists. Inputs without
a group belong to the default group. An object's non-allocated, excluded
`.cross.groups` table gives the groups of its sections and takes precedence
over a `NAME=FILE` input prefix. For unlisted assembler-generated
`.eh_frame` and MIPS `.pdr` records, the initial-PC relocation identifies
the function's group. When one section describes several groups, each
receives its records and the common unwind entries they reference. Other
unlisted sections belong to the default group. A relocatable link records
the resulting section ownership in its table. Each input section
is placed by its first match in script order. A surviving allocated input
section that no description places is an error naming the section; empty
sections, notes, and processor-specific metadata sections such as MIPS
`.reginfo` and `.MIPS.abiflags` stay outside images, in the ELF output only.

Use `FILE(source("PATTERN"))` to place sections by the qualified source
names of their definitions. For example, `*(source("io::read"))` selects
each section defining that source name regardless of the compiler's
mangling model. Source patterns use the same wildcards as section names.
A pattern that names several definitions selects their sections. A
selection takes the whole input section and respects the file and
compilation-group filters. Use `-ffunction-sections` or `-fdata-sections`
when selecting individual definitions.

An exact input section or source selector with no eligible input emits a
source-located warning. Use `optional(.old)` or
`optional(source("io::old"))` when a definition may be absent.
`--fatal-warnings` makes an unmatched-name warning fail the link.
An image script can use `extern(source("NAME"));` or
`extern("LINK-NAME");` at top level to keep a definition. See `EXTERN`
below for the common selection rules.

The other statements, also allowed outside images except counter assignments,
are `NAME = EXPRESSION;`, `global NAME = EXPRESSION;`,
`hidden NAME = EXPRESSION;`, and
`assert(EXPRESSION, "message");`, where adjacent strings form one message.
A name can be qualified, as in `global net::buffer_end = .v;`, which is the link
name `net::buffer_end`, and any link name can be written in double quotes.
Plain assignments define script values;
`global` also defines a symbol visible to objects and in the ELF symbol
table. `hidden` defines a symbol usable by objects in the same link, listed
in the map and bound locally in the ELF. An importing scope receives only
global and weak symbols. An unconditional symbol assignment in the
importing layout takes precedence over an imported definition. A GNU
`PROVIDE` or `PROVIDE_HIDDEN` keeps an existing imported value. A name
declared `hidden` remains local across reassignments in the same link.

A run address in a section carries its section through assignments,
addition or subtraction of a numeric offset, and `align`. This includes
`.` inside a section, a placed section's `.v` field, and `.v` just after a
nonempty section. The exported symbol uses that section, including at its
end. A new image or an explicit `.v = EXPRESSION;` in the image body sets
an absolute run counter. Load addresses and numeric values are absolute.
`.p = EXPRESSION;` sets the load counter in the image body.

Expressions can read earlier script names and the link's global and weak
object symbols. They can read a section-defined symbol's run address after
its section is placed.
`DEFINED(NAME)` tests whether an object defines the symbol or the script
has assigned it at that point. It is unaffected by garbage collection.
Expressions use integers, the counters, C's arithmetic,
bitwise, comparison and logical operators, and `?:`. Logical operators and
`?:` evaluate only the selected operands. `align(EXPRESSION, N)` rounds up
to a multiple of the nonzero power of two N. `size(DESCRIPTIONS)` measures
without placing: it is the number of bytes that a section of those
descriptions would take at that point, from an address aligned to the largest
alignment of its inputs; inputs that an earlier description placed do not
count. So `.v = (TOP - size(*(.bss*))) & ~0xf;` followed by
`[[noload]] bss { *(.bss*) };` places the section below `TOP` when its
inputs align to at most 16 bytes. A placed section's fields are
`IMAGE.SECTION.v`, `.p`, and `.size`. An image's `.v` and `.p` fields give
its counters after its body. Its `.start_v` and `.start_p` fields are the
initial counters, and `.size` is the advance of its load counter. Images
in the same layout share symbol resolution.

With `--gc-sections`, the entry, `-u`, `extern(...)` (including
`source(...)`), `[[keep]]`, `KEEP(...)`, and `SHF_GNU_RETAIN` select
roots. Assignments, including `global` assignments, use the surviving
layout. Reading a counter or a layout field leaves collection unaffected,
including fields of an empty output section. A required exact selector
in `size(...)` that matches only collected inputs is an error. Keep those
inputs explicitly, or use an optional selector when their absence is valid.

Use `-o NAME=FILE` to write a named image or output. Give distinct named
outputs and maps separate destination files. Input and scope layout files
are protected even when a destination names one through a symbolic or hard
link. The default image
format is `[[format(binary)]]`. It writes the loaded sections the image
places, from the lowest load address to the end of the last such section.
Gaps are zero-filled. An image with no loaded bytes writes an empty file.
When the layout's only top-level image applies a format definition,
plain `-o FILE` writes that image in its format.
Link scopes and output blocks do not count as images. For a built-in
format or multiple images, plain `-o FILE` writes the combined ELF with
debugger symbols and the images' load segments. A load segment covers
its members from their lowest run address through their highest end,
including sections placed downward with `end_at`. NOBITS extends the memory extent. A segment that
contains only NOBITS has a file size of zero. File-backed sections above
a lower NOBITS run can start another segment. The physical base equals
the virtual base unless the layout supplies a load counter with `.p`.

Put `[[format(elf)]]` after an image name to write a static ELF with the
selected image's sections and load segment. The image places sections in
the usual way. `entry(EXPRESSION)` overrides the link entry and
`flags(EXPRESSION)` overrides the ELF header flags.

### Containers and record outputs

An `output NAME { ... }` block assembles
bytes in statement order. Its format defaults to binary.
`[[format(text)]]` declares a text output, with byte encoding still given
by its statements. Within the block, `.p` is the file offset of the
current statement. Layout values, object symbols, and fields such as
`payload.text.v` can supply addresses and sizes. Use `DEFINED(NAME)` to
test a script or object definition. For example

```text
image payload (.v = 0x80000400, .p = 0x1000) {
    text { *(.text*) };
}
output cartridge {
    u32be(0x80371240);
    u32be(payload.text.v);
    u32be(checksum(crc32, body, end));
    text("DEMO\0");
    pad(0x40);
    mark(body);
    sections(payload);
    mark(end);
}
```

- `u8(EXPR)` and `u16le`, `u16be`, `u32le`, `u32be`, `u64le`, `u64be`
  write unsigned integers of the indicated bit width and byte order. An
  integer outside the field's range is an error. Integer fields reserve
  space immediately and may refer to marks later in the block.
- `text(STRING[, LIMIT])` writes bytes from a literal or a record's
  `name`. The optional limit truncates in bytes. Strings support `\n`,
  `\r`, `\t`, `\0`, `\"`, and `\\`. No terminator is added.
  `decimal(EXPR)` and `hex(EXPR[, DIGITS])` write unsigned numbers in
  ASCII. Hexadecimal numbers use lowercase digits, an optional minimum
  width padded with zeros, and no `0x` prefix.
- `fill(COUNT[, BYTE])` repeats a byte. `pad(OFFSET[, BYTE])` fills up to
  an absolute file offset. The fill byte defaults to zero. Use
  `pad(align(.p, N))` to align the file position.
- `mark(NAME)` saves the current file offset. `mark(NAME, EXPR)` saves
  the value of EXPR evaluated at that point instead. Inside `records`,
  `mark(end, address + size);` lets the next row read `end[index - 1]`.
- `assert(EXPR, "message")` checks an expression at its position.
- `sections(IMAGE[, "SECTION-GLOB", ...])` places the selected loaded
  sections of an already linked image or link scope at the current file
  offset. It starts with the lowest selected load address and preserves
  relative load addresses, filling gaps with zero bytes. With no
  patterns it places all loaded sections of the source. A second
  `sections` statement appends its own range at the next byte.
- `checksum(ALGORITHM, BEGIN, END)` in an integer field computes over
  the half-open range of file offsets `[BEGIN, END)`. Algorithms are
  `sum32` (byte sum modulo 2^32), `crc32` (CRC-32/ISO-HDLC as used by
  ZIP), and `n64_6102` (CIC-6102 over a word-aligned 1 MiB range of
  big-endian words, with CRC1 in the upper 32 bits and CRC2 in the lower
  32). Use `u64be` for the adjacent N64 fields. Integer fields without
  checksums are written first. Checksum fields are then evaluated in
  script order, with the current field and any later checksum fields
  still zero.

Declare symbol records before an output uses them. For example

```text
symbols api [[from("payload"), section("payload.text"), defined,
              name("api_*"), sort(address)]];
output addresses [[format(text)]] {
    records(api) {
        hex(address, 8); text(" "); decimal(size); text(" "); text(name); text("\n");
    }
}
output index {
    u32le(api.count);
    records(api) { u32le(address); u32le(size); u8(binding); u8(type); text(name); u8(0); }
}
```

- `defined` is the default. `undefined` selects undefined symbols.
  By default the source is the linked symbol table, including local
  symbols and excluding file and section records. `[[inputs]]` reads
  the regular symbol tables of ELF objects, ELF executables and ordinary
  AMD64 COFF objects on the command line. It uses the address or section
  offset recorded in each file. A stripped
  executable without a regular symbol table contributes no records.
  Inputs are read without resolving one input against another, so an
  undefined symbol in an object remains visible when another defines it.
- `from("GLOB", ...)` matches image names, link-scope names, or
  command-line group names with `inputs`. `section("GLOB", ...)` matches
  the symbol's section. `name("GLOB", ...)` admits names matching a
  pattern. `exclude("GLOB", ...)` rejects matching names. `code`
  selects symbols in executable sections. `where(EXPR)` retains rows
  where the expression is true. Use `matches("GLOB")` in a row
  expression to test the symbol name.
- `sort(name)` sorts bytewise by name. `sort(address)` sorts by
  address with a name tie-break. Otherwise records retain symbol-table
  order. `unique(name)` or `unique(address)` retains one row per key.
  `prefer(EXPR)` selects the largest unsigned score for each key.
  Equal scores keep the first row in the chosen order.
- `gaps(FALLBACK)` requires address sorting and uniqueness. It inserts
  an empty-name row where a nonzero-size symbol ends before the next
  symbol, and a final row at the last symbol's end. The fallback gives
  the final symbol's extent if its size is zero. Synthetic rows have
  zero size, binding, and type.
- `records(TABLE[, STRIDE]) { ... }` runs its statements for each row
  or every STRIDE-th row, starting at index zero. The integer fields
  are `address`, `size`, `binding`, `type`, and `index`. Binding and
  type are the ELF symbol codes. A table supplies `.count`, `.first`,
  and `.last` (row count and first and last address, or zero
  addresses when empty). A mark in a record is indexed by row and is
  referenced as `NAME[index]`. `prefix(BLOCK, LIMIT)` gives the common
  prefix length of the current and preceding names, truncated to LIMIT
  bytes. At the start of each BLOCK-row block it gives zero. The
  `suffix(BLOCK, LIMIT)` statement writes the rest of the truncated name.

### Format definitions

Use a format when several images share a file
layout, or when an image needs a header, a directory or extra mapped
data. This format writes a short header, then a directory of addresses,
sizes and file offsets, then the loaded bytes with no gaps between them.

```text
format packet(tag, version = 1) {
    sections parts [[from(image), where(loaded && size != 0)]];
    u32le(tag); u16le(version); u16le(image.machine);
    u64le(image.entry); u32le(parts.count);
    u32le(sum(parts, size));
    records(parts) {
        u64le(address); u32le(size); u32le(raw[index]);
    }
    records(parts) { mark(raw); contents(); }
}
image app [[format(packet, tag = signature), entry(app.code.v)]] (.v = 0x4000) {
    [[name(".text")]] code { *(.text*) };
    data { *(.rodata*) *(.data*) };
    [[noload]] bss { *(.bss*) *(optional(COMMON)) };
    signature = 0x12345678;
}
```

Write this image with `ld -T layout.ld -o packet.bin input.o` or
`-o app=packet.bin`. The first directory entry refers forward to
`raw[0]`, the file position at the start of the first section's bytes.

Declare a format at top level with
`format NAME(PARAM, PARAM = DEFAULT, ...) { ... }`. Apply it with
`[[format(NAME, PARAM = EXPR, ...)]]` after the image name. Definitions
can follow their uses. Give arguments by name in any order. Each parameter
without a default requires an argument. Unknown and duplicate arguments
are errors. Each image evaluates its arguments and the defaults it needs
in the layout environment at the end of its body, before the format adds
sections. A parameter is visible inside the format body. It does not
change the layout value of the same name.

In a format, `image` denotes the image being written. Use `image.start_v`,
`image.start_p`, `image.v`, `image.p`, `image.size` and
`image.SECTION.FIELD` as for a named image. `image.entry` is the link
entry address unless the image specifies `entry(EXPR)`. `image.machine`
is the machine number recorded by the inputs (ELF `e_machine` or COFF
`Machine`). The inputs must agree. The format's file statements work like
an `output` block,
including `.p` for the file offset and `sections(image)` for the loaded
image. Parameters, table names and marks are local to the application and
shadow layout names.

The linker looks up the shipped `pe`, `dol` and [`rpx`](#rpx-output) definitions by name.
`dol` writes a 256-byte big-endian header, then up to seven code and
eleven data segments. Align each segment to 32 bytes. Adjacent sections
of the same kind can share a segment; its file size rounds up to 32 bytes.
Place `noload` sections together in increasing address order: they describe
one zero range that must exclude all loaded bytes, including padding.

To override a shipped
definition, write `format NAME(...) [[replaces]] { ... }`. A replacement
must name a shipped definition. The built-in names `binary`, `elf` and
`text` cannot be redeclared.

### Section, fixup and relocation records

Declare these tables at top level before
use or inside a format. The statement `sections(app)` still writes
bytes. A declaration such as `sections parts [[from("app")]];` names a
table. All three kinds of table accept the following filters.

- `from("GLOB", ...)` matches image or link-scope names. In a format,
  `from(image)` selects just the applied image.
- `section("GLOB", ...)` matches the qualified output section name
  `IMAGE.SECTION`, even when `[[name("...")]]` changes the recorded name.
  For a GNU link scope it matches the GNU output section name.
- `where(EXPR)` keeps rows for which the expression is nonzero.

`sections NAME;` lists output sections in placement order, including
empty image sections. Use `where(size != 0)` to omit empty ones. In a row,
`name` is the declared section identifier or the string supplied by
`[[name("STRING")]]`. Use `text(name)` to write it and `matches("GLOB")`
to test it. `address` and `load` are the run and load addresses. `size`
and `align` give the size and alignment in bytes. `loaded`, `writable`
and `executable` are zero or one. In a section row, `contents();` copies
the relocated bytes at the current position. A `[[noload]]` section
contributes no bytes. An explicit name also applies to a named ELF image.
The combined ELF keeps the qualified names.

Add `inputs` to a `sections` declaration to visit the input sections of
each matching output section in placement order. The `section` filter
still matches output sections. Each row now gives the name, extent,
flags and relocated bytes of one input section. `crc32` in a section row
is the CRC-32 of its loaded bytes before encoding, available after layout.
`contents(zlib_store);` writes those bytes in a zlib stream with stored
DEFLATE blocks of up to 65535 bytes and an Adler-32 trailer. As with
`contents();`, a `noload` section writes nothing.

`fixups NAME;` lists absolute address fields in increasing run-address
order. A relocation contributes a row when it writes a 32- or 64-bit
address that moves with its section. Absolute constants, unresolved weak
symbols and PC-relative references contribute no rows. `address` is the
run address of the field, `width` is its size in bytes, and `kind` is
`abs32` or `abs64`. `target` is the unsigned value stored in the field.
It becomes available when the target is placed.

`relocations NAME;` lists fields retained for a loader, in address order.
This table is available in file output after relocation. PowerPC reports
absolute word and split-address fields and PC-relative word and halfword
fields, including the address parts of generated long branches. `address`
and `width` describe the field, `relocation` is its ELF type number,
`destination` is the address of the referenced output section and `target`
is the full address including the addend. References resolved relative
to a small-data register need no loader fixup.

`locate(TABLE, ADDRESS)` gives the first zero-based row index with that
address or, for a section table, containing it. A missing address is an
error. `text(substr(name, N));` omits the first N bytes of a row name.
`when(EXPR) { ... }` emits the enclosed statements only for a nonzero
expression. Like a fill count, the expression must be known at that point.

All tables support `records(TABLE)`, zero-based `index`, `.count`,
`.first`, `.last` and `sum(TABLE, EXPR)`. The sum evaluates EXPR in each
row and adds the results modulo 2^64. Empty tables have sum zero. For
example, `sum(parts, align(size, 512))` measures individually padded parts.

### Generated sections and groups

A loadable section can mix output
statements with input descriptions. Here `.` and marks are run addresses,
`.p` is the load address and `pad(ADDRESS)` fills to a run address.
Checksum ranges also use run addresses. Integer fields may refer forward
to marks in the same section. The target-order `u8`, `u16`, `u32` and
`u64` statements keep their low-bit behavior. Fields with an explicit byte
order check that the value fits.

A section in a format body is appended to the applied image after its
layout body. Appended sections use the same counters, input selection and
attributes as ordinary sections. The file statements see the finished
image, including the appended sections. A table read in a section sees
only earlier sections. It excludes the section being built. If another
section placed later would contribute a row, the linker diagnoses it.
Narrow the table's filters or move the consuming section after its inputs.

This example appends a table of 64-bit address fields, grouped by 4 KiB
page. Each block starts with the page address and block length. It ends
with enough zero bytes to reach a multiple of four bytes.

```text
format paged() {
    fixups fields [[from(image), where(kind == abs64)]];
    [[align(4)]] pages {
        records(fields, group(address >> 12)) {
            mark(begin);
            u64le(address & ~0xfff);
            u32le(end[index] - begin[index]);
            records(group) { u16le(address & 0xfff); }
            pad(align(., 4));
            mark(end);
        }
    };
    u64le(image.pages.v); u32le(image.pages.size);
    sections(image);
}
```

`records(TABLE, group(KEY))` runs once per consecutive run of rows with
equal keys. It preserves table order. The body sees the first row's fields,
`group.count` for the run length and `index` for the zero-based group
number. Marks in this body are indexed by group. Inside it,
`records(group)` visits the members with their original table indices.

### Sorted entries

Use `[[sort_entries(SIZE, KEY)]]` on a loadable output
section to sort its relocated bytes as fixed-size entries. For example,
`[[sort_entries(12, read32(0))]] ranges { *(.ranges) };` sorts 12-byte
records by their first 32-bit field. SIZE must be positive and divide the
section size. Keys compare as unsigned integers. Equal keys keep their
original order. In KEY, `.` is the entry's original run address and
`read16(OFFSET)`, `read32(OFFSET)` and `read64(OFFSET)` read a field at
a byte offset within the entry, in target byte order. A read or fixup
cannot cross an entry boundary. A PC-relative relocation in a sorted
section is an error. Fixup addresses follow their entries.

### Link scopes

`link NAME ("layout.ld");` links the `NAME=FILE` inputs
using that GNU or image layout in a separate symbol namespace. A script
can contain both images and scopes. The top-level images place inputs
whose command-line groups do not name a scope. Use `-L` for the linker
`INCLUDE` search path.

`[[imports(OTHER, ...)]]` takes addresses from earlier scopes or
images as `-R` would. Top-level images share their own link and symbol
namespace. `gc_sections` enables collection in the scope and
`roots(TABLE, ...)` uses the selected records as `EXTERN` roots.
`define(NAME, EXPR)` evaluates EXPR in the enclosing script and defines
NAME in this scope. An image layout starts with these definitions in
attribute order, after any command-line definitions preceding `-T`.
Its first statement can use the name, including in `DEFINED(NAME)` or
an image header. A later assignment follows the usual source order.
A GNU scope applies its definitions after the layout, like `--defsym`
following `-T`.
`entry(SYMBOL)` gives a scope its own entry and GC root, overriding `-e`
and the layout's `ENTRY` for that scope. Quote the name when necessary.
Without the attribute, the scope uses the normal `-e` and `ENTRY` rules.

Scopes are linked in declaration order in the same invocation, exposing
their sections, fixups and symbols to subsequent tables and output
blocks. `-o NAME=FILE` writes a scope's ELF and `-Map NAME=FILE`
writes its map from the same link. Scope, image, and output names share a
namespace. Plain `-o FILE` and `-Map FILE` select the top-level image link
when the script has one.

### GNU linker scripts

The accepted commands are `SECTIONS`, `MEMORY` (with
region attributes `R`, `W`, `X`, `A`, `I`, `L`, and `!`), `PHDRS`, `ENTRY`,
`INCLUDE` (searched in the current directory, the `-L` and `SEARCH_DIR`
directories, and the including script's directory; also inside output
section descriptions), `INPUT` and `GROUP` (files, `-lNAME` libraries, and
`AS_NEEDED` lists, searched in the current directory and the library
directories). `AS_NEEDED` applies to the shared inputs in its list. The
script also accepts `SEARCH_DIR`, `EXTERN`, `INSERT AFTER` and `INSERT BEFORE`,
`REGION_ALIAS`, `NOCROSSREFS`, `NOCROSSREFS_TO`, `ASSERT`, `OUTPUT_ARCH`,
`OUTPUT_FORMAT` (selects the ELF output format with `TARGET`), and assignments, also inside `PROVIDE`,
`HIDDEN`, and `PROVIDE_HIDDEN`. `PROVIDE` and `PROVIDE_HIDDEN` supply a
symbol only when it is referenced and defined nowhere else. In a conditional
expression, evaluation requests symbols from the condition and the selected
arm. An object or
`--defsym` definition takes precedence regardless of which side of `-T` the
option appears on. `PROVIDE_HIDDEN` also gives the symbol hidden visibility.
An unresolved name requested by `EXTERN` or `-u` stays undefined in the
executable symbol table.

The GNU front end also accepts Cross's `source("PATTERN")` and
`optional(...)` in input section descriptions. An unquoted section
pattern can contain `::`, for example `*(.text.io::read)`. Quote that
spelling in an `EXTERN` link-name entry, as GNU ld requires.

`EXTERN(source("PATTERN"))` keeps definitions by source name, including
local definitions in linked inputs. For archive members it requests a
matching global definition through the archive's link-name index.
Plain `EXTERN("LINK-NAME")` retains the GNU link-name lookup.
An exact request for an absent definition warns at its script position.
Wrap an intentional optional request in `optional(...)` to omit the warning.
Ordinary assignments and `--defsym` expressions are evaluated in command-line
and script order: an assignment after `-T` replaces the final symbol value,
while earlier script expressions use the value at their position.
An unrecognized binary file containing a null byte is rejected unless
read as raw data with `-b binary`. A text file that is neither an object nor
an archive is an implicit linker script, which adds to the main one; files
its `INPUT` names are searched in its own directory first. A script with
`INSERT` adds to the default layout instead of replacing it: the statements
before each `INSERT` move after (or before) the named output section.

An output section description may give an address, a type (`NOLOAD`;
`DSECT`, `COPY`, `INFO`, or `OVERLAY` for a section without memory;
`READONLY`; `TYPE = SHT_PROGBITS` and the other GNU ld type names or a
number), `AT(...)`, `ALIGN(...)`, `ALIGN_WITH_INPUT`, `SUBALIGN(...)`,
`ONLY_IF_RO` or `ONLY_IF_RW`, `>REGION`, `AT>REGION`, `:PHDR`, and `=FILL`;
its contents are input section descriptions, `BYTE`, `SHORT`, `LONG`, `QUAD`,
`SQUAD`, `FILL(...)`, `CONSTRUCTORS` and `LINKER_VERSION` (which place
nothing), assignments to
symbols and to `.`, and `ASSERT`. A data command's operand uses the
expression rules for outside an output section, with `.` set to the
address of the field. For an explicit section address, the ELF
header alignment is the largest power of two that divides the address,
capped at the section's required alignment. Input placement and `ALIGNOF` use the
required alignment. `OVERLAY` gives its sections one address
and consecutive load addresses, defines `__load_start_NAME` and
`__load_stop_NAME` for each (NAME being the section name without characters
other than letters, digits, and `_`), and moves `.` past the largest. An input
section description is `FILE(SECTION ...)` with the wildcards `*`, `?`, and
`[...]`, optionally in `KEEP(...)`, with `EXCLUDE_FILE(...)`, `SORT`,
`SORT_BY_NAME`, `SORT_BY_ALIGNMENT`, `SORT_BY_INIT_PRIORITY`, `SORT_NONE`, and
`ARCHIVE:MEMBER` file patterns; a file pattern matches the path as written,
and an archive member matches its archive's path.
`INPUT_SECTION_FLAGS (SHF_ALLOC & !SHF_WRITE)` before a description restricts
it to inputs with every required flag bit and none of the negated bits.
Operands are ELF `SHF_*` names or numeric masks (decimal, octal, or hexadecimal),
joined with `&`; this also works inside `KEEP` with sorted descriptions, for
example `KEEP(INPUT_SECTION_FLAGS (!SHF_STRINGS) *(SORT_BY_NAME(.rodata.*)))`.
`COMMON` names the common
symbols and `/DISCARD/` drops what it matches. Expressions have C's operators
and the functions `ABSOLUTE`, `ADDR`, `ALIGN`, `ALIGNOF`, `BLOCK`, `CONSTANT`,
`DATA_SEGMENT_ALIGN`, `DATA_SEGMENT_END`, `DATA_SEGMENT_RELRO_END`, `DEFINED`,
`LENGTH`, `LOADADDR`, `LOG2CEIL`, `MAX`, `MIN`, `NEXT`, `ORIGIN`,
`SEGMENT_START`, `SIZEOF`, and `SIZEOF_HEADERS`; `NEXT_SECTION` names the next
output section. `STARTUP(file)` places one input first. The first `OUTPUT(file)`
sets the output path unless the command specifies `-o`. `TARGET(format)`
selects the input format for subsequent files, including files on the command
line after the script. It accepts `binary`, `default`, and the supported ELF
format names. When reading binary input, select an ELF output with
`--oformat` or `OUTPUT_FORMAT`. `CREATE_OBJECT_SYMBOLS` adds no symbols on
ELF. `SPECIAL` requires no input filter on MIPS or AArch64.

### Layout

Addresses, load addresses, empty sections, and the location
counter follow GNU ld. An omitted section still has an address for `ADDR`
and `LOADADDR`, and its `SIZEOF` is zero. An output section that is empty before `.eh_frame`
and `.pdr` editing is left out unless a `KEEP` input section or an
assignment to `.` keeps it (`. = 0`, `. = . + 0`, and
`. = ALIGN(. != 0 ? EXPRESSION : 1)` do not); a left-out section's address
still counts when it defines symbols, which move to a nearby section. A
section of assignments alone becomes zero-filled space once `.` advances in
it and is otherwise not allocated. An address given to a section sets `.`
even when the section is left out; a section without an address follows the
location counter, or its region with `>REGION`, at its alignment. When
`MEMORY` defines regions, an allocated section without `>REGION` goes to the
first region whose attributes match its contents (read-only data counts as
both `R` and `W`, as in GNU ld), and one that no region takes is an error;
an `AT>REGION` without `>REGION` or an address also gives the run-time
region; a section that names an undeclared region gets a warning and a
region at address 0. A section without `AT` or `AT>` keeps the difference
between load and virtual address of the last section of its region that had
one, a later section of an `OVERLAY` loads after the previous one, and a
section without them that follows a section with `AT>` in the same region
also loads in that region.

Expression values are plain numbers, absolute addresses, or addresses
relative to an output section, as in GNU ld. Inside an output section, a
plain number assigned to a symbol or to `.` is an offset from the section's
start, and an absolute symbol counts as a plain number. An operator on a
relative value and a plain number works on the offset in the section and
keeps the section, so inside a section `. != 0` tells whether it has
contents so far and `. = MAX(., 16)` makes it at least 16 bytes long; values
of two different sections are made absolute first; arithmetic on two values
of one section, or on two absolute values, gives a plain number inside
output sections and an absolute value outside them; comparisons give plain
numbers. `ALIGN(EXPRESSION, ALIGNMENT)`, `MAX`, and `MIN` keep the section
of a relative result. A symbol assigned from `.` outside output sections
belongs to the previous allocated section, or after an assignment to `.` to
the next one (but past `_end` to the previous). A non-allocated script
section without an address gets the location counter as its address and
moves `.` past its end, as in GNU ld, so debugging sections need the
address 0. `ONLY_IF_RO` and `ONLY_IF_RW`
sections whose input sections are not all read-only (or all writable) are
dropped, leaving their input sections to later statements. `SUBALIGN`
replaces the alignment of the section and of its input sections. A fill
pattern fills each gap from its start: a hexadecimal literal gives all its
digits as the pattern, any other value its low four bytes, big-endian.
`DATA_SEGMENT_ALIGN(MAXPAGESIZE, COMMONPAGESIZE)` gives the next page at the
same offset, or the form that saves a common page when the data's partial
first and last pages fit in one. With `-z relro`, input sections between
that assignment and `DATA_SEGMENT_RELRO_END(OFFSET, END)` form a protected
range ending at a page boundary. OFFSET includes a prefix of the following
section. Without a protected range the expression gives END. An input section that no rule matches keeps its name and follows the
last output section of its kind (code, read-only data, data, or zero-filled
data), or of an earlier kind, in that section's regions; non-allocated ones
follow `.comment` (or come last) at address 0, and `COMMON` goes to `.bss`.
Without `-T` the layout is a subset of GNU ld's default for MIPS: the ABI
sections and code at 0x400000 (0x120000000 for ELF64), `.eh_frame_hdr`,
`.eh_frame`, and `.gcc_except_table` after the read-only data (or, when
writable, before the data), the data placed by `DATA_SEGMENT_ALIGN`, `_gp`
32 KiB past the start of the small data, `_etext`, `_edata`, `__bss_start`,
and `_end`, then `.comment`, the debugging sections, and `.gnu.attributes`
at address 0. For AArch64 it is GNU ld's `aarch64linux` default (with RELRO selected by `-z relro`): the file and program headers
at 0x400000 (at 0 with `-pie`), then the dynamic symbol, string, and
relocation tables, `.init`, `.text`, `.fini`, `.rodata`, `.eh_frame_hdr`,
`.eh_frame`, and `.gcc_except_table`, then from `DATA_SEGMENT_ALIGN` the TLS
sections, the initializer tables, `.data.rel.ro`, `.dynamic`, `.got`,
`.data`, and `.bss`, with `__executable_start`, `_etext`, `__tdata_start`,
`_edata`, `__bss_start`, `__end__`, and `_end`, and the debugging sections at
address 0. For PowerPC it follows GNU ld's `elf32ppclinux`: the headers at
0x10000000 (0 for `-pie`), code, read-only data with `.sdata2` and `.sbss2`, then the
initializer tables, `.data`, `.sdata`, `.sbss`, and `.bss`. On x86-64 the
`elf_x86_64` layout starts at 0x400000 (0 for
`-pie`). The headers, executable code, and read-only data start on separate
pages. Writable sections include the TLS template, priority-sorted
initializer and finalizer arrays, the GOT, data, and zero-filled storage.
A `-r` link preserves RELA records and individual function sections for
the final link.

### Segments

Without `PHDRS`, allocated sections share a loadable segment
unless a section's load and virtual addresses differ by another amount, it
overlaps the previous section or starts more than a page after its end, it
holds data after a zero-filled section, or it is writable after read-only
sections and on another page. With `PHDRS`, a section without `:PHDR` takes
the program headers of the previous section unless it is `NOLOAD`. The file
and program headers join the first loadable segment when there is room for
them below its first section in that page, without `PHDRS` or when the
segment's entry has `FILEHDR` or `PHDRS`. A loadable segment is aligned to
the page size or to its most aligned section; one without file contents gets
an offset within the first page. A `.MIPS.abiflags` or `.reginfo` output
section also gets a `PT_MIPS_ABIFLAGS` or `PT_MIPS_REGINFO` header, and the
output section holding `.eh_frame_hdr` a `PT_GNU_EH_FRAME` header, and the
one holding `.dynamic` a `PT_DYNAMIC` header. Once an input has a
`.note.GNU-stack` section, a `PT_GNU_STACK` header tells whether the stack
is executable: it is when an input's note asks for it or, for MIPS (as in
GNU ld), an input has no note.

AArch64 and x86-64 links merge GNU property notes across the input objects.
Feature bits such as BTI, PAC, IBT and SHSTK require every input to declare
them. Needed bits accumulate across inputs. The default segment layout
exposes the merged note through `PT_GNU_PROPERTY`. In a BTI image, a
range-extension veneer that would jump indirectly to an unmarked target
jumps to a nearby `bti c` landing pad that branches directly to the target.

### Static position-independent executables

With `-pie` and static
inputs, the output is a position-independent executable (ELF type `ET_DYN`) that names no dynamic
linker: the program or its loader adds the load address to the addresses
the image holds, as static-pie startup code and Nintendo Switch homebrew
loaders do. `ld` adds `.dynsym` (with only the null symbol), `.dynstr`,
`.rela.dyn`, and `.dynamic` input sections to the first object, and a hidden
`_DYNAMIC` symbol at the start of `.dynamic`, which holds `DT_FLAGS_1`
(`DF_1_PIE`), `DT_DEBUG`, `DT_RELA`, `DT_RELASZ`, `DT_RELAENT`,
`DT_RELACOUNT`, `DT_SYMTAB`, `DT_SYMENT`, `DT_STRTAB`, and `DT_STRSZ`, also
when there are no relocations. `.rela.dyn` holds a relative relocation for
each address-sized absolute address of a symbol that moves with the image,
in a GOT entry or in an allocated section, in address order; each field also
holds its value at the link addresses. Absolute and undefined weak symbols
take none. Such an address in a read-only section, other absolute
relocations of what moves, and PC-relative relocations of absolute symbols
are errors in allocated sections. With `-z notext`, address-sized
relative relocations may also target read-only sections and the dynamic
table advertises text relocations. `-z text` restores the default. The
linker writes System V and GNU hash tables linked to `.dynsym` and tags
them with `DT_HASH` and `DT_GNU_HASH`. Its default program headers include
`PT_PHDR` when a load segment maps the header table. AArch64, PowerPC and x86-64 objects link this way.

### Dynamic linking on x86-64 and AArch64

In a version script, `global:` and `local:` match link names by wildcard
or quoted literal. Use named version nodes with optional inheritance
or one anonymous node. `extern "C++"` blocks require demangling and
are unsupported.

Supply shared libraries by path, by `-l`, or
through a GNU `INPUT` or `GROUP` script. A retained library's SONAME becomes
its `DT_NEEDED` name when present. The linker uses the shared object's dynamic
symbol table and records the required symbol versions. `-pie` selects a
position-independent dynamic executable when a shared input is retained.
Cross adds no startup objects, runtime or libraries. Supply these inputs
explicitly, and use the platform ABI on any Cross declaration that calls
a system library.

When checking input shared libraries, the linker follows their
`DT_NEEDED` entries recursively. It checks already named inputs first,
then `-rpath-link`, `-rpath`, and the requesting library's `DT_RUNPATH`
or `DT_RPATH`. Native Linux links search `LD_RUN_PATH` when there are
no command-line path options, then `LD_LIBRARY_PATH`, before the
requesting library's paths. The native fallback uses `/etc/ld.so.conf`,
linker-script `SEARCH_DIR` entries, and the standard system directories.
`-nostdlib` omits the native configuration and system directories.
`-L` supplies the `-l` search. In link-time dependency paths,
`$ORIGIN` expands to the requesting library's directory and `$LIB`
expands to `lib64`. The brace forms also work. Cross-target links use
explicit and library-supplied paths and linker-script `SEARCH_DIR`.

With `--sysroot=DIR`, both native and cross links ignore the host's
`LD_RUN_PATH` and `LD_LIBRARY_PATH`. They look up absolute dependency
names, absolute runtime search directories, loader configuration and
standard library directories under DIR. `-nostdlib` still omits the
configuration and standard directories. `$ORIGIN` uses the actual
location of the requesting file. The linker leaves the runtime paths
in the output unchanged. For example, `--sysroot=sdk -L=/usr/lib -la`
searches `sdk/usr/lib` for the library.

A shared library exports definitions of default and protected visibility.
Version scripts match raw ELF symbol names with `*`, `?`, and bracket
classes. Double quotes make a pattern literal. `local: *;` hides symbols
without an applicable export rule. A named node can list previously
declared nodes as parents after its closing brace. An anonymous node
controls visibility without assigning versions. A versioned import
can request a specific version. The loader
resolves callable imports through the PLT and resolves imported addresses
through the GOT or a dynamic relocation. In a non-PIE executable, a direct
reference to a weak symbol that no object or retained library defines uses
zero for its address. An absolute relocation keeps its addend and needs
no dynamic relocation. GOT and PLT slots still allow runtime lookup.
Dynamic PIEs and shared libraries leave default-visible weak imports for
the loader to resolve. Direct references to shared data
in an executable can allocate a copy initialized by the loader. The
linker passes initializer and finalizer arrays to the loader. For PIC
objects it supports initial-exec, global-dynamic, local-dynamic,
and descriptor TLS relocations. AArch64 uses the AAPCS64 PLT and supports
BTI landing pads when the input code advertises BTI. The default layout
protects the GOT with
`PT_GNU_RELRO` and leaves lazy PLT slots writable. With `-z now` it
protects the PLT slots too. A stack note can request an executable stack.

### x86-64 indirect functions

A call or function pointer to a defined
`STT_GNU_IFUNC` uses a callable PLT entry backed by a writable GOT slot.
Each `R_X86_64_IRELATIVE` record names the slot and gives the resolver
address as its addend. Startup calls the resolver and stores its return
value in the slot before the program calls the function. The default
static executable script supplies `__rela_iplt_start` and `__rela_iplt_end`
when referenced. Static PIE exposes the records through `DT_JMPREL`.

### Compressed debug sections

For `SHF_COMPRESSED` input, `ld` expands
`ELFCOMPRESS_ZLIB` and `ELFCOMPRESS_ZSTD` sections to their original size
and alignment before applying relocations. Both final and partial links
write them uncompressed. Zstandard frames use dictionary-free compression.

### Debugging data of removed code

In a final ELF link, an absolute or
DTP-relative field of a nonallocated `.debug*` input section whose symbol is
in a removed section (a duplicate COMDAT copy, a `/DISCARD/` match, or a
section `--gc-sections` collects) holds a tombstone instead of an address,
whatever its addend: 1 in `.debug_loc` and `.debug_ranges`, where 0 would end
a DWARF 4 list and all ones would select a base address, and all ones in the
other sections. LLVM's DWARF tools treat an all-ones address as no address,
and GDB skips line-table sequences and functions that start there; GDB
reports a range-list entry that starts there as an inverted range and
ignores the rest of that list, while the functions' own ranges stay usable.
In other nonallocated sections an absolute field keeps its addend alone.
`-z dead-reloc-in-nonalloc` sets the value for the sections it matches, so
`-z 'dead-reloc-in-nonalloc=.debug_*=0'` stores 0 for consumers that expect
it. Sections from COFF objects take no tombstones.

### Unwind tables

The input sections of the `.eh_frame` output section are
edited as GNU ld edits them: an FDE whose function is in a removed section
(a duplicate COMDAT copy, a `/DISCARD/` match, or a section `--gc-sections`
collects) or whose address range is empty is dropped, CIEs that no remaining
FDE uses go, identical CIEs (equal but for their personality pointer's bytes,
with the same personality symbol) share the first copy, trailing
`DW_CFA_nop` padding is trimmed, entries realign (FDEs to their address
size), and only the last input section keeps a zero terminator. Live code
keeps the LSDAs its FDEs refer to and the personality routines of their
CIEs. With `--eh-frame-hdr`, `.eh_frame_hdr` is an input section of the first
input with unwind entries, placed by `*(.eh_frame_hdr)` or as an orphan, with
a hidden local symbol `__GNU_EH_FRAME_HDR`; its table lists every FDE's
initial location and address relative to the header, sorted, and FDEs that
overlap are an error. An `.eh_frame` section the linker cannot read stays
whole, with a warning, and the header then omits its table. `-r` edits
unwind tables the same way, without sharing CIEs.

### MIPS

`ld` applies `R_MIPS_16`, `_32`, `_64`, `_26`, `_HI16`, `_LO16`,
`_GPREL16`, `_GPREL32`, `_LITERAL`, `_PC16`, `_PC32`, the Release 6
`_PC21_S2`, `_PC26_S2`, `_PC18_S3`, `_PC19_S2`, `_PCHI16`, `_PCLO16`, `_HIGHER`, and
`_HIGHEST`, the n64 combinations with `R_MIPS_64` and with `R_MIPS_SUB` and
`_HI16` or `_LO16`, the GOT relocations `R_MIPS_GOT16`, `_CALL16`,
`_GOT_DISP`, `_GOT_PAGE`, `_GOT_OFST`, `_GOT_HI16`, `_GOT_LO16`,
`_CALL_HI16`, and `_CALL_LO16`, and the TLS relocations `R_MIPS_TLS_GD`,
`_TLS_LDM`, `_TLS_GOTTPREL`, `_TLS_TPREL_HI16`, `_TLS_TPREL_LO16`,
`_TLS_DTPREL_HI16`, `_TLS_DTPREL_LO16`, `_TLS_TPREL32`, `_TLS_TPREL64`,
`_TLS_DTPREL32`, and `_TLS_DTPREL64`. Static MIPS links also resolve the
MIPS16 and microMIPS jump, branch, and immediate relocations emitted by
`as`. These include microMIPS scaled PC-relative and short GP-relative fields
and n64 microMIPS `GPREL16/SUB/HI16` and `GPREL16/SUB/LO16` records.
Addresses of compressed functions carry the ISA bit in bit zero.
In pre-Release 6 code, direct calls that can change encoding are rewritten
to `jalx`. Cross-mode transfers that cannot use `jalx` are diagnosed.
MIPS16 and microMIPS objects require separate links. As in GNU ld,
a `jalr $t9` with an `R_MIPS_JALR`
hint becomes a `bal` when the hint names a function that the link defines
within the branch's reach. A REL `R_MIPS_HI16` takes the low half
of its addend from the next `R_MIPS_LO16` of the same symbol, so several may
share one; one without such a `R_MIPS_LO16` gets a warning. `R_MIPS_26`
requires the target in the 256 MiB region of the delay slot. In ELF32 output
every address is a 32-bit value, so symbol addresses read with
`--just-symbols` and script addresses compare as such. gp-relative
relocations need a definition of `_gp`, and those against local symbols add
the gp value an object's `.reginfo` or `.MIPS.options` records.
`_gp_disp`, which needs no definition, is `_gp` less the address of the
field of its `R_MIPS_HI16`, which an `R_MIPS_LO16` four bytes later
completes, and `__gnu_local_gp` is `_gp`. GOT
relocations add a `.got` input section to the first object that has one,
which `_GLOBAL_OFFSET_TABLE_`, a hidden symbol, starts. As in GNU ld's static
executables, the GOT has two reserved entries, the second with only its top
bit set, then the page and address entries of symbols of local binding, the
entries of other symbols, and the TLS entries: initial-exec entries hold
offsets from the thread pointer, global-dynamic pairs module 1 and the
offset from the DTP, and the local-dynamic pair module 1. TLS entries follow
GNU ld's GOT symbol hash-table order. The TLS sections form a `PT_TLS`
segment and must be adjacent; the first takes the largest alignment among
them, `.tbss` takes no address space, TLS symbols hold offsets in the
segment, and the thread pointer and the DTP lie 0x7000 and 0x8000 past its
start. `R_MIPS_16`
fills the 16-bit field at its offset, where GNU ld fills the low half of the
32-bit word there. The header flags of the objects must agree on the ABI, the
NaN encoding, and FP64, and their ISAs must extend one another; the output
takes the newest ISA. The output's `.reginfo` is the first object's, as in
GNU ld, with the final `_gp`; `.MIPS.options` merge into one register-usage
option with the union of the masks and the final `_gp`; `.gnu.attributes`
merge as in GNU ld: the first
object's attributes, with the floating-point and MSA ABIs of all objects
merged (an object without a floating-point attribute contributes the one in
its `.MIPS.abiflags`; incompatible ones get a warning) and
`Tag_compatibility` agreeing; and `.MIPS.abiflags` into the largest ISA and
register sizes with the merged floating-point ABI. A `.pdr` record whose
function a file does not contribute, such as a duplicate COMDAT copy, is
dropped. Output sections take GNU ld's MIPS types and flags by name:
`.reginfo`, `.MIPS.options`, `.MIPS.abiflags`, `.mdebug`, and the debugging
sections their MIPS section types; `.sdata`, `.sbss`, `.srdata`, `.lit4`,
`.lit8`, and `.got` the gp-relative flag; and `.MIPS.options`, and in the
IRIX-compatible formats (all but the `ts` emulations and `trad` formats)
`.debug_frame`, the no-strip flag. In the IRIX-compatible formats
`.reginfo` has an entry size of 1, and in their ELF32 forms the symbol
table's `sh_info` counts only the section symbols.

### PowerPC

`ld` applies `R_PPC_ADDR32`, `ADDR16` with its `_LO`, `_HI`, and
`_HA` forms, `ADDR24`, `ADDR14`, `REL24`, `REL14`, `REL32`, `LOCAL24PC` and
`PLTREL24`, which calls the function itself, the unaligned `UADDR32` and
`UADDR16`, the hinted `_BRTAKEN` and `_BRNTAKEN` branches, and
the small data relocations `SDAREL16`, `EMB_SDA2REL`, and `EMB_SDA21`. The last
one chooses the base register by the section of its symbol: `r13` for `.sdata`
and `.sbss`, `r2` for `.sdata2` and `.sbss2`. `_SDA_BASE_` and `_SDA2_BASE_`
lie 32 KiB past the start of `.sdata` and `.sdata2`; `ld` defines each when an
object uses its area, unless an input or the script does. `ld` inserts
range-extension thunks for `REL24`, `PLTREL24` and `LOCAL24PC`. A conditional
branch that does not reach its target is an error. In a static PIE all
branches must be in range. `REL16` and `GOT16` with their `_LO`, `_HI` and
`_HA` forms reach PC-relative addresses and GOT slots. Static PIE uses
`R_PPC_RELATIVE` for pointers in the GOT and data. For dynamic linking,
pass the objects to GNU ld with `--secure-plt`.

`PT_TLS` describes the initialized bytes in `.tdata` followed by zeroed
storage in `.tbss`. TLS symbols hold offsets from the block start.
`TPREL32`, `TPREL16` and its `_LO`, `_HI` and `_HA` forms subtract the
thread pointer bias of 0x7000. For an adjacent `lwz` and `add` through
the same nonzero register with `GOT_TPREL16` and `TLS` on the same symbol,
`ld` substitutes `addis` and `addi` relative to `r2`. Other initial-exec
loads read a thread pointer offset from the GOT. For debugger locations,
`DTPREL32` (`symbol@dtprel`) uses the module bias of 0x8000.

### AArch64

`ld` applies `R_AARCH64_ABS64`, `ABS32`, `ABS16`, `PREL64`,
`PREL32`, `PREL16`, `ADR_PREL_LO21`, `ADR_PREL_PG_HI21` and its `_NC` form,
`ADD_ABS_LO12_NC`, `LDST8_ABS_LO12_NC` to `LDST128_ABS_LO12_NC`, `CALL26`,
`JUMP26`, `CONDBR19`, `TSTBR14`, `LD_PREL_LO19`, `MOVW_UABS_G0` to `G3` with
their `_NC` forms, `MOVW_SABS_G0` to `G2` (which make the instruction `movz`
or `movn` for the value's sign, as do the signed TLS moves), `ADR_GOT_PAGE`,
`LD64_GOT_LO12_NC`, the local-exec relocations `R_AARCH64_TLSLE_*`, and the
initial-exec relocations `TLSIE_ADR_GOTTPREL_PAGE21` and
`TLSIE_LD64_GOTTPREL_LO12_NC`. In executables, including static PIE,
the linker relaxes GNU descriptor and general-dynamic sequences and the
tiny and small local-dynamic sequences to local exec. General-dynamic
resolver calls require their trailing `nop`. Module-relative moves, adds,
loads and stores use the offset from the TLS block start. Initial-exec
GOT-offset moves and literal loads address a GOT slot holding the TLS offset.
Local-dynamic module-index moves and literal loads address the static module's
index/offset pair. The large local-dynamic resolver sequence relaxes to a
thread-pointer read and an add. `MOVW_PREL_*` builds a signed PC-relative
displacement. `GOT_LD_PREL19`, `LD64_GOTPAGE_LO15` and `GOTPCREL32` address
GOT entries, and `PLT32` encodes a signed displacement to the function. Each relocation checks the range AAELF64
gives it (`ABS16` and `ABS32` take signed and unsigned values, where GNU ld
takes unsigned ones) and the alignment of a scaled load or store and of a
branch or literal target; an error names the file, section, and offset, the
relocation, and its symbol. A branch to an undefined weak symbol reaches the
next instruction, as in ld.lld (GNU ld: address 0), and other PC-relative
relocations of one resolve to their place. GOT relocations add a `.got`
input section to the first object that has one, which
`_GLOBAL_OFFSET_TABLE_`, a hidden symbol, starts: an entry holding the
address for each symbol and addend, ordered as in ld.lld (global symbols in
the order the inputs first name them, then each object's local symbols),
without GNU ld's reserved entry and `.got.plt`. The thread pointer points at
a 16-byte control block before the TLS block, which starts at the TLS
segment's alignment (variant 1). Initial exec relaxes to local exec, as in
GNU ld and ld.lld: the `adrp` becomes a `movz` of bits 16 to 31 of the
offset and the load a `movk` of bits 0 to 15, each into its own destination
register. A `B` or `BL` whose target is out
of reach goes through a veneer, as in GNU ld: the code sections of an output
section that lie within 127 MiB of a group's first one, and those that end
within 127 MiB after the group, share a stub section that follows the
group's last section, takes its name with `.stub` appended, and starts with
a branch over its veneers and a `nop`. A veneer is eight-byte aligned, named
`__SYMBOL_veneer` (`SYMBOL` being the section's name for a section
symbol), and is `adrp x16, TARGET`, `add x16, x16, :lo12:TARGET`, `br x16`
when the target lies within 4 GiB of pages, else a load of the target's
offset into `x16`, `adr x17, .`, their sum, and `br x16`; neither needs a
dynamic relocation. Veneers stay once added and follow the order of first
use in their stub section, which has their size (GNU ld orders them by its
hash table and sizes each one for the longer form). A branch within its
input section to a symbol other than a function, a branch to an undefined
weak symbol, `CONDBR19`, and `TSTBR14` take no veneer. Output header flags
are 0, the page size is 64 KiB, and objects must be little-endian ELF64.

### Other rules

Relocation-free `SHF_MERGE` sections of one output section
are merged as GNU ld merges them: one copy of each string or constant, and
strings that end other strings share their tails. `--gc-sections` keeps the
entry, `-u`, and `EXTERN` roots, `KEEP` sections, sections whose
symbols those reach through relocations, COMDAT groups as wholes, note, init
and fini array sections, `.ctors`, `.dtors`, OS- and processor-specific
sections, and `.eh_frame`; of a file with a live allocated section, it keeps
the debugging sections and the non-allocated sections without relocations
(so MIPS `.pdr` goes), and of other files none. In both script languages,
assignments evaluate after collection without keeping their input
dependencies. An expression that reads a collected symbol reports an
error at its assignment and suggests keeping the input explicitly.
Section GC drops an undefined symbol with no remaining relocation unless
`-u` or `EXTERN` requests it. The symbol table
starts with a symbol for each output section, then each file's local
symbols (of the files that place a section in an output section with
contents, including those of an `.eh_frame` input section that editing
emptied) after a FILE symbol, named after the file when it has none, then
the symbols a script defines with `HIDDEN` or `PROVIDE_HIDDEN`, made local
after an unnamed FILE symbol, then the global symbols, with the binding and
visibility objects give them; assembler-local labels in mergeable sections
and undefined weak symbols are left out. The map lists discarded input
sections, then each output section (also those left out of the output) with
its input sections, the files they come from, their symbols, and the
script's assignments, in a format like GNU ld's, with addresses of the
output's width. Initializer tables (`SHT_INIT_ARRAY`, `SHT_FINI_ARRAY`,
`SHT_PREINIT_ARRAY`) have the address size as their entry size, as in GNU
ld. With `-r`, output sections follow
GNU ld's relocatable layout for the target (`.text`, `.rodata`, `.data`,
`.sdata`, `.sbss`, `.bss`, and the like collect input sections of exactly
that name, in that order), then other input sections of one name share an
output section in the order they first appear, except that the members of a
section group keep their own and the group stays; relocations remain,
against output section symbols with their addends adjusted, and common
symbols stay common unless `-d` makes them `.bss` (MIPS small commons
`.scommon`) space; an empty `.note.GNU-stack` stays when an input has one,
executable when an input's is. A GNU section script supplied with `-r -T`
controls placement, data and symbols in the relocatable object. Its section
addresses are VMAs and its section-defined symbol values are offsets.

### RPX output

`ld --oformat=rpx start.o app.o -o app.rpx` selects the Wii U layout
in `model/rpx.ld`. The `rpx` definition in `model/formats.ld` writes a
big-endian ELF32 section directory without program headers. The entry
must be in `.text`. The initial addresses for code, data and loader
tables are `0x02000000`, `0x10000000` and `0xc0000000`. The loader can
move these areas separately. Input sections must fit the layout. Use
`-mprofile=wiiu` to enable the [small-data conventions](targets.md#wii-u).
For a different initial stack or heap, use a copy of the layout with
`[[format(rpx, stack_size = 131072, heap_size = 65536)]]`. The defaults
are 65536 and 32768 bytes respectively.

Define an eight-byte slot for each imported function, with one input
section per library. For example, an assembly file can supply the
following definitions for calls to two functions from `coreinit`.

```text
        .section .fimport_coreinit,"ax"
        .globl OSGetTime,OSGetTick
        .type OSGetTime,@function
        .type OSGetTick,@function
OSGetTime: .space 8
OSGetTick: .space 8
```

The format writes the library header and puts the symbol names in
the string table. Use `.dimport_NAME`, flags `"a"` and `@object` for
imported data. References to imports must name the slot itself.
Direct branches use linker-generated long branches. The loader's
relocation tables cover absolute addresses, their low, high and
high-adjusted halves, and 32-bit relative references. The latter use
a pair of Green Hills halfword relocations. The layout expects static
code without ELF TLS. It does not write RPL libraries or export tables.

Loaded code and data have a big-endian length followed by a zlib stream
of stored DEFLATE blocks. `.rplcrcs` contains one CRC-32 per section
over the uncompressed bytes, with a zero for its own entry.
`.rplfileinfo` describes the three mappings, small-data offsets, stack
and heap. The format has been checked with a reader and a simulated
load. Execution by the Wii U loader remains unverified.

## Inspecting the compiler

These options print what the selected target and models provide. Combine them
with `-target`, `-march`, or `-mprofile` to inspect another configuration.

| Option | Lists |
| --- | --- |
| `--help`, `--version` | Usage or version and default target. Also available in `cpp`. |
| `-v` | Compilation stages on standard error. |
| `--print-targets` | Compiled-in architectures and their triples. |
| `--print-profiles`, `--print-abis`, `--print-manglings`, `--print-optimizations`, `--print-models` | Model entries. `-mabi=help` also lists ABIs. |
| `--print-model-entry=KIND:NAME` | Write the resolved entry as reloadable model source. Select its architecture with `-target`. Repeat to print several entries in order. |
| `--print-cpus` | The target's CPU entries with their parents, features, issue widths, and function alignments where one is set. |
| `--print-costs` | The latency, issue cost, and availability of each of the target's instructions for `-march` and `-mtune`: a `cpu: NAME  tune: NAME  issue_width: N` line, then one `INSTRUCTION  latency: N  issue: N  available: yes` (or `no`) line per instruction. |
| `--print-data-bases` | The `data_base` entries: one `NAME  base: REGISTER  sections: LIST  max_size: N  kinds: LIST  source: FILE:LINE` line each. |
| `--print-init-tables` | The `init_table` entries: one `NAME  section: SECTION  priority_section: PREFIX  abi: ABI  source: FILE:LINE` line each, without the parts an entry does not set and with ` (inverted)` after an inverted prefix. |
| `--print-options[=all\|optimization\|common\|target\|warning]` | Options, values, and origins. |
| `--print-keywords`, `--print-builtins`, `--print-attributes` | The language surface. |
| `--print-features` | Language features and the enabled or disabled state of each target extension and CPU fact. Query a listed name with `$::has_feature($::feature::NAME)`. CPU facts come from the resolved `-march` CPU, including its inherited features. |
| `--print-registers` | Target register names. |
| `--print-instructions` | Built-ins, features, privilege and volatility. Models with instruction tables also list the forms below. |
| `--print-machine-after=NAME[,NAME...]` | [Machine IR](#machine-ir) at the chosen passes. |
| `--print-inlining` | [Inlining decisions and sizes](#inlining-decisions-and-sizes). |
| `--print-call-interfaces` | [Direct call interfaces](#direct-call-interfaces). |

An instruction form gives `MNEMONIC OPERANDS [FEATURES]`, an optional
`alias of NAME` or `macro`, the built-in or `no built-in (REASON)`
and `source: FILE:LINE`. One listed feature suffices. `!NAME` excludes a
feature.

### Machine IR

`--print-machine-after=NAME[,NAME...]` goes with
a compilation (`-S` or `-c`) and writes each function's Machine IR, the target
instructions between instruction selection and assembly output, to standard
error after each named point or pass; the output files do not change. Every
target has three points: `selection` (after instruction selection),
`allocation` (after register allocation), and `final` (as the assembly emitter
receives the function). Targets also name passes between these points,
including `fold-narrow-extensions` and `allocate-registers` on MIPS and
`schedule-values` on AArch64. `all` names every pass and point. The option
may be repeated, and an unknown name is an error. For a `widen.x` that holds
`global u32 widen(in i8 value) { return (u32)(i32)value; }`:

```sh
cc -S -mprofile=vr4300-o32 -O2 widen.x --print-machine-after=selection,allocation
```

```text
# Machine IR after selection
function widen
  abi o32
  entry bb0
  layout bb0
  %0:i8 integer
  %1:i32 integer
  %2:i32 integer
  ...
bb0 "mir.bb.0"
  %0:i8 = mips.parameter 0:u32
  %1:i32 = mips.sext %0:i8
  %2:i32 = mips.reinterpret %1:i32
  return %2:i32

# Machine IR after allocation
function widen
  ...
  %0:i8 integer -> $a0
  ...
bb0 "mir.bb.0"
  %0:i8($a0) = mips.parameter 0:u32 clobbers($t2:i64, $t3:i64, $t0:i64, $t1:i64)
  return %0:i8($a0) clobbers($t2:i64, $t3:i64, $t0:i64, $t1:i64)
```

Each function begins with `# Machine IR after NAME`, followed by
` (unchanged)` when the pass reported no change, and `function SYMBOL`. Lines
for the ABI, the entry block, the block layout, the virtual registers (width,
register class, assigned physical register, and a constant that can be
recomputed instead of saved), the stack slots, the frame and the registers it
saves, and, once the frame is laid out, the prologue and epilogue follow.
Then each block, in layout order, names its predecessors and successors and
lists its instructions as `RESULTS = OPCODE OPERANDS`: the opcode is a target
opcode, such as `mips.sext`, or one of `copy`, `call`, `branch`,
`conditional-branch`, `indirect-branch`, `return`, `unreachable`, `trap`, and
`scratch`. After the operands come the registers read, `uses(...)`, unless
they are exactly the register operands; the registers overwritten,
`clobbers(...)`; and facts such as `load`, `store`, and `side-effects`.
`%N:iBITS` is virtual register N read as BITS bits, `%N:iBITS($REG)` one
assigned to a physical register, and `$REG:iBITS` a physical register,
spelled as the target's assembler spells it. The format is meant for reading
and may change.

### Inlining decisions and sizes

`--print-inlining` with `-S` or `-c` writes tab-separated records to standard
error. Each `inline-call` record lists the caller and callee link names, the
source line of the direct call, its estimated group growth in bytes, its
benefit, and the decision. The remaining columns give the policy
(`ordinary` or `hot`), the estimated callee bytes at this site, the call and
transport bytes, and the out-of-line body credit. Benefit is the estimated
call and transport operations saved times the sample count or loop weight.
A decision is `taken` or the reason the call stayed, such as `limit`, `cold`
or `budget`. A dash marks a quantity the inliner did not compute. When the
separate called-once pass (`-finline-functions-called-once`) then inlines a
call, a further record for it has the decision `called-once` and dashes for
its quantities. Ordinary decisions for calls exposed by that splice use
the new caller's name and the original source line. Required inlining is
outside this report.

Each `inline-function` record lists an emitted definition's link name, its
estimated body bytes before called-once inlining, its assembled code bytes
including any cold part, and its estimated bytes after MIR optimization. A
specialized copy inherits its original estimate.
For a raw body the estimate counts its source instructions at the target's
estimated instruction width. With `-S` the compiler also assembles the
listing in memory to measure function sizes. These sizes exclude alignment
between functions and include padding inside a function.

When the compiler checks a growing group against the native zero-budget size,
`inline-budget` gives the requested budget, the selected allowance used by the
inliner, the zero-budget function bytes and the observed growth in bytes.
The selected allowance can serve as the next `-finline-group-seed` for that
group and build configuration. Changes to inputs or costs can still change
which calls inline.
A compile with `-finline-group-allowance` fits nothing and writes no such record.
Only the selected compilation produces decision and function records.

### Direct call interfaces

`--print-call-interfaces` goes with `-S` or `-c`. It writes one tab-separated
line to standard error for each function body, in emission order. Declarations,
aliases and functions removed by optimization have no entry. A hot/cold split
shares one entry because calls still enter the same function.

| Field | Meaning |
| --- | --- |
| `call-interface` | Record tag. |
| Link name | The emitted function's symbol. |
| `fixed` or `private` | Direct calls use the function's fixed ABI or a private interface chosen for this body. |
| `reason=` | The primary reason for a fixed interface, or `-` for a private one. |
| `dropped=` | Zero-based positions of `in` parameters that callers omit. |
| `constants=` | `position=value` for each parameter read replaced by an integer constant, in decimal with the parameter's signedness. A position also appears in `dropped` if its transport was removed. |
| `returned=` | `position=register` for each `out` or `inout` cell returned in a register. |
| `kept=` | With `-fipa-ra`, additional register views available to direct callers using this callee's summary, compared with its fixed ABI. A suffix such as `/32` means the low 32 bits. |

Lists use commas and an empty list is `-`. In names, a percent sign, comma,
equals sign, space, or ASCII control byte is escaped as `%HH` with uppercase
hex digits. Parameter positions follow declaration order. A private interface
may change ordinary register placements even when its parameter lists are
empty. Fixed interfaces can also have a nonempty `kept` list. A call that
precedes its callee's summary, such as a recursive call, uses the available
ABI information. Placing additional variadic arguments can overwrite more
registers at an individual call.

The fixed reasons are `disabled` for a disabled private-interface option,
`weak`, `variadic`, `explicit-abi`, `global`, `naked`, `returns-twice`, `address-taken`,
`retained`, `manual`, `target-unsupported` when the target has no private
interface for the signature, and `base-layout` when the planner keeps the
base layout. Disabling private ABIs gives `disabled` for every function.

For example, save this source as `offset.x`.

```x
[[noinline, link_name("adjust")]]
static void adjust_cell(in i32 ignored, in i32 offset, inout i32 cell, out i32 copy) {
    cell = cell + offset;
    copy = cell ^ 12;
}
global i32 apply(in i32 x) {
    i32 copy;
    adjust_cell(x, -7, x, copy);
    return x + copy;
}
```

The first seven fields show what crosses the private boundary.

```sh
cc -S -O2 -target aarch64-none-elf --print-call-interfaces offset.x -o offset.s 2>interfaces.tsv
awk -F '\t' '$2 == "adjust"' interfaces.tsv | cut -f1-7
```

```text
call-interface	adjust	private	reason=-	dropped=0,1	constants=1=-7	returned=2=x2,3=x0
```

## Diagnostics

Diagnostics have the form `file:line:column: error: message`, followed by the
source line and a caret. The file and line follow active `#line` directives. Columns refer to the written source,
and a token that a preprocessor macro produces is reported at the macro's
invocation; compiling `cpp` output (`.i`) instead reports columns of the
preprocessed lines. Errors in generated code also show the macro or
syntax expansion chain; `as` reports an error inside a macro at the line that
invokes it, and `ld` an error in a linker script at its position. Errors in a
model file have the form `file:line: error: message`, the same under `cc`,
`cpp`, and `as`, and errors that belong to no file, such as an unknown option,
have the form `cc: error: message`, `cpp: error: message`, `as: error:
message`, or `ld: error: message`. `ld` names the object (`archive(member)`
for an archive member), the section and offset, and the symbol of an error in
the input, as in `ld: error: start.o:(.text+0x8): undefined reference to
'main'`. The tools exit with status 1 after an error and 0 otherwise.
