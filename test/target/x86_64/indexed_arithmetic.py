# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import os
import re
import subprocess
import sys
from pathlib import Path

cc, cxx, abi, arch, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(parents=True, exist_ok=True)
fixture = Path(__file__).with_suffix(".x")
kernels = fixture.parents[3] / "benchmark/x86_64/kernels"
program = fixture.read_text()
literals = {8: 0xf1, 16: 0x89cd, 32: 0x89abcdef, 64: 0x7654fedcba987654}
splats = ""
for bits, literal in literals.items():
    splats += f"""
typedef u{bits} lanes{bits} [[vector_size(64)]];
[[noinline]] global void fill{bits}(in u8* dest) {{
    const lanes{bits} value = {literal}u{bits};
    *(lanes{bits}*)dest = value;
}}
"""
program += splats
program += '[[abi("sysv_abi")]] global void checked_splats(in u8* dest) {\n'
for index, bits in enumerate(literals):
    program += f"    fill{bits}(dest + {64 * index});\n"
program += "}\n"
select_masks = (1, 2, 4, 8, 16, 3)
for mask in select_masks:
    comparison = "==" if mask in (2, 8, 3) else "!="
    program += f"""
[[noinline]] global f64 select_bit_{mask}(in u64 n, in f64 x) {{
    return x + ((n & {mask}u64) {comparison} 0u64 ? 0.75 : -0.5);
}}
"""
program += '[[abi("sysv_abi")]] global void checked_masks(in u64 n, in f64 x, in f64* dest) {\n'
for index, mask in enumerate(select_masks):
    program += f"    dest[{index}] = select_bit_{mask}(n, x);\n"
program += "}\n"
for mask in select_masks:
    comparison = "==" if mask in (2, 8, 3) else "!="
    program += f"""
[[noinline]] global f32 single_bit_{mask}(in u64 n, in f32 x) {{
    return x + ((n & {mask}u64) {comparison} 0u64 ? 0.75f32 : -0.5f32);
}}
"""
program += '[[abi("sysv_abi")]] global void checked_singles(in u64 n, in f32* dest) {\n'
for index, mask in enumerate(select_masks):
    program += f"    dest[{index}] = single_bit_{mask}(n, 0.0f32);\n"
program += "}\n"
tree_operations = {"sum": "+", "all": "&", "any": "|", "parity": "^", "duplicate": "+", "mixed": "^"}
tree_calls = []
for width in (4, 8, 16):
    vector = f"words{width}"
    program += f"typedef u32 {vector} [[vector_size({4 * width})]];\n"
    for kind, operation in tree_operations.items():
        name = f"tree_{kind}{width}"
        program += f"[[noinline]] global u32 {name}(in const {vector}* p) {{\n    const {vector} v = *p;\n"
        leaves = []
        for lane in range(width):
            term = f"a{lane}"
            program += f"    const u32 {term} = v[{lane}];\n"
            leaves.append(term)
        if kind == "duplicate":
            leaves[-1] = leaves[0]
        if kind == "mixed":
            leaves[-1] = f"({leaves[-1]} + 1u32)"
        while len(leaves) > 1:
            leaves = [f"({a} {operation} {b})" for a, b in zip(leaves[::2], leaves[1::2])]
        program += f"    return {leaves[0]};\n}}\n"
        tree_calls.append(f"    dest[{len(tree_calls)}] = {name}((const {vector}*)p);")
program += '[[abi("sysv_abi")]] global void checked_trees(in const u32* p, in u32* dest) {\n'
program += "\n".join(tree_calls) + "\n}\n"
for unit in ("floating", "memory", "indirect"):
    template = (kernels / (unit + ".x.in")).read_text()
    program += template.replace("@PREFIX@", "fixture_").replace("@ABI@", abi)
program += """
[[noinline]] global u32 consume_three(in u32 a, in u32 b, in u32 c) {
    return a + b * 3u32 + c * 7u32;
}
[[noinline]] global u32 store_and_pass(in u32* p, in u32 a, in u32 b) {
    p[0] = 19u32;
    return $::runtime(consume_three(a, b, 19u32));
}
[[noinline]] global u32 store_and_return(in u32* p) {
    p[0] = 23u32;
    return 23u32;
}
[[noinline]] global u32 store_on_edge(in u32* p, in u32 a, in u32 b) {
    p[0] = 37u32;
    if (a != b) return $::runtime(consume_three(a, b, 37u32));
    return a;
}
[[abi("sysv_abi")]] global u32 checked_store_uses(in u32* p, in u32 a, in u32 b) {
    u32 first = store_and_pass(p, a, b);
    u32 second = store_and_return(p + 1);
    u32 edge = store_on_edge(p + 2, a, b);
    return first + second + edge;
}
[[abi("sysv_abi"), noinline]] global u64 tested_field(in u64 input, in u32 fallback) {
    const u32 field = ((u32)input >> 12) & 0xfffffu32;
    const u64 high = input & 0xffffffff00000000u64;
    return high + (field == 0u32 ? fallback : field);
}
[[abi("sysv_abi")]] global f64 checked_dot(in const f64* a, in const f64* b, in uptr n, in uptr r) {
    return benchmark_dot(a, b, n, r);
}
[[abi("sysv_abi")]] global u64 checked_gather(in const u64* a, in const u64* indices, in uptr n, in uptr r) {
    return benchmark_gather_pair(a, indices, n, r);
}
[[abi("sysv_abi")]] global u64 checked_blend(in const u64* a, in u64* b, in uptr n, in uptr r) {
    return benchmark_blend(a, b, n, r);
}
"""
src = out / "checks.x"
src.write_text(program)
flags = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi, "-march=" + arch,
         "-fno-eval-calls", "-ffp-contract=off"]
if arch == "x86-64":
    flags.append("-mno-avx")
if arch == "x86-64-v4":
    flags.append("-mprefer-vector-width=512")
literal_file = out / "literals.x"
literal_file.write_text(splats + fixture.read_text())
for model in ("medium", "large"):
    far = subprocess.check_output([*flags, "-O2", f"-mcmodel={model}", "-S", literal_file, "-o", "-"], text=True)
    for name in [*(f"fill{bits}" for bits in literals), "qword_scale", "qword_scale_left"]:
        code = far.split(f"\n{name}:\n", 1)[1].split(f"\n.size {name},", 1)[0]
        assert not re.search(r"\t(?:vpbroadcast[bwdq]|v?movdqu|vpmuludq)\s+[^\n]*\(%rip\)", code), code
features = Path("/proc/cpuinfo").read_text().split()
supported = (arch == "x86-64" or "avx2" in features) and (arch != "x86-64-v4" or "avx512f" in features)
for level in ("-O2", "-O3"):
    asm = subprocess.check_output([*flags, level, "-S", src, "-o", "-"], text=True)
    def body(name):
        return asm.split("\n" + name + ":\n", 1)[1].split("\n.size " + name + ",", 1)[0]
    assert re.search(r"\t(?:leal|addl)\s", body("bounded_offset")), body("bounded_offset")
    assert re.search(r"\t(?:leaq|addq)\s", body("crossing_offset")), body("crossing_offset")
    if abi == "sysv_abi":
        assert re.search(r"\tleal\s+1\(%rdi\), %eax", body("shared_offset")), body("shared_offset")
    if arch == "x86-64-v3":
        for name in ("qword_scale", "qword_scale_left"):
            assert re.search(r"\tvpmuludq\s+[^,]*\(%rip\)", body(name)), body(name)
        assert len(re.findall(r"\tvpmuludq\s", body("qword_scale_word"))) == 2, body("qword_scale_word")
    if arch == "x86-64-v4":
        assert "vpmullq" in body("qword_scale"), body("qword_scale")
    pair = body("add_neighbors")
    for offset in (8, 12):
        address = rf"{offset}\(%\w+,%\w+,4\)"
        assert len(re.findall(rf"\b{address}", pair)) == 2, pair
        assert re.search(rf"\tmovl\s+{address}, (%\w+)\n\taddl\s+\1, {address}", pair), pair
    neighbor = body("neighboring_words")
    assert not re.search(r"\taddl\s+\$2, (%\w+)\n\tmovl\s+\1,", neighbor), neighbor
    assert not re.search(r"\tand[lq]\s", body("shifted_field")), body("shifted_field")
    assert not re.search(r"\tmovl\s+(%\w+), \1\n", body("offset_readers")), body("offset_readers")
    assert not re.search(r"\tleaq[^\n]*, %e", body("scaled_dword")), body("scaled_dword")
    if arch == "x86-64" and abi != "ms_abi":
        stack_vectors = re.findall(r"\t(?:movdqu|movdqa)\s+[^\n]*\(%r(?:sp|bp)\)", body("fixture_blend"))
        assert not stack_vectors, body("fixture_blend")
    if arch == "x86-64":
        for name, opcode in (("narrow_shift_left", "psllw"), ("narrow_shift_right", "psrld"),
                             ("partial_shift_mask", "psllq")):
            assert opcode in body(name), body(name)
        blend = body("fixture_blend")
        assert "psllw" in blend and "psrlw" in blend and "\tpand\t" not in blend, blend
    if arch == "x86-64-v3" and abi == "sysv_abi":
        product = body("qword_scale")
        assert product.rindex("vpmuludq") < product.index("vpaddq"), product
        offsets = body("lane_offsets")
        assert "vpaddq" in offsets and "%rsp" not in offsets, offsets
        limit = body("indexed_limit")
        assert re.search(r"\tvpaddq\s+32\(", limit), limit
        assert not re.search(r"\tvmovdqu\s+[^\n]*\(%rsp\)", limit), limit
        gather = body("fixture_gather_pair")
        assert re.search(r"\tandq\s+\$-4,", gather), gather
        # Short inputs bypass the four-way group. The scaled contribution
        # fits one LEA in the loop and needs no reload from the stack.
        group = re.search(r"\tcmpq\s+\$4, %\w+\n\tjb\s.*?\tjne\s", gather, re.S)
        assert group and re.search(r"\tmovq\s+24\(%\w+,%\w+,8\)", group[0]), gather
        assert len(re.findall(r"\tleaq\s+\(%\w+,%\w+,4\)", group[0])) == 1, gather
        assert "%rsp" not in group[0], gather
        if level == "-O2":
            for tune, option in (("explicit", "-funroll-factor=2"), ("narrow", "-mtune=narrow")):
                model = out / "load-budget.xm"
                model.write_text('cpu "narrow" { architecture = "x86-64"; inherits = "x86-64-v3"; issue_width = 2; }')
                limited = subprocess.check_output([*flags, level, f"--model={model}", option,
                                                   "-S", src, "-o", "-"], text=True)
                code = limited.split("\nfixture_gather_pair:\n", 1)[1].split("\n.size fixture_gather_pair,", 1)[0]
                assert re.search(r"\tandq\s+\$-2,", code), (tune, code)
    if level == "-O3" and arch == "x86-64-v3" and abi == "sysv_abi":
        blend = body("fixture_blend")
        first_store = re.search(r"\tvmovdqu\s+%ymm\d+, \(%\w+,%\w+,8\)", blend)
        assert first_store and re.search(r"\tvmovdqu\s+32\(%\w+,%\w+,8\)", blend[:first_store.start()]), blend
    width = {"x86-64": 4, "x86-64-v3": 8, "x86-64-v4": 16}.get(arch)
    if level == "-O3" and width:
        for kind, packed in (("sum", "paddd"), ("all", "pand"), ("any", "por"), ("parity", "pxor")):
            code = body(f"tree_{kind}{width}")
            assert re.search(r"\tv?" + packed + r"\s", code), code
        for kind in ("duplicate", "mixed"):
            assert not re.search(r"\tv?paddd\s", body(f"tree_{kind}{width}"))
    for bits, suffix in zip(literals, "bwdq"):
        fill = body(f"fill{bits}")
        if arch == "x86-64":
            assert re.search(r"\tmovdqu\s+[^\n]*\(%rip\)", fill), fill
        else:
            load = r"(?:vpbroadcast" + suffix + r"|vmovdqu64)" if arch == "x86-64-v4" else "vpbroadcast" + suffix
            assert re.search(r"\t" + load + r"\s+[^\n]*\(%rip\)", fill), fill
    blend = body("fixture_blend")
    if arch != "x86-64":
        lanes = 8 if arch == "x86-64-v4" else 4
        # Each group reads the index of the one before it, one stride on.
        # Follow the literal operands so this also checks the latch stride.
        sources = {}
        for label, reg in re.findall(r"\tvpbroadcastq\s+([.\w]+)\(%rip\), (%\w+)", blend):
            literal = re.search(r"^" + re.escape(label) + r":\n\s*\.quad (\d+)$", asm, re.M)
            if literal:
                sources[int(literal[1])] = set(re.findall(r"\tvpaddq\s+" + reg + r", (%\w+),", blend))
        assert sources.get(lanes) and 2 * lanes not in sources, blend
    dot = body("fixture_dot")
    if arch == "x86-64":
        assert not re.search(r"\t(?:v\w+|mulpd\s+[^%][^\n]*\()", dot), dot
    else:
        assert re.search(r"\tvmulpd\s+[^\n]*\(", dot), dot
    if arch != "x86-64":
        for name, mnemonic in (("difference", "vsubpd"), ("quotient4", "vdivpd")):
            assert re.search(r"\t" + mnemonic + r"\s+[^\n]*\(", body(name)), body(name)
        for name, mnemonic in (("before_store", "vsubpd"), ("reused", "vdivpd")):
            assert not re.search(r"\t" + mnemonic + r"\s+[^\n]*\(", body(name)), body(name)
    assert re.search(r"\tleaq\s+-101\(%\w+,%\w+", body("sum_offset")), body("sum_offset")
    assert re.search(r"\tleaq\s+7\(%\w+,%\w+,4\)", body("offset_product")), body("offset_product")
    assert re.search(r"\taddq\s+\(%\w+,%\w+,8\)", body("offset_loaded")), body("offset_loaded")
    assert not re.search(r"\tj[a-z]+\s", body("offset_zero")), body("offset_zero")
    for mask in select_masks:
        code = body(f"select_bit_{mask}")
        if mask in (16, 3):
            assert not re.search(r"\t(?:mov|v?add)sd\s+\(%\w+,%", code), code
        else:
            scale = "" if mask == 8 else f",{8 // mask}"
            assert re.search(r"\t(?:mov|v?add)sd\s+\(%\w+,%\w+" + scale + r"\)", code), code
        single = body(f"single_bit_{mask}")
        indexed = re.search(r"\tv?(?:mov|add)ss\s+\(%\w+,%\w+(?:,[24])?\)", single)
        if level == "-O3" or not re.search(r"\tj[a-z]+\s", single):
            assert bool(indexed) == (mask in (1, 2, 4)), single
    assert re.search(r"\tmov[lq]\s+\$(?:0|-15), [^\n]*\(", body("store_constants")), body("store_constants")
    obj, exe = out / (level + ".o"), out / level
    subprocess.run([*flags, level, "-c", src, "-o", obj], check=True)
    subprocess.run([cxx, "-std=c++17", "-O2", "-ffp-contract=off", fixture.with_suffix(".cpp"), obj, "-o", exe], check=True)
    if supported:
        subprocess.run([exe], check=True)
if arch != "x86-64":
    asm = subprocess.check_output([*flags, "-O2", "-ffp-contract=fast", "-S", src, "-o", "-"], text=True)
    assert "vfmadd" in body("contracted"), body("contracted")
    asm = subprocess.check_output([*flags, "-O2", "-fno-fold-memory-operands", "-S", src, "-o", "-"], text=True)
    assert not re.search(r"\tvsubpd\s+[^\n]*\(", body("difference"))
    assert not re.search(r"\tvpmuludq\s+[^,]*\(%rip\)", body("qword_scale")), body("difference")
if arch == "x86-64-v3" and abi == "sysv_abi":
    asm = subprocess.check_output([*flags, "-O2", "-fno-schedule-insns2", "-S", src, "-o", "-"], text=True)
    product = body("qword_scale")
    assert product.index("vpsllq") < product.rindex("vpmuludq"), product
# A cheaper loop edge or a wider LEA can also lengthen stack displacements.
# Bound actual code bytes for the size presets that price those alternatives.
if arch == "x86-64" and abi == "sysv_abi":
    # Keep a proven mask in the allocator's input so destructive operations
    # receive the same register preferences. Remove it when both colors match.
    points = "--print-machine-after=select-binary-immediates,eliminate-identity-copies"
    dump = subprocess.run([*flags, "-O2", "-fno-tree-ccp", "-fno-tree-bit-ccp", points, "-S", src, "-o", os.devnull],
                          check=True, stderr=subprocess.PIPE, text=True).stderr
    for name, literal, retained in (("shifted_field", "1048575", False),
                                    ("partial_field", "524287", True),
                                    ("tested_field", "1048575", True)):
        def has_mask(point):
            header = f"# Machine IR after {point}\nfunction {name}\n"
            body = dump.split(header, 1)[1].split("# Machine IR after", 1)[0]
            return any("x86.and.imm" in row and literal + ":u32" in row for row in body.splitlines())
        assert has_mask("select-binary-immediates") and has_mask("eliminate-identity-copies") == retained, name
    size_cases = (
        ("backend/frame/hard_register_unwind.x", "hard_unwind_realigned_dynamic", 201),
        ("middle/loop_peeling.x", "test_entry", 3116),
        ("target/mips/home_copies.x", "scanned", 515),
    )
    for size_level in ("-Os", "-Oz"):
        for path, symbol, limit in size_cases:
            obj = out / "size-choice.o"
            subprocess.run([cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-g",
                            size_level, "-ffp-contract=off", "-c", fixture.parents[2] / path,
                            "-o", obj], check=True)
            symbols = subprocess.check_output(["nm", "-S", "--defined-only", obj], text=True)
            match = re.search(r"^\w+ (\w+) [Tt] " + symbol + r"$", symbols, re.MULTILINE)
            assert match and int(match[1], 16) <= limit, (size_level, symbol, limit, symbols)
if not supported:
    sys.exit(77)
