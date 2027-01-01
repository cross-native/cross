# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""An explicit stack-pointer binding is writable only in a naked body."""
from pathlib import Path
import re
import subprocess
import sys

cc, arch = sys.argv[1:]
target, sp, arg, scratch, transfer = {
    "x86_64": ("x86_64", "rsp", "rdi", "r10", r"movq\s+%\w+,\s*%rsp"),
    "aarch64": ("aarch64", "sp", "x0", "x9", r"mov\s+sp,"),
    "arm": ("armv7", "r13", "r0", "r2", r"mov\s+r13,"),
    "mips": ("mips", "sp", "a0", "v0", r"move\s+\$sp,"),
    "powerpc": ("powerpc", "r1", "r3", "r4", r"mr\s+(?:%?r)?1,"),
    "riscv": ("riscv64", "sp", "a0", "a1", r"(?:mv|addi)\s+(?:sp|x2),"),
}[arch]


def compile_case(name, source, error=None, level="-O2"):
    Path(name + ".x").write_text(source)
    result = subprocess.run([cc, "-target", target + "-linux-gnu", "-S", level, "-fstack-usage",
                             name + ".x", "-o", name + ".s"], capture_output=True, text=True)
    if error:
        assert result.returncode == 1 and error in result.stderr, (name, result.stderr)
        return
    assert result.returncode == 0, (name, result.stderr)
    return Path(name + ".s").read_text()


def stack_usage(name):
    return {line.split("\t")[0].split(":")[-1]: line.split("\t")[1:]
            for line in Path(name + ".su").read_text().splitlines()}


code = compile_case("replace", f"""
[[noinline]] static void finish() {{}}
[[naked, clobber("{scratch}")]]
global void replace(in uptr next "{arg}") {{
    register uptr cursor "{sp}";
    cursor = next;
    goto finish;
}}
[[naked, clobber("{scratch}")]]
global void balanced() {{
    register uptr cursor "{sp}";
    cursor -= 16;
    cursor += 16;
    goto finish;
}}
""")
assert re.search(transfer, code), code
entry_bytes = 8 if arch == "x86_64" else 0
usage = stack_usage("replace")
assert usage["replace"] == [str(entry_bytes), "dynamic"], usage
assert usage["balanced"] == [str(entry_bytes + 16), "static"], usage
# A function that a jump enters gets the stack as it is and can take
# over what it finds there. A label expects the entry depth.
compile_case("passed", f"""
[[noinline]] static void finish() {{}}
[[naked, clobber("{scratch}")]]
global void taken() {{
    register uptr cursor "{sp}";
    cursor += 16;
    goto finish;
}}
[[naked, clobber("{scratch}")]]
global void passed() {{
    register uptr cursor "{sp}";
    cursor -= 16;
    goto taken;
}}
""")
usage = stack_usage("passed")
assert usage["passed"] == [str(entry_bytes + 16), "static"], usage
assert usage["taken"] == [str(entry_bytes), "dynamic"], usage
compile_case("label", f"""
[[noinline]] static void finish() {{}}
[[naked, clobber("{scratch}")]]
global void other() {{
global label inside:
    goto finish;
}}
[[naked, clobber("{scratch}")]]
global void excess() {{
    register uptr cursor "{sp}";
    cursor -= 16;
    goto other::inside;
}}
""", "16 bytes still pushed")
compile_case("managed", f"""
global void managed(uptr next) {{ register uptr cursor "{sp}"; cursor = next; }}
""", f"cannot write read-only register '{sp}'")

if arch in ("riscv", "mips"):
    add = "_addi" if arch == "riscv" else "_addiu"
    compile_case("offset", f"""
[[noinline]] static void finish() {{}}
[[naked, clobber("{scratch}")]] global void offset() {{
    register uptr cursor "{sp}";
    $::{add}(cursor, cursor, -16);
    goto finish;
}}
""")
    assert stack_usage("offset")["offset"] == ["16", "static"]

if arch == "mips":
    # Only writes of the register order its reads, so the adjustment
    # behind a branch fills its delay slot.
    Path("slot.x").write_text("""
[[noinline]] static void fault() {}
[[naked, clobber("k1")]] global void slot(u32 cause "k0") {
    register uptr sp "sp";
    register u32 code "k1" = cause & 124;
    if (code != 0) goto fault;
    sp -= 16;
    *(u32 *)sp = cause;
    sp += 16;
    $::_eret();
}
""")
    code = subprocess.check_output([cc, "-mprofile=vr4300-o32", "-O2", "-S", "slot.x", "-o", "-"], text=True)
    assert re.search(r"beql\s.*\n\s+addiu\s+\$sp,\$sp,-16", code), code

if arch == "aarch64":
    code = compile_case("instruction", """
[[naked, clobber("x9", "x10")]] global void reverse(uptr next "x0") {
    register u64 top "sp";
    $::_rbit(top, next);
    $::_ret();
}
""")
    assert re.search(transfer, code), code

if arch != "x86_64":
    sys.exit(0)

for level in ("-O0", "-O2", "-Os"):
    code = compile_case("depth", """
[[naked, clobber("flags")]] global void adjusted() {
    register uptr sp "rsp";
    sp -= 16;
    $::_sub(sp, 8);
    $::_add(sp, 16);
    sp = sp + 8;
    $::_ret();
}
[[naked]] global void displaced() {
    register u64 *base "rsp";
    $::_lea(base, base[-2]);
    $::_lea(base, base[2]);
    $::_ret();
}
[[naked, clobber("memory")]] global void changed(uptr next "rdi") {
    register uptr sp "rsp", word "rax";
    $::_push(word);
    $::_mov(sp, next);
    $::_pop(word);
    $::_pop(word);
    $::_ret();
}
[[naked, clobber("flags")]] global void wide(uptr next "rdi") {
    register uptr sp "rsp";
    sp -= 1073741824;
    sp -= 1073741824;
    sp -= 1073741824;
    sp -= 1073741824;
    sp = next;
    $::_ret();
}
[[naked, clobber("flags", "memory")]] global void joined(uptr next "rdi") {
    register uptr sp "rsp", word "rax";
    // The short path can reach the pop before the unknown edge arrives.
    if (next) {
        $::_nop();
        sp = next;
    }
    $::_pop(word);
    $::_ret();
}
""", level=level)
    usage = stack_usage("depth")
    assert usage["adjusted"] == ["32", "static"], usage
    assert usage["displaced"] == ["24", "static"], usage
    assert usage["changed"] == ["16", "dynamic"], usage
    assert usage["wide"] == [str(2**32 + 8), "dynamic"], usage
    assert usage["joined"] == ["8", "dynamic"], usage
    assert "leaq\t-16(%rsp), %rsp" in code and "leaq\t16(%rsp), %rsp" in code, code

for name, decl, change in (
        ("assignment", "uptr", "sp = sp - 8;"),
        ("expression", "uptr", "sp -= 2 * 4;"),
        ("immediate", "uptr", "$::_sub(sp, 8);"),
        ("negative", "uptr", "$::_add(sp, -8);"),
        ("displacement", "u64 *", "$::_lea(sp, sp[-1]);")):
    compile_case(name, f"""
[[naked, clobber("flags")]] global void imbalance() {{
    register {decl} sp "rsp";
    {change}
    $::_ret();
}}
""", "raw stack depth is 8 bytes at $::_ret")

compile_case("above", """
[[naked]] global void above() { register uptr word "rax"; $::_pop(word); $::_ret(); }
""", "reads above the entry stack baseline")
compile_case("mismatch", """
[[naked, clobber("flags")]] global void mismatch(uptr test "rdi") {
    register uptr sp "rsp";
    if (test) sp -= 8;
    $::_ret();
}
""", "inconsistent raw stack depth")
compile_case("ordered", """
[[naked]] global void ordered(uptr next "rdi") {
    register uptr sp "rsp";
    sp = next;
    $::_fld1();
    $::_ret();
}
""", "raw x87 stack depth is 1")
