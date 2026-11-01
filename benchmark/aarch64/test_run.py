"""Unit tests for the AArch64 benchmark target."""

from __future__ import annotations

import importlib.util
import sys
from pathlib import Path
from types import ModuleType

import pytest


def load_benchmark_module() -> ModuleType:
    """Load the adjacent CLI module without requiring a package."""

    path = Path(__file__).with_name("run.py")
    specification = importlib.util.spec_from_file_location(
        "cross_aarch64_benchmark", path
    )
    assert specification is not None and specification.loader is not None
    module = importlib.util.module_from_spec(specification)
    sys.modules[specification.name] = module
    specification.loader.exec_module(module)
    return module


benchmark = load_benchmark_module()
driver = benchmark.driver
TARGET = benchmark.TARGET


def test_parse_levels_accepts_speed_and_size_presets() -> None:
    """O2, O3, Os, and Oz are accepted; other presets are rejected."""

    assert driver.parse_levels(TARGET, "Oz,O2,-Os,O3,O2") == ("Oz", "O2", "Os", "O3")
    with pytest.raises(driver.BenchmarkError, match="O2, O3, Os and Oz only: O1"):
        driver.parse_levels(TARGET, "O3,O1")


def test_floating_kernels_are_unsupported_for_every_pipeline() -> None:
    """Native Cross compiles integer kernels only, so every pipeline omits
    the floating-point ones through the floating exclusion macros."""

    unsupported = {
        value.name for value in driver.KERNELS if not driver.supported(value, TARGET)
    }
    assert unsupported == {
        value.name for value in driver.KERNELS if "float" in value.requires
    }
    integer = {"game_fixed", "game_slots", "game_states", "game_list"}
    assert integer.isdisjoint(unsupported)
    assert driver.exclusion_flags(TARGET) == (
        "-DBENCHMARK_WITHOUT_FLOAT",
        "-DBENCHMARK_WITHOUT_FLOAT_INTRINSICS",
    )


def test_compilers_target_cortex_a57_freestanding() -> None:
    """Every pipeline selects Cortex-A57; peers are freestanding and do not
    contract floating operations."""

    for flags in (benchmark.gcc_flags("O2"), benchmark.clang_flags("O2")):
        assert flags[0] == "-O2"
        assert "-mcpu=cortex-a57" in flags
        for flag in ("-ffreestanding", "-fno-builtin", "-ffp-contract=off"):
            assert flag in flags
    assert "--target=aarch64-none-elf" in benchmark.clang_flags("Oz")
    assert benchmark.cross_flags("Os") == (
        "-Os",
        "-mprofile=aarch64-elf",
        "-march=cortex-a57",
        "-ffp-contract=off",
        "-fno-unwind-tables",
        "-fno-asynchronous-unwind-tables",
    )
    assert TARGET.llc_flags() == ("-mtriple=aarch64-none-elf", "-mcpu=cortex-a57")
    assert TARGET.abi == "aapcs64"


def test_hotblocks_and_disassembly_keep_64_bit_addresses() -> None:
    """AArch64 PCs are not truncated to 32 bits."""

    output = """collected 2 entries in the hash table
pc, tcount, icount, ecount
0x0000000040081340, 1, 3, 512
0xffff000040081340, 1, 2, 1
"""
    assert driver.parse_hotblocks(output, TARGET.address_mask) == (
        driver.HotBlock(0x40081340, 3, 512),
        driver.HotBlock(0xFFFF000040081340, 2, 1),
    )
    disassembly = """0000000040081390 <bench_call_chain>:
40081390:      \tstp\tx29, x30, [sp, #-0x20]!
40081394:      \tmov\tx9, #0x0                // =0
40081398:      \tb.eq\t0x400813c8 <bench_call_chain+0x38>
"""
    selected = driver.select_candidate_blocks(
        (driver.HotBlock(0x40081390, 3, 2),),
        (driver.CodeRange(0x40081390, 0x400813A0, "candidate.o"),),
        driver.parse_disassembly(disassembly, TARGET.address_mask),
        TARGET.instruction_bytes,
    )
    source, counts = driver.render_mca_source(selected, TARGET)
    assert counts == {"tb_0": 3}
    assert "stp\tx29, x30, [sp, #-0x20]!\n" in source
    assert "mov\tx9, #0x0\n" in source
    assert "b.eq\t.Lmca_target_0\n" in source


@pytest.mark.parametrize(
    "instruction, rendered",
    (
        ("b.ne\t0x400813c8", "b.ne\t.L"),
        ("b\t0x400813c8", "b\t.L"),
        ("bl\t0x40081350", "bl\t.L"),
        ("cbz\tx1, 0x40081350", "cbz\tx1, .L"),
        ("tbnz\tw3, #0x1f, 0x40081350", "tbnz\tw3, #0x1f, .L"),
        ("adrp\tx8, 0x40082000", "adrp\tx8, .L"),
        ("adr\tx3, 0x40080d4c", "adr\tx3, .L"),
        ("ldr\tx0, 0x400801c0", "ldr\tx0, .L"),
        ("add\tw14, w8, #0x100, lsl #12 // =0x100000", "add\tw14, w8, #0x100, lsl #12"),
        ("ldr\tx9, [x10, #0x8]", "ldr\tx9, [x10, #0x8]"),
        ("and\tx11, x1, #0xfffffffffffffffe", "and\tx11, x1, #0xfffffffffffffffe"),
        ("ret", "ret"),
    ),
)
def test_mca_relabels_only_pc_relative_operands(instruction: str, rendered: str) -> None:
    """Branch, literal, and page targets move to the block's label;
    immediates, memory operands, and comments do not survive as addresses."""

    assert TARGET.mca_instruction(instruction, ".L") == rendered


def test_cli_has_no_cross_cost_layer() -> None:
    """AArch64 CPUs have no Cross instruction costs to price traces with."""

    defaults = driver.parse_arguments(TARGET, [])
    assert defaults.gcc == "aarch64-none-elf-gcc"
    assert defaults.qemu == "qemu-system-aarch64"
    assert defaults.levels == "O3,Oz"
    assert not defaults.pipeline_timing
    assert not hasattr(defaults, "cost_cpu")
    with pytest.raises(SystemExit):
        driver.parse_arguments(TARGET, ["--cost-cpu", "cortex-a57"])


def test_runner_fields_use_the_pl011_and_cycle_counter() -> None:
    """The shared runner writes the virt UART and reads PMCCNTR_EL0."""

    rendered = driver.render_template(
        driver.RUNNER_TEMPLATE.read_text(encoding="utf-8"),
        {
            "DECLARATIONS": "",
            "WRAPPERS": "",
            "RUNS": "",
            "SAMPLES": "3",
            **TARGET.runner_fields,
        },
    )
    assert "(volatile u8 *)0x09000000ul;" in rendered
    assert "mrs %0, pmccntr_el0" in rendered
    assert "return (u32)value;" in rendered
