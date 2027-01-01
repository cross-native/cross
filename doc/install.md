# Building Cross

Building produces four executables: `cc`, the compiler, `cpp`, the
standalone preprocessor, `as`, the assembler, and `ld`, the x86-64, MIPS,
AArch64, ARM, PowerPC, and RISC-V ELF linker.
All are self-contained; the shipped compiler models are built into them.

## Requirements

- CMake 3.20 or later and a build tool it supports, such as Ninja or Make.
- A C++20 compiler: GCC or Clang.
- No other tool: `cc`, `cpp`, `as`, and `ld` need nothing on `PATH`. `cc -c`
  assembles objects in process for every target and object format.

The tested hosts are x86-64 Windows with the MSYS2 MINGW64 environment and
x86-64 Ubuntu Linux. On Windows:

```sh
pacman -S mingw-w64-x86_64-cmake mingw-w64-x86_64-ninja mingw-w64-x86_64-gcc \
          mingw-w64-x86_64-llvm-tools mingw-w64-x86_64-lld
```

Add `mingw-w64-x86_64-clang` to build with Clang, and `mingw-w64-x86_64-qemu`
and `mingw-w64-x86_64-python-pytest` for the complete test suite. Use the
MINGW64 tools: MSYS2's own `/usr/bin/g++` produces programs that depend on
the MSYS runtime. On Ubuntu:

```sh
sudo apt install cmake ninja-build g++ clang llvm lld qemu-system-mips \
                 qemu-system-arm python3-pytest
```

Some distributions install the LLVM tools only under a versioned directory
such as `/usr/lib/llvm-21/bin`; add it to `PATH`. The default static link of
the tools needs the static C and C++ runtime libraries, which the GCC
development packages provide.

## Configure and build

From the repository root:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The executables are written to `build/bin/` (`cc.exe`, `cpp.exe`, `as.exe`,
and `ld.exe` on Windows). Add `-G Ninja` to choose a generator, or
`-DCMAKE_CXX_COMPILER=clang++` to choose a compiler. GCC needs several
gigabytes of memory per job on the largest sources, so on a machine with many
cores limit the parallelism, for example `cmake --build build -j 6`.

Native builds run a helper that checks the shipped files in `model/` and
embeds the resolved tables in the tools. Editing a model regenerates the
tables on the next build. Cross builds, MinGW and MSVC use the embedded
model text at run time. Neither build needs model files at installation.

| Option | Default | Effect |
| --- | --- | --- |
| `CROSS_DEFAULT_TARGET` | host | Target triple used when neither `-target` nor `-mprofile` is given. |
| `CROSS_STATIC_TOOLS` | `ON` | Link `cc`, `cpp`, `as`, and `ld` without shared compiler runtime libraries. |
| `CROSS_ENABLE_LLVM_TEXT` | `ON` | Include the `-emit-llvm` output mode. |
| `CROSS_ENABLE_GCC_GIMPLE_TEXT` | `ON` | Include the `-emit-gimple` output modes. |
| `CROSS_PPSSPP_HEADLESS` | unset | PPSSPPHeadless executable for Allegrex runtime tests. |
| `CROSS_TEST_CROSS_LD` | `OFF` | Link the MIPS test images with `ld` instead of `ld.lld`. |
| `CMAKE_RUNTIME_OUTPUT_DIRECTORY` | `build/bin` | Directory for the executables. |
| `BUILD_TESTING` | `ON` | Build the test programs. |

The host default target is `x86_64-w64-windows-gnu` on Windows,
`ARCH-unknown-linux-gnu` on Linux, and `ARCH-apple-darwin` on macOS. When the
host architecture has no Cross backend, compiling without `-target` or
`-mprofile` fails with "default target ... is not implemented"; set
`CROSS_DEFAULT_TARGET` or pass a target. `cc --version` prints the configured
default and `cc --print-targets` lists the compiled-in architectures.

There is no install step. Copy `cc`, `cpp`, `as`, and `ld` to any directory.
They do not depend on their file names, so they can be renamed to avoid
clashing with the host's C compiler, preprocessor, assembler, and linker.

## Testing

```sh
ctest --test-dir build --output-on-failure -j 8
```

The tests compile Cross programs, check diagnostics and generated code, and
run the output natively or under emulation. They use these external tools:

| Tool | Used for |
| --- | --- |
| `llvm-mc`, `llvm-as`, `llvm-readobj`, `llvm-readelf`, `llvm-objdump`, `llvm-nm`, `llvm-dwarfdump`, `llvm-objcopy`, `llvm-ar`, `llc`, `ld.lld` | Assembling, linking, and inspecting objects. The AArch64 assembler comparisons support llvm-mc 20 and 21. |
| The host C++ compiler and `gcc` | Linking generated x86-64 code into host test programs. |
| GCC 15 or later | Running all `-emit-gimple` runtime tests. The bridge, aligned-typedef, and indirect-call tests require GCC 14 or later. The division test requires GCC 15 or later. CTest skips these tests with older versions. Set `CROSS_TEST_GCC` to choose the GCC executable. |
| `qemu-system-mips64`, `qemu-system-mips64el` | MIPS runtime tests; skipped when missing. |
| `qemu-system-aarch64` | AArch64 runtime tests on the virt machine; skipped when missing. |
| `clang` | Compiling `-emit-llvm` output in x86-64 runtime tests, with the MIPS targets the C side of the MIPS o32 interoperation tests, and the C programs of the AArch64 linker and interoperation tests; skipped when missing. |
| `mips64-elf-as`, `mips64-elf-ld`, `mips64-elf-objdump`, `mips64-elf-gcc` | Cross-checking MIPS encodings, objects, and links with GNU binutils and GCC; skipped when missing. |
| `aarch64-linux-gnu-as`, `aarch64-linux-gnu-ld` (or `aarch64-none-elf-`) | Cross-checking AArch64 encodings, objects, and links with GNU binutils, including version 2.42. Skipped when missing. |
| `powerpc-linux-gnu-as`, `powerpc-linux-gnu-ld` (or `powerpc-eabi-as`) | Cross-checking PowerPC encodings and links with GNU binutils. Skipped when missing. |
| `qemu-ppc` | Running linked PowerPC programs; skipped when missing. |
| `arm-none-eabi-as`, `arm-none-eabi-ld`, `qemu-arm` | Cross-checking ARM encodings and links with GNU binutils, and running the linked programs. Skipped when missing. |
| `riscv64-linux-gnu-as`, `riscv64-linux-gnu-ld`, `riscv64-linux-gnu-gcc`, `qemu-riscv32`, `qemu-riscv64` | Cross-checking RISC-V encodings, links and calling conventions with GNU binutils and GCC, and running the linked programs. Skipped when missing. |
| Python 3.11 or later with pytest | Benchmark-driver tests; omitted when Python is missing. |
| PPSSPPHeadless | Allegrex runtime tests, with `CROSS_PPSSPP_HEADLESS`. |

Native runtime tests execute generated x86-64 code on the build host. Each QEMU
run reserves 1 GiB for its translation cache; if MIPS runtime tests fail to
allocate memory, lower `-j`.

Many tests carry labels for selection; `ctest --print-labels` lists them, for
example `ctest -L arch.mips` or `ctest -L feature.syntax`. `ctest -R REGEX`
selects tests by name. [test/README.md](../test/README.md) describes the test
layout and labels.
