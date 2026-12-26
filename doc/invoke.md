# Using cc, cpp, as, and ld

```text
cc [options] [GROUP=]input.x ...
cpp [options] input.x ...
as [options] input.s ...
ld [options] file ...
```

`cc` preprocesses and compiles Cross source (`.x`) to assembly or object
files, or runs it as a script ([Scripts](#scripts)). `cpp` only preprocesses,
writing Cross to standard output or to `-o`.
`as` assembles hand-written assembly into an object file
([Assembling](#assembling)) -- GNU-syntax MIPS, AArch64, and PowerPC, or AT&T-syntax
x86-64. `ld` links x86-64, MIPS, AArch64, and PowerPC ELF executables and x86-64 and AArch64
shared libraries ([Linking](#linking)).
`cc --help`, `cpp --help`, `as --help`, and
`ld --help` list every option. Options of `cc`, `cpp`, and `as` taking a value
accept it joined or separate (`-oout.s`, `-o out.s`).

## Output

| Option | Output | Default name |
| --- | --- | --- |
| `-S` | Target assembly | `input.s` |
| `-c` | Relocatable object (ELF, COFF, or Mach-O, by target) | `input.o` |
| `-E` | Preprocessed Cross, also accepted by `cc` as `.i` input | `input.i` |
| `-emit-llvm` | LLVM IR text of the compiled program, for debugging and comparison | `input.ll` |
| `-emit-gimple`, `-emit-gimple=rtl` | GCC GIMPLE text, for comparison with GCC's back end | `input.gimple.c` |
| `-fstack-usage` | With `-S` or `-c`, also the stack each function uses, in GCC's format | the output's name with `.su` |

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

`-o FILE` names the output, and `-o -` writes it to standard output, which an
object file (`-c`) cannot use; files written beside the output, such as those
of `-fstack-usage` and `-MD`, then take the names they have without `-o`.
Without `-S` or `-E`, `-o FILE` writes an object, as `-c` does.
`-c` assembles the output in process with the assembler of `as`, for every
target and object format. `-save-temps` keeps the assembly beside the object,
named like it with `.s`. `cc` never runs another program: not a C compiler,
LLVM's code generator, an assembler, or a linker. The target manual lists
the code-generation subsets for [AArch64](targets.md#aarch64-code-generation)
and [32-bit big-endian PowerPC](targets.md#powerpc). For example,
`cc -target powerpc-unknown-linux-gnu -mabi=sysv_ppc -O2 -c example.x -o example.o`
produces an ELF32 object using the Linux C calling convention.
Use `-mabi=x` (the default) for [PowerPC](targets.md#powerpc) functions
that take or return 128-bit integers.

`-fstack-usage` writes one line per emitted function, in output order:
`FILE:LINE:COLUMN:NAME`, a tab, the bytes, a tab, and `static` or `dynamic`.
`NAME` is the link name. The bytes are the most stack the function itself
uses below its caller's stack pointer: saved registers, locals, and outgoing
arguments, on x86-64 also the return address (as GCC counts), but not the
stack of its callees; a naked function counts what its own instructions
push. `dynamic` marks a function that also allocates variable-length arrays,
whose sizes the bytes do not include.

`cc` does not link: linker options such as `-e`, `-L`, and `-l` are
rejected. Link the objects with `ld` or another linker, and with your own
startup code and libraries. Nothing is added implicitly, and `main` has no
special meaning: choose the entry symbol with the linker.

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

`-j N` (also `-jN`) runs independent code generation work within a group
using up to N threads. The default is one thread. With `-j` or `-j 0`,
`cc` uses the host's hardware concurrency, or one thread if it is unknown.
Group-wide decisions and output order are the same for every job count.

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
and later suffixes as unmangled link names.

The `.cross.names` section is excluded from final images. In the object's
byte order, each table starts with two 32-bit integers for version (1)
and record count. Each record contains an address-sized absolute
relocation to the definition, its NUL-terminated link and source names
in that order, and zero padding to the next address-width boundary.
The link spelling distinguishes symbols at the same section offset.
Partial links can concatenate tables. The linker consumes the records
without keeping their referenced sections alive during garbage collection.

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
`-fno-whole-program` is the default.

With `-fwhole-program -ffunction-sections`, `-fincremental-cache=DIR`
lets the native compiler reuse eligible function results across builds.
Use a directory owned by the build user. The default is off. On Linux,
the MIPS, x86-64 and AArch64 ELF back ends can reuse independently
emitted managed functions. Results are keyed by the contents of the
model files the build loads, so editing a model invalidates them. Debug
information, sample probe maps and named groups use ordinary
compilation; when the option has no effect, the compiler notes the
reason once.
Functions that use a shared unit literal pool emit in the current
compilation. MIPS PIC groups that require a new GOT base during branch
relaxation run the ordinary group-wide retry. The compiler checks each function's
current inputs, including the private calling conventions or allocated
register summaries its target uses. Hits also supply
stack usage and the allocated registers in call-interface reports. A
missing, incompatible or unreadable entry triggers normal compilation.
The inlining-budget fit reuses eligible per-function MIR pass groups
within one compilation. With the cache enabled, whole-program MIPS,
x86-64 and AArch64 ELF builds can also reuse these MIR results across
builds.
The compiler checks the current MIR, type layout, profile, and group facts
for each result. Group analyses run on the current bodies.
Set `CROSS_VERIFY_INCREMENTAL_CACHE=1` to recompute hits and report a
mismatch as an error. The budget runs the same search with the cache enabled. Unbudgeted
parallel rebuilds can take longer with the cache.

`-fincremental-cache-size=BYTES` sets the shared limit for native and MIR
cache files. The default is 4 GiB (4,294,967,296 bytes), and zero disables
disk reuse for the invocation. The limit counts the logical sizes of
records and their namespace manifests in the compiler's current cache
format. Directory metadata and files from older formats are outside the
limit. The compiler evicts least-recently-used records, with verified key
and payload reads refreshing their recency. To make room for a new entry,
it never evicts a record that the current compile or the previous compile
to open the directory wrote or read; such records give way only to a
lowered limit. A build larger than the limit therefore keeps the part that
fits instead of evicting what the next build reads first. Eviction can free
extra space for later writes. Entries that cannot fit are skipped.
Processes can share the directory and should use the same limit. A process opening the cache or
publishing an entry applies its own limit, so a later process with a higher
limit can grow it again. Eviction affects only reuse. Remove the directory
between builds to reclaim all its space.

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

| Option | Selects |
| --- | --- |
| `-target TRIPLE` | Target architecture, object format, and default ABI. |
| `-march=CPU`, `-mtune=CPU` | A `cpu` model entry ([models.md](models.md#cpu-entries)): `-march` the instruction set, `-mtune` the instruction costs that guide instruction choice and scheduling (default: the `-march` CPU). `-march` also takes `+FEATURE` and `+noFEATURE` modifiers after the CPU, as in `-march=armv8-a+crc+nofp`. |
| `-mFEATURE`, `-mno-FEATURE` | Target features, such as `-mavx2` or `-mno-red-zone`. |
| `-mOPTION=VALUE` | Other target options, such as `-mcmodel=large`. |
| `-mabi=NAME` | ABI for global, unresolved, and indirect calls (normally the Cross ABI, which `-mabi=x` names on every target). |
| `-mmangling=NAME` | Link-name encoding: `cross` (default), `plain` (`cross` with `static` and group-local definitions named by their source names, as C compilers name them; the `n64` profile's choice), `simple`, `itanium`, or `msvc`. `itanium` and `msvc` match C++ names only for scalar and pointer-to-scalar types. |
| `-mprofile=NAME` | A profile: target, ABI, mangling, optimization preset, and options together. |
| `-mdata-bases=NAME[,NAME...]` | `data_base` model entries ([models.md](models.md#data-base-entries)): small objects placed where one register reaches them, on MIPS through `$gp` and on PowerPC through `r13` or `r2`; `-mdata-bases=none` selects none. Targets without base-relative data addressing, such as x86-64, reject an entry. |
| `-mms-bitfields`, `-mno-ms-bitfields` | Place bit-fields by the rules of Microsoft's compilers, the default on Windows targets, or by those of the architecture's ABI ([Bit-fields](targets.md#bit-fields)). |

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

`-fcheck-machine-writes` audits register writes in managed AArch64, MIPS,
and x86-64 code against Machine IR definitions and clobbers. It diagnoses
undeclared writes outside compiler-owned or reserved storage and is
disabled by default. On x86-64 it also diagnoses an operation whose
expansion overwrites a register that holds another value.

## Optimization

`-O0` (the default), `-Og`, `-O1`, `-O2`, `-O3`, `-Os`, and `-Oz` select
presets; `-O` means `-O1`, and `-O=NAME` selects any loaded preset. A preset
only sets `-f` options. Explicit `-fNAME`, `-fno-NAME`, and `-fNAME=VALUE`
options override the preset regardless of order, so `-O0 -ftree-ccp` and
`-fno-inline-functions -O3` work as written. No preset changes floating-point
semantics, the ABI, or the required instruction set.

`-O0` keeps every value in a frame slot. From `-Og`, local variables and
temporaries live in registers (`-fregister-allocation`), and copy and
constant propagation, value numbering, dead-code removal, block layout, and
jump tables apply. `-Og` leaves out what moves code away from its lines or
removes what a debugger reads: it inlines only `[[always_inline]]`
functions, and does not move loop invariants, remove dead stores, turn calls
into jumps, or fill delay slots. `-O1` adds those.

`--print-options` lists every option with its value, its origin (default,
preset, profile, or command line), and whether it is `implemented` or only
`partial`. Commonly useful options:

| Option | Effect |
| --- | --- |
| `-ffunction-sections`, `-fdata-sections` | Put each function or object in its own section. A function's jump tables and ordinary pooled constants go to a read-only section named after it ([targets.md](targets.md#object-formats)). |
| `-fmerge-constants`, `-fno-merge-constants` | Share equal string literals within a source unit and emit eligible literal pools in mergeable sections in native ELF output. Enabled at `-Og`, `-O1`, `-O2`, `-O3`, `-Os`, and `-Oz`. Disabled at `-O0`. COFF and Mach-O use their ordinary literal storage for either setting. |
| `-fstore-merging`, `-fno-store-merging` | For native output, join accesses of consecutive pieces of memory where the target prices one wider access below them, as GCC's option does for stores. Stores of the pieces of one integer, in either byte order, or of constants become one store. Loads that shifts and `\|`, `^` or `+` gather into one integer become one load. The other byte order uses the target's byte swap. An access without proven alignment uses the unaligned form that the target's options allow. Volatile and atomic accesses keep their widths. Enabled at `-O2`, `-O3`, `-Os` and `-Oz`. |
| `-ftree-switch-conversion`, `-fno-tree-switch-conversion` | For native output, replace profitable chains of integer equality tests that select constant integer results with a range check and a read-only lookup, linear expression or packed boolean result per value. Gaps use the default result. A default that computes a value or has effects keeps its path. Enabled at `-O2`, `-O3`, `-Os` and `-Oz`. |
| `-fbit-tests`, `-fno-bit-tests` | For native output, permit word-sized masks to dispatch several case values to a common destination or to guard a lookup with gaps. This control is independent of `-fjump-tables` and of packing boolean results under `-ftree-switch-conversion`. Enabled at `-O2`, `-O3`, `-Os` and `-Oz`. |
| `-fjump-tables`, `-fno-jump-tables` | Permit or disable dispatching a `switch` through a jump table. From `-Og`, a chain of tests of one value against constants may become a load of the matching case's block address from a table in the function's read-only data and an indirect branch, after a range check that sends other values to the default unless the value cannot leave the table's range. On x86-64 with the small code model, MIPS and AArch64, the compiler compares the cost of a table with that of the tests it replaces. Speed presets use estimated cycles on the selected CPU. `-Os` and `-Oz` count bytes, including the table entries. Cases may appear in any order, leave gaps or share destinations. |
| `-ffast-math` | Relax floating-point rules: finite math only, no signed zeros, `-ffp-contract=fast`. Under a profile that traps floating exceptions ([models.md](models.md#profiles)), it reassociates floating operations only when no exception but divide-by-zero traps, and `-ffp-contract=fast` fuses a multiply and an add only when overflow and underflow do not trap. |
| `-ffp-exception-behavior=ignore`, `=maytrap`, `=strict` | Select what optimization assumes of a floating operation that may raise an exception that the profile traps, with the meanings of Clang's option ([spec.md](spec.md#types-and-object-model)): `ignore`, the default, assumes that none raises one, so such operations are speculated, moved, and removed as under a masked profile; `maytrap` never runs one where the source does not, but lets it move past other operations and memory accesses and removes it when its result is unused, as GCC's default `-ftrapping-math` does; `strict` also keeps it where the source runs it, in order, even when its result is unused. `[[fp_exceptions(...)]]` on a function definition selects a function's own behavior, and a profile may set `f.fp-exception-behavior`. Under a masked profile the three are the same. |
| `-funwind-tables`, `-fasynchronous-unwind-tables` | Emit unwind tables without linking an unwinder. Both default off. Asynchronous tables describe instruction ranges and require a range-capable format. |
| `-funwind-format=NAME` | Choose an [unwind entry](models.md#unwind-entries) for either table option. This overrides the profile's `unwind` property. The default is `cfi` on ELF and Mach-O, `seh` on COFF. Selecting a format alone leaves tables off. |
| `-finline`, `-fno-inline` | Permit or disable discretionary inlining; `-finline` also enables ordinary inlining explicitly. A weak definition, an alias or a definition the dynamic loader may replace cannot supply the body for inlining. For other definitions `[[always_inline]]` still applies. |
| `-fspill-to-registers`, `-fno-spill-to-registers` | Permit or disable keeping a value that gets no register of its own bank in a free register of another bank instead of a frame slot, as GCC's spill classes do, where moving it there and back costs less than the slot's loads and stores. From `-O1`. MIPS keeps floating values in general registers and, in functions with floating values, integers in floating registers ([targets.md](targets.md#mips)); the other targets keep frame slots. |
| `-fno-inline-functions` | Disable inlining under the small-callee budget. Called-once inlining has its own control. |
| `-finline-functions-called-once`, `-fno-inline-functions-called-once` | Permit or disable inlining a private function with exactly one remaining direct call site in the compilation group, when its address is not taken and no exported label, alias, patch site, `used`, or `retain` keeps the original alive. The call may lie on a longer cycle. This rule excludes a call to the caller itself and a callee that directly calls the caller. Enabled at `-O1`, `-O2`, `-O3`, `-Os`, and `-Oz`. After ordinary inlining, this rule bypasses `-finline-limit` and the expansion budget. The resulting caller is subject to `-finline-once-insns` and `-finline-once-growth`. Estimated stack storage may exceed 256 bytes only within eleven times the largest original caller frame in the inline chain. Scalar locals that become registers take no stack storage; sibling inline frames count conservatively. The usual attribute, frame, VLA, and `musttail` restrictions apply. At a minimum-size goal, a target that prices a nonleaf frame can also retire a small private wrapper when every remaining call is in one caller and the combined estimate fits the original wrapper and its frame. This rule uses the preset inline limit and requires both ordinary and called-once inlining. |
| `-fpartial-inlining`, `-fno-partial-inlining` | Allow or disable copying a small returning path of a larger private helper into a loop. An entry test can skip a call and reach a second test. When both tests reach a cheap return, the caller can execute it directly. Either miss calls the original helper with its original arguments. Only ordinary reads and repeatable computations may precede a miss. The copy and fallback share the ordinary limits for a caller and the byte budgets, but not the percentage of `-finline-unit-growth`. This requires ordinary inlining, scalar promotion and a target cost for conditional branches. It excludes recursive, address-taken and noinline functions and builds using sample profiles. Enabled at `-O2` and `-O3`. |
| `-finline-limit=N` | Under ordinary inlining, inline a call that `[[always_inline]]` does not require only when the callee is estimated at most N instructions (2N for an `inline` function), until the calls that ordinary inlining expands in one function add up to 8N from `-O1` to `-O3`, 4N at `-Os`, and 2N otherwise, but at least 12. The estimate counts what the target emits for the callee as it is when inlined, with the constants the call passes, which a parameter holds until the callee assigns to it: operations on constants, the branches they decide and the code those skip, reinterpretations, truncations, extensions of loaded values, constant offsets and frame addresses that fold into an access, the loads and stores of locals that become registers, and an address, operation, or load that every path to it has already computed (as value numbering finds them) count nothing; a constant counts the instructions it needs beyond an immediate operand, memory accesses, multiplications, divisions, and indexed addresses what the target's cost model gives them, each other operation and conditional branch one, and a call one more per argument. The call's own instructions are one and those that pass its arguments and result as the ABI of the callee's interface places them: one for each register of the value's class, two for each stack slot or register of another class, such as an `f32` that o32 passes in a general register. Remaining calls in an inlined body are decided at their new position, including after called-once inlining. The destination supplies the loop depth or sample count and shares its existing expansion and group budgets. Without a sample profile, a call that runs only after a branch went against `$::expect`, or from which every path ends in a trap, is inlined only when that makes its caller or the compilation group no larger. The presets set 14 at `-O1`, 48 at `-O2` and `-O3`, 10 at `-Os`, and 4 at `-Oz`. At speed goals with a preset limit, the compiler can inline a private function of up to twice the ordinary limit if the estimated total growth across all remaining calls, less the body that can then be removed, fits the ordinary limit and trial inlining exposes a profitable map or straight-line pack to an enabled vectorizer. The usual weighting and expansion budgets apply. An explicit `-finline-limit` disables this allowance. A function that allocates a variable-length array is inlined only when required, and a `[[naked]]` function inlines only `[[raw_inline]]` and `[[always_inline]]` functions. |
| `-finline-growth-outside-loops=N` | Under ordinary inlining, inline a call that no loop of its caller contains when that adds at most N estimated instructions (2N for an `inline` function): the callee's estimate (see `-finline-limit`) less the call's own instructions and less the loads and stores through `out` and `inout` parameters that become accesses of a caller's local that becomes a register. `-finline-callee-growth` admits more such calls. Calls in loops are inlined within `-finline-limit` and, at size goals, `-finline-callee-growth`. The presets set 40 at `-O2` and `-O3` and 0 at `-Os` and `-Oz`, and `-O1` leaves it unlimited; 0 inlines such a call only when the caller does not grow. |
| `-finline-callee-growth=N` | Under ordinary inlining, also inline a call outside loops when inlining its callee at every call that remains to it adds at most N estimated instructions to the compilation group (2N for an `inline` function): the call's growth (see `-finline-growth-outside-loops`) times the number of those calls, less the callee's estimate when nothing but those calls keeps its body. At size goals this limit also applies inside loops. The default is 0, so the group must cover the cost of the copies, for example by removing the out-of-line body. Hot calls and the separate called-once pass keep their own rules. |
| `-finline-large-function=N` | Under ordinary inlining, a caller whose estimated size, with what it has inlined, exceeds N instructions pays for a callee in proportion to its size: the callee's estimate counts size/N times against `-finline-limit`, and its growth size/N times against `-finline-growth-outside-loops` and `-finline-callee-growth`. A large function's loops thus inline only small helpers; like GCC's `--param large-function-insns`. The presets set 2700 from `-O1` and none otherwise. |
| `-finline-once-insns=N` | Apply the called-once percentage growth limit when the estimated result exceeds N instructions. The shipped presets use 2700. |
| `-finline-once-growth=N` | Above the called-once size threshold, allow a result up to N percent larger than the largest original body among the caller, its inline chain at the call, and the callee, measured after ordinary and required inlining. The shipped presets use 10 percent. |
| `-finline-cold-ws-permille=N` | With a sample profile, ordinary inlining may grow the caller only at calls inside the working set covering N thousandths of all line counts. The cutoff is the smallest count needed to reach that share, counting the largest lines first. Ties at the cutoff are inside. A zero-count call is outside. Calls without a matching profile record use the ordinary budgets. The presets set 0, which restricts only zero-count calls and permits those where inlining adds nothing at the call or to the compilation group; GCC's rule for profiled calls corresponds to 990. The hot-call size limit uses its own 99% cutoff. |
| `-finline-hot-limit=N` | Under ordinary inlining with `-fprofile-sample-use`, inline a call that the profile shows hot when the callee is estimated at most N instructions (2N for an `inline` function; never less than `-finline-limit` allows), wherever the call is: it needs neither `-finline-growth-outside-loops` nor `-finline-callee-growth` and does not spend the expansion budget of `-finline-limit`, while `-finline-large-function` and the group budget still apply. A call is hot when it ran at least as often as the code that holds 99% of the profile's counts: sorting the counts of all lines of all records, largest first, the count at which they add up to 99% of their sum, the hot working set of LLVM's and GCC's profile summaries. 0 inlines hot calls by the other rules. Where the profile's call targets show that a hot indirect call reached one function in at least half of its executions, the compiler can inline that function behind a test of the pointer and keep the indirect call for the others (indirect call promotion). When the call makes at least nine tenths of all runs of that function, `-finline-once-insns` limits the size of the resulting caller instead. The presets set 72 at `-O2`, 160 at `-O3`, and 0 otherwise. |
| `-flarge-unit-insns=N` | Use at least N estimated instructions as the group size when computing percentage budgets for inlining and constant specialization. The default is 4096. |
| `-finline-unit-growth=N`, `-fno-inline-unit-growth` | Budget N percent of the estimated group size for ordinary and hot inlining, or set no such budget. The compiler ranks calls by benefit per estimated instruction of growth in one pass without assembling trial groups. With a sample profile, the benefit is the number of the call's own instructions times its count. Without one, how often a function runs is unknown, and the benefit is the share of time that the call takes: its own instructions over those that its caller and the callee execute, as branch predictions and loops estimate them, times the number of remaining direct calls of the caller, with a minimum of one. It charges the callee estimate less the call and the accesses eliminated by promotion, crediting a removable body at its last call. Only the byte budgets reserve extra space for argument moves, control-flow edges and possible loop copies. An explicit byte budget or allowance takes precedence. The presets set 30 at `-O2` and 40 at `-O3`; the others leave this budget unset. |
| `-finline-group-growth=BYTES` | Budget function-code growth from ordinary and hot-call inlining across each compilation group. Growth counts from the group with only the inlining that adds no estimated code, so the cap also covers the inlining that the presets do without a profile, and a small cap can leave less code than the default. Existing limits determine eligible calls. The inliner takes calls with no estimated growth first, then ranks the rest by estimated call and argument/result transport saved, weighted by the sample count or loop depth, per byte of growth. The estimate can credit a callee body removed at its last use. Zero allows only inlining with no estimated growth. Required inlining and called-once inlining follow their own rules. For a growing decision the charge allows for argument moves that may coalesce, control transfers and copies exposed to loop peeling. For native output the compiler measures the zero-budget group and checks positive allowances against it. With function sections, it can use the functions changed by inlining to estimate a starting allowance for a sparse batch. It tightens an overshoot and can reprice the remaining decisions to use spare room. The compiler keeps a fit measured by assembling the complete group, with up to five positive allowances in the fit search. When the group cannot be assembled independently it uses the conservative charge alone. The option measures assembled function bodies, including their cold parts. Alignment between functions, other sections and final linker layout can change how much room the image needs. The option is unset by default and no shipped preset sets it. |
| `-finline-group-seed=N` | Start the fit for a positive `-finline-group-growth` budget at N estimated bytes. The compiler measures the complete group at zero and at N. If the measured growth fits, it keeps N even when room remains. Otherwise it searches below N with the same limit of five positive trials including the seed. It keeps a measured fit, falling back to zero if necessary. A seeded fit requires a measurable zero-allowance group. Zero is a valid seed. Without a positive budget or with inlining disabled the seed has no effect. An explicit `-finline-group-allowance` takes precedence in either order. The seed is unset by default. The compiler reads no build history. |
| `-finline-group-allowance=N` | Give the inliner N estimated bytes of growth for each compilation group instead of fitting `-finline-group-growth` against assembled sizes, so the group compiles once. The `inline-budget` record of a fitted compile gives the allowance it selected; passing that allowance reproduces its inlining while other code generation changes, such as another ABI. The option is unset by default and no shipped preset sets it. |
| `-fno-code-hoisting` | Do not hoist expressions out of branches. From `-O2`, a pure expression that every successor of a conditional branch computes from values the branch already has runs once before the branch, where value numbering shares it with the successors' copies, while the values live into and in the successors fit the target's registers; divisions stay where they are, and so do operations that may raise a trapped floating exception under `-ffp-exception-behavior=maytrap` or `strict`. |
| `-ftree-tail-merge` | Share identical tails. Before scalar promotion, local computed gotos with the same targets can share the code that computes the destination and matching call paths leading to it. With merging disabled, the indirect branch itself can still be a join so that the incoming direct edges carry the assignments to promoted locals. Size builds can also factor common expressions feeding a phi. |
| `-fno-tree-sink` | Do not move code down to the paths that use it. When sinking is enabled, two arms that read the same fields or elements through different pointers or indices can select that input and read once after the join. This requires matching types and alignment and preserves the order of the reads. At speed goals the target must support an inexpensive select. Size goals can also share the reads across a branch. From `-O1`, an operation without side effects, or a non-volatile load, whose result only some paths need moves down toward the block that dominates its uses, to the start of a block that runs on fewer paths than the operation's own block, or within a loop on fewer of its passes, and never more often: not into a loop the operation is not in, a labeled block, or an empty block that only branches back to the start of its loop. Of the blocks on the way that qualify, it takes the deepest; an operation that reads two or more values other than constants takes instead the one nearest itself that runs whenever the deepest does. A load moves only past stores, calls, and other effects that cannot write its bytes. A non-volatile store to a local at a constant offset moves likewise to the start of the one following block from which its bytes may still be read, by a load, a call that receives the local or may reach it through a pointer the program keeps, or another effect, before they are overwritten or the local's lifetime ends, when no other block leads there and another path leaves them unread; it moves only past operations that neither read nor overwrite its bytes and no call, and only while its value fits the target's registers. Stores of one local's bytes that end every block leading to a join merge into one there when that one can move on, and under `-ftree-dse` a store whose bytes no path reads goes. Under a profile that traps floating exceptions and `-ffp-exception-behavior=strict`, an operation that may raise one stays where the source computes it, and stores stay before it. A function with a loop that `goto` enters other than through its first block keeps its code, and one that calls a `returns_twice` function keeps its stores. |
| `-fstrict-aliasing`, `-fno-strict-aliasing` | At `-O2`, `-O3`, `-Os`, and `-Oz`, assume that the program follows the effective-type rules ([spec.md](spec.md#effective-type-and-aliasing)): a load does not read what a store wrote through an lvalue type that may not access the loaded object, so memory forwarding, loop-invariant and store motion, and MIPS instruction scheduling take or move a load past such a store, and, with `-fipa-modref`, memory forwarding, loop-invariant motion, and `-ftree-pre` take a later load past a call whose body only makes such stores to the memory that its pointer arguments do not point into, unless the load names an object. Accesses through `i8`, `u8`, or a `[[may_alias]]` type may access any type, and accesses through a record, array, or union, or through a union member, any type that it holds; an integer type's signed and unsigned variants, and all pointer types, count as one type. A member access also accesses its record or union: a load through members of one does not read what a store through members of another wrote when the two may not share storage, as when neither holds the other and no union holds both, even when the members' types agree, and a member of byte type is no exception. When they may share storage and the offsets of both accesses in their records are known, where a variable subscript of an array member may select any of that member's elements but no other member, the load reads the store only where one record lies within the other, as a member or an array element at any depth, or both lie within members of one union, so that the bytes meet. A load through a member does not read what a store to a local or global object that a definition names wrote, and a load of such an object does not read what a store through a member wrote, unless the object's type holds the member's record where the bytes of the two accesses meet. Fixed-address, `weak`, alias, and `[[storage]]` objects are exempt, as are objects of types that are or hold a `[[may_alias]]` type. Two accesses that both name one local or global object, or that overlap at one pointer and index, are told apart by their bytes alone. A store never moves before a load of another type, since it may give storage a new effective type. A profile may set `f.strict-aliasing`. |
| `-fno-ipa-modref` | Do not summarize what calls do. From `-O1`, no code follows a direct call of a function that the compilation group defines, other than a `weak` one, an alias, or one the dynamic loader may replace, when no path through its body returns, as after a call of a `[[noreturn]]` function. Memory forwarding, loop-invariant motion, `-ftree-pre`, and code sinking treat a direct call of such a definition as writing only what its body may write: the objects its pointer arguments point into, and other memory only when it stores to an object or through a loaded pointer, calls an unknown or indirect callee, or performs a volatile, atomic, or machine operation. A local whose address reaches only calls that do not keep it (store, return, or pass it where it may be kept) is out of reach of other pointers and of calls that do not receive it, which also lets MIPS instruction scheduling move loads through pointers past its stores. |
| `-fno-ipa-vrp` | Disable the use of integer bounds from direct private calls in MIR optimizations, including comparison, select, branch, and mask folds and value-range threading. From `-O2`, the optimizer joins the arguments of every direct call to bound the callee's integer parameters and joins the callee's returns to bound those call results. Eligible callees have private dynamic linkage within the compilation group. Global, weak, aliased, variadic, naked, address-taken, recursive, tail-called, retained, custom-section, fixed-address, and explicit-ABI functions are excluded. |
| `-fno-ipa-reference-addressable` | Keep objects that no emitted code reads, and let any pointer reach any object. From `-O1`, an object that is not `global`, `weak`, `used`, `retain`, `noinit`, volatile, in a section, an alias, a weak reference, or the target of one, and that no `$::patch` and no initializer of an emitted object names, is not emitted when code uses its address only to store to it, and those stores are removed. Debugging information still describes the object, without a location. With `-fipa-modref`, a store through a pointer leaves its value known, as does a call whose body neither writes the object by name nor performs a volatile, atomic, or machine operation, and a store to the object what pointers read, when the object meets the same conditions, no initializer at all names it, and the compilation group uses its address only for accesses that name the object and for comparisons. An object that meets the same conditions and that no code of the group can write is constant: with `-ftree-ccp`, its reads give its initial value. |
| `-fipa-pure-const`, `-fno-ipa-pure-const` | From `-O1`, infer which functions of the group have no other effect than their result, as an `effects` declaration states: an unused call of one that always returns goes away. Inference excludes weak definitions, aliases, definitions the dynamic loader may replace, naked functions and functions that can return twice. With `-fipa-modref` and `-ftree-fre`, a call with the arguments of an earlier one on every path to it gives the earlier result while the memory that the function reads stays as it was. |
| `-fipa-cp-clone`, `-fno-ipa-cp-clone` | On x86-64, specialize surviving direct calls to private dynamic functions for constant arguments. Enabled at `-O3`. Calls with the same constants share a copy. The estimated instructions saved on paths that still run must cover the size of the copy, counting calls by sample frequency or estimated block visits per entry. Copies with more savings per instruction come first. Each function has at most four copies, placed after it and named `NAME.const.I_V` with the origin's link name `NAME`, index `I` and hexadecimal value `V` of each constant argument. |
| `-fprivate-abi`, `-fno-private-abi`; `-fipa-ra`, `-fno-ipa-ra` | Let direct calls of the compilation group depend on the function they call: on an interface chosen for its body when only such calls reach it, and on the registers that its body leaves unchanged. With both, a function that only direct calls reach reads, instead of a parameter, a small integer constant that every call passes, and does not compute a result that no call reads. [targets.md](targets.md) describes each target's interfaces, and [`--print-call-interfaces`](#direct-call-interfaces) lists them. |
| `-fipa-cp-unit-growth=N` | Limit the combined estimated size of constant copies to N percent of the group before specialization, subject to `-flarge-unit-insns`. The default is 10. |
| `-fipa-cp-function-growth=N` | Limit the combined estimated size of one function's constant copies to N percent of its size before specialization. The default is 100. Both specialization limits count the full copy including a return, even when the original function can be removed. Zero for either prevents cloning. |
| `-ftree-loop-distribute-patterns`, `-fno-tree-loop-distribute-patterns` | At speed goals from `-O2`, replace a counted loop that fills consecutive integer elements with an inline `$::memset` when the byte count is known and the target can expand it in straight-line code. The stored value must be an invariant byte or a constant with every byte equal. Volatile stores stay separate. A loop that counts one-bit shifts until an integer becomes zero can use a leading or trailing zero count when the target has a profitable instruction sequence. A negative arithmetic right shift still repeats indefinitely. A bounded scan for the first nonzero integer in either direction can skip groups using word loads when the whole range is safe to read. This option never adds a library call. |
| `-ftree-loop-rotate`, `-fno-tree-loop-rotate` | From `-O2`, eligible loops can test continuation at their latch after a zero-trip guard. A speed goal may copy an inner loop's dynamic scalar test when the estimated saved transfers pay for the guard, live-out values and edge copies within the target's register budget. It may also specialize a loaded test on the loop entry when memory forwarding reuses its value on an exit and the estimated work saved pays for the copy. A preceding short-circuit guard must be known to continue on that entry. With block reordering, the hottest unconditional path into a merge can fall through. A sample profile weights the remaining transfers and the entry guard. Size goals require the entry test to fold away. |
| `-funroll-register-pressure`, `-fno-unroll-register-pressure` | Limit loop unrolling by estimated peak live registers in each target bank. Enabled by the `O2` preset and its descendants. The estimate includes carried values, invariants, cloned temporaries, and loop bounds, using the target allocation palette and reserved registers. A bank may hold up to its allocatable registers plus the share `-mrisc-cisc-balance` gives of them (twice as many at `100`, where spills become memory operands). It can reduce the factor to one; `-funroll-factor=N` remains an upper bound. Disabling this control removes the register limit. For runtime unrolling, the largest power of two up to `-funroll-factor=N` is tried first. Each additional group must repay its estimated lowered instructions, entry and remainder with fewer tests, branches and induction updates or independent work. The estimate uses sampled trip counts when available, entry bounds, target issue width and instruction-cache capacity. At speed presets, x86-64 can test a short indirect loop before setting up an unrolled group when the addressing mode absorbs the scale. A failed price or register check halves the factor. A per-function work limit bounds the search across loops. Later loops can stay rolled when earlier trials exhaust the limit. When the trip count is a compile-time constant, a factor up to N that divides it but is not a power of two is also priced, over the whole count, against the power-of-two choice and its remainder, and replaces it when cheaper under the same limits. The speed presets allow up to four, the shipped AArch64 profiles six, and the size presets leave runtime unrolling disabled. |
| `-fpeel-loops`, `-fpeel-limit=N` | Replace a loop whose trip count is known at compile time with one copy of its body per iteration, so that each copy computes with constant induction values, when the loop makes at most `-fpeel-times` passes and its copies keep at most N operations; like GCC's `-fpeel-loops` with `--param max-completely-peeled-insns=N`. A loop qualifies when it has one exit, tested on every iteration, and integer arithmetic on its induction variables decides the trip count. A loop tested at its header may have additional exits when an exact count, integer range or array extent bounds its passes. Each copy keeps those exits and their values. With an integer range bound, earlier copies keep their trip tests and the proven last header leaves the loop. For speed, the compiler compares the target cost of the surviving work in a call-free loop with the cost of the original, accounting for added code and register pressure. At speed goals with `-ftree-reassoc`, the compiler can combine constant offsets in unsigned indices at their original width when a load in a copy supplies an exit read on every incoming path. A sample profile weights the loop entry and the chances of reaching later copies. Growth needs evidence that the header runs. Growth beyond one target fetch group needs an entry count in the profile's 99% working set. Without a profile the compiler uses static branch predictions. When copies add code and only save loop control and address updates, the loop must have an enclosing loop to reuse the added code. With a profile, this case also needs at least two entries per function call on average and growth within the target fetch budget. Copies may also share floating arithmetic under the selected floating environment. Under `-ftree-ccp`, which folds the copies, a copy does not keep what the constant induction values decide: integer arithmetic on them (on counters and on other integer recurrences that start from constants), the exit test, the branches they decide and the code those branches skip, addresses at indices they decide, and loads through such addresses from `const` objects that the compilation group defines, with integer arithmetic and comparisons on the values read. For an exact single-exit loop at a speed goal, this estimate also follows numeric conversions and floating arithmetic that the constant folder evaluates under the selected floating environment. It charges for distinct new literals that need materialization, addresses used as values, displacements that do not fit a memory operand and remaining scalar conversions at target costs. The copies may hold at most 16N operations before folding. A loop whose trip count is not known also qualifies when the bounds of its integer values decide its exit test within `-fpeel-times` passes: the bounds of the values its recurrences enter with, under the branch conditions that hold where the loop is entered, and after each pass that the test continues, those of the values the pass leaves for the next; a `u32` divided by 10 until it is zero makes at most ten passes, and `t % 60` divided so at most two. With `-floop-bounds-from-extents`, a loop whose exit test reads memory also qualifies when its passes are bounded by an access to an array of known extent. Each bounded copy before the last keeps its exit test. If the bound decides the last test, that copy leaves unconditionally. If an extent bounds a loop with additional exits, the last copy keeps all its feasible exits and cannot branch back for another access. The compiler applies the same folding estimate to a peel bounded by an access. When it estimates folding, it also omits same-width integer and pointer views that emit no instruction. With redundant-expression elimination enabled, it counts a repeated load once when an earlier copy must read the same location and no reachable copy may write it. In an exact single-exit loop at a speed goal, this also credits a repeated binary operation on such a load and the same constant when it cannot trap in place. For speed, in an exact nested loop with a single exit, this also covers equal loads within one copy when both reads must run on the way to the latch and the target charges two such loads separately. A loop that makes a call is peeled only when its copies keep no more operations than the loop has, since the call outweighs the loop's own control. For speed, a fixed-trip floating loop that fits one native vector may also be tried with straight-line packing when floating exceptions are ignored. This trial must produce a profitable pack and save estimated instructions over all trips. Its additional static instructions must fit N plus those saved instructions. Floating operations within each lane retain their evaluation order. The presets enable peeling at `-O2` with N = 72 and at `-O3` with N = 192. |
| `-fpeel-times=N` | Completely peel only a loop that makes at most N passes: N iterations of its body, or, for a loop bounded by the extent of an array it accesses, N accesses to it; like GCC's `--param max-completely-peel-times=N`. N is 16 by default and in the presets. At speed goals with `-fexpensive-optimizations`, a target with paired scalar accesses may price a larger exact inner loop against its grouped form. When the parent loop's known visits repay expansion and the copies fit the register estimate, this trial may use up to twice the preset's trip and operation limits. On targets that need separate instructions for scaled addresses, a scalar floating sum can use up to twice the preset trip limit under the same parent and register checks. Its folded body must fit the ordinary operation limit and save enough loop control to pay for fetching the copies. The additions and subtractions retain their order. On such targets a read-only integer recurrence can use the same cost and register checks with the estimated visits of a runtime parent. The ordinary operation limit bounds both its trial passes and its surviving operations. At speed goals, in an exact outermost loop that stores values, repeated reads and expressions removed from the copies can pay for extra literal and address setup and the cost of fetching all the copies. When only stores of decided values remain, folded work other than the induction may pay those costs instead. With `-fexpensive-optimizations` the compiler may try as many passes of such an initializer as the preset operation limit. The surviving operations other than setup must still fit that limit. Values set by the user or a target profile remain hard limits. |
| `-fno-loop-bounds-from-extents` | Do not bound a loop's trip count by its accesses. By default from `-O1`, when every pass of a loop begins by accessing `a[i]`, an element of an array object of known extent (a static or automatic array, not a pointer), with no call, store, volatile access, or operation that may trap in place (`-ffp-exception-behavior=strict`) before it, and integer arithmetic on the loop's induction variables decides `i`, the loop is assumed to make only the passes that keep `a[i]` inside the array, since an access past an object's extent is undefined; `-fpeel-loops` uses that bound, and `-fpeel-limit` still decides whether the copies are made. This is no relaxation: a program whose loop would make another pass already has undefined behavior. GCC's `-faggressive-loop-optimizations` corresponds to this option together with the no-wrap assumption for signed arithmetic that Cross makes unless `-fwrapv` is given. |
| `-ftree-slsr` | Reduce multiplication by an integer constant to shifts, additions, and subtractions when profitable. For speed, a product on a loop-carried dependency uses the selected tuning CPU's instruction latencies; other products retain the target's operation budget. Indexing an array whose element size is not a power of two, such as an array of 12-byte records, multiplies the index by that size and is reduced the same way. On targets where scaling an index costs an instruction, an index `x >> s` into elements of `2^k` bytes, with `k <= s` and bits `s - k` through `s - 1` of `x` known to be zero, becomes the byte offset `x >> (s - k)`; an index `x << s` as wide as an address becomes `x << (s + k)`; and `x >> s & m` becomes `(x >> (s - k)) & (m << k)` when the target needs no more instructions for that than for the index. |
| `-ffold-constant-additions`, `-fno-fold-constant-additions` | Allow integer simplification to combine successive constant additions and subtractions in a value. For example, `(x + 12) - 5` can become `x + 7`. Pointer steps must use the same element type. Enabled by default. Disabling it leaves other constant folding and memory addressing optimizations available. |
| `-ftree-ccp` | Fold integer constants and simplify integer operations, including combining constants in chains of bitwise `&`, `\|`, and `^`, and factoring `(x & c1) \| (x & c2)` and its AND/OR dual into one operation with a combined constant. This local fold does not require `-ftree-reassoc`. Without `-fwrapv`, the constant part of a signed index that is narrower than an address, as in `p[i + 1]` for an `i32 i` on a 64-bit target, moves out of the index's extension into the displacement of the access. Integer bounds and ordering facts from dominating tests and `$::assume` can also simplify comparisons, quotients and remainders. For a positive divisor, a nonnegative dividend below the divisor has quotient zero. A dividend below twice the divisor needs at most one conditional subtraction for its remainder. The compiler uses this expansion when the target costs favor it. After peeling for speed, when every incoming edge of a join proves the same integer value for a variable used both in a test and elsewhere and the target can form it in one instruction, subsequent tests and uses can fold with that value. A call through a pointer that can only hold the address of one function of the call's type is a direct call, which inlining treats like any other: the pointer may come from an argument of an inlined call, an immutable object, a local variable or record field, or be what every call of a private function passes. A small integer that every call of a private function passes likewise becomes part of its body before inlining is decided. The address of an object or function that is not weak differs from null. |
| `-ftree-bit-ccp`, `-fno-tree-bit-ccp` | Use what is known about the bits of integers: load or combine only the low bits when nothing reads the others, and drop masks and extensions that clear only bits that are clear already, as in `(u32)(u8)(x >> 24)` for a `u32 x`. All presets except `-O0` enable it. |
| `-ftree-reassoc` | Reassociate eligible integer expressions. Unsigned recurrences, and signed recurrences under `-fwrapv`, can combine independent terms before updating carried state when the target's latency and register-pressure costs favor it. On x86-64 at speed presets, a running sum and a sum of its successive values can share partial sums across four integer steps when scaled additions shorten the dependency chain and the intermediate values have no other uses. Speed presets can also replace proved polynomial updates with independent XOR terms, a read-only table, or a matching target instruction. |
| `-fno-tree-sra` | Disable scalar replacement of addressed locals and copy whole records through a temporary. In a leaf after inlining, an addressed scalar can use ordinary scalar promotion when all uses of its address are direct, nonvolatile accesses of its own type. A local record in a function with labels can also be split when no calls remain and the control flow permits scalar promotion. With SRA enabled, constant-offset scalar accesses to a local record whose address does not escape become register values after inlining and copy expansion; narrow accesses extract or update parts of the copy units. A zero vector fill initializes each covered scalar cell. Small copies between local records can use scalar units for promotion. Conditional expressions and inlined returns can join record fields separately or select an address for a single read when no intervening operation can change the record. Native targets can assemble nonescaping records directly in their classified argument and result registers, and read fields from incoming arguments and call results in those registers. The resolved ABI specifies the register pieces. With `writable_stack_arguments`, a record parameter passed entirely in contiguous and suitably aligned stack storage can use it in place, including for writes and address-taking. Scalar replacement packs narrow fields in target byte order and can share a packed image across calls or arguments that read the same snapshot. Volatile records, compared or escaping addresses, and dynamic offsets retain storage. An array or record that is initialized entirely with constants and static addresses and afterwards only read is instead read from one read-only copy, not built in the frame, when a variable index reads it or it is larger than four integer registers and the target's costs favor the copy; at `-Os` and `-Oz` the copy must be no larger than the code it replaces. A write, a volatile access, or a use of its address other than reading keeps it in the frame. Under `-fPIC`, a copy that holds addresses goes to `.data.rel.ro` on ELF, and other object formats keep such an aggregate in the frame. From `-O2`, with register allocation, a record that is loaded only to be stored is copied in the widest units that the target loads and stores at the record's alignment, such as words or doublewords on MIPS III and 16-, 32-, or 64-byte vectors on x86-64 as the ISA allows, without a temporary. An assignment or initialization that copies an object, like a copy between objects that the compiler proves distinct, moves the units in address order, a few at a time; when half a register bank cannot hold them all, each run of more than 16 units of one size (6 at `-Os` and `-Oz`) becomes a loop. Another copy, such as of a record that an inlined call returns, loads all of its units before storing them when half a register bank holds them; otherwise, when its one store directly follows its load, it moves them in the order that the addresses of the source and destination choose, as `memmove` does, and any other copy keeps the temporary. |
| `-ftree-pre`, `-fno-tree-pre` | From `-O2`, but not under `-Os` or `-Oz`, keep the value of a load in a loop in a register across the loop when only some of the loop's paths may write its bytes, as GCC's partial redundancy elimination does for loads: the location is read once before the loop and again on each edge where a path that may have written it joins paths that have not, and the loop's reads of it take the value that reaches them. For speed, a store of the load's type to exactly its bytes can supply the new value without a reload when the loop has no other kind of write to the location. The store stays at its original site. The read before the loop needs what `-fmove-loop-invariants` needs to move a read: the bytes lie at a constant place, aligned as the read requires, within a local or an object that the compilation group defines, or the loop's first pass reads them before anything that may not return or raise an enabled floating-point trap, and when only the loop's body reads them, the loop is entered through a copy of its first test. A read on an edge needs such bytes, or that every path from the edge reads the location before it leaves the loop, calls, or may trap, or that every path to the edge in the same pass has read it since its last call; no read is added inside an inner loop. A loop with a volatile or atomic access, a machine instruction, a patch value, or a labeled block keeps its reads, and so does a function with a cycle entered other than through one block. A location is kept only when the reads it removes outnumber those it adds, by the profile's counts (`-fprofile-sample-use`) or an estimate of how often blocks run, and while the kept value fits the target's registers in the loop, and in a loop that calls, in those that the calls preserve, as for `-fmove-loop-invariants`. On MIPS targets whose loads take more than one cycle, a loop's bound can also be carried along the paths to its latch that write nothing and read again only after the paths that may write it, and a naturally aligned integer global that a guard tests on every pass of a loop that writes nothing can be read once at the loop's single conditional entry, also on the paths that bypass the guard; each is kept only when the allocated and scheduled loop costs less on every clean path, by block frequency, without growing the code, the frame, or the saved registers, and only when profile probes are disabled. Position-independent code includes GOT setup and reloads in this comparison. |
| `-fmove-loop-invariants`, `-fno-move-loop-invariants` | From `-O1`, move the operations whose operands a loop does not change, and the loads of memory that no store, call, atomic, or volatile access in the loop may write, to before the loop. A load moves only when it cannot fault, as at a constant place, aligned as the load requires, within an object that the compilation group defines, or when the loop's first pass reads it before any call and anything else that may not return, raise an enabled floating-point trap, or leave the pass; when only the loop's body reads it, the loop must be entered only when its first test passes, so for speed such a loop is entered through a copy of that test. No load that may fault runs where the source would not run it. Loads, and operations about as cheap to compute again as to reload, move only while the values live in the loop fit the target's registers, and in a loop that calls, the registers that the calls preserve; as for `-funroll-register-pressure`, `-mrisc-cisc-balance` lets a bank hold up to twice its registers. At size goals with `-mrisc-cisc-balance` above 50, literals and simple addresses move only as operands of another moved computation so that a loop can use an immediate or displacement directly. At speed goals, indexed loads and stores from a common loop-invariant base can be told apart when their bounded byte displacements cannot overlap, including across iterations. A comparison that dominates an access can also distinguish unequal indices from a common base, when each access stays within its element and the offsets cannot wrap. A read of an indexed location may run before a loop when its bounded byte displacement stays within known storage and the base, offset, and stride prove the required alignment. Sample counts can keep a cold read on its original path when reading on entry would not save work. A bound loaded before the loop this way can enable loop vectorization. On targets with register pairs, a call-free loop with only single-register integer values can use the narrow register budget for a bound read on its header test. For speed, a literal used in a loop with calls is also priced by how often its block and the loop entry run, using sample counts when available, and so is the address of an object or a function on AArch64 and PowerPC. A scalar location that a loop stores, named or behind a pointer that the loop does not change, stays in a register during the loop when no other access or call in the loop may reach its bytes: the stores move to the loop's exits, and a load before the loop supplies the first value only where every path through the loop's first pass accesses the location. |
| `-fivopts` | Coalesce equivalent loop counters and replace profitable affine array addresses with pointer recurrences. Counters may ascend or descend and start at a loop-invariant value when a fixed header bound proves that they do not wrap; an inclusive constant bound, as in `i <= 24`, is the strict bound after it. For speed on a 64-bit address model, a signed 32-bit counter can advance at address width when doing so eliminates a sign extension on each pass. The comparison can still use its low 32 bits even if the loop reloads its bound. This widening requires a nonwrapping update and is disabled by `-fwrapv`. Constant scales, reversed accesses, and record members keep constant displacements from the pointer. An index as wide as an address may also add a value fixed before the loop, as `row[start + i]` does. Only the accesses need to lie in the array: the pointer's last step may leave it, as `data[4 * i]` does. With loop rotation enabled for speed, a loop that may run no pass starts behind one test, which also skips the setup of its pointers. A counter that steps by one then leaves by an equality test where the target branches on equality alone, as MIPS does, or counts the passes in a register, as PowerPC does. An ordering of the indices can prove the initial pointers distinct if the byte offsets cannot wrap. When the target's loads and stores take a scaled index plus a displacement, as on x86-64, a neighbor offset of a narrow unsigned counter that the counter's range proves cannot wrap, as in `data[k + 1u32]`, folds into the displacement of a load or store in the block that computes it; for speed, this includes the loop's header when the latch tests the updated counter against a reachable constant endpoint. For speed, x86-64 also uses the trip bound and largest possible step of a second unsigned index to prove that adding a constant offset cannot wrap before widening. If a loop normally uses the difference between a fixed base and a rising unsigned index, x86-64 with speculative cross-block scheduling can count that difference down to the exact endpoint and recover the original index only on a side path. Target costs, register pressure, and size budgets decide profitability. For new starts or directions, a known upper bound on the pass count must repay the guarded start and endpoint setup; address arithmetic absorbed by the target's loads and stores does not count as a saving. For speed, loop-invariant motion can form a nested loop's invariant part of an index as a base address when integer ranges preserve the index arithmetic and the base is within known storage. When a constant trip count is divisible by the unroll factor, strided accesses in each group can share an address and use the target's encodable displacements for the remaining copies. `-fno-ivopts` disables these transforms. |
| `-fvect-cost-model=dynamic`, `-fvect-cost-model=very-cheap` | For contiguous maps, the default `dynamic` policy compares the scalar loop with packed loops including setup, dependence checks and remainders. When checks succeed and the packed groups cover every iteration, execution can go directly to the exit. The `very-cheap` policy requires a proven whole number of packed groups and no checks. |
| `-fvector-loop-growth=N` | Limit estimated additional instructions for a contiguous map, including checks and cleanup, to N (0 to 4096). The common presets set 96 at `-O2` and 192 at `-O3`. Zero disables these plans. The compiler skips loops entered less than once per eight function calls, using sample counts when available and branch estimates otherwise. |
| `-fvector-max-alias-checks=N` | Allow at most N run-time dependence checks per contiguous map (0 to 64). The common presets set 4 at `-O2` and 8 at `-O3`. Zero requires static proof. |
| `-fvector-interleave=N` | Limit eligible packed reduction and store loops to at most N vectors per main iteration (1 to 16). Under speed goals the compiler prices power-of-two group sizes against loop control, register pressure and the expected remainder. For promoted integer inputs the vectorizer can recognize a rounded unsigned average, an unsigned saturating sum, a magnitude or an absolute difference if the target supports the operation. For a left shift by a constant smaller than the stored integer width, the vectorizer can shift the low bits of a promoted operand. A contiguous loop with an exact trip count also considers any group size within the limit that covers the whole loop in one iteration. When two packed index strides compete for registers, it compares the cost of reloading a stride with the dependent adds saved by keeping both. The common `-O2` and `-O3` presets set the ceiling to 4. A value of 1 keeps one vector per iteration. |
| `-ftree-loop-vectorize` | Vectorize eligible loops when the selected ISA and target cost model support their operations. For speed, a counted loop can map adjacent integer inputs to one output with addition, subtraction, multiplication, bitwise operations and shifts. A narrower store can retain just the low bits through integer promotions. Negation and bitwise complement can appear in these maps. An ascending loop index of the same width as the stored integer can participate in the calculation or in a conditional choice. The same policy covers contiguous copies and invariant fills. Each input can have its own unit index or advancing pointer. An integer countdown or a reachable end pointer can control the loop. The compiler can pack offset reads, comparisons, conditional values and same-precision `f32` and `f64` arithmetic. A conditional choice retains its operand order on ties and unordered comparisons. Enabled traps can prevent packing, and `-ffp-contract` controls contraction. Distinct storage and an independent input parameter alongside a `restrict` output parameter can remove dependence checks. A run-time test can admit exactly in-place updates and overlaps that preserve the order of dependent accesses. The planner uses known bounds on the count to rule out unreachable groups. A loop on an explicitly unlikely path, or one that a profile saw entered in less than one of eight calls, keeps its scalar form. Short counts and unsafe overlaps use the original loop. A single known group needs no loop branch. After the main loop, one packed vector per iteration can handle part of the remainder before scalar iterations finish it. Integer minimum, maximum, sum and bitwise AND, OR and XOR reductions over contiguous arrays support run-time bounds and scalar remainders, including signed zero-based unit inductions. An input load can sign-extend or zero-extend from half the computation width. A 32-bit sum can use groups of unsigned bytes, absolute byte differences, equal-byte counts or signed 16-bit products. Partial sums keep the low 32 bits even when two products or several groups overflow. A signed 16-bit product shifted right by 15 and converted back to 16 bits retains the low result even for two minimum inputs, without saturation or rounding. When only a product uses two identical kinds of extension, the planner can price a widening multiply directly. Separate packed results keep the element order and read only their own input bytes. When a wider output could overwrite a later read, the vector path requires disjoint ranges. An integer term may use a running value advanced by a fixed or loop-invariant stride, or an index multiplied by such a stride. The packed update and scalar remainder keep the original low bits. A short fixed reduction competes with complete scalar peeling within the peel budgets. When sample counts give a mean trip count, the compiler prices that count including the loss of scalar unrolling on a short entry. A conditional update can contribute the neutral value in inactive lanes. Its mask can combine floating comparisons with a test of the loop index. For an unsigned index known to stay strictly below the lane maximum, a wider invariant can be clamped to that maximum before comparison. A sum or bitwise operation applies its initial value once. A cleanup loop of the same width can continue with the packed partial result and combine the lanes only at the end. Minima and maxima can start each lane with the incoming value. On x86-64, a chain selecting the minimum or maximum of every integer lane can finish in vector registers. SSE2 can compute unsigned 16-bit extrema using a saturated subtraction and a second add or subtraction. A floating sum can compute terms in parallel while retaining the original order and operand positions of the scalar additions. Independent floating accumulators and packed minimum and maximum reductions require permission to reassociate. At speed goals, a counted loop that writes independent adjacent outputs can carry one accumulator per vector lane through a nested fixed-count loop. The compiler checks input and output storage and index ranges. For pointer streams with bounded affine subscripts, it can test the byte ranges at run time and use the scalar loop when they overlap. The inner steps keep their source order. A fixed-count loop that reads rows of one `f32`, `i32`, or `u32` array before updating them can process adjacent columns together. The supported operations are addition, subtraction, multiplication, and for integers, shifts by a constant. A run-time check of the row stride keeps overlapping rows and potentially wrapping indices on the scalar path. With `-fpeel-loops`, the compiler can copy a group of terms that divides the term count, up to `-fpeel-times` copies. The selected operations must fit `-fpeel-limit` and the register budget, including broadcasts kept live across groups of outputs. Adjacent native accumulators can share coefficients, and a known output count can fill a whole group. When the broadcasts from a fully copied group would exceed the available registers, the compiler can reload selected coefficients at their uses. A fully copied group removes the term loop. A scalar loop completes any remaining outputs. Floating sums retain their order unless reassociation is enabled. On PowerPC with [paired singles](targets.md#paired-singles), loops and straight-line groups can pack two `f32` lanes, including on the `gamecube` and `wii` profiles. On x86-64, four adjacent halfwords can be loaded in eight bytes and widened to four signed or unsigned 32-bit lanes with SSE2. The full product of two such signed or unsigned halfwords can combine their low and high word products. Two four-lane accumulators can use both halves of the same eight word products. Packed 32-bit multiplication uses SSE2 partial products or the selected ISA's packed multiply instruction. Under speed goals, contiguous nonvolatile byte and halfword fill, copy, and bitwise store loops can pack lanes into a general register when target memory costs favor it over native vectors. The unit width follows the resolved integer registers. Alignment peeling, run-time overlap checks, and scalar remainders preserve element order. At speed goals with `-fvector-combine`, x86-64 and AArch64 can also process eight iterations that each read consecutive signed or unsigned bytes and write two adjacent bytes. The two outputs can use both the current value and the previous iteration's value when each new value is independent of the previous one. The compiler checks that 16-bit arithmetic preserves the stored bytes and the carried result. Short counts and overlapping input and output ranges use the scalar loop. | |
| `-ftree-early-exit-vectorize` | Compare a whole vector of integers at a time in a counted loop that searches an array for the first element that fails a comparison with a value the loop does not change. The scalar loop then finds the element within its vector. The array must be a local, or an object that the compilation group defines, and no vector reads past its end, whatever the loop's bound. A search through any other pointer stays scalar, because memory after the element that ends it may not be readable. The common presets enable this at `-O3`. |
| `-fthread-jumps-limit=N` | With `-fthread-jumps`, which the presets enable from `-O2`, a branch that the bounds of integers decide on every path to it is folded, and an edge into a join continues past the branches that the path from it decides, through copies of the path's blocks, when the copies keep at most N operations; each value that code after the path reads counts one more, since it then arrives in a new phi. Bounds come from constants, arithmetic, masks, shifts, and conversions, from the comparisons of the branches on the way, and from the values that phis take on the path. A path may thread to an exit of one or more enclosing loops when it preserves each loop's single entry. An exit copy is priced by the target's estimated instructions and branch cost, weighted by block frequencies from the sample profile when available. Size goals keep loop exits shared because a new incoming edge can duplicate a phi move or a jump even when the copied block is empty. Within a loop, a path through the latch can bypass the invariant tests whose outcomes it already knows, one after another. The copied path still checks the trip bound and executes its memory operations in order. Each copy preserves the lifetime starts and ends on its path; calls, volatile accesses, atomics, and dynamic stack operations prevent copying. A join that only tests a phi needs no copies: when each predecessor passes it a constant, or ends in a jump and passes a `bool` or a value widened from one, a test of the phi, of its negation, or of its comparison with zero becomes each predecessor's own branch, as `if (f(x))` branches on the comparisons of an inlined `i32 f(...) { return a < b \|\| c == d; }`. A join that stores the tested boolean can store its constant value on each continuation. A return whose incoming edges all decide a comparison can merge its constant outcomes and retain one copy of the exit stores. A loop that carries a boolean solely to its first test can branch on the producing comparisons at entry and on the backedge. Both transformations use the same frequency and target-cost budget. On x86-64 and AArch64, a positive limit also bounds the cost of copying the instructions leading to a shared computed goto on hot loop edges at speed when the tuning CPU predicts indirect branches per site. The presets set 6 at `-O2` and `-O3`, and 0 at `-Os` and `-Oz`, which thread only paths without estimated growth; like GCC's `--param max-jump-thread-duplication-stmts`. |
| `-fsize-loop-growth=N` | Under `-Os` and `-Oz`, let a pointer that steps through an array in place of a scaled index add up to N instructions for each instruction it saves in every pass of its loop, counting a register it keeps live across the loop as an instruction. Under these presets a loop tests at its bottom only when the values it starts with decide its first test, which then needs no guard, whatever N. The presets set 2 at `-Os` and 0 at `-Oz`. |
| `-fif-conversion-limit=N`, `-fif-conversion-memory-limit=N` | With `-fif-conversion`, replace a branch with selects, or combine the branches of `&&` and `\|\|`, when the operations that then run unconditionally, and the selects, cost at most N operations. The larger of the two limits applies to masked loaded data compared with a constant and to tests of the top bit of an unsigned value derived from a load. For a single selected result, the larger limit also applies to a sign test in the branching block (`v < 0` or `v >= 0`, including reversed operands) of a sum, difference, product or bitwise XOR that depends on an ordinary load. The select keeps the ordinary limit if the two paths have odds of at least 8 to 1, using observed sample counts when available and static odds otherwise. With a preset's limits, a branch stays when samples saw one of its paths at least 64 times as often as the other and a select would add the work of a path to every run. The presets set 6 and 12 at `-O2` and 12 and 12 at `-O3`. With `-fcompare-select-fusion`, x86-64 counts a floating `<` or `>` and the choice between its operands as one operation when a single minimum or maximum preserves the result and exception behavior. At speed goals, targets that model scaled addressing charge an extra operation for a variable index in a speculative arm when the address cannot encode its stride. With `-Os` and `-Oz`, native AArch64 and x86-64 price single-result scalar diamonds in bytes and cap speculation at two operations. The size policy prices only the transfers the select can replace and uses the ordinary speculation limit by default. An explicit `-fif-conversion` requests the ordinary operation-based policy, and `-fno-if-conversion` disables either policy. With the default limits and `-fexpensive-optimizations`, a test of an additive counter against a constant gives a branch more weight when scalar floating selection needs an integer condition converted to a vector mask and at least one selected value is computed. Two sign tests of integers of the same type (`a < 0` or `a >= 0`), both zero tests joined by `&&`, and nonzero tests joined by `\|\|` combine into one comparison of a bitwise or/and. These tests need no select and pay with the removed branch when their operands require no extra work, including after factoring masks of the same value. With the default limits at speed presets, x86-64 can keep a branch on a merged condition or a bitwise and/or when the selects alone cost more than two transfers. Setting either limit explicitly restores the ordinary speculation budget for these cases. A preset's limits apply only where the target selects without a branch, which MIPS CPUs without conditional moves cannot do; a limit that a profile or the command line sets applies everywhere. With `-ftree-loop-vectorize`, an innermost loop whose branches the limits keep is converted with both limits multiplied by the lanes of a reduction or contiguous map when the converted loop then vectorizes, since its packed selects run once per vector of elements. Under `-ftree-reassoc`, which the presets enable from `-O2`, `&&` and `\|\|` of two comparisons of one integer with constants become one unsigned comparison of the integer's offset when the second comparison needs no other work, whatever the limit and also without `-fif-conversion`, for a branch as well as for a value such as `c >= 'a' && c <= 'z'`. Two integers that differ in one bit take one test as well, as in `c == 'e' \|\| c == 'E'`, unless more such tests of the same integer surround them. |
| `-fcprop-registers` | During register allocation, let phi inputs take their phi's register where nothing conflicts. After allocation, AArch64 omits a full-width general-register copy when both registers still hold the same value within a block or along a chain of blocks with one predecessor each; x86-64 also omits a repeated 32-bit copy. MIPS, x86-64, and the other targets give the two sides of a copy one register after coloring where the other values allow it, on x86-64 also a result and the input that its instruction overwrites. On x86-64 a copy moves before a branch when its destination is dead on the other edge. Requires register allocation. |
| `-fdelayed-branch`, `-fno-delayed-branch` | Fill eligible MIPS branch, call, and return delay slots. Under speed goals an ordinary conditional slot can use a common read from both arms or a load proved accessible and aligned on both paths. Sampled edge counts can keep a safe load out of a slot when the bypass would see too much extra memory traffic, including a read in a different known cache line. A slot that is still empty after scheduling can take the first instruction of the jump's destination, which the jump then skips, the first restore of a shared return, or, before a direct call, the save or move ahead of it. Enabled at `-O1`, `-O2`, `-O3`, `-Os`, and `-Oz`, and disabled at `-O0` and `-Og`. The option is independent of `-fschedule-insns2`, which controls post-allocation latency scheduling. |
| `-fschedule-insns`, `-fno-schedule-insns` | Schedule instructions before register allocation. At speed goals, AArch64 tunes with scheduling costs and an issue width of at least two can separate loads and multiplies from their users within a block. The scheduler limits live values in the integer and SIMD/FP register banks separately, preserves memory order, and stops at calls and flag changes. Debug bindings move with their instructions. This option also controls clustering AArch64 memory accesses for pairing. On PowerPC, the same kinds of tunes and goals overlap the latencies of a block's independent integer and floating-point operations and loads while the values live at once fit the registers that calls change. |
| `-fschedule-insns2`, `-fno-schedule-insns2` | Schedule instructions after register allocation. At speed goals, AArch64 tunes with scheduling costs and an issue width of at least two can reorder independent scalar instructions within a block. The generic and Cortex-A53 tunes use costs measured on Cortex-A53. The Cortex-A57 and `cortex-a57.cortex-a53` tunes use costs measured on Cortex-A57. With `-fschedule-insns` and `-fmachine-combine`, these tunes can also use one comparison for two conditional selects when only the out-of-range arm needs the sign test. This requires an issue width of at least two and a one-cycle ALU result in the tuning CPU's schedule. If the sign test chooses between zero and a register, the compiler can instead mask the register using the sign bit. This also requires ALU pairing and a shift latency of at most two cycles. The mask can move ahead of an independent select before allocation. When the schedule charges extra cycles for using an arithmetic result in an address (`address.extra`), as on generic and Cortex-A53, the compiler can also advance a loop counter update that feeds the next iteration's addresses. With both scheduling options enabled, if advancing the counter separates a comparison and its flag user across an issue-width boundary, an independent store between them can move after the user at equal estimated cost. Independent ordinary scalar loads can change order when that reduces both estimated cycles and stalls without increasing either data or address waits. Stores keep their order with every access. Volatile and atomic accesses stay in place. At speed goals, PowerPC tunes with scheduling costs and an issue width of at least two reorder a block's independent instructions, loads among them, to shorten the block and to have the condition or the count of its branch ready early. |
| `-frename-registers`, `-fno-rename-registers` | After register allocation, give a value another free register where the one it shares keeps its definition behind an earlier instruction that reads or writes that register, so that scheduling after allocation can separate its result from its readers, as GCC's option does. Enabled from `-O2`, including size presets. On AArch64, the post-allocation scheduler can give a load or shift the register of its only reader when that register is free and the change further reduces the estimated cycles. On MIPS, a value that one block defines and reads, whose result takes longer to reach its readers than its definition takes to issue (a load, on CPUs that interlock loads or not), moves to a register of its class that nothing holds over its range and that needs no further save, preferring the one free longest before it, when the block's estimated cost then drops. A function that the group calls directly and whose callers keep what it leaves unchanged (`-fipa-ra`) takes only registers that it changes anyway. |
| `-foptimize-sibling-calls`, `-fno-optimize-sibling-calls` | Permit or disable optional sibling calls on targets that support them. AArch64, MIPS, and x86-64 can return a call directly through a shared return-only block, including a PHI that forwards the call result on that edge. A function without a result can also leave through a call whose result it ignores, when that result is in registers. All three can reuse the incoming area for scalar stack arguments that fit. MIPS can choose a private callee's interface to match fixed ABI tail callers, and for `[[musttail]]` either private side of a call with a fixed ABI function. ABI, preservation, and result requirements still apply. `[[musttail]]` remains mandatory with either setting. |
| `-fcrossjumping`, `-fno-crossjumping` | Merge identical allocated instruction tails and blocks that reach the same successor, using the same registers and operands. Enabled from `-O2`, including size presets. MIPS runs it before delay-slot filling. On AArch64 a return counts the instructions that give the frame back. For speed, AArch64 and PowerPC keep the code of the block that runs more often in place and share only what rarely runs: each instruction removed is worth a jump in one of 32 calls of the function. At the size goals x86-64 can share integer operations, memory accesses and transfers, including compatible fixed-frame return tails. A merge that adds a jump must remove more than the jump costs, including an empty delay slot on MIPS; a whole duplicate block can instead redirect its incoming edges. Source-visible entries stay in place; their tails may still be shared. Incompatible successor PHI copies prevent sharing. |
| `-fno-rematerialize` | Keep values that are cheap to compute again in registers and frame homes. From `-O1`, register allocation computes such a value again where it is read instead of reloading it from the frame: on x86-64 a floating literal, which its readers take from the constant pool, a frame address or integer constant restored after a call, or, for speed with `-fmove-loop-invariants`, a spilled object address that a call-free loop can keep in a register after a call; on AArch64 a constant that one instruction forms, wherever it is copied or passed to a join, a constant or an address that would be spilled, or a one-instruction local address whose reads weigh no more than the calls it crosses (a single read for size); on PowerPC a constant or an address that would be spilled, or has one read after a call; on both the address of a symbol, two instructions, where they cost no more than the frame accesses they replace; on MIPS a constant that one `li` loads, at each call that passes it, and an integer constant, or outside `-mabicalls` and `-mcmodel=large` an object's address, that allocation leaves without a register or in one that the calls it crosses clobber, when it takes no more instructions than a load takes cycles under `-mtune` (one under `-Os` and `-Oz`) and its computations cost no more than the frame accesses they replace. A load or store through such an address computes only the high part of the address it accesses. MIPS gives eligible formed reads short register ranges for delay-slot scheduling and reuses a high-part formation in its block while its register remains available; calls may also place a single-instruction argument formation in their delay slot. |
| `-ffold-frame-offsets`, `-fno-fold-frame-offsets` | With `-fcombine-addresses`, allow a constant addition or subtraction to become part of a stack address after frame layout when the intermediate address has no other use and the target can encode the result. Enabled by default. Disabling it leaves other address combinations available. |
| `-fmachine-combine` | Combine selected machine instructions into cheaper target forms: on MIPS, narrowed truncations and bitwise operations, byte and halfword loads that zero-extend when only the low bits matter to other readers, and selects that test a value against zero; on x86-64, carry and borrow chains at speed presets, immediate XOR for `C - (x & M)` when every set bit of M is set in C and the immediate fits, comparisons that reuse the flags of an equivalent arithmetic instruction (`-fcompare-branch-fusion` also lets branches read them), zero extension in place of sign extension for values proven nonnegative, loads that extend their result even when a branch also tests the original value against zero, and byte-reversing loads and stores using `movbe` when the target enables it; on AArch64, carry and borrow chains at speed presets and one instruction for an operation and an operand that only it reads ([AArch64 code generation](targets.md#aarch64-code-generation)); on PowerPC, one rotate for a shift and a mask or for a field insertion, record forms (`add.`) in place of a comparison with zero, loads that sign-extend their result (`lha`), and loops that count down in `ctr` (`bdnz`). At AArch64 speed presets with `-fcompare-branch-fusion` and `-freorder-blocks`, the compiler can reuse comparison flags after register allocation. If a branch testing zero or bit zero is the only reader of a `cset` result and the flags still hold, it can branch directly on them. |
| `-fpeephole2` | Give shifts, masks, and joins of one integer their shortest form for the target: byte swaps and rotations ([Bit intrinsics](targets.md#bit-intrinsics)), one shift and one mask for a mask between two shifts and for a tested bit read as an integer, as in `(x & 4) != 0 ? 8 : 0`, no mask for `x >> 24 & 0xff` of a signed `x`, and the counts of variable shifts as `n` for `n & 31` or `n - 32` and as `-n` for `32 - n` on targets that read a count modulo the width. Apply verified machine rewrites after selection, for example register extensions read directly from their sources, on x86-64 comparisons that read the low word of a 64-bit counter in place and reuse of byte, word and dword extensions when every incoming path supplies the required register bits, on AArch64 pairs of adjacent loads or stores (`ldp`, `stp`) and base-register updates as pre- and post-indexed writeback, and on PowerPC loads and stores that also advance their base register (`lwzu`, `stwu`). At size goals on x86-64 ELF, fill an unused word of call alignment with a register save and restore. A push and pop can also shorten a small immediate or a copy between low registers when the function uses no red-zone storage. |
| `-fno-shrink-wrap` | Set up the stack frame and save preserved registers at function entry, not only on the paths that need them (the default from `-O1`). |
| `-fshrink-wrap-separate`, `-fno-shrink-wrap-separate` | With `-fshrink-wrap`, save each preserved register or target save pair around the blocks that use it or call code that changes it, and restore it where they end, when the estimated frequencies of those blocks add up to less than the frame's entry and exits; the frame itself stays where `-fshrink-wrap` places it. Enabled from `-O1`, as `-fshrink-wrap` is; under `-Os` and `-Oz` a register moves only when that takes fewer instructions. MIPS and AArch64 use it for eligible fixed frames. Unwind tables keep the entry prologue. x86-64 uses whole-frame shrink-wrapping with its push-based saves. For speed, separate wrapping also lets the allocator save an integer value around sufficiently infrequent calls instead of using another preserved register. A sibling jump can bypass that frame when its path needs no frame storage or saved registers. With private call analysis, the frame on a less frequent path can also protect volatile registers left intact on the sibling path. |
| `-fstack-reuse=all\|named_vars\|none` | Let automatic objects whose lifetimes are disjoint share frame storage, as GCC does: `all` lets every object share, `named_vars` only the objects that declarations define (not temporaries such as compound literals), and `none` gives each object storage of its own. An object's lifetime ends when its block exits, and that of a local of an inlined call when the call returns. A `stack` object, and an object whose creation a `goto` or `case` label jumps past into the object's scope (as `goto` may, unless the object is variably modified), always keep their own storage, and a function that calls a `[[returns_twice]]` function shares none. DWARF location lists describe shared storage during each variable’s lifetime. The presets set `none` at `-O0` and `-Og` and `all` from `-O1`. This option controls source objects. The compiler can reuse spill slots for disjoint temporary values even at `-O0`. |
| `-fprofile-sample-use=FILE` | Read how often code ran from a sample profile ([Sample profiles](#sample-profiles)) and use those counts instead of estimates. Ordinary inlining inlines calls that ran often within `-finline-hot-limit`, and a call that never ran only where that adds nothing at the call or to the compilation group (see `-finline-callee-growth`); `-finline-cold-ws-permille` extends that limit to infrequent calls. On MIPS the counts weigh register allocation, where separately wrapped registers are saved, and the interfaces of private functions; on every target they select the blocks that `-freorder-blocks-and-partition` moves. At speed goals, a loop is unrolled only when its body ran as often as the code that holds 99% of the profile's counts, and complete peeling (`-fpeel-loops`) adds more than one target fetch group of code only to a loop that was entered that often. |
| `-fprofile-sample-capture`, `-fno-profile-sample-capture` | Emit the [ELF sample probe map](targets.md#elf-sample-probe-map) for managed functions in native MIPS output. The map is non-allocated. It can coexist with `-g` and either sample profile format. Disabled by default. |
| `-fprofile-sample-module=ID` | Supply the logical module name used in local probe identities. Use the same ID when collecting and applying a profile, and distinct IDs for modules that share local symbol names. |
| `-freorder-blocks`, `-fno-reorder-blocks` | Arrange native blocks in traces of fallthrough edges. With `-fprofile-sample-use`, a function with a positive entry count and no addressable labels uses inferred edge counts to keep frequently connected traces close together. Static estimates choose the fallthroughs and loop rotations within a trace. At speed goals on x86-64, a guard with equally likely successors can fall through to the next test when the other path returns a constant. On MIPS CPUs whose model has an instruction cache, code that fewer than half of a function's calls enter goes behind the rest of the function at speed goals, if the cache lines that the other calls save outweigh its jump back and a delay slot that its place would fill. |
| `-freorder-blocks-and-partition`, `-fno-reorder-blocks-and-partition` | Move a function's blocks with a zero sample count or a sufficiently small inferred count to a cold part after the rest of its code: a local function `NAME.cold` in a section of its own ([targets.md](targets.md#object-formats)). Enabled from `-O2`, except under `-Os` and `-Oz`; it changes nothing without `-fprofile-sample-use` or for a function without a record. The entry, blocks with source labels, and a group of connected never-run blocks that holds no more instructions than the jumps into it stay in place; on MIPS, so does never-run code that would leave a part with the `%hi` of an address but no `%lo` against it, since an o32 object pairs them in each section. The parts reach each other with jumps (MIPS `j`, x86-64 `jmp`, AArch64 `b`), and on MIPS and AArch64 a conditional branch into the other part goes through one. Currently ELF output only; MIPS keeps functions whole under `-mabicalls`, `-fpic`, `-mlong-calls`, and `-mcmodel=large`, and every target keeps `[[naked]]`, `[[cold]]`, COMDAT, and patched functions and those in a named section whole. |
| `-fno-div-by-constant` | Keep the divide instruction for division and remainder by a constant. From `-Og`, such a divide becomes a multiplication by a fixed-point reciprocal with shifts and adds when the target prices that sequence lower; `-Os` and `-Oz` replace only a divide that a single shift or mask performs. A floating division by a power of two whose reciprocal is a normal number becomes a multiplication by that reciprocal, which rounds and raises exceptions exactly as the division does. |
| `-fno-wide-digit-division` | Divide an integer twice as wide as the target's registers, such as a `u64` on a CPU with 32-bit registers, with a bit-at-a-time loop. From `-O2`, except under `-Os` and `-Oz`, such a division by a variable uses the half-width hardware divider one digit at a time, with at most two corrections per digit, when the target has one and prices it lower; the code is longer and much faster. On x86-64 a one-word divisor can use two hardware divides, while a two-word divisor needs at most 64 restoring steps. |
| `-fno-eval-calls` | Stop evaluating ordinary calls during compilation; required evaluation still happens. |
| `-fwrapv` | Make signed `+`, `-`, `*`, and `<<` wrap modulo 2^N, at run time and in compile-time evaluation alike. Division of the minimum value by -1 and invalid shift counts stay undefined. No preset sets it. |
| `-fbounds-trap` | Check subscripts of arrays with known fixed or variable-length bounds. An out-of-range index executes the inline `$::trap()` sequence. `&a[n]` may form the address one past the end. Optimization can remove proven checks and can give a loop an unchecked path guarded by its entry bounds. An out-of-range access traps at the original access with its preceding effects intact. A null `out` or `inout` channel or captured destination traps before access or forwarding. The option uses no helper and is off in every preset. Functions with `[[naked]]` or `[[no_sanitize("bounds")]]` are exempt. |
| `-feval-step-limit=N` | Limit instructions in one compile-time evaluation or macro expansion (1 to 18446744073709551615, default 1000000). If a table generator reports “translation-time instruction budget exceeded”, try `-feval-step-limit=50000000`. |
| `-feval-opportunistic-step-limit=N` | Limit instructions in an optional evaluation, such as folding a call with constant arguments (1 to 18446744073709551615, default 100000). At the smaller of the two step limits, the compiler leaves the computation to run time. |
| `-feval-depth-limit=N` | Limit call depth and expansion nesting (1 to 512, default 256). |
| `-feval-memory-limit=N` | Limit the total memory of one evaluation in bytes (0 to 1073741824, default 67108864). |
| `-feval-byte-limit=N` | Limit the bytes in one sequence or buffer (0 to 1073741824, default 16777216). |
| `-fgeneric-instance-limit=N`, `-fgeneric-depth-limit=N` | Limits for the instances of generic functions, records, and unions per compilation (default 4096) and for nested instantiation (default 128). |
| `-fzero-init-in-data` | Put zero-valued static objects with the initialized data instead of zero-filled storage such as `.bss`, so that an image patcher can change them; reads of such an object keep reading memory even when it is `const`. |
| `-ffile-prefix-map=OLD=NEW` | Spell source paths that start with `OLD` as `NEW` in `$::source::file`, internal symbol names, and debugging information; line markers and diagnostics show the unmapped presumed file name, and dependency files list the actual inputs. Repeatable; the last matching mapping applies. |

With `-ftree-ccp`, the compiler may replace floating `x * 1`, `1 * x`,
`x / 1`, `x + (-0.0)`, `-0.0 + x`, and `x - (+0.0)` with `x`. These
identities preserve the sign of zero and may leave a NaN unchanged.
They require no fast-math options. Under `maytrap` or `strict`, an
operation that may trap stays. When the profile flushes denormal results,
the replacement requires a denormal-operand trap and `ignore`, since
a copy would otherwise preserve a subnormal that arithmetic flushes.
It also drops the negations of two factors, as in `-x * -y`, and lets a
sum or difference take over the negation of an operand, or of a factor
of a product or quotient that nothing else reads: `a + -b` is `a - b`,
and `a + -x * y` is `a - x * y`. The results have the same values, signs
of zero, and exceptions. So has `x + x`, which replaces `x * 2` unless
`-ffp-contract=fast` may fuse the product.

With `-ftree-pre` under a speed goal, when a branch or conditional
expression supplies such an identity operand on one path, the compiler
can perform the arithmetic only on the other paths. It weighs saved
operations, branches and copies by how often their paths run, using
sample counts where available and static estimates elsewhere. It also
checks register demand at the join. When callers use the registers a
callee leaves alone, the compiler keeps the original placement if the
move could increase the callee's register needs. The same floating
environment and exception rules apply.

With `-ftree-pre` under a speed goal, a loop may carry a loaded value
when the loop preserves its address operands along some paths and
leaves the location's bytes alone. The compiler reads the new address
on the incoming paths that change it. A copied loop test guards the
read when the address may fault and the loop could skip the read.

With `-fmerge-constants`, the native ELF compiler puts terminated string
literals in `.rodata.strE.A`, where `E` is the element size and `A` the
literal's alignment, both in bytes. With both `-fdata-sections` and
`-ffunction-sections`, a function's pool uses
`.rodata.FUNCTION.strE.A` with the function's link name. The first copy
of a shared literal supplies its storage. The section has the ELF flags
`SHF_ALLOC | SHF_MERGE | SHF_STRINGS` and entry size `E`, so linkers
can share equal strings and suitably aligned tails across objects.
Literals with an embedded NUL keep contiguous ordinary storage. Literals
reached through a data base keep that base's section. A string used to
initialize a named array initializes the array's own storage.

Native ELF also puts eligible fixed-size constant pool entries in
`.rodata.cstN` with `SHF_ALLOC | SHF_MERGE` and entry size `N`, so linkers
can share equal entries within and across objects. Eligible entries have
size 4, 8, 16, or 32 bytes, with alignment at most their size. The section
names are the same with either section-splitting option enabled. Data-base
relative constants, other pool entries, and declared objects keep their
ordinary storage.

Options that have no meaning without a hosted runtime, such as `-fno-builtin`,
`-nostdlib`, or `-Ofast`, are rejected rather than ignored.

### Sample profiles

When compiling managed functions to ELF, `-fprofile-sample-use` also
writes their final block ranges and counts in the excluded section
described in [Object formats](targets.md#object-formats). A split function
writes counts for its hot and cold parts. Each range table uses the
target address width for its base symbol, including on 32-bit PowerPC.
Linkers discard these counts
from final images.

`-fprofile-sample-use=FILE` reads LLVM's sample profile text format, as
Clang's option of that name does. On MIPS, when saving a preserved
register and spilling around calls have equal measured cost, a value can
stay in its incoming or outgoing ABI register to save a copy. Any tool that knows how often code ran,
such as a sampling profiler or an emulator that counts the instructions it
executes, can write one from the line table of a `-g` build; `cc` only reads
the file. `cc` and `ld` also read a profile compressed with zstd or gzip,
recognized by its first bytes. A profile holds a record per function:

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

A malformed line is an error at its line of `FILE`. Records of functions that
a compilation does not define, and lines that match no code, are ignored, so
a profile may cover a whole program and come from an older build. Blocks
without a count of their own take one that agrees with their neighbors'
counts. In a two-way branch whose arms run straight to a common join with no
other entrances, a sample attributed to one arm can count the whole branch.
When just one arm agrees with both the split and join counts to within one
part in a thousand, the compiler caps that arm's count at the split count
minus the other arm's count, provided the latter is positive and below both
endpoint counts. If the other arm has no sample, its inferred count is zero.
Functions without a record keep the compiler's static estimate.

Hot/cold partitioning can also move a block whose positive count comes from
flow inference. Its count must be at most one part in 100,000 of
the counts of the function entry, one predecessor and one successor. A
positive count from the block's own samples keeps it hot. Before splitting,
the compiler fits the counts to the control-flow graph and keeps candidates
that carry substantial traffic relative to the entry and the busiest block.
For flow below the entry count, samples and recovered inline counts must
support the decision independently of counts spread over unknown edges.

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

| Option | Effect |
| --- | --- |
| `-g` | Emit the debugging information of the profile's `debug` model entry, by default the shipped `dwarf`. |
| `-g=NAME` | Emit that of the loaded `debug` entry `NAME`, such as the shipped `dwarf-lines`. |
| `-g0` | Emit none (the default). |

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

From `-O1`, `-felide-noreturn-saves` omits saves of incoming preserved
registers changed only on paths that cannot return. For example, a call to
a `[[noreturn]]` function on an error path needs no save for its clobbers
or for the link register it overwrites. A change on any returning path
still requires preservation. The compiler keeps local storage, call alignment
and values live across calls. A jump table keeps control within its listed
destinations. An indirect transfer with unknown destinations keeps the
incoming saves.

Elision requires the default `-funwind-model=none` and no unwind tables.
`-fno-elide-noreturn-saves`, `-funwind-model=platform`, `-funwind-tables`
and `-fasynchronous-unwind-tables` keep the saves. For a function with no
return, call-frame information marks the omitted values undefined.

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

| Warning | Enabled by | Reports |
| --- | --- | --- |
| `-Waddress-of-packed-member` | default | Taking the address of a packed member that may be under-aligned. |
| `-Waligned-typedef-size` | default | A typedef's requested alignment increases its size beyond its record's size; put `[[aligned(...)]]` after the record's tag to align the record itself. |
| `-Wprofile-mismatch` | default | Notes about ignored stale line and probe records of a [sample profile](#sample-profiles). These remain notes under `-Werror`. |
| `-Wcpp` | default | `#warning` directives. |
| `-Wnaked-tail-clobbers` | default | A naked `[[musttail]]` jumps to a returning callee whose interface or declared clobbers allow it to change a register the caller promises to keep. |
| `-Wunreachable-code` | default | A statement after one that cannot complete normally, in the same block with no label between them: `return`, `goto`, `break`, `continue`, a call of a `[[noreturn]]` function, `$::unreachable`, or `$::trap`, a target instruction whose every form jumps, returns, or traps (such as MIPS `$::_jr` and `$::_eret`), an `if` whose branches all end so, a `switch` with its own `default` label whose last statement ends so and that no `break` leaves, or a loop whose condition is a constant true that no `break` leaves. The first statement of each such run is reported, with a note at the statement that ends control; empty statements, static assertions, and declarations that initialize no automatic object are not. |
| `-Wvarargs` | default | A call that passes a variadic binding of a record state, such as `sysv_abi`'s `va_list`, again without an intervening assignment or `$::variadic_start`. If a previous callee read through the binding, the arguments it designates are unspecified. Restarting begins at the first unnamed argument. Also warns on directly returning a binding or a copy that points into the returning function's frame. |
| `-Warray-bounds` | `-Wall` | A constant subscript outside its array, such as `a[4]` for `u32 a[4]`, except where `&` takes the address past the end; and a subscript other than a constant 0 of the address of an object that is not an array element, such as `(&point->x)[axis]`, which has only element 0. A branch that a constant condition does not select is not checked. |
| `-Wformat` | `-Wall` | Calls whose arguments do not match their format string, as checked by `$::format::printf` and `$::format::scanf` ([language.md](language.md#abis-and-interoperability)) or by any call checker declared for this warning ([metaprogramming.md](metaprogramming.md#call-checkers)). |
| `-Winvalid-noreturn` | default | Control may reach the closing brace of a `[[noreturn]]` function. |
| `-Wreturn-type` | `-Wall` | Control may reach the closing brace of a non-`void` function. A switch without a default can leave the switch even when every named enumerator has a case. |
| `-Wmissing-field-initializers` | `-Wextra` | The first trailing member omitted by a positional structure initializer, at each brace level. An empty list, a single scalar zero, a base, or a designator suppresses the warning for that level. |
| `-Wuninitialized` | `-Wall`, `-Wextra` | A read of a scalar of a local object that no path to the read assigns. |
| `-Wmaybe-uninitialized` | `-Wuninitialized` | A read of a scalar of a local object that some path to the read leaves unassigned. |
| `-Wunused-but-set-variable` | `-Wunused`, which `-Wall` enables | A local assigned after its declaration whose value is never used. A discarded assignment, increment, or compound assignment to the variable counts as a write, as does passing it as an `out` argument. In a naked function a write to a bound register counts as used if it can reach a raw exit or outgoing jump, even after the name goes out of scope. |
| `-Wunused-variable` | `-Wunused`, which `-Wall` enables | A local variable that nothing uses, and a `static` object outside functions that nothing uses; a `const` one only in the input file itself, not in a file it includes. |
| `-Wunused-function` | `-Wunused` | A `static` function definition that nothing outside its own definition uses. Inline, translation-only, and generic functions do not count. |
| `-Wunused-parameter` | `-Wunused` with `-Wextra` | A parameter of a function definition that the body does not use. Unnamed parameters, the parameter of a macro, syntax expander, or call checker, and those of `[[naked]]` functions do not count. |
| `-Wimplicit-fallthrough` | `-Wextra` | A statement that can complete normally before a `case` or `default` label of the same `switch`. |
| `-Wsign-compare` | `-Wextra` | A comparison that converts a signed operand to an unsigned type, unless the operand is known to be nonnegative. |
| `-Wpointer-to-int-cast` | none | An explicit cast from an object or function pointer to an integer type other than `uptr` or `iptr`, even when the integer matches the target's pointer width. |
| `-Wint-to-pointer-cast` | none | An explicit cast to an object or function pointer from an integer type other than `uptr` or `iptr`. A source-constant integer zero is exempt. A nonzero literal address is checked. |
| `-Wcast-function-type` | `-Wextra` | An explicit cast between function pointers whose callable types are incompatible. This includes differences in result or parameter types, parameter modes, ABI, variadicness, or manual locations, clobbers, and stack cleanup. |
| `-Wnamespace-shadow` | none | A relative name use resolves to a namespace member that hides a top-level declaration of the same spelling. The diagnostic gives the selected name and the absolute spelling for the top-level declaration. |
| `-Wconversion` | none | An implicit integer conversion that may change a value: in an initializer, an assignment, an argument, or a `return`. |
| `-Wsign-conversion` | `-Wconversion` | An implicit integer conversion that may change the sign of a value. |
| `-Wfloat-conversion` | `-Wconversion` | An implicit conversion from a floating type to an integer or to a narrower floating type. |
| `-Wenum-conversion` | none | A number or a value of another enumeration where an enumeration is expected: in an initializer, an assignment, an argument, a `return`, a `case` label, or a comparison with a variable of enumeration type. A cast, a constant zero, and `+`, `-`, `\|`, `&` or `^` with a value of the enumeration on the left are accepted. An enumerator may be compared with an integer. |

For `-Wcast-function-type`, a cast to `void (*)()` may erase the signature if
both types use the same ABI, are nonvariadic, and use automatic locations,
caller cleanup, and no extra clobbers. A cast from that carrier type to a
different callable type is checked normally.

`[[maybe_unused]]` on a variable, parameter, or function and
`[[fallthrough]];` before a label mark the intended cases
([language.md](language.md#other-attributes)). `-Wimplicit-fallthrough`
recognizes only the attribute, as GCC's `-Wimplicit-fallthrough=5`; comments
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

Each warning ends with the option that controls it, as in `warning: unused
variable 'count' [-Wunused-variable]`. `-Werror` makes every warning an
error, `-Werror=NAME` makes one warning, or the warnings of a group, errors
and enables them, and `-Wno-error=NAME` keeps a warning a warning under
`-Werror`. `-w` reports no warnings. A profile may set warnings, such as
`w.all = true` ([models.md](models.md#option-properties)), and
`--print-options=warning` lists every warning option with its value and the
groups that enable it. On valid input, promotion preserves the order of diagnostics and
allows file-scope `$::eval` items and lowering checks, including assignment
warnings, to run. The command fails and publishes no assembly, object,
dependencies, or evaluation output. Scripts run their usual evaluation checks.
A source or evaluation error still stops stages that require valid input.
`-Wfatal-errors` stops at the first error, including a promoted warning.
`-Wno-fatal-errors` restores the usual handling.
If several tokens in a macro expansion cause the same machine selection
error, the compiler reports it once at that invocation.

An unknown `-WNAME` is an error. As in GCC, an unknown `-Wno-NAME` is accepted
and noted only when the compilation reports a diagnostic that it may have been
meant to silence, so a build can pass the same `-Wno-` options to Cross and to
C compilers.

## Preprocessing

`-DNAME[=VALUE]`, `-UNAME`, `-I DIR`, `-isystem DIR`, `-include FILE`, and
`-imacros FILE` work as in C compilers. Quoted includes search the including
file's directory, then `-I`, then `-isystem`; angle includes search only `-I`
and `-isystem`. There are no implicit include directories. `-include` and
`-imacros` files are looked up relative to the current directory first and
apply to every input; all `-imacros` files are processed before the `-include`
files. `-M`, `-MM`, `-MD`, `-MMD`, `-MF`, `-MT`, and `-MQ` write Make
dependencies, including files read by `$::embed`; `-MF -` writes them to
standard output. `cpp` writes one rule per input and `cc` one rule for its
output and the outputs it declares with `-o NAME=FILE`, whose prerequisites
are the files of every input and the response files. `-MP` adds an
empty rule for each prerequisite other than an input, so that Make does not
fail when a header is deleted.

## Assembling

`as` reads the assembly `cc -S` emits, and writes one relocatable object from
all its inputs (`-` reads standard input). The target selects the syntax and
object format: GNU-syntax MIPS into ELF, AT&T or Intel x86-64 syntax into ELF,
COFF/PE, or Mach-O as the triple names (`x86_64-unknown-linux-gnu`,
`x86_64-w64-windows-gnu`, `x86_64-apple-darwin`), GNU-syntax A64 into
little-endian ELF64 (`aarch64-unknown-linux-gnu`, `aarch64-none-elf`), or
GNU-syntax PowerPC into big-endian ELF32 (`powerpc-unknown-linux-gnu`,
`powerpc-none-eabi`).

| Option | Selects |
| --- | --- |
| `-o FILE` | The object file (default `a.out`). |
| `-target TRIPLE`, `-mprofile=NAME` | The target and its defaults, as for `cc`. |
| `-march=CPU`, `-mips1` ... `-mips64r6` | The CPU or ISA level whose instructions are accepted, until a directive changes it: MIPS `.set`, or AArch64 `.arch`, `.cpu`, and `.arch_extension`. AArch64 levels and CPUs take `+FEATURE` and `+noFEATURE`, as `-march=armv8-a+crc`. |
| `-mabi=NAME`, `-32`, `-64` | The ABI, which fixes the ELF class and ABI flags: `-mabi=32` and `-32` select o32, `-mabi=64` and `-64` n64 (also switching the triple to `mips64`), `-mabi=eabi` EABI32. An ABI without a fixed address width, such as `x64`, takes the ELF class of the triple. |
| `-EB`, `-EL` | Big- or little-endian output. |
| `-mFEATURE`, `-mno-FEATURE`, `-mnan=2008\|legacy` | Target features: for MIPS, such as `-msoft-float`, `-msingle-float`, `-mfp32`, `-mfpxx`, and `-mfp64`, which set the floating-point ABI that `.MIPS.abiflags` records, and the errata workarounds `-mfix-r5900` and `-mfix-loongson3-llsc`, which the `-march` CPU may enable ([targets.md](targets.md#mips)); for AArch64, the extensions whose instructions are accepted, such as `-mlse` and `-mno-fp`. |
| `-mgp32`, `-mgp64` | MIPS: the width of the general registers that `.MIPS.abiflags` records and the macros assume, as `.module gp=32` or `gp=64` sets it; by default the narrower of the ISA's and the ABI's registers, 32 bits for o32. |
| `-KPIC`, `-call_shared`, `-mabicalls`, `-call_nonpic`, `-non_shared` | MIPS PIC modes, of which the last applies: SVR4 PIC code as after `.abicalls` (the first three), abicalls code without PIC as after `.abicalls` and `.option pic0`, or neither (the default). With `-mno-shared`, `.cpload` takes `$gp` from `__gnu_local_gp`. |
| `-O0`, `-O1`, `-O2` | MIPS `.set reorder` code: keep every hazard `nop` the CPU might need, keep only the needed ones, or also fill delay slots (the default; `-O` is `-O1`). |
| `-I DIR` | A further directory to search for `.include` and `.incbin` files. |
| `--fatal-warnings`, `-W` | Treat warnings as errors, or suppress them. |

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
laid out by a GNU ld script or an image script. An image script can also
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

**AMD64 COFF input.** A static final link accepts ordinary AMD64 COFF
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

**Windows executables.** AMD64 COFF input selects the `i386pep` emulation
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

**ELF thread-local storage.** With `-fPIC`, thread-local objects use
initial-exec, which needs no call. A shared library then needs static TLS
space from the loader, which glibc reserves for libraries loaded at startup
and, in a small amount, for `dlopen`. On x86-64 and AArch64 without `-fPIC`,
including with `-fPIE`, definitions use local-exec and declarations of
objects defined elsewhere use initial-exec.
An explicit `[[tls_model("global-dynamic")]]` or `local-dynamic` uses the
TLS descriptors of x86-64 and AArch64, whose resolver the dynamic loader
supplies; the compiler never selects them by itself, and MIPS and PowerPC support
only local-exec and initial-exec. A supported explicit `[[tls_model("...")]]` selection takes
precedence. Local-exec TLS requires an executable. For an explicit
local-dynamic access, provide a definition in the group or declare the
symbol with non-default visibility.

| Option | Selects |
| --- | --- |
| `-o FILE` | Write the executable, usually ELF. A single top-level image with a format definition selects that format. The default file is `a.out` unless named outputs are given. An output script without an image layout requires named outputs. |
| `-o NAME=FILE` | Write the named image, output block or link scope. Repeat for several files. |
| `--dependency-file=FILE` | Write a make rule to FILE: the files that the link writes with `-o` depend on every file that it read, such as inputs, scripts and the headers they include, models, profiles and cache maps. Each of these also gets an empty rule, so that make does not stop when one disappears. |
| `NAME=FILE` | Read FILE in compilation group NAME when it has no `.cross.groups` table. |
| `-D NAME[=VALUE]`, `-DNAME[=VALUE]` | Define a script preprocessor macro, with value 1 when omitted. |
| `-U NAME`, `-UNAME` | Remove a script preprocessor macro. `-D` and `-U` apply in command-line order. |
| `-I DIR`, `-IDIR`, `--include-path=DIR` | Search DIR for script preprocessor `#include` files. |
| `-T FILE`, `--script=FILE` | The linker script. Files its `INPUT` and `GROUP` commands name are linked where `-T` stands among the inputs. |
| `-e SYMBOL`, `--entry=SYMBOL` | The entry point, a symbol or an address. The Windows layout defaults to `mainCRTStartup`. Otherwise use `ENTRY` in the script, then `_start`, then the start of `.text` (with a warning). |
| `-L DIR`, `-l NAME` | Search each `-L` and `SEARCH_DIR` directory for `libNAME.so` on x86-64 and AArch64, then `libNAME.a`. `-l:NAME` searches for the exact file name. |
| `-Bstatic`, `-static`, `-Bdynamic` | Select archive-only linking or allow shared inputs for the following files and libraries. |
| `--as-needed`, `--no-as-needed` | Record a following shared input when it satisfies a strong undefined reference from an object seen so far or from a retained shared library that needs the dependency. By default record each shared input in `DT_NEEDED`. |
| `--copy-dt-needed-entries`, `--no-copy-dt-needed-entries` | Allow following shared inputs to supply regular-object symbols through their dependencies. Record indirect providers of strong references in `DT_NEEDED`. The default searches direct shared inputs for regular-object symbols. |
| `--allow-shlib-undefined`, `--no-allow-shlib-undefined` | Allow or diagnose unresolved strong references from input shared libraries. Shared outputs allow them by default. Executables diagnose them. |
| `-R FILE`, `--just-symbols=FILE` | The addresses of the global symbols that the ELF file FILE defines, without its contents. Under `--gc-sections`, a live relocation preserves the bindings of imports from the same source section. Other section-defined imports become local absolute symbols unless named as entry or required by `-u` or `EXTERN`. |
| `-b binary`, `--format=binary` | Read the following inputs as raw data, each as a writable `.data` section with the symbols `_binary_NAME_start`, `_binary_NAME_end`, and `_binary_NAME_size`, where NAME is the path as written with each character other than a letter or digit replaced by `_`. `-b elf32-bigmips` (any ELF format) or `--format=default` ends raw input. |
| `-u SYMBOL` | Require SYMBOL, linking an archive member that defines it. |
| `--defsym SYMBOL=EXPRESSION` | Define SYMBOL with a script expression. |
| `-Ttext=ADDRESS`, `-Tdata=ADDRESS`, `-Tbss=ADDRESS`, `--section-start=NAME=ADDRESS` | Place an output section at ADDRESS, read as hexadecimal. |
| `-r`, `--relocatable` | Write a relocatable object instead of an executable. |
| `-pie`, `--pie`, `-no-pie`, `--no-pie` | Write a position-independent executable, or (the default) an executable for its link addresses. |
| `-shared`, `--shared` | Write an x86-64 or AArch64 ELF shared library from PIC objects. |
| `-soname NAME`, `--soname=NAME` | Record the shared library's name in `DT_SONAME`. |
| `--version-script=FILE` | Assign exported symbols to version nodes and select global or local visibility with `global:` and `local:` patterns. Supports wildcards, quoted literals, named nodes with inheritance, and a single anonymous node. Patterns match link names directly. `extern "C++"` blocks require demangling and are unsupported. |
| `--dynamic-linker=PATH`, `--no-dynamic-linker` | Set or omit the interpreter of a dynamically linked executable. The defaults are `/lib64/ld-linux-x86-64.so.2` for x86-64 and `/lib/ld-linux-aarch64.so.1` for AArch64. |
| `-rpath PATH` | Add PATH to the runtime library search path and the link-time search for indirect shared libraries. Accepts colon-separated paths and can be repeated. |
| `--sysroot=DIR` | Use DIR as the target root for indirect shared libraries. In `-L`, `SEARCH_DIR` and `-rpath-link`, start a search directory with `=` or `$SYSROOT` to look under DIR. |
| `-rpath-link PATH` | Search PATH first for indirect shared libraries at link time. Accepts colon-separated paths and can be repeated. |
| `--enable-new-dtags`, `--disable-new-dtags` | Record runtime search paths as `DT_RUNPATH` (the default) or `DT_RPATH`. |
| `-z now`, `-z lazy` | Resolve dynamic PLT entries at startup or on first call (the default). |
| `-d`, `-dc`, `-dp` | Allocate common symbols with `-r` too. |
| `--gc-sections`, `--print-gc-sections` | Remove the sections that nothing reaches, and report each one removed. With `-r`, `-e` or `-u` must name a defined symbol, or `--gc-keep-exported` must be given. |
| `--gc-keep-exported` | Keep the sections that define global symbols of default or protected visibility. |
| `--eh-frame-hdr`, `--no-eh-frame-hdr` | Write, or do not write (the default), an `.eh_frame_hdr` search table and its `PT_GNU_EH_FRAME` header. |
| `-Map FILE`, `-M`, `-Map NAME=FILE` | Write a link map to FILE, to standard output, or to FILE for link scope NAME. It lists input patterns and script assignment expressions with the final symbol values. |
| `--print-export-list=FILE` | Write the whole-program export list to FILE. |
| `-m EMULATION`, `--oformat=FORMAT`, `-EB`, `-EL` | Select the output explicitly. Windows uses `i386pep`. ELF uses the emulations `elf32btsmip`, `elf32ltsmip`, `elf32ebmip`, `elf32elmip`, `elf64btsmip`, `elf64ltsmip`, `aarch64linux`, `aarch64elf`, `elf32ppclinux`, `elf32ppc`, `elf32ppcsim`, `elf32ppceabi`, and `elf_x86_64`, or the formats `elf32-bigmips`, `elf32-littlemips`, `elf32-tradbigmips`, `elf32-tradlittlemips`, their `elf64-` counterparts, `elf64-littleaarch64`, `elf32-powerpc`, and `elf64-x86-64`. |
| `--oformat=binary`, `--oformat binary` | Write the final link as a raw image to the ordinary output file. The first byte is at the lowest load address of a nonempty, allocated section with loadable contents. Gaps read as zero. `NOLOAD`, `NOBITS`, and nonallocated sections contribute no bytes. |
| `--oformat=rpx` | Write a [Wii U executable](#rpx-output) with the embedded `model/rpx.ld` layout. |
| `--oformat=dol` | Write a [GameCube or Wii](targets.md#gamecube-and-wii) executable with the embedded `model/dol.ld` layout. A `-T` layout can supply its own `image` with `[[format(dol)]]`. |
| `-z relro`, `-z norelro` | Emit or disable the GNU RELRO segment for protected data. Dynamic links enable it by default. The last option wins. |
| `-z max-page-size=SIZE` | The alignment of loadable segments in the file: by default 4 KiB on x86-64, 64 KiB on AArch64 and PowerPC, and on MIPS 64 KiB for ELF64, the `ts` emulations and `trad` formats, otherwise 4 KiB. |
| `-z dead-reloc-in-nonalloc=GLOB=VALUE` | Store the low-order bytes of VALUE, a non-negative integer, in place of each address of removed code in the nonallocated input sections whose names match the wildcard GLOB; see **Debugging data of removed code**. When several of these options match a section, the last one wins. |
| `-s`, `--strip-all` | Omit the symbol table. |
| `--fatal-warnings` | Treat warnings as errors. |
| `--start-group`, `--end-group` | Accepted; archives are searched in any order. |
| `-nostdlib` | Omit native system directories from the search for indirect shared libraries. |
| `--sample-profile=FILE` | Order hot code by the line or probe sample profile FILE ([Linking](#linking), code order). |
| `--dump-sample-probes ELF` | Print the versioned probe map of one linked ELF image to standard output. Give this command the linked resident image or overlay ELF. |
| `--print-sample-profile ELF --sample-counts=FILE[,images=NAME:...]` | Print the [probe sample profile](#probe-sample-text) that execution counts of ELF give. Repeat `--sample-counts` for each run. |
| `-march=CPU`, `--model=FILE` | The CPU whose instruction cache the order follows: a `cpu` model entry of the inputs' architecture, spelled as for `cc`, from the shipped models or a model file of your own. |
| `--temporal-profile=FILE` | Order hot code using the measured reuse between functions or pieces of functions. See [Linking](#linking). |
| `--print-cache-map=FILE` | Write the place of every input section to FILE. See cache placement under [Linking](#linking). |
| `--cache-map=FILE` | Give the input sections the places in FILE. With `--cache-trace`, FILE is the map of the captured image. |
| `--cache-trace=FORMAT:FILE[,images=NAME:...]` | Place code and data to avoid the cache misses of a `line` or `run` capture. Repeat it for each capture. Without `--cache-map`, the captured image is the one that this link writes without captures. |
| `--cache-trace-slack=BYTES` | Let each reordered input description grow by up to BYTES. Zero keeps its size. |
| `--verbose` | Report the cache misses of each capture before and after placement. |
| `--profile-link=NAME` | Apply profile, order and cache map options to the named image link scope. Required with cache maps in a script with link scopes. |
| `--print-section-order=FILE` | Write the order to FILE as input section descriptions with a comment giving the cache interference score when cache facts are available. |
| `--section-order-seed=FILE` | Preserve slots from a previous stable or ordinary order fragment. Omit to compute a fresh order. |
| `--section-order-slack=BYTES` | Reserve this many bytes after each newly placed hot cluster. The default is zero. |
| `--section-order-reserve=BYTES` | Reserve space before each fresh ordered range and record its absolute start. The default is 64 bytes. |
| `--section-order-padding=BYTES` | Limit discretionary growth per seeded range when cache facts are available. |
| `--section-order-range-conflicts`, `--no-section-order-range-conflicts` | Weigh cache interference across the linked image against the space used to shift displaced seeded ranges. Off by default. |
| `--section-order-report=FILE` | Write stable order changes and padding totals to FILE. |

**Whole-program exports.** `--print-export-list=FILE` writes one ELF link
name per line, sorted and without duplicates, after a successful link.
It lists global and weak definitions resolved to Cross objects marked by
`-fmark-cross-object` when an unmarked object or an extracted unmarked
archive member refers to them. Undefined global and weak names recorded in
`-R` inputs also count. The link's entry, `EXTERN`, `-u`, and symbols
named in linker-script expressions or by `PROVIDE` count as outside uses.
The scan precedes section garbage collection and leaves the link unchanged.
For references from a separate image that no input records, add those
names with `EXTERN` or `-u`.

**Code order.** `--sample-profile=FILE` reads a sample profile in the
format of `-fprofile-sample-use` ([Sample profiles](#sample-profiles)) and
orders the code of each input section description whose sections include two
or more that ran, as lld's `--call-graph-profile-sort` does but for the
cache: the description's ordered sections come first, then its others in
input order. For a line profile, an input section's counts are those of the functions
(`STT_FUNC` symbols) it defines, by link name, so code needs a section per
function (`cc -ffunction-sections`); a cold part `NAME.cold` has no counts of
its own unless the profile has a record of that name. The profile should
cover all code that runs: a section without samples counts as code that never
ran.

For a probe profile, a managed function supplies totals, entry counts and
direct call-target observations when a relocatable object descriptor agrees
with its ID and checksum. `ld` reports stale descriptors. Unknown sections
are left out of the cache gap-fill candidates. The link uses compiler
block-range estimates only when the object records the same probe input
signature. Capture PCs belong to their linked capture ELF and are joined
with execution counts before producing the sample text.

- Calls: the profile's call targets count the calls between functions,
  indirect ones included. The calls of a function that its callers' call
  targets do not account for (its `HEAD` samples less those) go to the
  sections that refer to it by a relocation, in proportion to their samples.
- Clustering: call-chain clustering (C3, as in lld). Densest section first
  (samples per byte), a section goes after the cluster of the caller that
  calls it most, when that caller makes more than a tenth of its calls, the
  joined cluster is no larger than the instruction cache (1 MiB without one),
  and it keeps more than an eighth of the caller cluster's density. Clusters
  follow densest first.
- Placement: `-march=CPU` gives the CPU's level-1 instruction cache, or its
  level-1 unified cache, with its sets, ways, and line size. Each cluster,
  densest first, goes at the number of lines past the previous one, below one
  way's worth, at which it interferes least with the code already in the
  sets it takes, the smallest of equal ones. Code of the same output section
  outside the description that ran counts as already there. Code that never
  ran from the description fills the gap in descending size, taking sections
  that fit after alignment. The cluster follows the fillers with ordinary
  alignment. Set conflicts
  occur when the number of lines exceeds the ways. The model weighs calls
  between the sections, including observed paths up to four calls deep, and
  co-activity among callees of a common ancestor. The path weight accounts
  for the share of intermediate calls made under that ancestor and
  decreases with each additional hop. Samples per line bound the call
  weight and account for interference the call graph leaves unexplained.
  When an object includes block counts, the linker distributes the
  section's samples across cache lines in proportion to its blocks'
  execution counts and their bytes in each line. It keeps a small uniform
  share for paths missed by the compiler profile. Sections without usable
  counts use uniform weights.
  The linker tries several shifts of the first cluster with the available
  gap fillers and keeps the complete order with the lowest modeled
  interference score. Without cache facts, the order follows the clusters.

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

**Temporal profiles.** Pass `--temporal-profile=FILE` to use measured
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

**Cache placement.** `ld` can place code and data so that what runs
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

**Stable code order.** Pass any of `--section-order-seed`,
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

`--section-order-slack=BYTES` reserves that many bytes after each hot
cluster when it is first placed. With both slack and reserve set to
zero, a fresh order records the placement of a profile link with an
empty INCLUDE. A seed keeps its existing reserves.
Fitting sections retain their offsets except for a profile update,
growth repair or the range conflict check on shrinkage described below.
Shrinkage and removal free space.
An unmatched section inherits an old slot when its bytes and relocation
fingerprint match a single removed section and the match is unique in
both directions.
A profile update can make an existing section eligible to move when
another cluster has a free slot and accounts for at least 60% of the
section's recorded call weight, and the home cluster's share falls by at
least 20 percentage points from the seed.

With cache facts, new, outgrown, and profile-moved sections try the
aligned start and line shifts of each gap and of an append at the end
of the range. The linker combines interference with sections already placed
and the cost of extending the range. Interference uses the temporal
reuse, sample heat, and call-path costs of fresh placement. On a
direct-mapped cache, when the incoming section has at least a quarter
of the hottest linked section's heat, the search charges four times
the measured reuse with sections placed earlier from the same queue.
This gives extra weight to conflicts between two moving bodies whose
hot lines may both have shifted within their profile pieces.

With a temporal profile and a direct-mapped cache, a returning section
with zero heat still uses its first fitting gap. If it is at least two
lines long and fits at both ends without overlap, the linker chooses
the end that would evict less line heat from sections at or above the
same quarter-peak threshold. A tie keeps the aligned front.

The price of one cache way's worth of bytes is the hottest linked
section's average heat per cache line. Each additional slot estimated
to move in a following seeded range of the same output section costs
one line at that price. The estimate uses the seed's recorded starts
and capacities.
Equal costs favor existing space, the home cluster
for growth or the preferred cluster for a profile move, then descending
call weight and cluster order. An outgrown section can also keep its
offset by moving an overlapping suffix by whole cache-way periods
within its cluster. If the best append would advance a following range
with a recorded absolute start, the linker also tries keeping the old
offset by moving consecutive overlapping slots the smallest aligned
distance. The score includes interference, any additional range extent,
and one cache line's byte price for each retained slot this trial moves,
as well as the charge for displacing later ranges. Any extension past
the range end must fit the remaining padding budget. The linker can use
the new cluster's remaining space for subsequent sections in the same link.

An append can use the range's trailing slack before extending its end.
The linker prices the extension beyond the old end.
On a direct-mapped cache, an outgrown section may require an append
that displaces a later absolute start even at minimum alignment. If the
linker stretched relative profile pieces to fit a larger function, the
predicted best line shift is uncertain. After choosing the append, it
reduces the extra padding by up to half the growth, rounded down to
whole search steps. Growth is limited to the smaller of the section's
increase over its seed and the largest projected function increase in
the section. Subsequent sections see the actual placement.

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

Without cache facts, an outgrown section tries its home cluster first.
New and outgrown sections otherwise use the first aligned gap in
descending call weight to placed sections, breaking ties by cluster
order. They append a cluster if no gap fits. Profile-moved sections use
the first gap in the preferred cluster.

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

Each step beyond the minimum aligned start costs the same per byte as
an append. If the shift advances a later range in the same output
section past a start it could still keep, each of that range's seed
slots costs one additional cache line. The linker counts this charge
once, even if several shifts advance the same range. It takes a larger
shift only when the reduction in interference exceeds the extra cost.

When appending an outgrown section displaces a later range, the linker
compares the append with fitting gaps and growth repairs. It can also
place the section at the end of the last seeded range in the same output
section across adjacent descriptions with matching `KEEP` semantics.
The new seed records the original description of a section moved this
way. Either setting of the option honors that record on subsequent links.

With a temporal profile and a direct-mapped cache, this option also
checks sections that shrank in place and have measured reuse with other
sections. In layout order, the linker tries aligned line shifts forward
within the unoccupied part of each section's old slot, up to one cache
period. It keeps the smallest shift that minimizes whole-link interference,
including zero. These shifts leave neighboring slots and range ends
in place and consume no padding budget.

The comparison uses the change in interference across the whole link,
including lines of code outside ordered ranges. A pair contributes once
using the reuse observed in both directions. Mutually exclusive members
of an `OVERLAY` do not compete. The linker uses sample heat and call
paths where temporal pieces lack coverage. Equal total costs favor the
lower space charge. On a direct-mapped cache, a remaining tie between
placements favors less measured heat exposed to code missing from
the profile. Only the selected link contributes when using
`--profile-link`. A fresh order is unaffected.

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

**Symbols.** Repeated strong definitions of an absolute symbol are accepted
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

**Image scripts.** Scripts pass through the in-process Cross preprocessor,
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

**Containers and record outputs.** An `output NAME { ... }` block assembles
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

**Format definitions.** Use a format when several images share a file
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

**Section, fixup and relocation records.** Declare these tables at top level before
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

**Generated sections and groups.** A loadable section can mix output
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

**Sorted entries.** Use `[[sort_entries(SIZE, KEY)]]` on a loadable output
section to sort its relocated bytes as fixed-size entries. For example,
`[[sort_entries(12, read32(0))]] ranges { *(.ranges) };` sorts 12-byte
records by their first 32-bit field. SIZE must be positive and divide the
section size. Keys compare as unsigned integers. Equal keys keep their
original order. In KEY, `.` is the entry's original run address and
`read16(OFFSET)`, `read32(OFFSET)` and `read64(OFFSET)` read a field at
a byte offset within the entry, in target byte order. A read or fixup
cannot cross an entry boundary. A PC-relative relocation in a sorted
section is an error. Fixup addresses follow their entries.

**Link scopes.** `link NAME ("layout.ld");` links the `NAME=FILE` inputs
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

**GNU linker scripts.** The accepted commands are `SECTIONS`, `MEMORY` (with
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

**Layout.** Addresses, load addresses, empty sections, and the location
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

**Segments.** Without `PHDRS`, allocated sections share a loadable segment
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

**Static position-independent executables.** With `-pie` and static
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

**Dynamic linking on x86-64 and AArch64.** Supply shared libraries by path, by `-l`, or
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

**x86-64 indirect functions.** A call or function pointer to a defined
`STT_GNU_IFUNC` uses a callable PLT entry backed by a writable GOT slot.
Each `R_X86_64_IRELATIVE` record names the slot and gives the resolver
address as its addend. Startup calls the resolver and stores its return
value in the slot before the program calls the function. The default
static executable script supplies `__rela_iplt_start` and `__rela_iplt_end`
when referenced. Static PIE exposes the records through `DT_JMPREL`.

**Compressed debug sections.** For `SHF_COMPRESSED` input, `ld` expands
`ELFCOMPRESS_ZLIB` and `ELFCOMPRESS_ZSTD` sections to their original size
and alignment before applying relocations. Both final and partial links
write them uncompressed. Zstandard frames use dictionary-free compression.

**Debugging data of removed code.** In a final ELF link, an absolute or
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

**Unwind tables.** The input sections of the `.eh_frame` output section are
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

**MIPS.** `ld` applies `R_MIPS_16`, `_32`, `_64`, `_26`, `_HI16`, `_LO16`,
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

**PowerPC.** `ld` applies `R_PPC_ADDR32`, `ADDR16` with its `_LO`, `_HI`, and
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

**AArch64.** `ld` applies `R_AARCH64_ABS64`, `ABS32`, `ABS16`, `PREL64`,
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

**Other rules.** Relocation-free `SHF_MERGE` sections of one output section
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
| `--print-targets` | Compiled-in architectures and their triples. |
| `--print-profiles`, `--print-abis` (`-mabi=help`), `--print-manglings`, `--print-optimizations`, `--print-models` | Model entries. |
| `--print-model-entry=KIND:NAME` | Write the resolved entry as reloadable model source. Select its architecture with `-target`. Repeat to print several entries in order. |
| `--print-cpus` | The target's CPU entries with their parents, features, issue widths, and function alignments where one is set. |
| `--print-costs` | The latency, issue cost, and availability of each of the target's instructions for `-march` and `-mtune`: a `cpu: NAME  tune: NAME  issue_width: N` line, then one `INSTRUCTION  latency: N  issue: N  available: yes` (or `no`) line per instruction. |
| `--print-data-bases` | The `data_base` entries: one `NAME  base: REGISTER  sections: LIST  max_size: N  kinds: LIST  source: FILE:LINE` line each. |
| `--print-init-tables` | The `init_table` entries: one `NAME  section: SECTION  priority_section: PREFIX  abi: ABI  source: FILE:LINE` line each, without the parts an entry does not set and with ` (inverted)` after an inverted prefix. |
| `--print-options[=all\|optimization\|common\|target\|warning]` | Options, values, and origins. |
| `--print-keywords`, `--print-builtins`, `--print-attributes` | The language surface. |
| `--print-features` | Language features and the enabled or disabled state of each target extension and CPU fact. Query a listed name with `$::has_feature($::feature::NAME)`. CPU facts come from the resolved `-march` CPU, including its inherited features. |
| `--print-registers` | Target register names. |
| `--print-instructions` | The machine-instruction built-ins with their feature gates and whether they are privileged or volatile, then, for a target whose instruction table models give, each instruction form: `MNEMONIC OPERANDS  [FEATURES]` (the features of which the form needs one, then `!NAME` for each it excludes), `alias of NAME` or `macro` where it is one, its built-in or `no built-in (REASON)`, and `source: FILE:LINE`. |

### Machine IR

`--print-machine-after=NAME[,NAME...]`, like LLVM's `-print-after`, goes with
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
