# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the inline decisions, the reported byte boundary and the ELF sizes."""
from pathlib import Path
import shutil
import subprocess
import sys

cc, target, output = sys.argv[1:]
source = Path(__file__).with_name("inline_group_growth.x")
flags = ["-target", target, "-O2", "-fno-eval-calls", "-fno-inline-functions-called-once",
         "-finline-growth-outside-loops=1000", "-fprofile-sample-use=" + str(source.with_suffix(".prof"))]


def compile(mode, budget, report=True, unit=source, options=flags):
    command = [cc, mode, *options]
    if budget is not None:
        command.append("-finline-group-growth=" + str(budget))
    if report:
        command.append("--print-inlining")
    result = subprocess.run([*command, unit, "-o", output], check=True, capture_output=True)
    assert not result.stdout
    return Path(output).read_bytes(), [line.split("\t") for line in result.stderr.decode().splitlines()]


obj, floor = compile("-c", 0)
plain, quiet = compile("-c", 0, False)
assert not quiet and plain == obj
_, assembly_report = compile("-S", 0)
assert assembly_report == floor
calls = [row for row in floor if row[0] == "inline-call"]
chosen, = [r for r in calls if r[1:3] == ["later", "expand"]]
assert int(chosen[3]) == 15 and int(chosen[4]) > 0 and int(chosen[5]) > 0
assert chosen[6:8] == ["budget", "hot"], chosen
assert len([r for r in calls if r[1:3] == ["earlier", "expand"]]) == 1
assert all(r[2] != "required_expand" for r in calls)
budget = int(chosen[4])
obj, report = compile("-c", budget)
# The fit publishes the records of its selected trial. A verbose compile
# emits the selected allowance again and reports the same records.
_, verbose = compile("-c", budget, options=[*flags, "-v"])
assert [r for r in verbose if not r[0].startswith("cc: ")] == report
chosen, = [r for r in report if r[1:3] == ["later", "expand"]]
assert chosen[6] == "taken"
rows = {r[1]: (int(r[2]), int(r[3])) for r in report if r[0] == "inline-function"}
assert "expand" in rows and all(size > 0 for estimate, size in rows.values())
reader = shutil.which("llvm-readelf") or shutil.which("readelf")
if reader:
    symbols = subprocess.check_output([reader, "-sW", output], text=True)
    sizes = {v[7]: int(v[2], 0) for line in symbols.splitlines() if len(v := line.split()) >= 8
             and v[3] == "FUNC" and v[6] != "UND"}
    assert {n: size for n, (_, size) in rows.items()} == sizes

# A batch whose ABI moves mostly coalesce leaves room for further calls.
# Check the published choice against an independently assembled object and
# ensure rejected attempts leak neither decisions nor additional diagnostics.
many = Path(output).with_suffix(".x")
many.write_text(source.read_text().split("global u32 earlier")[0] + "".join(
    f"global u32 user_{i}(in u32 value) {{ return expand(value) + {i + 1}u32; }}\n"
    for i in range(96)) +
    '[[link_name("expand.cold")]] global u32 other() { return 42u32; }\n')
ordinary = [flag for flag in flags if not flag.startswith("-fprofile-sample-use")]
_, zero = compile("-c", 0, unit=many, options=ordinary)
obj, fitted = compile("-c", 840, unit=many, options=ordinary)
plain, quiet = compile("-c", 840, False, unit=many, options=ordinary)
assert not quiet and plain == obj
record, = [r for r in fitted if r[0] == "inline-budget"]
request, allowance, floor_bytes, growth = map(int, record[1:])
def function_bytes(report):
    return sum(int(r[3]) for r in report if r[0] == "inline-function")
assert request == 840 and allowance > request, record
assert floor_bytes == function_bytes(zero)
assert growth == max(0, function_bytes(fitted) - floor_bytes) <= request
calls = [r for r in fitted if r[0] == "inline-call" and r[2] == "expand"]
# The selected allowance reproduces the fitted group without a fit.
pinned, pinned_report = compile("-c", 840, unit=many,
                                options=[*ordinary, f"-finline-group-allowance={allowance}"])
assert pinned == obj
assert pinned_report == [r for r in fitted if r[0] != "inline-budget"]
assert len(calls) == len({r[1] for r in calls}) == 96
if reader:
    symbols = subprocess.check_output([reader, "-sW", output], text=True)
    actual = sum(int(v[2], 0) for line in symbols.splitlines() if len(v := line.split()) >= 8
                 and v[3] == "FUNC" and v[6] != "UND")
    assert actual == function_bytes(fitted)

# The initial charge fits with spare room. A seed keeps it even though
# the ordinary fit above spends more. Check the bytes by direct replay.
def seeded(unit, options, cap, seed, floor):
    result, listing = compile("-c", cap, unit=unit,
                              options=[*options, f"-finline-group-seed={seed}"])
    record, = [r for r in listing if r[0] == "inline-budget"]
    requested, selected, size, delta = map(int, record[1:])
    assert requested == cap and size == floor
    assert delta == max(0, function_bytes(listing) - size) <= cap
    replay = compile("-c", cap, unit=unit,
                     options=[*options, f"-finline-group-allowance={selected}"])
    assert replay == (result, [r for r in listing if r[0] != "inline-budget"])
    return selected, delta


selected, delta = seeded(many, ordinary, request, request, floor_bytes)
assert selected == request and delta < request
assert seeded(many, ordinary, request, 0, floor_bytes) == (0, 0)
assert compile("-c", request, unit=many, options=ordinary) == (obj, fitted)
for cap in (None, 0):
    unseeded = compile("-c", cap, unit=many, options=ordinary)
    assert compile("-c", cap, unit=many, options=[*ordinary, "-finline-group-seed=840"]) == unseeded
for extra in (["-finline-group-seed=0", f"-finline-group-allowance={allowance}"],
              [f"-finline-group-allowance={allowance}", "-finline-group-seed=0"]):
    assert compile("-c", 1, unit=many, options=[*ordinary, *extra]) == (pinned, pinned_report)

# The same batch changes only a small share of this group. Check the exact
# fit after sparse repricing, with debug output and different worker counts.
sparse = Path(output).with_suffix(".sparse.x")
sparse.write_text(many.read_text() + "".join(
    f"global u32 unchanged_{i}(in u32 value) {{ return value ^ {i}u32; }}\n"
    for i in range(384)))
sparse_flags = [*ordinary, "-ffunction-sections", "-g"]
_, zero = compile("-c", 0, unit=sparse, options=sparse_flags)
serial, fitted = compile("-c", 840, unit=sparse, options=sparse_flags)
parallel, quiet = compile("-c", 840, False, unit=sparse, options=[*sparse_flags, "-j8"])
assert not quiet and serial == parallel
record, = [r for r in fitted if r[0] == "inline-budget"]
request, allowance, floor_bytes, growth = map(int, record[1:])
assert request == 840 and allowance > request, record
assert floor_bytes == function_bytes(zero)
assert growth == max(0, function_bytes(fitted) - floor_bytes) <= request

# Replaying the measured allowance as a seed bypasses sparse repricing.
assert compile("-c", request, unit=sparse,
               options=[*sparse_flags, f"-finline-group-seed={allowance}"]) == (serial, fitted)

# Doubleword shifts expand after selection on o32. On x86-64 the encoded
# operations also cost more than their nominal instruction width here.
wide = Path(output).with_suffix(".wide.x")
wide.write_text("global u64 mix(in u64 v) {\n" + "".join(
    f"v ^= v {('<<', '>>')[i % 2]} {i + 2}u64;\n" for i in range(8)) +
    "return v; }\n" + "".join(
    f"global u64 from_{i}(in u64 v) {{ return mix(v) + {i + 1}u64; }}\n"
    for i in range(8)))
wide_flags = [*ordinary, "-finline-limit=1000"]
_, zero = compile("-c", 0, unit=wide, options=wide_flags)
site = next(r for r in zero if r[0] == "inline-call" and r[2] == "mix")
budget = 5 * int(site[4])
_, fitted = compile("-c", budget, unit=wide, options=wide_flags)
record, = [r for r in fitted if r[0] == "inline-budget"]
request, allowance, floor_bytes, growth = map(int, record[1:])
assert request == budget and floor_bytes == function_bytes(zero)
assert growth == max(0, function_bytes(fitted) - floor_bytes) <= request
if target.startswith(("mips", "x86_64")):
    assert 0 < allowance < request, record

# Use the measured growth at a large allowance to force an overshoot
# on every target. The smaller allowance must still be a measured fit.
seed = 8 * int(site[4])
_, delta = seeded(wide, wide_flags, 10000, seed, floor_bytes)
assert delta > 1
selected, _ = seeded(wide, wide_flags, delta // 2, seed, floor_bytes)
assert 0 < selected < seed

# The called-once pass lists a call it inlines after the ordinary walk
# refused it.
once = Path(output).with_suffix(".once.x")
once.write_text('[[link_name("mixed")]]\nstatic u32 mixed(in u32 v) {\n' + "".join(
    f"v ^= v {('<<', '>>')[i % 2]} {i + 2}u32;\n" for i in range(24)) +
    "return v; }\nglobal u32 caller(in u32 v) { return mixed(v) + 1u32; }\n")
once_flags = ["-target", target, "-O2", "-fno-eval-calls", "-finline-limit=4"]
_, listed = compile("-c", 0, unit=once, options=once_flags)
records = [r for r in listed if r[0] == "inline-call" and r[1:3] == ["caller", "mixed"]]
assert [r[6] for r in records] == ["limit", "called-once"], records
assert records[1][3] == records[0][3] and records[1][4:6] == ["-", "-"]
assert records[1][7:] == ["-"] * 4 and not any(r[1] == "mixed" for r in listed if r[0] == "inline-function")
_, unlisted = compile("-c", 0, unit=once, options=[*once_flags, "-fno-inline-functions-called-once"])
assert [r[6] for r in unlisted if r[0] == "inline-call"] == ["limit"]

invalid = subprocess.run([cc, "-E", "--print-inlining", source], capture_output=True)
assert invalid.returncode and b"--print-inlining requires -S or -c" in invalid.stderr
