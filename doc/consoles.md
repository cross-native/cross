# Console images

Choose the profile with `cc -mprofile=NAME` and the file format with
`ld --oformat=FORMAT`. Each layout listed below is embedded in `ld`
and available in `model/`. Follow the start file link to save your
own entry assembly. Supply that object and your program at link time.

| Console | CPU | Profile | Format | Layout | Start file | Other user inputs |
| --- | --- | --- | --- | --- | --- | --- |
| Nintendo 64 | VR4300 | `n64` | `z64` | `z64.ld` | [start.s](#nintendo-64) | Compatible IPL3 for boot, optional ROM assets |
| PlayStation | R3000 | `ps1` | `psexe` | `psexe.ld` | [start.s](#playstation) | PS-X EXE loader |
| PSP | Allegrex | `psp-allegrex` | `pbp`, `prx` | `pbp.ld`, `prx.ld` | [start.s](#playstation-portable) | Import stubs, optional artwork |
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

## Choosing an entry

Check the loader's contract before using a managed function. When it
jumps with a usable stack, no return address and no arguments, define a
[model ABI](models.md#entries-without-a-caller) with `no_caller = true`
and the guaranteed stack alignment. For a 16-byte aligned stack the
shipped stack-only entry also works without parameters.

```x
global void run();

[[abi("linux-start"), noreturn]]
global void _start() {
    run();
    for (;;) {}
}
```

The name of the ABI does not install Linux services.
The loader must also have set up any bases, initialized data, cleared
BSS and enabled the processor features the program uses.

* A PS-X EXE loader can supply the header's stack, global pointer and
  zero range. The example repeats that work for less complete loaders.
  PSP startup has a stack but also sets the global pointer and calls an
  imported exit function. Wii U code requires both small-data bases and
  a stack from its loader.
* The Switch example receives a return address and relocates the image.
  Keep the loader's return convention when the module can return.
* The Nintendo 64, GBA, both DS processors, 3DS and GameCube/Wii
  examples establish their own stacks. Keep the start file or write a
  `naked` bootstrap that sets the stack pointer before transferring to
  managed code. A managed prologue can use the stack before the first
  statement. An ABI for a jump with no valid stack would also need a way
  to specify where the new stack comes from.

## Nintendo 64

For a general exception vector you install yourself, use
`[[interrupt("irq")]] global void dispatch()`. Reserve k0 and k1.
The vector must reach the handler without changing the interrupted
registers, for example with a jump and a `nop` delay slot. Set up a
writable stack and enable COP1 before using floating point. The
handler acknowledges the source and returns with `eret`. A handler
that enables nested exceptions should use `irq_nested` and must mask
them again before returning. The exit uses k0 to restore Status and EPC.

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

### Reality Signal Processor

The [RSP](targets.md#nintendo-64-signal-processor) runs a separate program
in IMEM. Profile `n64-rsp` selects big-endian MIPS, plain symbol names and
`-mcmodel=tiny`. Code starts at 0x1000 and data at zero, so one signed
low half suffices for an address. The vector constants of the compiler
come first in DMEM, followed by `.sdata`, where vector instructions need
no base register. There is no startup code. For example, save this
program as `add.x`.

```text
global u32 item = 123;
[[section(".text.start")]]
global void run() {
    item += 3;
    $::_break();
}
```

```sh
cc -mprofile=n64-rsp -O2 -Wframe-larger-than=0 -Werror -c add.x -o add.o
ld -T model/rsp.ld -o imem=code.bin -o dmem=data.bin add.o
```

Load each file at byte zero of its memory, clear the rest of DMEM and
start at PC zero. At the break the first word in DMEM is 126. The
layout checks each 4096-byte bound including uninitialized objects.
Set `$sp` to the top of reserved DMEM space before calling a function
with a frame. Scalar multiplication up to 32 bits uses the vector
accumulator when a product survives optimization. Keep it outside a
sequence of built-ins with a running sum. Division and remainder that
still need a divide instruction after optimization are errors.

For a vector example, [the four-tap resampler](../test/target/mips/assembler/rsp_resample.x)
uses two words at DMEM offset 16 for the initial 16.16 sample position
and step. Put the signed halfword samples at 256 and 64 rows of four
signed Q15 coefficients at 1024. Keep all four taps in the sample buffer
for each output. The eight outputs start at 2048.
[The vertex transform](../test/target/mips/assembler/rsp_matrix.x)
takes eight x, eight y, eight z and eight w values at 256, with a
row-major 4 by 4 matrix at 1024. It writes the four output vectors
at 2048 and the far-plane mask at 2112. Both programs use the same
build commands as `add.x`.

[Three sound kernels](../test/target/mips/assembler/rsp_sound.x) process
eight signed halfwords per call. Compile with one of the following
definitions. Add `-DBUILTINS` to try the instruction forms of the same
vector operations. Load the linked DMEM image before supplying inputs.

| Definition | Inputs in DMEM | Result |
| --- | --- | --- |
| `-DRESAMPLE` | Same position, step, samples and weights as the four-tap example | Samples at 2048 and the next position at 16 |
| `-DPREDICT` | Two previous samples at 268 and 270, residuals at 272, two rows of eight signed Q15 coefficients at 1024 | Reconstructed samples at 2048 |
| `-DMIX` | Source at 256, gains at 272 and steps at 288, four destination vectors at 2048 | Updated destinations and gains |

The resampler loads two four-tap neighborhoods and their weights into
the two halves of a vector pair. It sums the high and low parts of the
products in the accumulator and rounds once per output.

In the predictor, lane `i` takes the dot product of the previous two
samples with column `i` of the table. For each earlier residual `j` in
this block, add its product with column `i-j-1` of the second row. Round
the Q15 sum, saturate, then add residual `i` with signed saturation.
The mixer uses gain lanes 0 through 3. It rounds and saturates each Q15
product before the saturating add. All eight gain lanes advance by
their corresponding steps with 16-bit wraparound.

The optional execution test accepts `CROSS_RSP_RUNNER`, an executable
called with IMEM, initial DMEM and output file names. Start at PC zero
with `$sp` set to 4096, run to `break` and write all 4096 bytes of DMEM
in address order.

Overlays can share an IMEM address. In a copy of the layout, select the
resident text explicitly and add these images for sections `.filter`
and `.transform`. Check that the resident code ends by 0x1800. Write
the alternatives with `-o filter=filter.bin -o transform=transform.bin`
and load one at IMEM byte 0x800 before calling it.

```text
image filter (.v = 0x1800, .p = 0) {
    text { *(.filter) };
    assert(.v <= 0x2000, "filter exceeds the overlay slot");
}
image transform (.v = 0x1800, .p = 0) {
    text { *(.transform) };
    assert(.v <= 0x2000, "transform exceeds the overlay slot");
}
```

### Calling a compiled routine from RSP assembly

Suppose the resident program leaves IMEM bytes 0x800 through 0x8ff and
DMEM bytes 0x600 through 0x60f free. Put the following in `filter.x`.
The two input vectors live in `$v05` and `$v17`. The scalar in `$s2`
supplies the second coefficient after adding three. The result is the
rounded Q15 product of the new coefficient vector and the bitwise XOR
of the inputs.

```c
typedef i16 V [[ext_vector_type(8)]];
global V bias = {10,20,30,40,50,60,70,80};
[[section(".text.filter"), clobber("t4", "at", "v11")]]
global V filter(in V x "v05", in V w "v17", in u32 k "s2") -> "v23" {
    V a = bias, b, r;
    u32 next = k + 3;
    $::_mtc2(next, a, 2);
    $::_vxor(b, x, w, 0);
    $::_vmulf(r, a, b, 0);
    return r;
}
```

Give every input and result a register and leave the ABI implicit.
Only the result and the registers in `clobber` may change. The RSP
backend checks the final instructions and names any extra register
that would be written. It inserts no save to extend the list. Use
`-Wframe-larger-than=0 -Werror` to forbid spill space too. The caller
must finish its use of the accumulator, flags and divider before
calling. This routine overwrites the accumulator.

Save the following layout as `slot.ld`. The virtual addresses resolve
the call and the address of `bias`. Both files start at byte zero. The
data lies above the first 1024 bytes of DMEM. Compile a routine that has
vector constants for such a slot with `-mdata-bases=none`.

```text
image imem (.v = 0x1800, .p = 0) {
    text { *:*(.text.filter .text .text.*) };
    assert(.v <= 0x1900, "filter code exceeds slot");
}
image dmem (.v = 0x600, .p = 0) {
    data { *:*(.rodata* .data* .sdata*) };
    assert(.v <= 0x610, "filter data exceeds slot");
}
```

```sh
cc -mprofile=n64-rsp -O2 -Wframe-larger-than=0 -Werror -c filter.x -o filter.o
ld -T slot.ld -o imem=filter.bin -o dmem=bias.bin filter.o
```

Place `filter.bin` at offset 0x800 in the IMEM image and `bias.bin` at
offset 0x600 in the DMEM image. The assembly caller below reads two
vectors at DMEM 0x100 and 0x110 and writes one at 0x120. Its `jal`
sets `$ra`, and the compiler supplies `jr $ra` with its delay slot.

```text
.text
.set noreorder
addiu $s2,$zero,256
lqv $v05,0($s2)
lqv $v17,16($s2)
jal 0x1800
nop
sqv $v23,32($s2)
break
```

## PlayStation

A replacement exception vector can jump to a function declared
`[[interrupt("irq")]] global void dispatch()`. The R3000 return
jumps to EPC with `rfe` in the delay slot. Leave k0 and k1 free.
Use an ordinary function for a callback invoked by the BIOS.

Use `-mprofile=ps1` for little-endian R3000 code with software floating
point and the `x32` ABI. The `ps1` CPU adds the Geometry Transformation
Engine (GTE) to the R3000. With `-mtune=ps1`, the compiler assumes
integer loads come from main RAM, including stack reloads. They cost
five cycles each and still have one load delay slot. Stores can enter
the write queue in one cycle. The compiler does not distinguish
pointers into the 1 KiB data scratchpad at `0x1f800000`. The instruction
cache is direct mapped, with 256 lines of 16 bytes each.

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

### Transforming a triangle with the GTE

Enable COP2 in the status register (bit 30) and set up the rotation,
translation, projection distance and screen offsets before calling
this routine. Each input vertex occupies two words. Pack signed X and Y
in the low and high halfwords of the first and put Z in the low halfword
of the second. The three output words contain packed screen X and Y.

```text
global void project(in u32 *vertices, in u32 *screen) {
    $::_lwc2("vxy0", vertices[0]);
    $::_lwc2("vz0", vertices[1]);
    $::_lwc2("vxy1", vertices[2]);
    $::_lwc2("vz1", vertices[3]);
    $::_lwc2("vxy2", vertices[4]);
    $::_lwc2("vz2", vertices[5]);
    $::_rtpt();
    $::_swc2("sxy0", screen[0]);
    $::_swc2("sxy1", screen[1]);
    $::_swc2("sxy2", screen[2]);
}
```

Use a number or a register name in built-ins. For example,
`$::_mtc2(x, "vxy0")` writes data register 0. In assembly, `lwc2 VXY0,0($4)`,
`ctc2 $6,$H`, `mfc2 $2,SXY2` and `cfc2 $3,FLAG` use the names in
the `ps1` CPU entry of `model/mips.xm`. Data and control registers
are separate banks. Both accept `$0` through `$31`.

Commands accept optional `sf,lm` bits. Omit them for the usual encoding.
`sf=1` shifts by twelve and `lm=1` clamps negative IR values to zero.
For `mvmva sf,mx,v,cv,lm`, matrix 0–3 selects rotation, light, color
or reserved, vector 0–3 selects V0, V1, V2 or IR, and translation 0–3
selects TR, BK, FC or zero. For example, `$::_mvmva(1,0,2,0,0)`
transforms V2 with the rotation matrix and translation.

The processor waits for a preceding command when reading results or
issuing another command. Leave two instructions after an input write
(`mtc2`, `ctc2`, `lwc2`) before issuing a command, and one after `mfc2`
or `cfc2` before using the general register. The compiler handles both
distances for built-ins. In `.set noreorder` assembly supply the spacing
yourself and keep GTE commands out of branch delay slots.

## PlayStation Portable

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
firmware that accepts unsigned homebrew ELF files.

To make a relocatable, uncompressed PRX from the same objects, run

```sh
ld --oformat=prx start.o main.o -o app.prx
```

`model/prx.ld` puts the code, module record, imports and read-only data
in the first load segment. Writable data and BSS go in the second.
The loader uses the segment indices in each relocation to find the
field to update and the base to add. The format handles 32-bit pointers,
direct jumps and calls, and addresses split between `lui` and an
instruction with a signed low half. Give each `%hi` a matching `%lo`
in the same input section. A PRX is a standalone module and carries
no PBP menu artwork.

### Using the VFPU

Use `-mprofile=psp-allegrex -mvfpu` with both `cc` and `as`. A thread
without VFPU access faults on these instructions. Include
`PSP_THREAD_ATTR_VFPU` (0x4000) in the attributes passed to
`sceKernelCreateThread`. To request a user start thread with VFPU
access from a module loader, copy `model/pbp.ld` or `model/prx.ld` and
use the copy with `ld -T`. Change the variable count in `exports` from
`u8(1)` to `u8(2)`. Replace the contents of `names` with the following
to export the module start thread parameters (priority 32, stack 64 KiB).

```text
u32(0xd632acdb); u32(0xf01d73a7); u32(0x0f7c276c);
u32(_start); u32(app.module.v); u32(app.names.v + 24);
u32(3); u32(32); u32(65536); u32(0x80004000);
```

Check which thread your loader starts. If it supplies a root thread
without the attribute, start your own VFPU thread before using the unit.
The compiler option controls instruction selection only.

Eight 4×4 matrices share 128 single-precision registers. `Sxyz` names
matrix x, column y, row z. `C` runs down a column and `R` along a row.
`M` and `E` view matrices in column and row order. The suffixes
`.s`, `.p`, `.t` and `.q` select one through four lanes. A pair starts
at 0 or 2, a triple at 0 or 1, a quad at 0. For example, `C010` and
`R000` share `S010`. Keep destinations disjoint from inputs of
transforms, matrix multiplication, cross products and quaternion products.
For a homogeneous transform name the full input vector. For example,
`vhtfm4.q C000,M100,C200` uses the first three lanes of the quad
`C200` and supplies 1 for the last lane.

```text
lv.q    C000,0($4)
lv.q    C010,16($4)
vpfxs   [x,-y,z,w]
vadd.q  C020,C000,C010
vcmp.q  LT,C000,C010
vcmovt.q C020,C010,6
sv.q    C020,0($5)
```

Use 16-byte aligned addresses for `lv.q` and `sv.q`, word alignment for
`lv.s` and `sv.s`. Write prefixes as separate instructions. Source
prefixes accept swizzles, negation, absolute values such as `|y|`, and
constants. Destination lanes accept `m` (masked), `0:1`, `-1:1` or no
modifier. Condition selectors 0–3 read a lane, 4 reads any and 5 all.
Selector 6 on conditional moves chooses each lane separately. Separate
`vcmp` and a control read of `CC` with a VFPU instruction such as `vnop`.
Ordinary data dependencies interlock.

Built-ins replace dots with underscores and take encoded register
numbers. For example, `$::_vadd_q(2,0,1)` adds columns 0 and 1 into
column 2 of matrix 0. Bits 2–4 select the matrix and bits 0–1 the
column (row for a transposed view). For scalars the row occupies bits
5–6. For vectors and matrices bit 5 transposes the view and bit 6
selects the second starting position. The first source of `vmmul`
reverses bit 5. Control register 3 is `CC`. Use `$::_mfvc(flags,3)`
to read it. See [operand types](models.md#mips-instructions) for immediate
fields and `model/mips_vfpu.xm` for forms, latencies and issue intervals.

### Fixed vectors on Allegrex

With `-mvfpu -ffast-math`, ordinary vector expressions use columns. The
second option is needed because the VFPU flushes subnormals and sums
products in its own precision. Without it these expressions stay on the
scalar FPU. The reduction of a complete vector product can use `vdot`.

```x
typedef f32 f32x2 [[ext_vector_type(2)]];
typedef f32 f32x3 [[ext_vector_type(3)]];
typedef f32 f32x4 [[ext_vector_type(4)]];

global f32 dot(in f32x4 *a, in f32x4 *b) {
    f32x4 p = *a * *b;
    return p[0] + p[1] + p[2] + p[3];
}

global void larger(in f32x4 *a, in f32x4 *b, in f32x4 *dest) {
    *dest = *a > *b ? *a : *b;
}
```

Aligned quads can use `lv.q` and `sv.q`. Pairs, triples and underaligned
values use the ordinary lane transfers. Arithmetic includes scalar
scaling with `vscl`. Read or replace a lane with `v[i]`. A function
using raw VFPU built-ins owns its prefixes and registers. In such a
function the compiler keeps ordinary expressions off the unit.

The PSP `eabi32`, `o32` and Cross `x32` entries pass no argument or
result in VFPU registers. They list the eight matrix groups `vfpu0`
through `vfpu7` and the condition flags as call clobbers. The compiler
uses only the listed, unreserved groups and saves live lanes before
calls. In a custom ABI leave a group out of `call_clobbers` to keep it
untouched by ordinary vector selection.

## PlayStation 2

Use `-mprofile=ps2-ee` or `-target mips64r5900el-ps2-elf` to link
with the Emotion Engine libraries of ps2sdk, which are built for n32.
For an o32 library use `-mprofile=ps2-o32`. Both produce little-endian
ELF32 for the R5900. Check a library with `readelf -hA`. The header flags show
`abi2` for n32 or `o32` for o32. The FP ABI tells you which floating-point
options to use.

The default uses software floating point. For programs that accept the
Emotion Engine's arithmetic, pass `-mnon-ieee-float` to all compilations
and assembly steps, or put `m.non-ieee-float = true;` in a derived profile.
This selects the single-precision hardware ABI. Keep the software ABI
for code that needs IEEE arithmetic. Use matching libraries for each ABI.

For example, save this as `sum.x`. The C caller passes a four-byte
pointer and an element count. The result occupies one 64-bit register.

```text
global i64 sum(const i32 *p, u32 n) {
    i64 total = 0;
    for (u32 i = 0; i < n; ++i) total += p[i];
    return total;
}
```

Save the caller as `main.c`.

```c
extern long long sum(const int *, unsigned);

int main(void) {
    const int values[] = { 17, -3, 28 };
    return sum(values, 3) != 42;
}
```

Build a relocatable object for an SDK project using software floating
point. Here `cc` and `ld` are the Cross tools.

```sh
cc -mprofile=ps2-ee -O2 -c sum.x -o sum.o
mips64r5900el-ps2-elf-gcc -mabi=n32 -msoft-float -G0 -O2 -c main.c -o main.o
ld -r main.o sum.o -o program.o
```

Use `program.o` in the SDK link with the usual startup object, linker
script and libraries. For single-precision libraries add
`-mnon-ieee-float` to the Cross command and replace `-msoft-float`
with `-msingle-float` on the GCC command.

For a standalone test in Play!, save this startup as `start.s`. It
places the stack near the top of EE RAM and calls `main`. Success
exits through the kernel and failure loops at `error`.

```asm
.set noreorder
.text
.globl _start
_start:
    lui $sp,0x1f0
    addiu $sp,$sp,-32
    jal main
    nop
    bnez $2,error
    nop
    li $3,4
    syscall
error:
    b error
    nop
```

Link the software floating-point example into an executable with the
Cross assembler and linker.

```sh
as -mprofile=ps2-ee start.s -o start.o
ld -Ttext=0x00100000 -e _start start.o program.o -o sum.elf
```

The assembler accepts the multimedia operations on the usual integer
registers. Use `lq` and `sq` only at 16-byte aligned addresses. Both
instructions round the address down. A variable funnel shift reads SA.
Use `mtsab` for a byte count or `mtsah` for a halfword count. Keep
three instructions between a read of SA (`qfsrv` or `mfsa`) and the
next write. Use `mtsa` only to restore a value saved with `mfsa`, at
least three instructions after any other access to SA.

```text
    lq      $8,0($4)
    lq      $9,0($5)
    paddub  $8,$8,$9
    sq      $8,0($6)
```

The instruction built-ins use ordinary 16-byte vectors. A packed
operation interprets the bits according to the named instruction.
For example, `paddub` adds sixteen unsigned bytes with saturation.

```x
// -mprofile=ps2-ee
typedef u8 pixels [[vector_size(16)]];

global void brighten(in pixels *left, in pixels *right, in pixels *dst) {
    pixels sum;
    $::_paddub(sum, *left, *right);
    *dst = sum;
}
```

Each packed value occupies both doublewords of one GPR. A scalar
instruction writes only the low doubleword. No ABI preserves the high
doubleword, even in a saved register. A packed value that crosses a call can spill to a 16-byte
aligned slot. The compiler uses two doubleword transfers when it
cannot prove quadword alignment, with merge loads or stores for an
unaligned doubleword. Interrupt functions save the full GPRs they
change and preserve both accumulator pairs and SA.

On little-endian R5900, 16-byte integer vectors can use the same
instructions directly. For example, `*dst = *left + *right;` in the
example above selects `paddb` and wraps each byte. The selector handles
packed comparisons, masks, signed halfword and word minima and maxima,
constant shifts, word shifts by lane, halfword and word products,
extensions, truncations and some permutations and sums. Unsupported
expressions and vector interfaces still use the ordinary scalar or
memory representation.

Use `-mno-mmi-vectors` when an external interrupt or context switch
can lose the high doublewords. The ps2sdk handler API does not promise
to preserve them. Its `ExitHandler()` issues `sync` and `ei`. The handler
and the surrounding context save must protect live state. Explicit
instruction built-ins remain available with this option.

The FPU has 32 single-precision registers and a separate accumulator.
It rounds toward zero, treats subnormals as zero and has no infinities
or NaNs. Exponent 255 represents finite numbers. Avoid depending on
IEEE special values, signed zero handling or exact agreement between
translation-time evaluation and FPU instructions. Wider arithmetic
still uses software. The integer conversion `cvt.w.s` truncates. The
assembler also accepts `trunc.w.s` for this operation.

```text
global f32 dot2(in f32 x, in f32 y, in f32 u, in f32 v) {
    f32 result;
    $::_mula_s(x, u);
    $::_madd_s(result, y, v);
    return result;
}
```

The built-ins `$::_adda_s`, `$::_suba_s` and `$::_mula_s` write the
accumulator. `$::_madda_s` and `$::_msuba_s` add or subtract a product
there. `$::_madd_s` and `$::_msub_s` write the sum or difference to a
register and leave the accumulator alone. Keep a chain together within
a function, with no intervening calls. For minimum and maximum use
`$::_min_s` and `$::_max_s`. The EE form of `rsqrt.s` divides the first
source by the square root of the second. `sqrt.s` reads the `ft` field.

### VU0 macro mode

The R5900 assembler and instruction built-ins expose the vector unit
as coprocessor 2. Enable COP2 and arrange exclusive use before issuing
these instructions. This interface does not assemble microprograms.

```text
    lqc2       $vf1,0($4)
    lqc2       $vf2,0($5)
    vmulax     $ACC,$vf1,$vf2
    vmaddy.xyz $vf1,$vf1,$vf2
    sqc2       $vf1,0($6)
```

The destination suffix selects the lanes to replace. Omit it for
`.xyzw`. In this example the final multiply-add retains the old W
of `$vf1`. Use aligned 16-byte addresses for both transfers. VU0 has
32 four-word registers and 16 integer registers. Reads of `$vf0` give
(0, 0, 0, 1) in floating point and reads of `$vi0` give zero.

Instruction built-ins take constant register numbers. A variable
destination mask comes first, with X, Y, Z and W worth 8, 4, 2 and 1.
Omit implicit ACC, I, Q and R. A scalar component follows its VF
number as 0 through 3. The body above can be written as follows.

```text
    $::_lqc2(1, *a);
    $::_lqc2(2, *b);
    $::_vmulax(15, 1, 2);
    $::_vmaddy(14, 1, 1, 2);
    $::_sqc2(1, *outp);
```

Use `$::_vdiv(1, 0, 2, 3)` to divide X of VF1 by W of VF2. After
`vdiv`, `vsqrt` or `vrsqrt`, issue `$::_vwaitq();` before using Q.
`qmfc2` and `qmtc2` transfer a 16-byte vector through a GPR.
`cfc2` and `ctc2` transfer a word through a GPR. Control numbers
0–15 name the integer registers, 16–18 the status, MAC and clip
flags and 20–22 R, I and Q. The transfer suffix `.i` requests the
microprogram interlock. The default and `.ni` omit it. Use `_i` or
`_ni` on built-in names. The `vcallms` assembly address is in bytes,
the built-in operand in eight-byte instructions. See
`model/mips_vu0.xm` for the forms, effects and timings.

With `-mnon-ieee-float -ffast-math` on little-endian R5900, the
compiler can keep four-lane `f32` values in VF1 through VF31.
The o32 interface passes no arguments or results there and preserves
none of these registers. Live values spill to 16-byte aligned slots
with `sqc2` and reload with `lqc2`. The compiler can transfer a whole
value to or from a multimedia register with `qmfc2` or `qmtc2`.
Reserve an individual register with, for example, `-ffixed-vf3`.

The compiler leaves VU0 to functions that use its instruction
built-ins and avoids automatic use in interrupt entries. The ps2sdk
`ExitHandler()` macro does not save or restore VU0. Keep handlers and
their callees off VU0 unless the interrupt or context switch code
protects all live state, including ACC, Q and the flags. Use
`-mno-vu0-vectors` to disable automatic selection.

For example, the four products below use the X, Y, Z and W broadcasts
of one register. The first three instructions write ACC. The fourth
writes the result to a VF.

```text
typedef f32 V [[ext_vector_type(4)]];
global void apply(in V *dst, in V *matrix, in V *src) {
    V v = *src;
    *dst = matrix[0]*v[0] + matrix[1]*v[1] + matrix[2]*v[2] + matrix[3]*v[3];
}
```

The compiler recognizes sums, differences, products, multiply-adds,
minimum, maximum and absolute value expressed with comparisons, and
conversions between four signed 32-bit integers and four floats. It can
rotate or merge lanes with masked moves, take the square root of a
component and divide components using Q. Short vectors can use X and
Y or X through Z without a 16-byte access to the original data.
Operations without a matching form still use scalar code.

VU0 rounds toward zero and flushes subnormals to zero. It has no
IEEE infinity or NaN. A reciprocal followed by a multiply can give a
different result from a single division. As on the PSP, automatic
arithmetic requires `-ffast-math`.

## Nintendo Switch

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

## Game Boy Advance

The BIOS owns the IRQ vector. The callback at the top of internal
RAM returns to the BIOS through LR. Use an ordinary A32 function for
that callback. Only a vector that hands off the banked exception LR
and SPSR directly can use `[[interrupt("irq")]]` with `-marm`.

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

## Nintendo DS

Use ordinary functions for the IRQ callbacks dispatched by the BIOS
on both processors. If installing a hardware vector directly, initialize
the IRQ stack and branch in A32 state to a parameterless
`[[interrupt("irq")]]` handler.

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

## Nintendo 3DS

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

## GameCube and Wii

For a direct external interrupt vector, use
`[[interrupt("irq")]] global void dispatch()`. The vector must
provide a usable stack and small-data bases. If the body or a callee
uses floating point, enable floating point, paired singles and
quantized transfers before entering. The handler preserves paired
registers and GQRs and returns with `rfi`. For nested entry use
`irq_nested` to preserve SRR0 and SRR1. If the body enables nested
exceptions, it must mask them again before returning so the exit can
restore both registers safely.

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
`_end`. On Wii, IOS uses low memory at `0x80003100`, including the MEM2
arena bounds at `0x80003124` and `0x80003128`. To preserve this data, copy
`model/dol.ld` to `wii.ld`, change the image start to `0x80004000`, and
link with `ld --oformat=dol -T wii.ld start.o main.o -o main.dol`.
Leave the Homebrew Channel return stub at `0x80001800` intact.

The Homebrew Channel uses MEM2 while loading. Keep the DOL sections in
MEM1 and move any code for MEM2 after entry. Check that its destination
lies within the arena left by IOS. Set HID4[SBE] before using the extra
BATs for the cached alias at `0x90000000` and the uncached alias at
`0xd0000000`. A copied instruction stream needs `dcbst` on each affected
32-byte line, then `sync`, `icbi` on each line, `sync` and `isync` before
execution. Use aligned word stores through the uncached alias. For IOS
buffers, use separate whole cache lines, flush before submission and
invalidate before reading the reply.

For a loader that supports MEM2 sections directly, an
`image app [[format(dol)]]` layout can place a separate `.mem2` input
section after the zero range with `.v = 0x90004000;` and
`mem2 { *(.mem2) };`. Calls between these regions use linker thunks.
Dolphin identifies a Wii DOL by an `mtspr 1011,%r0` instruction in its
code; a branch can skip this HID4 write.

## Wii U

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
