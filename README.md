# Cross

Cross is a low-level, ahead-of-time compiled language with C99-style syntax.
A Cross program gets no implicit library, runtime, startup code, or entry
point. For an operation the machine lacks, the compiler can put a private
routine in the same object and call it from several places. Types have
explicit sizes. Numeric literals take type suffixes, as in `1u32`.
Parameters declare their dataflow (`in`, `out`, `inout`), and every
compiler facility is spelled `$::name` or `[[attribute]]`. Ordinary
functions can run during compilation, and macros and syntax extensions are
written in Cross itself.

```x
static u64 square(u64 value) {
    return value * value;
}

global u64 answer = square(6) + 6;   // computed during compilation: 42

global void divide(u32 a, u32 b, out u32 quotient, out u32 remainder) {
    quotient = a / b;
    remainder = a % b;
}
```

This repository contains the compiler `cc`, the preprocessor `cpp`, the
assembler `as`, ELF linker `ld`, compiler models, tests, and benchmarks. One
`cc` build targets x86-64 (ELF, COFF, and Mach-O), MIPS (MIPS I to MIPS64,
including the VR4300 and Allegrex), AArch64 (ELF and Mach-O), [32-bit ARM and
Thumb](doc/targets.md#arm) from ARMv4T to ARMv7-A and Cortex-M (ELF),
[32-bit big-endian PowerPC](doc/targets.md#powerpc) (ELF), and
[RISC-V](doc/targets.md#risc-v) with 32 and 64 bits (ELF). `ld` also writes
[images for ten game consoles](doc/consoles.md). Cross is a pre-1.0 draft: the
compiler implements part of the current specification draft
([doc/spec.md](doc/spec.md), 0.9), `cc --version` reports the draft it
conforms to, and drafts do not promise source or binary compatibility with one
another.

## Quick start

You need CMake 3.20 or later and a C++20 compiler, and nothing else: `cc -c`
assembles objects in process for every target. With the example above saved as
`example.x`:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
build/bin/cc -S -O2 example.x -o example.s
build/bin/cc -c -O2 -target x86_64-unknown-linux-gnu example.x -o example.o
```

`cc` produces assembly or object files, or runs a file's `$::eval` items as a
script ([doc/invoke.md](doc/invoke.md#scripts)), and does not link; `ld`
links x86-64, MIPS, AArch64, ARM, PowerPC, and RISC-V objects, with a linker
script or a layout of its own. Without `-target`, `cc` compiles for the host it
was built on.

To run a whole Linux program, save the [argument printer](doc/language.md#program-entry)
as `args.x`. Its `linux-start` ABI reads the initial stack directly.
On x86-64 Linux run

```sh
build/bin/cc -target x86_64-unknown-linux-gnu -O2 -c args.x -o args.o
build/bin/ld -static -e _start args.o -o args
./args red blue
```

To [call C or export a function to C](doc/language.md#calling-c), select
the platform ABI for the whole file or for individual declarations.
For a C byte array, see
[Pointer casts and byte buffers](doc/language.md#pointer-casts-and-byte-buffers).

## Documentation

- [doc/install.md](doc/install.md): building, configuration, and tests.
- [doc/invoke.md](doc/invoke.md): `cc`, `cpp`, `as`, and `ld` options.
- [Assembly language](doc/assembly.md) and [linker scripts](doc/linker-scripts.md).
- [doc/language.md](doc/language.md): the language, for C programmers.
- [doc/spec.md](doc/spec.md): the language specification.
- [doc/metaprogramming.md](doc/metaprogramming.md): macros, syntax
  extensions, and embedded files.
- [doc/targets.md](doc/targets.md): targets, profiles, and ABIs.
- [doc/consoles.md](doc/consoles.md): console images, from start file to ROM.
- [doc/models.md](doc/models.md): the model files that define ABIs,
  manglings, option presets, and profiles.
- [benchmark/x86_64](benchmark/x86_64/README.md),
  [benchmark/mips32](benchmark/mips32/README.md), and
  [benchmark/aarch64](benchmark/aarch64/README.md): code-generation
  comparisons with GCC and Clang.

## Credits

Cross is created and maintained by xcmp0, and most of its development is done
by large language models. In no particular order, we credit the following for
their invaluable contributions:

- Astra 6, 6.2, and 6.3
- Sol 5.6, 6, 6.1, and 6.2
- GPT 5.5
- Fable 5.1
- Opus 5.5

Cross also owes a lot to GCC, Clang and LLVM, and GNU Binutils. Many of its
options, diagnostics, and file formats follow theirs, and its tests and
benchmarks compare Cross with them.

## Support

Developing Cross with language models costs a lot of tokens. If Cross is
useful to you, you can support its development at <https://ko-fi.com/xcmp0>.

## License

Cross is free software. You may redistribute and modify it under the
[GNU General Public License](LICENSE), version 3 or any later version
published by the Free Software Foundation (GPL-3.0-or-later).

### How we understand the GPL and AI-assisted development

You choose the license for your independent Cross programs. Compiling them
with Cross, consulting its documentation or using an AI assistant does not
by itself place them under the GPL.

An AI-assisted port or rewrite can be a work based on Cross even if the
new code looks different. In each case, we look at whether the work
copies or adapts protected expression from Cross in a way that requires
permission under applicable copyright law.

If you distribute Cross or a work based on it under the GPL, follow its
licensing and notice requirements and provide Corresponding Source where
required.

### What we ask of AI developers

We share Cross as free software so everyone can use it, study it, improve
it and pass it on. If Cross helps you build something new, we hope you'll
give others those same freedoms.

- If you draw on Cross's implementation to build a compiler, development
  tool or reusable library, please share the source of your work under
  GPL-3.0-or-later when you distribute it or offer it as a service.
- If you use Cross material to train, fine-tune or distill a model, please
  release the resulting model under copyleft terms when you first make it
  available outside your organization, whether you provide a copy or offer
  access as a service. Please include usable weights and the code and
  instructions needed to run, modify and further train the model.

These requests leave your rights and obligations under the GPL unchanged.

## Private development materials

Publishing Cross does not, by itself, license separate unpublished material
such as private session logs, prompts, internal notes or experimental data.
An unauthorized disclosure does not, by itself, grant such a license.

This clarification preserves rights in GPL-covered portions of those records,
all obligations to provide Corresponding Source and all independent rights
under applicable law.
