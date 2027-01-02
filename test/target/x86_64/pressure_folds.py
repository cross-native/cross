# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Exercise selected spill operands and forward joins on each x86-64 ABI."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, output, abi = sys.argv[1:]
directory = Path(output)
directory.mkdir(parents=True, exist_ok=True)
tests = Path(__file__).resolve().parents[2]
args = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi,
        "-O2", "-fno-eval-calls", "-fcheck-machine-writes"]
home = r"-?\d*\(%r(?:bp|sp)\)"

def address_registers(code):
    # Fixed-address small-model symbols use a dword write. Match each
    # register against the full-width view used for addressing.
    for reg in re.findall(r"\tmovl\s+\$actual, (%\w+)", code):
        yield reg[:-1] if reg.endswith("d") else reg.replace("%e", "%r")


for fixture in (tests / "backend/native/scratch_colors.x",
                tests / "target/x86_64/loop_operand_folds.x",
                tests / "target/x86_64/sse_reload.x",
                tests / "language/semantics/memory_intrinsics.x", Path(__file__).with_suffix(".x")):
    source = directory / fixture.name
    # A cold function in front of its call would leave its loops rolled.
    text = fixture.read_text().replace("[[noinline]] static i32 check_copy(", "[[noinline, hot]] static i32 check_copy(")
    source.write_text(text + '\n[[abi("sysv_abi")]] global u32 check_pressure() { return (u32)test_entry(); }\n')
    flags = {"scratch_colors": ["-g"], "loop_operand_folds": ["-march=x86-64-v3"],
             "sse_reload": [f"-ffixed-xmm{i}" for i in range(6, 16)],
             # Its loops have to stay scalar.
             "memory_intrinsics": ["-g", "-I", str(fixture.parent), "-fno-tree-loop-vectorize"],
             "pressure_folds": ["-fno-register-allocation"]}[fixture.stem]
    if fixture.stem == "memory_intrinsics":
        # With the normal palette the array address now stays in the
        # same preserved register across the call and both loops.
        normal = subprocess.check_output([*args, *flags, "-S", source, "-o", "-"], text=True)
        symbol = re.search(r"^(__cross_static_\d+_check_copy):$", normal, re.M).group(1)
        normal = normal.split("\n" + symbol + ":\n", 1)[1].split("\n.size " + symbol + ",", 1)[0]
        base, = address_registers(normal)
        assert len(re.findall(r"\tmovb\s+%\w+, [123]?\(" + base + ",", normal)) == 4, normal
        assert re.search(r"\tcmpb\s+\(" + base + r",%\w+\), %dl", normal), normal

        # Force an actual home for the reload and rematerialization tests.
        # Reserve the preserved GPRs and add zero-length copies so that
        # splitting across calls costs more than a home.
        flags += ["-ffixed-" + reg for reg in ("rbx", "r12", "r13", "r14", "r15", "rbp", "rdi", "rsi")]
        start = "if (copy(d, s, actual + 16uptr + di, from, n,"
        empty = "copy(d, s, actual + 16uptr + di, from, 0uptr, (bool)op);\n        "
        source.write_text(source.read_text().replace(start, empty * 4 + start))
    for folded in (True, False):
        disable = "-fno-peephole2" if fixture.stem == "memory_intrinsics" else "-fno-fold-memory-operands"
        mode = [] if folded else [disable]
        assembly = subprocess.check_output([*args, *flags, *mode, "-S", source, "-o", "-"], text=True)
        if fixture.stem == "sse_reload":
            body = assembly.split("\nweighted:\n", 1)[1].split("\n.size weighted,", 1)[0]
            assert re.search(r"\tmovss\s+" + home + ", %xmm", body), body
            assert not re.search(r"\tmovss\s+" + home + r", (%xmm\d+)\n\tmovaps\s+\1,", body), body
        elif fixture.stem == "scratch_colors":
            body = assembly.split("\ncrowded:\n", 1)[1].split("\n.size crowded,", 1)[0]
            update = re.search(r"^\t(?:add|xor|and|or)[lq]\s+(?:%\w+|\$-?\d+), " + home, body, re.M)
            assert bool(update) == folded, body
            ops = "\n".join(line for line in body.splitlines() if re.match(r"^\t[a-z]", line))
            # The old scratch is killed after a load and an XOR in it.
            later_kill = r"^\taddq\s+%\w+, " + home + r"\n\tmovq\s+" + home + r", (%\w+)\n\txorq\s+%\w+, \1$"
            assert bool(re.search(later_kill, ops, re.M)) == folded, body
        elif fixture.stem == "pressure_folds":
            if folded:
                control = subprocess.check_output([*args, *flags, "-fno-peephole2", "-S",
                                                   source, "-o", "-"], text=True)
                for name, width in (("lower", "q"), ("higher", "l")):
                    for code, reuse in ((assembly, True), (control, False)):
                        body = code.split("\n" + name + ":\n", 1)[1].split("\n.size " + name + ",", 1)[0]
                        test = body.split("\tcmp" + width, 1)[1].split("\tcmov", 1)[0]
                        assert bool(re.search(r"\tmov" + width + r"\s+" + home, test)) != reuse, body
            for name, pattern in (("smaller", r"cmpq\s+" + home + r", %"),
                                  ("equal", r"cmpq\s+\$1712, " + home),
                                  ("masked", r"testb\s+\$16, " + home)):
                symbol = assembly.split("\n" + name + ":\n", 1)[1].split("\n.size " + name + ",", 1)[0]
                assert bool(re.search(pattern, symbol)) == folded, symbol
        elif fixture.stem == "memory_intrinsics":
            symbol = re.search(r"^(__cross_static_\d+_check_copy):$", assembly, re.M).group(1)
            body = assembly.split("\n" + symbol + ":\n", 1)[1].split("\n.size " + symbol + ",", 1)[0]
            if folded:
                # The post-call loop compares through a register defined in
                # its preheader. Keeping the original spill reloads it here.
                def compare_loop(code):
                    ops = "\n".join(line for line in code.splitlines() if re.match(r"^\t[a-z]", line))
                    comparison = re.search(r"^\tcmpb\s+\((%\w+),%\w+\), %\w+$", ops, re.M)
                    assert comparison, code
                    return ops[:comparison.start()], re.escape(comparison.group(1))

                before, address = compare_loop(body)
                # Both PHI inputs deliver the wanted byte in EDX. The
                # comparison can use its low view without a staging copy.
                assert re.search(r"^\tcmpb\s+\(%\w+,%\w+\), %dl$", body, re.M), body
                preheaders = re.findall(r"^\tmovl\s+\$actual, %\w+(?=\n\tjmp\s)", before, re.M)
                assert address in address_registers("\n".join(preheaders)), body
                reload = r"^\tmovq\s+" + home + ", "
                assert not re.search(reload + address + r"\n\Z", before, re.M), body
                control = subprocess.check_output([*args, *flags, "-fno-rematerialize", "-S", source,
                                                   "-o", "-"], text=True)
                control = control.split("\n" + symbol + ":\n", 1)[1].split("\n.size " + symbol + ",", 1)[0]
                before, address = compare_loop(control)
                assert re.search(reload + address + r"\n\Z", before, re.M), control

                # Taking the label's address admits entry past the preheader.
                labeled = directory / "address_label.x"
                labeled.write_text(source.read_text().replace("if (actual[i] != wanted)",
                                                              "compare_byte: if (actual[i] != wanted)") +
                                   "\nglobal label copy_compare_entry = check_copy::compare_byte;\n")
                raw = subprocess.check_output([*args, *flags, "-S", labeled, "-o", "-"], text=True)
                label = re.search(r"^(__cross_static_\d+_check_copy):$", raw, re.M).group(1)
                guarded = raw.split("\n" + label + ":\n", 1)[1].split("\n.size " + label + ",", 1)[0]
                before, address = compare_loop(guarded)
                assert re.search(reload + address + r"\n\Z", before, re.M), guarded
            # Forming the address again would need no reload at all.
            body = subprocess.check_output([*args, *flags, *mode, "-fno-rematerialize", "-S", source, "-o", "-"], text=True)
            body = body.split("\n" + symbol + ":\n", 1)[1].split("\n.size " + symbol + ",", 1)[0]
            stores = list(re.finditer(r"^\tmovb\s+%\w+, (?:[123])?\((%\w+),%\w+\)$", body, re.M))
            assert len(stores) >= 4, body
            first, fourth = stores[0], stores[3]
            assert re.search(r"\tmovq\s+" + home + r", " + first.group(1) + r"\n\Z", body[:first.start()]), body
            reloads = re.findall(r"^\tmovq\s+" + home + r", " + first.group(1) + "$",
                                 body[first.end():fourth.start()], re.M)
            assert len(reloads) == (0 if folded else 3), body
        elif folded:
            body = assembly.split("\nupdate_rows:\n", 1)[1].split("\n.size update_rows,", 1)[0]
            assert re.search(r"^\taddl\s+%\w+, %\w+\n\tjns\s", body, re.M), body
        if "-march=x86-64-v3" in flags and not {"avx2", "bmi2", "fma"} <= set(Path("/proc/cpuinfo").read_text().split()):
            continue
        obj, exe = directory / "fixture.o", directory / "fixture"
        subprocess.run([*args, *flags, *mode, "-c", source, "-o", obj], check=True)
        subprocess.run([cxx, "-no-pie", "-DCROSS_ENTRY=check_pressure", tests / "support/native_entry.cpp",
                        obj, "-o", exe], check=True)
        subprocess.run([exe], check=True)

# A base that crosses three calls must spill with the preserved GPRs
# reserved. Its scratch survives all four stores to program objects.
if abi == "sysv_abi":
    source = directory / "stores.x"
    source.write_text("""
global void touch();
global void update(in u64 *p) {
    touch();
    touch();
    touch();
    p[0] = 12;
    p[3] = 4;
    p[6] = 12;
    p[9] = 4;
}
""")
    runner = directory / "stores.cpp"
    runner.write_text("""
#include <cstdint>
extern "C" void touch() {}
extern "C" void update(std::uint64_t *);
int main() {
    std::uint64_t a[10]{};
    update(a);
    return a[0] != 12 || a[3] != 4 || a[6] != 12 || a[9] != 4;
}
""")
    reserved = ["-ffixed-" + reg for reg in ("rbx", "r12", "r13", "r14", "r15", "rbp")]
    for level in ("-Os", "-Oz"):
        cmd = [*args, level, *reserved, source]
        asm = subprocess.check_output([*cmd, "-S", "-o", "-"], text=True)
        assert len(re.findall(r"^\tmovq\s+" + home + ", %", asm, re.M)) == 1, asm
        obj, exe = directory / "stores.o", directory / "stores"
        subprocess.run([*cmd, "-c", "-o", obj], check=True)
        subprocess.run([cxx, "-no-pie", runner, obj, "-o", exe], check=True)
        subprocess.run([exe], check=True)

if abi == "sysv_abi":
    # The comparison reloads the two stack arguments. One arm needs
    # both of them again. A surviving scratch can supply one input.
    source = directory / "branch.x"
    source.write_text("""
global u64 observed = 0;
global u64 through(in u64 a, in u64 b, in u64 c, in u64 d,
                   in u64 e, in u64 f, in u64 x, in u64 y) {
    if (x >= y) {
        observed = x ^ y;
        return x * 31;
    }
    return a + b + c + d + e + f + y;
}
""")
    runner = directory / "branch.cpp"
    runner.write_text("""
#include <cstdint>
using Word = std::uint64_t;
extern "C" Word observed;
extern "C" Word through(Word, Word, Word, Word, Word, Word, Word, Word);
int main() {
    return through(1, 2, 3, 4, 5, 6, 7, 8) != 29 || observed != 0 ||
           through(1, 2, 3, 4, 5, 6, 9, 4) != 279 || observed != 13;
}
""")
    cmd = [*args, *(f"-ffixed-r{i}" for i in range(11, 16)), source]
    asm = subprocess.check_output([*cmd, "-S", "-o", "-"], text=True)
    assert len(re.findall(r"^\tmovq\s+" + home + ", %", asm, re.M)) <= 4, asm
    obj, exe = directory / "branch.o", directory / "branch"
    subprocess.run([*cmd, "-c", "-o", obj], check=True)
    subprocess.run([cxx, "-no-pie", runner, obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)
