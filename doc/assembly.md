# Assembly language

[`as`](invoke.md#assembling) accepts GNU directives and the syntax below.
See [x86-64](#x86-64-assembly), [MIPS](#mips-assembly),
[AArch64](#aarch64-assembly), [ARM](#arm-assembly), [PowerPC](#powerpc-assembly) and
[RISC-V](#risc-v-assembly) for
target-specific rules and differences from GNU as.

## Assembly directives

| Purpose | Directives |
| --- | --- |
| Sections and COMDAT groups | `.section`, `.text`, `.data`, `.bss`, `.rdata`, `.sdata`, `.sbss`, `.pushsection`, `.popsection`, `.previous` |
| Subsections | `.subsection N`, `.text N` and other numbered sections, `.pushsection NAME, N` |
| Symbols | `.globl`, `.local`, `.weak`, `.hidden`, `.internal`, `.protected`, `.type`, `.size`, `.set`, `=`, `.equ`, `.equiv`, `.comm`, `.lcomm` |
| Data | `.byte`, `.2byte`, `.half`, `.hword`, `.short`, `.4byte`, `.word`, `.long`, `.8byte`, `.dword`, `.quad`, `.uleb128`, `.sleb128`, `.ascii`, `.asciz`, `.string`, `.float`, `.double`, `.zero`, `.space`, `.fill`, `.incbin` |
| Layout | `.p2align`, `.balign`, `.align`, `.org` |
| Source | `.include`, `.macro`, `.altmacro`, `.noaltmacro`, `.rept`, `.irp`, `.irpc`, `.if` and its variants, `.error` |
| DWARF | `.file`, `.loc`, `.cfi_*` for `.debug_line`, `.debug_frame` and `.eh_frame` |

On COFF use `.default NAME` to export a symbol or `.hidden NAME` to exclude
it from automatic exports. Each accepts a comma-separated list and writes
linker directives into `.drectve`. COFF rejects `.protected` and `.internal`.

Subsections appear in number order. `.org` counts from the section start.
Data, fill counts, `.org`, symbol assignments and immediate operands can
use label differences resolved at layout.

`.irp name, values` repeats through `.endr` for each argument and
`.irpc name, text` for each character. Both substitute `\name`. Quoted
macro arguments lose their quotes. In `.altmacro` mode `%expr` supplies
a decimal value, `<text>` supplies text, parameters need no backslash
and `LOCAL` makes labels unique to the expansion.

`as -g` gives instructions a line program and describes code ranges in a
compilation unit. Macro expansions use the invocation line. Preprocessor
line markers set logical positions. Use numbered `.file` directives with
`.loc` for explicit rows. Non-code data leaves a pending location intact.
`.loc` with `view NAME` emits a row and assigns NAME the number of earlier
rows at that address since the last reset. `view 0` asserts zero and
`view -0` resets the count.

In a call frame `.cfi_personality encoding, routine` and
`.cfi_lsda encoding, table` describe an exception handler and its
language-specific data. Encoding 255 omits the pointer.

For ELF output on every target, `.reloc offset, type[, expression]`
emits an explicit relocation. A constant offset counts from the start of
the current section. A label or `.` with an optional displacement selects a
location after layout. Use a target relocation name such as `R_X86_64_PC32`,
`R_AARCH64_ABS64`, or `R_MIPS_32`. The expression supplies the symbol and
addend. Omitting it requests a relocation against symbol zero.

## MIPS assembly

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
`.cprestore` nothing in n32 or n64 objects, and `.cpsetup`, `.cplocal`, and
`.cpreturn` nothing in o32 ones; and `.gpword` and `.gpdword` give plain
words outside SVR4 PIC code. In o32, `.cprestore` accepts a word-sized
stack offset and the PIC call reload uses the same offset. In n32 and n64,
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
`%dtprel_lo`; and the n32 and n64 `%hi(%neg(%gp_rel(SYMBOL)))` and `%lo` form. Labels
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
jump between, keeps its `nop`.

In either reorder mode `-mfix-loongson3-llsc` puts a `sync` before
`ll` or `lld` unless one already precedes it. Within a five-instruction
history a branch out of the sequence can also add a `sync` at a forward
local target or, for an exit to before the load, just before `sc` or
`scd`. See the [Loongson compiler options](targets.md#mips-options).

In ELF32 REL output, an unmatched `%hi` paired with a different `%lo`
addend encodes the rounded high half of the selected low relocation’s addend.

`-march` and `.set arch=` take CPUs from `cc --print-cpus`, including
[MIPS extensions](targets.md#mips) such as Octeon and Loongson operations.

### MIPS objects

Objects carry ELF header flags, `.MIPS.abiflags`, `.reginfo`
(ELF32) or `.MIPS.options` (ELF64), one `.pdr` record per `.end`, and the
floating-point ABI in `.gnu.attributes`. For n32, `.reginfo` is allocated
and the header carries `EF_MIPS_ABI2`. Use `$a4` through `$a7` for
registers 8–11 and `$t0` through `$t3` for 12–15 in both n32 and n64.

- `.half`, `.word`, `.dword`, `.float`, `.double` and `.align` align
  the value and move preceding labels with it. `.align 0` disables
  automatic alignment until a section change. Sections take their
  contents' alignment. Code ends padded to it.
- `.lcomm` aligns by size. `-G` puts small local commons in `.sbss`.
  Global `.comm` symbols carry alignment in `SHN_COMMON`. For ELF32
  and traditional ELF64, `ld -G` assigns small commons, marked
  `SHN_MIPS_SCOMMON` by `ld -r`. `.sdata`, `.sbss`, `.lit4` and `.lit8`
  are gp-relative (`SHF_MIPS_GPREL`).
- ELF32 names starting with `$`, like `.L` names in all objects, enter
  the symbol table only when needed by a relocation. A local `.set`
  alias needed by name takes its assigned address and inherits type
  and size unless it sets its own. The first `.file` gives the file
  symbol. Without `.loc` it produces no line table.
- `.2byte` or `.half` of a symbol is an error under o32 and uses
  `R_MIPS_REL16` under n32 and n64. Release 6 retains relocations for all
  PC-relative fields, including local branches.

Three differences from GNU as affect hand-written assembly. CPU interlocks
can omit hazard `nop`s after Allegrex FPU transfers and for `mfc0` and
`mtc0` on MIPS II and III. An o32 `%gp_rel` more than 32 KiB into a
section names the local symbol where GNU as reports overflow. A `li`
settled only at layout must fit 16 bits where GNU as keeps its low half.

`cc -c` assembles its own MIPS output with the same assembler and the object
conventions of LLVM MC: `.text`, `.data`, and `.bss` aligned to 16 bytes, an
allocated `.reginfo`, register masks of every operand, no `.gnu.attributes` or
empty `.pdr`, and data that does not align itself; there `.set mipsN` changes
only the ISA level of the selected CPU.

## x86-64 assembly

`.arch .FEATURE` and `.arch .noFEATURE` enable and disable one extension.
The compiler writes each changed feature explicitly, including prerequisites,
and restores the original settings after the function.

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

## AArch64 assembly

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

With `-target arm64-apple-darwin`, `as` writes 64-bit Mach-O. Use
`.section __TEXT,__text,regular,pure_instructions` for code and
`.section __TEXT,__const` for read-only data. A semicolon starts a comment.
`.build_version macos, 11, 0` sets the minimum system version.
`.subsections_via_symbols` lets the linker move definitions independently.
A label starting with `L` is temporary. A lowercase `l` starts an ordinary
local symbol that can name a relocation. C symbols start with `_`.

Use `adrp x0, _a@PAGE` and `add x0, x0, _a@PAGEOFF` for an address.
The low operand also works on a scaled load or store. Put a signed
24-bit byte addend after each suffix. For an indirect address, use
`adrp x0, _a@GOTPAGE` and `ldr x0, [x0, _a@GOTPAGEOFF]`. For a thread-local
descriptor use `@TLVPPAGE` and `@TLVPPAGEOFF`. Branches `b` and `bl` take
a symbol directly. Data can contain addresses, differences between
symbols and GOT pointers (`.quad _a@GOT`). The assembler accepts `.tbss`
for a zero-filled thread-local template and discards `.loh` optimization hints.
SIMD instructions also accept Apple's suffix on the mnemonic. For example,
`xtn.8b v0, v1` means `xtn v0.8b, v1.8h`. A lane move can be written
`mov.b v0[4], v1[1]`.

On ELF targets the objects are little-endian ELF64 with RELA relocations. Code sections are
aligned to 4 bytes and padded with `nop`s; `$x` and `$d` mapping symbols
mark the instructions and the data of sections that hold code, but not the
data of sections without code, as in GNU as. As in LLVM MC, relocations of
GOT and TLS operators name their symbol, also a local one, and a `movz` whose
signed TLS move relocation (`:tprel_g2:`, `:tprel_g1:`, `:tprel_g0:`,
`:dtprel_g2:` to `:dtprel_g0:`, `:gottprel_g1:`) chooses `movz` or `movn` is
written as a `movn`. Unlike GNU as and LLVM MC, `as` takes `:lo12:` and the
unsigned `:abs_g` operators of constants, and `movz` immediates that only
layout settles; `prfm` with an unscaled offset becomes `prfum` as in GNU as.

## ARM assembly

For an [ARM](targets.md#arm) target `as` reads GNU unified syntax
(`.syntax unified`). It starts in Thumb state on Cortex-M and in A32 state otherwise. Use `.thumb` or `.code 16` for
Thumb and `.arm` or `.code 32` to return to A32. The CPU determines which
instructions are available in each state. ARMv4T has the original Thumb
instructions including `bl`, ARMv5T adds `blx`, and ARMv6T2 and ARMv7-A
have Thumb-2. See the [instruction tables](models.md#arm-instructions)
for the encodings. `-march`, `.cpu`, `.arch`, `.arch_extension` and `.fpu`
select the features. Division requires `idiv`. VFP extends through VFPv3,
and `.fpu neon`, `neon-fp16` or `neon-vfpv4` adds Advanced SIMD. The
exception unwinding directives are unavailable.

`@` starts a comment and `#` an immediate. A condition follows the operation
and its flag suffix and precedes a floating type, as in `addseq` and
`vaddne.f64`. In Thumb state only a conditional branch can carry a
condition outside an IT block. The letters after `it` specify whether the
second through fourth instructions use the same (`t`) or opposite (`e`)
condition as the first. Each suffix must agree with its position. For
example, both moves here use 16 bits and preserve the flags.

```text
.syntax unified
.arch armv7-a
.thumb_func
choose:
    cmp r0, #0
    ite eq
    moveq r0, #1
    movne r0, #2
    bx lr
```

The M-profile architecture names are `armv6-m`, `armv7-m` and
`armv7e-m`. A Cortex-M `.cpu` or `.arch` selects Thumb state and excludes
`.arm`, `.code 32` and `blx` to a label. Register `blx` remains available.
ARMv6-M has `bl`, `bkpt`, `svc`, `wfi`, `wfe`, `sev`, `yield`, `cpsie i`,
`cpsid i`, `dmb`, `dsb` and `isb`. Use `mrs r0,primask` to read an interrupt
mask and `msr primask,r0` to restore it. Other special registers include
`control`, `msp`, `psp`, `xpsr`, `apsr`, `ipsr`, `epsr`, `iapsr`, `eapsr`
and `iepsr`. ARMv7-M adds `basepri`, `basepri_max`, `faultmask` and the
`f` mask for CPS. ARMv7E-M adds packed arithmetic, DSP multiplies and
the GE flags. Select the optional unit with `.fpu fpv4-sp-d16`,
`.fpu fpv5-sp-d16` or `.fpu fpv5-d16`. FPv5 adds rounding to an
integral value, directed conversions, `vmaxnm`, `vminnm` and conditional
selection. Use `vseleq`, `vselvs`, `vselge` or `vselgt` outside IT blocks.
For example, `vselge.f32 s0,s1,s2` copies s1 to s0 if the integer flags
satisfy GE and copies s2 otherwise. The double-precision unit also
converts between half and double precision with `vcvtb` and `vcvtt`.

IT blocks cannot nest. A branch or other write to PC must end the block.
`bkpt` occupies one position but always executes and takes no condition.
Many narrow arithmetic instructions set flags outside IT and preserve
them inside it. For example, `adds r0, #1` and `addeq r0, #1` under
`it eq` encode the same halfword.

`as` chooses a narrow Thumb form when the operands and flag effects allow
it. Append `.n` or `.w` to require a narrow or wide form, as in `bne.n`
or `add.w`. Use `.inst.n` or `.inst.w` for raw instruction bits, with
the first halfword of a wide instruction in the high 16 bits.
On Thumb-2, `as` widens branches, `adr` and literal loads as needed during
layout. A narrow `b` reaches −2048 through 2046 bytes from the instruction
address plus four. A narrow conditional branch reaches −256 through 254.
`cbz` and `cbnz` reach forward 0 through 126 bytes from the same base.
A compare and branch to the very next instruction becomes `nop`.

`ldrd` and `strd` accept two explicit registers. If the second register
is omitted, it is the one following the first. For example,
`ldrd r2, [r6], #8` loads r2 and r3 and then adds eight to r6.

`ldr r0, =expression` loads a constant or an address. When possible `as`
uses a single `mov`, `mvn` or Thumb-2 `movw`. Otherwise it places the
value in a literal pool at `.ltorg`, `.pool` or the end of the subsection.
Keep the pool outside the path of execution. An A32 word load can reach
4,095 bytes either way from the instruction address plus eight. Thumb
word loads and `adr` use the instruction address plus four rounded down
to a multiple of four. The narrow form reaches forward up to 1,020 bytes
in steps of four. The wide form reaches 4,095 bytes either way.
`movw r0, #:lower16:symbol` and `movt r0, #:upper16:symbol` form an address
on Thumb-2 and ARMv7-A. A branch target can take the suffix `(PLT)`.

`.thumb_func` selects Thumb state and marks the next label as a function.
A label defined in Thumb code with `.type name, %function` also has bit
zero set in its ELF symbol value. `.thumb_set alias, name` defines a Thumb
function alias. Code labels used for local branches retain their physical
addresses. Objects have EABI version 5 flags, mapping symbols `$a`, `$t`
and `$d` for A32, Thumb and data, and an `.ARM.attributes` section.
`.eabi_attribute` with a number adds an attribute. For example,
`.eabi_attribute 28, 1` states that floating arguments use VFP registers.

## PowerPC assembly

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
condition, as in `twlt` and `twlgei`. `.machine push` and `.machine pop`
save and restore the instruction set. `.machine ppc`, `.machine 750` and
`.machine gekko` (also `750cl`) select basic floating point, graphics
instructions and paired singles respectively. The initial selection comes
from `-march` and the target switches. Without a section type, `.sbss` and `.sbss2` hold
zeros.

## RISC-V assembly

Use GNU operand order with integer registers `x0` through `x31` and
floating registers `f0` through `f31`, or their ABI names. Use
`offset(base)` for memory. Atomic order suffixes are `.aq`, `.rl` and
`.aqrl`. Floating operations accept a trailing rounding mode. CSRs accept
names and numbers. The E base limits integer operands to x0 through x15.

`-march` selects the available instructions. The assembler selects short
forms when the extension, registers and immediates allow them. Use explicit
`c.*` mnemonics to require a short encoding. `.option push` saves the ISA,
PIC and relaxation settings and `.option pop` restores them. Use
`.option arch, +zbb`, `.option arch, rv64imac`, `.option rvc`,
`.option norvc`, `.option pic`, `.option nopic`, `.option relax` and
`.option norelax` for local changes. `.attribute arch, "rv64imac"` sets
the file ISA. `.insn` accepts a raw encoding with optional byte length
or a format and its fields, for example `.insn r OP, 0, 0, a0, a1, a2`.

`li` builds constants. `la` uses `lla` (PC relative) or, with PIC, `lga`
(through the GOT). `call` and `tail` emit AUIPC and JALR. In an explicit
pair, label the **high** instruction and name its label in `%pcrel_lo`.

```asm
.Lwhere:
    auipc a0, %pcrel_hi(message)
    addi a0, a0, %pcrel_lo(.Lwhere)
```

Absolute references use `%hi` and `%lo`. GOT and initial-exec TLS references
use `%got_pcrel_hi` and `%tls_ie_pcrel_hi` with the same low-part convention.
For local-exec TLS, use `%tprel_hi`, `%tprel_add` on the addition of tp, and
`%tprel_lo`. Protect the sequence loading gp with `.option norelax`.
