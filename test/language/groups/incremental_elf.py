# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare clean, cold, warm and edited ELF compilation with cache verification."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

cc, arch, output = sys.argv[1:]
if not Path("/proc/self/exe").is_file():
    sys.exit(77)
work = Path(output)
work.mkdir(parents=True, exist_ok=True)
target = {"x86_64": "x86_64-unknown-linux-gnu", "aarch64": "aarch64-none-elf"}[arch]
original = """[[noinline, runtime_only]] static u32 adjust(in u32 x) { return x + 3u32; }
[[export]] global u32 first(in u32 x) { return adjust(x) + 5u32; }
[[export]] global u32 second(in u32 x) { return x ^ 7u32; }
"""
literals = """[[noinline, section(".text_shared")]] global f64 scale(in f64 x) { return x * 1.1f64; }
[[noinline, section(".text_shared")]] global f64 shift(in f64 x) { return x + 1.1f64; }
[[export]] global f64 entry(in f64 x) { return scale(x) + shift(x); }
[[export]] global u32 dispatch(in u32 x, in u32 *p) {
    switch (x) {
    case 0: return p[1];
    case 1: return p[0] * p[1];
    case 2: return p[1] + p[2];
    case 3: return p[9] ^ p[2];
    case 4: return p[8] << 1;
    case 5: return p[4] & p[0];
    case 6: return p[2] | p[3];
    case 7: return p[3] - p[4];
    case 8: return p[4] ^ p[6];
    case 9: return p[5] + p[7];
    case 10: return p[6] & p[8];
    case 11: return p[7] * p[9];
    default: return 27u32;
    }
}
"""

with tempfile.TemporaryDirectory(dir=work) as tmp:
    path = Path(tmp)
    source = path / "unit.x"
    stats = path / "native.stats"
    fit_stats = path / "fit.stats"
    cache = path / "cache"

    def build(jobs, enabled, verify=False, extra=(), *, assembly=False):
        for file in (stats, fit_stats):
            file.write_text("")
        output = "unit.s" if assembly else "unit.o"
        args = [cc, "-target", target, "-O2", "-fwhole-program", "-ffunction-sections",
                "-fno-eval-calls", "-fprivate-abi", "-fipa-ra", "-fstack-usage",
                "-fasynchronous-unwind-tables", "--print-call-interfaces",
                "-S" if assembly else "-c", f"-j{jobs}", *extra]
        if enabled:
            args.append(f"-fincremental-cache={cache}")
        verify = verify or os.environ.get("CROSS_VERIFY_INCREMENTAL_CACHE") == "1"
        compiled = subprocess.run(
            [*args, source.name, "-o", output], cwd=path, capture_output=True,
            env={**os.environ, "CROSS_INCREMENTAL_CACHE_STATS": str(stats),
                 "CROSS_FIT_REUSE_STATS": str(fit_stats),
                 "CROSS_VERIFY_INCREMENTAL_CACHE": str(int(verify))})
        assert compiled.returncode == 0, compiled.stderr.decode()
        native = [tuple(map(int, line.split())) for line in stats.read_text().splitlines()]
        assert all(checked == (hits if verify else 0) for hits, _, checked in native), native
        fit = sum(int(row.split()[12]) for row in fit_stats.read_text().splitlines()
                  if row.startswith("passes\t"))
        return ((path / output).read_bytes(), (path / "unit.su").read_bytes(),
                compiled.stdout, compiled.stderr), [(h, m) for h, m, _ in native], fit

    source.write_text(original)
    clean, _, _ = build(1, False)
    cold, native, _ = build(4, True)
    assert cold == clean and native == [(0, 3)], native
    for count, verify in ((1, False), (2, True), (4, False)):
        warm, native, _ = build(count, True, verify)
        assert warm == clean and native == [(3, 0)], native

    source.write_text(original.replace("3u32", "4u32"))
    clean, _, _ = build(1, False)
    edited, native, _ = build(4, True, True)
    assert edited == clean and len(native) == 1 and 0 < native[0][0] < 3, native

    fit = ["-finline-group-growth=120", "--print-inlining"]
    clean, _, _ = build(1, False, extra=fit)
    cold, _, _ = build(4, True, extra=fit)
    warm, native, mir = build(2, True, True, fit)
    assert cold == warm == clean and native and sum(h for h, _ in native) and mir > 0, (native, mir)

    source.write_text(literals)
    clean, _, _ = build(1, False, extra=["-Os", "-fjump-tables"], assembly=True)
    assert b".cfi_startproc" in clean[0] and b".jump.table.0:" in clean[0]
    for verify in (False, True):
        actual, native, _ = build(4, True, verify, ["-Os", "-fjump-tables"], assembly=True)
        assert actual == clean and len(native) == 1, native
        if verify:
            expected = (2, 2) if arch == "x86_64" else (4, 0)
            assert native == [expected], native

    # Debug tables still require the ordinary native and invocation-local MIR
    # paths, and the option says so once.
    clean, _, _ = build(1, False, extra=[*fit, "-g"], assembly=True)
    actual, native, mir = build(4, True, True, [*fit, "-g"], assembly=True)
    note = b"cc: note: -fincremental-cache has no effect: -g is given\n"
    assert actual[:3] == clean[:3] and actual[3] == note + clean[3], actual[3]
    assert not native and mir == 0, (native, mir)

    if arch == "aarch64":
        # The callee writes the same registers in both builds. Only the
        # guaranteed zero bits above its narrow ABI result change.
        narrow = """static volatile u32 word;
[[noinline]] static u16 bits() { return (u16)(word >> 16); }
[[export]] global u32 residue(in u16 d) { return (u32)(bits() % d); }
"""
        opts = ["-Oz"]
        source.write_text(narrow)
        clean, _, _ = build(1, False, extra=opts, assembly=True)
        cold, _, _ = build(4, True, extra=opts, assembly=True)
        warm, native, _ = build(2, True, True, opts, assembly=True)
        assert warm == cold == clean and native == [(2, 0)], native
        source.write_text(narrow.replace(">> 16", ">> 8"))
        changed, _, _ = build(1, False, extra=opts, assembly=True)
        edited, native, _ = build(4, True, True, opts, assembly=True)
        assert edited == changed and native == [(0, 2)], native
        assert changed[0].count(b"\tuxth ") == clean[0].count(b"\tuxth ") + 1
