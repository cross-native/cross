# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Read both styles of dynamic hash without section names, headers or sizes."""
from pathlib import Path
import shutil
import struct
import subprocess
import sys

cc, ld, arch = sys.argv[1:]
readelf = shutil.which("readelf") or shutil.which("llvm-readelf")
if not readelf:
    sys.exit(77)


def run(*args):
    return subprocess.check_output(args, text=True)


def unit(name, body):
    Path(name + ".x").write_text(body)
    run(cc, *flags, "-fPIC", "-O2", "-c", name + ".x", "-o", name + ".o")


def remove_headers(name, drop, damage=None):
    data = bytearray(Path(name).read_bytes())
    wide = data[4] == 2
    order = ">" if data[5] == 2 else "<"
    word = struct.Struct(order + ("Q" if wide else "I"))
    phoff = word.unpack_from(data, 32 if wide else 28)[0]
    size, count = struct.unpack_from(order + "HH", data, 54 if wide else 42)
    for i in range(count):
        at = phoff + i * size
        if struct.unpack_from(order + "I", data, at)[0] != 2:
            continue
        entry = word.unpack_from(data, at + word.size)[0]
        while (tag := word.unpack_from(data, entry)[0]):
            if tag == drop:
                word.pack_into(data, entry, 21)  # DT_DEBUG instead of the other hash.
            if tag == damage:
                word.pack_into(data, entry + word.size, (1 << (8 * word.size)) - 1)
            entry += 2 * word.size
    word.pack_into(data, 40 if wide else 32, 0)
    struct.pack_into(order + "HHH", data, 58 if wide else 46, 0, 0, 0)
    return data


variants = {
    "mips": ["mips-unknown-linux-gnu -march=mips32r2 -mabi=32",
             "mips64el-unknown-linux-gnu -march=mips64r2 -mabi=64"],
    "powerpc": ["powerpc-unknown-linux-gnu -mabi=sysv_ppc"],
    "arm": ["armv7-unknown-linux-gnueabihf"],
    "aarch64": ["aarch64-unknown-linux-gnu"],
    "x86_64": ["x86_64-unknown-linux-gnu"],
}
Path("exports").write_text("BASE_1 { global: answer; local: *; };")
for target in variants[arch]:
    flags = ["-target", *target.split()]
    unit("base", "global i32 answer() { return 42; }")
    unit("middle", "i32 answer(); global i32 value() { return answer(); }")
    unit("main", "i32 value(); global i32 _start() { return value(); }")
    run(ld, "-shared", "base.o", "-soname", "base.so", "--version-script=exports", "-o", "base.full")
    for drop in (4, 0x6ffffef5):
        Path("base.so").write_bytes(remove_headers("base.full", drop))
        run(ld, "-shared", "middle.o", "base.so", "-soname", "middle.so", "-o", "middle.full")
        versions = run(readelf, "-WV", "middle.full")
        assert "BASE_1" in versions and "base.so" in versions
        Path("renamed.so").write_bytes(remove_headers("middle.full", drop))
        cmd = [ld, "-pie", "main.o", "renamed.so", "-rpath-link", ".", "-o", "image"]
        run(*cmd)
        assert "middle.so" in run(readelf, "-Wd", "image")
        Path("base.so").unlink()
        missing = subprocess.run(cmd, capture_output=True, text=True)
        assert missing.returncode > 0 and "base.so" in missing.stderr
    for damage in (5, 6, 0x6ffffef5, 0x6ffffff0, 0x6ffffffc, 0x6ffffffd):
        Path("broken.so").write_bytes(remove_headers("base.full", 4, damage))
        bad = subprocess.run([ld, "-shared", "middle.o", "broken.so", "-o", "bad"],
                             capture_output=True, text=True)
        assert bad.returncode > 0 and "broken.so" in bad.stderr, (damage, bad)
