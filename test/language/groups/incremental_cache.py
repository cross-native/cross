# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise persistent MIPS function fragments, job order, fit and invalidation."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

cc, output = sys.argv[1:]
if not Path("/proc/self/exe").is_file():
    sys.exit(77)
work = Path(output)
work.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(dir=work) as tmp:
    path = Path(tmp)
    source = path / "unit.x"
    cache = path / "cache"
    original = """[[noinline]] static u32 adjust(in u32 x) { return x + 3u32; }
[[export]] global u32 first(in u32 x) { return adjust(x) + 5u32; }
[[export]] global u32 second(in u32 x) { return x ^ 7u32; }
"""
    source.write_text(original)
    flags = ["-mprofile=vr4300-o32", "-O2", "-fwhole-program", "-ffunction-sections",
             "-fno-eval-calls", "-fstack-usage"]

    def build(jobs, enabled, verify=True, extra=(), *, assembly=False):
        output = "unit.s" if assembly else "unit.o"
        args = [cc, *flags, "-S" if assembly else "-c", f"-j{jobs}", *extra]
        if enabled:
            args.append(f"-fincremental-cache={cache}")
        stats = path / "stats"
        stats.write_text("")
        fit_stats = path / "fit-stats"
        fit_stats.write_text("")
        produced = subprocess.run(
            [*args, source.name, "-o", output], cwd=path, capture_output=True,
            text=True, env={**os.environ, "CROSS_INCREMENTAL_CACHE_STATS": str(stats),
                           "CROSS_VERIFY_INCREMENTAL_CACHE": str(int(verify)),
                           "CROSS_FIT_REUSE_STATS": str(fit_stats)})
        assert produced.returncode == 0, produced.stderr
        counts = [tuple(map(int, line.split())) for line in stats.read_text().splitlines()]
        assert all(checked == (hits if verify else 0) for hits, _, checked in counts)
        return ((path / output).read_bytes(), (path / "unit.su").read_bytes(),
                produced.stdout, produced.stderr), [
            (hits, misses) for hits, misses, _ in counts]

    clean, _ = build(1, False)
    cold, counts = build(1, True)
    assert cold == clean and counts == [(0, 3)], counts
    verify_modes = (True,) if os.environ.get("CROSS_VERIFY_INCREMENTAL_CACHE") == "1" else (True, False)
    for verify in verify_modes:
        warm, counts = build(8, True, verify)
        assert warm == clean and counts == [(3, 0)], counts
    source.write_text(original.replace("3u32", "4u32"))
    clean, _ = build(8, False)
    edited, counts = build(8, True)
    assert edited == clean and counts == [(2, 1)], counts
    for extra in (["-finline-group-growth=120"], ["-fno-delayed-branch"]):
        clean, _ = build(1, False, extra=extra)
        actual, _ = build(8, True, extra=extra)
        assert actual == clean, extra

    def noted(actual, clean, reason):
        # Without an effect, the option says so once, with the reason.
        line = f"cc: note: -fincremental-cache has no effect: {reason}\n"
        return (actual[:3] == clean[:3] and actual[3].count(line) == 1 and
                actual[3].replace(line, "") == clean[3])

    for extra, reason in ((["-g"], "-g is given"),
                          (["-fno-whole-program"], "the compilation is not -fwhole-program"),
                          (["-fno-function-sections"], "-ffunction-sections is off")):
        clean, _ = build(1, False, extra=extra)
        actual, counts = build(8, True, extra=extra)
        assert noted(actual, clean, reason) and not counts, (extra, actual[3], counts)
    # A warm entry from ordinary emission also supplies the allocator's part
    # of the interface listing. The middle end supplies the current constants.
    listed, _ = build(1, False, extra=["--print-call-interfaces", "--print-inlining"])
    assert "call-interface\t" in listed[3]
    actual, counts = build(8, True, extra=["--print-call-interfaces", "--print-inlining"])
    assert actual == listed and counts == [(3, 0)], counts
    # The fit publishes its chosen trial's listings without another pass.
    fit = ["-finline-group-growth=120"]
    _, counts = build(8, True, extra=fit)
    listed, listed_counts = build(8, True, extra=[*fit, "--print-call-interfaces", "--print-inlining"])
    assert listed_counts == counts and "inline-function\t" in listed[3], listed_counts

    # A fitting trial changes two callers while leaving the other native
    # inputs intact. Reuse and verify the unchanged jobs without a directory.
    source.write_text("""[[export]] global u32 mix(in u32 x) {
    x ^= x >> 9u32;
    x ^= x << 7u32;
    return x ^ (x >> 5u32);
}
[[export]] global u32 first(in u32 x) { return mix(x) + 1u32; }
[[export]] global u32 second(in u32 x) { return mix(x) - 1u32; }
[[export]] global u32 independent(in u32 x) { return x ^ 7u32; }
""")
    growing = [*fit, "-finline-growth-outside-loops=1000",
               "--print-inlining", "--print-call-interfaces"]
    checked, counts = build(1, False, True, growing, assembly=True)
    assert len(counts) >= 2 and counts[0][0] == 0, counts
    assert any(hits and misses for hits, misses in counts[1:]), counts
    reused, _ = build(4, False, False, growing, assembly=True)
    disk, _ = build(2, True, True, growing, assembly=True)
    assert checked == reused == disk

    # The same caller MIR can read a different write summary. Keep the
    # caller and source positions fixed while changing the noinline callee.
    effects_source = """[[noinline, runtime_only]] static void handle(in u32 *p) { BODY }
[[export]] global u32 entry(in u32 *p) {
    u32 first = p[0];
    handle(p);
    return first + p[0];
}
[[export]] global u32 independent(in u32 value) { return value + 1u32; }
"""
    flags_for_fit = [*fit, "-fno-ipa-pure-const", "--print-call-interfaces", "--print-inlining"]

    def disk_mir_hits():
        rows = (path / "fit-stats").read_text().splitlines()
        return sum(int(row.split()[12]) for row in rows if row.startswith("passes\t"))

    previous = None
    for callee in ("return;", "p[0] = 7u32;"):
        source.write_text(effects_source.replace("BODY", callee.ljust(20)))
        clean, _ = build(1, False, extra=flags_for_fit, assembly=True)
        if previous is not None:
            assert clean[0] != previous
        previous = clean[0]
        edited, _ = build(2, True, extra=flags_for_fit, assembly=True)
        warm, _ = build(8, True, extra=flags_for_fit, assembly=True)
        assert edited == warm == clean
        # The pass observer requires each intermediate function, so
        # FunctionPassManager bypasses cached MIR while verifying.
        if os.environ.get("CROSS_VERIFY_MIR") == "1":
            assert disk_mir_hits() == 0
        else:
            assert disk_mir_hits() > 0

    # A different allocated clobber set invalidates the direct caller even
    # when its MIR, source coordinates and private interface stay the same.
    def change_leaf(expression):
        source.write_text(
            "[[noinline, runtime_only]] static u32 leaf(in u32 a,in const u32 *p) { return "
            + expression.ljust(110) + "; }\n"
            "[[export]] global u32 caller(in u32 a, in const u32 *p) { "
            "return (a+4u32) * (leaf(a,p)+p[0]); }\n"
            "[[export]] global u32 sibling(in u32 a) { return a + 1u32; }\n")

    for expression, expected in [("a + p[0]", (0, 3)),
                                 ("((a + p[0]) * (p[1] ^ a)) + (p[2] ^ p[3])", (1, 2))]:
        change_leaf(expression)
        clean, _ = build(1, False, extra=["-fno-ipa-modref"])
        actual, counts = build(8, True, extra=["-fno-ipa-modref"])
        assert actual == clean and counts == [expected], counts

    def check_layout_change(before, after, *, extra=()):
        assert len(before) == len(after)
        for contents in (before, after):
            source.write_text(contents)
            clean, _ = build(1, False, extra=extra)
            cold, counts = build(8, True, extra=extra)
            assert cold == clean and counts == [(0, 1)], counts
            warm, counts = build(8, True, extra=extra)
            assert warm == clean and counts == [(1, 0)], counts

    scalar = """typedef u32 Storage [[byte_order("big")]]   ;
[[export]] global u32 load_scalar(in volatile Storage *p) { return *p; }
"""
    check_layout_change(scalar, scalar.replace('"big")]]   ', '"little")]]'))
    record = """struct Header { u32 word; };
struct Packet [[byte_order("big")]]    { struct Header header; };
[[export]] global u32 load_word(in volatile struct Packet *p) { return p->header.word; }
"""
    check_layout_change(record, record.replace('"big")]]    ', '"little")]] '))
    pointer = """typedef u32 [[address_space("flat32")]] *Storage;
[[export]] global u32 *lift(in Storage p) { return p; }
"""
    named_space = '[[address_space("flat32")]]'
    check_layout_change(pointer, pointer.replace(named_space, " " * len(named_space)),
                        extra=["-mprofile=vr4300-x64"])

    # Keep the link name and source coordinates fixed. Only the driver's
    # source-name table changes on the rename and on the flag toggle.
    original_name = ('[[export, link_name("entry_symbol")]] global u32 source_before(in u32 x) '
                     '{ return x + 5u32; }\n')
    source.write_text(original_name)
    clean, _ = build(1, False, assembly=True)
    before, counts = build(8, True, assembly=True)
    assert before == clean and counts == [(0, 1)], counts
    source.write_text(original_name.replace("source_before", "source_edited"))
    clean, _ = build(1, False, assembly=True)
    after, counts = build(8, True, assembly=True)
    assert after == clean and counts == [(1, 0)], counts
    marker = b".section .cross.names,"
    before_text, before_table = before[0].split(marker)
    after_text, after_table = after[0].split(marker)
    assert before_text == after_text and before[1:] == after[1:]
    assert b'"source_before"' in before_table and b'"source_edited"' in after_table
    flag = ["-fno-emit-source-names"]
    clean, _ = build(1, False, extra=flag, assembly=True)
    disabled, counts = build(8, True, extra=flag, assembly=True)
    assert disabled == clean and counts == [(1, 0)] and disabled[0] == after_text, counts

    flag = ["-fprofile-sample-capture"]
    clean, _ = build(1, False, extra=flag, assembly=True)
    actual, counts = build(8, True, extra=flag, assembly=True)
    assert noted(actual, clean, "sample probes are inserted"), actual[3]
    assert not counts and b".debug_cross_probes" in actual[0], counts

    # Replacing a model at the same path can change a space's base or width.
    # The caches key on the user models' contents.
    model = path / "spaces.xm"
    source.write_text(pointer.replace('"flat32"', '"test_space"'))
    extra = [f"--model={model}", "-mprofile=vr4300-x64"]
    previous = None
    for base, width in ((4096, 32), (8192, 32), (8192, 16)):
        model.write_text(f'address_space "test_space" {{ bits = {width}; base = {base}; }}\n')
        clean, _ = build(1, False, extra=extra)
        assert previous is None or clean[0] != previous[0], (base, width)
        for expected in ([(0, 1)], [(1, 0)]):
            actual, counts = build(8, True, extra=extra)
            assert actual == clean and counts == expected, (base, width, counts)
        previous = clean
    # A comment is part of the contents.
    model.write_text(model.read_text() + "# edited\n")
    actual, counts = build(8, True, extra=extra)
    assert actual == previous and counts == [(0, 1)], counts

    # Functions in a shared section are kept unless they use their unit's
    # literal pool, whose contents depend on the functions emitted before.
    source.write_text("""[[noinline, section(".text_shared")]] global f64 scale(in f64 x) { return x * 1.1f64; }
[[noinline, section(".text_shared")]] global f64 shift(in f64 x) { return x + 1.1f64; }
[[noinline, section(".text_shared")]] global u32 plain(in u32 x) { return x + 9u32; }
[[export]] global f64 entry(in f64 x) { return scale(x) + shift(x); }
[[export]] global u32 count(in u32 x) { return plain(x) ^ 3u32; }
""")
    for goal, expected in (("-O2", [(0, 5)]), ("-Os", [(0, 5)])):
        clean, _ = build(1, False, extra=[goal], assembly=True)
        cold, counts = build(8, True, extra=[goal], assembly=True)
        assert cold == clean and counts == expected, (goal, counts)
        warm, counts = build(8, True, extra=[goal], assembly=True)
        pooled = clean[0].count(b"%hi(.Lcross.mips.0_0.float.0)")
        assert pooled == (2 if goal == "-Os" else 0), (goal, pooled)
        assert warm == clean and counts == [(5 - pooled, pooled)], (goal, counts)

    # The PIC header belongs to the group. Calls and data accesses use
    # the same GOT and stack sequences with or without function hits.
    source.write_text("""global u32 remote(in u32 x);
global u32 tally;
[[export]] global u32 accumulate(in u32 x) { return remote(x) + tally; }
[[export]] global u32 independent(in u32 x) { return x ^ 7u32; }
""")
    flags = ["-target", "mips-unknown-elf", "-march=mips32r2", "-mabi=o32",
             "-O2", "-fwhole-program", "-ffunction-sections", "-fstack-usage"]
    for pic in (["-mabicalls", "-mno-shared"], ["-mabicalls", "-fPIC"]):
        clean, _ = build(1, False, extra=pic, assembly=True)
        cold, counts = build(4, True, extra=pic, assembly=True)
        assert clean == cold and counts == [(0, 2)], counts
        assert b".abicalls\n.option pic2" in clean[0] and b"%call16(remote)" in clean[0]
        warm, counts = build(4, True, extra=pic, assembly=True)
        assert warm == clean and counts == [(2, 0)], counts

    # A leaf whose first GOT use comes from a far conditional edge needs
    # the ordinary group-level frame and branch-base retry.
    source.write_text(
        "[[export]] global u32 far_edge(in u32 selector) {\n"
        "    if (selector) {\n" + "        $::_nop();\n" * 32780 +
        "        return 42u32;\n    }\n    return 19u32;\n}\n")
    pic = ["-fPIC", "-O0"]
    clean, _ = build(1, False, extra=pic, assembly=True)
    assert b"%got(.L" in clean[0]
    actual, counts = build(4, True, extra=pic, assembly=True)
    assert actual == clean and not counts, counts
