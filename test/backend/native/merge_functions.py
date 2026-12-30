# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check address policy in the symbol table and in a running program."""
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys

cc, clang, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
machine, abi, options, emu, entry = {
    "x86_64": ("x86_64-linux-gnu", "sysv_abi", [], "x86_64",
               "call test_main\nmov %eax,%edi\nmov $60,%eax\nsyscall"),
    "aarch64": ("aarch64-linux-gnu", "aapcs64", [], "aarch64", "bl test_main\nmov x8,#93\nsvc #0"),
    "mips": ("mips-linux-gnu", "o32", ["-march=vr4300"], "mips",
             ".set noreorder\njal test_main\naddiu $sp,$sp,-32\nmove $4,$2\nli $2,4001\nsyscall"),
    "arm": ("arm-linux-gnueabihf", "aapcs_vfp", [], "arm", "bl test_main\nmov r7,#1\nsvc #0"),
    "powerpc": ("powerpc-linux-gnu", "sysv_ppc", [], "ppc", "stwu 1,-32(1)\nbl test_main\nli 0,1\nsc"),
}[arch]
flags = [cc, "-target", machine, "-mabi=" + abi, *options, "-fno-eval-calls", str(source)]
for extra, table, exported in [
        (["-O0"], False, False), (["-O2"], False, False),
        (["-Os", "-fwhole-program", "-fno-merge-functions"], False, False),
        (["-O1", "-fwhole-program"], True, False),
        (["-O2", "-fwhole-program", "-g"], True, False),
        (["-Os", "-fmerge-functions=all"], True, True)]:
    text = sp.check_output([*flags, *extra, "-S", "-o", "-"], text=True)
    def alias(name):
        return re.search(r"^\.set\s+(?:__cross_static_\d+_)?" + name + r"\s*,", text, re.M) is not None
    assert (alias("advance") or alias("increment")) == table, extra
    assert (alias("right") or alias("left")) == exported, extra
    assert not alias("separate") and not alias("distinct"), extra
    assert alias("duplicate") == exported and alias("empty_action") == exported, extra

observe = """\
typedef i32 (*Callback)(i32);
struct Slot { Callback f; };
[[noinline]] static i32 first(i32 x) { return x * 13; }
[[noinline]] static i32 second(i32 y) { return y * 13; }
[[noinline]] static i32 third(i32 z) { return z * 13; }
[[noinline]] static i32 fourth(i32 y) { return y * 13; }
static struct Slot local[] = { { first }, { second } };
[[export]] global struct Slot public_table[] = { { third }, { fourth } };
[[noinline]] static uptr erase(Callback a) { return (uptr)a; }
global i32 outside(Callback arg);
[[export]] global uptr inspect(u32 i) {
  return erase(local[i & 1].f) + (uptr)outside(second);
}
"""

cascade = """\
typedef i32 (*Unary)(i32);
struct Pair { Unary a; Unary b; };
[[noinline]] static i32 a(i32 x) {return x ^ 531;}
[[noinline]] static i32 b(i32 x) {return x ^ 531;}
[[noinline]] static i32 c(i32 x) {return a(x) + x;}
[[noinline]] static i32 d(i32 x) {return b(x) + x;}
[[export]] global i32 combine(i32 x) {return c(x)+d(x+1);}
[[noinline]] static i32 f(i32 n){ return n + 5; }
[[noinline]] static i32 g(i32 n){ return n + 5; }
[[noinline]] static i32 h(i32 n){ return n + 5; }
[[noinline]] static i32 i(i32 n){ return n + 5; }
[[noinline]] static i32 j(i32 n){ return n + 5; }
[[noinline]] static i32 k(i32 n){ return n + 5; }
static struct Pair bad = {f,g};
static struct Pair good = {h,i};
static struct Pair ok = {j,k};
[[noinline]] static i32 invoke(Unary a,i32 x) { return a ? a(x) : 4; }
[[noinline]] static i32 comp(struct Pair pair){return pair.a==pair.b;}
[[export]] global i32 run(i32 x) { return comp(bad)+invoke(x ? good.a : good.b,x)+invoke(x ? ok.a : ok.b,x); }
"""

stored = """\
typedef i32 (*Unary)(i32);
struct Pair { Unary a; Unary b; };
[[noinline]] static i32 red(i32 x) { return x + 23; }
[[noinline]] static i32 blue(i32 x) { return x + 23; }
[[noinline]] static i32 left(i32 x) { return x + 23; }
[[noinline]] static i32 right(i32 x) { return x + 23; }
[[noinline]] static i32 check(struct Pair *p) { return p->a == p->b; }
[[noinline]] static i32 use(struct Pair *p, i32 x) { return p->a(x) + p->b(x); }
[[export]] global i32 test(i32 x) {
    struct Pair a;
    struct Pair b;
    a.a = red;
    a.b = blue;
    b.a = left;
    b.b = right;
    return use(&a, x) + check(&b);
}
"""

# The comparison is inside a callee taking a record by value. Call-only
# tables of the very same type may still be folded. Equal calls reveal
# another pair at the next iteration.
for name, body, positive in (("observe", observe, ()), ("cascade", cascade, ("b", "d", "i")),
                             ("stored", stored, ("blue",))):
    trial = Path(name + ".x")
    trial.write_text(body)
    result = sp.run([*flags[:-1], str(trial), "-O2", "-fwhole-program", "-v", "-S", "-o", name + ".s"],
                    check=True, text=True, capture_output=True)
    merged = re.findall(r"cc: merged __cross_static_\d+_(\w+) into ", result.stderr)
    assert all(label in merged for label in positive), merged
    assert not ({"first", "second", "third", "fourth", "f", "g", "left", "right"} & set(merged)), merged

# The register class and signedness match. The width depends on the ABI.
width_source = source.with_name("merge_widths.x")
# The emulator's processor has no doubleword instructions.
width_flags = [*flags[:4], "-march=mips32r2", "-fno-eval-calls"] if arch == "mips" else flags[:-1]
width = sp.run([*width_flags, str(width_source), "-O2", "-fwhole-program", "-v", "-c", "-o", "width.o"],
               check=True, text=True, capture_output=True)
pairs = re.findall(r"cc: merged __cross_static_\d+_(\w+) into __cross_static_\d+_(\w+)", width.stderr)
fixed = "word" if arch in ("arm", "mips", "powerpc") else "wide"
assert len(pairs) == 1 and set(pairs[0]) == {fixed, "native_width"}, pairs

qemu = shutil.which("qemu-" + emu) or shutil.which("qemu-" + emu + "-static")
if not qemu or not shutil.which("ld.lld") or not shutil.which(clang):
    sys.exit(77)
Path("start.s").write_text(".text\n.globl _start\n_start:\n" + entry + "\n")
for name, march in (("start.o", "mips3"), ("start-width.o", "mips32r2")):
    sp.run([clang, "-target", machine,
            *(["-march=" + march, "-mabi=32", "-mno-abicalls", "-fno-pic"] if arch == "mips" else []),
            "-c", "start.s", "-o", name], check=True)
sp.run(["ld.lld", "--threads=2", "-static", "-e", "_start", "start-width.o", "width.o", "-o", "width"], check=True)
sp.run([qemu, "./width"], check=True, timeout=10)

if arch == "x86_64":
    def run_size_case(name, program, *options):
        path = Path(name + ".x")
        path.write_text(program)
        sp.run([*flags[:-1], str(path), "-Os", *options, "-c", "-o", "body.o"], check=True)
        sp.run(["ld.lld", "--threads=2", "-static", "-e", "_start", "start.o", "body.o", "-o", "test"],
               check=True)
        sp.run([qemu, "./test"], check=True, timeout=10)

    # The division expansion jumps around a sign correction. Both
    # incoming paths must reach the return after sharing an ending.
    run_size_case("division", """\
#define MINIMUM ((i128)0x80000000000000000000000000000000u128)
[[noinline]] global i128 by_four(i128 x) { return x / 4i128; }
[[noinline]] global i128 by_min(i128 x) { return x / MINIMUM; }
[[noinline]] global i128 mod_four(i128 x) { return x % 4i128; }
[[noinline]] global i128 mod_min(i128 x) { return x % MINIMUM; }
global i32 test_main() {
    if (by_min(MINIMUM) != 1i128 || by_min(5i128) != 0i128) return 1;
    if (mod_min(-7i128) != -7i128 || mod_min(9i128) != 9i128) return 2;
    if (by_four(-9i128) != -2i128 || mod_four(9i128) != 1i128) return 3;
    return 0;
}
""")

    # The shorter definition owns the constant used by both functions.
    run_size_case("literal", """\
[[noinline]] global f64 add_one(f64 x) { return x + 1.0; }
[[noinline]] global f64 product_plus_one(f64 x, f64 y) { return x * y + 1.0; }
global i32 test_main() {
    if (add_one(2.0) != 3.0) return 1;
    if (product_plus_one(2.0, 4.0) != 9.0) return 2;
    return 0;
}
""")

    # The scalar store uses VEX encoding before a shared vector copy.
    # Moving the entry to the copy would drop the store.
    run_size_case("store", """\
typedef f32 Big [[ext_vector_type(8)]];
[[noinline]] global void put_i32(i32 *dst, Big *result, Big *a) {
    *dst = 23;
    *result = *a;
}
[[noinline]] global void put_f32(f32 *dst, Big *result, Big *a, f32 value) {
    *dst = value;
    *result = *a;
}
static Big source, copy;
global i32 test_main() {
    f32 value = 0.0f32;
    source[6] = 5.0f32;
    put_f32(&value, &copy, &source, 3.0f32);
    if (value != 3.0f32) return 1;
    return copy[6] != 5.0f32;
}
""", "-march=x86-64-v3")

for opt in ("-Os", "-O2"):
    sp.run([*flags, opt, "-g", "-c", "-fwhole-program", "-o", "body.o"], check=True)
    sp.run(["ld.lld", "--threads=2", "-static", "-e", "_start", "start.o", "body.o", "-o", "test"], check=True)
    sp.run([qemu, "./test"], check=True, timeout=10)

for extra, shared in [(["-Os"], True), (["-O2"], False),
                      (["-Os", "-ffunction-sections"], False),
                      (["-Os", "-fno-merge-function-tails"], False)]:
    text = sp.check_output([*flags, *extra, "-S", "-o", "-"], text=True)
    assert (".Lcross.tail." in text) == shared, extra
    if arch == "mips" and shared:
        # The paired relocation before this return belongs to the host.
        # A second stub with an observable address needs its own entry.
        host = text.split("\nhost:\n", 1)[1].split(".size host", 1)[0]
        assert "\nempty_result:\n" in host and "\nduplicate:\n" not in host, extra

if arch == "arm":
    # A move can encode its own predicate. The second slot of an ITE
    # must not be replaced by an unconditional branch.
    Path("predicates.x").write_text("""\
[[noinline, export]] global i32 above_three(i32 x) { return x > 3; }
[[noinline, export]] global i32 above_five(i32 x) { return x > 5; }
""")
    sp.run([cc, "-target", "armv7-unknown-linux-gnueabihf", "-mabi=aapcs_vfp", "-mthumb",
            "-Os", "-c", "predicates.x", "-o", "predicates.o"], check=True)
if arch == "mips":
    for cpu in ("mips32r6", "r5900"):
        sp.run([*flags[:4], "-march=" + cpu, "-fno-eval-calls", str(source),
                "-Os", "-c", "-o", cpu + ".o"], check=True)
