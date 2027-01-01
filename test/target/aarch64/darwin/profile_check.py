# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the platform profile, code and metadata without an external toolchain."""
from pathlib import Path
import re
from struct import iter_unpack
import subprocess
import sys

sys.dont_write_bytecode = True
from objects import Object, run

cc, assembler = sys.argv[1:3]
target = "arm64-apple-darwin"
base = [cc, "-target", target, "-O2", "-fcheck-machine-writes"]
text = "__TEXT,__text"

Path("layout.x").write_text("""
global i32 sum(i64 a, i64 b, i64 c, i64 d, i64 e, i64 f, i64 g, i64 h,
               i8 i, i16 j, i8 k, i32 l) { return i + j + k + l; }
global i8 small(i32 a) { return (i8)a; }
global i16 pass(i16 a);
global i32 caller(i32 a) { return pass((i16)a) + 1; }
global i32 leaf(i32 i) { volatile i32 a[30]; a[i] = i; return a[i]; }
global i32 big(i32 i) { volatile i32 a[13000]; a[i] = i; return a[i]; }
typedef u8 pair [[vector_size(2)]];
struct byte { u8 value; };
struct three { i32 a, b, c; };
global i32 packed(i64 a, i64 b, i64 c, i64 d, i64 e, i64 f, i64 g, i64 h,
                  i8 i, pair j, i8 k, struct byte l, i8 m, struct three n, i8 o) {
    return i + j[0] + k + l.value + m + n.c + o;
}
""")
run(*base, "-mabi=apple", "-S", "layout.x", "-o", "layout.s")
code = Path("layout.s").read_text()
assert not re.search(r"\b[wx]18\b", code)
assert re.findall(r"\[sp(?:, #(\d+))?\]", code.split("_small:")[0]) == ["", "2", "4", "8"]
assert "sxtb w0, w0" in code and "sxth w0, w0" in code
assert "stp x29, x30" in code and "mov x29, sp" in code
leaf = code.split("_leaf:")[1].split("_big:")[0]
assert "sp, #128" in leaf and "sub sp," not in leaf
assert code.count("sub sp, sp, #16384") == code.count("str xzr, [sp]") == 3
run(*base, "-mabi=darwinpcs", "-c", "layout.x", "-o", "layout.o")
run(assembler, "-target", target, "layout.s", "-o", "via.o")
assert Path("layout.o").read_bytes() == Path("via.o").read_bytes()

# The final leaf takes its stack arguments relative to the incoming sp.
# Decode the unsigned immediate loads to check the byte offsets in the object.
obj = Object("layout.o")
start = obj.symbols["_packed"][3]
offsets = sorted(((word >> 10) & 4095) << (word >> 30)
                 for word, in iter_unpack("<I", obj.sections[text][2][start:])
                 if word & 0x3f0003e0 == 0x390003e0)
assert offsets == [0, 4, 8, 16, 24, 40, 48], offsets

Path("custom.xm").write_text("""
abi "custom" {
    inherits = "aapcs64_darwin";
    promote_stack = false;
    variadic_stack_slot_bytes = 16;
}
""")
run(*base, "--model=custom.xm", "-mabi=custom", "-mno-red-zone",
    "-S", "layout.x", "-o", "custom.s")
assert "sub sp," in Path("custom.s").read_text().split("_leaf:")[1].split("_big:")[0]
Path("bad.xm").write_text(Path("custom.xm").read_text().replace("= 16;", "= 3;"))
bad = subprocess.run([*base, "--model=bad.xm", "--print-abis"], capture_output=True)
assert bad.returncode and b"variadic_stack_slot_bytes" in bad.stderr

Path("features.x").write_text("""
[[thread_local]] global i32 initialized = 7;
[[thread_local]] global i32 zero;
[[weak]] global i32 weak_value = 2;
[[visibility("hidden")]] global i32 hidden = 1;
[[constructor]] global void init() { hidden = initialized; }
[[destructor]] global void fini() { zero = hidden; }
[[noinline]] global T add<T>(T a) { return a + a; }
global i32 use(i32 a) { return add::<i32>(a + initialized + zero); }
""")
run(*base, "-c", "features.x", "-o", "plain.o")
run(*base, "-g", "-funwind-tables", "-c", "features.x", "-o", "features.o")
obj = Object("features.o")
assert obj.sections[text] == Object("plain.o").sections[text]
assert obj.sections["__DATA,__thread_data"] == (17, 2, b"\x07\0\0\0")
assert obj.sections["__DATA,__thread_bss"] == (18, 2, 4)
assert obj.sections["__DATA,__thread_vars"] == (19, 3, bytes(48))
assert obj.relocs["__DATA,__thread_vars"] == [
    (40, 0, 6, "_zero$tlv$init"), (24, 0, 6, "__tlv_bootstrap"),
    (16, 0, 6, "_initialized$tlv$init"), (0, 0, 6, "__tlv_bootstrap")]
assert {8, 9} <= {r[1] for r in obj.relocs[text]}
for kind, flags in [("init", 9), ("term", 10)]:
    section = "__DATA,__mod_" + kind + "_func"
    assert obj.sections[section][:2] == (flags, 3)
    assert len(obj.relocs[section]) == 1 and obj.relocs[section][0][:3] == (0, 0, 6)
assert obj.symbols["_weak_value"][2] & 128 and obj.symbols["_add::<i32>"][2] & 128
assert obj.symbols["_hidden"][0] == 31
assert obj.sections["__TEXT,__eh_frame"][2]
assert obj.sections["__DWARF,__debug_info"][0] == 0x2000000
assert obj.sections["__DWARF,__debug_line"][2]
