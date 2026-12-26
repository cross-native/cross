# Targets

`cc --print-targets` lists the architectures compiled into a `cc` build and
`cc --print-profiles` the shipped profiles. Select a target with
`-target TRIPLE`, or a whole configuration with `-mprofile=NAME`; see
[invoke.md](invoke.md). `--print-abis`, `--print-options=target`,
`--print-features`, `--print-instructions`, and `--print-registers` describe
the selected target. The model files that define ABIs, manglings, option
presets, and profiles are described in [models.md](models.md).

A function whose body emits no instruction, such as one that only reaches
`$::unreachable()`, contains one trapping instruction: `ud2` on x86-64,
`break 7` on MIPS, and `brk #1000` on AArch64.

None of the shipped targets registers an `interrupt` ABI or passes scalable
vectors by value. The compiler diagnoses these interfaces on declarations
as well as definitions.

Machine instruction calls have type `void`. Instructions that produce
values write them to output operands. Using the call itself as a number
or an operand of a comparison is an error.

## Object formats

The triple selects the object format: `windows` or `mingw` triples produce
COFF, `darwin` or `apple` triples Mach-O, and others ELF. Symbol attributes
map to each format as follows:

| Attribute | ELF | COFF | Mach-O |
| --- | --- | --- | --- |
| `[[weak]]` definition | Yes | Weak external | Weak definition |
| `[[visibility("hidden")]]` | Yes | Error | Private external |
| `[[visibility("protected")]]`, `("internal")` | Yes | Error | Error |
| `[[alias("name")]]` | Yes | Yes | Yes, but not with `[[weak]]` |
| `[[weakref("name")]]` | Yes | Yes | Yes |
| `[[retain]]` | `SHF_GNU_RETAIN` | Linker include directive | `no_dead_strip` |

A `[[section]]` section takes the type that its name has in the object
format: on ELF, `.init_array`, `.fini_array`, and `.preinit_array`, also
followed by `.` and a suffix, are SHT_INIT_ARRAY, SHT_FINI_ARRAY, and
SHT_PREINIT_ARRAY sections, as GNU `as` makes them.

The shipped profiles name these initializer tables for `[[constructor]]` and
`[[destructor]]` ([models.md](models.md#initializer-table-entries)), where
`NNNNN` is a priority `P` as five digits:

| Profile | Constructors | Destructors | ABI |
| --- | --- | --- | --- |
| `x86_64-elf` (ELF) | `.init_array`, `.init_array.NNNNN` | `.fini_array`, `.fini_array.NNNNN` | `sysv_abi` |
| `x86_64-windows` (COFF) | `.CRT$XCU`, `.CRT$XCTNNNNN` | `.dtors`, `.dtors.NNNNN` of 65535 - `P` | `ms_abi` |
| `x86_64-darwin` (Mach-O) | `__DATA,__mod_init_func` | `__DATA,__mod_term_func` | `sysv_abi` |
| MIPS profiles (ELF) | `.init_array`, `.init_array.NNNNN` | `.fini_array`, `.fini_array.NNNNN` | the compilation's |
| AArch64 profiles (ELF) | `.init_array`, `.init_array.NNNNN` | `.fini_array`, `.fini_array.NNNNN` | `aapcs64` |

On x86-64 the table points directly to a function when the table's call
satisfies the function's stack requirements and the function preserves
the registers required at the table boundary. Other interfaces use an adapter.

glibc and other ELF C runtimes call `.init_array` before `main` and
`.fini_array` at exit. MinGW-w64's startup code calls the `.CRT$XC*`
entries before `main`, and the exit handler that its `__main` registers
calls `.dtors`; dyld calls the Mach-O sections. GNU `ld`'s default scripts
order the prioritized sections of each table by priority. On bare metal,
the program's startup code walks the ELF arrays, for example between symbols
that its linker script defines, and calls each entry with the compilation's
ABI. Mach-O tables have no priorities.

An alias must name a compatible definition in the same compilation. An
instance of a `global` generic goes to a COMDAT group keyed by its link name
on ELF and COFF, and is a weak definition on Mach-O, so the linker keeps one
copy. `[[hot]]` and `[[cold]]` functions go to separate text sections.
`[[used]]` forces emission. `[[no_stack_protector]]` is accepted; Cross
generates no stack-protector instrumentation. `[[no_sanitize("bounds")]]`
removes the `-fbounds-trap` checks from a function; other names are accepted
and have no effect.

Output follows definition order. Each source unit, in command-line order,
contributes its functions, `[[naked]]` ones included, in definition order
with its generic instances after them and each copy that `-fipa-cp-clone`
specializes right after the function it copies, and then its objects. A
function's jump tables and the constants it loads from memory follow it in
read-only data: in `.rodata` (COFF `.rdata`, Mach-O `__TEXT,__const`), where
the functions of one source unit share one copy of each constant, or, when the
function has a section of its own named after its link name `NAME`
(`-ffunction-sections`, `[[hot]]`, `[[cold]]`, `[[retain]]`, or a `global`
generic instance), in `.rodata.NAME` (COFF `.rdata$NAME`), which joins an
instance's COMDAT group and holds the function's own copy of each constant.
On Mach-O, a global generic instance's jump tables follow its code within
the same weak definition's atom and are marked as 32-bit jump-table data.
The cold part of a function that `-freorder-blocks-and-partition` splits is
the local function `NAME.cold`, typed and sized like a function, in
`.text.unlikely.NAME` when the function has a section of its own and in
`.text.unlikely` otherwise, as GCC names them; it has its own unwind entry,
and the function's debugging information covers both parts. A linker script
that collects `.text.*` input sections places it; one that lists hot
functions by name keeps cold parts together, away from them, with
`*(.text.unlikely .text.unlikely.*)`, as GNU `ld`'s default script does.
A `const` object whose value holds addresses goes, in position-independent
ELF output (`-fpic`, `-fpie`), to the writable `.data.rel.ro`
(`.data.rel.ro.NAME` with `-fdata-sections`) instead of `.rodata`, as GCC
places it: the loader relocates it before the linker's RELRO segment makes it
read-only.

Mach-O output spells every link name with the leading underscore of C symbols
on that format, so `[[link_name("write")]]` refers to the C function `write`
(object-file symbol `_write`) and a definition of `app::run` defines
`_app::run`. ELF and COFF use link names unchanged. On Mach-O a `global label` is
an alternate entry in its function's atom. Compiler-generated local labels
use the Mach-O temporary prefix `L`.

Assembly output quotes a link name that contains characters other than
letters, digits, `_`, `.`, and `$`, such as the `::` in `"app::run"`. GNU `as`
accepts quoted symbol names from version 2.26. Linker scripts and debuggers
need the same quoting, for example `ENTRY("app::run")` in a GNU `ld` script.

`-funwind-tables` and `-fasynchronous-unwind-tables` use the profile's
`unwind` entry unless you select one with `-funwind-format=NAME`. The shipped
`cfi` entry emits DWARF CFI on ELF and Mach-O. The shipped `seh` entry emits
Win64 unwind codes on COFF. Neither option links an unwinder.
`-funwind-model=platform` keeps incoming frame state intact for a platform
unwinder even without tables. With `-funwind-model=none` and no tables,
`-felide-noreturn-saves` allows x86-64, MIPS and AArch64 to omit the save of
each preserved register changed only on paths that cannot return. The same
rule covers the incoming link register on MIPS and AArch64. Required frame
records and call alignment still apply.

For a stack walker of your own, define an [unwind entry](models.md#unwind-entries)
with `format = records`. Use `granularity = range` for asynchronous tables.
The default `function` granularity describes the frame at calls. Each hot
or cold part has its own rows. Naked functions have none. On ELF the rows
use `SHF_LINK_ORDER` to follow the code under `--gc-sections`. On COFF they
belong to an associative COMDAT and on Mach-O to a `live_support` section.

Use target register names in the lists. For example, the return address
has a stack home at CFA minus 8 on entry to an x86-64 function. On MIPS and
AArch64 it starts in `ra` and `x30`, respectively. Include that register in
`registers` if the function saves it and `all_saves` is true. Use `absent` on
`ra_offset` for a row where the address is still in its register. A save
order can constrain MIPS stack slots, x86-64 pushes and AArch64 register
pairs. A fixed frame record or the transfer widths can make the requested
order or stride impossible. The compiler diagnoses such a function.

`-g` adds DWARF 5 debugging information ([invoke.md](invoke.md#debugging-information))
in all three formats. ELF and COFF objects describe frames in `.debug_frame`,
beside the SEH records of COFF unwind tables. Mach-O objects describe frames in
`__DWARF,__debug_frame`. With the `cfi` unwind entry they also carry
`__TEXT,__eh_frame`. On x86-64 the Mach-O frame rows locate the incoming
`r10` and `r11` while a static stack probe borrows them and follow the
stack adjustment back to the caller's CFA at the return. A shrink-wrapped
function has its entry unwind rules on paths that skip the prologue and
its frame rules where the stack and saved registers have changed.

On MIPS, AArch64 and x86-64, variable location lists follow recoverable
register values and frame homes across machine blocks. On ELF and COFF,
direct call sites can describe register arguments for entry-value recovery,
including arguments split across registers. MIPS call-site return addresses
account for the delay slot on targets that have one.

The current targets register numeric address space 0. They also support
named address spaces from the loaded models, including `flat32`. A
nonzero numeric address space requires a corresponding target entry.

A declaration of a naked function must agree with the definition's ABI and
endpoint registers. For a `[[noreturn]]` function the declaration may omit or
change the definition's clobber list, whether or not it specifies `naked`.
Each list must still name valid resources. Only changes observable on return
contribute to inferred register clobbers and tail-call preservation checks.

In a naked function, `goto F;` jumps to a named function's entry with the
current machine state. The direct branch is `jmp` on x86-64, `j` on MIPS,
and `b` on AArch64.

On x86-64 and MIPS, a naked function can jump to a global label of another
naked function with matching parameter and result endpoints and stack cleanup. The target's
clobbers must fit the source contract. A register-held label can also name
an alternate entry. The jump preserves the return address. A global label is
an entry of its function: code after it does not reuse a value computed before
it.

A `label` is a code address with the size and alignment of a pointer.
`(uptr)` converts it to that address; in a static initializer the conversion is
a relocation against the label, like `(uptr)&function`.

A pointer converts only to an integer at least as wide as `uptr`. An integer
narrower than an address converts to an object pointer by its signedness, so
`(u8 *)(i8)-1` is the last address. A constant wider than an address must be
an address in range, `0` through the largest address; otherwise the conversion
is an error. At run time a wider integer keeps its low address bits.

An object of several compilation groups ([invoke.md](invoke.md#compilation-groups))
has a section `.cross.groups` that lists the sections of each named group. It
is `SHT_PROGBITS` with only `SHF_EXCLUDE` set, so linkers that do not read it
drop it, aligned to the address size, and in the object's byte order:

| Part | Contents |
| --- | --- |
| Header | `u32` version 1, `u32` count of named groups, `u32` count of entries, `u32` offset of the names from the section start. |
| Groups | One `u32` per group: the offset of its name within the names. |
| Entries | Each aligned to the address size: a `u32` group index, padding to the address size, and an address-sized word with the target's absolute relocation (`R_X86_64_64`, `R_MIPS_32` or `R_MIPS_64`, `R_AARCH64_ABS64`) against a symbol at offset 0 of one section of that group. |
| Names | Each group's name, ended by a zero byte. |

For unlisted assembler-generated `.eh_frame` and MIPS `.pdr` records, the
linker uses the group of the code identified by each record's initial-PC
relocation. Other unlisted sections belong to the default group.

With `cc -fmark-cross-object`, ELF output has an empty
`.cross.compiled` section of type `SHT_PROGBITS` with only `SHF_EXCLUDE`
set. The assembly from `cc -S` carries the same marker directive. The
section identifies an original compiler output to
`ld --print-export-list` and is excluded from the linked image.

An ELF object compiled with a sample profile can carry block counts in
`.debug_cross_block_profile`. The section is non-allocated and has
`SHF_EXCLUDE`. It is `SHT_PROGBITS` or, on MIPS, `SHT_MIPS_DWARF`.
Partial links can concatenate records. Final links discard the section.
All fields use the object's byte order.

| Part | Contents |
| --- | --- |
| Record header | `u32` version 1, `u32` number of entries, then an address-sized word with the target's absolute relocation to the start of the code described by the record. |
| Each entry | `u32` byte offset from that start, `u32` byte size, and `u64` execution count. Zero counts are valid. An all-ones count marks an unavailable count. Offsets are in increasing order and the ranges do not overlap. |

Records are aligned to the ELF address size and have no internal or
trailing padding. A split function uses a separate record for each part.

### ELF sample probe map

`cc -fprofile-sample-capture` emits `.debug_cross_probes` in MIPS ELF.
The non-allocated section uses `SHT_PROGBITS` or `SHT_MIPS_DWARF`. Each
address field in a relocatable object has the target's absolute relocation
to a local code label. The final image holds resolved virtual addresses.
Each separately linked ELF contains the map for its own managed functions.

Each record starts on an eight-byte boundary. Integer fields use ELF byte
order. Address fields use the ELF class width.

| Fields in order | Contents |
| --- | --- |
| Six `u32` | Version 2, record size including padding, kind, probe ID, flags, inline depth. |
| ELF address, `u64`, two `u32` | Anchor PC, root CFG checksum, extent in bytes, fingerprint of the block or call. |
| Three NUL-terminated strings | Root symbol, root logical ID, call target logical ID or an empty string. |
| Inline frames, outermost first | `u32` parent call probe, `u64` callee CFG checksum, NUL-terminated callee symbol and logical ID. |
| Padding | Zero bytes to the next eight-byte boundary. |

Kinds 0 and 1 describe the root and its cold part, using probe ID zero
and the extent of that part. Kinds 2, 3 and 4 are block, call and inlined
call anchors with a positive ID and zero extent. Flag bit 0 marks a
path-specific delay-slot anchor. Other flag bits are zero in version 2.
Strings use the token escaping in [Probe sample text](invoke.md#probe-sample-text).
An inlined-call anchor abbreviates the corresponding inline entry for
inspection. Its count is also represented by the inline frame's block
probe 1 when present.

An object compiled with a probe sample profile also carries an excluded
non-allocated `.debug_cross_probe_identity` section. It uses the same
record framing for root and cold descriptors. The third string contains
a decimal signature of the compiler's probe input if the root matched,
or is empty. This section and the estimated block profile are dropped
from final links.

`ld --dump-sample-probes ELF` prints a tab-separated table headed by
`# cross sample probes v2`, followed by the following column names.

```text
root identity checksum path kind probe pc size copy mark target fingerprint
```

`path` is empty at the root. Each frame is
`CALL,SYMBOL,ID,CHECKSUM`, with semicolons between frames. `kind` is
`root`, `cold`, `block`, `call` or `inline-call`. `pc` is hexadecimal
with a `0x` prefix. `size` gives the byte extent for root and cold ranges.
The dump collapses repeated rows for the same logical probe and PC.
`copy` numbers distinct representatives by PC starting at 1, and `mark`
is `anchor` or `slot`. `target` is empty when the map has no direct
callee identity. `fingerprint` is empty for root and cold ranges. Add a
block's to its key in a profile (`ID.FINGERPRINT`), so that its count
survives changes elsewhere in the function.

Join anchors to per-PC execution counts from the same image. Sum the
distinct copies of a probe. Use only the branch's executed slot count
for a `slot` row. Compute root totals over the root and cold ranges and
use the root PC for `HEAD`. Probes without an execution-equivalent anchor
may be absent from the map. Treat missing samples as unknown unless the
capture establishes that those PCs were observable.

## x86-64

For speed, the x86-64 register allocator can write a scalar arithmetic
result directly into the register that receives it at a forward join
when the result and its coalesced operands can share the new register
across their live ranges, including uses of spill scratch registers.
With `-fcombine-addresses`, speed builds keep an address that feeds
a copy or a phi and lives across a call if the index would otherwise
die by the call. This can shorten the live ranges of the base and
index. For a power-of-two stride above eight,
the compiler can adjust a single-use unsigned right shift and mask
before zero extension so the remaining scale fits the memory operand.
With `-frematerialize` and `-fmove-loop-invariants`, the allocator can
recompute a spilled object address on entry to a call-free loop after a
call. It weighs the loop's reads against the cost of forming the address
and checks that the new allocation keeps the address in a register.

With `-frematerialize`, a speed build can restore a frame address or
integer constant after a call with one instruction when its cost is
below that of saving and reloading the register. An integer constant that
is an argument or a result is written to its register directly. With
`-fipa-ra`, a direct caller of a private function can keep values in
integer registers that the function and its callees leave untouched. An
argument that they only read is still in its register after the call, so
with `-fcprop-registers` a later call can use it again without a copy.
Recursive cycles retain their conservative clobbers. The result registers
and declared clobbers remain part of the call interface.

A flag-free 64-bit sum can use `lea` to read an incoming register when
this removes its only copy. With `-fmachine-combine` and
`-fcompare-branch-fusion`, a branch can test a constant mask on a
value already live at the branch. A speed build can also branch on one
variable-indexed bit of a 32- or 64-bit register when the target's
`bt` latency is no greater than the shift and test it replaces.
With `-ffold-memory-operands`, an instruction that alone reads a loaded
value takes it straight from memory, if nothing in between can write
it: integer and floating arithmetic, comparisons, conversions and bit
tests, also on globals, floating constants and reloaded spills. A
floating constant that only stores read becomes their immediate.
An adjacent load, integer operation and store to the same bytes can
become one memory update when the result register is dead. Volatile
and atomic accesses retain their original operations. The size presets
also allow shifts in memory and omit optional function alignment.

With `-fcombine-addresses` as well, up to three accesses at a speed
goal, or one at a size goal, name a global themselves instead of
sharing its address in a register: relative to `rip`, or by its 32-bit
address when they have an index, which takes small-model ELF code at a
fixed address. Such code also compares with and stores the address of a
global as an immediate.

A branch on the equality of two floats takes two jumps, one of them for
unordered operands (`-fcompare-branch-fusion`). At speed goals negation,
`$::fabs` and `$::copysign` read their mask of the sign bit from memory.

With `-ffold-memory-operands`, a branch can compare a spilled condition
with zero in its stack slot. Speed builds can also compare a scalar
directly with a spill slot, test a mask in the slot, and update a spill
slot with integer arithmetic when a later reload or move in the same
block overwrites the whole scratch register before its next read. A branch
comparing a truncated integer with memory can read its low byte or word
in DL or DX when its source occupies RDX. With `-fpeephole2`, a speed
build can reuse the register holding a 32- or 64-bit reload or a 64-bit
spill across operations that preserve the register and private stack
slot, including stores through program pointers.

For small-model ELF code at a fixed address, `-fpeephole2` can load
a symbol address with a 32-bit immediate. Speed builds with
`-ffold-memory-operands` can dispatch a switch with one indexed jump
through a table of eight-byte addresses. Link such objects into a
non-PIE executable (for example with `gcc -no-pie`). For a PIE,
compile with `-fpie`. Its jump tables hold
four-byte offsets relative to the table, as do tables in PIC and
size-optimized code.

With `-fthread-jumps` at speed and `per_site_indirect_prediction` enabled
by the tuning CPU, a hot loop edge can end in a copy of a shared computed
goto. Each copy gives the indirect branch predictor a
distinct jump site. The move and address operations leading to the jump
must fit `-fthread-jumps-limit`, counting a register move as half an
operation. Calls and stores stay shared. A computed goto can jump through
its allocated register directly. With `-ffold-memory-operands`, it can
read the destination straight from memory if the load is nonvolatile
and its register result is dead after the jump. An independent address
increment can separate the load and jump. When the allocator compares spill costs,
it gives extra weight to addresses that feed loads across a dispatch.
At speed, if a dispatch value still needs a stack home, the allocator
can try an unused volatile register for a local value crossing multiple
calls. It prices only the calls that change the register, using estimated
block frequencies. The load penalty in units of `movq` issue cost must
be nonzero, and at least one call must preserve the register.
In speed builds the allocator also retries a complete assignment
if the cost of splitting a value around calls exceeds a store and
a reload per call. This can move stack accesses out of a loop even
when every live range initially got a register.

With `-fpeephole2` at speed, the allocator can move a zero extension
to the register of a 32-bit producer. This lets the dword write supply
the full 64-bit result when the upper bits are known to be clear.
Scalar integer loads and stores through pointers can retain incoming
registers. A spilled address and result use the same accumulator.
Scalars move directly between their registers and local or global
storage, and `-fmachine-combine` stores constants of up to 32
sign-extended bits without a register.

With `-fcompare-branch-fusion`, testing an integer comparison's sole result
against zero can branch on the original flags. With
`-ffold-memory-operands`, an immediate comparison can read memory directly
when the preceding load is nonvolatile, has the same width and its result
is dead on both paths. With `-fmachine-combine`, a join whose only use
is a zero test can take a nonzero bit mask directly in place of a
widened boolean. For speed, `-fmachine-combine` can form a stride such
as 24 with two scaled addresses when `lea` has lower latency than `imul`.
With `-fschedule-insns2`, the scheduler weighs the issue cost of the whole
prefix it would move above a conditional branch against the probability
that execution takes that path. It leaves independent constants on the
selected path and moves a producer only if its issue cost fits within
the branch issue cost. An indexed address with a scale other than
1, 2, 4 or 8 needs an extra arithmetic instruction.

| Triple | Format | Default ABI |
| --- | --- | --- |
| `x86_64-w64-windows-gnu` | COFF | `x` |
| `x86_64-unknown-linux-gnu` | ELF | `x` |
| `x86_64-apple-darwin` | Mach-O | `x` |

`amd64-*` is accepted for `x86_64-*`. The `x86_64-windows`, `x86_64-elf`,
and `x86_64-darwin` profiles select the three triples.

For [static final links](invoke.md#linking), `ld` reads AMD64 COFF objects
from the Windows target, indexed GNU and Microsoft archives, dlltool
members and short imports. AMD64 COFF selects `-m i386pep` and the shipped
PE32+ executable layout. Supply the startup objects and libraries
explicitly. Use `ms_abi` for the C runtime and Windows API, and
`__imp_NAME` for imported data. The default entry is `mainCRTStartup`.
The layout defines `__ImageBase`, groups `$` sections, sorts live SEH
`.pdata` records by function address and retains the MinGW-w64 initializer,
finalizer, TLS and import tables. The format adds 64-bit base relocations
unless `--disable-dynamicbase` is given. See [Linking](invoke.md#linking)
for the Windows options, layout and format parameters.

On ELF, `[[thread_local]]` uses offsets from the thread pointer in FS.
Without `-fPIC`, including with `-fPIE`, definitions use local-exec.
Other objects use initial-exec. An explicit `tls_model` takes precedence.

On Windows, `[[thread_local]]` uses static TLS. Code reads `_tls_index`
and addresses each object by its offset in the thread's copy of `.tls`.
Each object file defining thread-local data supplies weak defaults for
the directory (`_tls_used`), index and template bounds (`_tls_start`
and `_tls_end`). With your own entry point, Cross `ld` keeps one copy of
each default. An ordinary definition of any of these names takes precedence
in either link order. You can link the same objects with the MinGW-w64
startup or another runtime that supplies its own directory and callbacks.

The linker has no auto-import or runtime pseudo-relocations, exports, DLL
output, delay imports, PE checksum, debug directories, long PE section
names, COFF symbol table output, AArch64 PE or COFF output for `-r`.

ABIs:

| ABI | Aliases | Use |
| --- | --- | --- |
| `x` | | The Cross ABI: default for global, unresolved, and indirect calls. |
| `sysv_abi` | `linux` | The System V AMD64 C ABI. |
| `ms_abi` | `ms`, `win64`, `windows` | The Microsoft x64 C ABI. |

The Cross ABI is not compatible with either C ABI. Across calls it preserves
`rbx`, `r12`–`r15`, and the stack and frame registers; every other general
register and all SIMD, mask, and x87 state may change. Use `sysv_abi` or
`ms_abi` at C boundaries.

Under `sysv_abi`, an integer argument narrower than 32 bits travels extended
to 32 bits by its type, as GCC and Clang pass it; Cross callees, like
Clang-compiled ones, rely on it. The bits above a narrower result, and above
any narrower integer under `ms_abi`, are unspecified.

`ms_abi` preserves only the low 128 bits of `xmm6`-`xmm15`. The upper
YMM/ZMM bits and all vector registers 16-31 and mask registers are volatile.
Managed vector comparisons use volatile mask registers. Under a user ABI
that preserves all available masks, comparisons use narrower vector or
scalar instructions. With AVX-512 enabled, a managed call must preserve
the mask registers its caller's interface preserves.
User ABIs can specify other preserved slices with `call_preserved_views`
([models.md](models.md#entry-properties)). Values wider than a preserved
view are spilled around calls or allocated elsewhere. Definitions preserve
the views they use in frame save slots; stronger callers also save the
preservation difference when calling another ABI. SIMD save forms follow
the encodings used and the contracts of called functions. Legacy SSE
writes leave upper lanes intact; VEX and EVEX writes also clear upper
lanes. An operation or call that destroys promised bits the selected
features cannot save is diagnosed, for explicit views and whole-register
promises alike. Sibling calls require the callee to preserve every bit
the caller promises; an incompatible `musttail` call is diagnosed.
Win64 unwind records describe XMM saves; saves of registers 16-31 and
frame-register offsets above 240 bytes with Win64 unwind tables are
diagnosed.

The C ABIs name the C types ([models.md](models.md#entry-properties)), which
the format checkers read; `char`, `short`, `int`, `long long`, `intmax_t`,
`float`, and `double` are `i8`, `i16`, `i32`, `i64`, `i64`, `f32`, and `f64`
in both:

| C type | `sysv_abi` | `ms_abi` |
| --- | --- | --- |
| `long` | `i64` | `i32` |
| `size_t`, `ptrdiff_t` | `u64`, `i64` | `u64`, `i64` |
| `wchar_t`, `wint_t` | `i32`, `u32` | `u16`, `u16` |
| `long double` | `f80` | `f64` |

Target options:

| Option | Values |
| --- | --- |
| `-march=`, `-mtune=` | A `cpu` model entry ([models.md](models.md#cpu-entries)), listed by `cc --print-cpus`. |
| `-mFEATURE`, `-mno-FEATURE` | Instruction set extensions such as `sse4.2`, `popcnt`, `avx`, `avx2`, `fma`, `bmi2`, `avx512f`, `avx512vl` (see `--print-options=target`) |
| `-mcmodel=` | `small` (default), `kernel`, `medium`, `large` |
| `-mred-zone`, `-mno-red-zone` | Let leaf functions use the area below the stack pointer (not with COFF). |
| `-mprefer-vector-width=` | `none`, `128`, `256`, `512`: widest vector the compiler chooses on its own. |
| `-mrisc-cisc-balance=` | `0` to `100`, default `50`: weighs optimization cost estimates from load/store RISC (`0`) to CISC (`100`) behavior; it changes code choices, not the instruction set. The x86-64 profiles set `100`; MIPS also accepts the option, and its profiles set `0`. |

With SSE4.2 enabled, `$::_crc32` accepts a 32-bit accumulator and an 8-bit
data operand. The instruction uses the Castagnoli polynomial.

`model/x86_64.xm` ships the `x86-64` levels and an entry for each CPU name
that GCC and Clang accept for 64-bit code, such as `k8`, `core2`,
`nehalem`, `haswell`, `alderlake`, `sapphirerapids`, `knl`, `znver5`,
`c86-4g-m7`, and `nano-x4`, with their other names, such as `corei7` for
`nehalem` and `skx` for `skylake-avx512`; the 32-bit CPUs, such as `i686`
and `pentium4`, are not available, and neither is `native`. The entries set
features only, so their instructions have the target's default costs
(`cc --print-costs`). A CPU that adds features to the CPU it inherits takes
them from an entry named `ext-` and the CPU's name; `intel`, a tuning name,
selects the `x86-64` baseline. When `-mtune` names `skylake`,
`skylake-avx512`, `znver3`, or a CPU that inherits one of them, such as
`cascadelake`, `sapphirerapids`, or `znver4`, functions compiled for speed
align to 32 bytes, and otherwise to 16 bytes; size goals align them less,
and `-falign-functions` gives the alignment itself. Extensions that
`--print-options=target` does not list, such as TSX, SGX, CET, AMX, APX,
AVX-VNNI, SSE4a, XOP, FMA4, and the AVX-512 IFMA, BF16, FP16, and
VP2INTERSECT subsets, are not modeled, so no CPU enables them.

Disabling a feature also disables the features that depend on it, so
`-mno-avx` disables AVX2 and AVX-512 too. 128-bit integers, `f80`, vectors,
atomics, thread-local storage, and variadic functions are supported. The
`cx16` feature enables 16-byte-aligned 128-bit integer atomics through
`lock cmpxchg16b`. A 128-bit atomic load needs writable memory, including for
a const-qualified object. Fixed vectors also accept `i128` and `u128` lanes.
Operations on these lanes use the scalar 128-bit integer sequences, and the
ABI carries their vector representation like any fixed vector of the same
size.
With AVX2, per-lane shifts of 32-bit integers can keep their operands and
results in vector registers without reserving integer scratch registers.
Sixteen-byte unsigned vectors use packed shifts and packed division when
the operands and quotient fit in byte lanes. At speed goals,
`-fvector-combine` can build integer lanes that differ from one broadcast
value by constant offsets with a single native packed add. When a packed
64-bit multiply requires partial products, `-fschedule-insns2` on a
multi-issue target can issue the low product alongside the instructions
that combine the high terms.

Manual locations on variadic
functions and function pointers overlay the automatic placement of named values. The
model still places unnamed arguments and the count register and computes the
variadic state. Manual inputs must leave those incoming locations available.
A negative variadic home is contiguous with the incoming stack arguments.
The callee relocates the hardware return address to make room. This layout
requires an unwind format that can describe the relocation when unwind
tables are enabled.
The `va_list` state of `sysv_abi` is the address of a `__va_list_tag` that
the definition fills in from `gp_offset`, `fp_offset`, `overflow_arg_area`,
and `reg_save_area`, and that of `ms_abi` the address of the next argument
slot, so a `variadic(void *arguments "va_list")` binding can be passed to a
C function that takes a `va_list`. Use `$::variadic_next(arguments, T)`
to read the next promoted argument or `$::variadic_copy(arguments)` to
save the position. System V updates the record, and Win64 updates the
pointer. An unnamed `i128` or `u128` on Win64 travels indirectly in one
pointer slot. The Cross ABI `x` has a `va_list` record with offsets into
its saved banks. Use matching ABIs when forwarding.

`$::trap()`, like a failed `-fbounds-trap` check, executes `ud2`.

The x86-64 profiles declare the floating environment in which these systems
start a program: MXCSR and the x87 control word mask every exception, and
denormals are kept (FTZ and DAZ clear). Code that unmasks exceptions or sets
FTZ needs a profile that declares it ([models.md](models.md#profiles)). The
relational operators compile to `comiss`, `comisd`, and `fcomip`, which raise
the invalid-operation exception for every NaN; `==`, `!=`, and the truth value
of a floating operand use `ucomiss`, `ucomisd`, and `fucomip`, which raise it
only for a signaling NaN. An invalid operation produces a negative quiet NaN,
as SSE and the x87 unit do: 0xffc00000 for `f32`, 0xfff8000000000000 for
`f64`, and likewise for `f80` and `f128`. An operation or conversion with a
NaN operand produces that NaN, quieted, with its sign and the leading bits of
its payload. With two NaN operands, `f80` operations take a quiet NaN before
a signaling one, then the larger significand, then the positive one; `f128`
operations and `f32` and `f64` subtraction and division take the left one,
and `f32` and `f64` `+` and `*` either one, because the compiler may swap
their operands. Compile-time evaluation produces the same NaNs, taking the
left operand of `+` and `*`. At run time, multiplication or division by
one, addition of negative zero, and subtraction of positive zero may
instead return the NaN operand unchanged, even a signaling NaN, when the
floating environment and exception behavior allow the operation to be
omitted ([invoke.md](invoke.md)), and a NaN from a negated operand may keep
the sign it had before the negation, as `a + -b` may be computed as `a - b`.
Under a flush profile, x87 arithmetic and
narrowing conversions replace denormal results with signed zero and raise
underflow and inexact. MXCSR.FTZ controls the SSE instructions.
The inline integer expansion of `f128` follows the profile's denormal-result
rule and leaves hardware status flags unchanged. An operation that must
reproduce an enabled trap under strict or maytrap behavior is diagnosed.

The floating intrinsics use SSE for `f32` and `f64` and the x87 unit for
`f80`; `$::fmin` and `$::fmax` are `minss`/`maxss` (`minsd`/`maxsd`) with an
ordered compare that substitutes the second operand for a NaN first one.
Because those instructions raise the invalid-operation exception for a quiet
NaN, under a profile that traps that exception the two intrinsics compare with
`ucomiss` or `ucomisd` and branch instead. The integer expansion implements
`$::sqrt`, `$::fabs`, `$::copysign`, `$::fmin`, and `$::fmax` on `f128`.
The `f80` hardware forms that use x87 precision control require a 64-bit
significand. On Windows, the compiler selects that precision for those
instructions and restores the incoming control word before subsequent code.
It diagnoses a temporary precision change when the operation may raise an
enabled trap under `strict` or `maytrap`.

Within an x86-64 naked body, the scalar bit intrinsics on integers through
64 bits and the floating intrinsics on `f32` and `f64` use registers.
`$::expect` preserves its input value. The memory intrinsics return the
destination and use inline byte transfers within the declared clobbers. A
materialized integer `$::patch` uses an immediate move of its own width.
Copies in the same function read that move's immediate field. This also
applies to a copied `$::_movabs` operand. Required inlining into distinct
emitted functions diagnoses the shared patch identity.

A managed `[[musttail]]` call requires a nonvariadic callee and a caller with no
variadic bindings. With automatic locations, each argument must be an
integer or a pointer and the result must fit in one register. Scalar stack
arguments reuse the caller's incoming area when the callee's classified
stack layout fits and the argument reads finish before those slots are
overwritten. A function with register or stack locations can tail-call
only another such function or function pointer, and neither may have `out`
or `inout` parameters.

In a `[[naked]]` function, automatic endpoints use the selected ABI.
For example, the first `u32` of a function taking just that parameter
names `edi` under System V and `ecx` under Win64. A naked `[[musttail]]`
emits a direct `jmp`. The arguments must already occupy the callee's
registers, the result must use the caller's result register, and the
incoming stack must meet the callee's requirements, including Win64's
32-byte home area. A jump cannot supply extra register values for
variadic calls, such as the System V vector argument count in `al`
or the Win64 integer register copy of a floating-point argument.

Naked functions can inline
`[[raw_inline]]` functions whose locals, control flow, pointer accesses, and
integer, `f32`, and `f64` operations fit in the naked function's bound
registers and declared clobbers. Scalar casts
between these integer and floating types use the same register budget. Both can read,
write, and take the address of a static-duration object: one at a fixed
address through its sign-extended 32-bit absolute address, any other relative
to `%rip`. A thread-local object, a fixed address outside that range, an
object that needs a GOT entry under `-fpic`, and `%rip`-relative access under
the medium and large code models are errors. Anything that would need a call,
a spill, or a stack object is an error.

## MIPS

Native MIPS by-value record interfaces support records through 8,191 bytes.

| Triple | Byte order | Address size | Default ABI |
| --- | --- | --- | --- |
| `mips-unknown-elf` | Big | 32-bit | `x32` |
| `mipsel-unknown-elf` | Little | 32-bit | `x32` |
| `mipsallegrexel-sony-psp-elf` | Little | 32-bit | `eabi32` |
| `mips64-unknown-elf` | Big | 64-bit | `x64` |
| `mips64el-unknown-elf` | Little | 64-bit | `x64` |

| Profile | Triple | CPU | ABI |
| --- | --- | --- | --- |
| `mips-elf`, `mipsel-elf` | `mips-unknown-elf`, `mipsel-unknown-elf` | generic | `x32` |
| `r3000-o32` | `mips-unknown-elf` | MIPS I (R3000) | `o32` |
| `r6000-eabi` | `mips-unknown-elf` | MIPS II (R6000) | `eabi32` |
| `vr4300-o32` | `mips-unknown-elf` | MIPS III (VR4300) | `o32` |
| `vr4300-x64` | `mips-unknown-elf` | MIPS III (VR4300) | `x64` |
| `n64` | `mips-unknown-elf` | MIPS III (VR4300), `-mfix4300` | `o32` |
| `psp-allegrex` | `mipsallegrexel-sony-psp-elf` | Allegrex | `eabi32` |
| `allegrex-o32` | `mipsallegrexel-sony-psp-elf` | Allegrex | `o32` |
| `mips64-n64`, `mips64el-n64` | `mips64-unknown-elf`, `mips64el-unknown-elf` | MIPS64 | `x64` |

The selected CPU controls which scalar extension forms the assembler and
machine instruction built-ins accept. These include MIPS DSP and DSP
Revision 2, MT, MCU, CRC and GINV, Octeon operations, Loongson 2E/2F
integer multiply and divide, Loongson 2F fused floating-point arithmetic,
and vendor multiply and accumulate forms. The assembler also accepts the
microMIPS32 forms of DSP, MT, and MCU.
For example, `-march=octeon2` enables `$::_dpop` and `-march=74kf`
enables `$::_adduh_qb`.

The `n64` profile also selects the `plain` mangling, so `static` functions
and objects keep their source names as link names and section names, as GCC
names them (see the mangling entries in [models.md](models.md)).

For example, these two commands select the same CPU and ABI:

```sh
cc -c -O2 -mprofile=vr4300-o32 input.x -o input.o
cc -c -O2 -target mips-unknown-elf -march=vr4300 -mabi=o32 input.x -o input.o
```

The MIPS profiles other than `n64` declare the IEEE default floating
environment: no exception traps, and denormal results are kept. The VR4300
FPU raises an unimplemented-operation exception for a denormal operand, and
for a denormal result unless FCSR.FS flushes it, so on a VR4300 that
environment needs a system that emulates those operations. The `n64`
profile declares the environment in which threads of the N64 operating
system start, with FS and the invalid-operation enable set:

```text
fp_traps = ["invalid"];
fp_denormal_operand = "trap";
fp_denormal_result = "flush";
```

Code that runs in another environment declares it in its own profile
([models.md](models.md#profiles)). Under the default
`-ffp-exception-behavior=ignore` the compiler assumes that no operation
raises one of those traps: it may compute an operation before the test that
guards it, or not at all when its result is unused. A function that relies
on such a guard takes `[[fp_exceptions(maytrap)]]`, or the compilation
`-ffp-exception-behavior=maytrap` ([invoke.md](invoke.md)).

`$::_ctc1` changes the FCSR without changing the environment that the profile
declares.

Without `-mnan2008`, MIPS FPUs use the legacy NaN encoding: a set most
significant fraction bit marks a signaling NaN, and an invalid operation
produces the NaN 0x7fbfffff (`f32`) or 0x7ff7ffffffffffff (`f64`), as does
an arithmetic operation whose NaN operands are all signaling. An arithmetic
operation or square root with a quiet NaN operand and a conversion of a NaN
may trap: R4000-class FPUs, the VR4300 among them, take an
unimplemented-operation exception that no FCSR bit masks, and other FPUs
choose the result. Compile-time evaluation does not evaluate such an
operation, so a constant expression that needs one is an error. With
`-mnan2008`, an operation or conversion with a NaN operand produces the first
signaling NaN operand, otherwise the first NaN operand, quieted, with its
sign and the leading bits of its payload. Compile-time evaluation follows
the selected encoding. With either encoding, multiplication or division
by one, addition of negative zero, and subtraction of positive zero may
return a NaN operand unchanged at run time, and a NaN from a negated operand
may keep the sign it had before the negation. Under `maytrap` or `strict`,
the compiler keeps the operation if it may trap, including the unmaskable
exception for a quiet NaN in the legacy encoding.

Scalar integer conversions between `f32` or `f64` and integers through
64 bits expand inline. The integer-to-floating conversion rounds once
to the destination precision. A floating-to-integer conversion truncates
toward zero, including inputs in the upper half of the `u64` range.

- MIPS III and IV can convert long fixed-point values through even FPR
  pairs in FR=0 on FPUs that implement the long format. On the VR4300
  and other legacy FPUs with a restricted range, the compiler reduces
  the operand or combines word-sized pieces. The single-precision
  R4650 uses word conversions and integer instructions.
- MIPS64 with 64-bit FPRs uses long fixed-point instructions for the
  signed conversion. Unsigned conversions reduce their values to
  fit the signed instructions. In paired FPR mode on MIPS64, the
  compiler uses word conversions and integer instructions.
- On 32-bit GPR targets the 64-bit integer splits into two words. A
  conversion to floating point uses signed word conversions and
  arithmetic. A conversion to a 64-bit integer uses the floating
  operand's bit representation and leaves FCSR unchanged.
- MIPS II and later use `trunc.w` for signed floating-to-word conversions.
  MIPS I adjusts the fractional bits in integer registers so that the
  default round-to-nearest `cvt.w` returns the truncated result. The
  hardware conversion raises inexact for a discarded fraction. The
  sequence leaves the FCSR rounding mode and trap enables intact.


Unary `-` and `$::fabs` use `neg.fmt` and `abs.fmt` when the CPU model
declares `abs2008`, as on Release 6. A custom CPU entry that declares this
feature requires the FPU to run with IEEE 754-2008 sign operations.
On legacy FPUs, the operations change the sign bit in general registers.
Under `-ffinite-math-only` the compiler may use the legacy arithmetic
instructions on a CPU whose model declares `legacy-sign-denormals`, when the
profile keeps denormals. It also uses them for an operand that cannot be a
NaN or a denormal: under a profile that traps invalid operations and denormal
operands and flushes denormal results, as `n64` does, and the default
`-ffp-exception-behavior=ignore`, this is the result of arithmetic on a CPU
whose model declares `nan-operand-traps`, as the VR4300's does, and a value
that a relational comparison has read before.
The general-register forms preserve the payload of
a NaN and the magnitude of a denormal. In a naked function these forms take
one (`$::fabs`) or two (negation and `$::copysign`) free general registers of
its clobber contract. A double sign operation requiring a carrier cell is
diagnosed in a naked function.

ABIs:

| ABI | Aliases | Notes |
| --- | --- | --- |
| `x32` | `x` on 32-bit triples | Cross ABI with 32-bit registers; needs a 32-bit triple. |
| `x64` | `x` on `mips64` triples | Cross ABI with 64-bit registers and the triple's address width; needs MIPS III or later. |
| `o32` | `32`, `abi32` | The standard 32-bit C ABI. |
| `eabi32` | `eabi`, `eabi-32` | The embedded ABI used by the PSP toolchain. A single-precision FPU with odd single-precision registers, such as Allegrex, passes `f32` arguments in consecutive registers from `f12`; other FPUs pass each in an even register, as GCC does. A record or array argument of more than 32 bits passes by reference; as in GCC's EABI, the callee copies a named one, so the caller may pass the address of the argument's own object. |
| `n64` | `64`, `abi64` | The standard 64-bit C ABI; needs a `mips64` triple. |

`x` names `x64` on `mips64` and `mips64el` triples and `x32` on the others.
`x64` has 32-bit addresses and produces ELF32 objects on `mips` and `mipsel`
triples, and 64-bit addresses and ELF64 objects on `mips64` and `mips64el`
triples; its registers and cursors are the same at both widths, and a record
result of up to 256 bits returns in registers, a larger one through a hidden
pointer. The Cross ABIs are not compatible with the C ABIs. Across calls,
`x32` and `x64` preserve `s0`–`s7`, `sp`, and `fp`. Under `x32`, `o32`, and
`eabi32`, whose integer registers have 32 bits, a call preserves only the low
32 bits of `s0`–`s7` and `fp`, also on a CPU with 64-bit registers, and a
function saves only those low words; under `x64` and `n64` it preserves all
64 bits. A function whose ABI preserves more bits than a callee's saves the
difference itself, so an `x64` function that calls `o32` code saves the upper
halves of `s0`–`s7` and `fp`. Under `-fomit-frame-pointer` (the default from
`-Og`), a function whose frame does not allocate on the stack may keep
values in `fp` as in `s0`–`s7`, saving it where it writes it; otherwise `fp`
is its frame pointer. A local aligned beyond the ABI's stack alignment takes
an address of its own, which the function rounds up within a larger frame
slot, so its frame keeps the stack's alignment; only an over-aligned record
that an `out` or `inout` argument or a record parameter passes in its cell
realigns the frame through `fp`. No ABI preserves `k0` and `k1`, which
exception handlers may change at any time. Select `o32`, `n64`, or `eabi32` at
C boundaries, per declaration with `[[abi("n64")]]` or for the whole
compilation with `-mabi=n64`.

MIPS managed frames can exceed 32 KiB. The compiler forms a full address
when a local, spill, saved register, or ABI argument lies beyond a load or
store's signed 16-bit displacement. Large stack adjustments run outside
delay slots when they require multiple instructions.

The C ABIs name the C types ([models.md](models.md#entry-properties)), which
the format checkers read; `char`, `short`, `int`, `long long`, `intmax_t`,
`wchar_t`, `wint_t`, `float`, and `double` are `i8`, `i16`, `i32`, `i64`,
`i64`, `i32`, `u32`, `f32`, and `f64` in all three:

| C type | `o32`, `eabi32` | `n64` |
| --- | --- | --- |
| `long` | `i32` | `i64` |
| `size_t`, `ptrdiff_t` | `u32`, `i32` | `u64`, `i64` |
| `long double` | `f64` | `f128` |

On MIPS with 32-bit general registers, `i64` and `u64` arithmetic uses
32-bit words. The `o32` ABI also passes and returns these values in
32-bit pieces.

A 128-bit integer has 16-byte alignment under `n64` and `x64`, as GCC's
`__int128` under n64, and 8-byte alignment under the other ABIs. It travels
as two 64-bit pieces under `x64` and `n64` and as
four 32-bit pieces under `x32`, `o32`, and `eabi32`, its most significant
piece first on big-endian targets and its least significant piece first on
little-endian ones. `n64` passes it as GCC passes `__int128`: from an even
argument register (`$4`, `$6`, `$8`, or `$10`), or on the stack from a
16-byte boundary, and returns it in `v0` and `v1`. `o32` passes it like a
64-bit integer, from an even argument slot and partly on the stack when the
slots run out, `eabi32` from an even argument register, and both return it
in `v0`, `v1`, `a0`, and `a1`. `x32` and `x64` pass it in the next argument
registers and return it in `v0`, `v1`, `a0`, and `a1` or in `v0` and `v1`.
Its operations are inline sequences on native register-sized parts: 32 bits
on MIPS I, MIPS II, MIPS32, and Allegrex, and 64 bits on MIPS III and
later 64-bit ISAs. Division and remainder by variable divisors use inline
normalized digit division when the selected half-width hardware divider's
cost favors it (`-fwide-digit-division`, from `-O2`). Size presets, `-O0`
to `-O1`, and widths without a suitable divider use a restoring loop. Leading-zero counts use CLZ or DCLZ where available and
inline bit operations elsewhere. A conversion from `f32` or `f64` to a
128-bit integer uses integer instructions on every MIPS ISA.

Under `x32`, a naturally aligned record of up to 32 bytes can return in
registers when its pieces fit the integer and floating-point result banks.
Other records return through a hidden pointer.

`n64` passes a structure or union of any size as GCC does: in the remaining
argument registers and then on the stack, a 64-bit chunk of a named
structure that holds an `f64` member in the floating-point register of its
position and every other chunk, unions and unnamed arguments included, in a
general register. A structure of one or two floating members returns them
in `f0` and `f2`, another record of up to 16 bytes returns in `v0` and `v1`,
and a larger one through a hidden pointer.

`-march=` and `-mtune=` name `cpu` model entries
([models.md](models.md#cpu-entries)); `cc --print-cpus` lists the loaded
entries. `model/mips.xm` ships `generic`, the ISA names `mips1` to `mips5`,
`mips32`, `mips32r2`, `mips32r3`, `mips32r5`, `mips32r6`, `mips64`,
`mips64r2`, `mips64r3`, `mips64r5`, and `mips64r6`, and the CPUs that GCC,
Clang, and GNU as accept for these levels, from `r2000`, `r3900`, and
`r4650` to `vr5500`, `24kf`, `m5100`, `sb1`, `loongson3a`, `octeon3`, and
`p6600`, with the other spellings they accept, such as `r4300` for `vr4300`
and `r10k` for `r10000`. Entries named `isa-`
hold an ISA level's instructions and pipeline interlocks without an FPU,
`fpu-` entries an FPU, and `errata-` entries the workarounds of a CPU's
errata; the ISA names and CPUs combine them. CPUs without an FPU, such as
the VR4100 series, the R3900, the 4K, M4K, M14K, 24Kc, 34Kc, 74Kc, and 5Kc
cores, the XLR, and the Octeon before Octeon III, use `-msoft-float`; the
R4650 has a single-precision FPU, and the VR4100 series has no LL/SC. The
`r5900` entry (the PlayStation 2's Emotion Engine) has no LL/SC and no
doubleword multiply or divide. The compiler expands doubleword arithmetic
that needs those instructions into inline word operations. The entry has no
FPU: the R5900's single-precision FPU, which has no infinities, NaNs, or
denormals and rounds toward zero, is not modeled. A feature option such as
`-mhard-float` asserts what the machine provides and does not change what
its FPU computes. MIPS-3D, MSA, MDMX,
paired single, and SmartMIPS are not modeled. Release 3 and 5 CPUs
produce Release 2 code and objects.

CPUs whose errata compiled code can avoid, and their other spellings,
enable the workarounds, as GCC does for an explicit `-march` (and, for the
Loongson 3, as Linux does on Loongson 3 systems); `-mfix-NAME` and
`-mno-fix-NAME` select them for any CPU, and tuning for a CPU does not:

| Option | CPUs | Effect |
| --- | --- | --- |
| `-mfix-r4000` | `r4000` | An extended or variable shift may misexecute while a multiply runs: each multiply's `mflo` follows it at once, so none runs in the multiply's shadow. |
| `-mfix-r4400` | `r4400` | A doubleword or variable shift may misexecute right after a divide starts. Divides are always followed by the `mflo` or `mfhi` that reads them and never fill a delay slot, which also avoids the R4000's divide errata. |
| `-mfix-r10000` | `r10000` | LL/SC sequences retry with `beql`; requires branch-likely instructions. |
| `-mfix-loongson3-llsc` | `gs464`, `loongson3a`, `gs464e`, `gs264e` | Every attempt of an LL/SC sequence starts with `sync`, and the exit that a compare-exchange takes between `ll` and `sc` starts with `sync`. |
| `-mfix-r5900` | `r5900` | A loop of six instructions or fewer whose only branch ends it runs only once or twice unless that branch has a `nop` in its delay slot: such a branch keeps its slot empty. |
| `-mfix4300` | (the `n64` profile) | Separate consecutive floating-point multiplies affected by the VR4300 erratum. |

`as` applies `-mfix-r5900` and `-mfix-loongson3-llsc` as GNU as does
([invoke.md](invoke.md)). For Loongson 3, a branch between LL and SC
that targets an instruction before LL can also cause a SYNC just before
SC. Assemble `cc -S` output for a Loongson 3 without
GNU as's `-mfix-loongson3-llsc`: the compiler places the SYNCs itself, and
GNU as, which compares label names by their first 15 characters, also puts
SYNCs between the `ll` and the `sc` of a compare-exchange.

MIPS32 and MIPS64 Release 2 CPUs sign-extend bytes and halfwords with `seb`
and `seh`, extract and insert bit fields with `ext` and `ins`, and swap
bytes with `wsbh`; MIPS64 Release 2 CPUs also extract and insert doubleword
fields with `dext`, `dins`, and their `m` and `u` forms, swap doubleword
bytes with `dsbh` and `dshd`, and rotate doublewords with `drotr`,
`drotr32`, and `drotrv`; MIPS32 and MIPS64 CPUs multiply words with `mul`;
and Allegrex code uses its `seb`, `seh`, `ext`, and `ins` words. Each
replaces the sequence it shortens only where the `-mtune` latencies are no
higher.
The assembler accepts `ror` and `rotr` word forms on CPUs with the
`rotate` feature, including the VR5400 and VR5500.

CPUs with conditional moves select integers of up to 32 bits with `movn` or
`movz`, and Release 6 CPUs select with `seleqz`, `selnez`, and `or`, but
compute an absolute value with `sra`, `xor`, and `subu`. Other integer
selects are computed without a branch where the `-mtune` latencies, or the
instruction counts at size goals, are no higher than those of the branch,
delay slot, and moves they would otherwise take: an absolute value with
`sra`, `xor`, and `subu`, a choice against zero with `and` and the negated
condition or the condition minus one, and any other choice as
`f ^ ((t ^ f) & -c)`. If-conversion forms such a select only where the
sequence costs less than a branch and its delay slot. With the shipped
costs it does not, so conditional assignments keep their branches unless
`-fif-conversion-limit` asks for selects or a CPU model's branches cost
more.

Release 6 CPUs (`mips32r6`, `mips32r6-generic`, `mips64r6`, `i6400`, `i6500`,
and `p6600`) have
the Release 2 instructions but no branch-likely, conditional-move, HI/LO,
`c.cond.fmt`, or unaligned word instructions. They multiply and divide with
`mul`, `muh`, `mulu`, `muhu`, `div`, `mod`, `divu`, `modu`, and their `d`
forms, select with `seleqz`, `selnez`, and `sel.s` or `sel.d`, and compare
floating values with `cmp.cond.fmt` into `$f1`, which holds no other value
there (`$f4` under `-mfpxx`, whose code keeps 64-bit values in even
registers), branching on it with `bc1eqz` and `bc1nez`; branches keep their
delay slots, and compact branches are not selected. Their FPU has only 64-bit
registers and the IEEE 754-2008 NaN encoding, so the `o32`, `x32`, and
`eabi32` ABIs keep the CPU's 64-bit FPRs there, as GCC does, `-mfpxx` is
accepted, and `-mfp32`, `-mno-nan2008`, `-mbranch-likely`, and `-mcond-move`
are errors. Release 6 requires the system to accept misaligned ordinary
loads and stores, in hardware or by emulation, and its CPUs enable
`-munaligned-access`: misaligned data is accessed with ordinary loads and
stores, as GCC does, unless `-mno-unaligned-access` copies it through bytes,
as on other CPUs. A naked function that compares floating values on
Release 6 names that register, `f1` or `f4`, in its clobbers and binds no
object to it.

The `r2000`, `r3000`, `r6000`, `r4000`, `r4400`, `r4600`, and `vr4300`
entries give those CPUs' multiply and divide cycle counts, all but `r4000`
and `r4400` also their floating-point ones, and `r2000`, `r3000`, `r4600`,
and `vr4300` their load latency; the `isa-` entries schedule loads of MIPS
I, MIPS II, and MIPS32 CPUs as four-cycle operations. The generic Release 6
CPUs and `i6500` use the I6400's scalar scheduling costs, and `p6600` has
its own load, divide, and floating transfer costs. `cc --print-costs` shows
the costs in effect. A CPU enables the features it implies, and
`-m`/`-mno-` options adjust them:

| Option | Effect |
| --- | --- |
| `-mhard-float`, `-msoft-float`, `-msingle-float` | FPU availability. |
| `-mfp32`, `-mfpxx`, `-mfp64` | FPU register model. The ABI selects the default ([models.md](models.md#entry-properties)): `-mfp32` under `o32`, `x32`, and `eabi32`, `-mfp64` under `n64`, and under `x64` the CPU's, which is `-mfp64` from MIPS IV and MIPS64 on; Release 6 FPUs have only 64-bit registers. `-mfp64` needs MIPS III or MIPS32 Release 2. |
| `-modd-spreg` | Allow odd-numbered single-precision registers; the MIPS32 and MIPS64 CPUs with an FPU other than the GS464, and `allegrex`, enable it. A single-precision FPU then keeps values in all 32 registers; under `-mfp32`, where an `f64` occupies an even/odd pair, a function without `f64` values keeps its `f32` values in all 32 registers and others keep floating values in even registers. `-mfpxx` code and FPUs without them use even registers only. `-mfp64 -mno-odd-spreg` with o32 produces FP64A objects and keeps single-precision values in even registers. Doubles may still use odd registers on CPUs with doubleword GPRs. |
| `-mllsc` | 32-bit LL/SC atomics. With MIPS III doubleword instructions, also 8-byte aligned 64-bit integer atomics. |
| `-mfix-NAME` | The errata workarounds above. |
| `-mnan2008` | Use the IEEE 754-2008 NaN encoding of Release 2 FPUs, which Release 6 FPUs always use; the output declares it with `.nan 2008`. |
| `-munaligned-access` | Access misaligned data, such as the members of `[[packed]]` records, with ordinary loads and stores, which the system must accept, as Release 6 systems do; otherwise use merge pairs where available and byte accesses for smaller transfers. Floating values use a GPR-to-FPR transfer when the CPU supports the required width. Release 6 CPUs enable this option. |
| `-mbranch-likely`, `-mcond-move`, `-mrotate` | Allow branch-likely, conditional-move, and rotate instructions; Release 6 has neither of the first two. |
| `-mcmodel=large` | Materialize full 64-bit addresses and call through registers. |
| `-mcmodel=tiny` | On Release 6, allow PC-relative loads of literals and non-preemptible data defined in the compilation group. Place these within signed 1 MiB of the referring instructions, with natural alignment. For LDPC, the instruction address rounds down to an eight-byte boundary before adding the displacement. |
| `-mlong-calls` | Call every function through a register (`lui`, `addiu`, `jalr`), so callers and callees need not lie in the same 256 MB region that `jal` reaches. |
| `-mabicalls` | SVR4 abicalls code, described below; `-fpic`, `-fPIC`, `-fpie`, and `-fPIE` imply it. |
| `-mno-shared` | With `-mabicalls` and 32-bit addresses, code for an executable, which reaches the symbols the group defines without the GOT. |

On VR4300 o32, 64-bit atomic loads and stores use a single `ld` or `sd`.
Updates retry an `lld` and `scd` pair in cacheable memory. These
instructions require 64-bit mode or 32-bit kernel mode.

The final instruction layout checks local branch displacements from the
word after the branch. An out-of-range conditional branches around a long
jump on the opposite condition. An ordinary delay slot runs on both paths,
and a branch-likely slot runs only on the taken path. Linking branches keep
their original return address. Release 6 can replace an empty delay slot
with a compact transfer. A conditional compact branch must be followed
by a non-transfer instruction. Small-model non-PIC code uses `j` within
the linker's 256 MiB region. Long-call and large-model code materializes the
address for `jr`, and PIC code loads the local address through the GOT. Code
that reserves the assembler temporary can use a chain of local branches.

At a speed optimization level, post-allocation scheduling can move an ordinary
slot's integer operation between a load and its reader. The slot then takes
an independent integer instruction from the point where both paths rejoin.
Each path executes the same number of instructions.

What the CPU entry does not interlock is separated by NOPs, which useful
work replaces where it can: the result of a load (MIPS I), of a transfer
between the general registers and the FPU, and the condition of a floating
comparison (most MIPS I to III CPUs), MFHI and MFLO from a following HI/LO
write, and consecutive floating multiplies under `-mfix4300`. From `-O2`
(`-fschedule-insns2`), the instructions of each block are also reordered
after register allocation, by the `-mtune` costs, to separate results from
their readers (with `-frename-registers`, after a load whose register an
earlier instruction reads moves to a free one). On CPUs that interlock loads
and issue one instruction at a time, the final instructions between labels and
branches, register saves and parts of addresses among them, are ordered once
more by these costs, with loads and stores in their order. The data cache of
the VR4300 is busy in the cycle after a store, so that a load or store right
behind it waits; other work moves between them. At speed goals a branch that
reads a loaded value keeps the instructions that cover the load's latency
ahead of the branch. It also prefers another available filler when a
successor immediately reads the load that would fill the slot and the
replacement reduces a load wait without increasing another.
A branch on a floating comparison runs an instruction of its
block between the comparison and the branch, and a return with its own
epilogue reloads `$ra` ahead of its block's last instruction when that
instruction is not a load and uses neither `$ra` nor `$sp`. Outside
`-mabicalls` code, the frame's register saves run among the first
instructions of the block that allocates the frame: one between a load and
the instruction that reads it, each before the instruction that changes its
register, and the rest before the block's call, branch, or end.
When a split HI/LO writer reads a load, the scheduler tests an order that
accounts for the writer's issue cycles separately from its result latency.
The order must hold or reduce the wait at each reader of a load. Separating
the loaded operand may use one extra live register when the weighted
cycles saved cover its save and restore.
At speed goals, `-fmachine-combine` can add or subtract products into a
modular 32-bit accumulator in HI/LO on CPUs with the corresponding
instructions and interlocks. The loop keeps the accumulator across its
back edge when the CPU costs repay initialization and the final read.
A call, another HI/LO operation, or a use of an intermediate sum keeps
the ordinary operations. On 32-bit register and address targets,
`-fivopts` with `-fcombine-addresses` can carry an affine index for a
scalar floating-point load through a loop whose registers have room for
the extra induction value. With `-fschedule-insns2`, a CPU with a load
delay can use an adjacent independent integer instruction to separate
a floating-point load from its first use.
Under a profile that traps floating exceptions, an operation that may trap
keeps its order with the other such operations and with loads.

MIPS scalar allocation can use `t0`–`t3` when the function's classified
parameters and results and each call's classified arguments and results leave
those channels unused. This includes private interfaces and variadic calls.
Unknown interfaces reserve the channels. Expansions that use these registers
as temporary storage clobber them, including entry capture, return placement,
and call setup and result capture. Naked bodies, register bindings, and
registry instructions retain their separate allocation constraints. Allocation
retries with fewer scratch colors when an integer spill needs those scratches.
Floating spills use floating scratches, memory, or an allocated home register
in the other bank and do not require this retry.
Outside `-mabicalls` code, `-fmachine-cse` then drops a constant, or the
address of an object, that a register still holds on every path to each place
that reads it.

From `-O1` (`-fspill-to-registers`), a value that gets no register of its
own bank lives in a free register of the other bank instead of a frame
slot when moving it there and back costs fewer cycles of the `-mtune` CPU
than storing the slot and reloading it, a reload counting as the load and
one cycle of load delay: an `f32` or an integer of up to 32 bits through
`mtc1` and `mfc1`, and an `f64` or a 64-bit integer through `dmtc1` and
`dmfc1` where both banks hold doublewords; an FR=0 `f64` keeps its slot.
A transfer counts the NOP after it on a CPU that does not interlock
transfers, so the R3000, the R4000, and other such CPUs keep the slot, as
do `-Os` and `-Oz`, which count instructions. A load of a floating value
into such a general register and a store from it use `lw`/`ld` and
`sw`/`sd`. A register that a call changes is stored and reloaded around
the call, and a preserved one is saved. A function whose callers keep
across calls to it what its body leaves unchanged (`-fipa-ra`) takes only
registers that it saves or changes anyway. Every other value keeps the
register that it has with `-fno-spill-to-registers`. An integer lives in a
floating register only in a function that has floating values, so code
without them never uses the FPU. Entry parameters keep their frame slots.

Code with 64-bit addresses (`n64`, and `x64` on `mips64` triples) produces
ELF64 objects that assume a 64-bit FPU; the other ABIs produce ELF32, even on
a 64-bit CPU.
The objects record the CPU's ISA level, the ABI (`o32` or `eabi32` in ELF32),
`32bitmode` for 64-bit registers in ELF32, `noreorder`, and `nan2008` in the
header flags, and the floating-point ABI in `.MIPS.abiflags`: soft float,
single precision, 64-bit FPRs, FP32 with odd single-precision registers on
CPUs that have them under `-mfp32` and on CPUs without `ldc1` and `sdc1`
(such as MIPS I), and otherwise FPXX with no odd single-precision registers,
because the code uses only the part of the paired-register convention that
runs on 32- and 64-bit FPUs alike. FP32 objects are compatible with FP32
and FPXX objects but not with 64-bit-FPR ones; `-mfpxx` keeps MIPS32 code
FPXX.
With 64-bit addresses, the default two instructions form symbol addresses
from 0 through 0x7fff7fff and from 0xffffffff7fff8000 through
0xffffffffffffffff. For other addresses use `-mcmodel=large`. In an ELF64
link, `ld` checks this range for `%hi` unless the same input section uses
`%higher` or `%highest` for the same symbol and addend. The default ELF64
layout starts at 0x120000000, so a link without `-mcmodel=large` needs a
script or `-Ttext`. A jump table holds
the addresses of its blocks as words, which `lw` sign-extends, and as
doublewords only under `-mcmodel=large`. Assembly output names general registers by
number (`$8`) under these ABIs and under ABIs whose `elf_abi_tag` is
`"eabi32"` ([models.md](models.md)), such as `eabi32`, because assemblers
read `$t0`–`$t3` there as registers 12–15.

Allegrex has a single-precision FPU: `f64` arithmetic is an error. Because
its code uses odd single-precision registers, which MIPS II lacks, Allegrex
assembly declares no ISA level; assemble it with `as -mprofile=psp-allegrex`
or GNU as `-march=allegrex`.
With `-mno-odd-spreg` it uses even registers only and declares MIPS II. Code that
needs floating point under `-msoft-float` is an error, because Cross does not
call a software floating-point library.

`$::trap()`, like a failed `-fbounds-trap` check, executes `break 7`.

`$::sqrt` executes `sqrt.s` or `sqrt.d`, which MIPS I lacks: there it is an
error and `$::has_intrinsic($::sqrt)` is 0. `$::copysign` transfers the sign
bit in general registers. `$::fabs` clears it using the sign-operation
rules above. Both preserve the NaN payload. `$::fmin` and
`$::fmax` branch on quiet comparisons, which compare the second operand also
when the first is a NaN, and copy the selected operand.

`-mabicalls` code is SVR4 abicalls code, as GCC produces it for MIPS
GNU/Linux, and its objects carry the `pic` and `cpic` header flags.
`-fpic`, `-fPIC`, `-fpie`, and `-fPIE` select it unless `-mno-abicalls` is
given, which is then an error. Every call goes through `$t9`, which holds the
callee's address on entry: the GOT gives it through `%call16`, or for a
function of local binding through its page entry. A function that reaches the
GOT computes `$gp` from `$t9` on entry, through `_gp_disp` in `o32` and
`%neg(%gp_rel(...))` with 64-bit addresses, and reaches objects, functions,
and labels through GOT entries: a symbol of local binding through the entry of
its 64 KiB page and a `%lo` or `%got_ofst` displacement, any other through its
own entry; a jump table holds `.gpword` entries, each a block's distance
from `_gp`, which the dispatch adds to `$gp`. With `-mno-shared` and 32-bit
addresses, functions instead take
`$gp` from `__gnu_local_gp`, reach what the group defines with absolute
addresses and `jal`, and use the GOT only for symbols that it does not define
or defines weak; with 64-bit addresses `-mno-shared` code is the same as
other `-mabicalls` code. A call may change `$gp` when the callee's ABI lists
it in `call_clobbers` or, in `-mabicalls` code, in `pic_call_clobbers`
([models.md](models.md#entry-properties)). `o32` lists it in
`pic_call_clobbers`, so callers keep their `$gp` in the frame and reload it
after a call.
`n64` preserves `$gp`. A function with a free `$t9` can hold the GOT pointer
there if its calls neither need the pointer nor precede a use of it. A
function that uses `$gp` saves the caller's value. The `x32` and `x64` ABIs
let calls change it. With `-mabicalls`, a function that
needs `$gp` under an ABI that preserves `$gp` with 32-bit addresses, an
interface that passes a value in `$t9`, a naked function that would reach the
GOT, a `-mdata-bases` entry that uses `$gp`, and an ABI whose objects carry
the EABI tag are errors.

Optimized code can reuse a relocated GOT entry and move invariant GOT reads
out of loops when registers are available. Every `%call16` call loads its
entry independently because the loader can update it on first use. A
`jalr $t9` to a known symbol carries an `R_MIPS_JALR` hint.

Thread-local objects go to `.tdata` and `.tbss`. Optimized abicalls code can
reuse the thread pointer across accesses while its register remains live.
Code reads the thread pointer with `rdhwr` from hardware register 29
(UserLocal) into `$3` or, in a naked function, an available register. Release
2 CPUs execute it when the system allows it. Earlier CPUs, such as the VR4300,
trap on it, and the system must emulate it, as Linux does. For them the
instruction is assembled as MIPS32 Release 2. The thread pointer lies 0x7000
past the start of the thread's TLS block, a copy of the TLS segment.
`tls_model` selects `local-exec`, whose offset from the thread pointer the
linker gives (`%tprel_hi` and `%tprel_lo`), or `initial-exec`, which loads
it from the GOT (`%gottprel`); without it, an object that the group defines
without `global` is local-exec and others initial-exec. Without `-mabicalls`
there is no GOT and every access is local-exec, as with GCC. `global-dynamic`
and `local-dynamic`, which call a resolver, are errors.

Supported: integer and pointer operations, 64-bit integers on 32-bit CPUs,
128-bit integers, hard-float `f32` and `f64`, structures and unions by value
under every ABI, function pointers, variable-length arrays, computed goto,
`$::patch` values, LL/SC atomics, variadic functions, `-mabicalls` code,
thread-local storage, the machine-instruction built-ins below, and naked
functions. Register endpoints are available on naked functions and on
managed scalar interfaces. Vector operations, MIPS16, microMIPS, and the Allegrex
VFPU are diagnosed. A `[[musttail]]` call may pass arguments in registers and reuse the
caller’s incoming area for stack arguments. Its result pieces, including
those of 128-bit integers, must agree at both boundaries. The callee is
nonvariadic, the caller leaves variadic state unbound, and both functions
use only `in` parameters.

A variadic interface uses the same manual register, stack and addressed
endpoints on fixed parameters and the result. The fixed prefix consumes its
automatic ABI slots even when endpoints move. Fixed inputs leave the count
register, other parameters' shadows and the unnamed register channels
available. If the ABI can pass unnamed arguments on the stack, manual slots
must fit entirely before the model's unnamed stack cursor.

LIFO slots such as `"push"` use the manual stack area in declaration order.
The caller places inputs as if pushing in reverse order, collects any
outputs and then releases the area. Variadic fixed parameters use LIFO
input slots with caller cleanup.

Machine-instruction built-ins. Every instruction of the table
`model/mips_instructions.xm` is a built-in named after its mnemonic, with `_`
for each `.`, whose operands are the instruction's in assembler order:
`$::_addu(d, a, b)` is `addu rd, rs, rt`, `$::_lw(v, p[1])` is
`lw rt, 4(base)`, and `$::_c_eq_s(a, b)` is `c.eq.s`. A model can add others
([models.md](models.md#instruction-entries)). `cc --print-instructions` lists
each form with its feature gates and whether it is privileged or volatile, and
names each table entry's built-in or why it has none. Register inputs are
expressions of the instruction's width: `u32` or `i32`, `u64` or `i64` from
MIPS III for an instruction on 64-bit registers, and `f32` or `f64` for an
FPR. For example, `$::_mtc0(0u32, 11);` uses `mtc0 $zero,$11`. An output
names a writable object. Immediates, coprocessor register numbers, selects, codes, and cache
operations are constants of the instruction's range, and bit fields satisfy
its constraints (`$::_ext(d, s, 30, 4)` is an error). Memory operands are
lvalues `*pointer` or `pointer[index]`, whose offset the instruction takes,
and a store's lvalue is writable. A destination that the instruction writes
only in part or on a condition, as for `lwl`, `lwr`, `movn`, `movz`, `ins`,
and `mthc1`, starts as its object's value. This does not read an indeterminate
value. Unwritten bytes that were indeterminate stay indeterminate.
The `$zero` of `div`, `divu`,
`ddiv`, and `ddivu` is no operand: `$::_divu(a, b)`.

Names other than the mnemonic:

| Built-in | Instruction | Needs |
| --- | --- | --- |
| `$::_sqrt`, `$::_abs`, `$::_neg` with `f32` or `f64` operands | `sqrt.s`/`.d`, `abs.s`/`.d`, `neg.s`/`.d`; `$::_neg` of a `u32` is `neg`, which traps | hard float; `sqrt` MIPS II; `f64` not with `-msingle-float` |
| `$::_rfe(in u32 value)` | `jr` through a register with `rfe` in its delay slot; naked functions only (`$::_rfe()` is `rfe` alone) | MIPS I and II |

These have no built-in, and using one is an error that says why: the
assembler macros (`li`, `dli`, and the forms of `addu`, `and`, `teq`, and
others with an immediate that `as` expands), the instructions that link
(`jal`, `jalr`, `bal`, `bltzal`, `bgezal`, and Release 6's `balc`, `jialc`,
and `beqzalc` to `bltzalc`), branches on the FPU condition (`bc1t`, `bc1f`,
their likely forms, `bc1eqz`, and `bc1nez`) and Release 6's overflow branches
(`bovc`, `bnvc`), instructions with an `$fccN` operand (`movt`, `movf`, and
the condition-code forms of `c.cond.fmt`), Release 6's PC-relative loads and
additions (`addiupc`, `lapc`, `lwpc`, `lwupc`, `ldpc`), and Release 6's
`daui`, `dahi`, and `dati`, whose registers must be other than `$zero` or
equal. `$::_wait` needs MIPS32 or MIPS64, though `as` accepts `wait` for
MIPS III.

An instruction whose only effect is its register result is optimized like
arithmetic: equal ones merge, an unused one goes, and one fills a delay slot.
The others stay in order with memory accesses and each other: loads and
stores, coprocessor 0, TLB, cache, `sync`, `syscall`, `break`, `wait`, the
traps (`teq` and the others, and `add`, `addi`, `sub`, `dadd`, `daddi`,
`dsub`, and `neg`, which trap on overflow), FPU control moves, the FPU
compares `c.cond.fmt`, which write the condition, and Allegrex's `mfic` and
`mtic`. Every
coprocessor 0, FCSR, and hardware register read is volatile, since Count,
Random, Cause, the FCSR flags, and the cycle counter change without a write,
and so are Release 6's `auipc` and `aluipc`, whose results depend on where
they are. An exception handler that a trap, `syscall`, or `break` enters from
managed code must preserve every register. Floating-point operations are not
ordered against `$::_ctc1` or `$::_cfc1`. `$::_cache(13, *p)`, Create Dirty
Exclusive on the data cache, leaves undefined bytes in the line of `*p` and
reads no memory, so a load after it may use a value that was read or stored
before it.

`$::_mult`, `$::_div`, `$::_madd`, `$::_mthi`, and the others that write `hi`
and `lo` leave their results there for `$::_mfhi` and `$::_mflo`, which read
the last ones written on the path to them or, without any, what the function
received, as an exception handler that saves them does. Where such a read
follows, a compiled multiplication, division, or remainder, and a call whose
ABI lists `hi` and `lo` in `call_clobbers`, save and restore them, and a
function whose own ABI does not list them returns with the ones it received.

Branch built-ins (`$::_b`, `$::_beq`, and the other comparisons, including
the likely forms and Release 6's compact branches) branch to a label in the
same naked function. The compiler chooses the branch instruction and fills
its delay slot. A naked `goto F;` or `$::_j(F);` jumps to the function
entry with `j F`. The linker checks that the target is in the same 256 MB
region as the instruction after the jump. `$::_jal(F);` also writes the
link to `$ra`, which the clobber contract must allow. Both built-ins are
raw transfers and can also target a compatible global label. Neither sets
up a call. In managed code they and the exits
(`$::_jr`, `$::_eret`, `$::_rfe`, and Release 6's `$::_jrc` and `$::_jic`)
are errors. `$::_jr` and a `goto` through a `label` register take the last
instruction before them that they do not depend on into their delay slot; a
`$::_nop()` written before them stays, and `-fno-delayed-branch` leaves the
slots empty.

An instruction that the CPU has only through an extension that the function's
ISA level lacks, such as Allegrex's `max`, `min`, `bitrev`, `wsbw`, `clz`,
`ext`, `ins`, `movn`, `cache`, and `eret`, is written as `.word` with its
mnemonic in a comment, as the compiler writes its own Allegrex instructions,
so that an assembler without the CPU takes it.

The compiler separates accesses to CP0, TLB, Watch and cache resources
that the hardware does not interlock. The processor selected by `-march`
supplies the hazard stages. The distance in intervening instructions is
the write stage minus the read stage minus one. On both the R4000 and
VR4300, `mtc0` needs two instructions before `mfc0` of the same register.
The VR4300 also needs one before `mfc0` of a different register.
Interrupt sampling needs three after a Status or Cause write, and a
coprocessor use needs four after a Status write. A TLB write needs three
before a load or store. A Watch write needs two.

The compiler counts issued instructions along each path. A branch-likely
slot counts only on the taken path. At a transfer to unknown code, the
jump and its executed slot count toward the earliest possible user.
A return immediately after writing Status therefore needs two NOPs before
the jump. After an EntryHi write the R4000 needs one NOP before the jump
because `tlbp` can be the first instruction at the destination. On the
VR4300, `tlbp` needs only one intervening instruction and the return
already covers the two needed for a load or `mfc0`. A gap for a CP0 or
TLB write stays on the path that issued the write. Release 2 of MIPS32
and MIPS64 can use one EHB instead of NOPs.

A `cache` operation needs two instructions other than loads or cache
operations after a store. For private calls in a compilation group, the
compiler counts the separation guaranteed by every incoming call at
function entry and by every return at a call continuation. An unknown
caller or callee can store in the transfer's slot, so the full distance
applies there. MIPS I `mfc0` results have a load delay. The compiler
assumes instruction fetches run unmapped or through an unchanged mapping.

In managed code a store can read a bound `sp` or `fp` directly when it
immediately consumes the register's value.

Managed MIPS functions can place a scalar in a general or floating-point
register. A scalar or record can also use `"stack"`, `"stack+N"`, or
`"*reg"` as a parameter or ordinary result. The base ABI classifies the
whole signature before manual locations replace individual endpoints.
Stack offsets start after the selected ABI's mandatory argument area.
Slot alignment is limited by the ABI's incoming stack alignment.
Fixed ranges are reserved first, then implicit slots take the first aligned
available range in declaration order. The caller releases the stack area
after collecting outputs. An indirect endpoint uses an incoming general
register to address a separate caller-owned cell. An indirect ordinary
result writes into the addressed object and returns no address.

An `inout` location can use one endpoint in both directions or name separate
endpoints with `"A=>B"`. Register outputs must be writable under the ABI or
an explicit `clobber`. Inputs and simultaneous outputs are checked for
physical register overlap, including the address registers of indirect
channels on input. Unfixed output channels use ABI pointers, including cells
holding records, fixed vectors or integers wider than a register. Automatic
by-value records can occupy several ABI pieces. A record that fits in a general
register can name that register explicitly, with its bytes in address order
starting at the most significant end on big-endian targets. Indirect calls
apply the same rules to the pointed-to function type.

A managed local declared `register u32 word "t4"` uses that physical
register. Bound locals can use compatible allocatable GPRs and FPRs.
On CPUs with paired FPRs, a bound double occupies both words. The
compiler keeps a live local across call setup, clobbers and result
capture, and saves registers the function owes its caller. Bindings of
`zero`, `sp`, `fp`, and `gp` are read-only in managed code. A read of `fp`
observes the register even when the function omits its frame pointer.

A `[[naked]]` function binds every local object to a register and leaves
through a direct jump, `$::_jr`, `$::_eret`, `$::_rfe`, or a `[[musttail]]`
return. Its parameters and result travel in the registers they name or where its ABI
places them, and it can be variadic:

```text
[[naked, clobber("k0", "k1")]]
global void timer_vector() {
    register u32 now "k0";
    $::_mfc0(now, 9);
    now = now + 46875000u32;
    $::_mtc0(now, 11);
    $::_eret();
}
```

Any general or floating register can hold a bound object, including `k0`,
`k1`, `sp`, `ra`, and `gp`.
Temporaries, and the scratch registers that an operation's expansion needs
(such as the address of a global that it stores to, the bits of a floating
literal, or a sign mask), use the registers of the `clobber` list other than
`zero` and `at` that hold no value needed there, and a bound register that the
function writes anyway while its object's value is not needed. A load of a
global into a general register forms the address in that register. A constant,
an address, or the result of an instruction without other effects is formed
where the source writes it, again before each use. A return through the
unchanged incoming link can reuse a clobbered temporary after its last
read. An atomic read-modify-write uses four scratch registers, or six for
compare-exchange. A naked function has no frame. A value that needs
another register, stack storage, a call, a
`return`, or an instruction that writes a register outside its clobbers,
interface, and bound registers (such as `hi` and `lo` for a multiply, which
`clobber("hi", "lo")` permits) is an error. No `clobber` list can name `gp`,
`sp`, or `fp`, which hold compiler state across calls. `[[raw_inline]]`
functions are inlined into it. Other functions call a naked function with
the initial values of `in` and `inout` parameters in their named registers.
After the call the caller takes the result and the final values of `out`
and `inout` parameters from their named registers. The ABI places the other
endpoints, an `out` or `inout` parameter as its channel's address. A call
aligns the stack as the function's ABI requires. On return it keeps every
register outside the function's clobbers and interface. A call to a
`[[noreturn]]` function has no such preservation obligation.

An exception entry can run ordinary code. It saves the registers that the
ABI lets a call change, sets `$sp`, puts a label of its own in `$ra`, and
jumps to the function, which returns to the label:

```text
    ra = exception_entry::resume;
    goto handle_interrupt;
resume:
```

The function saves the registers that its ABI preserves. An ABI entry that
inherits the profile's and leaves the floating registers, `hi`, and `lo` out
of `call_clobbers` ([models.md](models.md)) makes a function with
`[[abi(...)]]` save also those that it or the functions it calls may change,
and none where nothing uses the FPU, multiplies, or divides, so the entry
need not save them. Every call may change the FCSR, whose condition codes
`call_clobbers` cannot name.

`[[musttail]] return f(a);` in a naked function is `j f`: each argument must
already be in the register where `f` receives it, and `f` must return in the
naked function's result register. A naked function whose endpoints are all
registers reserves no `o32` home area, so it cannot jump to an `o32`
function; under `-mabicalls` the jump would need the GOT. Both are
diagnosed.

A variadic definition reads its unnamed arguments through the states of its
ABI. Under `o32` and `n64`, `va_list` is the same state as `arg_area`, the
value C passes for a `va_list`. On `eabi32`, `va_list` is `arg_area`
without a double-precision FPU and a pointer to a record with one.
Under `o32`, `arg_area` (`void *`) is the C `va_start` address. The
definition stores `a0`–`a3` in the 16 bytes that the caller reserves for them,
so the unnamed arguments form one sequence of 4-byte slots in which `f64` and
`i64` values start at a multiple of 8, and the pointer may be passed to a C
function that takes a `va_list`. Under `n64`, `arg_area` is the C `va_list`
in the same way: the definition stores the argument registers of its unnamed
arguments directly below its stack arguments, so that all of them form one
sequence of 8-byte slots; `gp_arg_area` (`u64 *`) has the same address, and
`overflow_arg_area` points at the stack arguments that follow the named ones.
Under `eabi32`, the definition likewise stores the general registers of its
unnamed arguments as 4-byte slots directly below its stack arguments, where
`i64` and `f64` values start at a multiple of 8. Without a double-precision
FPU, every unnamed argument travels in that sequence, and `arg_area` is GCC's
`va_list`. With one, unnamed `f64` values travel in `f12`–`f19`, and GCC's
`va_list` is this record, whose fields hold the states of the same names:

```text
struct va_list_record {
    void *overflow_arg_area;
    void *gpr_top;
    void *fpr_top;
    u8 gpr_offset;
    u8 fpr_offset;
    u8 reserved[2];
};
```

Under `x32` and `x64`, `gp_arg_area` and `fp_arg_area` point at the saved
integer and floating argument registers that follow the named arguments, and
`overflow_arg_area` at the stack arguments that follow them. Their `va_list`
records hold two 16-bit register counts followed by the current stack,
integer and floating argument pointers. A definition that forwards its
unnamed arguments to C selects `o32`, `eabi32`, or `n64`, for example with
`[[abi("n64")]]`.

### Small data

`model/mips.xm` ships the `data_base` entry `mips-gp`
([models.md](models.md#data-base-entries)). While it is selected, writable
objects of at most 8 bytes that the compilation group defines go to `.sdata`,
or to `.sbss` when they start as zero, and code reaches them through `$gp`
with one instruction and a `%gp_rel` relocation. No profile selects it;
`-mdata-bases=mips-gp` or a profile's `data_bases` property does:

```sh
cc -c -O2 -mprofile=vr4300-o32 -mdata-bases=mips-gp input.x -o input.o
```

```text
global u32 frames;                        // .sbss, reached through $gp
global u32 seed = 7u32;                   // .sdata
global u32 table[64];                     // .bss: more than 8 bytes
global const u32 limit = 64u32;           // .rodata: constants stay out
[[section(".sdata")]] global u32 lookup[16];   // opted in
[[section(".data")]] global u32 status = 1u32; // opted out
[[section(".sdata")]] u32 shared;          // defined elsewhere in .sdata
u32 elsewhere;                            // defined elsewhere: full address
```

An entry whose `kinds` list `readonly` or `literal` also places `const`
objects or the compiler's constants, such as string literals.
`-fdata-sections` names the sections `.sdata.NAME` and `.sbss.NAME`. An object
defined in another compilation is reached through `$gp` only when its
declaration names `.sdata` or `.sbss`. GCC's `-G8` objects can share the
window: GCC places its small objects in `.sdata` and `.sbss`, and by default
it reaches an external object of at most 8 bytes through `$gp`, so a Cross
object that such code uses must lie in small data.

While an entry is selected, managed Cross code reads `$gp` and never writes
it: the register is not allocated, calls do not save it, and no register
location of a naked function may name it. A naked function may bind `$gp`,
for example to set it at startup, and then reaches small data at full
addresses. The program sets `$gp` to the address the
linker gives `_gp` before such code runs, and its linker script keeps
`.sdata` and `.sbss` within 32 KiB on either side of `_gp`:

```text
    .data : { *(.data .data.*) }
    . = ALIGN(16);
    _gp = . + 0x7ff0;
    .sdata : { *(.sdata .sdata.*) }
    .sbss (NOLOAD) : { *(.sbss .sbss.*) *(.scommon) }
    .bss (NOLOAD) : { *(.bss .bss.*) *(COMMON) }
```

```text
        lui     $gp,%hi(_gp)
        addiu   $gp,$gp,%lo(_gp)        # daddiu with 64-bit addresses
```

## AArch64

| Triple | Format | Profile | Default ABI |
| --- | --- | --- | --- |
| `aarch64-unknown-linux-gnu` | ELF | `aarch64-linux` | `x` |
| `aarch64-none-elf` | ELF | `aarch64-elf` | `x` |

The AArch64 target describes A64 code with little-endian ELF64 objects and
64-bit pointers. `cc` compiles integer and scalar floating-point code for
it ([AArch64 code generation](#aarch64-code-generation)), `as` assembles A64
into relocatable objects ([invoke.md](invoke.md#assembling)) with the
instructions of `model/aarch64_instructions.xm`
([models.md](models.md#aarch64-instructions)), and `ld` links AArch64
objects into static executables and, with `-pie`, static
position-independent executables ([invoke.md](invoke.md#linking)). A triple
with
`linux` selects the `aarch64-linux` profile and any other `aarch64-*` triple
`aarch64-elf`; the models describe ELF systems, not Darwin's or Windows'
variants of AAPCS64.

| Profile | Triple | CPU | ABI |
| --- | --- | --- | --- |
| `aarch64-linux` | `aarch64-unknown-linux-gnu` | generic (Armv8-A) | `x` |
| `aarch64-elf` | `aarch64-none-elf` | generic (Armv8-A) | `x` |
| `switch` | `aarch64-none-elf` | `-march=armv8-a+crc+crypto -mtune=cortex-a57`, with `-fpie` | `x` |

The `switch` profile follows devkitA64's options for Nintendo Switch
homebrew. It reserves `x18` and rejects `[[thread_local]]` declarations
because the profile defines no thread pointer.

ABIs:

| ABI | Aliases | Use |
| --- | --- | --- |
| `x` | | The Cross ABI: default for global, unresolved, and indirect calls. |
| `aapcs64` | `lp64` | The AAPCS64 C ABI of GNU/Linux and ELF systems. |

Under both ABIs, calls preserve `x19`–`x28`, `x29`, `sp`, the low 64 bits of
`v8`–`v15` (`d8`–`d15`), and FPCR; every other register, NZCV, and FPSR may
change. `x` passes arguments in `x0`–`x15` and then `x19`–`x28`, and in
`v0`–`v7` and then `v16`–`v31`, and returns results in `x0`–`x7` and
`v0`–`v3`; `x16`, `x17`, and `x18` carry nothing. A record of up to four
members of one floating or vector type takes one SIMD and floating-point
register for each member; another record of up to 512 bits travels in
64-bit pieces, a piece that holds only floating members in a SIMD and
floating-point register, and returns in registers up to 256 bits and
otherwise through a hidden pointer in `x0`. Without floating-point
registers (`-mno-fp`), `x` passes floating values in general registers.

With `-fipa-ra`, a direct call of a function that the compilation defines
and that no other definition may replace (one that is not `weak` or naked,
returns once, and is `static` or in code that is not position-independent)
keeps the registers that the function's compiled body leaves unchanged. With
`-fprivate-abi` too, a function that only direct calls of the compilation
group reach takes nothing for an `in` parameter that its body does not read,
and reads, instead of a parameter, a small integer constant that every call
passes it. It returns the 32- or 64-bit integer or pointer cell of an `out`
or `inout` parameter in a register rather than its channel when its body and
every caller only copy the cell in and out around the call: an `inout` cell
arrives where its channel's address would, and leaves there when calls
change that register; the others leave in `x0` beside no result, then
`x1`–`x7` and `x9`–`x15`, and such an `out` parameter takes no register.
Its other parameters, its result, and its preserved registers follow its
ABI.

`aapcs64` passes arguments in `x0`–`x7` and `v0`–`v7`, unnamed ones as named
ones, and returns results in the registers that the same value would take as
the first argument. A homogeneous floating-point or short-vector aggregate
(HFA, HVA) has one to four members of one floating type or one vector width,
counting nested records, arrays, and union members, and no padding; it takes
one register per member. A 64- or 128-bit vector takes a SIMD and
floating-point register. Any other record or vector of up to 16 bytes takes
one or two general registers, starting at an even one when it is 16-byte
aligned, as a 128-bit integer does; a larger one is passed by reference and
returned to an address in `x8`, which takes no argument register. A value
that finds too few registers left goes on the stack, and so do all later
values of its register class; a stack value takes whole 8-byte slots from an
8-byte boundary, or from a 16-byte boundary when it is aligned to 16 bytes
or more. An integer argument narrower than 64 bits leaves the register bits
above it unspecified. Without floating-point registers (`-mno-fp`),
`aapcs64` has no location for a floating value, as GCC rejects such code.
The `va_list` state of `aapcs64` is the address of a record of `__stack`,
`__gr_top`, `__vr_top`, `__gr_offs`, and `__vr_offs`, the five states of
AAPCS64's `va_list`, so a `variadic(void *arguments "va_list")` binding can
be passed to a C function that takes a `va_list`. The Cross ABI `x` has its
own `va_list` record with two 32-bit register counts followed by the
stack, integer and floating argument pointers. Its `gp_arg_area` and
`fp_arg_area` point at the saved argument registers that follow the named
arguments, and `overflow_arg_area` at the stack arguments that follow them.

### AArch64 code generation

For speed, `-fschedule-insns2` uses the tuning CPU's
[`schedule` costs](models.md) to hide scalar instruction latencies.
The generic and Cortex-A53 tunings supply these costs. A tuning with
issue width above two and a positive `address.extra` can also move an
add or subtract of a constant just past the last use of a loop index.
The index must supply a memory address and the updated value must
feed the loop test. The loop must have a straight-line body. A separate
test block may supply the update only if its sole entry is by falling
through from the body. The move must keep or reduce the estimated
cycles, address stalls and other stalls.

For speed, `-fthread-jumps` can give hot loop paths separate copies of a
shared computed goto when the tuning CPU sets `per_site_indirect_prediction`.
The generic, Cortex-A53 and Cortex-A57 tunings set it. The issue costs of
the scalar instructions leading to the jump must fit
`-fthread-jumps-limit`. Zero keeps a single site. The copies execute only
on the original edges. Calls, stores and volatile accesses stay shared.
At speed, `-fregister-allocation` gives priority to the invariant base
of a table load that supplies the destination of an indirect jump with
multiple loop backedges. This helps keep the base in a register even
when the address has a single use in a large loop. If a value live
across the dispatch and a call spills, the allocator also tries ordering
by estimated memory traffic and by the cost of saving values across
calls. It prices a dependent load in units of the issue cost of `ldr`,
using the tuning CPU's load latency. A zero quotient disables these
trials. For a handler-local spill that feeds a load in its defining
block, the retry also prices the dependency on the spill store when
the ordinary split is too expensive. It tries unused volatile registers
preserved by some of the crossed calls, charging a save and reload only
at the calls that clobber each register.
With `-fcprop-registers`, joins on either side of a guard can
share the dispatch value's register when this removes copies both
statically and by estimated execution count. In the traffic trials, a
loop join that gets a register from one backedge can also pass it to
a value live through the dispatch if the join is its only backedge
partner and the register survives all its calls.

With `-fcompare-branch-fusion`, equality tests against zero are
revisited after register allocation. They use `cbz` or `cbnz` when the
flags are dead after the branch and, for speed, its modeled latency does
not exceed that of the compare and conditional branch together.

`cc -S` writes GNU syntax that GNU `as`, LLVM's assembler, and `as` accept,
and `cc -c` assembles it with `as`. Code generation covers:

- integers of 8 to 128 bits, `bool`, pointers, and labels: arithmetic,
  bitwise operations, shifts, comparisons, selection (`csel`),
  multiplication, division and remainder (`sdiv` and `udiv`, with `msub`
  for a remainder), extension, and truncation, and the bit intrinsics
  ([Bit intrinsics](#bit-intrinsics)); a 128-bit integer is a pair of
  general registers, and its operations are sequences on the halves.
  Variable 128-bit division uses normalized digit estimates with 64-bit
  `udiv` and `umulh` from `-O2`; size presets and lower levels use a
  smaller restoring loop;
- `f32` and `f64` (and `fptr`, which is `f64`) in the `s` and `d` views of
  the SIMD and floating-point registers: `fadd`, `fsub`, `fmul`, `fdiv`,
  `fneg`, the floating intrinsics, comparisons as values (`cset`), selects
  (`fcsel`, and `csel` by a floating comparison), and branches, conversions
  to and from integers of every width (`scvtf`, `ucvtf`, `fcvtzs`, and
  `fcvtzu`, after an extension of an integer narrower than 32 bits; out of
  range, where the result is undefined, they saturate), between `f32` and
  `f64` (`fcvt`), and of bits through unions (`fmov` between general and
  floating registers); as arguments and results in SIMD and floating-point
  registers and on the stack, also as the members of homogeneous aggregates
  and the floating pieces of `x`'s records, and through `fmov` in general
  registers where an ABI model of your own places them;
- constants, with `movz`, `movn`, `movk`, or one `orr` of a logical
  immediate; floating constants with `fmov` of an 8-bit immediate, of the
  zero register for +0.0, or of their bits from a general register. Size
  presets use a read-only literal pool when the load and literal together
  take fewer bytes than the register sequence. The tiny code model uses
  a PC-relative load and the small code model uses a page address and load;
- with the `simd` extension, fixed vectors of 8- to 64-bit
  integer, `f32`, or `f64` lanes in SIMD and floating-point registers: lane-wise arithmetic, logic (with `bic` and
  `orn` for a complement), shifts by constants and by lanes (`ushl` and
  `sshl`, by negated lanes for right shifts), comparisons into masks
  (`cmeq`, `cmgt`, `cmge`, `cmhi`, `cmhs`, `fcmeq`, `fcmgt`, `fcmge`, and
  their forms with zero; `cmtst` for lanes other than zero), selects
  (`bsl`, `bit`, `bif`), splats (`dup`, `movi`, `fmov`), other constants
  from the function's literal pool (`adrp` and `ldr`), extracts and
  inserts of lanes (`umov`, `dup`, `ins`; a lane that a variable selects
  through the frame), conversions (`uxtl`, `sxtl`, `xtn`, `fcvtl`, `fcvtn`,
  `scvtf`, `ucvtf`, `fcvtzs`, `fcvtzu`), and by packed shifts and
  comparisons for unsigned byte divisions with byte operands and quotient.
  A truncated expression on promoted byte or halfword lanes can use packed
  narrow addition, subtraction, multiplication, bitwise operations, and
  left shifts. Comparisons of equally extended lanes can produce narrow
  masks directly.
  Other integer divisions, remainders, and multiplication of 64-bit lanes
  compute one lane at a time. Vectors wider than 128 bits occupy successive
  128-bit pieces. Memory accesses to a partial final piece touch only its
  active bytes. The Cross ABI splits vectors of 129 to 512 bits into
  128-bit pieces, and AAPCS64 passes and returns these vectors indirectly.
  Fixed vectors of `i128` and `u128` also use these carriers. Their lane
  operations use the scalar 128-bit integer sequences;
  Vectors pass as
  arguments and results in SIMD and floating-point registers, as members of
  homogeneous short-vector aggregates, on the stack, and in general
  registers where an ABI model of your own places them;
- loads and stores of every integer width, signed and unsigned, of `f32`
  and `f64`, and of vectors, in frame slots, global objects, and through
  pointers, with immediate offsets, scaled indexes, and the low 12 bits of a
  symbol, and pairs of them (`ldp`, `ldpsw`, `stp`) and their pre- and
  post-indexed forms;
- addresses of objects, functions, and labels in the small code model:
  `adrp` and `add`, and under `-fpic` a load from the GOT for a symbol that
  another module may preempt. `-mcmodel=tiny` uses `adr` and PC-relative
  literal loads with a signed 1 MiB reach. `-mcmodel=large` materializes
  full 64-bit symbol addresses with `movz` and `movk`, calls through a
  register, and uses absolute jump-table entries. It requires static,
  position-dependent code;
- records and arrays as values: whole copies, 16 bytes at a time in a `q`
  register and the rest in 8, 4, 2, and 1 bytes, at any alignment, and
  arguments and results in general registers, on the stack, by reference,
  and to a result address, as the ABI places them. Transfers of 8 KiB or more
  use inline loops. x86-64 also uses inline loops for these record transfers
  through its stack and indirect ABI channels;
- branches and loops, computed `goto`, and `global label`s; conditional
  branches beyond their instruction range use nearby trampolines and
  unconditional branches; a dense `switch` may dispatch through a jump
  table whose entries are their blocks' offsets from the table, so its data
  needs no absolute relocation (`cmp` and `b.hi`, `adrp` and `add`,
  `ldrsw`, `add`, and `br`). The table load zero-extends a 32-bit
  index as part of the scaled address. At a speed goal, equal estimated
  cycles favor the ladder when the table would increase code and data
  size;
- direct and indirect calls, `[[musttail]]` calls, and functions that never
  return, under `x`, `aapcs64`, and ABI models of your own: arguments,
  results, and `out` and `inout` parameters of the types above, in general
  registers and on the stack, also as the pieces that a model splits a
  value into;
- variadic calls and definitions using model-defined state, including the
  AAPCS64 five-field `va_list` and forwarding it to C, and general-register
  shadows and hidden counts specified by ABI models;
- atomic integer and pointer loads, stores, exchange, compare-exchange,
  fetch operations, compound updates, and fences for aligned 8-, 16-, 32-,
  and 64-bit objects, using A64 acquire/release accesses and exclusive loops;
  with the `lse` feature (`-mlse`, or `-march=armv8.1-a` and later),
  exchange, compare-exchange, and fetch add, subtract, and, or, and
  exclusive or use `swp`, `cas`, `ldadd`, `ldclr`, `ldset`, and `ldeor`
  with the requested ordering, and only compound updates that compute their
  replacement keep exclusive loops. Aligned 128-bit integer atomics use
  `casp` with LSE and paired exclusive loads and stores on base A64. A
  128-bit atomic load needs writable memory, including for a const-qualified
  object. `f32` and `f64` atomics use the integer instructions of their
  width on the value's bits, and a compare-exchange compares the bits;
- thread-local objects in ELF executables through `tpidr_el0`. Without
  `-fPIC`, including with `-fPIE`, definitions use local-exec. Other
  objects use initial-exec, which `ld` relaxes to local-exec. An explicit
  `tls_model` takes precedence.
- `[[naked]]` functions with automatic or direct register endpoints.
  Under AAPCS64, for example, an initial `u32` and `f64` name `w0` and
  `d0`. A naked `[[musttail]]` emits a `b` to a callee whose argument
  registers already hold the values. A linker veneer or PLT entry may
  overwrite `x16` and `x17` (IP0 and IP1). The compiler rejects arguments
  in these registers when the target can be preempted or the branch may
  need a veneer, including jumps to external definitions;
- managed manual interfaces and the machine instruction built-ins
  (`$::_name`) of the instruction table;
- `$::patch` values, each in one naturally aligned writable cell.

AArch64 register inputs of type `x` or `w` use `xzr` or `wzr` for a zero
constant. Register fields that encode the stack pointer at number 31 do
not have that choice. Managed code can observe `sp`, `x29`, and the zero
register through read-only bindings, including their 32-bit views.
`$::_mrs(value, reg)` and `$::_msr(reg, expression)` take the 16-bit system
register encoding as a constant. For example, `$::_msr(0xda21, 0u64);`
writes zero to FPSR (`s3_3_c4_c4_1`).

Manual locations overlay the complete ABI placement on definitions, direct
calls, and function pointer calls. A fixed-size value can travel on the
stack or through a channel addressed by a 64-bit general register.
`stack+0` begins at entry `sp` after any model-defined home area. Fixed
offsets reserve naturally aligned byte ranges. `stack` and LIFO cells take
available aligned ranges in declaration order, followed by the ordinary
result. Each LIFO cell starts above the preceding LIFO cell. A paired location selects the input and output separately.
Automatic `out` and `inout` locations carry distinct cell pointers.
Callee cleanup releases the complete rounded area. Variadic calls and
interfaces with stack outputs require caller cleanup.

On variadic interfaces, named locations overlay their original placements.
Unnamed registers, hidden state, and the initial overflow offset follow the
ABI. A manual stack cell must fit in the named area when unnamed arguments
can spill. A mandatory tail transfer uses the incoming area and forwards
compatible result and parameter output channels.

For an optional sibling call, AArch64 checks whether a local address
can escape on a path to the call, including through the call itself.
A path that passes a local address elsewhere and returns independently
does not prevent the transfer. With `-fshrink-wrap`, a sibling transfer
can bypass the prologue and epilogue when its path does not use the
frame or any register the frame protects.

A local object may have alignment greater than 16 bytes. When a call or
record transfer requires an aligned frame slot, the function saves a frame
record and aligns the stack pointer. Other locals can use rounded addresses
within their slots.

With `-fmachine-combine`, an operation and an operand of its block that only
it reads, with no call between them, become one instruction: a multiply
added or subtracted (`madd`, `msub`); a shift by a constant as the second
operand of `add`, `sub`, `and`, `orr`, and `eor`; a complement as the second
operand of `and`, `orr`, and `eor` (`bic`, `orn`, `eon`); an `and`, a sum, or
an extension compared for equality with zero, and a negation compared for
equality (`tst`, `cmn`); a field of a right shift, cut by a contiguous low
mask, or taken from a left shift or an extension (`ubfx`, `sbfx`); and
selects of constants that differ by one or of 0 and -1, of a value and an
increment, negation, or complement, or as a comparison's zero extension and
its negation (`cset`, `csetm`, `cinc`, `csinc`, `csneg`, `csinv`). The option
also selects the 64-bit product of two 32-bit values that extend alike, or
of one and a constant that such an extension keeps, alone or added or
subtracted (`smull`, `umull`, `smaddl`, `umaddl`, `smsubl`, `umsubl`).
A pointer addition with a non-power-of-two stride that fits the signed
or unsigned index word can use `smaddl` or `umaddl` respectively. The
option also selects an index that extends a 32-bit value in the access
(`[x0, w1, uxtw #2]`), the zero register as stored data and as a `csel`
source, a narrow load whose
only use extends it as one extending load, and no extension or low mask of
a value whose register already holds the result. For vectors, it selects
products that are added or subtracted (`mla`, `mls`); `cmtst` of an `and`'s
operands for its lanes other than zero; unsigned comparisons (`cmhi`,
`cmhs`) where both operands flip their sign bits, as vectorized unsigned
orderings do; the sum of every lane of a vector, which a chain of lane
extracts and additions spells, as `addv` or `addp`, and with floating
reassociation `faddp`; the and, or, or exclusive or of every lane, by halves
of the vector (`dup` of the high half and the operation on the `d` view)
and then of a general register (`fmov` and the operation with a shifted
operand); the minimum or maximum of every integer lane of up to 32 bits,
which a tree of selects of comparisons spells (`uminv`, `umaxv`, `sminv`,
`smaxv`, and for two lanes `uminp`, `umaxp`, `sminp`, `smaxp`); a test
whether any lane is nonzero, an or of every lane that a
test for zero reads, as `umaxp` and a test of its bits, or `cbz` in a
branch; a product of floating lanes by a splat of a scalar or of another
vector's lane as a product by that element (`fmul v0.4s, v1.4s, v2.s[1]`,
and `fmla` or `fmls` under contraction); a store of one lane as a store of
the lane (`str` of the `b`, `h`, `s`, or `d` view for lane 0, `st1
{v0.s}[1]` at a base register); and a splat of a load that only it reads as
a load of every lane (`ld1r`). Under
`-ffp-contract=fast`, which `-ffast-math` implies, a floating multiplication
added or subtracted rounds once with its user (`fmadd`, `fmsub`, `fnmsub`,
and for vectors `fmla` and `fmls`).

With `-fcompare-branch-fusion`, a branch on a 32- or 64-bit value's equality
with zero, on a sign, on one bit that an `and` keeps, or on a `bool` tests
the register (`cbz`, `cbnz`, `tbz`, `tbnz`). A branch on a chain of up to
four comparisons joined by `&&` or by `||`, and with
`-fcompare-select-fusion` a select on one, compares the first and the others
conditionally (`ccmp`, `ccmn`, `fccmp`, `fccmpe`). A comparison with a folded
operand, such as a mask tested with `tst`, can lead the chain. With
`-fmachine-combine`, a select preserves the high zero bits common to its
inputs. With `-fmachine-combine`, logical operations on a variable mask
`(1 << n) - 1` can invert a shifted all-ones register using `bic`,
`orn` or `eon`. At speed goals the inverted operation must cost no more
latency than the subtraction and original logical operation together.
A branch comparing two registers can use `subs` when its successor
needs their difference and the other edge can discard it. After allocation,
`-fcprop-registers` can omit a copy between 64-bit registers known equal
on a branch edge. A word arithmetic or bitwise instruction can read the
original register directly when it overwrites the copy or is its last
reader. A word copy can also disappear when its low bits are already in
place and a direct call clobbers the full register before any wider read.
Before register allocation, `-fcprop-registers` propagates copies and joins
whose incoming values all name the same virtual register. At speed goals
with register allocation, a loop update in a leaf function can share
the register preferred by its backedge partner, including a return
register. At speed goals, `-fschedule-insns` can order the reads of a
loop's carried word so the word, one of its derived arguments, and the
direct call's result share a register.
It can also compute an independent integer result before a call so an input
used by that call stays in its incoming argument register.
`-fmachine-cse` and
`-fmachine-load-cse` merge equal operations and loads of a block, such as
the division of a quotient and its remainder, `-fmachine-dce` removes values
that nothing reads, and `-fmove-loop-invariants` moves constants out of
loops while registers remain. With `-fmachine-cse`, a hoisted integer
constant can reuse a matching value in the loop's preheader.
For speed in a loop with a single back
edge and no calls, constants on the straight path to that edge have
priority for those registers. A loop with direct private calls can also
keep a multi-instruction integer constant in a spare volatile register
that those calls leave intact under `-fipa-ra`.
At speed goals, the pass can also move a multi-instruction jump table
address out of a loop with calls. It compares the estimated cost of
repeated address formation both with saving and reloading it around
each call and with storing it once and reloading it at every dispatch.

At speed goals, `-fdiv-by-constant` compares the cost of signed and
unsigned 32- and 64-bit division and remainder by a constant with that
of an exact reciprocal sequence. The tuning CPU's divide latency for
the operand width takes precedence over its general divide latency.
The high half of a product uses `smull` or `umull` and a shift for
32-bit operands, and `smulh` or `umulh` for 64-bit operands.
`-fmachine-combine` can include the next right shift in the extraction
of the high word. At `-Os` and `-Oz`, the compiler keeps the divide
when a reciprocal would require a multiplication.

For unsigned dividends known to fit 32 bits, `-fmachine-combine` can
also select an exact reciprocal with a single `umulh`. When replacing
a hardware divide, it accounts for width-specific latency, occupancy
and early termination from known leading zeros. When the reciprocal
interval permits it, a 32-bit `msub` reads the divisor from the low
word of the same multiplier, saving a register.

The vectorizers (`-ftree-loop-vectorize`,
`-ftree-slp-vectorize`, `-ftree-early-exit-vectorize`) form 128-bit vectors
where the packed operations cost less than the scalar ones, but not where
A64 computes them a lane at a time, as a multiplication of 64-bit lanes or
an integer division. The loop vectorizer packs contiguous stores of select
trees. It uses integer minimum and maximum instructions where available,
and otherwise selects lanes using a comparison mask. Floating selects
preserve the chosen operand's NaN payload and signed zero. With floating
reassociation disabled, a reduction can compute its independent terms
in packed lanes and add them to the scalar accumulator in source order.
With `-freorder-blocks`, blocks that only jump are bypassed,
blocks are laid out by static branch frequencies so that a
loop tests at its bottom, and when optimizing for speed a jump to a block
that only compares and branches takes a copy of that test. A detached
loop body and its latch test can move after the new entry guard when
the other paths keep their fallthroughs.
A loop reached from a conditional exit can instead put its test before
the body and copy it onto the back edge, so the exit falls through to
the test.

After register allocation, `-fpeephole2` joins two loads or two stores of
4, 8, or 16 bytes at adjacent addresses from one base into one `ldp`,
`ldpsw`, or `stp`, of general or of SIMD and floating-point registers and
of the frame homes of spilled values, where nothing between them is a call,
writes the base or what they read or write, or is a store that may overlap
them; a volatile or atomic access keeps its own instruction. An addition of
an immediate to the base register of an access of its block becomes the
access's writeback, `[x0], #16` after the access or `[x0, #16]!` before
it, and a loop's pointer update first makes the accesses that follow it
address the updated pointer. With `-fschedule-insns`, a load moves next to
an earlier one, and a store next to a later one, that such a pair takes.

The AArch64 profiles declare the IEEE default floating environment: FPCR
masks every exception, keeps denormals, and does not substitute the default
NaN (FPCR.DN clear). Code that runs with traps or flushing needs a profile
that declares them ([models.md](models.md#profiles)); under one, an
operation that may trap stays where the source executes it. The relational
operators compile to `fcmpe`, which raises the invalid-operation exception
for every NaN; `==`, `!=`, and the truth value of a floating operand use
`fcmp`, which raises it only for a signaling NaN. An invalid operation
produces the positive quiet NaN 0x7fc00000 for `f32` and
0x7ff8000000000000 for `f64`. An operation or conversion with a NaN operand
produces that NaN, quieted, with its sign and the leading bits of its
payload; of two NaN operands, the first signaling one, otherwise the first
one, so `+` and `*`, whose operands the compiler may swap, give either one.
Compile-time evaluation produces the same NaNs. At run time, multiplication
or division by one, addition of negative zero, and subtraction of positive
zero may return the NaN operand unchanged, even a signaling NaN, when the
floating environment and exception behavior allow the operation to be
omitted ([invoke.md](invoke.md)), and a NaN from a negated operand may keep
the sign it had before the negation. Unary `-`, `$::fabs`, and
`$::copysign` change only the sign bit (`fneg`, `fabs`, and for
`$::copysign` a `tst` of the sign and `fcsel`), and `$::sqrt` on hardware
`f32` and `f64` is `fsqrt`.
`$::fmin` and `$::fmax` are `fcmp`, `fccmp`, and `fcsel`, which keep the
chosen operand's bits; under a profile that traps the invalid-operation
exception, two `fcmp` and two `fcsel`; with `-ffinite-math-only` and
`-fno-signed-zeros`, which `-ffast-math` gives, `fminnm` and `fmaxnm`.

A function keeps a 16-byte aligned stack and saves the registers that its
ABI preserves and its code changes, such as `x19` and `x20` when it passes a
seventeenth and eighteenth argument under `x`, and `d8`–`d15` when floating
values live across calls in them. Calls keep only those low halves, so a
128-bit vector that lives across a call is in another register or in its
frame home there. With `-fno-omit-frame-pointer` (`-O0`), a
function with frame storage or calls also keeps a frame record
(`stp x29, x30` and `mov x29, sp`); with `-fomit-frame-pointer`, it keeps
none and saves `x30` with the other registers where it makes a call other
than a tail call. Stack allocation never moves `sp` more than 4 KiB below
the last address the function or its callers wrote without writing to the
new stack: fixed frames and dynamic storage are probed one 4 KiB step at a
time, so that a guard page stops a stack overflow, and at a call `sp` is at
most 1 KiB below the last write. A frame may be up to 2 GiB.
The default unwind entry and `-g` describe the frame with CFI. Debug
information also gives line rows and the places of variables. `-ffunction-sections`, `-fdata-sections`,
`[[section]]`, `[[weak]]`, and `[[visibility]]` apply as on the other ELF
targets.

`-fregister-allocation` assigns integer values to general registers and
floating values to SIMD and floating-point registers, with spill homes and
reloads when needed. With allocation disabled, values use
frame homes and short-lived register temporaries. An indirect call uses an
allocated general register. A frame slot that a load or store cannot reach
from `sp` normally uses `x16`. With `x16` as a fixed operand the compiler
chooses a free temporary from `x9`–`x17`. Reserving `x16` diagnoses an
access that needs it. `-mstrict-align` splits integer and floating accesses below their
proven alignment into aligned byte, halfword, or word accesses, copies
records in the units that their alignment allows, and loads and stores a
vector below its alignment as bytes (`ld1` and `st1`); the vectors of a
vectorized loop keep the alignment of their elements. This
covers packed members and underaligned typedefs and permits bare-metal
execution with the MMU off. With `-mno-strict-align` (the default), scalar
and vector accesses may use unaligned loads and stores and require memory
that permits them.

Variable-length arrays use a stable frame base while their storage adjusts
`sp`; leaving their scope restores `sp`. The address intrinsics read `x30`
captured at entry and the current `sp`, respectively. A variable-length
allocation checks its bound and size and traps on an invalid bound or overflow.

Each integer `$::patch` expression from 8 through 64 bits has one
naturally aligned writable ELF cell. Copies within a function read the
same cell. An optional sink receives its address, and an address-width
initializer can contain a symbol plus an addend.

AAPCS64 passes and returns scalar `f128` in Q registers. Its arithmetic,
including `$::sqrt`, comparisons, and numeric conversions expand inline using
integer operations.
Arithmetic rounds to nearest with ties to even. Results follow the profile's
denormal-flushing rule. An operation that must reproduce an enabled floating
trap under strict or maytrap behavior is diagnosed.
With `-mno-fp`, the same integer operations implement `f32` and `f64`, and
the Cross ABI transfers all three formats in integer registers or on the stack.
The shipped AAPCS64 model requires FP registers for floating parameters and
results. Software floating-point operations do not set FP status flags.

`cc` reports the following with an error at their source location instead:
`f80` values, vectors without the `simd` extension, scalable
vectors, by-value vector
arguments and results larger than the ABI model's 65,535-bit width limit,
and a `[[musttail]]` call
whose stack arguments exceed the incoming area, whose by-reference record
copies have no surviving storage, whose register preservation or result
channels are incompatible, or that leaves bound variadic state. A tail
transfer can forward an unchanged input in a caller-preserved register.
An indirect return forwards the incoming result address. Variadic state that saves SIMD registers
requires the `fp` target feature. Mach-O and
COFF triples (`aarch64-apple-darwin`, Windows) have no code generator.

Target options:

| Option | Values |
| --- | --- |
| `-march=`, `-mtune=` | A `cpu` model entry ([models.md](models.md#cpu-entries)), listed by `cc --print-cpus`; `-march` also takes `+FEATURE` and `+noFEATURE` modifiers, as in `-march=armv8-a+crc+crypto`. |
| `-mFEATURE`, `-mno-FEATURE` | The extensions of GCC's AArch64 feature modifiers, such as `fp`, `simd`, `crc`, `crypto`, `aes`, `sha2`, `lse`, `fp16`, `dotprod`, `sve2`, and `sme2`, and the architecture levels `armv8-a` to `armv9.8-a` (see `--print-options=target`) |
| `-mstrict-align`, `-mno-strict-align` | Split underaligned integer, floating, and vector accesses; disabled by default. |
| `-mrisc-cisc-balance=` | `0` to `100`; the AArch64 profiles set `0`. |

Each architecture level is a feature that requires the level before it and
enables the extensions that GCC's `-march` of the level enables: `armv8-a`
enables `fp` and `simd`, `armv8.1-a` also `lse`, `crc`, and `rdma`, and
`armv9-a` also `sve2` and what it requires. `armv9.7-a` and `armv9.8-a` are
Clang's levels. Disabling an extension keeps the level, as in GCC:
`-march=armv8.1-a+nolse` keeps `armv8.1-a`, `crc`, and `rdma`, and
`-march=armv8-a+nofp` keeps only `armv8-a`. An extension requires what GCC
gives it, so disabling one disables the extensions that require it, as
`-mno-simd` disables `dotprod` and `sve`. As in GCC, `crypto` requires `aes`
and `sha2`, and disabling it also disables `sm4`; `sve2-aes`, `sve2-bitperm`,
`sve2-sha3`, and `sve2-sm4` likewise name `sve2` with `sve-aes`,
`sve-bitperm`, `sve-sha3`, and `sve-sm4`; selecting `fp16fml` also enables
`fp16`, and disabling `fp16` also disables `fp16fml`, while `armv8.4-a`
enables `fp16fml` without `fp16`.

`model/aarch64.xm` ships an entry for each architecture level, for every
CPU name that GCC or Clang accepts for AArch64, such as `cortex-a57`,
`cortex-a76`, `neoverse-v2`, `apple-m1`, `thunderx2t99`, `a64fx`, and
`oryon-1`, with their other names, such as `ares` for `neoverse-n1` and
`cobalt-100` for `neoverse-n2`, and for GCC's big.LITTLE pairs, such as
`cortex-a57.cortex-a53`, which take their big core's entry. `generic` is
`armv8-a`. Where GCC and Clang give a CPU different extensions, its entry
has those that both give it: Clang lists `aes` and `sha2` for Arm's
Cortex-A cores, which have them only as an option, and GCC does not, so
`-march=cortex-a57` enables `crc` and not `crypto`; GCC lists Apple's M
series with their architecture levels only. A modifier adds a feature, as in
`-march=cortex-a57+crypto`. A CPU that adds features to another of its line
inherits that CPU and takes the features from an entry named `ext-` and its
own name. The CPUs that LLVM schedules with one model inherit an entry
named `pipeline-` and the model's name, which gives LLVM's issue width;
the Cortex-A57 model's entry also sets a 16-byte function alignment, and
the architecture levels and `generic` tune like LLVM's generic CPU, whose
model is the Cortex-A510's. No AArch64 instruction has costs, so
`cc --print-costs` lists none.

## PowerPC

| Triple | Format | Profile | Default ABI |
| --- | --- | --- | --- |
| `powerpc-unknown-linux-gnu` | ELF | `powerpc-linux` | `x` |
| `powerpc-none-eabi` | ELF | `powerpc-eabi` | `x` |
| `powerpc-none-eabi` | ELF | `gamecube` | `x` |
| `powerpc-none-eabi` | ELF | `wii` | `x` |
| `powerpc-none-eabi` | ELF | `wiiu` | `x` |

The PowerPC target describes 32-bit big-endian processors of the 6xx and 7xx
families. `as` assembles their instructions into ELF32 objects
([invoke.md](invoke.md#assembling)) with the instructions of
`model/powerpc_instructions.xm`
([models.md](models.md#powerpc-instructions)), and `ld` links them into
static executables, including PIE ([invoke.md](invoke.md#linking)). `cc -S` writes
GNU-syntax assembly and `cc -c` produces big-endian ELF32 objects.

For example, save this function in `scale.x`:

```x
global f64 scale(i32 x, f64 factor) {
    return (f64)x * factor;
}
```

```sh
cc -target powerpc-unknown-linux-gnu -mabi=sysv_ppc -O2 -g -c scale.x -o scale.o
cc -target powerpc-none-eabi -mabi=eabi_ppc -O2 -S scale.x -o scale.s
```

`-mdata-bases=ppc-sda,ppc-sda2` selects small data. `ppc-sda` puts writable
objects of up to eight bytes in `.sdata` or `.sbss`, reached from `r13`;
`ppc-sda2` puts constants and literals of up to eight bytes in `.sdata2`
or `.sbss2`, reached from `r2`. This includes declarations of objects
defined in another compilation group: use the same selection throughout.
An explicit section overrides automatic placement. A load, store or
address calculation can then use one instruction with `@sda21`. Before
calling such code set `r13` to `_SDA_BASE_` and `r2` to `_SDA2_BASE_`;
keep each area within 32 KiB on either side of its base. A naked function
that binds either selected register uses full addresses throughout.

`b` and `bl` reach 32 MiB in either direction, less one instruction
forward. For more distant targets `ld` inserts a nearby thunk that loads
the address in `r12`, copies it to `ctr` and jumps with `bctr`, preserving
the return address. Handwritten callers must allow for those clobbers.
Conditional branches still have to reach their targets directly.

`-march=CPU` selects the processor: `generic`, `601`, `603`, `603e`, `604`,
`604e`, `740`, `750`, `g3`, `750cl`, `gekko` (Nintendo GameCube), `broadway`
(Wii), or `espresso` (Wii U). Its features are `hard-float`, `fp-graphics`
(`fres`, `frsqrte`, `fsel`, and `stfiwx`), and `paired` (paired singles,
quantized loads and stores, and `dcbz_l`), which `-mFEATURE` and
`-mno-FEATURE` adjust. The Linux and EABI defaults use `750`.

ABIs:

| ABI | Aliases | Use |
| --- | --- | --- |
| `x` | | The Cross ABI: default for global, unresolved, and indirect calls. |
| `sysv_ppc` | `ppc-sysv` | The System V C ABI of 32-bit GNU/Linux. |
| `eabi_ppc` | `ppc-eabi` | The embedded C ABI of bare-metal toolchains such as devkitPPC. |

Under every ABI, calls preserve `r14`–`r31`, `f14`–`f31` without the second
half of a paired single, and `cr2`–`cr4`; `r1` is the stack pointer, and `r2`
and `r13` are reserved. `sysv_ppc` passes integers in `r3`–`r10`, 64-bit ones
in a pair that starts at an odd-numbered register, floating values in
`f1`–`f8`, and records by reference; it returns values in `r3`, `r4`, and
`f1`, and records through a hidden pointer. The two words at the caller's
stack pointer belong to the frame chain and to the callee's return address.
`eabi_ppc` differs in the stack's alignment, 8 bytes instead of 16, and
returns records of up to 8 bytes in `r3` and `r4`. `x` passes floating values
in `f1`–`f13`, a record of up to four members of one floating type in a
register for each, and other records of up to 16 bytes in general registers,
and returns up to 16 bytes in `r3`–`r6` or `f1`–`f4`.

On CPUs without `paired`, a fully custom function saves a floating
register as a 64-bit double. With `paired`, the compiler diagnoses a
function that would need to save both the double and the second lane.
Frame setup and teardown use a free register among `r0`, `r11` and `r12`.
Distant stack accesses need `r12` or `r11` free of fixed operands. If the
interface and register reservations leave no suitable temporary for an
operation, the compiler diagnoses it. A model can specify the caller link
word and back chain independently. The back chain needs a distinct word
at a signed 16-bit offset from the stack pointer.

The generator supports integers through 64 bits, `f32` and `f64` with
`hard-float`, records and arrays, static data, switch tables, direct and
indirect calls, sibling calls and `[[musttail]]`, variable-length arrays,
machine instruction built-ins, constrained `[[naked]]` functions, debug
information and call-frame directives. A 64-bit integer occupies two
general registers, high word first. Integer conversions to and from the
floating registers use a stack slot. The same slot lets integer word
accesses transfer packed floating values that lack four-byte alignment.
Naturally aligned 8-, 16- and 32-bit
atomics are lock-free; a read-modify-write reserves a word with `lwarx`
and retries `stwcx.` on failure. A byte or halfword update preserves the
other bytes of that word. On `espresso` (Wii U), the CPU fact
`dcbst-before-stwcx` makes the compiler issue `dcbst` on the reserved
line immediately before each `stwcx.` so other cores see the store.
Select it with `-march=espresso`; `-mtune` alone affects scheduling and costs.

`740`, `750`, and the CPUs after them in the list above supply
[`schedule` costs](models.md#cpu-entries), which `-fschedule-insns` and
`-fschedule-insns2` use at speed goals; the other CPUs supply none, and their
instructions keep the order of selection. A function saves four or more
registers up to `r31` with `stmw`, and three at `-Os` and `-Oz`. These two
presets share one return, which restores them with `lmw`; the others restore
them with separate loads at each return.

For `sysv_ppc`, a variadic call sets `cr1eq` if it uses floating argument
registers and clears it otherwise. A definition can bind `va_list` as a
`void *` pointing to the System V record: the one-byte counts `gpr` and
`fpr` of argument registers already used, two bytes of padding, then the
`overflow_arg_area` and `reg_save_area` pointers. The same layout applies
to `eabi_ppc`. Under `x`, the `va_list` record holds two 32-bit register counts
followed by the stack, integer and floating argument pointers.
The `gp_arg_area` and `fp_arg_area` states point to the first
unnamed arguments in the saved register banks and `overflow_arg_area`
points to the unnamed stack arguments.

ELF thread-local objects use local-exec or initial-exec addressing. On
entry, `r2` must point 0x7000 bytes past the start of the current thread's
TLS block. A profile that uses `r2` for small data cannot also use TLS.
See [ELF thread-local storage](invoke.md#linking) for the model selection.

`-fPIE` and `-fPIC` select position-independent code. A function that needs
the GOT uses `bcl 20,31` and the link register to form its address in an
allocated register. Local and external addresses use GOT-relative loads.
Calls through the secure PLT pass the GOT address in `r30`. With
`-fno-plt`, indirect calls through CTR replace PLT calls. A tail call
through the GOT jumps through CTR after restoring the caller's registers.
Jump table entries are offsets from the table. A GOT offset must fit a
signed halfword. Disable small-data bases with `-mdata-bases=none` when
selecting PIC. Naked functions cannot use the managed GOT setup.
Use GNU ld with `--secure-plt` for a dynamically linked PIE or shared object.

The Cross ABI passes an `i128` or `u128` as four 32-bit words, most
significant first. Arguments use the remaining registers through `r10`
and continue on the stack. Results occupy `r3` through `r6`. The compiler
expands operations on these integers inline, including division, remainder
and conversions. The two C ABIs pass each such argument by address
in a caller-owned copy. For a result the caller supplies its address as
the first argument in `r3`. Memory holds the most significant word first.

Integer and `f64` vectors, software floating point and atomics wider than
32 bits are unsupported.

### Paired singles

With `paired` and a `known_registers` entry for a GQR whose load and
store types are both `f32`, one floating register holds two `f32` lanes.
Lane zero has the lower address. Wider vectors use successive pairs.
When a single-precision load or arithmetic result supplies both lanes,
it can define the pair without a separate broadcast.
For example:

```text
typedef f32 pair [[vector_size(8), aligned(4)]];
typedef f32 quad [[vector_size(16)]];
global quad scale(quad x, f32 c, quad y) { return x * (quad)c + y; }
```

The `x` ABI passes pairs in the same `f1`–`f13` sequence as scalars and
returns them in `f1`–`f4`. A four-lane vector takes two registers. Excess
arguments use the stack. Neither PowerPC C ABI passes or returns vectors.
Arithmetic uses `ps_*` instructions, including multiply-add when contraction
is enabled. Word-aligned `psq_l` loads are exact. Because `psq_st` flushes
subnormals, the compiler uses it only when neither lane can be subnormal.
Other stores use scalar stores, and plain copies can use `lfd` and `stfd`.
An ordered sum or dot product can load pairs and still add each lane to
the accumulator in source order with `fadds` followed by `ps_sum0`. This
does not require `-ffast-math`.

The sign test `x >= 0.0f32 ? a : b` can use `fsel` or `ps_sel`: both
zeros select `a`, and a NaN selects `b`. Comparing two arbitrary values
by subtracting them first requires fast math, since the difference can
flush to zero or be unordered even when both operands compare equal.

`psq_l` can convert a byte or halfword directly to `f32`; `psq_st` can
truncate `f32` and store it as a byte or halfword. A direct conversion
must be in range. A conversion through `i32` can wrap when narrowed, so
it cannot in general use this saturating store. Both instructions can
operate on one element or on two consecutive elements.

The GQR store type occupies bits 0–2 and the load type bits 16–18, counting
from the least significant bit. Types 0, 4, 5, 6 and 7 mean `f32`, `u8`,
`u16`, `i8` and `i16`. For integers, the signed six-bit scale in bits 8–13
multiplies by a power of two before storing; the load scale in bits 24–29
divides by a power of two. For example, `gqr1=0x02060206` lets a load
compute `(f32)*p * 0.25f32` from an `i8` and a store compute
`(i8)(x * 4.0f32)`. Declare only values maintained by the program.

### GameCube and Wii

Select `-mprofile=gamecube` for Gekko or `-mprofile=wii` for Broadway.
Both use the Cross ABI and both small-data bases. The compiler produces
ELF objects; `ld --oformat=dol` links them into a console executable.
For example, save this as `main.x`:

```x
global volatile u32 count = 1u32;
global void run() { count = count + 1u32; }
```

Save the following as `start.s`. It assumes a loader with floating point
enabled, MEM1 mapped at `0x80000000` and room for the stack below
`0x81800000`. HID2 bits 0 and 2 enable quantized accesses and paired
singles. The profiles assume FPSCR[NI] (flush denormal results) and
fixed GQR0, GQR2, GQR3, GQR4 and GQR5 for unscaled `f32`, `u8`, `u16`,
`i8` and `i16` respectively. Set them before calling compiled code:

```text
        .text
        .globl _start
_start:
        lis    %r1,0x8180
        addi   %r1,%r1,-32
        lis    %r13,_SDA_BASE_@ha
        addi   %r13,%r13,_SDA_BASE_@l
        lis    %r2,_SDA2_BASE_@ha
        addi   %r2,%r2,_SDA2_BASE_@l
        mfspr  %r3,920
        oris   %r3,%r3,0xa000
        mtspr  920,%r3
        isync
        li     %r0,0
        mtspr  912,%r0
        lis    %r0,4
        ori    %r0,%r0,4
        mtspr  914,%r0
        lis    %r0,5
        ori    %r0,%r0,5
        mtspr  915,%r0
        lis    %r0,6
        ori    %r0,%r0,6
        mtspr  916,%r0
        lis    %r0,7
        ori    %r0,%r0,7
        mtspr  917,%r0
        mtfsb1 29
        li     %r0,0
        lis    %r3,__bss_start@ha
        addi   %r3,%r3,__bss_start@l
        lis    %r4,_end@ha
        addi   %r4,%r4,_end@l
1:      cmplw  %r3,%r4
        bge    2f
        stw    %r0,0(%r3)
        addi   %r3,%r3,4
        b      1b
2:      bl     run
3:      b      3b
```

```sh
cc -mprofile=gamecube -O2 -c main.x -o main.o
as -target powerpc-none-eabi -march=gekko start.s -o start.o
ld --oformat=dol start.o main.o -o main.dol
```

For Wii use `wii` and `broadway` in those commands. The embedded
`model/dol.ld` layout starts code at `0x80003100`, then places constants,
initialized data and finally the zero range from `__bss_start` up to
`_end`. To place code in Wii MEM2, use `ld -T wii.ld` with an
`image app [[format(dol)]]` layout. For example, place a separate
`.mem2` input section after the zero range with `.v = 0x90000000;`
and `mem2 { *(.mem2) };`. Calls between these regions use linker thunks.
Dolphin identifies a Wii DOL by an `mtspr 1011,%r0` instruction in its
code; a branch can skip this HID4 write.

### Wii U

`-mprofile=wiiu` selects Espresso, including paired singles and the
`dcbst` sequence before `stwcx.`. It uses the Cross ABI by default.
Code using paired loads or stores assumes GQR0 is zero. The profile
does not reserve the other GQRs. Use `[[abi("eabi_ppc")]]` on declarations
of imported functions that follow the embedded C calling convention.

The linker places both small-data areas in the data mapping. The RPX
file information gives the offsets of `r13` (writable small data) and
`r2` (constants) from the start of that mapping, each biased by `0x8000`.
Code entering a compiled function must preserve those bases. The loader
must also provide a stack. Cross supplies no start function.

Compile with `cc -mprofile=wiiu -O2 -c main.x -o main.o` and link with
`ld --oformat=rpx start.o main.o -o app.rpx`. The default entry is
`_start`. See [RPX output](invoke.md#rpx-output) for import sections and
the limits of the format.

## Bit-fields

Structures place bit-fields as the C compilers of the platform do, by one of
three sets of rules. Bits are numbered from the least significant bit of a
byte on little-endian targets and from the most significant bit on big-endian
ones.

| Rules | Targets | A bit-field starts at | Unnamed bit-fields |
| --- | --- | --- | --- |
| System V | x86-64, MIPS, PowerPC | the next bit from which it does not leave an aligned unit of its type | do not count for the alignment of the structure |
| AAPCS64 | AArch64 | the same | count like named ones |
| Microsoft | Windows targets (COFF) | the next bit of the open unit, if the previous member is a bit-field of a type of the same size and the unit has room; otherwise it opens an aligned unit, which stays reserved as a whole | count like named ones |

A bit-field of width zero ends the unit: the next member is aligned for its
type. Under Microsoft's rules it does nothing unless it follows a bit-field
with bits, and the bit-fields of a union do not count for its alignment.

A `packed` bit-field takes the next bit, whatever unit it leaves, and only the
bytes that hold it are read and written; `{ u8 a; u32 n : 5; u8 b; }` packed is
3 bytes. A packed 128-bit field starting partway through a byte
occupies 17 bytes and shares the boundary bytes with adjacent fields.
Packing does not change bit-fields of width zero. Under Microsoft's
rules, packing only lets a unit start at any byte, and it applies to width
zero as well; compilers for Windows disagree about such structures.

`-mms-bitfields` selects Microsoft's rules on any target and
`-mno-ms-bitfields` those of the architecture on Windows, as in GCC and Clang.
All units that share a structure need the same choice.

## Bit intrinsics

`$::clz`, `$::ctz`, `$::popcount`, `$::rotl`, `$::rotr`, and `$::bswap`
compile to instructions where the `-march` CPU has them and their `-mtune`
latencies (`cc --print-costs`) add up to no more than the inline sequence,
which counts one cycle for each operation, the latency of a multiplication,
and the cost of materializing each constant. Otherwise they compile to the
inline sequence. A `cpu` entry that marks an instruction `available = false`
or raises its `latency` therefore selects the sequence
([models.md](models.md#cpu-entries)). No form calls a function.

| Operation | x86-64 | MIPS | AArch64 | PowerPC |
| --- | --- | --- | --- | --- |
| `$::clz` | `lzcnt` with LZCNT; otherwise `bsr`, `cmovne`, and `xor` | `clz` on MIPS32, MIPS64, and Allegrex, or `clo` for a complement `~x`; `dclz` or `dclo` for 64 bits on MIPS64 | `clz` | `cntlzw` |
| `$::ctz` | `tzcnt` with BMI; otherwise `bsf` and `cmovne` | the width less the leading ones of `x \| -x` (`clo`) where `clz` exists | `rbit` and `clz` | the width less the leading zeros of the trailing-zero mask (`cntlzw`) |
| `$::popcount` | `popcnt` with POPCNT | none | none | none |
| `$::bswap` | `bswap`, or `rolw $8` for 16 bits | `wsbh` and `rotr` on MIPS32 and MIPS64 Release 2, `wsbw` on Allegrex; `wsbh` and `andi` for 16 bits; `dsbh` and `dshd` for 64 bits on MIPS64 Release 2 | `rev`, or `rev16` for 16 bits | `rlwinm` and two `rlwimi`, or one for 16 bits; for a value of up to 32 bits that only this operation reads from memory or that is only stored, `lwbrx`, `lhbrx`, `stwbrx`, or `sthbrx` |
| `$::rotl`, `$::rotr` | `rol`, `ror` | `rotr` or `rotrv` with `-mrotate`, and for 64 bits `drotr`, `drotr32`, or `drotrv` on MIPS64 Release 2; otherwise two shifts and `or` | `ror` or `rorv`, after `neg` of a left rotation's count | `rlwinm` or `rlwnm`, after `neg` of a right rotation's count |

The inline sequences use neither branches nor data tables:

- leading zeros: a binary search that, for `k` from half the width down to
  1, shifts the value left by `k` and counts `k` when it is below
  2^(width - k), and counts one more for zero;
- trailing zeros: the population count of `~(x | -x)`, whose ones are the
  trailing zeros of `x`;
- population count: sums of bit pairs, nibbles, and bytes under masks, the
  byte sums added by shifts or collected by one multiplication by 0x0101…01,
  whichever the costs favor;
- byte swap: exchanges of neighboring bytes, then of larger pieces, under
  masks;
- rotation: two shifts by the count and its negation modulo the width.

With `-fpeephole2`, the compiler also recognizes these operations where
source code spells them out. Shifts, masks, and `|`, `^`, or `+` that only
move the bytes of one integer become a byte swap, a rotation or shift, and a
mask where the target does those in fewer instructions, as in
`x << 24 | (x & 0xff00) << 8 | (x >> 8 & 0xff00) | x >> 24`. The two shifts of
`x << n | x >> (32 - n)` and of `x << (n & 31) | x >> (-n & 31)`, for either
direction and for 64 bits too, become a rotation where the target has one.

8- and 16-bit operands use the 32-bit form on their zero-extended value or
the sequence at their own width, whichever is cheaper. An operand wider than
a general register (64 and 128 bits on MIPS I, MIPS II, MIPS32, and
Allegrex, 128 bits on x86-64 and on MIPS III and later) combines its halves:
a count of the half on the counted side, plus that of the other half when
the first is zero, the sum of the halves' population counts, and the swapped
halves exchanged. A 128-bit rotation uses 128-bit shifts on x86-64; on MIPS
it exchanges the halves when the count modulo 128 is 64 or more and then
shifts each half, filling it with bits of the other. Allegrex's `clz`, `clo`, `wsbh`, `wsbw`, `rotr`, and `rotrv`
appear as `.word` directives with the instruction in a comment; its `clz`
and `clo` are SPECIAL functions 0x16 and 0x17, not the MIPS32 encodings.

## Limits on all targets

- `-fbounds-trap` checks known array bounds and null output channels.
  Pointer subscripts have no inferred bound.
- `-g` describes a scalar variable that the optimizer keeps in registers
  where its value is (in a register, a frame home, or as a constant), frame
  slots, including those that `-fstack-reuse` shares, within each object's
  lifetime, a returned record that is built in the caller's memory (through
  the home of the hidden result pointer), register-bound objects, global
  objects with one location, the parameters and locals of inlined calls,
  the available pieces of a record or wider integer split into register
  parts, lexical scopes, typedef names, and bit-fields in the byte order of
  their storage. ELF debugging information locates thread-local objects
  in the selected thread. AArch64 ELF objects with these locations require
  a linker with static `R_AARCH64_TLS_DTPREL64` support. An automatic
  `out` or `inout` parameter appears as a pointer while its copy-back
  address is recoverable. Inlined parameters and cells returned in
  registers keep their source types. Naked functions have no call-frame
  information.
- A function is wrapped for another ABI or other register locations only
  when it is named directly; an explicit cast of a function-pointer value
  reinterprets it without a wrapper; see
  [language.md](language.md#function-pointers).
- `-emit-gimple` rejects what GCC's `__GIMPLE` input cannot express or the
  serializer does not encode, including variadic state in a function body,
  label addresses, `$::patch` values, bit intrinsics that compile to
  instructions, and `[[musttail]]` calls. It emits indirect variadic calls
  with their argument types, atomic operations with GCC's sized built-ins,
  and aggregate static data with the target bytes and address relocations.
- `-emit-gimple` writes floating intrinsics with the GCC math built-ins
  for the operand type. Minima and maxima preserve the selected operand
  for equal values and NaNs.
- `-emit-llvm` marks Cross functions with `"no-builtins"` so LLVM keeps
  copy and fill loops free of implicit library calls.
- `-emit-llvm` and `-emit-gimple` output ignores the profile's floating
  environment: it is valid only where no exception traps and denormal results
  are kept.
