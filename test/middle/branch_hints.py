# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Likelihood follows the path to a statement, or the dispatch to a label."""
from pathlib import Path
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
target = ["-mprofile=vr4300-o32"] if arch == "mips" else ["-target", arch + "-unknown-linux-gnu"]


def compile_source(path, *flags):
    return subprocess.run([cc, *target, "-O2", "-fno-eval-calls", *flags, "-S", path, "-o", "-"],
                          capture_output=True, text=True)


result = compile_source(source, "-fno-reorder-blocks-and-partition", "--print-inlining", "-finline-limit=36", "-finline-growth-outside-loops=8")
assert result.returncode == 0, result.stderr
calls = [line.split("\t") for line in result.stderr.splitlines() if line.startswith("inline-call\t")]
reasons = {row[1]: row[6] for row in calls if row[2] == "record"}
for name in ("explicit_hint", "arm", "other", "repeat", "jump", "choose"):
    assert reasons[name] == "cold", reasons
assert reasons["shared"] == "taken", reasons
assert reasons["indirect_error"] == reasons["ends"] == "cold", reasons
assert reasons["ordinary"] == "taken", reasons
for name in ("leaf", "private_path", "alert"):
    assert re.search(r"[.]text[.]unlikely[.][^\s,]*" + name, result.stdout), name
for name in ("shared_path", "kept_hot", "indirect_error"):
    assert not re.search(r"[.]text[.]unlikely[.][^\s,]*" + name, result.stdout), name


def inline_choices(program, *flags):
    path = Path("private.x")
    path.write_text(program)
    r = compile_source(path, "--print-inlining", "-finline-limit=36", "-finline-growth-outside-loops=8", *flags)
    assert r.returncode == 0, r.stderr
    rows = [line.split("\t") for line in r.stderr.splitlines() if line.startswith("inline-call\t")]
    return {row[1]: row[6] for row in rows}


# Two exceptional calls should not give recovery priority over normal.
# When the budget doubles, there is room for both expansions.
program = """global void put(u32 *p, u32 x) { p[0] += x * 5; p[1] ^= x << 3; }
[[noinline]] global void normal(u32 *p, u32 x) { put(p, x); }
[[noinline, cold]] global void recovery(u32 *p, u32 x) { put(p, x); }
global void run(u32 *p, u32 x) {
    if (x == 42) recovery(p, x);
    if (x == 51) recovery(p, x + 1);
    normal(p, x);
}
"""
for growth in (1, 2):
    choices = inline_choices(program, "-flarge-unit-insns=600", f"-finline-unit-growth={growth}")
    assert choices["normal"] == "taken", choices
    assert choices["recovery"] == ("budget" if growth == 1 else "taken"), choices

if arch != "powerpc":
    assert ".cold:" not in result.stdout
    split = compile_source(source, "-fno-inline", "-freorder-blocks-and-partition")
    assert split.returncode == 0, split.stderr
    for name in ("arm", "explicit_hint", "indirect_error"):
        assert name + ".cold:" in split.stdout, name
    assert "shared.cold:" not in split.stdout

    # All lines in the unlikely arm were actually sampled.
    profile = Path("observed.prof")
    profile.write_text("arm:300:100\n 0: 100\n 1: 100\n 2: 100\n")
    observed = compile_source(source, "-fno-inline", "-freorder-blocks-and-partition",
                              "-fprofile-sample-use=" + str(profile))
    assert observed.returncode == 0, observed.stderr
    # The rest of the group has no counts. Keep those functions whole too.
    for name in ("arm", "explicit_hint", "indirect_error"):
        assert name + ".cold:" not in observed.stdout, name

probe = Path("diagnostic.x")
if arch in ("x86_64", "aarch64"):
    select = r"\t(cmov[a-z]+|csel)\s"
    for condition, attribute in (("x == 11", ""), ("x == 11", "[[unlikely]]"), ("$::expect(x == 11, 0)", "")):
        probe.write_text("global u32 f(u32 x, u32 y, u32 z) { "
                         f"if ({condition}) {attribute} y = (y ^ z) + 23; return y; }}")
        r = compile_source(probe, "-fno-reorder-blocks-and-partition")
        assert r.returncode == 0, r.stderr
        assert bool(re.search(select, r.stdout)) == (not attribute and "expect" not in condition)
        # No record for f. Keep the existing if-conversion decision.
        r = compile_source(probe, "-fprofile-sample-use=" + str(profile))
        assert r.returncode == 0 and re.search(select, r.stdout), r.stderr

    # An invariant on an unlikely arm runs less often than the preheader.
    # With a profile for an unrelated function, keep the usual hoist.
    probe.write_text("""global u32 motion(u32 *p, u32 n, u32 x, u32 y) {
        u32 sum = 0;
        for (u32 i = 0; i < n; ++i) {
            if (p[i] == i) [[unlikely]] p[i] = x * y;
            sum += p[i];
        }
        return sum;
    }""")
    helper = Path(__file__).parents[1] / "support" / "assembly_loop.py"
    asm = probe.with_suffix(".s")
    for flags in ([], ["-fprofile-sample-use=" + str(profile)]):
        r = compile_source(probe, "-fno-reorder-blocks-and-partition", *flags)
        assert r.returncode == 0 and "mul" in r.stdout, r.stderr
        asm.write_text(r.stdout)
        loop = subprocess.check_output([sys.executable, helper, asm, "motion", arch], text=True)
        assert ("mul" in loop) == (not flags), flags

if arch == "x86_64":
    # Neither arm can fall through after the early error call moves
    # out of line. Only the cold edge should take a second jump.
    probe.write_text("""[[noreturn, cold]] global void error(u32 x, u32 y);
    global void other(u32 x);
    global u32 scan(u32 *p, u32 y) {
        if (p[0]-- == 0) error(p[0], y + 2);
        for (;;) {
            if (p[y] == y) return p[y + 2];
            if (p[y] == 9) other(y);
            ++y;
        }
    }""")
    r = compile_source(probe, "-freorder-blocks-and-partition")
    assert r.returncode == 0 and "scan.cold:" in r.stdout, r.stderr
    hot = r.stdout.split("\nscan:\n")[1].split("\n.size ")[0]
    cold = r.stdout.split("\nscan.cold:\n")[1].split("\n.size ")[0]
    for dest in re.findall(r"\tjmp\s+(\S+)", hot):
        assert dest + ":" in cold, dest

# A jump to the cold part takes as much room as a trap or a lone call.
probe.write_text("""global u32 table[4];
[[noreturn, cold]] global void fail(u32 x);
global u32 trapped(u32 i) { if (i >= 4) $::trap(); return table[i]; }
global u32 failed(u32 i) { if (i >= 4) fail(i); return table[i]; }""")
r = compile_source(probe, "-freorder-blocks-and-partition")
assert r.returncode == 0 and ".cold:" not in r.stdout, r.stderr + r.stdout
assert len(re.findall(r"^\t(?:ud2|brk|trap|break)\b", r.stdout, re.M)) == 1, r.stdout

for condition, yes, no in (("x", "likely", "likely"), ("$::expect(x, 0)", "likely", "unlikely")):
    probe.write_text(f"global i32 f(i32 x) {{ if ({condition}) [[{yes}]] return 1; else [[{no}]] return 0; }}")
    r = compile_source(probe)
    assert r.returncode == 0 and r.stderr.count("contradictory likelihood hints") == 1, r.stderr
    assert compile_source(probe, "-Werror").returncode
for bad in ("[[likely]] global void f() {}", "global void f() { [[unlikely(1)]] return; }",
            "global void f() { [[likely]] i32 n = 0; }"):
    probe.write_text(bad)
    assert compile_source(probe).returncode, bad
