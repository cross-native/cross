# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Adding an unused header copy must not redirect the samples of later copies."""
from pathlib import Path
import subprocess
import sys

cc, target, directory = sys.argv[1:]
work = Path(directory)
inc = work / "src"
inc.mkdir(parents=True, exist_ok=True)
flags = ["-mprofile=vr4300-o32"] if target.startswith("mips") else ["-target", target]
# Without a budget the listing also covers functions that nothing references.
flags += ["-S", "-O2", "-fno-eval-calls", "-fno-inline-functions-called-once", "-fno-inline-unit-growth",
          "-finline-limit=1", "-finline-hot-limit=200", "--print-inlining",
          "-fprofile-sample-use=sample.prof", "-Isrc", "-ffile-prefix-map=src=./lib/./dir%"]


def compile_profile(profile, *units, extra=()):
    (work / "sample.prof").write_text(profile)
    result = subprocess.run([cc, *flags, *extra, *units, "-o", "out.s"], cwd=work,
                            capture_output=True, text=True, check=True)
    return result.stderr.splitlines()


(work / "mix.x").write_text("""global u32 mix(in u32 x) {
    x ^= x >> 9u32;
    x *= 31337u32;
    x ^= x << 7u32;
    x *= 17u32;
    x ^= x >> 5u32;
    x *= 45u32;
    return x ^ (x << 13u32);
}
""")
header = """global u32 mix(in u32 x);
namespace aux {
[[always_inline]] static u32 relay(in u32 x) {
    return mix(x) + x;
}
}
"""
(inc / "ops.x").write_text(header)
for name in ("first", "second"):
    (work / (name + ".x")).write_text(f"""#include <ops.x>
global u32 {name}(in u32 x) {{
    return aux::relay(x);
}}
""")
units = ["mix.x", "early.x", "first.x", "second.x"]
names = """first:10000:10000
 1: aux::relay:10000
  1: 10000
second:10000:10000
 1: aux::relay.1:10000
  0: 10000
  1: 0
"""
identity = "@lib%2Fdir%25%2Fops.x/aux%3A%3Arelay"
tag = f"  !CrossFunctionId: {identity}\n"
ids = names.replace("second:", tag + "second:") + tag
plain = ["-mmangling=plain", "-finline-group-growth=200"]
early = work / "early.x"
early.write_text("")
baseline = compile_profile(names, *units, extra=plain)
calls = [line.split("\t") for line in baseline if line.startswith("inline-call")]
assert [(r[1], r[2], r[6]) for r in calls] == [("first", "mix", "taken"), ("second", "mix", "cold")], calls
assert compile_profile(ids, *units, extra=plain) == baseline
early.write_text("#include <ops.x>\n")
moved = compile_profile(names, *units, extra=plain)
assert any(r.startswith("inline-call\tfirst\tmix\t") and "\tlimit\t" in r for r in moved), moved
for debug in ([], ["-g"]):
    assert compile_profile(ids, *units, extra=plain + debug) == baseline
    # The default static mangling decorates the sanitized local name with a unit hash.
    default = ids.replace("aux%3A%3Arelay", "aux__relay")
    assert compile_profile(default, *units, extra=debug + plain[1:]) == baseline

# The symbol of a global definition may become local under whole-program compilation.
(work / "exports").write_text("second\n")
internal = ids.replace("first:", "old:").replace("second:", " !CrossFunctionId: @first.x/first\nlater:")
internal += " !CrossFunctionId: second\n"
whole = ["-mmangling=plain", "-fwhole-program", "-fwhole-program-exports=exports"]
for debug in ([], ["-g"]):
    rows = compile_profile(internal, *units, extra=whole + debug)
    assert any(r.startswith("inline-call\tfirst\tmix\t") and "\ttaken\thot\t" in r for r in rows), rows
    assert any(r.startswith("inline-call\tsecond\tmix\t") and "\tcold\t" in r for r in rows), rows

# A shared root reaches both out-of-line copies, even with an unrelated display name.
(inc / "ops.x").write_text(header.replace("always_inline", "noinline"))
root = f"old.5:10000:10000\n 1: 10000\n !CrossFunctionId: {identity}\n"
rows = compile_profile(root, *units, extra=plain[:1])
hot = [r.split("\t")[1] for r in rows if "\tmix\t" in r and "\ttaken\thot\t" in r]
assert hot == ["aux::relay", "aux::relay.1", "aux::relay.2"], rows
stale = root.replace(" 1: 10000", " 9: 1\n 10: 1")
rows = compile_profile(stale, *units, extra=plain[:1])
notes = [r for r in rows if "profile-mismatch" in r]
assert len(notes) == 1 and identity in notes[0] and not any("\ttaken\thot\t" in r for r in rows), rows

# An explicit numeric suffix is part of the name. Only a suffix assigned
# by the local mangling rule disappears from the identity.
(work / "exact.x").write_text("""global u32 mix(in u32 x);
[[noinline, link_name("keep.17")]] static u32 own(in u32 x) {
    return mix(x) + x;
}
global u32 entry(in u32 x) { return own(x); }
""")
rows = compile_profile(root.replace(identity, "@exact.x/keep.17"), "mix.x", "exact.x", extra=plain[:1])
assert any(r.startswith("inline-call\tkeep.17\tmix\t") and "\ttaken\thot\t" in r for r in rows), rows

# The x86-64 specializer copies the original line identity. Inspect the
# actual block counts of both the origin and the surviving constant copy.
if target.startswith("x86_64"):
    (work / "clone.x").write_text(Path(__file__).with_name("call_cloning.x").read_text())
    samples = " 0: 98765\n 1: 98765\n 2: 98765\n 4: 98765\n"
    compile_profile("old:98765:98765\n" + samples + " !CrossFunctionId: @clone.x/__cross_group_clone_target\n",
                    "clone.x", extra=["-O3"])
    asm = (work / "out.s").read_text()
    for suffix in ("", ".const.0_1"):
        body = asm.split("\n__cross_group_clone_target" + suffix + ":\n")[1].split(".popsection")[0]
        assert ".8byte 98765\n" in body, body
