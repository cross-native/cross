# Targets

`cc --print-targets` lists the architectures compiled into a `cc` build and
`cc --print-profiles` the shipped profiles. Select a target with
`-target TRIPLE`, or a whole configuration with `-mprofile=NAME`; see
[invoke.md](invoke.md). `--print-abis`, `--print-options=target`,
`--print-features`, `--print-instructions`, and `--print-registers` describe
the selected target. The model files that define ABIs, manglings, option
presets, and profiles are described in [models.md](models.md).

Choose [x86-64](#x86-64), [MIPS](#mips), [AArch64](#aarch64)
or [PowerPC](#powerpc) for the triples, ABIs and options of that target.
See also [console images](#console-images), [object formats](#object-formats), [bit-fields](#bit-fields),
[bit intrinsics](#bit-intrinsics) and [limits](#limits-on-all-targets).

Option tables use the defaults of `x86_64-elf`, `mips-elf`,
`aarch64-linux` and `powerpc-eabi`. No optimization level changes these settings.
A switch enables its named feature. Use `-mno-` with the
feature name to disable it and its dependents. A feature can be available
to assembly or `$::has_feature` even when the compiler generates no such
instruction. Check `--print-instructions` for the forms accepted.

A function whose body emits no instruction, such as one that only reaches
`$::unreachable()`, contains one trapping instruction: `ud2` on x86-64,
`break 7` on MIPS, `brk #1000` on AArch64 and `trap` on PowerPC.

None of the shipped targets registers an `interrupt` ABI or passes scalable
vectors by value. The compiler diagnoses these interfaces on declarations
as well as definitions.

Lane zero of a fixed vector occupies the lowest address. A vector access
can use one memory operation per register-sized part or scalar lane, split
further where alignment requires it. This applies to volatile vectors too.
A volatile access to one lane accesses only that lane.

Fixed vectors do not require a hardware vector unit. The compiler splits
an operation across the available vector registers or computes it a lane
at a time. The `x` ABI uses the target's vector convention where one
exists. Otherwise the vector travels like a record of its size and
alignment, in integer chunks, on the stack or through a hidden result
pointer. A C ABI can still reject a vector argument or result for which
it defines no convention.

Machine instruction calls return `void` and write results through output
operands. Using a call as a number or comparing it is an error.

For [variadic arguments](language.md#functions-and-parameters), use
`$::variadic_next(ap, T)` to read the next promoted value and advance
the cursor. `$::variadic_copy(ap)` saves the position. Forward a list
only between matching ABIs.

## Console images

Choose the profile with `cc -mprofile=NAME` and the file format with
`ld --oformat=FORMAT`. Each layout listed below is embedded in `ld`
and available in `model/`. Follow the start file link to save your
own entry assembly. Supply that object and your program at link time.

| Console | CPU | Profile | Format | Layout | Start file | Other user inputs |
| --- | --- | --- | --- | --- | --- | --- |
| Nintendo 64 | VR4300 | `n64` | `z64` | `z64.ld` | [start.s](#nintendo-64) | Compatible IPL3 for boot, optional ROM assets |
| PlayStation | R3000 | `ps1` | `psexe` | `psexe.ld` | [start.s](#playstation) | PS-X EXE loader |
| PSP | Allegrex | `psp-allegrex` | `pbp` | `pbp.ld` | [start.s](#playstation-portable) | Import stubs, optional artwork |
| Switch | Cortex-A57 | `switch` | `nro` | `nro.ld` | [start.s](#nintendo-switch) | Optional icon and names |
| Game Boy Advance | ARM7TDMI | `gba` | `gba` | `gba.ld` | [start.s](#game-boy-advance) | Boot logo for hardware |
| Nintendo DS (ARM7) | ARM7TDMI | `nds7` | `nds7` | `nds7.ld` | [start.s](#nintendo-ds) | ARM7 program |
| Nintendo DS (ARM9) | ARM946E-S | `nds9` | `nds` | `nds.ld` | [start9.s](#nintendo-ds) | Linked ARM7 binary |
| Nintendo 3DS | ARM11 MPCore | `n3ds` | `3dsx` | `3dsx.ld` | [start.s](#nintendo-3ds) | 3DSX loader |
| GameCube | Gekko | `gamecube` | `dol` | `dol.ld` | [start.s](#gamecube-and-wii) | MEM1 loader |
| Wii | Broadway | `wii` | `dol` | `dol.ld` | [start.s](#gamecube-and-wii) | Custom layout for MEM2 |
| Wii U | Espresso | `wiiu` | `rpx` | `rpx.ld` | [User entry](#wii-u) | Import slots and small-data setup |

These images are for homebrew loaders or flash carts. The Nintendo 64,
PlayStation, PSP and Switch examples ran only in emulators. The
PlayStation example runs as a RAM payload on a QEMU Malta board. The
Switch example runs with a test loader under QEMU user mode. Neither
emulates the console OS. Hardware operation is unverified.

## ARM

The `arm` target has little-endian 32-bit addresses. Use
`cc -target arm-none-eabi -S` for GNU unified A32 assembly or `-c` for
an ELF32 EABI object. The compiler supports integer and pointer operations,
records, direct and indirect calls and static data. Division uses integer
instructions without a runtime library.

On ARMv7-A, `cc -target armv7-none-eabi -mthumb` selects Thumb-2
(T32) throughout the translation unit, including naked functions and
inline instructions. The [assembler](assembly.md#arm-assembly) chooses
between 16-bit and 32-bit forms. On ARMv4T, ARMv5TE and ARMv6K,
`-mthumb` selects the original Thumb instruction set (T16). The
default is `-marm` (A32) except on `gba`. The [linker](invoke.md#arm)
supports calls in both directions and keeps the state bit in function
pointers and the entry point.
Compiler PIC and thread-local storage are unavailable. The
[3DSX format](#nintendo-3ds) supports relocation at load time.

| Profile | Triple | CPU | ABI |
| --- | --- | --- | --- |
| `arm-eabi` | `arm-none-eabi` | `arm7tdmi` (ARMv4T) | `aapcs` |
| `armv5te-eabi` | `armv5te-none-eabi` | `arm946e-s` | `aapcs` |
| `armv6k-eabi` | `armv6k-none-eabi` | `arm11mpcore` with VFPv2 | `aapcs` |
| `armv7-eabi` | `armv7-none-eabi` | `cortex-a9` with VFPv3-D16 | `aapcs` |
| `armv7-linux` | `armv7-unknown-linux-gnueabihf` | `cortex-a9` with VFPv3-D16 | `aapcs_vfp` |
| `gba` | `arm-none-eabi` | `arm7tdmi` (T16) | `x` |
| `nds7` | `arm-none-eabi` | `arm7tdmi` | `x` |
| `nds9` | `armv5te-none-eabi` | `arm946e-s` | `x` |
| `n3ds` | `armv6k-none-eabi` | `arm11mpcore` with VFPv2 | `x` |

### ARM options

| Option | Default | Effect |
| --- | --- | --- |
| `-ma32` | on | Allow inline ARM state for long products in T16 code. Use `-mno-a32` to disable these state changes. |
| `-mthumb` | off | Generate T16 on ARMv4T through ARMv6K or T32 on ARMv7-A. Use `-marm` to return to A32. |
| `-mv5t`, `-mv5te`, `-mv6` | off | Enable the instructions of the named architecture and earlier ones. |
| `-mv6k`, `-mv6t2` | off | Extend ARMv6 with byte to doubleword exclusives, or with bit fields and wide Thumb instructions. |
| `-mv7-a` | off | Select ARMv7-A, which includes both extensions. |
| `-mvfpv2`, `-mvfpv3-d16` | off | Use hardware floating point with sixteen double registers. |
| `-midiv` | off | Use `sdiv` and `udiv` in A32 and T32 code and assembly. |
| `-mmp`, `-msec`, `-mvirt` | off | Accept multiprocessing, security or virtualization instructions. |
| `-munaligned-access` | off | Enabled by default on ARMv6 and later. Allow ordinary integer word and halfword transfers at any byte address. |

The defaults are those of the `arm7tdmi`. A CPU enables the features it has.

On ARMv6 and later, A32, T32 and T16 code assumes normal memory with
alignment checking disabled and, on ARMv6, SCTLR.U set. This applies to
`ldr`, `str`, `ldrh` and `strh`, including copies and merged byte accesses.
Doubleword, multiple-register, VFP and exclusive transfers still require
alignment. Use `-mno-unaligned-access` when the system does not provide
these conditions.

### ARM interfaces

`aapcs` describes core argument registers r0–r3 and results in r0 or
r0–r1. `aapcs_vfp` adds overlapping single and double register banks for
nonvariadic functions. Up to four homogeneous floating members can
travel in these registers. The sequence `f32, f64, f32` uses s0, d1 and
s1, in that order. An argument that does not fit goes entirely on the
stack and closes the floating register bank. Variadic functions use the
base convention for fixed arguments, unnamed arguments and results.
A record may occupy both core registers and the stack if no earlier
argument needed stack space.

ARM computes fixed vectors with scalar instructions. The 64- and 128-bit
containerized vectors of `aapcs` return in r0–r1 and r0–r3. For a
nonvariadic `aapcs_vfp` call they use one double register or an aligned
pair of double registers, subject to the same overflow rule as floating
arguments.

The `x` ABI keeps core arguments across all four CPUs and returns
records of up to four words in r0–r3. All three conventions preserve
r9 and allow calls to clobber r12. As a Cross extension, 128-bit
integers can travel in four words, with results in r0–r3.

In A32 and T32 the compiler uses scalar VFP instructions for `f32` and `f64`
when the CPU has VFPv2 or VFPv3-D16. With `aapcs`, arguments and results
travel in core registers or on the stack. Without VFP the compiler
expands floating-point operations into integer code without helper calls.

ARMv6K and ARMv7-A provide atomic operations on 8-, 16-, 32- and 64-bit
objects. An atomic update uses an exclusive load and store. Ordered
accesses use the ARMv6 CP15 barrier or ARMv7 `dmb`. Earlier CPUs reject
atomic operations except for signal fences. Use `-g` for DWARF
debugging information and `-fasynchronous-unwind-tables` for call-frame
information.

In T16 the compiler uses core registers for floating-point arguments
and integer expansions for floating-point arithmetic, even on ARMv6K
with VFP. The floating-point register ABI and atomic operations other
than signal fences are unavailable. The compiler counts leading zeros in
software. For long products it can switch to A32 at a word boundary
with `bx pc`, multiply and return to T16 through r12. No helper or
stack adjustment is needed for the state change. A CPU without the
`a32` feature, a fixed r12 or a naked function uses halfword products
instead. With `-fmachine-combine` the compiler can also use shifts and
carry chains for products by small constants.

Most T16 arithmetic and memory operands use r0–r7. High registers can
hold spill values and supply operands to register comparisons, moves and
two-address additions. When optimizing for speed the compiler estimates
how often each spill slot is read or written, including copies on loop
edges. With `-fmove-loop-invariants` it can also keep frequently used
integer constants and data addresses in high registers. The compiler
saves high registers through a low register and returns with `bx` so
an ARMv4T caller resumes in the right state. A conditional branch
beyond its range becomes an inverted test around a jump. A jump beyond
the reach of `b` loads its destination from a nearby word and uses `bx`,
preserving the link register. Dense switches use tables of Thumb
addresses with bit 0 set. Keep at least one of r4–r7 available for the
frame temporary in nonleaf functions.
If r12 is fixed, a sibling call needs a free register among r0–r3
for its target.

With `-fif-conversion`, the compiler can guard short ARM sequences,
comparisons and returns with condition codes. It weighs the work on the
skipped path against the tuned CPU's `branch-penalty` and gives additional
weight to instructions saved when optimizing for size. An explicit
`-fif-conversion-limit` also caps the number of guarded instructions.

In T32, the compiler groups up to four instructions with the
same or opposite conditions under one `it`. A branch or a change to the
condition flags ends the group. With `-fcompare-branch-fusion`, short
forward tests of a low register against zero can use `cbz` or `cbnz`.

The allocator prefers r0–r7 for operands that can use a 16-bit
encoding. At `-Os` and `-Oz` the estimated saving counts against
copy and register-save bytes. At speed it breaks ties. When condition
flags are dead, the compiler can select a short instruction that sets
them. In an `it` block the corresponding narrow form preserves them.

For a dense switch in T32, the range check can lead to `tbb`
or `tbh`. Table entries count halfwords from the end of the instruction.
The compiler uses a byte per entry if every destination is in reach,
or two bytes per entry for longer distances. A backward destination
needs a forward entry that branches to it.

With `-fmachine-combine`, arithmetic, logical and comparison instructions
can take a shifted register directly. ARMv6 also supports extending a byte
or halfword while adding it. ARMv7-A adds bit-field extraction and
insertion. On ARMv7-A the compiler can load an integer with `movw` and
`movt`. It keeps a literal load when two instructions would be needed
inside a loop or when several loads can share the same pool entry.

Use `cc -target arm-none-eabi --print-model-entry=instruction:add/reg`
to inspect an [A32 encoding](models.md#arm-instructions), or
`cc -target arm-none-eabi --print-model-entry=instruction:lsls/t16/imm`
for a narrow Thumb shift. The architecture levels `armv4t`, `armv5t`,
`armv5te`, `armv6`, `armv6k`, `armv6t2` and `armv7-a` are also CPU entries.
ARMv6K and ARMv6T2 extend ARMv6 separately. ARMv7-A includes both.

The processor names include `arm926ej-s`, `arm1176jzf-s`, `mpcore` (an
alias of `arm11mpcore`), `cortex-a5`, `cortex-a7`, `cortex-a8`, `cortex-a9`
and `cortex-a15`. Cortex-A7 and Cortex-A15 enable integer division by
default. The compiler shares the quotient of a division and a remainder
in the same block and computes the remainder with `mls`. Without the
extension, variable division uses a restoring loop. Constant divisors
can still use shifts or multiply-high when cheaper.

### Game Boy Advance

Compile with `-mprofile=gba` for T16 and software floating point. Use
`-marm` on a separate translation unit for A32 functions. Put hot code
in internal RAM with `[[section(".iwram")]]`. Calls from ROM and back
use veneers, and a Thumb function pointer includes its state bit.

Save the following as `start.s`. The cartridge starts in A32. This entry
sets the stack below the BIOS workspace, copies the initialized sections,
clears both zero ranges and calls `global u32 run()`. Leave room for the
stack above `__bss_end`.

```text
        .section .init,"ax",%progbits
        .arm
        .global _start
_start:
        ldr sp, =__stack_top
        ldr r0, =__iwram_load
        ldr r1, =__iwram_start
        ldr r2, =__iwram_end
        bl copy
        ldr r0, =__data_load
        ldr r1, =__data_start
        ldr r2, =__data_end
        bl copy
        ldr r0, =__ewram_load
        ldr r1, =__ewram_start
        ldr r2, =__ewram_end
        bl copy
        ldr r1, =__bss_start
        ldr r2, =__bss_end
        bl clear
        ldr r1, =__ebss_start
        ldr r2, =__ebss_end
        bl clear
        bl run
halt:   b halt
copy:   cmp r1, r2
        ldrlo r3, [r0], #4
        strlo r3, [r1], #4
        blo copy
        bx lr
clear:  mov r3, #0
zero:   cmp r1, r2
        strlo r3, [r1], #4
        blo zero
        bx lr
        .ltorg
```

```sh
as -target arm-none-eabi start.s -o start.o
cc -mprofile=gba -O2 -c main.x -o main.o
ld --oformat=gba start.o main.o -o app.gba
```

The embedded `model/gba.ld` maps the header, code and constants at
`0x08000000`. It gives `.iwram` and `.data` ROM load addresses and run
addresses in the 32 KiB starting at `0x03000000`. Use `.ewram` for
initialized data in the 256 KiB starting at `0x02000000`, and
`.ewram.bss` for zeroed storage there. Ordinary `.bss` uses internal RAM.
The start and end symbols delimit half-open ranges of whole words.

The header contains an entry branch, title, game and maker codes and a
complement checksum. To name your program, link with a copy of the
layout that gives them:

```text
image app [[format(gba, title = "MY GAME", code = "ABCD", maker = "01", version = 1)]] (.v = 0x08000004) {
```

The boot logo is separate. Append the following to `start.s` with your
own 156-byte file for a console. Without the section, the linker prints
a note and leaves zeros for emulators that skip the BIOS check.

```text
        .section .gba.logo,"a",%progbits
        .incbin "logo.bin"
```

### Nintendo DS

The ARM7 and ARM9 programs have separate links. Both profiles select
A32 and software floating point. Use `-mthumb` for T16 units. The first
link writes a raw ARM7 binary that starts at `0x03800000` in private
RAM. Its first instruction must be the entry. The second link includes
that binary in `.nds.arm7` and writes a direct-boot image.

Save this entry as `start.s`. It calls a separate `global u32 run()`
in each program. It assumes privileged entry with interrupts, caches
and the protection unit off. On ARM9 it enables a 32 MiB mapping of
the 32 KiB instruction RAM, uses the mirror at `0x01000000` and puts
16 KiB of data RAM at `0x03000000`. Use `.itcm` for functions and
`.dtcm` for data. Both start in the ARM9 load block in main RAM.
Leave stack space below `__stack_top` after the last data in DTCM on
ARM9 and after BSS on ARM7.

```text
        .section .init,"ax",%progbits
        .arm
        .global _start
_start:
        .ifdef ARM9
        ldr r0, =0x0300000a
        mcr p15, 0, r0, c9, c1, 0
        mov r0, #0x20
        mcr p15, 0, r0, c9, c1, 1
        mrc p15, 0, r0, c1, c0, 0
        bic r0, r0, #0xa0000
        orr r0, r0, #0x50000
        mcr p15, 0, r0, c1, c0, 0
        ldr r0, =__itcm_load
        ldr r1, =__itcm_start
        ldr r2, =__itcm_end
        bl copy
        ldr r0, =__dtcm_load
        ldr r1, =__dtcm_start
        ldr r2, =__dtcm_end
        bl copy
        .endif
        ldr sp, =__stack_top
        ldr r1, =__bss_start
        ldr r2, =__bss_end
        mov r3, #0
zero:   cmp r1, r2
        strlo r3, [r1], #4
        blo zero
        bl run
halt:   b halt
        .ifdef ARM9
copy:   cmp r1, r2
        ldrlo r3, [r0], #4
        strlo r3, [r1], #4
        blo copy
        bx lr
        .ltorg
        .section .nds.arm7,"a",%progbits
        .incbin "arm7.bin"
        .endif
```

```sh
as -mprofile=nds7 start.s -o start7.o
cc -mprofile=nds7 -O2 -c sound.x -o sound.o
ld --oformat=nds7 start7.o sound.o -o arm7.bin
printf '.set ARM9, 1\n.include "start.s"\n' > start9.s
as -mprofile=nds9 start9.s -o start9.o
cc -mprofile=nds9 -O2 -c main.x -o main.o
ld --oformat=nds start9.o main.o -o app.nds
```

A homebrew loader can copy the two blocks to the header's RAM addresses
and jump to their entries. The ARM9 block starts at file offset `0x200`,
before the retail secure area. There is no encrypted area, boot logo,
banner or file system. `format(nds, ...)` takes the same `title`, `code`,
`maker` and `version` as the GBA format. Use direct boot in melonDS.
Loaders requiring a retail cartridge header or secure area cannot boot
this image.

### Nintendo 3DS

Use `-mprofile=n3ds` for ARM11 MPCore, ARMv6K and VFPv2. The default
calling convention is `x`. For a C interface with floating arguments
and results in VFP registers, use `[[abi("aapcs_vfp")]]` on both sides
or select `-mabi=aapcs_vfp` for the unit.

Save this entry as `start.s`. It reserves a private 16 KiB stack and
calls `global u32 run()`. It assumes a homebrew loader that enters
at the start of code in A32 with VFP available. It does not initialize
system services.

```text
        .section .init,"ax",%progbits
        .arm
        .global _start
_start:
        ldr sp, =stack_end
        bl run
halt:   b halt
        .ltorg
        .section .bss.stack,"aw",%nobits
        .balign 8
        .space 16384
stack_end:
```

```sh
as -mprofile=n3ds start.s -o start.o
cc -mprofile=n3ds -O2 -c main.x -o main.o
ld --oformat=3dsx start.o main.o -o main.3dsx
```

The `model/3dsx.ld` layout links at zero. The three segments (code,
read-only data and writable data) occupy consecutive 4096-byte pages.
The data size includes the zero-filled BSS tail omitted from the file.
Each segment has two relocation streams, absolute and relative. Each
pair of 16-bit counts skips words and then patches words. The file
holds target offsets, with subtype 1 in the high nibble for a 31-bit
relative field. The loader translates the offset to a pointer and, for
relative words, subtracts the relocated field address. Instruction
branches within the image stay PC-relative. The executable can move
at load time without compiler PIC. Use aligned word literals for
addresses. Split absolute instruction fields and narrow pointers are
unsupported. There is no extended header, icon or file system.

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

### Sections and names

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
On ARM, a PC-relative jump table instead follows the instruction sequence
that indexes it in the text section. A32 uses this form at speed goals
and T32 uses it for tables that fit its offset range.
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

The `.cross.names` section is excluded from final images. In the object's
byte order, each table starts with two 32-bit integers for version (1)
and record count. Each record contains an address-sized absolute
relocation to the definition, its NUL-terminated link and source names
in that order, and zero padding to the next address-width boundary.
The link spelling distinguishes symbols at the same section offset.
Partial links can concatenate tables. The linker consumes the records
without keeping their referenced sections alive during garbage collection.

### Frame records

`-funwind-tables` and `-fasynchronous-unwind-tables` use the profile's
`unwind` entry unless you select one with `-funwind-format=NAME`. The shipped
`cfi` entry emits DWARF CFI on ELF and Mach-O. The shipped `seh` entry emits
Win64 unwind codes on COFF. Neither option links an unwinder.

See [Unwinding](invoke.md#unwinding) for table selection and
nonreturning paths. Required frame records and alignment still apply.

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

### Addresses and naked functions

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

### ELF group and profile records

An object with [compilation groups](invoke.md#compilation-groups)
lists each named group's sections in `.cross.groups`. This `SHT_PROGBITS`
section has only `SHF_EXCLUDE` set. Linkers that ignore it drop it.
It uses address alignment and the object's byte order.

| Part | Contents |
| --- | --- |
| Header | `u32` version 1, `u32` count of named groups, `u32` count of entries, `u32` offset of the names from the section start. |
| Groups | One `u32` per group: the offset of its name within the names. |
| Entries | Each address-aligned entry has a `u32` group index, padding to address alignment and a relocated address-sized word. |
| Names | Each group's name, ended by a zero byte. |

The absolute relocation names a symbol at offset zero of a section
in that group. It is `R_X86_64_64`, `R_MIPS_32`, `R_MIPS_64`,
`R_AARCH64_ABS64` or `R_PPC_ADDR32`.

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

| Profile | Triple | CPU | ABI |
| --- | --- | --- | --- |
| `x86_64-elf` | `x86_64-unknown-linux-gnu` | `generic` (ELF) | `x` |
| `x86_64-windows` | `x86_64-w64-windows-gnu` | `generic` (COFF) | `x` |
| `x86_64-darwin` | `x86_64-apple-darwin` | `generic` (Mach-O) | `x` |

`amd64-*` is accepted for `x86_64-*`.

Use `ms_abi` for the Windows API and C runtime. Supply startup
objects and libraries explicitly and use `__imp_NAME` for imported data.
See [Windows executables](invoke.md#windows-executables) for PE layout,
imports, relocations and linker limits.

On ELF, `[[thread_local]]` uses offsets from the thread pointer in FS.
See [ELF thread-local storage](invoke.md#elf-thread-local-storage).

On Windows, `[[thread_local]]` uses static TLS. Code reads `_tls_index`
and addresses each object by its offset in the thread's copy of `.tls`.
Each object file defining thread-local data supplies weak defaults for
the directory (`_tls_used`), index and template bounds (`_tls_start`
and `_tls_end`). With your own entry point, Cross `ld` keeps one copy of
each default. An ordinary definition of any of these names takes precedence
in either link order. You can link the same objects with the MinGW-w64
startup or another runtime that supplies its own directory and callbacks.

### x86-64 options

| Option | Default | Effect |
| --- | --- | --- |
| `-mcmodel=MODEL` small, kernel, medium, large | small | Choose address and call reach. `kernel` requires position-dependent code. `medium` and `large` allow full-width data addresses. |
| `-mprefer-vector-width=BITS` none, 128, 256, 512 | none | Limit the width chosen by automatic vectorization. `none` uses target policy. |
| `-mred-zone` | on | Allow leaf functions to use space below the stack pointer. Unavailable on COFF. |
| `-msse3`, `-mssse3`, `-msse4.1`, `-msse4.2` | off | Add SSE instructions to the SSE2 baseline. SSE4.2 includes CRC32. |
| `-mavx`, `-mavx2`, `-mf16c`, `-mfma` | off | Enable AVX, AVX2, half conversions or fused multiply-add. See [contraction](invoke.md#floating-point). |
| `-mavx10.1`, `-mavx10.2` | off | Select the AVX10 level. |
| `-mavx512f`, `-mavx512vl`, `-mavx512bw`, `-mavx512dq` | off | Enable AVX-512 foundation, shorter vectors, byte and word or doubleword and quadword operations. |
| `-mavx512bf16`, `-mavx512fp16`, `-mavx5124fmaps` | off | Enable bfloat16, half precision or four-way fused operations. |
| `-mavx5124vnniw`, `-mavx512vnni`, `-mavx512ifma` | off | Enable packed dot products or integer multiply-add. |
| `-mavx512vbmi`, `-mavx512vbmi2`, `-mavx512bitalg`, `-mavx512vpopcntdq` | off | Enable byte manipulation, bit algorithms or vector population counts. |
| `-mavx512cd`, `-mavx512pf` | off | Enable conflict detection or vector prefetch. |
| `-maes`, `-mvaes`, `-msha`, `-mpclmul`, `-mvpclmulqdq`, `-mgfni` | off | Enable the corresponding cryptographic and finite-field instructions. |
| `-madx`, `-mbmi`, `-mbmi2`, `-mlzcnt`, `-mpopcnt`, `-mmovbe` | off | Enable carry chains, bit manipulation, bit counts or byte-reversing moves. |
| `-mcx16` | off | Enable `cmpxchg16b` and 16-byte-aligned 128-bit integer atomics. Even a const atomic load needs writable memory. |
| `-mamx-tile`, `-mamx-movrs`, `-mapx-f` | off | Enable tile, tile load or APX instructions in assembly. |
| `-mcldemote`, `-mclflushopt`, `-mclwb`, `-mprefetchw`, `-mwbnoinvd` | off | Enable cache management or write prefetch instructions. |
| `-mcmpccxadd`, `-mraoint` | off | Enable conditional or remote atomic operations. |
| `-menqcmd`, `-mmovdir64b`, `-mmovdiri`, `-mmovrs` | off | Enable enqueue, direct stores or read-shared loads. |
| `-mfsgsbase`, `-minvpcid`, `-mpku`, `-mshstk`, `-mvmx` | off | Enable segment base, address invalidation, protection key, shadow stack or virtualization instructions. |
| `-mmonitor`, `-mwaitpkg`, `-mserialize` | off | Enable monitoring, waiting or instruction serialization. |
| `-mmsr-imm`, `-musermsr` | off | Enable immediate or user-mode model-specific register access. |
| `-mrdpid`, `-mrdrnd`, `-mrdseed`, `-mrdtscp` | off | Enable processor ID, random number, seed or ordered timestamp reads. |
| `-mxsave`, `-mxsavec`, `-mxsaveopt`, `-mxsaves` | off | Enable the selected extended processor state save instructions. |

For a fixed-address small-model ELF executable, the compiler can use
32-bit absolute addresses, also in jump tables, whose entries have eight
bytes, or four at size goals. Link such objects without PIE. Compile with
`-fpie` for a PIE. PIC and PIE builds can use four-byte offsets relative
to the table.

With SSE4.2 enabled, `$::_crc32` accepts a 32-bit accumulator and an 8-bit
data operand. The instruction uses the Castagnoli polynomial.

Select an x86-64 level or named CPU from `cc --print-cpus`. Aliases
include `corei7` for `nehalem` and `skx` for `skylake-avx512`. The
`intel` tune selects the x86-64 baseline. Neither 32-bit CPUs nor
`native` are available. For speed, `skylake`, `skylake-avx512`, `znver3`
and derived tunes such as `cascadelake`, `sapphirerapids` and `znver4`
align functions to 32 bytes. Others use 16. Size goals can use less.
Override with `-falign-functions=N`.

AVX2 permits per-lane 32-bit shifts without integer scratch registers.
`-mno-avx` also disables AVX2 and AVX-512. Fixed vectors of any lane count
can be computed in parts, including when integer promotions make an
intermediate wider than the stored result. Fixed vectors can contain
`i128` or `u128`. Their arithmetic uses scalar sequences and their ABI
is that of other fixed vectors of the same size.

### x86-64 interfaces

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

With [call analysis](invoke.md#calls-between-functions), callers can
retain integer registers across direct private calls. Recursive calls
use conservative clobbers. Results and declared clobbers remain part
of the interface. Record transfers of 8 KiB or more use inline loops for
stack and indirect ABI channels.

Manual locations on variadic functions and function pointers override
the automatic locations of named values. The model still places unnamed
arguments and the count register and computes the variadic state. Manual inputs must leave those incoming locations available.
A negative variadic home is contiguous with the incoming stack arguments.
The callee relocates the hardware return address to make room. This layout
requires an unwind format that can describe the relocation when unwind
tables are enabled.

Both C ABIs allow a `variadic(void *arguments "va_list")` binding to
pass directly to a C function taking `va_list`.

- `sysv_abi` points to a `__va_list_tag` with `gp_offset`, `fp_offset`,
  `overflow_arg_area` and `reg_save_area`. Reads update this record.
- `ms_abi` points to the next argument slot. Reads advance the pointer.
  An unnamed `i128` or `u128` travels indirectly in one pointer slot.
- Cross `x` uses its own record with offsets into the saved register banks.

### x86-64 floating point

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

### x86-64 naked functions and tail calls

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
object that needs a GOT entry under `-fpic`, and access relative to `%rip` under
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
| `mips-elf`, `mipsel-elf` | `mips-unknown-elf`, `mipsel-unknown-elf` | `generic` | `x32` |
| `ps1` | `mipsel-unknown-elf` | `r3000` (MIPS I), `-msoft-float` | `x32` |
| `r3000-o32` | `mips-unknown-elf` | `r3000` (MIPS I) | `o32` |
| `r6000-eabi` | `mips-unknown-elf` | `r6000` (MIPS II) | `eabi32` |
| `vr4300-o32` | `mips-unknown-elf` | `vr4300` (MIPS III) | `o32` |
| `vr4300-x64` | `mips-unknown-elf` | `vr4300` (MIPS III) | `x64` |
| `n64` | `mips-unknown-elf` | `vr4300` (MIPS III), `-mfix4300` | `o32` |
| `psp-allegrex` | `mipsallegrexel-sony-psp-elf` | `allegrex` | `eabi32` |
| `allegrex-o32` | `mipsallegrexel-sony-psp-elf` | `allegrex` | `o32` |
| `mips64-n64`, `mips64el-n64` | `mips64-unknown-elf`, `mips64el-unknown-elf` | `mips64` | `x64` |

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

### MIPS options

| Option | Default | Effect |
| --- | --- | --- |
| `-mabicalls` | off | Use [SVR4 abicalls](#mips-position-independent-code). PIC and PIE imply it unless explicitly disabled. |
| `-mbranch-likely`, `-mcond-move`, `-mrotate` | off | Allow branch-likely, conditional move or rotate instructions on CPUs that have them. |
| `-mcmodel=MODEL` small, large, tiny | small | Choose symbol reach. `large` requires a 64-bit address ABI and calls through registers. `tiny` requires Release 6. |
| `-mfp32` | on | Pair 32-bit FPU registers for double precision. |
| `-mfp64` | off | Use 64-bit FPU registers. Requires MIPS III or MIPS32 Release 2 or later. |
| `-mfpxx` | off | Use the floating register convention common to both widths. Keep doubles in even registers. |
| `-mhard-float` | on | Use the FPU and the ABI's floating registers. |
| `-mllsc` | off | Use LL/SC for 32-bit atomics. With MIPS III doubleword instructions, also allow 8-byte aligned 64-bit integer atomics. |
| `-mlong-calls` | off | Call through registers to cross the 256 MiB region boundary of `jal`. |
| `-mmicromips`, `-mmips16` | off | Select microMIPS or MIPS16 encoding in [assembly](assembly.md#mips-assembly). Native compilation rejects both. |
| `-mmips2`, `-mmips3`, `-mmips4`, `-mmips5` | off | Enable the corresponding MIPS ISA level's instructions. |
| `-mmips32`, `-mmips32r2`, `-mmips64`, `-mmips64r2` | off | Enable the named 32-bit or 64-bit ISA features. Use `-march` to select a complete CPU. |
| `-mnan2008` | off | Use IEEE 754-2008 NaN encoding on Release 2 FPUs. Required on Release 6. Assembly declares `.nan 2008`. |
| `-modd-spreg` | off | Permit single-precision values in odd FPU registers. See the ABI restrictions below. |
| `-mshared` | on | In 32-bit abicalls code, allow shared use. Disable for an executable to reach group definitions without the GOT. |
| `-msingle-float` | off | Restrict the FPU to single precision. |
| `-msoft-float` | off | Use integer registers and inline arithmetic for software floating point. |
| `-munaligned-access` | off | Use ordinary loads and stores for misaligned data. Requires system support. Otherwise use merge pairs or byte accesses. |
| `-mvfpu` | off | Select the Allegrex vector unit. Native compilation diagnoses this option. |

#### MIPS CPUs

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
denormals and rounds toward zero, is not modeled. `-mhard-float` asserts
that an FPU is available. It does not change the arithmetic. MIPS-3D, MSA, MDMX,
paired single, and SmartMIPS are not modeled. Release 3 and 5 CPUs
produce Release 2 code and objects.

On VR4300 o32 a 64-bit atomic load or store uses one `ld` or `sd`.
Updates retry `lld` and `scd` in cacheable memory. Use 64-bit mode
or 32-bit kernel mode.

Release 2 includes bit-field, sign extension and byte manipulation
instructions. The assembler accepts `ror` and `rotr` on CPUs with
`rotate`, including VR5400 and VR5500. With no conditional moves,
conditional assignments generally keep branches unless an explicit
[conversion limit](invoke.md#branches) or a CPU model favors selects.

Release 6 CPUs include `mips32r6`, `mips32r6-generic`, `mips64r6`,
`i6400` and `p6600`. They lack branch-likely, conditional moves, HI/LO,
legacy floating comparisons and unaligned word instructions. They enable
ordinary misaligned accesses. Use `-mno-unaligned-access` for byte copies.
These CPUs require 64-bit FPU registers and 2008 NaNs even with o32,
x32 or eabi32. They accept `-mfpxx` and reject `-mfp32`, `-mno-nan2008`,
`-mbranch-likely` and `-mcond-move`. Naked code comparing floating
values must declare `f1` clobbered (`f4` with `-mfpxx`) and leave it
unbound.

#### MIPS errata

The listed CPUs and aliases enable their workarounds with `-march`.
Tuning alone does not. All are off for the generic CPU. Use the negative
form to disable one.

| Option | Default | Enabled by | Effect |
| --- | --- | --- | --- |
| `-mfix-r4000` | off | `r4000` | Read the product immediately to avoid overlapping a multiply with an extended or variable shift. |
| `-mfix-r4400` | off | `r4400` | Keep divides out of delay slots and read the result immediately. This also avoids the R4000 divide errata. |
| `-mfix-r10000` | off | `r10000` | Retry LL/SC with `beql`. Requires branch-likely instructions. |
| `-mfix-loongson3-llsc` | off | `gs464`, `loongson3a`, `gs464e`, `gs264e` | Every attempt of an LL/SC sequence starts with `sync`, and the exit that a compare-exchange takes between `ll` and `sc` starts with `sync`. |
| `-mfix-r5900` | off | `r5900` | Keep the closing branch slot empty in loops of up to six instructions with no other branch. Otherwise the loop can exit after one or two passes. |
| `-mfix4300` | off | (the `n64` profile) | Separate consecutive floating-point multiplies affected by the VR4300 erratum. |

See [MIPS assembly](assembly.md#mips-assembly) for `as` handling of
`-mfix-r5900` and `-mfix-loongson3-llsc`. Omit the latter when passing
Loongson 3 compiler output to GNU as. `cc` inserts the barriers itself.
GNU as compares only the first 15 characters of labels and can insert an
extra `sync` inside a compare-exchange sequence.

#### MIPS floating registers

The ABI selects `-mfp32` for o32, x32 and eabi32, `-mfp64` for n64 and
the CPU setting for x64 (64 bits from MIPS IV and on MIPS64). Release 6
overrides these defaults.

MIPS32 and MIPS64 CPUs with an FPU except GS464, and Allegrex, enable
odd single registers. A single-precision FPU can then use all 32 registers.
With `-mfp32`, functions using doubles keep floating values in even
registers. FPXX and CPUs without odd singles also use even registers.
On o32, `-mfp64 -mno-odd-spreg` produces FP64A objects. Doubles can
still use odd registers with doubleword general registers.

At speed goals, [register spills](invoke.md#instructions-and-registers)
can cross banks for 32-bit values or when both banks hold doublewords.
An FR=0 double keeps its slot. Code without floating values uses no FPU
for integer spills. Entry parameters keep their slots.

### MIPS interfaces

| ABI | Aliases | Notes |
| --- | --- | --- |
| `x32` | `x` on 32-bit triples | 32-bit Cross ABI. Requires a 32-bit triple. |
| `x64` | `x` on 64-bit triples | 64-bit Cross registers. Requires MIPS III or later. |
| `o32` | `32`, `abi32` | Standard 32-bit C ABI. |
| `eabi32` | `eabi`, `eabi-32` | Embedded C ABI used on PSP. |
| `n64` | `64`, `abi64` | Standard 64-bit C ABI. Requires `mips64` or `mips64el`. |

At C boundaries select a C ABI per declaration (`[[abi("n64")]]`)
or per compilation (`-mabi=n64`). The Cross ABIs are incompatible
with C. Under `x64` the triple still sets address width and ELF class.
Registers and cursors are the same at either width.

Cross preserves `s0`–`s7`, `sp` and `fp`. Only the low words of the
saved general registers and `fp` survive `x32`, `o32` and `eabi32` calls,
even on 64-bit CPUs. An `x64` or `n64` function preserves all 64 bits
and saves the upper halves itself when calling a 32-bit ABI. Exception
handlers may change `k0` and `k1` at any time.

With `-fomit-frame-pointer` and a fixed frame, `fp` can serve as a
saved register. Dynamic allocation needs it as frame pointer.
Over-aligned locals use extra space inside their slots. Only an
over-aligned record passed in a parameter, `out` or `inout` cell
realigns the frame through `fp`. Managed frames can exceed 32 KiB.
Out-of-range displacements use full addresses. Multi-instruction
stack adjustments stay outside delay slots.

The format checkers use the [C type mappings](models.md#entry-properties).
In all three C ABIs `char`, `short`, `int`, `long long`, `intmax_t`,
`wchar_t`, `wint_t`, `float` and `double` map to `i8`, `i16`, `i32`,
`i64`, `i64`, `i32`, `u32`, `f32` and `f64` respectively.

| C type | `o32`, `eabi32` | `n64` |
| --- | --- | --- |
| `long` | `i32` | `i64` |
| `size_t`, `ptrdiff_t` | `u32`, `i32` | `u64`, `i64` |
| `long double` | `f64` | `f128` |

#### Wide integers

With 32-bit registers `i64` and `u64` arithmetic uses two words. `o32`
also passes and returns two words. For `i128` and `u128` use four words
or two doublewords in target byte order.

| ABI | Alignment | First argument piece | Result |
| --- | --- | --- | --- |
| `n64` | 16 | Even register `$4` through `$10` or 16-byte stack boundary, as for GCC `__int128` | `v0`, `v1` |
| `x64` | 16 | Next argument register | `v0`, `v1` |
| `o32` | 8 | Even argument slot, continuing on the stack as needed | `v0`, `v1`, `a0`, `a1` |
| `eabi32` | 8 | Even argument register | `v0`, `v1`, `a0`, `a1` |
| `x32` | 8 | Next argument register | `v0`, `v1`, `a0`, `a1` |

Operations expand inline on native register parts, 32 bits on MIPS I,
II, MIPS32 and Allegrex and 64 on MIPS III and later 64-bit ISAs.
Variable division and remainder use a restoring loop unless
`-fwide-digit-division` and a suitable half-width divider favor digit
division. Leading zeros use CLZ or DCLZ where available. Conversions
from `f32` and `f64` use integer instructions.

#### Records and floating arguments

`x64` returns records up to 32 bytes in registers. Under `x32` this
also requires natural alignment and enough integer and floating result
registers. Other records use a hidden result pointer.

`eabi32` passes a record or array larger than four bytes by reference.
The callee copies named arguments, so the caller can pass the original
address. Single-precision FPUs with odd single registers, including
Allegrex, pass `f32` in consecutive registers from `f12`. Other FPUs
use even registers, as in GCC.

`n64` passes structures and unions in remaining argument registers, then
on the stack. A doubleword containing an `f64` in a named structure
argument uses the corresponding floating register. Other chunks, unions
and unnamed arguments use integer registers. Structures of one or two
floating members return in `f0` and `f2`. Other records up to 16 bytes
return in `v0` and `v1`. Larger results use a hidden pointer.

### MIPS floating point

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

Allegrex has a single-precision FPU: `f64` arithmetic is an error. Because
its code uses odd single-precision registers, which MIPS II lacks, Allegrex
assembly declares no ISA level; assemble it with `as -mprofile=psp-allegrex`
or GNU as `-march=allegrex`.
With `-mno-odd-spreg` it uses even registers only and declares MIPS II.

Under `-msoft-float`, `f32` and `f64` travel in general registers and on the
stack according to the selected ABI. Arithmetic, comparisons, conversions
and square root use inline integer instructions. On MIPS64, the `x64` and
soft-float `n64` conventions also carry `f128` in two 64-bit words.
Software arithmetic leaves the floating-point status flags unchanged.

`$::trap()`, like a failed `-fbounds-trap` check, executes `break 7`.

With hardware floating point, `$::sqrt` requires `sqrt.s` or `sqrt.d`.
MIPS I lacks these instructions, so `$::has_intrinsic($::sqrt)` is 0
there with hardware floating point and 1 with `-msoft-float`.
`$::copysign` transfers the sign bit in general registers. `$::fabs` clears it using the sign-operation
rules above. Both preserve the NaN payload. `$::fmin` and
`$::fmax` branch on quiet comparisons, which compare the second operand also
when the first is a NaN, and copy the selected operand.

### MIPS objects and branches

Code with 64-bit addresses (`n64`, and `x64` on `mips64` triples) produces
ELF64 objects. With hardware floating point they assume a 64-bit FPU.
The other ABIs produce ELF32, even on a 64-bit CPU.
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

The default two-instruction sequence forms 64-bit symbol addresses in
`0` through `0x7fff7fff` and `0xffffffff7fff8000` through
`0xffffffffffffffff`. In ELF64, `ld` checks `%hi` against these ranges
unless the same input section uses `%higher` or `%highest` for the same
symbol and addend.

Use `-mcmodel=large` for other addresses. The default ELF64 layout starts
at `0x120000000`. To keep the small model, use a script or `-Ttext`.
Jump tables hold words that `lw` sign-extends. Only `-mcmodel=large`
uses doublewords.

Assembly names general registers by number (`$8`) with 64-bit addresses
and under ABIs whose `elf_abi_tag` is
`"eabi32"` ([models.md](models.md)), such as `eabi32`, because assemblers
read `$t0`–`$t3` there as registers 12–15.

With the tiny model put literals and non-preemptible data defined
in the group within signed 1 MiB of the referring instruction, naturally
aligned. For `LDPC` round the instruction address down to eight bytes
before adding the displacement.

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

Required hazard separation follows CPU interlocks even with scheduling
off. This covers loads, FPU transfers and comparisons, HI/LO writes and
the VR4300 multiply workaround. See `--print-costs` for the selected
latencies. Generic Release 6 and `i6500` use I6400 costs. `p6600` has its
own load, divide and floating transfer costs.

### MIPS position-independent code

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

Without `-mabicalls` there is no GOT. Every access uses `local-exec`
(`%tprel_hi` and `%tprel_lo`). With abicalls, `initial-exec` loads
the offset from the GOT (`%gottprel`). When both static models are
available and the source leaves the choice open, `-fPIC` uses
`initial-exec`. With `-fPIE`, definitions use `local-exec`. Otherwise
only nonglobal definitions in the group default to `local-exec`.
Other references use `initial-exec`. See [ELF thread-local storage](invoke.md#elf-thread-local-storage).

### MIPS language support

Supported: integer and pointer operations, 64-bit integers on 32-bit CPUs,
128-bit integers, hardware and software `f32` and `f64`, structures and
unions by value under every ABI, function pointers, variable-length arrays,
computed goto, `$::patch` values, LL/SC atomics, variadic functions,
`-mabicalls` code,
thread-local storage, the machine-instruction built-ins below, and naked
functions. Register endpoints are available on naked functions and on
managed scalar interfaces. Fixed vectors use scalar lanes. MIPS16,
microMIPS, and the Allegrex VFPU are diagnosed. A `[[musttail]]` call may pass arguments in registers and reuse the
caller’s incoming area for stack arguments. Its result pieces, including
those of 128-bit integers, must agree at both boundaries. The callee is
nonvariadic, the caller leaves variadic state unbound, and both functions
use only `in` parameters. If placing private arguments would overwrite a
register the caller must preserve, the compiler falls back to the callee's
registered ABI.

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

### MIPS instructions

Use the mnemonic after `$::_` with dots replaced by underscores and
operands in assembly order. See `cc --print-instructions` for the forms,
required features, privileged and volatile operations, and forms without
a built-in. [Models](models.md#instruction-entries) can add instructions.

| Built-in | Assembly |
| --- | --- |
| `$::_addu(d, a, b)` | `addu rd, rs, rt` |
| `$::_lw(v, p[1])` for 32-bit elements | `lw rt, 4(base)` |
| `$::_c_eq_s(a, b)` | `c.eq.s` |
| `$::_mtc0(0u32, 11)` | `mtc0 $zero,$11` |

Use `i32` or `u32` for word inputs, `i64` or `u64` for doublewords
(from MIPS III), `f32` or `f64` for floating registers. Outputs need
writable objects. Partial and conditional writes preserve untouched
parts, including indeterminate bytes, without reading an indeterminate
value. Memory operands are `*pointer` or `pointer[index]` with an
encodable offset. Stores need writable memory.

Immediates, coprocessor registers, selects, codes and cache operations
need constants in range. Bit fields must fit, so `$::_ext(d, s, 30, 4)`
is an error. Omit `$zero` on `div`, `divu`, `ddiv` and `ddivu`, as in
`$::_divu(a, b)`.

Some built-ins have additional forms.

| Built-in | Instruction | Needs |
| --- | --- | --- |
| `$::_sqrt`, `$::_abs`, `$::_neg` with `f32` or `f64` operands | `sqrt.s`/`.d`, `abs.s`/`.d`, `neg.s`/`.d`; `$::_neg` of a `u32` is `neg`, which traps | hard float; `sqrt` MIPS II; `f64` not with `-msingle-float` |
| `$::_rfe(in u32 value)` | `jr` through a register with `rfe` in its delay slot; naked functions only (`$::_rfe()` is `rfe` alone) | MIPS I and II |

`cc` diagnoses assembler macros, call forms, branches on the FPU
condition, explicit `$fccN` operands and Release 6 overflow branches,
PC-relative loads and additions, `daui`, `dahi` and `dati`. See below
for raw transfers in naked functions. `$::_wait` needs MIPS32 or MIPS64
even though `as` accepts `wait` for MIPS III.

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

If an instruction needs an extension outside the selected ISA level,
as on Allegrex, `cc` emits `.word` with the mnemonic in a comment. This
also works with assemblers that lack the extension.

The compiler separates accesses to CP0, TLB, Watch and cache resources
that the hardware does not interlock. The processor selected by `-march`
supplies the hazard stages. The distance in intervening instructions is
the write stage minus the read stage minus one. On both the R4000 and
VR4300, `mtc0` needs two instructions before `mfc0` of the same register.
The VR4300 also needs one before `mfc0` of a different register.
Interrupt sampling needs three after a Status or Cause write, and a
coprocessor use needs four after a Status write. A TLB write needs three
before a load or store. A Watch write needs two.

Count issued instructions on each path. A likely slot counts only when
taken. A gap stays on the path that wrote the resource. A jump to unknown
code and its executed slot count toward the gap. For example, returning
after a Status write needs two NOPs before the jump. Returning after an
EntryHi write needs one on R4000 for a possible `tlbp` and none on VR4300,
where one instruction suffices for `tlbp` and two for a load or `mfc0`.
MIPS32 and MIPS64 Release 2 can use EHB instead of NOPs.

After a store, `cache` needs two intervening instructions other than
loads or cache operations. Private calls can count separation common
to every entry or return. An unknown transfer can store in its slot,
requiring the full gap. MIPS I `mfc0` has a load delay. Instruction
fetches must run unmapped or through an unchanged mapping.

### MIPS register bindings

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

### MIPS naked functions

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

### MIPS variadic arguments

A variadic definition reads its unnamed arguments through the states of its
ABI. Under `o32` and `n64`, `va_list` is the same state as `arg_area`, the
value C passes for a `va_list`. On `eabi32` it is `arg_area` without a
double-precision FPU and a pointer to a record with one.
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
integer and floating argument pointers. Under `x32`, each 32-bit word of a
record passed in a floating register occupies the low word of its 8-byte
save slot, including with `-msingle-float`. For forwarding to C, select `o32`,
`eabi32` or `n64`, for example with `[[abi("n64")]]`.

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

### Nintendo 64

Use the big-endian `n64` profile and a flash cart or emulator compatible
with CIC-6102. Save this entry as `start.s`. It assumes a 4 MiB or larger
machine. It leaves space for o32 argument slots, sets the small-data base,
clears BSS and calls `global u32 run()`.

```text
        .section .init,"ax",@progbits
        .set noreorder
        .globl _start
_start:
        lui     $sp,%hi(__stack_top)
        addiu   $sp,$sp,%lo(__stack_top)
        addiu   $sp,$sp,-16
        lui     $gp,%hi(_gp)
        addiu   $gp,$gp,%lo(_gp)
        lui     $8,%hi(__bss_start)
        addiu   $8,$8,%lo(__bss_start)
        lui     $9,%hi(__bss_end)
        addiu   $9,$9,%lo(__bss_end)
        beq     $8,$9,2f
        nop
1:      sw      $zero,0($8)
        addiu   $8,$8,4
        bne     $8,$9,1b
        nop
2:      jal     run
        nop
3:      b       3b
        nop
```

Append this section with your own compatible 4,032-byte boot file.
Without it the linker prints a note and leaves zeros. Such an image
cannot start through the normal boot sequence.

```text
        .section .n64.ipl3,"a",@progbits
        .incbin "ipl3.bin"
```

```sh
as -mprofile=n64 start.s -o start.o
cc -mprofile=n64 -O2 -c main.x -o main.o
ld --oformat=z64 start.o main.o -o app.z64
```

In `model/z64.ld`, IPL3 copies 1 MiB from file offset `0x1000` to
`0x80000400` and enters at that address. The initialized program must
fit in that block. BSS may extend beyond it. Leave stack space below
`0x80400000`. Put cartridge data in `.rom` or `.rom.*`. Its symbols
(including `__rom_start` and the exclusive `__rom_end`) are PI cartridge
addresses, file offsets plus `0x10000000`. Give these directly to PI for
DMA. Any bytes incidentally copied into RAM after the program can be
overwritten at startup. In a custom layout keep `ipl3` and `program`
and place other loaded sections at their file offsets with `.p`.

The file is big-endian, zero-padded to a power of two from 2 to 64 MiB.
To change its header, edit the format application in a copy of the layout
and use `ld -T`. For example, `format(z64, title = "MY GAME", code = "NABE",
version = 1)` sets a space-padded 20-byte title, four-byte game code
(including region) and version byte. The other parameters are `timing`
(the PI bus word), `clock` and `release`. The two checksum words cover
the full 1 MiB copied by IPL3.

### PlayStation

Use `-mprofile=ps1` for little-endian R3000 code with software floating
point and the `x32` ABI. The registry includes generic COP2 transfers.
There are no named Geometry Transformation Engine (GTE) registers or
geometry commands such as RTPS and NCLIP.

Save this as `start.s`. A PS-X EXE loader sets the stack and global
pointer and can clear the zero range from the header. This entry also
sets both registers and clears that range for loaders that only copy
the program and jump. It calls `global u32 run()`.

```text
        .section .init,"ax",@progbits
        .set noreorder
        .globl _start
_start:
        lui     $sp,%hi(__stack_top)
        addiu   $sp,$sp,%lo(__stack_top)
        lui     $gp,%hi(_gp)
        addiu   $gp,$gp,%lo(_gp)
        lui     $8,%hi(__bss_start)
        addiu   $8,$8,%lo(__bss_start)
        lui     $9,%hi(__bss_end)
        addiu   $9,$9,%lo(__bss_end)
        beq     $8,$9,2f
        nop
1:      sw      $zero,0($8)
        addiu   $8,$8,4
        bne     $8,$9,1b
        nop
2:      jal     run
        nop
3:      b       3b
        nop
```

```sh
as -mprofile=ps1 start.s -o start.o
cc -mprofile=ps1 -O2 -c main.x -o main.o
ld --oformat=psexe start.o main.o -o app.exe
```

The 2,048-byte header precedes one contiguous RAM image. The default
`model/psexe.ld` starts it at `0x80010000`, rounds its size up to a
whole number of 2,048-byte sectors and puts BSS just above it. Leave
room for the stack below `0x801fff00`. When changing the layout, keep
`__stack_top` and `_gp` in agreement with the format's `stack` and
`gp` parameters. The file is for an executable loader. It contains
no disc file system.

### PlayStation Portable

Use `-mprofile=psp-allegrex` for EABI32. This `start.s` uses the stack
and cleared BSS provided by the loader. It calls `global u32 run()`.
Returning zero exits to the menu, any other result stops in a loop.

```text
        .section .init,"ax",@progbits
        .set noreorder
        .globl _start
_start:
        lui     $gp,%hi(_gp)
        addiu   $gp,$gp,%lo(_gp)
        jal     run
        nop
        bnez    $2,halt
        nop
        jal     exit_game
        nop
halt:   b       halt
        nop
        .text
exit_game:
        jr      $ra
        nop
        .section .rodata,"a",@progbits
library:
        .asciz  "LoadExecForUser"
        .balign 4
numbers:
        .word   0x05572a5f
        .section .lib.stub,"a",@progbits
        .word   library
        .short  0,0
        .byte   5,0
        .short  1
        .word   numbers,exit_game
```

```sh
as -mprofile=psp-allegrex start.s -o start.o
cc -mprofile=psp-allegrex -O2 -c main.x -o main.o
ld --oformat=pbp start.o main.o -o EBOOT.PBP
```

The final 20 bytes are a function import descriptor. Its fields give
the library name address, version and flags, descriptor length in words,
variable and function counts and addresses of the number and stub tables.
The loader resolves the numeric ID of `sceKernelExitGame` and replaces the
two instructions at `exit_game`. For more calls, add IDs and eight-byte
stubs in matching order, update the count and give each library its own
descriptor. The layout supplies module information and exports the entry
and module record.

Use a copy of `model/pbp.ld` with `-T` to set
`format(pbp, title = "My Game", category = "MG", version = "1.00")`.
These strings become TITLE, CATEGORY and DISC_VERSION in PARAM.SFO.
They can occupy up to 127, 3 and 7 bytes respectively before the zero
terminator. To include menu art, put a PNG in `.pbp.icon0` with
`.incbin`. The other slots are `.pbp.icon1` (PMF), `.pbp.pic0` and
`.pbp.pic1` (PNG). Leave unused slots out.

DATA.PSP is a fixed-address ELF at `0x08804000` for PPSSPP and custom
firmware that accepts unsigned homebrew ELF files. A relocatable PRX
would also need segment-indexed MIPS jump and paired high/low relocations.
Those records are unavailable to image formats.

## AArch64

AArch64 uses little-endian ELF64, 64-bit pointers and GNU A64 assembly.
Linux triples select `aarch64-linux` and other supported triples select
`aarch64-elf`. Darwin and Windows have no code generator.
See [A64 assembly](assembly.md#aarch64-assembly) and
[Linking](invoke.md#linking) for object and executable support.

| Profile | Triple | CPU | ABI |
| --- | --- | --- | --- |
| `aarch64-linux` | `aarch64-unknown-linux-gnu` | `generic` (Armv8-A) | `x` |
| `aarch64-elf` | `aarch64-none-elf` | `generic` (Armv8-A) | `x` |
| `switch` | `aarch64-none-elf` | `armv8-a+crc+crypto`, `-mtune=cortex-a57 -fpie` | `x` |

The `switch` profile follows devkitA64's options for Nintendo Switch
homebrew. It reserves `x18` and rejects `[[thread_local]]` declarations
because it has no thread pointer.

### AArch64 options

| Option | Default | Effect |
| --- | --- | --- |
| `-mcmodel=MODEL` tiny, small, large | small | Use page-relative addresses (`small`), signed 1 MiB reach (`tiny`) or full addresses, indirect calls and absolute jump tables (`large`). Large rejects PIC and PIE. |
| `-mstrict-align` | off | Split underaligned accesses. Otherwise memory must permit unaligned loads and stores. |
| `-marmv8-a` | on | Select the Armv8-A base architecture. |
| `-marmv8-r` | off | Select the Armv8-R architecture. |
| `-marmv8.1-a`, `-marmv8.2-a`, `-marmv8.3-a`, `-marmv8.4-a`, `-marmv8.5-a` | off | Enable the named Armv8-A level and earlier levels. |
| `-marmv8.6-a`, `-marmv8.7-a`, `-marmv8.8-a`, `-marmv8.9-a` | off | Enable later Armv8-A levels. |
| `-marmv9-a`, `-marmv9.1-a`, `-marmv9.2-a`, `-marmv9.3-a`, `-marmv9.4-a` | off | Enable the named Armv9-A level. |
| `-marmv9.5-a`, `-marmv9.6-a`, `-marmv9.7-a`, `-marmv9.8-a` | off | Enable later Armv9-A levels. |
| `-mfp`, `-msimd` | on | Use hardware floating point and Advanced SIMD. Disabling FP also disables SIMD. |
| `-mcrc`, `-mcrypto`, `-maes`, `-msha2`, `-msha3`, `-msm4` | off | Enable checksums or the corresponding cryptographic instruction sets. |
| `-mbf16`, `-mfp16`, `-mfp16fml`, `-mfp8`, `-mfp8dot2`, `-mfp8dot4`, `-mfp8fma` | off | Enable reduced-precision formats, dot products or fused operations. |
| `-mfaminmax`, `-mfcma`, `-mfprcvt`, `-mfrintts`, `-mjscvt` | off | Enable floating extrema, complex arithmetic or conversion instructions. |
| `-mdotprod`, `-mrdma`, `-mi8mm`, `-mf16mm`, `-mf32mm`, `-mf64mm` | off | Enable dot products, rounding multiply-adds or matrix multiplication. |
| `-mf16f32dot`, `-mf16f32mm`, `-mf8f16mm`, `-mf8f32mm` | off | Enable mixed-precision dot or matrix operations. |
| `-mcmpbr`, `-mcssc`, `-mflagm`, `-mflagm2`, `-mlut` | off | Enable compare-and-branch, scalar operations, flag manipulation or lookup tables. |
| `-mlse`, `-mlse128`, `-mlsfe` | off | Enable atomic operations, 128-bit atomics or floating-point atomics in memory. |
| `-mlsui`, `-mrcpc`, `-mrcpc2`, `-mrcpc3` | off | Enable unprivileged loads and stores or the indicated level of release consistency. |
| `-mls64`, `-mmops`, `-mmops-go`, `-mpcdphint` | off | Enable block transfers, memory operations or cache hints. |
| `-msve`, `-msve2`, `-msve2p1`, `-msve2p2`, `-msve2p3` | off | Enable scalable vector instructions in assembly. |
| `-msve-aes`, `-msve-aes2`, `-msve-bitperm`, `-msve-sha3`, `-msve-sm4` | off | Enable scalable cryptography and bit permutation. |
| `-msve2-aes`, `-msve2-bitperm`, `-msve2-sha3`, `-msve2-sm4` | off | Select SVE2 with the named extension. |
| `-msve-b16b16`, `-msve-b16mm`, `-msve-bfscale`, `-msve-f16f32mm` | off | Enable scalable reduced-precision arithmetic. |
| `-msme`, `-msme2`, `-msme2p1`, `-msme2p2`, `-msme2p3` | off | Enable scalable matrix instructions in assembly. |
| `-msme-b16b16`, `-msme-f16f16`, `-msme-f64f64`, `-msme-f8f16`, `-msme-f8f32`, `-msme-i16i64` | off | Enable matrix operations on the indicated types. |
| `-msme-lutv2`, `-msme-mop4`, `-msme-tmop` | off | Enable matrix table operations and outer products. |
| `-mssve-aes`, `-mssve-bitperm`, `-mssve-fexpa`, `-mssve-fp8dot2`, `-mssve-fp8dot4`, `-mssve-fp8fma` | off | Enable streaming SVE extensions. |
| `-mgcs`, `-mmemtag`, `-mpauth`, `-mpauth-lr` | off | Select guarded stacks, memory tagging or pointer authentication instructions. |
| `-mpredres`, `-msb`, `-mssbs` | off | Enable speculation controls. |
| `-mcpa`, `-mmtetc` | off | Enable checked pointer arithmetic or virtual memory tagging. |
| `-md128`, `-mpoe2`, `-mthe` | off | Select 128-bit page descriptors and system registers, stage 1 permission overlays or translation hardening. |
| `-mgcie`, `-mmpamv2` | off | Select the GICv5 CPU interface or MPAMv2 system registers. |
| `-mlscp`, `-mtme` | off | Enable acquire/release pairs or transactional memory. |
| `-moccmo`, `-mpops` | off | Enable outer cache maintenance or data cache operations to the point of physical storage. |
| `-mtlbid`, `-mxs` | off | Enable TLB invalidation domains or limited TLB maintenance. |
| `-mrng`, `-mtev`, `-mwfxt` | off | Enable random number generation, TIndex exception-like vectors or timed waits for events and interrupts. |
| `+profile` | off | Use `-march=generic+profile` for statistical profiling. The separate `-mprofile=NAME` selects a compiler configuration. |

Each level requires its predecessor. As in GCC, `armv8-a` enables
`fp` and `simd`, `armv8.1-a` adds `lse`, `crc` and `rdma`, and `armv9-a`
adds `sve2` and its prerequisites. `armv9.7-a` and `armv9.8-a` are
Clang levels.

Disabling a feature keeps the level but removes dependent extensions.
`-march=armv8.1-a+nolse` keeps `armv8.1-a`, `crc` and `rdma`.
`-march=armv8-a+nofp` keeps only `armv8-a`. `-mno-simd` disables both
`dotprod` and `sve`.

- `crypto` requires `aes` and `sha2`. Disabling it also disables `sm4`.
- `sve2-aes` selects `sve2` with `sve-aes`. The same rule applies to
  `bitperm`, `sha3` and `sm4`.
- Explicit `fp16fml` enables `fp16`. Disabling `fp16` disables `fp16fml`.
  The `armv8.4-a` level enables `fp16fml` without `fp16`.

`cc --print-cpus` lists levels, CPUs and aliases. For example, `ares`
names `neoverse-n1` and `cobalt-100` names `neoverse-n2`. A big.LITTLE
pair such as `cortex-a57.cortex-a53` uses its big core. CPU defaults
can omit optional features. `cortex-a57` includes CRC. Use
`-march=cortex-a57+crypto` for cryptography as well. Generic and
Cortex-A53 scheduling use Cortex-A53 costs. Cortex-A57 and its pair
use Cortex-A57 costs. Inspect the tune with `--print-costs`.

### AArch64 interfaces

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

With [private interfaces and register analysis](invoke.md#calls-between-functions),
direct calls can omit unused inputs and pass 32- or 64-bit integer or
pointer `out` and `inout` cells by value. An `inout` value can use its
address register in both directions. Other returns use a free `x0`,
then `x1`–`x7` and `x9`–`x15`. Remaining parameters, the ordinary
result and preserved registers follow the ABI.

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
be passed to a C function that takes a `va_list`. The Cross ABI `x` uses a
`va_list` record with two 32-bit register counts followed by the stack,
integer and floating argument pointers. `gp_arg_area` and `fp_arg_area`
point to saved unnamed argument registers and `overflow_arg_area` to
unnamed stack arguments.

### AArch64 code generation

`cc -S` writes GNU syntax. `cc -c` uses the integrated assembler.

- Integers through 128 bits, `bool`, pointers and labels support scalar
  operations and [bit intrinsics](#bit-intrinsics). A 128-bit integer
  occupies a pair of general registers. `fptr` is `f64`.
- With `simd`, fixed vectors use SIMD registers. Vectors wider than 128
  bits use successive pieces. Without `simd`, fixed vectors use scalar
  lanes. A partial last piece touches only its active
  bytes. With SIMD the Cross ABI splits 129–512 bits into 128-bit pieces. AAPCS64
  passes and returns them indirectly. The same carriers hold `i128` and
  `u128` lanes, with scalar arithmetic.
- Automatic vectorization uses 128-bit operations. Some operations,
  including 64-bit integer lane multiplication, run one lane at a time.
  A floating selection preserves the selected NaN payload and zero sign.
  Without reassociation, reductions add in source order.
- Records and arrays can be copied at any alignment and passed or
  returned as the ABI specifies. Transfers of at least 8 KiB use inline
  loops. Calls can carry split arguments and results, `out` and `inout`
  cells, variadic register shadows and hidden counts.
- Labels, computed jumps and `global label` are supported. Out-of-range
  conditional branches can use trampolines. Small-model jump tables
  use relative offsets. PIC references to preemptible symbols use the GOT.
- Aligned integer and pointer atomics use acquire/release and exclusive
  operations. LSE supplies direct updates. Aligned 128-bit integer
  atomics use paired exclusives or `casp` with LSE. Even an atomic load
  of this width needs writable memory. Floating compare-exchange on
  `f32` and `f64` compares bits.
- ELF thread-local objects use `tpidr_el0`. See
  [TLS models](invoke.md#elf-thread-local-storage).

#### AArch64 registers and tail calls

Naked functions accept automatic or direct register endpoints.
Under AAPCS64, for example, an initial `u32` and `f64` name `w0` and
`d0`. A naked `[[musttail]]` emits a `b` to a callee whose argument
registers already hold the values. A linker veneer or PLT entry may
overwrite `x16` and `x17` (IP0 and IP1). The compiler rejects arguments
in these registers when the target can be preempted or the branch may
need a veneer, including jumps to external definitions.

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

#### AArch64 floating point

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

#### AArch64 frames and memory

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

A frame slot out of reach of `sp` normally uses `x16`. If a fixed
operand occupies `x16`, the compiler uses a free temporary from
`x9`–`x17`. Reserving `x16` is an error for an access that needs it.

With `-mstrict-align`, packed members,
underaligned typedefs and record copies use units their alignment allows.
Underaligned vectors use byte accesses. Vectorized loops keep element
alignment. Use this mode for bare metal with the MMU off.

Variable-length arrays use a stable frame base while their storage adjusts
`sp`; leaving their scope restores `sp`. The address intrinsics read `x30`
captured at entry and the current `sp`, respectively. A variable-length
allocation checks its bound and size and traps on an invalid bound or overflow.

Each integer `$::patch` expression from 8 through 64 bits has one
naturally aligned writable ELF cell. Copies within a function read the
same cell. An optional sink receives its address, and an address-width
initializer can contain a symbol plus an addend.

`cc` reports the following with an error at their source location instead:
`f80` values, scalable vectors, by-value vector
arguments and results larger than the ABI model's 65,535-bit width limit,
and a `[[musttail]]` call
whose stack arguments exceed the incoming area, whose by-reference record
copies have no surviving storage, whose register preservation or result
channels are incompatible, or that leaves bound variadic state. A tail
transfer can forward an unchanged input in a caller-preserved register.
An indirect return forwards the incoming result address. Variadic state that saves SIMD registers
requires the `fp` target feature.

### Nintendo Switch

Use `-mprofile=switch` for position-independent AArch64 code. Save the
following as `start.s`. It assumes a homebrew loader that maps all three
segments with one load bias, zeroes BSS, supplies a stack and sets the
return address. The entry applies the static PIE relocations before
calling any compiled code. Each store uses the explicit addend, so this
works even when the loader has already relocated the image. The branch
to `global u32 run()` lets it return directly to the loader.

```text
        .section .init,"ax",%progbits
        .global _start
_start:
        adrp    x9, __image_start
        add     x9, x9, :lo12:__image_start
        adrp    x10, __rela_start
        add     x10, x10, :lo12:__rela_start
        adrp    x11, __rela_end
        add     x11, x11, :lo12:__rela_end
1:      cmp     x10, x11
        b.eq    2f
        ldr     x12, [x10]
        ldr     x13, [x10, #16]
        add     x13, x13, x9
        str     x13, [x9, x12]
        add     x10, x10, #24
        b       1b
2:      b       run
```

```sh
as -mprofile=switch start.s -o start.o
cc -mprofile=switch -O2 -c main.x -o main.o
ld --oformat=nro start.o main.o -o app.nro
```

The first instruction branches over the NRO and MOD0 headers. The
`model/nro.ld` layout starts at zero. Its RX, read-only and writable
segments occupy consecutive 4 KiB pages. MOD0 gives signed offsets
relative to itself for `.dynamic`, the BSS bounds and a reserved module
object in BSS. The dynamic table describes the `R_AARCH64_RELATIVE`
entries, including pointers in the GOT. Keep absolute pointers in
writable data. There is no dynamic symbol lookup or system service
startup. The 32-byte build ID field holds a little-endian 64-bit FNV-1a
digest followed by zeros. It covers the mapped file bytes with the ID
field zero, excluding assets and BSS.

For menu art, include a 256 by 256 JPEG in `.nro.icon` with `.incbin`.
The linker appends an ASET header, the icon and a NACP with the American
English name and publisher. To set these strings, edit a copy of the
layout and use `ld -T`. For example,
`format(nro, assets = 1, title = "My Game", author = "A. Dev", version = "1.0")`
also includes metadata without an icon. The three limits are 511, 255
and 15 bytes before the terminators. Assets are outside the loaded image.

## PowerPC

| Profile | Triple | CPU | ABI |
| --- | --- | --- | --- |
| `powerpc-linux` | `powerpc-unknown-linux-gnu` | `750` | `x` |
| `powerpc-eabi` | `powerpc-none-eabi` | `750` | `x` |
| `gamecube` | `powerpc-none-eabi` | `gekko` | `x` |
| `wii` | `powerpc-none-eabi` | `broadway` | `x` |
| `wiiu` | `powerpc-none-eabi` | `espresso` | `x` |

The target is 32-bit big-endian PowerPC (6xx and 7xx families).
`cc -S` emits [GNU assembly](assembly.md#powerpc-assembly).
`cc -c` and `as` produce ELF32. [`ld`](invoke.md#powerpc) links
static executables including PIE. See
[PowerPC instructions](models.md#powerpc-instructions) for the
`model/powerpc_instructions.xm` table.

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

### PowerPC options

| Option | Default | Effect |
| --- | --- | --- |
| `-mhard-float` | on | Use floating registers and instructions. Disable with `-mno-hard-float` for inline software floating point. |
| `-mfp-graphics` | on | Allow `fres`, `frsqrte`, `fsel` and `stfiwx`. On the default 750, disabling this also turns off `hard-float`. |
| `-mpaired` | off | Allow [paired singles](#paired-singles), quantized transfers and `dcbz_l` on supported CPUs. |

`-march=CPU` selects the processor: `generic`, `601`, `603`, `603e`, `604`,
`604e`, `740`, `750`, `g3`, `750cl`, `gekko` (Nintendo GameCube), `broadway`
(Wii), or `espresso` (Wii U).

The 750 implements `$::sqrt` inline. With `-mfp-graphics` the compiler
refines a reciprocal square root estimate using fused operations. The
result rounds to the operand type, including when `-ffp-contract=off`.
With `-ffast-math`, finite values and all traps masked, division by a
square root can multiply by the refined reciprocal directly. This also
applies to paired singles and can change the last bits of the quotient.

### PowerPC small data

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

### PowerPC interfaces

| ABI | Aliases | Use |
| --- | --- | --- |
| `x` | | The Cross ABI: default for global, unresolved, and indirect calls. |
| `sysv_ppc` | `ppc-sysv` | The System V C ABI of 32-bit GNU/Linux. |
| `eabi_ppc` | `ppc-eabi` | The embedded C ABI of bare-metal toolchains such as devkitPPC. |

Under the shipped ABIs, calls preserve `r14`–`r31`, `f14`–`f31` without the second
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

Frame setup and teardown take temporary registers from `r0`, `r11` and
`r12`. Distant stack accesses need `r11` or `r12` free of fixed operands.
The compiler diagnoses an operation if the interface and reservations
leave no suitable temporary.

A model can place the caller link word and back chain independently.
The back chain needs a separate word at a signed 16-bit offset from
the stack pointer. Without `paired`, a fully custom function saves
a floating register as a 64-bit double. With `paired`, a function that
must save both the double and the second lane is an error.

With `-mno-hard-float`, `f32` and `f64` use general registers and stack slots
under the selected calling convention. A variadic function keeps the usual
`va_list` layout and saves only the general argument registers. Arithmetic,
conversions, comparisons and square root use integer instructions and
leave FPSCR unchanged.

The generator supports integers through 128 bits, `f32` and `f64`, records
and arrays, static data, switch tables, direct and indirect calls,
sibling calls and `[[musttail]]`, variable-length arrays, machine instruction
built-ins, constrained `[[naked]]` functions, debug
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
instructions keep the order of selection. At speed goals the compiler
saves and restores registers with separate stores and loads when all
offsets fit signed 16-bit displacements. At `-Os` and `-Oz` it uses
`stmw` and `lmw` for runs of at least three registers ending at `r31`
and can share the return sequence between functions.

For `sysv_ppc`, a variadic call sets `cr1eq` if it uses floating argument
registers and clears it otherwise. Under both C ABIs, `va_list` binds a
`void *` to the System V record. It holds one-byte counts `gpr` and `fpr`
of argument registers already used, two padding bytes and the pointers
`overflow_arg_area` and `reg_save_area`.

Under `x`, the `va_list` record holds two 32-bit register counts followed
by the stack, integer and floating argument pointers. `gp_arg_area` and
`fp_arg_area` point to the first unnamed arguments in the saved register
banks and `overflow_arg_area` to the unnamed stack arguments. The floating
save area holds each `f32` record member as an `f64`. `$::variadic_next`
converts it back to `f32`, even when later members are on the stack.

The Cross ABI passes an `i128` or `u128` as four 32-bit words, most
significant first. Arguments use the remaining registers through `r10`
and continue on the stack. Results occupy `r3` through `r6`. The compiler
expands operations on these integers inline, including division, remainder
and conversions. Both C ABIs pass each 128-bit argument by address
in a caller-owned copy. For a result, the caller passes its address first in `r3`.
Memory holds the most significant word first. Converting an `i128` result
to a `u128` argument preserves all four words.

At speed goals, `-fdiv-by-constant` can replace a 64-bit division by a
constant with word products and carries. With `-fwide-digit-division`,
variable 64-bit division can use `divwu` to estimate quotient digits.
A quotient and remainder of the same operands in one block can share
the division.

Fixed vectors use scalar lanes where paired singles do not apply.
Atomics wider than 32 bits are unsupported.

### PowerPC addressing

ELF thread-local objects use local-exec or initial-exec addressing. On
entry, `r2` must point 0x7000 bytes past the start of the current thread's
TLS block. A profile that uses `r2` for small data cannot also use TLS.
See [ELF thread-local storage](invoke.md#elf-thread-local-storage) for the model selection.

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

Inline alternatives use neither branches nor data tables. The compiler
can also recognize an operation written out with shifts and masks under
`-fpeephole2`. Small integers can use zero-extended 32-bit operations
and wide integers can combine results from their halves.

Allegrex's `clz`, `clo`, `wsbh`, `wsbw`, `rotr`, and `rotrv`
appear as `.word` directives with the instruction in a comment; its `clz`
and `clo` are SPECIAL functions 0x16 and 0x17, not the MIPS32 encodings.

## Limits on all targets

- [Bounds checks](invoke.md#program-semantics) need known array bounds.
- See [Debugging information](invoke.md#debugging-information) for
  variable locations. Naked functions have no call-frame information.
  AArch64 ELF thread-local locations require a linker with static
  `R_AARCH64_TLS_DTPREL64` support.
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
