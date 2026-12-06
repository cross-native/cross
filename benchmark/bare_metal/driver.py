"""Shared driver of the bare-metal QEMU code-generation comparisons.

A target's `run.py` subclasses `Target` with its flags, startup, link,
emulator, and pipeline-model facts and calls `main`.
"""

from __future__ import annotations

import argparse
import asyncio
import csv
import hashlib
import io
import json
import math
import os
import platform
import re
import shutil
import statistics
import subprocess
import sys
import time
from collections import defaultdict
from collections.abc import Iterable, Mapping, Sequence
from dataclasses import asdict, dataclass
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from breadth_kernels import BREADTH_KERNELS  # noqa: E402

RUNNER_TEMPLATE = Path(__file__).resolve().with_name("runner.c.in")
MEMCPY_SOURCE = RUNNER_TEMPLATE.with_name("memcpy.c")


class BenchmarkError(RuntimeError):
    """Report an invalid setup, compilation, or benchmark result."""


@dataclass(frozen=True)
class Kernel:
    """One independently validated and scored generated-code workload.

    `requires` names the kernel features beyond integer code, such as
    `float`, that native Cross must compile for the kernel to run.
    """

    name: str
    category: str
    unit: str
    kind: str
    work_units: int
    requires: tuple[str, ...] = ()


@dataclass(frozen=True)
class Tools:
    """Resolved compiler, object, linker, and emulator executables."""

    cross_cc: Path
    gcc: Path
    clang: Path
    opt: Path
    llc: Path
    llvm_mc: Path
    llvm_size: Path
    llvm_nm: Path
    llvm_objdump: Path
    target_ld: Path
    qemu: Path
    llvm_mca: Path | None


@dataclass(frozen=True)
class Configuration:
    """Immutable benchmark paths and policy."""

    target: Target
    kernel_dir: Path
    output_dir: Path
    tools: Tools
    target_tools: Mapping[str, Path]
    levels: tuple[str, ...]
    kernels: tuple[Kernel, ...]
    unsupported: tuple[Kernel, ...]
    cross_extra_flags: tuple[str, ...]
    gcc_extra_flags: tuple[str, ...]
    samples: int
    timeout_seconds: int
    revision: str
    revision_directory: str
    libgcc: Path
    libgcc_symbols: frozenset[str]
    pipeline_timing: bool
    qemu_hotblocks_plugin: Path | None
    mca_iterations: int
    cost_cpu: str | None
    instruction_costs: Mapping[str, InstructionCost]


@dataclass(frozen=True)
class CommandResult:
    """Captured subprocess completion."""

    command: tuple[str, ...]
    returncode: int
    stdout: str
    stderr: str


@dataclass(frozen=True)
class BuildRecord:
    """One compiler/level/source-unit object measurement."""

    compiler: str
    level: str
    unit: str
    object_path: Path
    text_bytes: int
    load_bytes: int
    object_bytes: int
    kernel_sizes: tuple[tuple[str, int], ...]
    runtime_symbols: tuple[str, ...]


@dataclass(frozen=True)
class ImageRecord:
    """One linked image with the common benchmark harness removed from sizes."""

    compiler: str
    level: str
    elf_path: Path
    linked_text_bytes: int
    linked_load_bytes: int
    benchmark_text_bytes: int
    benchmark_load_bytes: int
    support_text_bytes: int
    support_load_bytes: int
    runtime_symbols: tuple[str, ...]


@dataclass(frozen=True)
class RuntimeRecord:
    """Median QEMU counter result for one kernel."""

    compiler: str
    level: str
    category: str
    kernel: str
    work_units: int
    median_ticks: int
    ticks_per_unit: float
    checksum: str


@dataclass(frozen=True)
class CodeRange:
    """One linked executable range attributed to candidate code."""

    start: int
    end: int
    origin: str


@dataclass(frozen=True)
class HotBlock:
    """One QEMU translation block and its dynamic execution count."""

    pc: int
    instruction_count: int
    execution_count: int


@dataclass(frozen=True)
class InstructionCost:
    """One instruction's latency and issue cost from `cc --print-costs`."""

    latency: int
    issue: int


@dataclass(frozen=True)
class McaBlockCost:
    """LLVM-MCA steady-state costs for one translated block."""

    name: str
    instruction_count: int
    modeled_cycles: float
    throughput_cycles: float


@dataclass(frozen=True)
class PipelineRecord:
    """QEMU-path-weighted LLVM-MCA estimate for one kernel invocation.

    The cost-model fields are None for a target without Cross costs.
    """

    compiler: str
    level: str
    category: str
    kernel: str
    work_units: int
    dynamic_instructions: int
    instructions_per_unit: float
    modeled_cycles: float
    cycles_per_unit: float
    throughput_cycles: float
    throughput_cycles_per_unit: float
    cost_model_cycles: float | None
    cost_model_cycles_per_unit: float | None
    executed_blocks: int


@dataclass(frozen=True)
class LinkedImage:
    """A linked candidate: the ELF to measure and the image QEMU boots."""

    elf: Path
    boot: Path
    link_map: Path


COST_MODEL_FIELDS = ("cost_model_cycles", "cost_model_cycles_per_unit")


class Target:
    """The facts and steps of one target that the shared driver uses.

    Strings name the target in diagnostics and reports; `runner_fields`
    fills the target placeholders of the shared runner; `cross_features`
    lists the kernel requirements that native Cross compiles. A target
    with Cross instruction costs sets `default_cost_cpu` and implements
    `cost_flags`, `instruction_operands`, and `branch_target`.
    """

    name = ""
    label = ""
    title = ""
    description = ""
    isa = ""
    abi = ""
    directory = Path()
    address_mask: int
    instruction_bytes: int
    cross_features: frozenset[str] = frozenset()
    levels: tuple[str, ...] = ()
    default_levels = ""
    default_gcc = ""
    default_qemu = ""
    runtime_metric = ""
    mca_triple = ""
    mca_cpu = ""
    mca_name = ""
    mca_prologue: tuple[str, ...] = ()
    default_cost_cpu: str | None = None
    pipelines: Mapping[str, str] = {}
    pipeline_unit_gaps: Mapping[str, frozenset[str]] = {}
    report_limits: tuple[str, ...] = ()
    runner_fields: Mapping[str, str] = {}

    def add_arguments(self, parser: argparse.ArgumentParser) -> None:
        """Add options of target-specific tools."""

    def resolve_tools(self, arguments: argparse.Namespace) -> dict[str, Path]:
        """Resolve the tools that `add_arguments` names."""

        return {}

    def cross_flags(self, level: str) -> tuple[str, ...]:
        raise NotImplementedError

    def gcc_flags(self, level: str) -> tuple[str, ...]:
        raise NotImplementedError

    def clang_flags(self, level: str) -> tuple[str, ...]:
        raise NotImplementedError

    def llc_flags(self) -> tuple[str, ...]:
        raise NotImplementedError

    def libgcc_flags(self) -> tuple[str, ...]:
        raise NotImplementedError

    def cost_flags(self) -> tuple[str, ...]:
        raise NotImplementedError

    async def assemble_startup(self, config: Configuration, output: Path) -> None:
        raise NotImplementedError

    async def link(
        self,
        config: Configuration,
        stem: str,
        objects: Sequence[Path],
        support_archives: Sequence[Path],
    ) -> LinkedImage:
        raise NotImplementedError

    def qemu_command(
        self, config: Configuration, image: Path, serial_output: bool
    ) -> tuple[str | Path, ...]:
        raise NotImplementedError

    def mca_instruction(self, instruction: str, label: str) -> str:
        """Return a disassembled instruction with a direct target at `label`."""

        raise NotImplementedError

    def instruction_operands(
        self, instruction: str
    ) -> tuple[str, tuple[str, ...], tuple[str, ...]]:
        raise NotImplementedError

    def branch_target(self, instruction: str) -> int | None:
        raise NotImplementedError


BASE_COMPILERS: tuple[str, ...] = (
    "cross",
    "gcc-gimple",
    "gcc-rtl",
    "gcc",
)


def kernel(
    name: str,
    category: str,
    unit: str,
    kind: str,
    work_units: int,
    requires: tuple[str, ...] = (),
) -> Kernel:
    """Construct a compact immutable kernel descriptor."""

    return Kernel(name, category, unit, kind, work_units, requires)


FLOAT = ("float",)
SQRT = ("float", "float_intrinsics")
KERNELS: tuple[Kernel, ...] = (
    kernel("mix", "integer", "scalar", "scalar", 1024),
    kernel("divide", "integer", "scalar", "scalar", 64),
    kernel("narrow", "integer", "scalar", "scalar", 4096),
    kernel("rotate", "bitwise", "scalar", "scalar", 512),
    kernel("bitswap", "bitwise", "scalar", "scalar", 1024),
    kernel("call_leaf", "calls", "calls", "scalar", 256),
    kernel("call_chain", "calls", "calls", "scalar", 128),
    kernel("reduce", "reduction", "memory", "memory", 2048),
    kernel("xor_reduce", "reduction", "memory", "memory", 2048),
    kernel("transform", "streaming", "memory", "transform", 2048),
    kernel("blend", "streaming", "memory", "transform", 2048),
    kernel("scan", "memory-dependency", "memory", "transform", 2048),
    kernel("prefix_xor", "memory-dependency", "memory", "transform", 2048),
    kernel("gather", "indirect", "indirect", "gather", 2048),
    kernel("gather_pair", "indirect", "indirect", "gather", 2048),
    kernel("pointer_chase", "pointer-chasing", "indirect", "gather", 4096),
    kernel("pointer_chase_pair", "pointer-chasing", "indirect", "gather", 4096),
    kernel("branch", "branching", "control", "memory", 2048),
    kernel("classify4", "branching", "control", "memory", 2048),
    kernel("classify", "branching", "control", "memory", 2048),
    kernel("classify16", "branching", "control", "memory", 2048),
    kernel("select", "selection", "control", "memory", 2048),
    kernel("clamp", "selection", "control", "memory", 2048),
    kernel("search", "search", "control", "search", 512),
    kernel("linear_search", "search", "control", "search", 512),
    kernel("polynomial", "fp-throughput", "floating", "floating", 1024, FLOAT),
    kernel("dot", "fp-throughput", "floating", "floating_pair", 1024, FLOAT),
    kernel("axpy", "fp-throughput", "floating", "floating_pair", 1024, FLOAT),
    kernel("quotient", "fp-throughput", "floating", "floating_pair", 512, FLOAT),
    kernel("recurrence", "fp-dependency", "floating", "floating", 1024, FLOAT),
    kernel("iir", "fp-dependency", "floating", "floating", 1024, FLOAT),
    kernel("game_rng", "game-integer", "game", "scalar", 1024, FLOAT),
    kernel("game_fixed", "game-integer", "game", "scalar", 1024),
    kernel("game_slots", "game-integer", "game", "scalar", 1024),
    kernel("game_angles", "game-floating", "game", "scalar", 512, FLOAT),
    kernel("game_transform", "game-floating", "game", "scalar", 512, FLOAT),
    kernel("game_collide", "game-floating", "game", "scalar", 64, FLOAT),
    kernel("game_matrix", "game-math", "scene", "scalar", 128, FLOAT),
    kernel("game_normals", "game-math", "scene", "scalar", 256, SQRT),
    kernel("game_heading", "game-math", "scene", "scalar", 512, FLOAT),
    kernel("game_bounds", "game-objects", "scene", "scalar", 128, FLOAT),
    kernel("game_actors", "game-objects", "scene", "scalar", 32, FLOAT),
    kernel("game_fixed16", "game-logic", "logic", "scalar", 1024),
    kernel("game_states", "game-logic", "logic", "scalar", 128),
    kernel("game_accessors", "game-logic", "logic", "scalar", 512),
    kernel("game_random", "game-logic", "logic", "scalar", 256),
    kernel("game_sort", "game-data", "logic", "scalar", 32),
    kernel("game_copy", "game-data", "logic", "scalar", 128),
    kernel("game_list", "game-data", "logic", "scalar", 256),
    kernel("game_decimal", "game-data", "logic", "scalar", 256),
    kernel("boundary_actors", "boundaries", "boundary", "scalar", 256),
    kernel("boundary_blend", "boundaries", "boundary", "scalar", 512),
    kernel("boundary_results", "boundaries", "boundary", "scalar", 512),
    *(kernel(value.name, value.category, value.unit, "scalar", value.rounds, value.requires)
      for value in BREADTH_KERNELS),
)

# Every category belongs to one group, and no reported score mixes groups:
# 64-bit integer work favors a compiler that keeps u64 values in 64-bit
# registers, which o32 GCC splits into register pairs and libgcc calls.
GROUPS: Mapping[str, str] = {
    "game": "game-shaped (32-bit, narrow, f32)",
    "int64": "64-bit integer",
    "f64": "f64 floating",
    "boundary": "private call boundaries (32-bit)",
    "breadth": "additional workloads",
}
CATEGORY_GROUPS: Mapping[str, str] = {
    "integer": "int64",
    "bitwise": "int64",
    "calls": "int64",
    "reduction": "int64",
    "streaming": "int64",
    "memory-dependency": "int64",
    "indirect": "int64",
    "pointer-chasing": "int64",
    "branching": "int64",
    "selection": "int64",
    "search": "int64",
    "fp-throughput": "f64",
    "fp-dependency": "f64",
    "game-integer": "game",
    "game-floating": "game",
    "game-math": "game",
    "game-objects": "game",
    "game-logic": "game",
    "game-data": "game",
    "boundaries": "boundary",
    **dict.fromkeys((value.category for value in BREADTH_KERNELS), "breadth"),
}


def grouped_categories(kernels: Sequence[Kernel]) -> dict[str, tuple[str, ...]]:
    """Return each group's categories among `kernels`, in report order."""

    categories = tuple(dict.fromkeys(value.category for value in kernels))
    return {
        group: members
        for group in GROUPS
        if (members := tuple(c for c in categories if CATEGORY_GROUPS[c] == group))
    }


def supported(value: Kernel, target: Target) -> bool:
    """Return whether native Cross compiles a kernel for a target."""

    return set(value.requires) <= target.cross_features


def available(value: Kernel, compiler: str, target: Target) -> bool:
    """Return whether a peer pipeline compiles this kernel's source unit."""

    return value.unit not in target.pipeline_unit_gaps.get(compiler, frozenset())


def exclusion_flags(target: Target) -> tuple[str, ...]:
    """Return the macros that omit kernels a target cannot compile."""

    required = {name for value in KERNELS for name in value.requires}
    return tuple(
        f"-DBENCHMARK_WITHOUT_{name.upper()}"
        for name in sorted(required - target.cross_features)
    )


def pipeline_kernels(
    kernels: Sequence[Kernel], compiler: str, target: Target
) -> tuple[Kernel, ...]:
    """Return the selected kernels that a pipeline compiles."""

    return tuple(value for value in kernels if available(value, compiler, target))


def resolve_tool(value: str, description: str) -> Path:
    """Resolve an explicit executable path or a PATH command."""

    supplied = Path(value).expanduser()
    if supplied.is_absolute() or supplied.parent != Path("."):
        candidate = Path(os.path.abspath(supplied.expanduser()))
        if candidate.is_file():
            return candidate
    found = shutil.which(value)
    if found is None:
        raise BenchmarkError(f"cannot find {description}: {value}")
    # Keep the invoked name: multi-call tools such as lld and clang
    # dispatch on it, so a resolved symlink would change their mode.
    return Path(os.path.abspath(found))


def resolve_existing_file(value: Path | str, description: str) -> Path:
    """Resolve a non-executable support file."""

    candidate = Path(value).expanduser().resolve()
    if not candidate.is_file():
        raise BenchmarkError(f"cannot find {description}: {value}")
    return candidate


def discover_hotblocks_plugin(qemu: Path) -> Path | None:
    """Find QEMU's contributed hotblocks plugin beside a resolved emulator."""

    names = (
        "libhotblocks.dll" if sys.platform == "win32" else "libhotblocks.so",
        "hotblocks.dll" if sys.platform == "win32" else "hotblocks.so",
    )
    roots = (qemu.parent.parent / "lib", qemu.parent.parent / "lib64")
    for root in roots:
        for relative in (
            Path("qemu/plugins/contrib"),
            Path("qemu/plugins"),
        ):
            for name in names:
                candidate = root / relative / name
                if candidate.is_file():
                    return candidate.resolve()
    return None


def parse_levels(target: Target, value: str) -> tuple[str, ...]:
    """Parse stable, duplicate-free optimization preset names."""

    levels = [item.strip().removeprefix("-") for item in value.split(",")]
    levels = [level for level in levels if level]
    if not levels:
        raise BenchmarkError("at least one optimization level is required")
    unknown = [level for level in levels if level not in target.levels]
    if unknown:
        *others, last = target.levels
        accepted = f"{', '.join(others)} and {last}" if others else last
        raise BenchmarkError(
            f"{target.label} benchmark currently accepts {accepted} only: "
            + ", ".join(unknown)
        )
    return tuple(dict.fromkeys(levels))


def parse_kernels(value: str) -> tuple[Kernel, ...]:
    """Parse a stable, duplicate-free subset of benchmark kernels."""

    names = [item.strip() for item in value.split(",")]
    if not value.strip() or any(not item for item in names):
        raise BenchmarkError("--kernels requires a non-empty comma-separated list")
    by_name = {item.name: item for item in KERNELS}
    unknown = [name for name in names if name not in by_name]
    if unknown:
        raise BenchmarkError(
            "unknown kernel(s): " + ", ".join(dict.fromkeys(unknown))
        )
    return tuple(dict.fromkeys(by_name[name] for name in names))


def render_template(template: str, replacements: Mapping[str, str]) -> str:
    """Render the benchmark's deliberately small placeholder language."""

    rendered = template
    for name, replacement in replacements.items():
        rendered = rendered.replace(f"@{name}@", replacement)
    unresolved = sorted(set(re.findall(r"@[A-Z_]+@", rendered)))
    if unresolved:
        raise BenchmarkError(f"unresolved template fields: {', '.join(unresolved)}")
    return rendered


def write_rendered(
    template_path: Path,
    destination: Path,
    replacements: Mapping[str, str],
) -> None:
    """Render one UTF-8 template into the generated-output tree."""

    destination.write_text(
        render_template(template_path.read_text(encoding="utf-8"), replacements),
        encoding="utf-8",
        newline="\n",
    )


async def run_command(
    command: Sequence[str | Path],
    *,
    timeout: int | None = None,
    check: bool = True,
) -> CommandResult:
    """Execute one tool with captured UTF-8 diagnostics."""

    normalized = tuple(str(item) for item in command)
    try:
        completed: subprocess.CompletedProcess[str] = await asyncio.to_thread(
            subprocess.run,
            normalized,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=timeout,
            check=False,
        )
    except subprocess.TimeoutExpired as error:
        raise BenchmarkError(
            f"command timed out after {timeout}s: {' '.join(normalized)}"
        ) from error
    except OSError as error:
        raise BenchmarkError(
            f"cannot execute {' '.join(normalized)}: {error}"
        ) from error
    result = CommandResult(
        normalized,
        completed.returncode,
        completed.stdout,
        completed.stderr,
    )
    if check and result.returncode != 0:
        raise BenchmarkError(
            f"command failed ({result.returncode}): {' '.join(normalized)}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    return result


def parse_size_sections(output: str) -> tuple[int, int]:
    """Return executable text and linked load-image bytes from llvm-size."""

    text = 0
    load = 0
    load_prefixes = (".text", ".rodata", ".data", ".sdata", ".lit4", ".lit8")
    for line in output.splitlines():
        fields = line.split()
        if len(fields) < 2 or not fields[0].startswith("."):
            continue
        try:
            size = int(fields[1], 0)
        except ValueError as error:
            raise BenchmarkError(f"invalid llvm-size row: {line}") from error
        if fields[0].startswith(".text"):
            text += size
        if fields[0].startswith(load_prefixes):
            load += size
    if text == 0:
        raise BenchmarkError("llvm-size output contains no executable text")
    return text, load


def parse_nm_symbols(output: str, symbol_type: str | None = None) -> frozenset[str]:
    """Parse symbol names from LLVM nm's portable POSIX output."""

    symbols: set[str] = set()
    for line in output.splitlines():
        fields = line.split()
        if len(fields) < 2 or fields[0].endswith(":"):
            continue
        if symbol_type is None or fields[1] == symbol_type:
            symbols.add(fields[0])
    return frozenset(symbols)


def parse_nm_function_sizes(output: str, prefix: str = "bench_") -> dict[str, int]:
    """Parse decimal POSIX nm sizes for externally visible benchmark code."""

    sizes: dict[str, int] = {}
    for line in output.splitlines():
        fields = line.split()
        if len(fields) < 4 or not fields[0].startswith(prefix):
            continue
        if fields[1].upper() != "T":
            continue
        try:
            size = int(fields[3], 10)
        except ValueError as error:
            raise BenchmarkError(f"invalid llvm-nm size row: {line}") from error
        name = fields[0].removeprefix(prefix)
        if size <= 0 or name in sizes:
            raise BenchmarkError(f"invalid or duplicate function size row: {line}")
        sizes[name] = size
    return sizes


def parse_hotblocks(output: str, address_mask: int) -> tuple[HotBlock, ...]:
    """Parse QEMU's hotblocks plugin table with PCs in ELF address width."""

    lines = output.splitlines()
    start = next(
        (
            index
            for index, line in enumerate(lines)
            if "".join(line.lower().split()) == "pc,tcount,icount,ecount"
        ),
        None,
    )
    if start is None:
        raise BenchmarkError("QEMU hotblocks output contains no CSV header")
    reader = csv.DictReader(
        io.StringIO("\n".join(lines[start:])), skipinitialspace=True
    )
    blocks: dict[tuple[int, int], HotBlock] = {}
    try:
        for row in reader:
            pc = int(row["pc"], 0) & address_mask
            translation_count = int(row["tcount"], 0)
            instruction_count = int(row["icount"], 0)
            execution_count = int(row["ecount"], 0)
            if translation_count <= 0 or instruction_count <= 0 or execution_count < 0:
                raise ValueError
            if execution_count == 0:
                continue
            key = (pc, instruction_count)
            previous = blocks.get(key)
            blocks[key] = HotBlock(
                pc,
                instruction_count,
                execution_count
                + (previous.execution_count if previous is not None else 0),
            )
    except (KeyError, TypeError, ValueError) as error:
        raise BenchmarkError("QEMU hotblocks output contains an invalid row") from error
    if not blocks:
        raise BenchmarkError("QEMU hotblocks output contains no executed blocks")
    return tuple(
        sorted(blocks.values(), key=lambda value: (value.pc, value.instruction_count))
    )


def parse_link_map_code_ranges(
    output: str, included_origins: Sequence[str], address_mask: int
) -> tuple[CodeRange, ...]:
    """Extract linked text ranges whose map origin belongs to candidate code."""

    tokens = tuple(
        value.replace("\\", "/").lower() for value in included_origins if value
    )
    if not tokens:
        raise BenchmarkError("candidate code-range selection has no origins")
    direct = re.compile(
        r"^\s+\.text(?:\.[^\s]+)?\s+0x([0-9a-fA-F]+)\s+" r"0x([0-9a-fA-F]+)\s+(.+?)\s*$"
    )
    continuation = re.compile(r"^\s+0x([0-9a-fA-F]+)\s+0x([0-9a-fA-F]+)\s+(.+?)\s*$")
    pending_text = False
    ranges: list[CodeRange] = []
    for line in output.splitlines():
        match = direct.match(line)
        if match is None and pending_text:
            match = continuation.match(line)
        pending_text = bool(re.match(r"^\s+\.text(?:\.[^\s]+)?\s*$", line))
        if match is None:
            continue
        pending_text = False
        start = int(match.group(1), 16) & address_mask
        size = int(match.group(2), 16)
        origin = match.group(3).strip()
        normalized = origin.replace("\\", "/").lower()
        if start == 0 or size == 0 or not any(token in normalized for token in tokens):
            continue
        ranges.append(CodeRange(start, start + size, origin))
    ranges.sort(key=lambda value: (value.start, value.end))
    if not ranges:
        raise BenchmarkError("link map contains no candidate executable ranges")
    for previous, current in zip(ranges, ranges[1:]):
        if current.start < previous.end:
            raise BenchmarkError(
                "candidate executable ranges overlap: "
                f"{previous.origin} and {current.origin}"
            )
    return tuple(ranges)


def parse_disassembly(output: str, address_mask: int) -> dict[int, str]:
    """Recover one textual instruction for each linked address."""

    instructions: dict[int, str] = {}
    pattern = re.compile(r"^\s*([0-9a-fA-F]+):\s+(.+?)\s*$")
    for line in output.splitlines():
        match = pattern.match(line)
        if match is None:
            continue
        address = int(match.group(1), 16) & address_mask
        instruction = re.sub(r"\s+<[^>]+>\s*$", "", match.group(2)).strip()
        if not instruction or instruction == "..." or address in instructions:
            raise BenchmarkError(f"invalid or duplicate disassembly row: {line}")
        instructions[address] = instruction
    if not instructions:
        raise BenchmarkError("llvm-objdump emitted no instructions")
    return instructions


def select_candidate_blocks(
    blocks: Sequence[HotBlock],
    ranges: Sequence[CodeRange],
    disassembly: Mapping[int, str],
    instruction_bytes: int,
) -> tuple[tuple[HotBlock, tuple[str, ...]], ...]:
    """Select complete executed TBs that lie in candidate or runtime code."""

    selected: list[tuple[HotBlock, tuple[str, ...]]] = []
    for block in blocks:
        owner = next(
            (value for value in ranges if value.start <= block.pc < value.end),
            None,
        )
        if owner is None:
            continue
        end = block.pc + block.instruction_count * instruction_bytes
        if end > owner.end:
            raise BenchmarkError(
                f"QEMU block 0x{block.pc:08x} crosses candidate range "
                f"{owner.origin}"
            )
        body: list[str] = []
        for address in range(block.pc, end, instruction_bytes):
            instruction = disassembly.get(address)
            if instruction is None:
                raise BenchmarkError(
                    f"disassembly omits executed instruction 0x{address:08x}"
                )
            body.append(instruction)
        selected.append((block, tuple(body)))
    if not selected:
        raise BenchmarkError("QEMU executed no candidate code blocks")
    return tuple(selected)


def render_mca_source(
    blocks: Sequence[tuple[HotBlock, Sequence[str]]],
    target: Target,
) -> tuple[str, dict[str, int]]:
    """Render executed blocks as independent named LLVM-MCA regions."""

    rendered = list(target.mca_prologue)
    counts: dict[str, int] = {}
    for index, (block, instructions) in enumerate(blocks):
        name = f"tb_{index}"
        label = f".Lmca_target_{index}"
        counts[name] = block.instruction_count
        if len(instructions) != block.instruction_count:
            raise BenchmarkError(f"{name} instruction count disagrees with QEMU")
        rendered.append(f"# LLVM-MCA-BEGIN {name}")
        for instruction in instructions:
            rendered.append(f"        {target.mca_instruction(instruction, label)}")
        rendered.append(f"{label}:")
        rendered.append("# LLVM-MCA-END")
    return "\n".join(rendered) + "\n", counts


def parse_mca_costs(
    output: str, expected_counts: Mapping[str, int], iterations: int
) -> dict[str, McaBlockCost]:
    """Validate LLVM-MCA JSON and recover per-block repeated costs."""

    try:
        document = json.loads(output)
        regions = document["CodeRegions"]
    except (json.JSONDecodeError, KeyError, TypeError) as error:
        raise BenchmarkError("llvm-mca emitted invalid JSON") from error
    costs: dict[str, McaBlockCost] = {}
    try:
        for region in regions:
            name = str(region["Name"])
            summary = region["SummaryView"]
            region_iterations = int(summary["Iterations"])
            total_instructions = int(summary["Instructions"])
            total_cycles = float(summary["TotalCycles"])
            throughput = float(summary["BlockRThroughput"])
            if name not in expected_counts or name in costs:
                raise ValueError
            count = expected_counts[name]
            if (
                region_iterations != iterations
                or total_instructions != count * iterations
                or total_cycles <= 0.0
                or throughput <= 0.0
            ):
                raise ValueError
            costs[name] = McaBlockCost(
                name,
                count,
                total_cycles / iterations,
                throughput,
            )
    except (KeyError, TypeError, ValueError) as error:
        raise BenchmarkError("llvm-mca JSON contains an invalid code region") from error
    if costs.keys() != expected_counts.keys():
        missing = sorted(expected_counts.keys() - costs.keys())
        raise BenchmarkError(f"llvm-mca omitted code regions: {', '.join(missing)}")
    return costs


def parse_print_costs(output: str) -> dict[str, InstructionCost]:
    """Parse `cc --print-costs` rows into per-mnemonic costs."""

    costs: dict[str, InstructionCost] = {}
    for line in output.splitlines():
        fields = line.split()
        if len(fields) < 5 or fields[1] != "latency:" or fields[3] != "issue:":
            continue
        try:
            costs[fields[0]] = InstructionCost(int(fields[2]), int(fields[4]))
        except ValueError as error:
            raise BenchmarkError(f"invalid --print-costs row: {line}") from error
    if not costs:
        raise BenchmarkError("cc --print-costs printed no instruction costs")
    return costs


def model_block_cycles(
    block: HotBlock,
    instructions: Sequence[str],
    costs: Mapping[str, InstructionCost],
    target: Target,
) -> float:
    """Model one execution of a translated block on a single-issue CPU.

    Each instruction starts once the pipeline is free and its sources are
    ready, occupies the pipeline for its issue cost, and makes its results
    ready after its latency. A block that branches to its own start is a
    loop body: it runs three times with registers carried over, and the
    cost is the steady-state difference, so loop-carried latencies count.
    """

    self_loop = any(
        target.branch_target(text) == block.pc for text in instructions[-2:]
    )
    passes = 3 if self_loop else 1
    ready: dict[str, int] = {}
    cycle = 0
    ends: list[int] = []
    for _ in range(passes):
        for text in instructions:
            opcode, sources, results = target.instruction_operands(text)
            cost = costs.get(opcode, InstructionCost(1, 1))
            start = max([cycle, *(ready.get(value, 0) for value in sources)])
            cycle = start + max(1, cost.issue)
            for value in results:
                ready[value] = start + max(1, cost.latency)
        ends.append(cycle)
    if self_loop:
        return (ends[-1] - ends[0]) / (passes - 1)
    return float(ends[0])


def aggregate_pipeline_record(
    compiler: str,
    level: str,
    kernel_value: Kernel,
    blocks: Sequence[tuple[HotBlock, Sequence[str]]],
    costs: Mapping[str, McaBlockCost],
    invocations: int,
    model_costs: Sequence[float] | None,
) -> PipelineRecord:
    """Weight per-TB scheduling costs by one deterministic kernel trace."""

    if invocations <= 0 or not blocks:
        raise BenchmarkError("pipeline aggregation requires executed invocations")
    if model_costs is not None and len(model_costs) != len(blocks):
        raise BenchmarkError("cost-model block count disagrees with QEMU")
    dynamic_total = 0
    modeled_total = 0.0
    throughput_total = 0.0
    model_total = 0.0
    for index, (block, _) in enumerate(blocks):
        cost = costs.get(f"tb_{index}")
        if cost is None or cost.instruction_count != block.instruction_count:
            raise BenchmarkError("pipeline block costs disagree with QEMU")
        dynamic_total += block.instruction_count * block.execution_count
        modeled_total += cost.modeled_cycles * block.execution_count
        throughput_total += cost.throughput_cycles * block.execution_count
        if model_costs is not None:
            model_total += model_costs[index] * block.execution_count
    if dynamic_total <= 0 or dynamic_total % invocations != 0:
        raise BenchmarkError("pipeline trace does not divide into equal invocations")
    dynamic = dynamic_total // invocations
    modeled = modeled_total / invocations
    throughput = throughput_total / invocations
    model = model_total / invocations if model_costs is not None else None
    return PipelineRecord(
        compiler,
        level,
        kernel_value.category,
        kernel_value.name,
        kernel_value.work_units,
        dynamic,
        dynamic / kernel_value.work_units,
        modeled,
        modeled / kernel_value.work_units,
        throughput,
        throughput / kernel_value.work_units,
        model,
        model / kernel_value.work_units if model is not None else None,
        len(blocks),
    )


async def measure_sections(config: Configuration, path: Path) -> tuple[int, int]:
    """Measure executable text and load-image sections in an object or ELF."""

    sized = await run_command((config.tools.llvm_size, "--format=sysv", path))
    return parse_size_sections(sized.stdout)


def declaration(prefix: str, value: Kernel) -> str:
    """Return the freestanding runner declaration for one kernel kind."""

    signatures = {
        "scalar": "u64, uptr",
        "memory": "const u64 *, uptr, uptr",
        "transform": "const u64 *, u64 *, uptr, uptr",
        "gather": "const u64 *, const u64 *, uptr, uptr",
        "search": "const u64 *, uptr, u64, uptr",
        "floating": "const double *, uptr, uptr",
        "floating_pair": "const double *, const double *, uptr, uptr",
    }
    result = "double" if value.kind.startswith("floating") else "u64"
    return f"extern {result} {prefix}{value.name}({signatures[value.kind]});"


def invocation(prefix: str, value: Kernel) -> str:
    """Return a fixed-work runner call for one kernel."""

    if value.kind == "scalar":
        return f"{prefix}{value.name}(0x123456789abcdef0ull, {value.work_units}u)"
    if value.kind == "memory":
        return f"{prefix}{value.name}(data_values, 64u, {value.work_units // 64}u)"
    if value.kind == "transform":
        return (
            f"{prefix}{value.name}(data_values, destination_values, 64u, "
            f"{value.work_units // 64}u)"
        )
    if value.kind == "gather":
        return (
            f"{prefix}{value.name}(data_values, index_values, 64u, "
            f"{value.work_units // 64}u)"
        )
    if value.kind == "search":
        return (
            f"{prefix}{value.name}(ordered_values, 64u, "
            f"0x123456789abcdef0ull, {value.work_units}u)"
        )
    if value.kind == "floating":
        return f"{prefix}{value.name}(floating_left, 64u, {value.work_units // 64}u)"
    if value.kind == "floating_pair":
        return (
            f"{prefix}{value.name}(floating_left, floating_right, 64u, "
            f"{value.work_units // 64}u)"
        )
    raise BenchmarkError(f"unknown kernel kind: {value.kind}")


def runner_fragments(
    prefix: str, kernels: Sequence[Kernel] = KERNELS
) -> tuple[str, str, str]:
    """Generate declarations, checksum wrappers, and measurement calls."""

    declarations = [declaration(prefix, value) for value in kernels]
    wrappers: list[str] = []
    runs: list[str] = []
    for value in kernels:
        call = invocation(prefix, value)
        if value.kind.startswith("floating"):
            body = f"FloatingBits result; result.value = {call}; return result.bits;"
        else:
            body = f"return {call};"
        wrappers.append(f"static u64 invoke_{value.name}(void) {{ {body} }}")
        runs.append(
            f'    if (measure("{value.name}", invoke_{value.name}) != 0) return 1;'
        )
    return "\n".join(declarations), "\n".join(wrappers), "\n".join(runs)


async def inspect_object(
    config: Configuration, compiler: str, level: str, unit: str, path: Path
) -> BuildRecord:
    """Validate runtime dependencies and record code/load/object sizes."""

    undefined = await run_command(
        (config.tools.llvm_nm, "--undefined-only", "--format=posix", path)
    )
    symbols = parse_nm_symbols(undefined.stdout, "U")
    if symbols and compiler == "cross":
        raise BenchmarkError(
            f"{path.name} violates Cross's standalone contract: "
            + ", ".join(sorted(symbols))
        )
    unknown = symbols - config.libgcc_symbols - {"memcpy"}
    if unknown:
        raise BenchmarkError(
            f"{path.name} has unresolved runtime symbols: "
            + ", ".join(sorted(unknown))
        )
    text_bytes, load_bytes = await measure_sections(config, path)
    defined = await run_command(
        (
            config.tools.llvm_nm,
            "--defined-only",
            "--format=posix",
            "--print-size",
            "--radix=d",
            path,
        )
    )
    unit_sizes = parse_nm_function_sizes(defined.stdout)
    expected = {
        value.name
        for value in KERNELS
        if value.unit == unit
        and supported(value, config.target)
        and available(value, compiler, config.target)
    }
    if unit_sizes.keys() != expected:
        missing = sorted(expected - unit_sizes.keys())
        unexpected = sorted(unit_sizes.keys() - expected)
        raise BenchmarkError(
            f"{path.name} function-size symbols disagree with {unit}: "
            f"missing={missing}, unexpected={unexpected}"
        )
    selected = {
        value.name
        for value in pipeline_kernels(config.kernels, compiler, config.target)
        if value.unit == unit
    }
    kernel_sizes = {
        name: size for name, size in unit_sizes.items() if name in selected
    }
    disassembly = await run_command(
        (config.tools.llvm_objdump, "--disassemble", "--no-show-raw-insn", path)
    )
    path.with_suffix(".disasm").write_text(
        disassembly.stdout, encoding="utf-8", newline="\n"
    )
    return BuildRecord(
        compiler,
        level,
        unit,
        path,
        text_bytes,
        load_bytes,
        path.stat().st_size,
        tuple(sorted(kernel_sizes.items())),
        tuple(sorted(symbols)),
    )


async def build_unit(
    config: Configuration, compiler: str, level: str, unit: str
) -> BuildRecord:
    """Build one equivalent source unit through a selected pipeline."""

    target = config.target
    stem = f"{compiler}-{level}-{unit}"
    object_path = config.output_dir / f"{stem}.o"
    prefix = "bench_"
    exclusions = exclusion_flags(target)
    if compiler in {"cross", "gcc-gimple", "gcc-rtl", "llc"}:
        source = config.output_dir / f"{stem}.x"
        write_rendered(
            config.kernel_dir / f"{unit}.x.in",
            source,
            {"ABI": target.abi, "PREFIX": prefix},
        )
    else:
        source = config.output_dir / f"{stem}.c"
        write_rendered(config.kernel_dir / f"{unit}.c.in", source, {"PREFIX": prefix})

    if compiler == "cross":
        await run_command(
            (
                config.tools.cross_cc,
                "-c",
                *target.cross_flags(level),
                *config.cross_extra_flags,
                *exclusions,
                source,
                "-o",
                object_path,
            )
        )
    elif compiler in {"gcc-gimple", "gcc-rtl"}:
        gimple = config.output_dir / f"{stem}.gimple.c"
        emit = "-emit-gimple=rtl" if compiler == "gcc-rtl" else "-emit-gimple"
        await run_command(
            (
                config.tools.cross_cc,
                emit,
                *target.cross_flags(level),
                *config.cross_extra_flags,
                *exclusions,
                source,
                "-o",
                gimple,
            )
        )
        tree_dump = config.output_dir / f"{stem}.optimized.gimple"
        rtl_dump = config.output_dir / f"{stem}.final.rtl"
        await run_command(
            (
                config.tools.gcc,
                "-c",
                "-fgimple",
                *target.gcc_flags(level),
                *config.gcc_extra_flags,
                f"-fdump-tree-optimized={tree_dump}",
                f"-fdump-rtl-final={rtl_dump}",
                gimple,
                "-o",
                object_path,
            )
        )
    elif compiler == "gcc":
        tree_dump = config.output_dir / f"{stem}.optimized.gimple"
        rtl_dump = config.output_dir / f"{stem}.final.rtl"
        await run_command(
            (
                config.tools.gcc,
                "-std=c11",
                "-c",
                *target.gcc_flags(level),
                *config.gcc_extra_flags,
                *exclusions,
                f"-fdump-tree-optimized={tree_dump}",
                f"-fdump-rtl-final={rtl_dump}",
                source,
                "-o",
                object_path,
            )
        )
    elif compiler == "clang":
        await run_command(
            (
                config.tools.clang,
                "-std=c11",
                "-c",
                *target.clang_flags(level),
                *exclusions,
                source,
                "-o",
                object_path,
            )
        )
    elif compiler == "llc":
        input_ir = config.output_dir / f"{stem}.ll"
        optimized_ir = config.output_dir / f"{stem}.opt.ll"
        await run_command(
            (
                config.tools.cross_cc,
                "-emit-llvm",
                *target.cross_flags(level),
                *config.cross_extra_flags,
                *exclusions,
                source,
                "-o",
                input_ir,
            )
        )
        await run_command(
            (
                config.tools.opt,
                f"-{level}",
                input_ir,
                "-S",
                "-o",
                optimized_ir,
            )
        )
        llc_level = "O3" if level == "O3" else "O2"
        await run_command(
            (
                config.tools.llc,
                f"-{llc_level}",
                *target.llc_flags(),
                "-filetype=obj",
                optimized_ir,
                "-o",
                object_path,
            )
        )
    else:
        raise BenchmarkError(f"unknown compiler pipeline: {compiler}")
    return await inspect_object(config, compiler, level, unit, object_path)


def first_diagnostic(result: CommandResult) -> str:
    """Return one concise line describing a failed optional probe."""

    def stable(line: str) -> str:
        return re.sub(r"0x[0-9a-fA-F]+", "<node>", line.strip())

    lines = tuple(result.stderr.splitlines()) + tuple(result.stdout.splitlines())
    priorities = ("LLVM ERROR", "Cannot select", "not supported", "error:")
    for marker in priorities:
        for line in lines:
            stripped = line.strip()
            if marker.lower() in stripped.lower():
                return stable(stripped)
    for line in lines:
        stripped = line.strip()
        if stripped:
            return stable(stripped)
    return f"exit status {result.returncode}"


async def probe_llc(config: Configuration) -> tuple[bool, str]:
    """Probe the complete representative Cross-LLVM path."""

    target = config.target
    source = config.output_dir / "llc-probe.x"
    input_ir = config.output_dir / "llc-probe.ll"
    optimized_ir = config.output_dir / "llc-probe.opt.ll"
    output = config.output_dir / "llc-probe.o"
    write_rendered(
        config.kernel_dir / "scalar.x.in",
        source,
        {"ABI": target.abi, "PREFIX": "probe_"},
    )
    commands: tuple[tuple[str | Path, ...], ...] = (
        (
            config.tools.cross_cc,
            "-emit-llvm",
            *target.cross_flags("O3"),
            *config.cross_extra_flags,
            source,
            "-o",
            input_ir,
        ),
        (
            config.tools.opt,
            "-O3",
            input_ir,
            "-S",
            "-o",
            optimized_ir,
        ),
        (
            config.tools.llc,
            "-O3",
            *target.llc_flags(),
            "-filetype=obj",
            optimized_ir,
            "-o",
            output,
        ),
    )
    for command in commands:
        result = await run_command(command, check=False)
        if result.returncode != 0:
            return False, first_diagnostic(result)
    return True, f"representative u64 {target.isa} lowering succeeded"


async def probe_clang(config: Configuration) -> tuple[bool, str]:
    """Probe direct Clang lowering of a representative full-width C unit."""

    source = config.output_dir / "clang-probe.c"
    output = config.output_dir / "clang-probe.o"
    write_rendered(
        config.kernel_dir / "scalar.c.in",
        source,
        {"PREFIX": "probe_"},
    )
    result = await run_command(
        (
            config.tools.clang,
            "-std=c11",
            "-c",
            *config.target.clang_flags("O3"),
            source,
            "-o",
            output,
        ),
        check=False,
    )
    if result.returncode != 0:
        return False, first_diagnostic(result)
    return True, f"representative u64 {config.target.isa} lowering succeeded"


async def probe_unsupported(config: Configuration) -> dict[str, str]:
    """Compile each unit with unsupported kernels whole with native Cross.

    The diagnostic shows why the kernels are omitted; a unit that compiles
    means the target's `cross_features` are out of date.
    """

    messages: dict[str, str] = {}
    for unit in dict.fromkeys(value.unit for value in config.unsupported):
        source = config.output_dir / f"unsupported-probe-{unit}.x"
        write_rendered(
            config.kernel_dir / f"{unit}.x.in",
            source,
            {"ABI": config.target.abi, "PREFIX": "probe_"},
        )
        result = await run_command(
            (
                config.tools.cross_cc,
                "-c",
                *config.target.cross_flags(config.levels[0]),
                *config.cross_extra_flags,
                source,
                "-o",
                source.with_suffix(".o"),
            ),
            check=False,
        )
        messages[unit] = (
            first_diagnostic(result).replace(f"{source.parent}{os.sep}", "")
            if result.returncode != 0
            else "compiled; the target's Cross features are out of date"
        )
    return messages


def runner_replacements(
    config: Configuration, kernels: Sequence[Kernel], samples: int
) -> dict[str, str]:
    """Return the shared runner's fields for some kernels."""

    declarations, wrappers, runs = runner_fragments("bench_", kernels)
    return {
        "DECLARATIONS": declarations,
        "WRAPPERS": wrappers,
        "RUNS": runs,
        "SAMPLES": str(samples),
        **config.target.runner_fields,
    }


async def build_runner(
    config: Configuration, kernels: Sequence[Kernel], name: str = "runner"
) -> tuple[Path, Path]:
    """Build the benchmark runner of some kernels and the target's startup."""

    source = config.output_dir / f"{name}.c"
    runner_object = config.output_dir / f"{name}.o"
    startup_object = config.output_dir / "startup.o"
    write_rendered(
        RUNNER_TEMPLATE,
        source,
        runner_replacements(config, kernels, config.samples),
    )
    await run_command(
        (
            config.tools.gcc,
            "-std=c11",
            "-c",
            *config.target.gcc_flags("O2"),
            source,
            "-o",
            runner_object,
        )
    )
    await config.target.assemble_startup(config, startup_object)
    return runner_object, startup_object


async def build_pipeline_runners(config: Configuration) -> dict[str, Path]:
    """Build one two-invocation trace harness for each isolated kernel."""

    runners: dict[str, Path] = {}
    for value in config.kernels:
        source = config.output_dir / f"pipeline-runner-{value.name}.c"
        runner_object = config.output_dir / f"pipeline-runner-{value.name}.o"
        write_rendered(
            RUNNER_TEMPLATE, source, runner_replacements(config, (value,), 1)
        )
        await run_command(
            (
                config.tools.gcc,
                "-std=c11",
                "-c",
                *config.target.gcc_flags("O2"),
                source,
                "-o",
                runner_object,
            )
        )
        runners[value.name] = runner_object
    return runners


def parse_runtime_output(
    output: str,
    compiler: str,
    level: str,
    samples: int,
    kernels: Sequence[Kernel] = KERNELS,
) -> list[RuntimeRecord]:
    """Validate UART CSV and reduce samples to per-kernel medians."""

    header = "kernel,sample,ticks,checksum"
    lines = output.splitlines()
    try:
        start = lines.index(header)
    except ValueError as error:
        raise BenchmarkError("QEMU output contains no benchmark CSV header") from error
    reader = csv.DictReader(io.StringIO("\n".join(lines[start:])))
    grouped: defaultdict[str, list[tuple[int, str]]] = defaultdict(list)
    try:
        for row in reader:
            grouped[row["kernel"]].append(
                (int(row["ticks"], 16), row["checksum"].lower())
            )
    except (KeyError, TypeError, ValueError) as error:
        raise BenchmarkError("QEMU emitted an invalid benchmark CSV row") from error
    expected_names = {value.name for value in kernels}
    if set(grouped) != expected_names:
        missing = sorted(expected_names - set(grouped))
        extra = sorted(set(grouped) - expected_names)
        raise BenchmarkError(
            f"QEMU kernel set mismatch; missing={missing}, extra={extra}"
        )
    result: list[RuntimeRecord] = []
    by_name = {value.name: value for value in kernels}
    for name, measurements in grouped.items():
        if len(measurements) != samples:
            raise BenchmarkError(
                f"{name} emitted {len(measurements)} samples instead of {samples}"
            )
        ticks = [entry[0] for entry in measurements]
        checksums = {entry[1] for entry in measurements}
        if any(value <= 0 for value in ticks) or len(checksums) != 1:
            raise BenchmarkError(f"{name} emitted invalid ticks or unstable checksums")
        descriptor = by_name[name]
        median_ticks = int(statistics.median(ticks))
        result.append(
            RuntimeRecord(
                compiler,
                level,
                descriptor.category,
                name,
                descriptor.work_units,
                median_ticks,
                median_ticks / descriptor.work_units,
                checksums.pop(),
            )
        )
    return sorted(result, key=lambda value: value.kernel)


async def link_image(
    config: Configuration,
    stem: str,
    objects: Sequence[Path],
    support_archives: Sequence[Path],
) -> LinkedImage:
    """Link one bare-metal image and require every symbol to resolve."""

    linked = await config.target.link(config, stem, objects, support_archives)
    undefined = await run_command(
        (config.tools.llvm_nm, "--undefined-only", "--format=posix", linked.elf)
    )
    unresolved = parse_nm_symbols(undefined.stdout, "U")
    if unresolved:
        raise BenchmarkError(
            f"{linked.elf.name} remains unresolved after linking: "
            + ", ".join(sorted(unresolved))
        )
    return linked


def qemu_command(
    config: Configuration,
    image: Path,
    *,
    serial_output: bool,
    hotblocks_log: Path | None = None,
) -> tuple[str | Path, ...]:
    """Build the deterministic emulator command, optionally with hotblocks."""

    plugin: tuple[str | Path, ...] = ()
    if hotblocks_log is not None:
        if config.qemu_hotblocks_plugin is None:
            raise BenchmarkError("QEMU hotblocks plugin was not configured")
        plugin = (
            "-plugin",
            f"{config.qemu_hotblocks_plugin},inline=true,limit=0",
            "-d",
            "plugin",
            "-D",
            hotblocks_log,
        )
    return (
        *config.target.qemu_command(config, image, serial_output),
        "-icount",
        "shift=0,align=off,sleep=off",
        *plugin,
    )


async def peer_runtime(config: Configuration, symbols: Sequence[str]) -> tuple[Path, ...]:
    """Link the peer's required runtime, with memory copies charged to the peer."""

    if not symbols:
        return ()
    if "memcpy" not in symbols:
        return (config.libgcc,)
    copy = config.output_dir / "peer-memcpy.o"
    if not copy.exists():
        await run_command(
            (
                config.tools.gcc,
                *config.target.gcc_flags("O2"),
                "-fno-tree-loop-distribute-patterns",
                "-c",
                MEMCPY_SOURCE,
                "-o",
                copy,
            )
        )
    return (copy, config.libgcc)


async def run_variant(
    config: Configuration,
    compiler: str,
    level: str,
    builds: Sequence[BuildRecord],
    runner_object: Path,
    startup_object: Path,
    harness_size: tuple[int, int],
) -> tuple[list[RuntimeRecord], ImageRecord]:
    """Link and execute one compiler/level bare-metal image."""

    stem = f"{compiler}-{level}"
    runtime_symbols = tuple(
        sorted({symbol for build in builds for symbol in build.runtime_symbols})
    )
    support = await peer_runtime(config, runtime_symbols)
    linked = await link_image(
        config,
        stem,
        (startup_object, runner_object, *(build.object_path for build in builds)),
        support,
    )
    linked_text, linked_load = await measure_sections(config, linked.elf)
    unit_text = sum(build.text_bytes for build in builds)
    unit_load = sum(build.load_bytes for build in builds)
    benchmark_text = linked_text - harness_size[0]
    benchmark_load = linked_load - harness_size[1]
    support_text = benchmark_text - unit_text
    support_load = benchmark_load - unit_load
    # The linker can merge input constants or relax instructions. The
    # difference from the sum of input sections is a signed adjustment.
    if min(benchmark_text, benchmark_load) < 0:
        raise BenchmarkError(
            f"{linked.elf.name} has inconsistent linked-size accounting: "
            f"benchmark=({benchmark_text}, {benchmark_load}), "
            f"support=({support_text}, {support_load})"
        )
    image_record = ImageRecord(
        compiler,
        level,
        linked.elf,
        linked_text,
        linked_load,
        benchmark_text,
        benchmark_load,
        support_text,
        support_load,
        runtime_symbols,
    )
    executed = await run_command(
        qemu_command(config, linked.boot, serial_output=True),
        timeout=config.timeout_seconds,
        check=False,
    )
    (config.output_dir / f"{stem}.uart.csv").write_text(
        executed.stdout, encoding="utf-8", newline="\n"
    )
    if executed.returncode != 0:
        raise BenchmarkError(
            f"QEMU returned {executed.returncode} for {compiler}/{level}\n"
            f"stdout:\n{executed.stdout}\nstderr:\n{executed.stderr}"
        )
    return (
        parse_runtime_output(
            executed.stdout,
            compiler,
            level,
            config.samples,
            pipeline_kernels(config.kernels, compiler, config.target),
        ),
        image_record,
    )


async def measure_pipeline_kernel(
    config: Configuration,
    compiler: str,
    level: str,
    kernel_value: Kernel,
    build: BuildRecord,
    runner_object: Path,
    startup_object: Path,
) -> PipelineRecord:
    """Trace one kernel and weight LLVM-MCA scheduling costs by its path."""

    if config.tools.llvm_mca is None or config.qemu_hotblocks_plugin is None:
        raise BenchmarkError("pipeline timing tools were not configured")
    target = config.target
    stem = f"pipeline-{compiler}-{level}-{kernel_value.name}"
    runtime_symbols = build.runtime_symbols
    support = await peer_runtime(config, runtime_symbols)
    linked = await link_image(
        config,
        stem,
        (startup_object, runner_object, build.object_path),
        support,
    )
    hotblocks_log = config.output_dir / f"{stem}.hotblocks.csv"
    hotblocks_log.unlink(missing_ok=True)
    executed = await run_command(
        qemu_command(
            config,
            linked.boot,
            serial_output=False,
            hotblocks_log=hotblocks_log,
        ),
        timeout=config.timeout_seconds,
        check=False,
    )
    if executed.returncode != 0 or not hotblocks_log.is_file():
        raise BenchmarkError(
            f"QEMU hotblocks run failed for {compiler}/{level}/{kernel_value.name}: "
            f"status={executed.returncode}\nstdout:\n{executed.stdout}\n"
            f"stderr:\n{executed.stderr}"
        )
    blocks = parse_hotblocks(
        hotblocks_log.read_text(encoding="utf-8"), target.address_mask
    )
    origins = [str(path.resolve()) for path in (build.object_path, *support)]
    ranges = parse_link_map_code_ranges(
        linked.link_map.read_text(encoding="utf-8", errors="replace"),
        origins,
        target.address_mask,
    )
    disassembled = await run_command(
        (
            config.tools.llvm_objdump,
            "--disassemble",
            "--disassemble-zeroes",
            "--no-show-raw-insn",
            linked.elf,
        )
    )
    (config.output_dir / f"{stem}.pipeline.disasm").write_text(
        disassembled.stdout, encoding="utf-8", newline="\n"
    )
    selected = select_candidate_blocks(
        blocks,
        ranges,
        parse_disassembly(disassembled.stdout, target.address_mask),
        target.instruction_bytes,
    )
    mca_source, expected_counts = render_mca_source(selected, target)
    mca_path = config.output_dir / f"{stem}.mca.s"
    mca_path.write_text(mca_source, encoding="utf-8", newline="\n")
    modeled = await run_command(
        (
            config.tools.llvm_mca,
            f"-mtriple={target.mca_triple}",
            f"-mcpu={target.mca_cpu}",
            f"--iterations={config.mca_iterations}",
            "--json",
            mca_path,
        )
    )
    (config.output_dir / f"{stem}.mca.json").write_text(
        modeled.stdout, encoding="utf-8", newline="\n"
    )
    costs = parse_mca_costs(modeled.stdout, expected_counts, config.mca_iterations)
    model_costs = (
        tuple(
            model_block_cycles(block, instructions, config.instruction_costs, target)
            for block, instructions in selected
        )
        if config.cost_cpu is not None
        else None
    )
    # The runner executes each kernel once to establish the expected checksum
    # and once inside its single measured sample. Candidate and runtime blocks
    # therefore have exactly two deterministic invocations; runner/startup
    # blocks were excluded by their link-map origins.
    return aggregate_pipeline_record(
        compiler,
        level,
        kernel_value,
        selected,
        costs,
        invocations=2,
        model_costs=model_costs,
    )


async def run_pipeline_metrics(
    config: Configuration,
    compilers: Sequence[str],
    builds: Sequence[BuildRecord],
    startup_object: Path,
) -> list[PipelineRecord]:
    """Collect isolated path-weighted pipeline estimates for all variants."""

    runners = await build_pipeline_runners(config)
    indexed = {(build.compiler, build.level, build.unit): build for build in builds}
    records: list[PipelineRecord] = []
    for level in config.levels:
        for compiler in compilers:
            print(f"modeling pipeline {compiler}/{level} ...", flush=True)
            for value in pipeline_kernels(config.kernels, compiler, config.target):
                records.append(
                    await measure_pipeline_kernel(
                        config,
                        compiler,
                        level,
                        value,
                        indexed[(compiler, level, value.unit)],
                        runners[value.name],
                        startup_object,
                    )
                )
    return records


def verify_checksums(records: Sequence[RuntimeRecord]) -> None:
    """Require bit-exact results across compilers, presets, and fixed references."""

    grouped: defaultdict[str, set[str]] = defaultdict(set)
    for record in records:
        grouped[record.kernel].add(record.checksum)
    for kernel in BREADTH_KERNELS:
        if kernel.name in grouped:
            grouped[kernel.name].add(f"{kernel.checksum:016x}")
    mismatched = {name: values for name, values in grouped.items() if len(values) != 1}
    if mismatched:
        details = ", ".join(
            f"{name}={sorted(values)}" for name, values in sorted(mismatched.items())
        )
        raise BenchmarkError(f"compiler results disagree: {details}")


def geometric_mean(values: Iterable[float]) -> float:
    """Return the geometric mean of a non-empty positive sequence."""

    materialized = tuple(values)
    if not materialized or any(value <= 0.0 for value in materialized):
        raise BenchmarkError("geometric mean requires positive values")
    return math.exp(sum(math.log(value) for value in materialized) / len(materialized))


def score(
    records: Sequence[RuntimeRecord | PipelineRecord],
    compiler: str,
    level: str,
    field: str,
    categories: Iterable[str],
) -> float:
    """Return the equal-category-weighted geometric mean of a record field.

    Each category's kernels reduce to their geometric mean first, so a
    category with more kernels does not weigh more.
    """

    wanted = frozenset(categories)
    by_category: defaultdict[str, list[float]] = defaultdict(list)
    for value in records:
        if (
            value.compiler == compiler
            and value.level == level
            and value.category in wanted
        ):
            by_category[value.category].append(float(getattr(value, field)))
    if not by_category:
        raise BenchmarkError(f"no {field} records for {compiler}/{level}")
    return geometric_mean(geometric_mean(values) for values in by_category.values())


def unit_groups(kernels: Sequence[Kernel]) -> dict[str, str]:
    """Return the group of each source unit whose kernels share one group."""

    owners: defaultdict[str, set[str]] = defaultdict(set)
    for value in kernels:
        owners[value.unit].add(CATEGORY_GROUPS[value.category])
    return {
        unit: next(iter(members))
        for unit, members in owners.items()
        if len(members) == 1
    }


def ratio(
    records: Sequence[RuntimeRecord | PipelineRecord],
    compiler: str,
    level: str,
    field: str,
    categories: Iterable[str],
) -> float | None:
    """Return Cross's score divided by a pipeline's, over the kernels both ran.

    None means the pipeline ran none of the categories' kernels.
    """

    wanted = frozenset(categories)
    ran = {
        value.kernel
        for value in records
        if value.compiler == compiler
        and value.level == level
        and value.category in wanted
    }
    if not ran:
        return None
    common = [value for value in records if value.kernel in ran]
    return score(common, "cross", level, field, wanted) / score(
        common, compiler, level, field, wanted
    )


def format_ratio(value: float | None) -> str:
    """Format a `Cross / pipeline` ratio, or `n/a` without common kernels."""

    return "n/a" if value is None else f"{value:.3f}x"


def value_table(
    records: Sequence[PipelineRecord],
    compilers: Sequence[str],
    level: str,
    groups: Mapping[str, Sequence[str]],
    field: str,
    unit: str,
) -> list[str]:
    """Render each pipeline's own group scores of a record field."""

    rows = [
        "| pipeline | "
        + " | ".join(f"{GROUPS[group]} {unit}" for group in groups)
        + " |",
        "|---|" + "---:|" * len(groups),
    ]
    measured = {(value.compiler, value.category) for value in records if value.level == level}
    for compiler in compilers:
        rows.append(
            f"| {compiler} | "
            + " | ".join(
                f"{score(records, compiler, level, field, categories):.4f}"
                if any((compiler, category) in measured for category in categories)
                else "n/a"
                for categories in groups.values()
            )
            + " |"
        )
    return rows


def group_table(
    records: Sequence[RuntimeRecord | PipelineRecord],
    peers: Sequence[str],
    level: str,
    groups: Mapping[str, Sequence[str]],
    kernels: Sequence[Kernel],
    field: str,
    unit: str,
) -> list[str]:
    """Render each group's Cross score and its `Cross / peer` ratios."""

    rows = [
        f"| group | kernels | cross {unit} | "
        + " | ".join(f"Cross / {compiler}" for compiler in peers)
        + " |",
        "|---|---:|---:|" + "---:|" * len(peers),
    ]
    for group, categories in groups.items():
        cross = score(records, "cross", level, field, categories)
        count = sum(value.category in categories for value in kernels)
        rows.append(
            f"| {GROUPS[group]} | {count} | {cross:.4f} | "
            + " | ".join(
                format_ratio(ratio(records, compiler, level, field, categories))
                for compiler in peers
            )
            + " |"
        )
    return rows


def category_table(
    records: Sequence[RuntimeRecord | PipelineRecord],
    compilers: Sequence[str],
    level: str,
    groups: Mapping[str, Sequence[str]],
    field: str,
) -> list[str]:
    """Render `Cross / pipeline` ratios of each category's score."""

    rows = [
        "| category | group | " + " | ".join(compilers) + " |",
        "|---|---|" + "---:|" * len(compilers),
    ]
    for group, categories in groups.items():
        for category in categories:
            rows.append(
                f"| {category} | {group} | "
                + " | ".join(
                    format_ratio(ratio(records, compiler, level, field, (category,)))
                    for compiler in compilers
                )
                + " |"
            )
    return rows


def kernel_table(
    records: Sequence[RuntimeRecord | PipelineRecord],
    compilers: Sequence[str],
    level: str,
    kernels: Sequence[Kernel],
    field: str,
) -> list[str]:
    """Render one row of per-work values for each kernel."""

    values = {
        (value.compiler, value.kernel): float(getattr(value, field))
        for value in records
        if value.level == level
    }
    rows = [
        "| kernel | group | " + " | ".join(compilers) + " | Cross / fastest peer |",
        "|---|---|" + "---:|" * (len(compilers) + 1),
    ]
    for kernel_value in kernels:
        scores = {
            compiler: values.get((compiler, kernel_value.name))
            for compiler in compilers
        }
        best_peer = min(
            (value for compiler, value in scores.items()
             if compiler != "cross" and value is not None),
            default=None,
        )
        comparison = scores["cross"] / best_peer if best_peer is not None else None
        rows.append(
            f"| {kernel_value.name} | {CATEGORY_GROUPS[kernel_value.category]} | "
            + " | ".join(
                "n/a" if scores[name] is None else f"{scores[name]:.4f}"
                for name in compilers
            )
            + f" | {format_ratio(comparison)} |"
        )
    return rows


def write_csv_files(
    config: Configuration,
    builds: Sequence[BuildRecord],
    images: Sequence[ImageRecord],
    runtimes: Sequence[RuntimeRecord],
    pipelines: Sequence[PipelineRecord],
) -> None:
    """Write stable machine-readable build and runtime tables."""

    with (config.output_dir / "build.csv").open(
        "w", newline="", encoding="utf-8"
    ) as file:
        writer = csv.writer(file)
        writer.writerow(
            (
                "compiler",
                "level",
                "unit",
                "text_bytes",
                "load_bytes",
                "object_bytes",
                "runtime_symbols",
            )
        )
        for build in builds:
            writer.writerow(
                (
                    build.compiler,
                    build.level,
                    build.unit,
                    build.text_bytes,
                    build.load_bytes,
                    build.object_bytes,
                    ";".join(build.runtime_symbols),
                )
            )
    with (config.output_dir / "code_size.csv").open(
        "w", newline="", encoding="utf-8"
    ) as file:
        writer = csv.writer(file)
        writer.writerow(
            ("compiler", "level", "category", "kernel", "unit", "function_bytes")
        )
        kernels = {value.name: value for value in config.kernels}
        for build in builds:
            for name, size in build.kernel_sizes:
                value = kernels[name]
                writer.writerow(
                    (
                        build.compiler,
                        build.level,
                        value.category,
                        name,
                        build.unit,
                        size,
                    )
                )
    with (config.output_dir / "image.csv").open(
        "w", newline="", encoding="utf-8"
    ) as file:
        field_names = tuple(ImageRecord.__dataclass_fields__)
        image_writer = csv.DictWriter(file, fieldnames=field_names)
        image_writer.writeheader()
        for image in images:
            row = asdict(image)
            row["elf_path"] = image.elf_path.name
            row["runtime_symbols"] = ";".join(image.runtime_symbols)
            image_writer.writerow(row)
    with (config.output_dir / "runtime.csv").open(
        "w", newline="", encoding="utf-8"
    ) as file:
        writer = csv.writer(file)
        writer.writerow(
            (
                "compiler",
                "level",
                "category",
                "kernel",
                "work_units",
                "median_ticks",
                "ticks_per_unit",
                "checksum",
            )
        )
        for runtime in runtimes:
            writer.writerow(
                (
                    runtime.compiler,
                    runtime.level,
                    runtime.category,
                    runtime.kernel,
                    runtime.work_units,
                    runtime.median_ticks,
                    f"{runtime.ticks_per_unit:.9f}",
                    runtime.checksum,
                )
            )
    pipeline_path = config.output_dir / "pipeline.csv"
    if pipelines:
        pipeline_fields = tuple(
            name
            for name in PipelineRecord.__dataclass_fields__
            if config.cost_cpu is not None or name not in COST_MODEL_FIELDS
        )
        with pipeline_path.open("w", newline="", encoding="utf-8") as file:
            writer = csv.DictWriter(
                file, fieldnames=pipeline_fields, extrasaction="ignore"
            )
            writer.writeheader()
            for record in pipelines:
                writer.writerow(asdict(record))
    else:
        pipeline_path.unlink(missing_ok=True)


def generate_report(
    config: Configuration,
    compilers: Sequence[str],
    builds: Sequence[BuildRecord],
    images: Sequence[ImageRecord],
    runtimes: Sequence[RuntimeRecord],
    pipelines: Sequence[PipelineRecord],
    clang_probe: str,
    llc_probe: str,
    unsupported_probes: Mapping[str, str],
) -> str:
    """Render the human-readable comparison report."""

    target = config.target
    lines = [
        f"# {target.title}",
        "",
        f"Revision: `{config.revision}`  ",
    ]
    if config.cross_extra_flags:
        lines.append(
            "Additional Cross flags: `"
            + " ".join(config.cross_extra_flags)
            + "`  "
        )
    if config.gcc_extra_flags:
        lines.append(
            "Additional GCC flags: `"
            + " ".join(config.gcc_extra_flags)
            + "`  "
        )
    lines.extend((f"Target: {target.description}  ", target.runtime_metric))
    if pipelines:
        cost_model = (
            ", and by an in-order model of the "
            f"`{config.cost_cpu}` cpu entry's `--print-costs`"
            if config.cost_cpu is not None
            else ""
        )
        lines.extend(
            (
                "",
                (
                    "Pipeline metric: isolated QEMU hot-block paths weighted by "
                    f"LLVM-MCA {target.mca_name} TotalCycles/{config.mca_iterations} "
                    f"iterations{cost_model}; lower is better."
                ),
            )
        )
    lines.extend(("", "## Pipelines", ""))
    for compiler in compilers:
        lines.append(f"- `{compiler}`: {target.pipelines[compiler]}.")
    lines.extend(
        (
            f"- Direct Clang probe: {clang_probe}.",
            f"- LLVM `llc` probe: {llc_probe}.",
            "",
        )
    )
    if config.unsupported:
        lines.extend(
            (
                "## Unsupported kernels",
                "",
                f"Native Cross does not compile these kernels for {target.label}, "
                "so every pipeline omits them:",
                "",
                "| kernel | category | unit | requires |",
                "|---|---|---|---|",
            )
        )
        for value in config.unsupported:
            lines.append(
                f"| {value.name} | {value.category} | {value.unit} | "
                f"{', '.join(value.requires)} |"
            )
        lines.append("")
        for unit, message in unsupported_probes.items():
            lines.append(f"- Native Cross on the whole `{unit}` unit: {message}")
        lines.append("")
    groups = grouped_categories(config.kernels)
    owners = unit_groups(config.kernels)
    peers = [compiler for compiler in compilers if compiler != "cross"]
    omitted = {
        compiler: [value for value in config.kernels if not available(value, compiler, config.target)]
        for compiler in compilers
    }
    partial = {
        compiler: {value.unit for value in omitted[compiler]} for compiler in compilers
    }
    if any(omitted.values()):
        lines.extend(
            (
                "## Pipeline omissions",
                "",
                "These pipeline images omit unsupported kernels. Ratios use the "
                "kernels both pipelines ran.",
                "",
            )
        )
        for compiler, values in omitted.items():
            if values:
                lines.append(
                    f"- `{compiler}` omits {', '.join(value.name for value in values)}."
                )
        lines.append("")
    ordered = sorted(
        config.kernels,
        key=lambda value: list(GROUPS).index(CATEGORY_GROUPS[value.category]),
    )
    for level in config.levels:
        lines.extend((f"## {level}", "", "### Runtime by group", ""))
        lines.extend(
            group_table(
                runtimes, peers, level, groups, config.kernels,
                "ticks_per_unit", "ticks/work",
            )
        )
        lines.extend(
            (
                "",
                "A group score is the geometric mean over the group's categories of "
                "each category's geometric-mean ticks per work unit. Ratio cells are "
                "`Cross / pipeline`; `> 1` means native Cross is slower. No score "
                "mixes groups.",
                "",
                "### Text size by group",
                "",
            )
        )
        text_rows = {
            (build.compiler, build.level, build.unit): build.text_bytes
            for build in builds
        }
        lines.append(
            "| group | units | cross bytes | "
            + " | ".join(f"Cross / {compiler}" for compiler in peers)
            + " |"
        )
        lines.append("|---|---|---:|" + "---:|" * len(peers))
        for group in groups:
            units = [unit for unit, owner in owners.items() if owner == group]
            if not units:
                continue
            cells = []
            for compiler in peers:
                complete = [unit for unit in units if unit not in partial[compiler]]
                cells.append(
                    format_ratio(
                        sum(text_rows[("cross", level, unit)] for unit in complete)
                        / sum(text_rows[(compiler, level, unit)] for unit in complete)
                        if complete
                        else None
                    )
                )
            cross_total = sum(text_rows[("cross", level, unit)] for unit in units)
            lines.append(
                f"| {GROUPS[group]} | {', '.join(units)} | {cross_total} | "
                + " | ".join(cells)
                + " |"
            )
        lines.extend(
            (
                "",
                "Cells sum the executable text of the source units whose kernels all "
                "belong to the group, over the units each pipeline compiled with all "
                "their kernels; compiler-runtime helpers that peers call are charged "
                "to the linked image below, not to a unit.",
                "",
                "### Linked image",
                "",
                "| pipeline | text bytes | Cross / row | load bytes |",
                "|---|---:|---:|---:|",
            )
        )
        level_images = {
            value.compiler: value for value in images if value.level == level
        }
        cross_text = level_images["cross"].benchmark_text_bytes
        for compiler in compilers:
            image = level_images[compiler]
            lines.append(
                f"| {compiler} | {image.benchmark_text_bytes} | "
                f"{cross_text / image.benchmark_text_bytes:.3f}x | "
                f"{image.benchmark_load_bytes} |"
            )
        lines.extend(("", "### Runtime support", ""))
        lines.append(
            "| pipeline | referenced compiler-runtime symbols | net link text | net link load |"
        )
        lines.append("|---|---|---:|---:|")
        for compiler in compilers:
            image = level_images[compiler]
            symbols = ", ".join(image.runtime_symbols) or "none"
            lines.append(
                f"| {compiler} | {symbols} | {image.support_text_bytes} | "
                f"{image.support_load_bytes} |"
            )
        lines.extend(("", "### Runtime categories", ""))
        lines.extend(
            category_table(runtimes, compilers, level, groups, "ticks_per_unit")
        )
        lines.extend(("", "Each cell is `Cross ticks / pipeline ticks`.", ""))
        if pipelines:
            lines.extend(("### Path-weighted LLVM-MCA estimate by group", ""))
            lines.extend(
                group_table(
                    pipelines, peers, level, groups, config.kernels,
                    "cycles_per_unit", "cycles/work",
                )
            )
            lines.extend(
                (
                    "",
                    "Modeled cycles use LLVM-MCA dependency/resource simulation "
                    "weighted by QEMU dynamic TB executions. Instructions and "
                    "LLVM-MCA's `BlockRThroughput` resource lower bound per work unit:",
                    "",
                )
            )
            lines.extend(
                value_table(
                    pipelines, compilers, level, groups,
                    "instructions_per_unit", "instructions/work",
                )
            )
            lines.append("")
            lines.extend(
                value_table(
                    pipelines, compilers, level, groups,
                    "throughput_cycles_per_unit", "resource bound/work",
                )
            )
            lines.extend(("", "#### Modeled-cycle categories", ""))
            lines.extend(
                category_table(pipelines, compilers, level, groups, "cycles_per_unit")
            )
            lines.extend(
                (
                    "",
                    "Each cell is `Cross modeled cycles / pipeline modeled cycles`.",
                    "",
                )
            )
            if config.cost_cpu is not None:
                lines.extend(
                    (f"### Path-weighted `{config.cost_cpu}` cost model by group", "")
                )
                lines.extend(
                    group_table(
                        pipelines, peers, level, groups, config.kernels,
                        "cost_model_cycles_per_unit", "cycles/work",
                    )
                )
                lines.extend(
                    (
                        "",
                        "Each executed block runs on a single-issue pipeline: an "
                        "instruction starts when the pipeline is free and its sources "
                        "are ready, holds the pipeline for its issue cost, and makes "
                        "its results ready after its latency. Blocks that branch to "
                        "themselves are priced in steady state. Cache misses and "
                        "cross-block dependencies are not modeled.",
                        "",
                        "#### Cost-model categories",
                        "",
                    )
                )
                lines.extend(
                    category_table(
                        pipelines, compilers, level, groups,
                        "cost_model_cycles_per_unit",
                    )
                )
                lines.append("")
        if level == "O3":
            lines.extend(("### Kernel runtime", ""))
            lines.extend(
                kernel_table(runtimes, compilers, level, ordered, "ticks_per_unit")
            )
            lines.extend(("", "Runtime cells are ticks per declared work unit.", ""))
            if pipelines:
                lines.extend(("### Kernel modeled pipeline cost", ""))
                lines.extend(
                    kernel_table(
                        pipelines, compilers, level, ordered, "cycles_per_unit"
                    )
                )
                lines.extend(
                    ("", "Cells are modeled cycles per declared work unit.", "")
                )
                if config.cost_cpu is not None:
                    lines.extend((f"### Kernel `{config.cost_cpu}` cost model", ""))
                    lines.extend(
                        kernel_table(
                            pipelines, compilers, level, ordered,
                            "cost_model_cycles_per_unit",
                        )
                    )
                    lines.extend(
                        ("", "Cells are modeled cycles per declared work unit.", "")
                    )
        if level == "Oz":
            size_rows = {
                (build.compiler, name): size
                for build in builds
                if build.level == level
                for name, size in build.kernel_sizes
            }
            lines.extend(("### Kernel function size", ""))
            lines.append(
                "| kernel | group | "
                + " | ".join(compilers)
                + " | Cross / smallest peer |"
            )
            lines.append("|---|---|" + "---:|" * (len(compilers) + 1))
            for kernel_value in ordered:
                sizes = {
                    compiler: size_rows.get((compiler, kernel_value.name))
                    for compiler in compilers
                }
                best_peer = min(
                    (sizes[compiler] for compiler in peers if sizes[compiler] is not None),
                    default=None,
                )
                comparison = sizes["cross"] / best_peer if best_peer is not None else None
                lines.append(
                    f"| {kernel_value.name} | "
                    f"{CATEGORY_GROUPS[kernel_value.category]} | "
                    + " | ".join(
                        "n/a" if sizes[name] is None else str(sizes[name])
                        for name in compilers
                    )
                    + f" | {format_ratio(comparison)} |"
                )
            lines.extend(
                (
                    "",
                    "Function-size cells are symbol bytes; whole-image totals above also charge shared runtime support and linker padding.",
                    "",
                )
            )
    lines.extend(
        (
            "## Interpretation limits",
            "",
            "- Native Cross objects must be strictly standalone. Peer runtime references use GCC's target libgcc and the freestanding memcpy when required. They are named and charged to linked benchmark size.",
            "- `net link` is the linked benchmark size minus the measured source-unit sizes. Runtime members and alignment can increase it. Merging and relaxation can decrease it.",
            "- Per-kernel function sizes measure each public symbol. Shared compiler-runtime members cannot be attributed to one function and remain charged only in the whole-image totals.",
            "- A `--kernels` subset still compiles each containing source unit as a whole. Its runtime, pipeline, and per-function rows are filtered, while whole-image totals also include unselected companion functions from those units.",
            "- All images use the same GCC-built runner, startup, linker scripts, data, and checksums.",
            *(f"- {value}" for value in target.report_limits),
            "- Exact generated GIMPLE, optimized-GIMPLE dumps, final RTL dumps, objects, and disassemblies accompany this report.",
            "",
        )
    )
    return "\n".join(lines)


async def tool_versions(tools: Tools) -> dict[str, str]:
    """Capture concise compiler and emulator identities."""

    versions: dict[str, str] = {}
    entries: list[tuple[str, Path]] = [
        ("cross", tools.cross_cc),
        ("gcc", tools.gcc),
        ("clang", tools.clang),
        ("opt", tools.opt),
        ("llc", tools.llc),
        ("target-ld", tools.target_ld),
        ("qemu", tools.qemu),
    ]
    if tools.llvm_mca is not None:
        entries.append(("llvm-mca", tools.llvm_mca))
    for name, executable in entries:
        result = await run_command((executable, "--version"), check=False)
        lines = [line.strip() for line in result.stdout.splitlines() if line.strip()]
        if not lines:
            lines = [
                line.strip() for line in result.stderr.splitlines() if line.strip()
            ]
        versions[name] = lines[0] if lines else f"exit status {result.returncode}"
    return versions


def sha256_file(path: Path) -> str:
    """Return one file's SHA-256 identity."""

    digest = hashlib.sha256()
    with path.open("rb") as file:
        for chunk in iter(lambda: file.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def slugify(value: str, limit: int = 64) -> str:
    """Return a bounded portable directory component."""

    result = re.sub(r"[^a-z0-9]+", "-", value.lower()).strip("-")
    return (result or "unnamed")[:limit].rstrip("-")


async def discover_revision(trunk: Path) -> tuple[str, str]:
    """Return full revision identity and a commit-addressed directory name."""

    git = ("git", "-C", trunk)
    commit = (await run_command((*git, "rev-parse", "HEAD"))).stdout.strip()
    subject = (
        await run_command((*git, "show", "-s", "--format=%s", "HEAD"))
    ).stdout.strip()
    dirty = bool((await run_command((*git, "status", "--porcelain"))).stdout.strip())
    directory = f"{commit[:8]}-{slugify(subject)}" + ("-dirty" if dirty else "")
    return commit + ("-dirty" if dirty else ""), directory


async def discover_libgcc(
    target: Target, gcc: Path, llvm_nm: Path, override: Path | None = None
) -> tuple[Path, frozenset[str]]:
    """Find the selected libgcc and inventory its resolvable symbols."""

    if override is None:
        located = await run_command(
            (gcc, *target.libgcc_flags(), "-print-libgcc-file-name")
        )
        output = located.stdout.strip()
        if not output:
            raise BenchmarkError(f"{target.label} GCC did not report a libgcc path")
        override = Path(output)
    libgcc = override.resolve()
    if not libgcc.is_file():
        raise BenchmarkError(f"{target.label} GCC reported a missing libgcc: {libgcc}")
    inventory = await run_command((llvm_nm, "--defined-only", "--format=posix", libgcc))
    symbols = parse_nm_symbols(inventory.stdout)
    if not symbols:
        raise BenchmarkError(f"libgcc contains no visible definitions: {libgcc}")
    return libgcc, symbols


def default_cross_cc(target_dir: Path) -> str:
    """Return the compiler of the repository's documented `build` tree."""

    suffix = ".exe" if sys.platform == "win32" else ""
    return str(target_dir.parents[1] / "build" / "bin" / f"cc{suffix}")


def parse_arguments(target: Target, argv: Sequence[str]) -> argparse.Namespace:
    """Parse the benchmark command line."""

    parser = argparse.ArgumentParser(description=target.title)
    parser.add_argument("--cross-cc", default=default_cross_cc(target.directory))
    parser.add_argument("--gcc", default=target.default_gcc)
    parser.add_argument("--clang", default="clang")
    parser.add_argument("--opt", default="opt")
    parser.add_argument("--llc", default="llc")
    parser.add_argument("--llvm-mc", default="llvm-mc")
    parser.add_argument("--llvm-size", default="llvm-size")
    parser.add_argument("--llvm-nm", default="llvm-nm")
    parser.add_argument("--llvm-objdump", default="llvm-objdump")
    parser.add_argument("--llvm-mca", default="llvm-mca")
    parser.add_argument("--target-ld")
    parser.add_argument("--libgcc", type=Path, help="target runtime archive override")
    target.add_arguments(parser)
    parser.add_argument("--qemu", default=target.default_qemu)
    parser.add_argument("--pipeline-timing", action="store_true")
    parser.add_argument("--qemu-hotblocks-plugin", type=Path)
    parser.add_argument("--mca-iterations", type=int, default=100)
    if target.default_cost_cpu is not None:
        parser.add_argument(
            "--cost-cpu",
            default=target.default_cost_cpu,
            help="cpu entry whose `cc --print-costs` latencies price the traced paths",
        )
    parser.add_argument("--levels", default=target.default_levels)
    parser.add_argument(
        "--compilers",
        help="comma-separated pipeline subset including cross (default: all available)",
    )
    parser.add_argument(
        "--kernels",
        default=",".join(value.name for value in KERNELS),
        help="comma-separated benchmark kernels to build and run (default: all)",
    )
    parser.add_argument(
        "--cross-flag",
        action="append",
        default=[],
        help="append one flag to every Cross frontend invocation; repeatable",
    )
    parser.add_argument(
        "--gcc-flag",
        action="append",
        default=[],
        help="append one flag to every GCC compilation of a kernel; repeatable",
    )
    parser.add_argument("--samples", type=int, default=5)
    parser.add_argument("--timeout-seconds", type=int, default=120)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--run-name")
    return parser.parse_args(argv)


async def configuration_from_arguments(
    target: Target,
    arguments: argparse.Namespace,
) -> Configuration:
    """Validate arguments and resolve all external tools."""

    if arguments.output is not None and arguments.run_name is not None:
        raise BenchmarkError("--output and --run-name are mutually exclusive")
    if arguments.qemu_hotblocks_plugin is not None and not arguments.pipeline_timing:
        raise BenchmarkError("--qemu-hotblocks-plugin requires --pipeline-timing")
    if arguments.samples <= 0 or arguments.samples % 2 == 0:
        raise BenchmarkError("--samples must be a positive odd number")
    if arguments.timeout_seconds <= 0:
        raise BenchmarkError("--timeout-seconds must be positive")
    if arguments.mca_iterations <= 0:
        raise BenchmarkError("--mca-iterations must be positive")
    trunk = target.directory.parents[1]
    revision, revision_directory = await discover_revision(trunk)
    levels = parse_levels(target, arguments.levels)
    selected = parse_kernels(arguments.kernels)
    kernels = tuple(value for value in selected if supported(value, target))
    unsupported = tuple(value for value in selected if not supported(value, target))
    if not kernels:
        raise BenchmarkError(
            f"native Cross supports none of the selected kernels on {target.label}"
        )
    if arguments.output is not None:
        output_dir = arguments.output.resolve()
    else:
        run_name = arguments.run_name or time.strftime("%Y%m%d-%H%M%S")
        output_dir = (
            trunk
            / "build"
            / "benchmark"
            / target.name
            / revision_directory
            / slugify(run_name)
        )
    gcc = resolve_tool(arguments.gcc, f"{target.label} GCC")
    if arguments.target_ld is not None:
        target_ld = resolve_tool(arguments.target_ld, f"{target.label} GNU linker")
    else:
        reported_ld = (await run_command((gcc, "-print-prog-name=ld"))).stdout.strip()
        if not reported_ld:
            raise BenchmarkError(f"{target.label} GCC did not report its target linker")
        target_ld = resolve_tool(reported_ld, f"{target.label} GNU linker")
    qemu = resolve_tool(arguments.qemu, f"QEMU {target.label} system emulator")
    llvm_mca = (
        resolve_tool(arguments.llvm_mca, "LLVM machine-code analyzer")
        if arguments.pipeline_timing
        else None
    )
    hotblocks_plugin: Path | None = None
    if arguments.pipeline_timing:
        if arguments.qemu_hotblocks_plugin is not None:
            hotblocks_plugin = resolve_existing_file(
                arguments.qemu_hotblocks_plugin, "QEMU hotblocks plugin"
            )
        else:
            hotblocks_plugin = discover_hotblocks_plugin(qemu)
            if hotblocks_plugin is None:
                raise BenchmarkError(
                    "cannot find QEMU hotblocks plugin; pass " "--qemu-hotblocks-plugin"
                )
    tools = Tools(
        cross_cc=resolve_tool(arguments.cross_cc, "Cross compiler"),
        gcc=gcc,
        clang=resolve_tool(arguments.clang, "Clang"),
        opt=resolve_tool(arguments.opt, "LLVM optimizer"),
        llc=resolve_tool(arguments.llc, "LLVM code generator"),
        llvm_mc=resolve_tool(arguments.llvm_mc, "LLVM assembler"),
        llvm_size=resolve_tool(arguments.llvm_size, "LLVM size"),
        llvm_nm=resolve_tool(arguments.llvm_nm, "LLVM nm"),
        llvm_objdump=resolve_tool(arguments.llvm_objdump, "LLVM objdump"),
        target_ld=target_ld,
        qemu=qemu,
        llvm_mca=llvm_mca,
    )
    libgcc, libgcc_symbols = await discover_libgcc(
        target, tools.gcc, tools.llvm_nm, arguments.libgcc
    )
    cost_cpu = arguments.cost_cpu if target.default_cost_cpu is not None else None
    instruction_costs: dict[str, InstructionCost] = {}
    if arguments.pipeline_timing and cost_cpu is not None:
        printed = await run_command(
            (
                tools.cross_cc,
                *target.cost_flags(),
                *arguments.cross_flag,
                f"-mtune={cost_cpu}",
                "--print-costs",
            )
        )
        instruction_costs = parse_print_costs(printed.stdout)
    return Configuration(
        target=target,
        kernel_dir=target.directory.parent / "x86_64" / "kernels",
        output_dir=output_dir,
        tools=tools,
        target_tools=target.resolve_tools(arguments),
        levels=levels,
        kernels=kernels,
        unsupported=unsupported,
        cross_extra_flags=tuple(arguments.cross_flag),
        gcc_extra_flags=tuple(arguments.gcc_flag),
        samples=arguments.samples,
        timeout_seconds=arguments.timeout_seconds,
        revision=revision,
        revision_directory=revision_directory,
        libgcc=libgcc,
        libgcc_symbols=libgcc_symbols,
        pipeline_timing=arguments.pipeline_timing,
        qemu_hotblocks_plugin=hotblocks_plugin,
        mca_iterations=arguments.mca_iterations,
        cost_cpu=cost_cpu,
        instruction_costs=instruction_costs,
    )


async def async_main(target: Target, argv: Sequence[str]) -> int:
    """Run compilation, execution, validation, and reporting."""

    arguments = parse_arguments(target, argv)
    config = await configuration_from_arguments(target, arguments)
    config.output_dir.mkdir(parents=True, exist_ok=True)
    (config.output_dir / "peer-memcpy.o").unlink(missing_ok=True)
    versions = await tool_versions(config.tools)
    selected = tuple(target.pipelines)
    if arguments.compilers is not None:
        selected = tuple(dict.fromkeys(arguments.compilers.split(",")))
        if (
            len(selected) < 2
            or "cross" not in selected
            or set(selected) - target.pipelines.keys()
        ):
            raise BenchmarkError("--compilers must select cross and at least one known peer pipeline")
    clang_supported, clang_message = (
        await probe_clang(config) if "clang" in selected else (False, "not selected")
    )
    llc_supported, llc_message = (
        await probe_llc(config) if "llc" in selected else (False, "not selected")
    )
    if arguments.compilers is not None:
        for name, supported, message in (
            ("clang", clang_supported, clang_message),
            ("llc", llc_supported, llc_message),
        ):
            if name in selected and not supported:
                raise BenchmarkError(f"requested {name} pipeline failed its probe: {message}")
    available_compilers = (
        *BASE_COMPILERS,
        *(("clang",) if clang_supported else ()),
        *(("llc",) if llc_supported else ()),
    )
    compilers = tuple(
        name for name in available_compilers
        if name in selected and pipeline_kernels(config.kernels, name, target)
    )
    if len(compilers) < 2:
        raise BenchmarkError("no selected peer supports any of the selected kernels")
    print(f"Direct Clang probe: {clang_message}", flush=True)
    print(f"LLVM llc probe: {llc_message}", flush=True)
    unsupported_probes = await probe_unsupported(config)
    if config.unsupported:
        print(
            "unsupported by native Cross, omitted from every pipeline: "
            + ", ".join(value.name for value in config.unsupported),
            flush=True,
        )
        for unit, message in unsupported_probes.items():
            print(f"  {unit}: {message}", flush=True)

    builds: list[BuildRecord] = []
    for level in config.levels:
        for compiler in compilers:
            print(f"building {compiler}/{level} ...", flush=True)
            kernels = pipeline_kernels(config.kernels, compiler, config.target)
            for unit in dict.fromkeys(value.unit for value in kernels):
                builds.append(await build_unit(config, compiler, level, unit))

    # Pipelines that omit kernels call the rest from a runner of their own.
    runners: dict[tuple[str, ...], tuple[Path, tuple[int, int]]] = {}
    for compiler in compilers:
        kernels = pipeline_kernels(config.kernels, compiler, target)
        key = tuple(value.name for value in kernels)
        if key in runners:
            continue
        name = f"runner-{compiler}" if runners else "runner"
        runner_object, startup_object = await build_runner(config, kernels, name)
        runner_size = await measure_sections(config, runner_object)
        startup_size = await measure_sections(config, startup_object)
        runners[key] = (
            runner_object,
            (runner_size[0] + startup_size[0], runner_size[1] + startup_size[1]),
        )
    runtimes: list[RuntimeRecord] = []
    images: list[ImageRecord] = []
    for level in config.levels:
        for compiler in compilers:
            print(f"running {compiler}/{level} ...", flush=True)
            selected_builds = [
                value
                for value in builds
                if value.compiler == compiler and value.level == level
            ]
            kernels = pipeline_kernels(config.kernels, compiler, config.target)
            runner_object, harness_size = runners[
                tuple(value.name for value in kernels)
            ]
            variant_runtimes, image = await run_variant(
                config,
                compiler,
                level,
                selected_builds,
                runner_object,
                startup_object,
                harness_size,
            )
            runtimes.extend(variant_runtimes)
            images.append(image)
    verify_checksums(runtimes)
    pipelines = (
        await run_pipeline_metrics(config, compilers, builds, startup_object)
        if config.pipeline_timing
        else []
    )
    write_csv_files(config, builds, images, runtimes, pipelines)
    clang_probe_text = (
        "supported and included" if clang_supported else f"excluded: {clang_message}"
    )
    probe_text = (
        "supported and included" if llc_supported else f"excluded: {llc_message}"
    )
    report = generate_report(
        config,
        compilers,
        builds,
        images,
        runtimes,
        pipelines,
        clang_probe_text,
        probe_text,
        unsupported_probes,
    )
    (config.output_dir / "report.md").write_text(report, encoding="utf-8", newline="\n")
    (config.output_dir / "metadata.json").write_text(
        json.dumps(
            {
                "host": platform.platform(),
                "generated_at": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
                "revision": config.revision,
                "target": target.description,
                "levels": config.levels,
                "cross_extra_flags": config.cross_extra_flags,
                "gcc_extra_flags": config.gcc_extra_flags,
                "samples": config.samples,
                "pipeline_timing": {
                    "enabled": config.pipeline_timing,
                    "mca_iterations": config.mca_iterations,
                    "model": "LLVM " + target.mca_name.replace("`", ""),
                    "qemu_hotblocks_plugin": (
                        str(config.qemu_hotblocks_plugin)
                        if config.qemu_hotblocks_plugin is not None
                        else None
                    ),
                },
                "compilers": compilers,
                "pipelines": {name: target.pipelines[name] for name in compilers},
                "llc_probe": {
                    "supported": llc_supported,
                    "message": llc_message,
                },
                "clang_probe": {
                    "supported": clang_supported,
                    "message": clang_message,
                },
                "tools": versions,
                "libgcc": {
                    "path": str(config.libgcc),
                    "sha256": sha256_file(config.libgcc),
                },
                "cross_compiler_sha256": sha256_file(config.tools.cross_cc),
                "kernels": [asdict(value) for value in config.kernels],
                "unsupported_kernels": [asdict(value) for value in config.unsupported],
                "unsupported_diagnostics": unsupported_probes,
            },
            indent=2,
        )
        + "\n",
        encoding="utf-8",
        newline="\n",
    )
    print(f"report: {config.output_dir / 'report.md'}", flush=True)
    return 0


def main(target: Target, argv: Sequence[str] | None = None) -> int:
    """Translate benchmark failures into a concise CLI diagnostic."""

    try:
        return asyncio.run(async_main(target, sys.argv[1:] if argv is None else argv))
    except BenchmarkError as error:
        print(f"benchmark: error: {error}", file=sys.stderr)
        return 1
