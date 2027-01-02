# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Calls that pay for their own replacement stay no calls, and some leave room for later growth."""

from collections import Counter
from pathlib import Path
import subprocess
import sys

cc, target, path = sys.argv[1:]
source = Path(path)
vr4300 = target.startswith("mips")
abi = ["-mprofile=vr4300-o32"] if vr4300 else ["-target", target]

# A four-float record travels in four pieces on AArch64 and two on the
# other two interfaces. Match the price of the call and all three records,
# then add one operation. Either run alone can exhaust the O2 budget.
wide = target.startswith("aarch64")
repeat = 32 if wide else 60
lane = "a.{0} * b.{0} + a.{0}" + (" + b.{0} + a.{0}" if wide else "")
xyz = ", ".join(lane.format(field) for field in "xyz")
calls = "\n".join(f"    a = {name}(a, b);" for name in ("equal", "larger") for _ in range(repeat))
scalar_calls = "    a = scalar(a, b);\n" * 100 + "    a = growing(a, b);\n" * 3
source.write_text(f"""
struct W {{ f32 x, y, z, w; }};
static inline struct W equal(struct W a, struct W b) {{
    return (struct W){{{xyz}, a.w * b.w}};
}}
static inline struct W larger(struct W a, struct W b) {{
    return (struct W){{{xyz}, a.w * b.w + a.w}};
}}
global struct W apply(struct W a, struct W b) {{
{calls}
    return a;
}}
static inline f32 scalar(f32 a, f32 b) {{ return (a * b + b) * b + b; }}
static inline f32 growing(f32 a, f32 b) {{ return (a * b + b) * b + b + a; }}
global f32 control(f32 a, f32 b) {{
{scalar_calls}
    return a;
}}
""")


def check(free, *flags):
    result = subprocess.run(
        [cc, *abi, "-O2", *flags, "-fno-eval-calls", "-fcheck-machine-writes", "--print-inlining",
         "-S", source, "-o", source.with_suffix(".s")],
        check=True, capture_output=True, text=True,
    )
    decisions = Counter()
    for line in result.stderr.splitlines():
        row = line.split("\t")
        if row[0] != "inline-call" or row[6] not in ("taken", "expansion"):
            continue
        callee = row[2].rsplit("_", 1)[-1]
        assert int(row[8]) - int(row[9]) == {"equal": 0, "larger": 4, "scalar": 0, "growing": 4}[callee], row
        decisions[callee, row[6]] += 1
    # A leaf no larger than its call is never refused, but uses the budget.
    assert decisions["scalar", "taken"] == 100 and decisions["growing", "expansion"] == 3, decisions
    assert decisions["equal", "taken"] == repeat, decisions
    # Records do not use it, unless a limit of its own sets that aside.
    assert (0 < decisions["larger", "taken"] < repeat) if free else not decisions["larger", "taken"], decisions
    assert decisions["larger", "expansion"] > 0, decisions


check(True)
check(True, "-fno-tree-slp-vectorize")
check(False, "-finline-limit=48")


# The ordinary speed allowance is 384. One hundred helpers at five
# instructions each overflow it, even if we dispatch to just one.
table = ", ".join(f"dispatch::arm{i}" for i in range(100))
arms = "\n".join(f"arm{i}: return growing(a, b) + {i}.0f32;" for i in range(100))
source.write_text(f"""
static inline f32 growing(f32 a, f32 b) {{ return (a * b + b) * b + b + a; }}
global f32 dispatch(u32 i, f32 a, f32 b) {{
    static const label routes[100] = {{ {table} }};
    goto (routes[i % 100u32]);
{arms}
}}
""")


def dispatch(*flags):
    result = subprocess.run(
        [cc, *abi, "-O2", "-fno-inline-unit-growth", *flags, "-fcheck-machine-writes",
         "--print-inlining", "-S", source, "-o", source.with_suffix(".s")],
        check=True, capture_output=True, text=True,
    )
    return Counter(line.split("\t")[6] for line in result.stderr.splitlines()
                   if line.startswith("inline-call\tdispatch\t"))


assert dispatch()["taken"] == 100
assert dispatch("-finline-limit=48")["expansion"] > 0


# A loop with a separate jump after each handler dispatches to the same
# table. Price the calls together before any splice changes their costs.
source.write_text("""
static inline u32 mix(u32 x) { return (x + 1u32) * 5u32 ^ (x >> 2u32); }
global u32 dispatch(u32 *ops, u32 x) {
    static const label routes[4] = {dispatch::a, dispatch::b, dispatch::c, dispatch::end};
    goto routes[*ops++];
a:  x += mix(x); goto routes[*ops++];
b:  x ^= mix(x); goto routes[*ops++];
c:  x -= mix(x); goto routes[*ops++];
end: return x;
}
""")
result = subprocess.run(
    [cc, *abi, "-O2", "-finline-unit-growth=0", "-fcheck-machine-writes", "--print-inlining",
     "-S", source, "-o", source.with_suffix(".s")],
    check=True, capture_output=True, text=True,
)
benefits = [int(line.split("\t")[5]) for line in result.stderr.splitlines()
            if line.startswith("inline-call\tdispatch\t")]
assert len(benefits) == 3 and min(benefits) == max(benefits) > 0, benefits


if wide:
    # A private call that more than doubles a guard would be charged
    # to every caller. Price the guard before expanding its slow arm.
    source.write_text("""
global i32 rare(i32 *x);
static i32 slow(i32 *x) {
    *x = 100;
    if (rare(x)) {
        *x += 2;
        *x ^= 45;
        *x -= rare(x);
        *x += 31;
        return 1;
    }
    return 0;
}
static inline i32 check(i32 *x) {
    if (--*x <= 0) return slow(x);
    else return 0;
}
global i32 first(i32 *x) { return check(x); }
global i32 second(i32 *x) { return check(x); }
global i32 third(i32 *x) { return check(x); }
""")
    result = subprocess.run(
        [cc, *abi, "-O2", "-fcheck-machine-writes", "--print-inlining",
         "-S", source, "-o", source.with_suffix(".s")],
        check=True, capture_output=True, text=True,
    )
    calls = [line.split("\t") for line in result.stderr.splitlines() if line.startswith("inline-call\t")]
    guards = [row for row in calls if row[2].endswith("_check") and row[6] == "taken"]
    assert len(guards) == 3 and all(int(row[8]) < 64 for row in guards), guards

    # A small scalar result can consume record arguments in the extra
    # space allowed for independent handlers. The unit limit still applies.
    arms = "\n".join(f"arm{i}: return fold(v) + {i}u32;" for i in range(100))
    source.write_text(f"""
struct Word {{ u32 x, y; }};
static inline u32 fold(struct Word v) {{
    return v.x + v.y + v.x + v.y + v.x + v.y + v.x + v.y;
}}
global u32 dispatch(u32 i, struct Word v) {{
    static const label routes[100] = {{ {table} }};
    goto routes[i % 100u32];
{arms}
}}
""")
    assert dispatch("-finline-unit-growth=1000")["taken"] == 100
    assert dispatch("-finline-unit-growth=1")["budget"] > 0
    assert dispatch("-finline-limit=48")["expansion"] > 0


# A local PIC call forms the low address bits after loading the GOT
# page. A global call loads the target directly.
if vr4300:
    source.write_text("""
static inline u32 hidden(u32 x, u32 y) { return (x + y) ^ (x * y); }
global u32 public_fn(u32 x, u32 y) { return (x ^ y) + (x * y); }
global u32 invoke(u32 x, u32 y) {
    return hidden(x, y) + public_fn(x, y);
}
""")

    def prices(*flags):
        result = subprocess.run(
            [cc, "-target", "mips-unknown-linux-gnu", "-march=mips32r2", "-mabi=o32", "-O2",
             *flags, "-fno-eval-calls", "-fcheck-machine-writes", "--print-inlining",
             "-S", source, "-o", source.with_suffix(".s")],
            check=True, capture_output=True, text=True,
        )
        rows = (line.split("\t") for line in result.stderr.splitlines())
        return {row[2].endswith("hidden"): int(row[9]) for row in rows
                if row[:2] == ["inline-call", "invoke"] and row[6] == "taken"}

    direct = prices("-mno-abicalls")
    assert direct == prices("-mabicalls", "-mno-shared")
    pic = prices("-mabicalls")
    assert pic[True] == direct[True] + 12
    assert pic[False] == direct[False] + 8
