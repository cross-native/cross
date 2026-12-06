"""Unit tests for the shared bare-metal benchmark driver."""

from __future__ import annotations

import asyncio
import csv
import json
import re
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import AsyncMock

import pytest

import driver


KERNEL_DIR = Path(__file__).resolve().parents[1] / "x86_64" / "kernels"


class IntegerTarget(driver.Target):
    """A target whose native Cross compiles integer kernels only."""

    label = "integer"


def test_render_template_rejects_unresolved_fields() -> None:
    """Generated benchmark sources may not retain placeholders."""

    with pytest.raises(driver.BenchmarkError, match="unresolved"):
        driver.render_template("@FIRST@ @SECOND@", {"FIRST": "done"})


def test_parse_size_sections_excludes_metadata() -> None:
    """Load bytes include image data but exclude object metadata."""

    output = """object.o  :
section          size   addr
.text              40      0
.text.hot           8      0
.rodata            12      0
.data               4      0
.pdr               64      0
.MIPS.abiflags     24      0
Total             152
"""
    assert driver.parse_size_sections(output) == (48, 64)


def test_linker_merging_reduces_charged_size(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    """The linked benchmark size can be smaller than its input sections."""

    image = driver.LinkedImage(tmp_path / "image.elf", tmp_path / "image.bin", tmp_path / "image.map")
    unit = driver.BuildRecord("clang", "Os", "unit", tmp_path / "unit.o", 80, 128, 256, (), ())
    config = SimpleNamespace(
        output_dir=tmp_path, timeout_seconds=1, samples=1, kernels=(), target=driver.Target()
    )
    monkeypatch.setattr(driver, "link_image", AsyncMock(return_value=image))
    monkeypatch.setattr(driver, "measure_sections", AsyncMock(return_value=(100, 144)))
    monkeypatch.setattr(driver, "qemu_command", lambda *args, **kwargs: ())
    uart = SimpleNamespace(returncode=0, stdout="kernel,sample,ticks,checksum\n")
    monkeypatch.setattr(driver, "run_command", AsyncMock(return_value=uart))

    def measure(harness_size: tuple[int, int]) -> driver.ImageRecord:
        _, record = asyncio.run(driver.run_variant(
            config, "clang", "Os", (unit,), tmp_path / "runner.o", tmp_path / "start.o", harness_size
        ))
        return record

    record = measure((32, 40))
    assert (record.benchmark_text_bytes, record.benchmark_load_bytes) == (68, 104)
    assert (record.support_text_bytes, record.support_load_bytes) == (-12, -24)
    with pytest.raises(driver.BenchmarkError, match="inconsistent linked-size accounting"):
        measure((104, 144))


def test_parse_nm_symbols_handles_objects_and_archive_headers() -> None:
    """Runtime dependency accounting must ignore LLVM nm archive headings."""

    output = """udivdi3.o:
__udivdi3 T 0 540

kernel.o:
__umoddi3 U 0 0
"""
    assert driver.parse_nm_symbols(output) == {"__udivdi3", "__umoddi3"}
    assert driver.parse_nm_symbols(output, "U") == {"__umoddi3"}


def test_parse_nm_function_sizes_uses_decimal_symbol_bytes() -> None:
    """Per-kernel size accounting ignores local labels and helper symbols."""

    output = """.Lblock t 0 0
bench_mix T 0 364
helper T 364 24
bench_narrow T 388 264
"""
    assert driver.parse_nm_function_sizes(output) == {
        "mix": 364,
        "narrow": 264,
    }


def test_parse_hotblocks_merges_retranslated_blocks() -> None:
    """Retranslations of one block add up; blocks never executed vanish."""

    assert driver.parse_hotblocks(
        "pc,tcount,icount,ecount\n"
        "0x1000,1,1,1\n"
        "0x1000,2,1,2\n"
        "0x1000,1,2,4\n"
        "0x2000,1,2,0\n",
        0xFFFFFFFF,
    ) == (
        driver.HotBlock(0x1000, 1, 3),
        driver.HotBlock(0x1000, 2, 4),
    )


def test_link_map_ranges_select_candidate_and_runtime_text() -> None:
    """Trace attribution excludes startup/runner sections and linker fill."""

    output = """ .text          0x80100000       0x40 C:\\out\\startup.o
 .text          0x80100040       0x80 C:\\out\\candidate.o
 .text.__udivdi3
                0x801000c0       0x30 C:\\tools\\libgcc.a(_udivdi3.o)
 *fill*         0x801000f0        0x8
"""
    assert driver.parse_link_map_code_ranges(
        output, ("C:/out/candidate.o", "libgcc.a"), 0xFFFFFFFF
    ) == (
        driver.CodeRange(0x80100040, 0x801000C0, "C:\\out\\candidate.o"),
        driver.CodeRange(
            0x801000C0,
            0x801000F0,
            "C:\\tools\\libgcc.a(_udivdi3.o)",
        ),
    )


def test_mca_cost_parsing_and_hotness_weighting() -> None:
    """Dependency and resource costs use the same dynamic TB weights."""

    document = {
        "CodeRegions": [
            {
                "Name": "tb_0",
                "SummaryView": {
                    "Iterations": 100,
                    "Instructions": 200,
                    "TotalCycles": 301,
                    "BlockRThroughput": 2,
                },
            },
            {
                "Name": "tb_1",
                "SummaryView": {
                    "Iterations": 100,
                    "Instructions": 100,
                    "TotalCycles": 101,
                    "BlockRThroughput": 1,
                },
            },
        ]
    }
    costs = driver.parse_mca_costs(
        json.dumps(document), {"tb_0": 2, "tb_1": 1}, 100
    )
    descriptor = driver.Kernel("probe", "integer", "scalar", "scalar", 5)
    blocks = (
        (driver.HotBlock(0x1000, 2, 4), ("addu $2, $2, $3",) * 2),
        (driver.HotBlock(0x2000, 1, 2), ("nop",)),
    )
    record = driver.aggregate_pipeline_record(
        "cross", "O3", descriptor, blocks, costs, invocations=2,
        model_costs=(3.0, 1.0),
    )
    assert record.dynamic_instructions == 5
    assert record.instructions_per_unit == pytest.approx(1.0)
    assert record.modeled_cycles == pytest.approx(7.03)
    assert record.throughput_cycles == pytest.approx(5.0)
    assert record.cost_model_cycles == pytest.approx(7.0)
    assert record.cost_model_cycles_per_unit == pytest.approx(1.4)
    unpriced = driver.aggregate_pipeline_record(
        "cross", "O3", descriptor, blocks, costs, invocations=2, model_costs=None
    )
    assert unpriced.modeled_cycles == pytest.approx(7.03)
    assert unpriced.cost_model_cycles is None
    assert unpriced.cost_model_cycles_per_unit is None


@pytest.mark.parametrize("cost_cpu", ("vr4300", None))
def test_pipeline_csv_has_cost_columns_only_with_a_cost_model(
    tmp_path: Path, cost_cpu: str | None
) -> None:
    """A target without Cross instruction costs writes no cost-model columns."""

    model = 7.0 if cost_cpu is not None else None
    record = driver.PipelineRecord(
        "cross", "O3", "integer", "mix", 5, 10, 2.0, 14.0, 2.8, 8.0, 1.6,
        model, model / 5 if model is not None else None, 3,
    )
    config = SimpleNamespace(output_dir=tmp_path, kernels=(), cost_cpu=cost_cpu)
    driver.write_csv_files(config, (), (), (), (record,))
    with (tmp_path / "pipeline.csv").open(encoding="utf-8") as file:
        rows = list(csv.DictReader(file))
    assert len(rows) == 1
    assert rows[0]["modeled_cycles"] == "14.0"
    assert ("cost_model_cycles" in rows[0]) == (cost_cpu is not None)
    assert ("cost_model_cycles_per_unit" in rows[0]) == (cost_cpu is not None)


def test_first_diagnostic_prefers_fatal_lowering_failure() -> None:
    """An optional LLVM probe should report its cause, not an earlier warning."""

    result = driver.CommandResult(
        ("llc",),
        1,
        "",
        "warning: generic CPU\nLLVM ERROR: Cannot select: store (s64)\n",
    )
    assert driver.first_diagnostic(result) == (
        "LLVM ERROR: Cannot select: store (s64)"
    )

    addressed = driver.CommandResult(
        ("llc",), 1, "", "LLVM ERROR: Cannot select: 0x123abc: truncate\n"
    )
    assert driver.first_diagnostic(addressed) == (
        "LLVM ERROR: Cannot select: <node>: truncate"
    )


def test_runner_fragments_cover_every_kernel() -> None:
    """The bare-metal runner must declare, wrap, and invoke the full corpus."""

    declarations, wrappers, runs = driver.runner_fragments("bench_")
    for value in driver.KERNELS:
        assert f"bench_{value.name}" in declarations
        assert f"invoke_{value.name}" in wrappers
        assert f'"{value.name}"' in runs


def test_parse_runtime_output_reduces_odd_samples() -> None:
    """UART hexadecimal samples should reduce to typed medians."""

    lines = ["firmware noise", "kernel,sample,ticks,checksum"]
    for value in driver.KERNELS:
        for sample, ticks in enumerate((9, 5, 7)):
            lines.append(f"{value.name},{sample:08x},{ticks:08x},0123456789abcdef")
    records = driver.parse_runtime_output("\n".join(lines), "cross", "O3", 3)
    assert len(records) == len(driver.KERNELS)
    assert all(record.median_ticks == 7 for record in records)
    assert all(record.checksum == "0123456789abcdef" for record in records)


def test_verify_checksums_rejects_pipeline_disagreement() -> None:
    """A speed result is invalid unless every pipeline computes the same bits."""

    records = [
        driver.RuntimeRecord("cross", "O3", "integer", "mix", 1, 1, 1.0, "a"),
        driver.RuntimeRecord("gcc", "O3", "integer", "mix", 1, 1, 1.0, "b"),
    ]
    with pytest.raises(driver.BenchmarkError, match="disagree"):
        driver.verify_checksums(records)


def test_every_category_has_one_group_and_several_kernels() -> None:
    """Group scores cover every kernel, and no category is a single program."""

    categories = {value.category for value in driver.KERNELS}
    assert categories == set(driver.CATEGORY_GROUPS)
    assert set(driver.CATEGORY_GROUPS.values()) == set(driver.GROUPS)
    for category in categories:
        assert sum(value.category == category for value in driver.KERNELS) >= 2
    groups = driver.grouped_categories(driver.KERNELS)
    assert list(groups) == ["game", "int64", "f64", "boundary", "breadth"]
    listed = sorted(c for members in groups.values() for c in members)
    assert listed == sorted(categories)


def test_unit_groups_attribute_only_single_group_units() -> None:
    """Unit text counts toward a group only when all its kernels belong to it."""

    kernels = (
        driver.Kernel("a", "game-logic", "logic", "scalar", 1),
        driver.Kernel("b", "game-data", "logic", "scalar", 1),
        driver.Kernel("c", "integer", "mixed", "scalar", 1),
        driver.Kernel("d", "game-math", "mixed", "scalar", 1),
    )
    assert driver.unit_groups(kernels) == {"logic": "game"}
    assert driver.grouped_categories(kernels) == {
        "game": ("game-logic", "game-data", "game-math"),
        "int64": ("integer",),
    }


def test_group_scores_weigh_categories_equally() -> None:
    """A category's kernels reduce to one mean before categories combine."""

    def record(compiler: str, category: str, kernel: str, ticks: float):
        return driver.RuntimeRecord(compiler, "O3", category, kernel, 1, 1, ticks, "0")

    records = [
        record("cross", "game-logic", "a", 1.0),
        record("cross", "game-logic", "b", 4.0),
        record("cross", "game-data", "c", 8.0),
        record("cross", "integer", "d", 100.0),
        record("gcc", "game-logic", "a", 2.0),
        record("gcc", "game-logic", "b", 8.0),
        record("gcc", "game-data", "c", 8.0),
        record("gcc", "integer", "d", 1.0),
    ]
    game = ("game-logic", "game-data")
    cross = driver.score(records, "cross", "O3", "ticks_per_unit", game)
    assert cross == pytest.approx(4.0)
    kernels = tuple(
        driver.Kernel(value.kernel, value.category, "u", "scalar", 1)
        for value in records[:4]
    )
    rows = driver.group_table(
        records, ("gcc",), "O3", driver.grouped_categories(kernels), kernels,
        "ticks_per_unit", "ticks/work",
    )
    assert rows[2] == "| game-shaped (32-bit, narrow, f32) | 3 | 4.0000 | 0.707x |"
    assert rows[3] == "| 64-bit integer | 1 | 100.0000 | 100.000x |"
    with pytest.raises(driver.BenchmarkError):
        driver.score(records, "clang", "O3", "ticks_per_unit", game)


def test_geometric_mean_requires_positive_values() -> None:
    """Ratio aggregation must not silently accept missing or invalid scores."""

    assert driver.geometric_mean((1.0, 4.0)) == pytest.approx(2.0)
    with pytest.raises(driver.BenchmarkError, match="positive"):
        driver.geometric_mean((1.0, 0.0))


def test_modeled_table_handles_a_pipeline_missing_a_group() -> None:
    """A peer missing a whole group still gets a row in the model report."""

    records = [
        driver.PipelineRecord(
            "cross", "O3", "fp-throughput", "dot", 8, 16, 2.0, 16, 2.0, 16, 2.0,
            None, None, 1
        ),
    ]
    rows = driver.value_table(
        records, ("cross", "clang"), "O3", {"f64": ("fp-throughput",)},
        "instructions_per_unit", "instructions/work",
    )
    assert rows[-2:] == ["| cross | 2.0000 |", "| clang | n/a |"]


def test_availability_omits_kernels_and_defines_exclusions() -> None:
    """A kernel needing a feature native Cross lacks is omitted everywhere."""

    target = IntegerTarget()
    omitted = {value.name for value in driver.KERNELS if not driver.supported(value, target)}
    assert omitted == {
        "polynomial", "dot", "axpy", "quotient", "recurrence", "iir",
        "game_rng", "game_angles", "game_transform", "game_collide",
        "game_matrix", "game_normals", "game_heading", "game_bounds", "game_actors",
        "matmul_f32",
    }
    assert driver.exclusion_flags(target) == (
        "-DBENCHMARK_WITHOUT_FLOAT",
        "-DBENCHMARK_WITHOUT_FLOAT_INTRINSICS",
    )
    target.cross_features = frozenset({"float", "float_intrinsics"})
    assert driver.exclusion_flags(target) == ()


def test_pipeline_gaps_omit_kernels_from_that_pipeline_only() -> None:
    """A serializer pipeline omits the kernels it cannot compile, and its
    ratios compare only the kernels both pipelines ran."""

    target = IntegerTarget()
    target.cross_features = frozenset({"float", "float_intrinsics"})
    for compiler in ("gcc-gimple", "gcc-rtl", "gcc"):
        assert driver.pipeline_kernels(driver.KERNELS, compiler, target) == driver.KERNELS
    records = [
        driver.RuntimeRecord("cross", "O3", "game-math", "a", 1, 1, 2.0, "0"),
        driver.RuntimeRecord("cross", "O3", "game-math", "b", 1, 1, 50.0, "0"),
        driver.RuntimeRecord("gcc-rtl", "O3", "game-math", "a", 1, 1, 4.0, "0"),
    ]
    assert driver.ratio(records, "gcc-rtl", "O3", "ticks_per_unit", ("game-math",)) == (
        pytest.approx(0.5)
    )
    assert driver.ratio(records, "gcc", "O3", "ticks_per_unit", ("game-math",)) is None
    assert driver.format_ratio(None) == "n/a"


def guarded_kernels(text: str, definition: str) -> dict[str, frozenset[str]]:
    """Map each kernel a unit template defines to the features guarding it."""

    guard = re.compile(r"#ifndef\s+BENCHMARK_WITHOUT_(\w+)$")
    active: list[str | None] = []
    kernels: dict[str, frozenset[str]] = {}
    for line in text.splitlines():
        stripped = line.strip()
        match = guard.match(stripped)
        if match is not None:
            active.append(match.group(1).lower())
        elif stripped.startswith("#if"):
            active.append(None)
        elif stripped.startswith("#endif"):
            active.pop()
        for name in re.findall(definition, line):
            kernels[name] = frozenset(value for value in active if value)
    assert not active
    return kernels


@pytest.mark.parametrize(
    "suffix, definition",
    ((".x.in", r'link_name\("@PREFIX@(\w+)"\)'), (".c.in", r"@PREFIX@(\w+)\(")),
)
def test_unit_templates_guard_the_kernels_that_need_features(
    suffix: str, definition: str
) -> None:
    """Each kernel is guarded by its requirements, except those that the
    whole unit shares, since a unit no kernel of which runs is not built."""

    for unit in dict.fromkeys(value.unit for value in driver.KERNELS):
        members = [value for value in driver.KERNELS if value.unit == unit]
        shared = frozenset.intersection(*(frozenset(value.requires) for value in members))
        guards = guarded_kernels(
            (KERNEL_DIR / f"{unit}{suffix}").read_text(encoding="utf-8"), definition
        )
        assert set(guards) == {value.name for value in members}, unit
        for value in members:
            required = frozenset(value.requires)
            assert required - shared <= guards[value.name] <= required, value.name
