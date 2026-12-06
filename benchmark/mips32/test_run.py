"""Unit tests for the MIPS32 benchmark target."""

from __future__ import annotations

import importlib.util
import sys
from pathlib import Path
from types import ModuleType

import pytest


def load_benchmark_module() -> ModuleType:
    """Load the adjacent CLI module without requiring a package."""

    path = Path(__file__).with_name("run.py")
    specification = importlib.util.spec_from_file_location("cross_mips_benchmark", path)
    assert specification is not None and specification.loader is not None
    module = importlib.util.module_from_spec(specification)
    sys.modules[specification.name] = module
    specification.loader.exec_module(module)
    return module


benchmark = load_benchmark_module()
driver = benchmark.driver
TARGET = benchmark.TARGET


def test_parse_levels_is_stable_and_rejects_unsupported_presets() -> None:
    """Standard speed and size presets extend the default objectives."""

    assert driver.parse_levels(TARGET, "O3,-Oz,O3") == ("O3", "Oz")
    assert driver.parse_levels(TARGET, "O2,O3,-Os,Oz,O2") == (
        "O2", "O3", "Os", "Oz"
    )
    with pytest.raises(driver.BenchmarkError, match="currently accepts"):
        driver.parse_levels(TARGET, "O1")


def test_native_cross_compiles_every_kernel() -> None:
    """MIPS omits no kernel and defines no exclusion macro."""

    assert all(driver.supported(value, TARGET) for value in driver.KERNELS)
    assert driver.exclusion_flags(TARGET) == ()


def test_r3000_guards_sqrt_and_keeps_the_shared_fixed_work() -> None:
    """The R3000 can run the new workloads with both C peers."""

    r3000 = benchmark.VARIANTS["r3000"]
    native = tuple(value for value in driver.KERNELS if driver.supported(value, r3000))
    clang = driver.pipeline_kernels(native, "clang", r3000)
    assert set(driver.KERNELS) - set(native) == {
        value for value in driver.KERNELS if value.name == "game_normals"
    }
    assert {value.unit for value in set(native) - set(clang)} == {"floating"}
    assert {value.name for value in driver.BREADTH_KERNELS} <= {value.name for value in clang}
    assert driver.exclusion_flags(r3000) == ("-DBENCHMARK_WITHOUT_FLOAT_INTRINSICS",)


def test_parse_hotblocks_normalizes_mips32_addresses() -> None:
    """QEMU sign-extended PCs must map back to linked ELF32 addresses."""

    output = """collected 3 entries in the hash table
pc, tcount, icount, ecount
0xffffffff80101234, 1, 4, 7
0xffffffff80102000, 1, 2, 0
0xffffffffbfc00000, 1, 1, 3
"""
    assert driver.parse_hotblocks(output, TARGET.address_mask) == (
        driver.HotBlock(0x80101234, 4, 7),
        driver.HotBlock(0xBFC00000, 1, 3),
    )


def test_disassembly_selection_and_mca_render_preserve_delay_slots() -> None:
    """Every QEMU-counted instruction, including a zero NOP, reaches MCA."""

    disassembly = """Disassembly of section .text:
80100040: addiu $2, $2, 0x1
80100044: bne $2, $4, 0x80100040 <loop>
80100048: nop
"""
    block = driver.HotBlock(0x80100040, 3, 8)
    selected = driver.select_candidate_blocks(
        (block,),
        (driver.CodeRange(0x80100040, 0x8010004C, "candidate.o"),),
        driver.parse_disassembly(disassembly, TARGET.address_mask),
        TARGET.instruction_bytes,
    )
    source, counts = driver.render_mca_source(selected, TARGET)
    assert counts == {"tb_0": 3}
    assert source.startswith("        .set noreorder\n")
    assert "bne $2, $4, .Lmca_target_0" in source
    assert "addiu $2, $2, 0x1" in source
    assert "        nop" in source


def test_print_costs_model_prices_latency_and_loops() -> None:
    """The in-order model charges issue costs, waits for sources, and prices
    a self-looping block in steady state."""

    costs = driver.parse_print_costs(
        "cpu: vr4300  tune: vr4300  issue_width: 1\n"
        "lw  latency: 2  issue: 1  available: yes\n"
        "addu  latency: 1  issue: 1  available: yes\n"
        "mult  latency: 5  issue: 5  available: yes\n"
    )
    assert costs["mult"] == driver.InstructionCost(5, 5)
    assert benchmark.instruction_operands("sw\t$3, -0x4($2)") == (
        "sw", ("$3", "$2"), ()
    )
    assert benchmark.instruction_operands("mult\t$14, $4") == (
        "mult", ("$14", "$4"), ("hi", "lo")
    )
    assert benchmark.instruction_operands("mtc1\t$8, $f6") == (
        "mtc1", ("$8",), ("$f6",)
    )
    straight = driver.HotBlock(0x80100000, 3, 1)
    # lw issues at 0 and is ready at 2; addu waits for it, then jr follows.
    assert driver.model_block_cycles(
        straight, ("lw\t$2, 0x0($4)", "addu\t$3, $2, $2", "jr\t$ra"), costs, TARGET
    ) == pytest.approx(4.0)
    loop = driver.HotBlock(0x80100020, 4, 1)
    body = (
        "mult\t$14, $4",
        "mflo\t$14",
        "bnel\t$2, $8, 0x80100020",
        "addu\t$2, $2, $14",
    )
    assert driver.model_block_cycles(loop, body, costs, TARGET) == pytest.approx(8.0)
    with pytest.raises(driver.BenchmarkError):
        driver.parse_print_costs("cpu: vr4300\n")


def test_pipeline_timing_cli_is_explicit_and_bounded() -> None:
    """The expensive modeled metric remains opt-in and reproducible."""

    defaults = driver.parse_arguments(TARGET, [])
    assert not defaults.pipeline_timing
    assert defaults.mca_iterations == 100
    assert defaults.cost_cpu == "vr4300"
    assert defaults.levels == "O3,Oz"
    assert defaults.lld == "ld.lld"
    enabled = driver.parse_arguments(
        TARGET, ["--pipeline-timing", "--mca-iterations", "64"]
    )
    assert enabled.pipeline_timing
    assert enabled.mca_iterations == 64


def test_runner_fields_keep_the_malta_uart_and_count_register() -> None:
    """The shared runner reads CP0 Count and writes Malta's UART."""

    rendered = driver.render_template(
        driver.RUNNER_TEMPLATE.read_text(encoding="utf-8"),
        {
            "DECLARATIONS": "",
            "WRAPPERS": "",
            "RUNS": "",
            "SAMPLES": "1",
            **TARGET.runner_fields,
        },
    )
    assert "(volatile u8 *)0xbf000900u;" in rendered
    assert '__asm__ volatile("mfc0 %0,$9\\n\\tnop\\n\\tnop"' in rendered
