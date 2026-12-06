# MIPS/o32 code-generation comparison

This corpus compares equivalent standalone kernels through:

- `cross`: Cross MIR, common Machine IR, and the in-tree native MIPS backend;
- `gcc-gimple`: Cross MIR serialized as GCC `__GIMPLE (ssa)`, followed by
  GCC's remaining GIMPLE and RTL passes;
- `gcc-rtl`: optimized Cross MIR serialized with `startwith("optimized")`,
  followed by GCC expansion and RTL passes;
- `gcc`: equivalent freestanding C through GCC's normal GIMPLE and RTL
  pipeline; and
- `clang`: equivalent freestanding C through Clang and LLVM.

The driver probes direct Clang lowering and the Cross LLVM-IR-to-`llc` path
with a representative `u64` unit. Use `--compilers cross,gcc,clang` to
compare the native Cross and C pipelines.

The Cross and C sources are the paired templates in
`benchmark/x86_64/kernels`, one pair per source unit. Every kernel belongs to
a category and every category to one group. The report scores these groups
separately.

| Group | Units | Work |
| --- | --- | --- |
| game-shaped | `game`, `scene`, `logic` | 8-, 16-, and 32-bit integer and `f32` work as console game code does it: matrix and vector transforms with square roots, binary-angle sine tables and an arctangent, fixed-point particles, sphere and box collision with early exits, updates of arrays of records with narrow fields and flags, a `switch` state machine, chains of small non-inlined accessors with narrow arguments, insertion sort of display records, copy and fill loops, linked lists, decimal formatting, and random draws |
| 64-bit integer | `scalar`, `calls`, `memory`, `indirect`, `control` | `u64` arithmetic, reductions, streaming, gathers, branches, and searches |
| f64 floating | `floating` | double-precision throughput and dependency chains |
| private call boundaries | `boundary` | 32-bit helpers that are not inlined: parameters that live across calls to a platform routine, values passed from one helper to the next, and results returned through `out` parameters (pointers in the C twin) |
| additional workloads | `checksums`, `codecs`, `structures`, `numeric`, `base64` | [Fixed-work inputs](../README.md) for checksums, codecs, indexed data structures, search, and numerical routines |

The 64-bit integer group mostly measures one difference: native Cross keeps a
`u64` in one 64-bit VR4300 register inside a function, while GCC under `-mgp32`
uses register pairs and calls `libgcc` for 64-bit division, shifts, and
comparisons. The game-shaped group uses no `u64` beyond packing each kernel's
checksum. The accessor kernel's `logic_*` helpers stand for functions of other
translation units: Cross defines them `global` with the o32 ABI, and GCC
compiles them `noipa`. C twins compute square roots with `__builtin_sqrtf`
under `-fno-math-errno`, which matches `$::sqrt`.

A group score is the geometric mean, over the group's categories, of each
category's geometric-mean ticks (or modeled cycles) per declared work unit, so
categories weigh equally whatever their kernel count. Report cells are
`Cross / pipeline` ratios; above 1 means native Cross is slower or larger.
Text size by group sums the executable text of the source units whose kernels
all belong to that group.

Every generated native Cross object must have no undefined symbols. Peers may
use compiler-runtime helpers from the selected o32 `libgcc` and the runner's
freestanding `memcpy`. The driver names these references and charges linked
helper bytes to the pipeline that uses them. Each target uses a common
freestanding runner compiled with GCC. Checksums must agree bit-for-bit across every
pipeline and preset. A comparison pipeline that cannot compile a kernel omits
it, the report lists the omission, and that pipeline's ratios use only the
kernels both pipelines ran.

Runtime results use the median CP0 Count delta under QEMU `-icount shift=0`.
Every executed instruction advances virtual time by one nanosecond and Count
runs at 160 MHz, so one tick is 6.25 executed instructions, whatever they are:
a 37-cycle `divu`, a 5-cycle `mult`, a 29-cycle `div.s`, a load-use interlock,
an `-mfix4300` `nop`, and a cache miss each cost the same as an `addu`. Ticks
compare dynamic instruction counts, not VR4300 time.

The opt-in pipeline layer prices the executed instructions instead. It builds
an isolated two-invocation runner for every kernel, records QEMU's executed
translation blocks, and prices each block twice, weighting both by the block's
dynamic executions. Candidate objects and any linked `libgcc` helpers are
included; runner, startup, and wrapper code are excluded by link-map origin.
The first price uses LLVM-MCA's generic MIPS scheduling model. The second is an in-order model of
the CPU entry that `--cost-cpu` names (default `vr4300`), described below,
whose table has the VR4300's load, multiply, divide, and floating-point
latencies.
Prefer the second for VR4300 comparisons. Neither models caches, TLBs, or
dependencies between blocks, and LLVM-MCA's repetition of every block can
overstate dependencies for calls and other blocks that are not self-loops, so
the layer is a comparative diagnostic rather than a cycle oracle. Text and load-image bytes are reported separately after
subtracting the common runner/startup footprint. Linker padding and extracted
runtime support remain charged to the candidate. The intended objectives are
`O3` for speed and `Oz` for minimum size by default. `--levels` also accepts
`O2` and `Os` for comparisons at the standard speed and size presets.

Select a target with `--variant`. The default is `vr4300`.

| Variant | Cross and GCC code | Clang code | QEMU Malta CPU | Cross cycle model |
| --- | --- | --- | --- | --- |
| `vr4300` | VR4300 | MIPS II | R4000 | `vr4300` |
| `r3000` | MIPS I | MIPS I | R4000 | `r3000` |
| `mips32r2` | MIPS32 Release 2 | MIPS32 Release 2 | 24Kf | `mips32r2` |

Clang uses MIPS II for the VR4300 because its MIPS III/o32 backend fails the
`u64` probe. Cross and GCC enable the early-VR4300 multiply workaround.
The R3000 lacks the square root instruction used by `game_normals`. LLVM's
MIPS I backend also omits the older `floating` unit, which requires double
loads. QEMU uses the R4000 as an execution stand-in for VR4300 and R3000 code.

The runner needs a `mips64-elf` GCC, found on `PATH` as `mips64-elf-gcc` or
given with `--gcc`. Build Cross into `build/` as described in
[doc/install.md](../../doc/install.md) (or pass another compiler with
`--cross-cc`), then run from the repository root:

```text
python benchmark/mips32/run.py
```

For a shorter validation run:

```text
python benchmark/mips32/run.py --variant r3000 --levels O3 --samples 3 \
  --compilers cross,gcc,clang --run-name quick
```

GCC selects its default `libgcc` using the requested architecture. If the
toolchain ships only a VR4300 archive, provide a compatible o32 archive with
`--libgcc PATH` for MIPS32 Release 2.

Restrict runtime, pipeline, and per-function reporting to selected kernels.
Each source unit containing one of them is still compiled as a whole, so linked
image totals include companion functions from those units:

```text
python benchmark/mips32/run.py --kernels narrow,branch,pointer_chase,pointer_chase_pair \
  --levels O3 --samples 3 --pipeline-timing --run-name narrow-branch-pointer
```

Kernel names are comma-separated; unknown or empty names are rejected. The
default is all kernels.

Repeat `--cross-flag` to append independent Cross options to every Cross-based
pipeline. This is useful for controlled pass ablations without changing a
model, for example:

```text
python benchmark/mips32/run.py --levels O3 --samples 3 \
  --cross-flag=-fno-tree-loop-rotate --run-name no-rotation
```

`--gcc-flag` likewise appends one flag to every GCC compilation of a kernel.
The startup sets `$gp` to the linker's `_gp`, so small data can be compared
with the settings console projects use:

```text
python benchmark/mips32/run.py --levels O3 --samples 3 \
  --cross-flag=-mdata-bases=mips-gp --gcc-flag=-G8 --run-name small-data
```

To add the path-weighted estimates (the driver auto-discovers QEMU's
contributed hotblocks plugin beside the emulator when installed):

```text
python benchmark/mips32/run.py --levels O3 --samples 3 \
  --pipeline-timing --run-name pipeline
```

For example, the scene and logic kernels of the game-shaped group, priced by
the VR4300 model:

```text
python benchmark/mips32/run.py --pipeline-timing --cost-cpu vr4300 \
  --kernels game_matrix,game_normals,game_heading,game_bounds,game_actors,game_fixed16,game_states,game_accessors,game_random,game_sort,game_copy,game_list,game_decimal \
  --run-name game-pipeline
```

Use `--qemu-hotblocks-plugin <path>` when the plugin is installed elsewhere.
Distributions do not package QEMU's contributed plugins; build
`contrib/plugins/hotblocks.c` from the source of the installed QEMU version
against its `include/qemu/qemu-plugin.h` and GLib. The driver passes
`limit=0` to report every block, an option the plugin has from QEMU 11.
`--mca-iterations` controls the repeated-block simulation length and defaults
to 100.

The in-order model takes the latencies and issue costs of
`cc --print-costs -mtune=CPU` for the CPU that `--cost-cpu` names: each block
runs on a single-issue pipeline in which an instruction starts once the
pipeline is free and its sources are ready, holds the pipeline for its issue
cost, and makes its results ready after its latency. A block that branches to
itself is priced in steady state. A CPU entry from a user model is selected
with `--cross-flag=--model=FILE --cost-cpu=NAME`. Pipeline timing is
deliberately opt-in because it links and executes a separate image for every
kernel and compiler path.

Results are grouped by source revision under:

```text
build/benchmark/mips32/<commit>-<subject>[-dirty]/<run-name>/
```

The output includes `report.md`, `build.csv`, `code_size.csv`, `image.csv`,
`runtime.csv`, metadata, exact generated GIMPLE, GCC optimized-GIMPLE and
final-RTL dumps, link maps, objects, linked images, and disassembly. A modeled
run also emits `pipeline.csv` plus each hotblock trace, MCA input, and MCA JSON.
