# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare native ELF assembly and stack usage with and without debug info."""
import argparse
import difflib
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

MIPS32R2 = ["-target", "mips-unknown-elf", "-march=mips32r2", "-mabi=o32"]
BRANCH_LOOP = "target/aarch64/codegen/branch_loop.x"


def code_lines(assembly):
    """Remove DWARF output, retaining code labels, relocations and data."""
    lines = []
    debug = previous = False
    stack = []
    for line in assembly.splitlines(keepends=True):
        token = line.lstrip()
        if token.startswith((b".section ", b".pushsection ")):
            if token.startswith(b".pushsection "):
                stack.append(debug)
            previous, debug = debug, bool(re.match(rb'\.(?:push)?section\s+"?\.debug(?:_|\b)', token))
        elif token.startswith((b".text", b".data", b".bss", b".rodata")):
            previous, debug = debug, False
        elif token.startswith(b".popsection") and stack:
            previous, debug = debug, stack.pop()
            if previous:
                continue
        elif token.startswith(b".previous"):
            previous, debug = debug, previous
            if previous:
                continue
        if debug or token.startswith((b".cfi_", b".loc ", b".file ")):
            continue
        if token.rstrip().endswith(b":") and token.startswith((b".Lcross.debug.", b".Lline_table_start")):
            continue
        lines.append(line)
    return lines


def check_locations(cc, arch, flags, tests, directory):
    dump = shutil.which("llvm-dwarfdump")
    if not dump:
        return

    obj = Path(directory) / "locations.o"

    def variables(name, options):
        subprocess.run([cc, "-c", "-g", *options, "-ffp-contract=off", tests / name, "-o", obj], check=True)
        subprocess.run([dump, "--verify", obj], check=True)
        info = subprocess.check_output([dump, "--debug-info", obj], text=True)
        result = {}
        for entry in info.split("\n\n"):
            if "DW_TAG_variable" in entry or "DW_TAG_formal_parameter" in entry:
                match = re.search(r'DW_AT_name\s+\("(.*?)"\)', entry)
                if match:
                    result[match[1]] = entry
        return result

    # A cold call rejoins a frameless path. A saved argument must
    # not reappear in its old slot on the jump after stack teardown.
    cold = "backend/native/shrink_wrap/cold_calls.x"
    opts = [*flags, "-O2", "-fno-ipa-ra", "-fno-eval-calls"]
    variables(cold, opts)
    # The row comparison below needs a single PC range for the
    # frameless path and the jump that rejoins it.
    variables(cold, [*opts, "-fno-reorder-blocks-and-partition"])
    info = subprocess.check_output([dump, "--debug-info", obj], text=True)
    proc = next(p for p in info.split("DW_TAG_subprogram") if '("guarded")' in p)
    low, high = (int(re.search(rf"DW_AT_{side}_pc\s+\(0x(\w+)\)", proc)[1], 16) for side in ("low", "high"))
    frames = subprocess.check_output([dump, "--debug-frame", obj], text=True)
    rows = {int(pc, 16): int(depth or 0)
            for pc, depth in re.findall(r"  0x(\w+): CFA=\w+(?:\+(\d+))?", frames)
            if low <= int(pc, 16) < high}
    assert rows[low] == rows[max(rows)] < max(rows.values()), rows
    homes = re.findall(r"\[0x(\w+), 0x(\w+)\): DW_OP_fbreg (-?\d+)", proc)
    assert homes, proc
    for start, end, offset in homes:
        begin = int(start, 16)
        for pc in [begin, *(pc for pc in rows if begin < pc < int(end, 16))]:
            depth = rows[max(row for row in rows if row <= pc)]
            assert depth > rows[low] and -depth <= int(offset) < 0, (hex(pc), offset, rows)

    vectors = variables("middle/fixed_vectors.x", opts)
    if arch == "aarch64":
        partial = vectors["partial"]
        assert any("DW_OP_piece 0x10" in line and "DW_OP_piece 0xc" in line and
                   line.count("DW_OP_reg") == 2 for line in partial.splitlines()), partial
    else:
        product = vectors["product"]
        # Scheduling can consume the first product before the last
        # register becomes available. Check each piece over its own range.
        locations = [line.split("DW_OP_piece 0x4") for line in product.splitlines()
                     if line.count("DW_OP_piece 0x4") == 3]
        for i in range(3):
            assert any("DW_OP_reg" in row[i] for row in locations), product

    source = "backend/native/debug_invariance.x"
    if arch == "mips":
        # Two adjacent loops can be peeled in one batch. Keep the
        # assignments in the second loop's copies.
        values = variables(source, [*flags, "-O3", "-fpeel-loops", "-fpeel-limit=300"])
        for step in range(3):
            assert f"DW_OP_constu 0x{step}, DW_OP_stack_value" in values["j"], values["j"]
        # The unsigned load no longer holds the signed intermediate.
        wide = variables("middle/narrow_shifts.x", [*flags, "-O2"])["wide"]
        assert "DW_AT_location" not in wide and "DW_AT_const_value" not in wide, wide
        tied = variables(source, [*MIPS32R2, "-O2", "-fno-ipa-ra"])
        # The incoming argument is still in a0 before INS. Its replacement
        # travels across the call in a saved register, never via the staging copy.
        registers = [int(reg) for reg in re.findall(r"DW_OP_reg(\d+)", tied["inserted"])]
        assert len(registers) == 2 and registers[0] == 4 and 16 <= registers[1] <= 23, tied["inserted"]
        return
    values = variables(source, [*flags, "-O2"])
    # These intermediates no longer exist or have a different value.
    missing = {
        "aarch64": ("bit", "mask", "end", "cursor"),
        "x86_64": ("shifted", "low", "upper", "index", "truth", "number", "target"),
    }[arch]
    for name in missing:
        assert "DW_AT_location" not in values[name] and "DW_AT_const_value" not in values[name], values[name]
    assert "DW_OP_reg0 " in values["product"], values["product"]
    if arch == "aarch64" and (disassemble := shutil.which("llvm-objdump")):
        # The PHI test still reads the condition. The direct backedge
        # bypasses that test and does not put a boolean in its register.
        again = variables(BRANCH_LOOP, [*flags, "-O1"])["again"]
        code = subprocess.check_output([disassemble, "-d", "--no-show-raw-insn", obj], text=True)
        test = re.search(r"([0-9a-f]+):\s+tbz\s+w(\d+),", code)
        edge = re.search(r"([0-9a-f]+):\s+b\.hi\s+0x([0-9a-f]+)", code)
        assert test and edge, code
        ranges = re.findall(r"\[0x([0-9a-f]+), 0x([0-9a-f]+)\): DW_OP_reg(\d+)\b", again)

        def holds(pc):
            return any(reg == test[2] and int(lo, 16) <= int(pc, 16) < int(hi, 16) for lo, hi, reg in ranges)

        assert holds(test[1]) and not holds(edge[1]) and not holds(edge[2]), again


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cc")
    parser.add_argument("arch", choices=("mips", "arm", "aarch64", "x86_64", "powerpc"))
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    flags = {
        "arm": ["-target", "armv7-none-eabi", "-mthumb"],
        "mips": ["-mprofile=vr4300-o32"],
        "aarch64": ["-target", "aarch64-none-elf"],
        "x86_64": ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"],
        "powerpc": ["-mprofile=powerpc-eabi"],
    }[args.arch]
    tests = Path(__file__).resolve().parents[2]
    cases = ["middle/integer_tests.x", "middle/goto_promotion.x", "middle/fixed_vectors.x", "backend/native/join_words.x", "middle/record_joins.x", "middle/stack_records.x", "middle/load_choices.x", "middle/load_pre.x",
             "middle/private_objects.x", "middle/member_ranges.x", "middle/access_merge.x",
             "middle/capture_availability.x", "middle/inline_numbering.x", "middle/inline_context.x",
             "middle/branch_hints.x", "middle/load_pre_edges.x", "middle/load_pre_room.x", "middle/range_tests.x",
             "middle/span_limit.x", "middle/guarded_read.x", "middle/unroll_pressure.x", "middle/counter_products.x",
             "backend/native/debug_info_inline_values.x", "backend/native/debug_invariance.x",
             "backend/native/shrink_wrap/cold_calls.x", "backend/native/variadic/next.x",
             "backend/native/merge_strings_first.x", "backend/native/record_boundaries_codegen.x"]
    if args.arch != "powerpc":
        cases.append("backend/native/packed_field.x")
    if args.arch in ("aarch64", "x86_64"):
        cases.extend(("middle/runtime_integer_reduction.x", "middle/slp_records.x",
                      "middle/vector_maps.x", "middle/packed_bytes.x", "target/aarch64/codegen/vector_narrow.x"))
    if args.arch in ("mips", "powerpc"):
        cases.append("middle/index_sums.x")
    cases.extend({
        "arm": ["target/arm/thumb.x", "target/arm/dispatch.x", "target/arm/predication.x",
                "target/arm/vfp_products.x", "target/arm/countdown.x", "target/arm/streams.x",
                "target/arm/machine.x", "target/arm/operands.x", "target/arm/dispatch_sites.x"],
        "mips": ["backend/native/shrink_wrap/mips.x", "middle/loop_shapes.x", "middle/narrow_shifts.x",
                 "target/mips/crossjumping.x"],
        "aarch64": ["target/aarch64/codegen/vla.x", "target/aarch64/codegen/tail_frames.x", "target/mips/crossjumping.x",
                    "target/aarch64/codegen/schedule_loads.x",
                    "target/aarch64/codegen/loop_stride.x",
                    "target/aarch64/codegen/vector_lanes.x",
                    "target/aarch64/codegen/preschedule.x", "middle/call_restores.x",
                    "middle/partial_inline.x",
                    "target/aarch64/codegen/frame_addresses.x",
                    "middle/loaded_loop_bounds.x", "middle/floating_identities.x", BRANCH_LOOP],
        "x86_64": ["target/x86_64/dispatch.x", "middle/wide_division_policy.x", "backend/native/debug_info.x",
                   "language/semantics/bit_intrinsics.x",
                   "backend/native/debug_info_copies.x", "backend/machine/loop_constants.x",
                   "target/x86_64/integer_forms.x", "target/x86_64/phi_homes.x",
                   "target/x86_64/indexed_updates.x",
                   "target/x86_64/register_extensions.x", "target/x86_64/dispatch_costs.x",
                   "backend/native/x86_frame_order.x", "target/x86_64/size_forms.x",
                   "middle/loaded_loop_bounds.x", "target/x86_64/float_extrema.x", "backend/machine/simd_staging.x"],
        "powerpc": ["middle/loop_shapes.x", "middle/address_rows.x", "middle/wide_division_policy.x",
                    "backend/machine/red_zone.x", "backend/machine/loop_constants.x",
                    "target/powerpc/codegen/roots.x", "target/powerpc/codegen/frames.x",
                    "target/powerpc/codegen/dispatch_order.x", "target/powerpc/codegen/memory.x"],
    }[args.arch])
    variants = [(name, flags) for name in cases]
    variants.append(("middle/carry_linear.x", [*flags, "-fno-eval-calls"]))
    variants.append(("middle/wide_products.x", [*flags, "-fno-eval-calls"]))
    variants.append(("middle/word_carries.x", [*flags, "-fno-eval-calls"]))
    variants.append(("middle/word_halves.x", [*flags, "-fno-eval-calls"]))
    variants.append(("middle/wide_shifts.x", [*flags, "-fno-eval-calls"]))
    if args.arch in ("arm", "powerpc"):
        variants.append(("backend/native/word_copies.x", flags))
    if args.arch == "arm":
        variants.append(("middle/floating_environment/soft_arithmetic.x", ["-target", "arm-none-eabi"]))
        variants.append(("backend/native/soft_transport.x",
                         ["-target", "arm-none-eabi", "-mthumb", '-DC_ABI="aapcs"', "-foperation-section=.fast"]))
        variants.append(("target/arm/long_products.x", ["-target", "arm-none-eabi", "-mthumb"]))
        variants.append(("target/arm/long_products.x", ["-target", "thumbv6m-none-eabi"]))
        variants.append(("target/arm/hot_homes.x", ["-target", "arm-none-eabi", "-mthumb"]))
        variants.append(("target/arm/hot_homes.x", ["-target", "thumbv6m-none-eabi"]))
        variants.append(("target/arm/soft_filter.x", ["-target", "thumbv6m-none-eabi"]))
        variants.append(("target/arm/thumb_size.x", ["-target", "armv7-unknown-linux-gnueabihf", "-mthumb",
                                                    "-mabi=aapcs_vfp", "-fno-eval-calls"]))
        for triple in ("thumbv6m-none-eabi", "thumbv7m-none-eabi", "thumbv7em-none-eabihf"):
            variants.append(("target/arm/m_dispatch.x", ["-target", triple]))
    if args.arch == "powerpc":
        linux = ["-target", "powerpc-unknown-linux-gnu"]
        variants.append(("backend/native/tls_models.x", linux))
        variants.append(("middle/wide_division.x", linux))
        variants.append(("target/powerpc/codegen/indirect_integer.x", [*linux, "-mabi=sysv_ppc"]))
        variants.append(("target/powerpc/codegen/memory.x", [*linux, "-fPIC"]))
        variants.append(("middle/frame_addresses.x", [*linux, "-fPIC"]))
    variants.append(("backend/native/shrink_wrap/cold_calls.x", [*flags, "-fno-ipa-ra", "-fno-eval-calls"]))
    if args.arch == "aarch64":
        variants.append(("target/aarch64/codegen/frame_addresses.x",
                         [*flags, "-fno-ipa-ra", *(f"-ffixed-x{i}" for i in range(19, 29))]))
        variants.append(("target/aarch64/codegen/small_frames.x", [*flags, "-fno-ipa-ra"]))
    variants.append(("backend/native/merge_functions.x", [*flags, "-fwhole-program", "-fno-eval-calls"]))
    variants.append(("backend/native/debug_invariance.x", [*flags, "-fpeel-loops", "-fpeel-limit=300"]))
    if args.arch == "mips":
        variants.append(("middle/wide_shifts.x", [*MIPS32R2, "-fno-eval-calls"]))
        variants.append(("target/mips/abicalls_runtime.x", [*MIPS32R2, "-mabicalls"]))
        variants.append(("target/mips/abicalls_runtime.x",
                         ["-target", "mips-unknown-elf", "-march=vr4300", "-mabi=o32",
                          "-mabicalls", "-mno-shared"]))
        variants.append(("target/mips/atomic_doubleword.x", flags))
        variants.append(("target/mips/narrow_results.x", [*flags, "-fno-eval-calls"]))
        variants.append(("target/mips/successor_load_gap.x", [*flags, "-fno-eval-calls"]))
        variants.append(("target/mips/vla.x", [*flags, "-fno-eval-calls", "-funwind-tables"]))
        variants.append(("target/mips/wide_induction.x", [*flags, "-fno-eval-calls"]))
        variants.append(("target/mips/explicit_spills.x", [*flags, "-fno-register-allocation", "-fno-eval-calls"]))
        variants.append(("backend/native/debug_invariance.x", MIPS32R2))
        variants.append(("backend/native/debug_invariance.x", [*MIPS32R2, "-mabicalls"]))
        variants.append(("target/mips/jump_slots.x", [*flags, "-fno-reorder-blocks", "-fno-eval-calls"]))
    if args.arch == "x86_64":
        variants.append(("backend/native/x86_schedule_pressure.x", [*flags, "-fno-eval-calls"]))
        variants.append(("backend/native/phi_frame_copies.x", [*flags, "-fno-eval-calls"]))
        variants.append(("target/x86_64/sse_reload.x",
                         [*flags, "-fno-eval-calls", *(f"-ffixed-xmm{i}" for i in range(6, 16))]))
        variants.append(("target/x86_64/pressure_folds.x", [*flags, "-fno-register-allocation"]))
        transport = Path("target/x86_64/automatic_abi/transport.x")
        variants.append((transport, [*flags, "--model=" + str(tests / transport.with_suffix(".xm"))]))
        variants.append(("target/x86_64/guarded_loop_layout.x", flags))
        variants.append(("target/x86_64/indexed_arithmetic.x", [*flags, "-march=x86-64-v3"]))
        variants.append(("target/x86_64/x87_stack.x", [*flags, "-fno-unroll-loops", "-fno-peel-loops"]))
        variants.append(("target/x86_64/split_reductions.x", [*flags, "-ffast-math", "-mno-avx"]))
        variants.append(("target/x86_64/switch_index.x", [*flags, "-fpie"]))
        variants.append(("target/x86_64/clone_dispatch.x", [*flags, "-fno-eval-calls"]))
        variants.append(("target/x86_64/dispatch_stream.x", [*flags, "-fno-eval-calls"]))
        variants.append(("backend/machine/loop_unrolling.x", [*flags, "-fno-eval-calls"]))
        environment = tests / "middle/floating_environment/environments.xm"
        variants.append(("middle/floating_environment/flags_runtime.x",
                         [*flags, f"--model={environment}", "-mprofile=flags-fp",
                          "-ffp-exception-behavior=strict", "-DTRAPPING"]))
    args.directory.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=args.directory) as directory:
        for name, target_flags in variants:
            for opt in ("O1", "O2", "O3", "Os"):
                result = []
                for mode in ("plain", "debug"):
                    assembly = Path(directory) / (mode + ".s")
                    stack = assembly.with_suffix(".su")
                    stack.unlink(missing_ok=True)
                    debug_flags = ["-g"] if mode == "debug" else []
                    subprocess.run([args.cc, "-S", *target_flags, "-" + opt, *debug_flags,
                                    "-ffp-contract=off", "-fstack-usage", tests / name,
                                    "-o", assembly], check=True)
                    result.append((code_lines(assembly.read_bytes()), stack.read_bytes().splitlines(True)))
                for index, kind in enumerate(("assembly", "stack usage")):
                    left, right = result[0][index], result[1][index]
                    if left != right:
                        delta = difflib.diff_bytes(difflib.unified_diff, left, right, b"plain", b"debug")
                        raise SystemExit(f"{args.arch} -{opt} {name}: {kind}\n" +
                                         b"".join(delta).decode(errors="replace"))
        if args.arch not in ("powerpc", "arm"):
            check_locations(args.cc, args.arch, flags, tests, directory)


if __name__ == "__main__":
    main()
