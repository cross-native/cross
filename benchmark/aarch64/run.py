#!/usr/bin/env python3
"""Compare Cross and peer AArch64 code generation."""

from __future__ import annotations

import re
import sys
from collections.abc import Sequence
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bare_metal"))
import driver  # noqa: E402


CPU = "cortex-a57"
C_FLAGS = (
    "-fomit-frame-pointer",
    "-fno-pic",
    "-ffreestanding",
    "-fno-builtin",
    "-fno-stack-protector",
    "-fno-common",
    "-fno-unwind-tables",
    "-fno-asynchronous-unwind-tables",
    "-fno-ident",
    "-ffp-contract=off",
    "-fno-math-errno",
    "-fno-lto",
)


def gcc_flags(level: str) -> tuple[str, ...]:
    """Return the standalone Cortex-A57 flags for the AArch64 GCC toolchain."""

    return (f"-{level}", f"-mcpu={CPU}", *C_FLAGS)


def clang_flags(level: str) -> tuple[str, ...]:
    """Return Clang's standalone Cortex-A57 policy."""

    return (f"-{level}", "--target=aarch64-none-elf", f"-mcpu={CPU}", *C_FLAGS)


def cross_flags(level: str) -> tuple[str, ...]:
    """Return the native Cross Cortex-A57 policy."""

    return (
        f"-{level}",
        "-mprofile=aarch64-elf",
        f"-march={CPU}",
        "-ffp-contract=off",
        "-fno-unwind-tables",
        "-fno-asynchronous-unwind-tables",
    )


def mca_instruction(instruction: str, label: str) -> str:
    """Point a PC-relative operand of a translated block at `label`.

    A64 immediates carry `#`, so a bare trailing address is a branch or
    literal target, or an `adr`/`adrp` address. llvm-objdump's `//` value
    comments are dropped.
    """

    instruction = instruction.split("//", 1)[0].rstrip()
    return re.sub(r"(?<![#\w])0x[0-9a-fA-F]+$", label, instruction)


async def assemble_startup(config: driver.Configuration, output: Path) -> None:
    """Assemble the virt-machine startup."""

    await driver.run_command(
        (
            config.tools.llvm_mc,
            "--filetype=obj",
            "--triple=aarch64-none-elf",
            f"--mcpu={CPU}",
            config.target.directory / "startup.s",
            "-o",
            output,
        )
    )


async def link_image(
    config: driver.Configuration,
    stem: str,
    objects: Sequence[Path],
    support_archives: Sequence[Path],
) -> driver.LinkedImage:
    """Link one ELF64 image that QEMU loads directly."""

    elf = config.output_dir / f"{stem}.elf"
    link_map = config.output_dir / f"{stem}.map"
    await driver.run_command(
        (
            config.tools.target_ld,
            "-T",
            config.target.directory / "bare.ld",
            *objects,
            *support_archives,
            "-Map",
            link_map,
            "-o",
            elf,
        )
    )
    return driver.LinkedImage(elf, elf, link_map)


def qemu_command(
    config: driver.Configuration, elf: Path, serial_output: bool
) -> tuple[str | Path, ...]:
    """Build the virt-machine command that boots an image at EL1."""

    return (
        config.tools.qemu,
        "-M",
        "virt",
        "-cpu",
        CPU,
        "-m",
        "128M",
        "-kernel",
        elf,
        "-display",
        "none",
        "-serial",
        "stdio" if serial_output else "none",
        "-monitor",
        "none",
        "-no-reboot",
        "-semihosting",
    )


class AArch64(driver.Target):
    """Cortex-A57 AAPCS64 on QEMU's virt machine."""

    name = "aarch64"
    label = "AArch64"
    title = "AArch64 code-generation comparison"
    description = "Cortex-A57 / AArch64 / little-endian AAPCS64"
    isa = "AArch64/AAPCS64"
    abi = "aapcs64"
    directory = Path(__file__).resolve().parent
    address_mask = (1 << 64) - 1
    instruction_bytes = 4
    # Native Cross compiles an integer subset of Cross for AArch64.
    cross_features = frozenset()
    levels = ("O2", "O3", "Os", "Oz")
    default_levels = "O3,Oz"
    default_gcc = "aarch64-none-elf-gcc"
    default_qemu = "qemu-system-aarch64"
    runtime_metric = (
        "Runtime metric: median PMCCNTR_EL0 cycles under QEMU "
        "`-icount shift=0`, which advance once per executed instruction; lower "
        "is better. This is a deterministic dynamic-execution proxy, not a "
        "Cortex-A57 timing claim."
    )
    mca_triple = "aarch64"
    mca_cpu = CPU
    mca_name = "`cortex-a57`"
    mca_prologue = ("        .text",)
    pipelines = {
        "cross": "Cross MIR -> common Machine IR -> native AArch64 backend",
        "gcc-gimple": "Cross MIR -> GCC GIMPLE SSA -> GCC GIMPLE + RTL",
        "gcc-rtl": "optimized Cross MIR -> GCC GIMPLE SSA -> GCC RTL",
        "gcc": "equivalent freestanding C -> GCC GIMPLE + RTL",
        "clang": "equivalent freestanding C -> Clang LLVM -> AArch64",
        "llc": "Cross MIR -> LLVM IR -> opt -> llc AArch64",
    }
    report_limits = (
        "Native Cross compiles an integer subset for AArch64; kernels that need floating point are omitted from every pipeline and listed above.",
        "GCC and Clang use `-mcpu=cortex-a57` and Cross `-march=cortex-a57`. GCC and Clang may vectorize with Advanced SIMD; native Cross uses general registers only.",
        "PMCCNTR_EL0 under QEMU `-icount` counts executed instructions; it does not model Cortex-A57 issue width, latencies, caches, or branch prediction.",
        "The optional LLVM-MCA layer uses LLVM's Cortex-A57 scheduling model. It preserves executed paths and intra-TB dependencies but not cross-TB dependencies, branch prediction, caches, or TLBs; independently repeating every TB can overstate dependencies for calls and other non-self-loop blocks.",
    )
    runner_fields = {
        "UART": "0x09000000ul",
        "READ_COUNT": (
            "    u64 value;\n"
            '    __asm__ volatile("isb\\n\\tmrs %0, pmccntr_el0" : "=r"(value) : : "memory");\n'
            "    return (u32)value;"
        ),
    }

    cross_flags = staticmethod(cross_flags)
    gcc_flags = staticmethod(gcc_flags)
    clang_flags = staticmethod(clang_flags)
    assemble_startup = staticmethod(assemble_startup)
    link = staticmethod(link_image)
    qemu_command = staticmethod(qemu_command)
    mca_instruction = staticmethod(mca_instruction)

    def llc_flags(self) -> tuple[str, ...]:
        return ("-mtriple=aarch64-none-elf", f"-mcpu={CPU}")

    def libgcc_flags(self) -> tuple[str, ...]:
        return (f"-mcpu={CPU}",)


TARGET = AArch64()


if __name__ == "__main__":
    raise SystemExit(driver.main(TARGET))
