# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Round-trip a versioned DSO through the linker."""
from pathlib import Path
import shutil
import subprocess
import sys

cc, ld, arch = sys.argv[1:]
work = Path.cwd()
readelf = shutil.which("readelf") or shutil.which("llvm-readelf")
if not readelf:
    sys.exit(77)


def run(*cmd):
    return subprocess.check_output(cmd, cwd=work, text=True)


def inspect(image):
    text = run(readelf, "-W", "-d", "-l", "-r", "-V", image)
    assert "TEXTREL" not in text
    return text


def compile_unit(name, mode, code):
    (work / (name + ".x")).write_text(code)
    run(cc, *flags, mode, "-O2", "-c", name + ".x", "-o", name + ".o")


(work / "exports").write_text("LIB_1 { global: data; compute; local: *; };")
variants = [["-target", "armv7-unknown-linux-gnueabihf", state] for state in ["-marm", "-mthumb"]]
relocs = ["R_ARM_JUMP_SLOT", "R_ARM_GLOB_DAT", "R_ARM_TLS_DESC", "R_ARM_TLS_TPOFF32"]
relative = "R_ARM_RELATIVE"
loader = "ld-linux-armhf.so.3"
if arch == "powerpc":
    variants = [["-target", "powerpc-unknown-linux-gnu", "-mabi=sysv_ppc"]]
    relocs = ["R_PPC_JMP_SLOT", "R_PPC_GLOB_DAT", "PPC_GOT", "R_PPC_TPREL32"]
    relative = "R_PPC_RELATIVE"
    loader = "ld.so.1"
if arch == "mips":
    variants = [["-target", cpu + "-unknown-linux-gnu", "-march=mips32r2", "-mabi=32"]
                for cpu in ["mips", "mipsel"]]
    variants += [["-target", cpu + "-unknown-linux-gnu", "-march=mips64r2", "-mabi=64"]
                 for cpu in ["mips64", "mips64el"]]
    relative = "R_MIPS_REL32"

for flags in variants:
    compile_unit("local", "-fPIE", """
global i32 number = 42;
global i32 *const pointer = &number;
global i32 _start() { return *pointer; }
""")
    run(ld, "-pie", "local.o", "-o", "local")
    image = inspect("local")
    assert "INTERP" not in image and relative in image
    if arch == "mips":
        wide = "-mabi=64" in flags
        loader = "/lib64/ld.so.1" if wide else "/lib/ld.so.1"
        relocs = ["MIPS_LOCAL_GOTNO", "MIPS_GOTSYM", "R_MIPS_TLS_TPREL" + ("64" if wide else "32")]
        assert "MIPS_LOCAL_GOTNO" in image and "MIPS_GOTSYM" in image
        if wide:
            assert "R_MIPS_64" in image and ".rel.dyn" in image
    compile_unit("lib", "-fPIC", """
global i32 data = 6;
[[thread_local]] global i32 count = 2;
[[thread_local, tls_model("global-dynamic")]] global i32 extra = 1;
i32 adjust(i32 a);
global i32 compute(i32 a) { return adjust(a) + count + data + extra; }
""".replace(', tls_model("global-dynamic")', '' if arch != "arm" else ', tls_model("global-dynamic")'))
    run(ld, "-shared", "--version-script=exports", "-soname", "libx.so", "lib.o", "-o", "libx.so")
    lib = inspect("libx.so")
    assert "LIB_1" in lib and "INTERP" not in lib
    for kind in relocs:
        assert kind in lib
    compile_unit("main", "-fPIE", """
i32 compute(i32 a);
i32 data;
global i32 adjust(i32 a) { return a + data; }
global i32 _start() { return compute(1); }
""")
    run(ld, "-pie", "-z", "now", "main.o", "libx.so", "-o", "pie")
    image = inspect("pie")
    assert loader in image
    assert "INTERP" in image and "libx.so" in image and "LIB_1" in image and "BIND_NOW" in image

    if arch == "arm":
        compile_unit("plain", "-fno-pic", """
i32 data;
i32 compute(i32 a);
global i32 adjust(i32 a) { return a + data; }
global i32 _start() { return compute(data); }
""")
        run(ld, "plain.o", "libx.so", "-o", "plain")
        assert "R_ARM_COPY" in inspect("plain")
