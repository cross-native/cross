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

    def build(source, label, limit=None):
        stats = path / f"{label}.stats"
        stats.unlink(missing_ok=True)
        args = [cc, "-mprofile=vr4300-o32", "-O2", "-fwhole-program",
                "-ffunction-sections", "-j4", "-S", str(source), "-o", "-"]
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
    assert oldest.stat().st_size == other.stat().st_size > 64
    # Deliberately backdate the first entry so refresh decides the LRU victim.
    os.utime(oldest, ns=(1, 1))
    check(1, limit, "1 0 1")
    assert oldest.stat().st_mtime_ns > other.stat().st_mtime_ns
    check(3, limit, "0 1 0")
    assert oldest in records() and other not in records() and size() <= limit
    check(1, limit, "1 0 1")
    check(1, 0, "")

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
