# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise shared byte accounting, recency and concurrent publication."""
from concurrent.futures import ThreadPoolExecutor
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
    cache = path / "cache"
    store = cache / "cross-cache-v1"
    source = path / "unit.x"
    body = "[[export]] global u32 entry(in u32 x) { return x + %du32; }\n"

    def build(source, label, limit=None, jobs=4):
        stats = path / f"{label}.stats"
        stats.unlink(missing_ok=True)
        args = [cc, "-mprofile=vr4300-o32", "-O2", "-fwhole-program",
                "-ffunction-sections", f"-j{jobs}", "-S", str(source), "-o", "-"]
        if limit is not None:
            args += [f"-fincremental-cache={cache}", f"-fincremental-cache-size={limit}"]
        result = subprocess.run(
            args, cwd=path, capture_output=True, check=True,
            env={**os.environ, "CROSS_INCREMENTAL_CACHE_STATS": str(stats),
                 "CROSS_VERIFY_INCREMENTAL_CACHE": "1"})
        counts = stats.read_text().strip() if stats.exists() else ""
        return (result.stdout, result.stderr), counts

    def records():
        return set(store.rglob("r-*"))

    def size():
        return sum(file.stat().st_size for file in records() | set(store.rglob("inputs")))

    def check(value, limit, counts):
        source.write_text(body % value)
        clean, _ = build(source, "clean")
        actual, actual_counts = build(source, "bounded", limit)
        assert actual == clean and actual_counts == counts, (value, actual_counts)

    check(1, 1 << 32, "0 1 0")
    oldest, = records()
    check(2, 1 << 32, "0 1 0")
    other, = records() - {oldest}
    limit = size() + 64
    # Records end in variable-length integers, so similar entries can differ
    # by a few bytes; either one exceeds the slack the limit leaves.
    assert min(oldest.stat().st_size, other.stat().st_size) > 64
    assert abs(oldest.stat().st_size - other.stat().st_size) < 16
    # Deliberately backdate the first entry so refresh decides the LRU victim.
    os.utime(oldest, ns=(1, 1))
    check(1, limit, "1 0 1")
    assert oldest.stat().st_mtime_ns > other.stat().st_mtime_ns
    check(3, limit, "0 1 0")
    assert oldest in records() and other not in records() and size() <= limit
    check(1, limit, "1 0 1")
    check(1, 0, "")

    # A working set larger than the limit keeps the part that fits: a build
    # never evicts records that it wrote or read itself.
    many = path / "many.x"
    many.write_text("".join(f"[[export]] global u32 g{j}(in u32 x) {{ return x * {j+3}u32 + {j}u32; }}\n"
                            for j in range(24)))
    clean, _ = build(many, "many-clean")
    previous = cache
    cache = path / "sizing"
    build(many, "many-sizing", 1 << 32, jobs=1)
    files = [file for file in (cache / "cross-cache-v1").rglob("*") if file.is_file()]
    manifests = sum(file.stat().st_size for file in files if file.name == "inputs")
    payload = sum(file.stat().st_size for file in files if file.name.startswith("r-"))
    small = manifests + payload // 2
    cache = path / "small"
    _, cold = build(many, "many-cold", small, jobs=1)
    assert cold.split()[:2] == ["0", "24"], cold
    warm_hits = []
    for round in range(2):
        actual, warm = build(many, f"many-warm{round}", small, jobs=1)
        hits, misses, checked = map(int, warm.split())
        assert actual == clean and hits + misses == 24 and checked == hits, warm
        warm_hits.append(hits)
    assert 0 < warm_hits[0] == warm_hits[1] < 24, warm_hits
    # Records the previous build read stay too: a build that misses edited
    # functions skips their results instead of evicting what it reads next,
    # and the build after it replaces the stale records.
    text = many.read_text()
    edits = (1, 6, 13, 20)
    for j in edits:
        text = text.replace(f"x * {j+3}u32 + {j}u32;", f"x * {j+3}u32 - {j}u32;")
    many.write_text(text)
    clean, _ = build(many, "edited-clean")
    edited_hits = []
    for round in range(3):
        actual, counts = build(many, f"edited{round}", small, jobs=1)
        hits, misses, checked = map(int, counts.split())
        assert actual == clean and hits + misses == 24 and checked == hits, counts
        edited_hits.append(hits)
    assert warm_hits[0] - len(edits) <= edited_hits[0] == edited_hits[1] < warm_hits[0], edited_hits
    assert edited_hits[2] == warm_hits[0], (edited_hits, warm_hits)
    cache = previous

    # Force accounting recovery and exercise one directory with four
    # simultaneous writers. Each compiles an immutable input and compares
    # both the first and the repeated cached output to a clean result.
    (store / ".size").unlink()
    (store / ".pending").write_text("interrupted writer")
    sources = []
    for i in range(4):
        unit = path / f"unit{i}.x"
        unit.write_text("".join(
            f"[[export]] global u32 f{j}(in u32 x) {{ return x * {i+j+1}u32; }}\n"
            for j in range(12)))
        sources.append(unit)

    def writer(item):
        i, unit = item
        clean, _ = build(unit, f"clean{i}")
        for _ in range(3):
            actual, _ = build(unit, f"writer{i}", limit)
            assert actual == clean, unit

    with ThreadPoolExecutor(max_workers=4) as workers:
        list(workers.map(writer, enumerate(sources)))

    assert size() <= limit
    assert not (store / ".pending").exists()
