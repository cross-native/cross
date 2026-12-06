#!/usr/bin/env python3
"""Compare Cross and peer MIPS III/o32 code generation."""

from __future__ import annotations

import argparse
import re
import sys
from collections.abc import Sequence
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bare_metal"))
import driver  # noqa: E402


STORE_OPCODES = frozenset(
    {
        "sb", "sh", "sw", "sd", "swl", "swr", "sdl", "sdr", "swc1", "sdc1",
        "swxc1", "sdxc1", "suxc1", "cache", "pref", "teq", "tne", "tge",
        "tgeu", "tlt", "tltu",
    }
)
HILO_WRITERS = frozenset(
    {"mult", "multu", "dmult", "dmultu", "div", "divu", "ddiv", "ddivu",
     "madd", "maddu", "msub", "msubu"}
)
LINKING_OPCODES = frozenset({"jal", "bal", "bgezal", "bltzal", "bgezall", "bltzall"})
CONDITION_READERS = ("bc1t", "bc1f", "movt", "movf")
CONDITIONAL_MOVES = frozenset({"movn", "movz", "movn.s", "movn.d", "movz.s", "movz.d"})


def instruction_operands(
    instruction: str,
) -> tuple[str, tuple[str, ...], tuple[str, ...]]:
    """Return an instruction's mnemonic, source registers, and results.

    The VR4300 cost model needs only which registers an instruction reads
    and writes; HI/LO and the FPU condition code count as registers.
    """

    parts = instruction.split(None, 1)
    opcode = parts[0].lower() if parts else ""
    rest = parts[1] if len(parts) > 1 else ""
    operands = [value.strip() for value in rest.split(",")] if rest.strip() else []
    registers = [re.findall(r"\$[0-9a-z]+", value.lower()) for value in operands]
    flat = [register for values in registers for register in values]
    sources: list[str] = []
    results: list[str] = []
    if opcode in STORE_OPCODES or opcode in {"jr", "j", "b", "mtc0", "dmtc0"}:
        sources = flat
    elif opcode in HILO_WRITERS:
        sources = [value for value in flat if value not in {"$zero", "$0"}]
        if opcode in {"madd", "maddu", "msub", "msubu"}:
            sources += ["hi", "lo"]
        results = ["hi", "lo"]
    elif opcode in {"mfhi", "mflo"}:
        sources = [opcode[2:]]
        results = flat[:1]
    elif opcode in {"mthi", "mtlo"}:
        sources = flat
        results = [opcode[2:]]
    elif opcode in {"mtc1", "dmtc1", "ctc1", "mthc1"}:
        sources = flat[:1]
        results = flat[1:2]
    elif opcode.startswith("c."):
        sources = flat
        results = ["fcc"]
    elif opcode.startswith(("b", "j")) and opcode not in {"jalr"}:
        sources = flat
        if opcode.startswith(CONDITION_READERS[:2]):
            sources.append("fcc")
        if opcode in LINKING_OPCODES:
            results = ["$ra"]
    elif opcode == "jalr":
        sources = flat[-1:]
        results = flat[:1] if len(flat) > 1 else ["$ra"]
    elif flat:
        results = flat[:1]
        sources = flat[1:]
        if opcode in CONDITIONAL_MOVES or opcode.startswith(CONDITION_READERS[2:]):
            sources.append(flat[0])
            if opcode.startswith(CONDITION_READERS[2:]):
                sources.append("fcc")
        if opcode in {"sc", "scd"}:
            sources.append(flat[0])
    results = [value for value in results if value not in {"$zero", "$0"}]
    return opcode, tuple(sources), tuple(results)


def branch_target(instruction: str) -> int | None:
    """Return the absolute target of a direct branch or jump, if any."""

    opcode = instruction.split(None, 1)[0].lower()
    if not opcode.startswith(("b", "j")) or opcode in {"jr", "jalr"}:
        return None
    match = re.search(r"0x([0-9a-fA-F]+)\s*$", instruction)
    return int(match.group(1), 16) & 0xFFFFFFFF if match else None


def mca_instruction(instruction: str, label: str) -> str:
    """Point a direct branch or jump of a translated block at `label`."""

    opcode = instruction.split(None, 1)[0].lower()
    has_direct_target = opcode in {"b", "bal", "j", "jal"} or opcode.startswith(
        ("bc", "beq", "bne", "bgez", "bgtz", "blez", "bltz")
    )
    if has_direct_target:
        instruction = re.sub(r"0x[0-9a-fA-F]+\s*$", label, instruction)
    return instruction


def gcc_flags(level: str, cpu: str = "vr4300") -> tuple[str, ...]:
    """Return standalone o32 flags for the selected MIPS GCC CPU."""

    workaround = ("-mfix4300", "-mbranch-likely") if cpu == "vr4300" else ()
    return (
        f"-{level}",
        "-G0",
        "-fomit-frame-pointer",
        "-fno-PIC",
        f"-march={cpu}",
        f"-mtune={cpu}",
        "-mabi=32",
        "-mlong32",
        "-mgp32",
        "-mhard-float",
        "-mno-shared",
        "-mno-abicalls",
        *workaround,
        "-mno-check-zero-division",
        "-mno-memcpy",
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


def clang_flags(level: str, cpu: str = "mips2") -> tuple[str, ...]:
    """Return Clang's standalone flags for the selected o32 ISA."""

    return (
        f"-{level}",
        "--target=mips-unknown-elf",
        f"-march={cpu}",
        f"-mtune={cpu}",
        "-mabi=o32",
        "-mfp32",
        "-G0",
        "-fomit-frame-pointer",
        "-mno-abicalls",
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


async def assemble_startup(config: driver.Configuration, output: Path) -> None:
    """Assemble the Malta startup."""

    await driver.run_command(
        (
            config.tools.llvm_mc,
            "--filetype=obj",
            "--triple=mips-unknown-elf",
            f"--mcpu={config.target.startup_cpu}",
            "--mattr=+noabicalls",
            config.target.directory / "startup.s",
            "-o",
            output,
        )
    )


async def link_wrapped_image(
    config: driver.Configuration,
    stem: str,
    objects: Sequence[Path],
    support_archives: Sequence[Path],
) -> driver.LinkedImage:
    """Link one ELF32 payload and wrap it for firmware-free Malta entry."""

    source_dir = config.target.directory
    elf32 = config.output_dir / f"{stem}.elf32"
    image = config.output_dir / f"{stem}.bin"
    wrapper_source = config.output_dir / f"{stem}.wrapper.s"
    wrapper_object = config.output_dir / f"{stem}.wrapper.o"
    elf64 = config.output_dir / f"{stem}.elf64"
    link_map = config.output_dir / f"{stem}.map"
    await driver.run_command(
        (
            config.tools.target_ld,
            "-m",
            "elf32ebmip",
            "-T",
            source_dir / "bare.ld",
            *objects,
            *support_archives,
            "-Map",
            link_map,
            "-o",
            elf32,
        )
    )
    await driver.run_command(
        (config.target_tools["llvm_objcopy"], "-O", "binary", elf32, image)
    )
    driver.write_rendered(
        source_dir / "wrapper.s.in",
        wrapper_source,
        {"IMAGE": image.resolve().as_posix()},
    )
    await driver.run_command(
        (
            config.tools.llvm_mc,
            "--filetype=obj",
            "--triple=mips64-unknown-elf",
            "--mcpu=mips3",
            wrapper_source,
            "-o",
            wrapper_object,
        )
    )
    await driver.run_command(
        (
            config.target_tools["lld"],
            "-m",
            "elf64btsmip",
            "-T",
            source_dir / "wrapper.ld",
            wrapper_object,
            "-o",
            elf64,
        )
    )
    return driver.LinkedImage(elf32, elf64, link_map)


def qemu_command(
    config: driver.Configuration, elf64: Path, serial_output: bool
) -> tuple[str | Path, ...]:
    """Build the Malta command that boots a wrapped image."""

    return (
        config.tools.qemu,
        "-M",
        "malta",
        "-cpu",
        config.target.qemu_cpu,
        "-m",
        "64M",
        "-bios",
        "none",
        "-kernel",
        elf64,
        "-display",
        "none",
        "-serial",
        "none",
        "-serial",
        "none",
        "-serial",
        "stdio" if serial_output else "none",
        "-monitor",
        "none",
        "-no-reboot",
        "-semihosting",
    )


class Mips32(driver.Target):
    """VR4300 o32 on QEMU's Malta board."""

    name = "mips32"
    label = "MIPS"
    title = "MIPS III/o32 code-generation comparison"
    description = "VR4300 / MIPS III / big-endian o32"
    isa = "MIPS III/o32"
    abi = "o32"
    directory = Path(__file__).resolve().parent
    address_mask = 0xFFFFFFFF
    instruction_bytes = 4
    cross_features = frozenset({"float", "float_intrinsics"})
    levels = ("O2", "O3", "Os", "Oz")
    default_levels = "O3,Oz"
    default_gcc = "mips64-elf-gcc"
    default_qemu = "qemu-system-mips64"
    variant = "vr4300"
    qemu_cpu = "R4000"
    gcc_cpu = "vr4300"
    # Clang's MIPS III o32 lowering fails the representative u64 probe.
    clang_cpu = "mips2"
    startup_cpu = "mips3"
    runtime_metric = (
        "Runtime metric: median QEMU `-icount` CP0 Count ticks; lower is "
        "better. One tick is 6.25 executed instructions of any kind, so ticks "
        "compare dynamic instruction counts."
    )
    mca_triple = "mips64-unknown-elf"
    mca_cpu = "mips3"
    mca_name = "generic `mips3`"
    mca_prologue = (
        "        .set noreorder",
        "        .set noat",
        "        .set mips3",
        "        .text",
    )
    default_cost_cpu = "vr4300"
    pipelines = {
        "cross": "Cross MIR -> common Machine IR -> native MIPS backend",
        "gcc-gimple": "Cross MIR -> GCC GIMPLE SSA -> GCC GIMPLE + RTL",
        "gcc-rtl": "optimized Cross MIR -> GCC GIMPLE SSA -> GCC RTL",
        "gcc": "equivalent freestanding C -> GCC GIMPLE + RTL",
        "clang": "equivalent freestanding C -> Clang LLVM -> MIPS",
        "llc": "Cross MIR -> LLVM IR -> opt -> llc MIPS",
    }
    report_limits = (
        "GCC is tuned for `vr4300`. Clang uses compatible MIPS II/o32 "
        "since its MIPS III backend cannot lower the o32 u64 probe.",
        "CP0 Count under QEMU `-icount` counts executed instructions; it does not model VR4300 multiply, divide, and floating-point latencies, interlocks, or caches. The `vr4300` cost-model tables price those latencies.",
        "The optional LLVM-MCA layer uses LLVM's hypothetical one-wide generic MIPS3 scheduling model, not a calibrated VR4300. It preserves executed paths and intra-TB dependencies but not cross-TB dependencies, branch prediction, caches, or TLBs; independently repeating every TB can overstate dependencies for calls and other non-self-loop blocks.",
    )
    runner_fields = {
        "UART": "0xbf000900u",
        "READ_COUNT": (
            "    u32 value;\n"
            '    __asm__ volatile("mfc0 %0,$9\\n\\tnop\\n\\tnop" : "=r"(value) : : "memory");\n'
            "    return value;"
        ),
    }

    assemble_startup = staticmethod(assemble_startup)
    link = staticmethod(link_wrapped_image)
    qemu_command = staticmethod(qemu_command)
    mca_instruction = staticmethod(mca_instruction)
    instruction_operands = staticmethod(instruction_operands)
    branch_target = staticmethod(branch_target)

    def cross_flags(self, level: str) -> tuple[str, ...]:
        # Cross and GCC use the early-VR4300 floating-multiply workaround.
        workaround = ("-mfix4300",) if self.variant == "vr4300" else ()
        return (
            f"-{level}",
            *self.cost_flags(),
            *workaround,
            "-ffp-contract=off",
            "-fno-unwind-tables",
            "-fno-asynchronous-unwind-tables",
        )

    def gcc_flags(self, level: str) -> tuple[str, ...]:
        return gcc_flags(level, self.gcc_cpu)

    def clang_flags(self, level: str) -> tuple[str, ...]:
        return clang_flags(level, self.clang_cpu)

    def add_arguments(self, parser: argparse.ArgumentParser) -> None:
        parser.add_argument("--variant", choices=VARIANTS, default=self.variant)
        parser.add_argument("--llvm-objcopy", default="llvm-objcopy")
        parser.add_argument("--lld", default="ld.lld")

    def resolve_tools(self, arguments: argparse.Namespace) -> dict[str, Path]:
        return {
            "llvm_objcopy": driver.resolve_tool(arguments.llvm_objcopy, "LLVM objcopy"),
            "lld": driver.resolve_tool(arguments.lld, "LLD"),
        }

    def llc_flags(self) -> tuple[str, ...]:
        return (
            "-mtriple=mips-unknown-elf",
            f"-mcpu={self.startup_cpu}",
            "-target-abi=o32",
            "-mattr=+noabicalls",
        )

    def libgcc_flags(self) -> tuple[str, ...]:
        return ("-mabi=32", f"-march={self.gcc_cpu}")

    def cost_flags(self) -> tuple[str, ...]:
        return ("-mprofile=vr4300-o32",)


class R3000(Mips32):
    """MIPS I code on the Malta R4000 execution stand-in."""

    name = "mips32-r3000"
    variant = "r3000"
    title = "MIPS I/o32 code-generation comparison"
    description = "R3000 / MIPS I / big-endian o32"
    isa = "MIPS I/o32"
    gcc_cpu = "r3000"
    clang_cpu = "mips1"
    startup_cpu = "mips1"
    default_cost_cpu = "r3000"
    cross_features = frozenset({"float"})
    pipeline_unit_gaps = {
        "clang": frozenset({"floating"}),
        "llc": frozenset({"floating"}),
    }
    report_limits = (
        "QEMU Malta runs MIPS I on its R4000 stand-in. The R3000 model prices "
        "MIPS I load delays and operation costs independently of QEMU ticks.",
        "LLVM MIPS I lowering cannot compile the older f64 source unit.",
    )

    def cost_flags(self) -> tuple[str, ...]:
        return ("-mprofile=r3000-o32",)


class Mips32r2(Mips32):
    """MIPS32 Release 2 code on QEMU's Malta 24Kf."""

    name = "mips32-r2"
    variant = "mips32r2"
    title = "MIPS32 Release 2/o32 code-generation comparison"
    description = "MIPS32 Release 2 / big-endian o32"
    isa = "MIPS32 Release 2/o32"
    qemu_cpu = "24Kf"
    gcc_cpu = "mips32r2"
    clang_cpu = "mips32r2"
    startup_cpu = "mips32r2"
    mca_cpu = "mips32r2"
    mca_name = "generic `mips32r2`"
    mca_prologue = (*Mips32.mca_prologue[:2], "        .set mips32r2", "        .text")
    default_cost_cpu = "mips32r2"
    report_limits = (
        "QEMU Malta uses the 24Kf. The generic MIPS32 Release 2 cost model "
        "estimates instruction costs and dependencies within each traced block.",
    )

    def cost_flags(self) -> tuple[str, ...]:
        return ("-target", "mips-unknown-elf", "-mabi=o32", "-march=mips32r2")


TARGET = Mips32()
VARIANTS = {"vr4300": TARGET, "r3000": R3000(), "mips32r2": Mips32r2()}


def main(argv: Sequence[str]) -> int:
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("--variant", choices=VARIANTS, default="vr4300")
    arguments, _ = parser.parse_known_args(argv)
    return driver.main(VARIANTS[arguments.variant], argv)


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
