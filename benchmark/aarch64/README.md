# AArch64 code-generation comparison

This corpus compares equivalent standalone kernels for the Cortex-A57
through:

- `cross`: Cross MIR, common Machine IR, and the in-tree native AArch64
  backend;
- `gcc-gimple`: Cross MIR serialized as GCC `__GIMPLE (ssa)`, followed by
  GCC's remaining GIMPLE and RTL passes;
- `gcc-rtl`: optimized Cross MIR serialized with `startwith("optimized")`,
  followed by GCC expansion and RTL passes;
- `gcc`: equivalent freestanding C through GCC's normal GIMPLE and RTL
  pipeline;
- `clang`: equivalent freestanding C through Clang and LLVM; and
- `llc`: Cross MIR serialized as LLVM IR, followed by LLVM `opt` and `llc`.

The driver capability-probes direct Clang lowering and the Cross
LLVM-IR-to-`llc` path, and adds their rows only when a complete AArch64 `u64`
probe succeeds. Cross's LLVM IR does not mark functions freestanding, so the
`llc` path runs `opt` with `--disable-builtin` for `memcpy`, `memmove`, and
`memset`; otherwise `opt` would turn copy and fill loops into calls of
functions that no image links.

The Cross and C sources reuse the paired templates in
`benchmark/x86_64/kernels`; their global functions use the AAPCS64 C ABI
(`aapcs64`) of the GCC-built runner. Kernels belong to the game-shaped,
64-bit integer, and f64 floating groups that the
[MIPS benchmark](../mips32/README.md) describes, and the report scores each
group separately. Native Cross compiles an integer subset of Cross for AArch64
([doc/targets.md](../../doc/targets.md#aarch64-code-generation)) without
floating point, so the six `floating` kernels, the four `game` kernels that
use `f32` (`game_rng`, `game_angles`, `game_transform`, and `game_collide`),
and the five `scene` kernels are unsupported. Every pipeline omits them: the
`floating` and `scene` units are not built, and the `game` unit is compiled
with `BENCHMARK_WITHOUT_FLOAT` defined, which keeps its integer kernels. The
report lists the omitted kernels with the error that native Cross gives for
each whole unit.

GCC and Clang compile with `-mcpu=cortex-a57 -ffreestanding -fno-builtin
-ffp-contract=off -fomit-frame-pointer`, and Cross with
`-mprofile=aarch64-elf -march=cortex-a57 -ffp-contract=off`. GCC and Clang may
vectorize with Advanced SIMD; native Cross uses general registers only. Every
generated native Cross object must have no undefined symbols. GCC and LLVM
competitors may use compiler-runtime helpers from the selected `libgcc`; the
driver validates and names every reference, links only the required archive
members, and charges their bytes to that pipeline.

Each candidate is linked with the same GCC-built freestanding runner and
startup, and runs at EL1 on QEMU's `virt` machine with `-cpu cortex-a57`. The
startup enables the MMU with an identity map in which the RAM is normal
write-back memory, so unaligned and vector accesses work as they do under an
operating system, and the peripherals below the RAM are Device memory. A fault
ends QEMU with exit status 128 plus the exception class. Checksums must agree
bit-for-bit across every pipeline and preset.

Runtime results use the median `PMCCNTR_EL0` delta under deterministic QEMU
`-icount shift=0`. QEMU's PMU cycle counter follows 1 GHz of virtual time, and
`shift=0` advances virtual time by 1 ns per instruction, so the counter
advances once per executed instruction. This is a dynamic-execution proxy
useful for compiler comparisons; it is not a measure of Cortex-A57 cycles and
does not model issue width, latencies, caches, or branch prediction.

An opt-in pipeline layer builds an isolated two-invocation runner for every
kernel, records QEMU's executed translation blocks, and weights the costs of
LLVM-MCA's Cortex-A57 scheduling model (`-mtriple=aarch64 -mcpu=cortex-a57`)
by those dynamic counts. Candidate objects and any linked `libgcc` helpers are
included; runner and startup code are excluded by link-map origin. The
estimate does not model dependencies between blocks, branch prediction,
caches, or the TLB, and repeating each block independently can overstate
dependencies for calls and other blocks that are not self-loops, so the layer
is a comparative diagnostic rather than a cycle oracle. AArch64 CPU entries
have no Cross instruction costs, so this driver has no `--cost-cpu` pricing.
Text and load-image bytes are reported separately after subtracting the
common runner/startup footprint. Linker padding and extracted runtime support
remain charged to the candidate. The intended objectives are `O3` for speed
and `Oz` for minimum size.

The runner needs an `aarch64-none-elf` GCC, found on `PATH` as
`aarch64-none-elf-gcc` or given with `--gcc`, and `qemu-system-aarch64`.
Build Cross into `build/` as described in
[doc/install.md](../../doc/install.md) (or pass another compiler with
`--cross-cc`), then run from the repository root:

```text
python benchmark/aarch64/run.py
```

The default presets are `O3` and `Oz`; `--levels` also accepts `O2` and `Os`:

```text
python benchmark/aarch64/run.py --levels O2,O3,Os,Oz --samples 3 --run-name presets
```

To add the path-weighted LLVM-MCA estimate:

```text
python benchmark/aarch64/run.py --levels O3 --samples 3 --pipeline-timing \
  --qemu-hotblocks-plugin path/to/libhotblocks.so --run-name pipeline
```

`--kernels`, `--cross-flag`, `--gcc-flag`, `--qemu-hotblocks-plugin`, and
`--mca-iterations` work as they do for
[benchmark/mips32](../mips32/README.md), which also describes how to build
QEMU's hotblocks plugin. Naming an unsupported kernel with `--kernels` lists
it as unsupported; a selection with no supported kernel is rejected.

Results are grouped by source revision under:

```text
build/benchmark/aarch64/<commit>-<subject>[-dirty]/<run-name>/
```

The output includes `report.md`, `build.csv`, `code_size.csv`, `image.csv`,
`runtime.csv`, metadata, exact generated GIMPLE and LLVM IR, GCC
optimized-GIMPLE and final-RTL dumps, link maps, objects, linked images, and
disassembly. A modeled run also emits `pipeline.csv` plus each hotblock trace,
MCA input, and MCA JSON.
