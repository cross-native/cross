# Cross

Cross is a low-level, ahead-of-time compiled language with C99-style syntax.
A Cross program gets no implicit library, runtime, startup code, or entry
point. For an operation the machine lacks, the compiler can put a private
routine in the same object and call it from several places. Types have
explicit sizes, parameters declare their dataflow (`in`, `out`, `inout`), and
every compiler facility is spelled `$::name` or `[[attribute]]`. Ordinary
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
including the VR4300 and Allegrex), AArch64 (ELF), [32-bit ARM and
Thumb](doc/targets.md#arm) from ARMv4T to ARMv7-A and Cortex-M (ELF), and
[32-bit big-endian PowerPC](doc/targets.md#powerpc) (ELF). `ld` also writes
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
links x86-64, MIPS, AArch64, ARM, and PowerPC objects, with a linker script
or a layout of its own. Without `-target`, `cc` compiles for the host it was
built on.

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

Cross is free software: you can redistribute it and modify it under the terms
of the GNU General Public License, version 3 or later. See [LICENSE](LICENSE).

The copyright holders read the license as follows:

- Using Cross carries no obligation, unless the program was written by an AI
  model trained on the compiler sources (see the last item). Otherwise programs
  written in Cross, with or without AI assistance, are not works based on
  Cross, whether or not the manual, the specification, the examples, the
  models, or the test programs were used as reference, and the compiler's
  output carries no obligation either: `cc` adds no runtime code to your
  program.
- Reusing the compiler does. If you give the compiler sources (`src/`,
  `model/`, `benchmark/`, or `test/`) to an AI model as reference, in a prompt,
  as context, or through retrieval, and use what it writes as part of another
  compiler, tool, or library, that code is a work based on Cross. Convey it
  only under the GNU General Public License, version 3 or later, with its
  complete corresponding source.
- Training an AI model on the compiler sources is permitted, and the model's
  weights and training details need not be published. What the model
  remembers of the sources counts as retrieval, though: everything such a
  model writes is written with the compiler sources passed to it, so convey it
  only under the GNU General Public License, version 3 or later, with its
  complete corresponding source.
