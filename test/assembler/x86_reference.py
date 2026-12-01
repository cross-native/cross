# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Extended differential test. Requires iced-x86, LLVM MC, llvm-readobj and GNU as.

Run with python3 x86_reference.py PATH/TO/CROSS/AS. Each reference-accepted
instruction gets its own ELF section so an encoding mismatch names the source.
"""

import argparse
from collections import Counter
import json
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory

import iced_x86 as x86


def enum_names(namespace):
    return {value: name for name, value in vars(namespace).items() if isinstance(value, int)}


FEATURES = set(
    """
    INTEL8086 INTEL186 INTEL286 INTEL386 INTEL486 X64 FPU FPU287 FPU387 PENTIUM P6 CMOV
    MMX SSE SSE2 SSE3 SSSE3 SSE4_1 SSE4_2 AVX AVX2 FMA F16C AES PCLMULQDQ SHA BMI1 BMI2
    POPCNT LZCNT RDRAND RDSEED XSAVE XSAVEC XSAVES XSAVEOPT MOVBE CLFSH MSR RDPMC SEP
    SYSCALL CMPXCHG16B CMPXCHG8B TSC
""".split()
)
CPUID = enum_names(x86.CpuidFeature)
OPERANDS = enum_names(x86.OpCodeOperandKind)
FIRST_REGISTER = {
    "R8": "CL",
    "R16": "CX",
    "R32": "ECX",
    "R64": "RCX",
    "MM": "MM1",
    "XMM": "XMM1",
    "YMM": "YMM1",
    "ZMM": "ZMM1",
    "K": "K1",
    "CR": "CR0",
    "DR": "DR0",
    "STI": "ST1",
    "SEG": "ES",
}


def instruction_forms(mode, evex):
    for code in enum_names(x86.Code):
        instruction = x86.Instruction()
        instruction.code = code
        form = instruction.op_code()
        features = {CPUID[feature] for feature in instruction.cpuid_features()}
        if not form.is_available_in_mode(mode):
            continue
        if evex:
            if form.encoding != x86.EncodingKind.EVEX or form.table not in (1, 2, 3):
                continue
            if not any(feature.startswith("AVX512") for feature in features):
                continue
            if (
                form.require_op_mask_register
                or form.requires_unique_reg_nums
                or form.requires_unique_dest_reg_num
            ):
                continue
        elif (
            form.encoding not in (x86.EncodingKind.LEGACY, x86.EncodingKind.VEX)
            or not features
            or features - FEATURES
        ):
            continue
        yield instruction, form


def set_operands(ins, form, mode, memory, high_operand, evex, variant):
    kinds = [OPERANDS[kind] for kind in form.op_kinds()]
    for index, kind in enumerate(kinds):
        base = kind.split("_")[0]
        if kind == "MEM" or kind.startswith(("MEM_VSIB", "MEM_OFFS")) or ("OR_MEM" in kind and memory):
            ins.set_op_kind(index, x86.OpKind.MEMORY)
            ins.memory_displ_size = mode // 8
            ins.memory_displacement = 64 if evex else 0x1234
            ins.is_broadcast = variant == "broadcast"
            if kind != "MEM_OFFS":
                ins.memory_base = {16: x86.Register.BX, 32: x86.Register.ESI, 64: x86.Register.R13}[mode]
                if high_operand is not None:
                    ins.memory_index = x86.Register.R12
                    ins.memory_index_scale = 2
                if "VSIB" in kind:
                    ins.memory_index = getattr(x86.Register, kind[-1] + "MM4")
                    ins.memory_index_scale = 4
        elif base in FIRST_REGISTER and kind not in ("SEG_RSI", "ES_RDI", "SEG_RDI"):
            number = getattr(x86.Register, FIRST_REGISTER[base])
            if base != "SEG":
                number += index
            if evex and base in ("XMM", "YMM", "ZMM"):
                number += 16
            elif index == high_operand and base in ("XMM", "YMM", "R16", "R32", "R64"):
                number += 8
            ins.set_op_register(index, number)
        elif kind in ("SEG_RSI", "ES_RDI", "SEG_RDI"):
            prefix = {16: "", 32: "E", 64: "R"}[mode]
            operand = (
                kind.replace("ES_RDI", "ESRDI").replace("RSI", prefix + "SI").replace("RDI", prefix + "DI")
            )
            ins.set_op_kind(index, getattr(x86.OpKind, "MEMORY_" + operand))
        elif kind.startswith("IMM"):
            immediate = kind.replace("IMM", "IMMEDIATE").replace("SEX", "TO").removesuffix("_CONST_1")
            if immediate == "IMMEDIATE8" and index and kinds[index - 1].startswith("IMM"):
                immediate = "IMMEDIATE8_2ND"
            ins.set_op_kind(index, getattr(x86.OpKind, immediate))
            ins.set_immediate_u32(index, 1 if kind == "IMM8_CONST_1" else 5)
        elif hasattr(x86.Register, kind):
            ins.set_op_register(index, getattr(x86.Register, kind))
        else:
            return False
    return True


def sources(syntax, mode, high_operand, variant):
    evex = variant is not None
    formatter = x86.Formatter(x86.FormatterSyntax.GAS if syntax == "att" else x86.FormatterSyntax.INTEL)
    formatter.gas_show_mnemonic_size_suffix = True
    formatter.hex_prefix, formatter.hex_suffix = "0x", ""
    formatter.use_pseudo_ops = False
    formatter.prefer_st0 = syntax == "intel"
    formatter.memory_size_options = x86.MemorySizeOptions.ALWAYS
    rows = {}
    for template, form in instruction_forms(mode, evex):
        if variant == "broadcast" and not form.can_broadcast:
            continue
        if variant == "rounding" and not (form.can_suppress_all_exceptions or form.can_use_rounding_control):
            continue
        for memory in (False, True):
            if (variant == "broadcast" and not memory) or (variant == "rounding" and memory):
                continue
            ins = template.copy()
            if evex and form.can_use_op_mask_register:
                ins.op_mask = x86.Register.K3
            if variant == "rounding":
                if form.can_use_rounding_control:
                    ins.rounding_control = x86.RoundingControl.ROUND_DOWN
                else:
                    ins.suppress_all_exceptions = True
                ins.zeroing_masking = form.can_use_zeroing_masking
            if not set_operands(ins, form, mode, memory, high_operand, evex, variant):
                continue
            try:
                x86.Encoder(mode).encode(ins, 0)
            except ValueError:
                continue
            row = formatter.format(ins)
            if syntax == "intel" and variant == "rounding":
                modifier = re.search(r"\{(?:r[nduz]-sae|sae)\}", row)
                if modifier:
                    row = row[: modifier.start()] + row[modifier.end() :] + "," + modifier.group()
            rows[row] = None
    return rows


def assemble(command, rows, header, directory, readobj, allow_rejections=False):
    rows = list(rows)
    source, obj = directory / "matrix.s", directory / "matrix.o"
    while True:
        source.write_text(header + "".join(f'.section .text.t{i},"ax"\n{row}\n' for i, row in enumerate(rows)))
        result = subprocess.run([*command, source, "-o", obj], text=True, capture_output=True)
        if not result.returncode:
            break
        if not allow_rejections:
            raise RuntimeError(result.stderr)
        # LLVM sometimes rejects obsolete forms or the formatter's spelling.
        lines = re.findall(r"matrix.s:(\d+):\d+: error:", result.stderr)
        bad = {(int(line) - 4) // 2 for line in lines}
        if not bad or any(i < 0 or i >= len(rows) for i in bad):
            raise RuntimeError(result.stderr)
        rows = [row for i, row in enumerate(rows) if i not in bad]
    raw = obj.read_bytes()
    (info,) = json.loads(subprocess.check_output([readobj, "--elf-output-style=JSON", "-S", obj]))
    data = {}
    for entry in info["Sections"]:
        section = entry["Section"]
        name = section["Name"]["Name"]
        if name.startswith(".text.t"):
            begin = section["Offset"]
            data[rows[int(name[7:])]] = raw[begin : begin + section["Size"]]
    if len(data) != len(rows):
        raise AssertionError("missing instruction section")
    return data


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("assembler")
    cli.add_argument("--llvm-mc", default="llvm-mc")
    cli.add_argument("--llvm-readobj", default="llvm-readobj")
    cli.add_argument("--gnu-as", default="x86_64-linux-gnu-as")
    args = cli.parse_args()
    totals = Counter()
    with TemporaryDirectory() as temp:
        for syntax in ("att", "intel"):
            modes = [(mode, None, None) for mode in (16, 32, 64)]
            modes += [(64, operand, None) for operand in range(3)]
            modes += [(64, None, variant) for variant in ("evex", "broadcast", "rounding")]
            for mode, high, variant in modes:
                rows = sources(syntax, mode, high, variant)
                header = f".code{mode}\n" + (".att_syntax\n" if syntax == "att" else ".intel_syntax noprefix\n")
                options = header, Path(temp), args.llvm_readobj
                ref = assemble(
                    [args.llvm_mc, "-triple=x86_64", "-filetype=obj"], rows, *options, allow_rejections=True
                )
                cross = assemble([args.assembler, "-target", "x86_64-unknown-linux-gnu"], ref, *options)
                different = [row for row in ref if ref[row] != cross[row]]
                if different:
                    gnu = assemble([args.gnu_as, "--64"], different, *options)
                    for row in different:
                        if cross[row] != gnu[row]:
                            raise AssertionError(
                                f".code{mode} {syntax} {row}: Cross {cross[row].hex()}, "
                                f"LLVM {ref[row].hex()}, GNU {gnu[row].hex()}"
                            )
                totals["LLVM"] += len(ref) - len(different)
                totals["GNU"] += len(different)
                print(
                    f"{syntax} {mode} {variant or 'legacy/VEX'} extended operand {high}: "
                    f"{len(ref)} compared, {len(rows) - len(ref)} rejected by LLVM, {len(different)} GNU choices"
                )
    print(f"{sum(totals.values())} source cases matched ({totals['LLVM']} LLVM, {totals['GNU']} GNU)")


if __name__ == "__main__":
    main()
