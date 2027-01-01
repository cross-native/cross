# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import collections
import csv
from pathlib import Path
import struct
import subprocess
import sys

cc, ld, output = map(lambda name: Path(name).resolve(), sys.argv[1:])
inputs = Path(__file__).resolve().parent
source = inputs / "probe_map.x"
expected = inputs / "probe_map.prof"
output.mkdir(parents=True, exist_ok=True)


def run(*args):
    command = tuple(map(str, args))
    result = subprocess.run(command, cwd=output, text=True, capture_output=True)
    assert result.returncode == 0, (command, result.stderr, result.stdout)
    return result


def compile_object(name, file=source, *flags, module="fixture"):
    # The recorded addresses belong to code that keeps both complements.
    return run(cc, "-mprofile=vr4300-o32", "-O2", "-ffunction-sections", "-fno-eval-calls", "-fno-tree-bit-ccp",
               f"-fprofile-sample-module={module}", *flags, "-c", file, "-o", f"{name}.o")


def link(name, *flags, entry="probe_entry", object_name=None):
    return run(ld, "-m", "elf32btsmip", "-e", entry, *flags,
               f"{object_name or name}.o", "-o", f"{name}.elf")


def dump(name):
    rows = run(ld, "--dump-sample-probes", f"{name}.elf").stdout.splitlines()
    assert rows[0] == "# cross sample probes v2"
    return list(csv.DictReader(rows[1:], delimiter="\t"))


def loaded(name):
    data = (output / f"{name}.elf").read_bytes()
    assert data[4:6] == bytes((1, 2))
    table = struct.unpack_from(">I", data, 28)[0]
    entry_size, count = struct.unpack_from(">HH", data, 42)
    return [(vma, lma, memory, flags, align, data[offset:offset + size])
            for i in range(count) for kind, offset, vma, lma, size, memory, flags, align
            in (struct.unpack_from(">8I", data, table + i * entry_size),) if kind == 1]


def sections(name):
    data = (output / f"{name}.elf").read_bytes()
    table = struct.unpack_from(">I", data, 32)[0]
    entry_size, count, strings_index = struct.unpack_from(">HHH", data, 46)
    strings = struct.unpack_from(">I", data, table + strings_index * entry_size + 16)[0]
    result = {}
    for i in range(1, count):
        name, _, flags = struct.unpack_from(">III", data, table + i * entry_size)
        at = strings + name
        end = data.index(0, at)
        result[data[at:end].decode()] = flags
    return result


def replay(rows, fingerprints=False):
    pcs = {}
    for row in (inputs / "probe_map.pcs").read_text().splitlines():
        pc, count, *_ = row.split()
        pcs[int(pc, 16)] = int(count)
    roots = collections.defaultdict(dict)
    for row in rows:
        pc, size = int(row["pc"], 16), int(row["size"])
        root = roots[row["root"]]
        root["identity"] = row["identity"]
        root["checksum"] = row["checksum"]
        if row["kind"] == "root":
            root["total"] = sum(count for address, count in pcs.items() if pc <= address < pc + size)
            root["head"] = pcs[pc]
        if row["kind"] not in ("block", "call"):
            continue
        context = root
        for frame in filter(None, row["path"].split(";")):
            call, name, identity, checksum = frame.split(",")
            context = context.setdefault("children", {}).setdefault(int(call), {
                "name": name, "identity": identity, "checksum": checksum,
            })
        counts = context.setdefault("counts", collections.Counter())
        counts[int(row["probe"]), row["target"], row["fingerprint"] if row["kind"] == "block" else ""] += pcs[pc]

    def emit(name, record, indent="", call=None):
        if call is None:
            yield f'{name}:{record["total"]}:{record["head"]}'
        else:
            yield f'{indent}{call}: {name}:{sum(record["counts"].values())}'
        body = indent + " "
        for (probe, target, code), count in sorted(record.get("counts", {}).items()):
            key = f"{probe}.{code}" if fingerprints and code else probe
            yield f"{body}{key}: {count}" + (f" {target}:{count}" if target else "")
        for site, child in sorted(record.get("children", {}).items()):
            yield from emit(child["name"], child, body, site)
        if call is None:
            yield f"{body}!CrossProbeVersion: 1"
        yield f'{body}!CrossFunctionId: {record["identity"]}'
        yield f'{body}!CFGChecksum: {record["checksum"]}'

    return "".join(line + "\n" for name, record in sorted(roots.items()) for line in emit(name, record))


capture = "-fprofile-sample-capture"
use = f"-fprofile-sample-use={expected}"
compile_object("plain", source, "-g")
compile_object("capture", source, "-g", capture)
link("plain")
link("capture")
assert loaded("plain") == loaded("capture")
assert sections("capture") == {**sections("plain"), ".debug_cross_probes": 0}
rows = dump("capture")
assert replay(rows) == expected.read_text()
assert {row["path"].split(",")[0] for row in rows if row["path"]} == {"2", "3"}
assert any(row["mark"] == "slot" for row in rows)
assert any(row["copy"] == "2" for row in rows)
def profile(name, *counts):
    return run(ld, "--print-sample-profile", f"{name}.elf", *(f"--sample-counts={each}" for each in counts)).stdout


assert profile("capture", inputs / "probe_map.pcs") == replay(rows, fingerprints=True)
assert ".debug_info" in sections("capture")
for name, option in [("stripped", "--strip-all"), ("no-debug", "--strip-debug")]:
    link(name, option, object_name="capture")
    assert dump(name) == rows
    assert ".debug_info" not in sections(name)
    assert (".symtab" in sections(name)) == (option == "--strip-debug")

run(ld, "-m", "elf32btsmip", "-r", "capture.o", "-o", "partial.o")
link("partial")
assert dump("partial") == rows
compile_object("no-slots", source, capture, "-fno-delayed-branch")
link("no-slots")
assert all(row["mark"] == "anchor" for row in dump("no-slots"))
assert {row["checksum"] for row in dump("no-slots")} == {row["checksum"] for row in rows}


# The first byte has the same profile when a later field gives its
# container stronger alignment. Check both a store and a load.
def byte_profile(name, tail):
    unit = output / f"{name}.x"
    unit.write_text(f"struct Header {{ u8 data[4]; {tail} rest; }};\n"
                    "global u8 probe_entry(struct Header *dst, const struct Header *src) {\n"
                    "    dst->data[0] = src->data[0];\n"
                    "    return dst->data[0];\n"
                    "}\n")
    compile_object(name, unit, capture)
    link(name)
    return {row["checksum"] for row in dump(name)}


assert byte_profile("narrow", "u8") == byte_profile("wide", "u32")

# Two images share an address. A run names the one that it had in memory.
renamed = output / "second.x"
renamed.write_text(source.read_text().replace("probe", "other"))
compile_object("first", source, capture)
compile_object("second", renamed, capture)
(output / "images.x").write_text("".join(
    f"image {name} (.v = 0x80001000) {{ text {{ *{name}.o(.text .text.*) }}; data {{ *{name}.o(.data* .sdata* .rodata* .bss* .sbss*) }}; }}\n"
    for name in ("first", "second")))
run(ld, "-m", "elf32btsmip", "-e", "probe_entry", "-T", "images.x", "first.o", "second.o", "-o", "images.elf")
starts = {row["root"]: int(row["pc"], 16) for row in dump("images") if row["kind"] == "root"}
assert starts["probe_entry"] == starts["other_entry"]
(output / "run.txt").write_text(f"# address count\n\n{starts['probe_entry']:#x} 3\n{starts['other_entry']:x} 4 9\n")
heads = {name: [line for line in profile("images", f"run.txt,images={name}").splitlines() if line[0] != " "]
         for name in ("first", "second", "first:second.text")}
first, second = (f"{name}:7:7" for name in ("probe_entry", "other_entry"))
assert first in heads["first"] and second not in heads["first"], heads
assert second in heads["second"] and first not in heads["second"], heads
assert {first, second} <= set(heads["first:second.text"]), heads
assert profile("images", "run.txt") == ""
assert "other_entry:14:14" in profile("images", "run.txt,images=second", "run.txt,images=second").splitlines()
for arguments, message in (((), "expects one linked ELF image"),
                           (("--sample-counts=run.txt,images=third",), "no code of an image 'third'"),
                           ((f"--sample-counts={source}",), "line 1: expected an address and a count")):
    failed = subprocess.run((str(ld), "--print-sample-profile", "images.elf", *arguments), cwd=output, text=True,
                            capture_output=True)
    assert failed.returncode and message in failed.stderr, failed

compile_object("overlay", source, capture, module="another-image")
link("overlay")
assert all(",@another-image/mix_probe," in row["path"]
           for row in dump("overlay") if row["path"])

cold = inputs / "hot_cold.x"
compile_object("cold", cold, capture, f"-fprofile-sample-use={inputs / 'hot_cold.prof'}")
link("cold", entry="test_entry")
cold_rows = dump("cold")
hot_roots = {(row["identity"], row["checksum"]) for row in cold_rows if row["kind"] == "root"}
cold_roots = {(row["identity"], row["checksum"]) for row in cold_rows if row["kind"] == "cold"}
assert len(cold_roots) == 8 and cold_roots < hot_roots

result = compile_object("profiled", source, use, "-v")
assert "2 matched roots, 0 stale roots, 2 matched inline records" in result.stderr
link("profiled", f"--sample-profile={expected}", "--print-section-order=order.ld")
order = (output / "order.ld").read_text()
assert 'source("probe_entry")' in order or ".text.probe_entry" in order

edited = output / "edited.x"
edited.write_text(source.read_text().replace("^ 7u32", "^ 9u32"))
result = compile_object("edited", edited, use)
assert "stale sample probe record for probe_entry / 2 @fixture/mix_probe" in result.stderr
assert "stale sample probe record for probe_entry / 3 @fixture/mix_probe" in result.stderr
edited.write_text(edited.read_text().replace("record_probe(second)", "record_probe(second + 1u32)"))
result = compile_object("changed-root", edited, use)
assert "stale sample probe record for probe_entry (expected checksum" in result.stderr
result = link("changed-root", f"--sample-profile={expected}")
assert "stale sample probe record for probe_entry in changed-root.o" in result.stderr
# A stale record is a note, for -Werror too.
result = compile_object("changed-root", edited, use, "-Werror")
assert "note: stale sample probe record for probe_entry" in result.stderr and "warning:" not in result.stderr
assert "stale sample probe" not in compile_object("changed-root", edited, use, "-Wno-profile-mismatch").stderr

# With fingerprints the same changes, and a block that moves every later
# probe, keep their counts, for the linker too.
prints = output / "prints.prof"
prints.write_text(replay(rows, fingerprints=True))
edited.write_text(edited.read_text().replace(
    "    const u32 first", "    if (value == 0u32) probe_sink = 5u32;\n    const u32 first"))
result = compile_object("matched", edited, f"-fprofile-sample-use={prints}", "-v")
assert "stale sample probe record" not in result.stderr
assert "2 matched roots, 0 stale roots, 2 matched inline records, 0 stale inline records" in result.stderr
result = link("matched", f"--sample-profile={prints}", "--print-section-order=matched.ld")
assert "stale sample probe record" not in result.stderr
assert (output / "matched.ld").read_text().count("probe_entry") == order.count("probe_entry")

stale = output / "stale.prof"
stale.write_text("\n".join(line.split(":")[0] + ": 0" if "!CFGChecksum" in line else line
                           for line in expected.read_text().splitlines()) + "\n")
result = compile_object("stale", source, "-g", f"-fprofile-sample-use={stale}")
assert result.stderr.count("stale sample probe record") == 2
result = link("stale", f"--sample-profile={stale}")
assert result.stderr.count("stale sample probe record") == 2
assert loaded("stale") == loaded("plain")

inline_source = inputs.parents[1] / "middle" / "inline_profile.x"
compile_object("inline-capture", inline_source, capture, "-fno-inline")
link("inline-capture", entry="test_entry")
inline_rows = dump("inline-capture")
site, = (row for row in inline_rows if row["root"] == "hot_once" and
         row["kind"] == "call" and row["target"] == "scramble")
profile = (
    f'hot_once:200:100\n 1: 100\n {site["probe"]}: 100 scramble:100\n'
    f' !CrossProbeVersion: 1\n !CrossFunctionId: hot_once\n !CFGChecksum: {site["checksum"]}\n'
)
foreign = (
    "other_unit:100000:100000\n 1: 100000\n"
    " !CrossProbeVersion: 1\n !CrossFunctionId: other_unit\n !CFGChecksum: 1\n"
)
for name, text, taken in (
    ("local-working-set", profile, True),
    ("whole-working-set", profile + foreign, False),
    ("common-working-set", "!CrossWorkingSet: 990:100\n" + profile + foreign, True),
):
    samples = output / (name + ".prof")
    samples.write_text(text)
    # Small static limits, so that only a hot call grows its caller.
    result = compile_object(name, inline_source, f"-fprofile-sample-use={samples}", "--print-inlining",
                            "-finline-limit=36", "-finline-growth-outside-loops=8")
    decisions = [line.split("\t") for line in result.stderr.splitlines()
                 if line.startswith("inline-call\thot_once\tscramble\t")]
    assert any(record[6] == "taken" for record in decisions) == taken, decisions
