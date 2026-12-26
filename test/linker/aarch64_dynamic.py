# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Inspect AArch64 dynamic executables and DSOs without running them."""

from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys

cc, assembler, ld, directory = sys.argv[1:]
out = Path(directory).resolve()
out.mkdir(parents=True, exist_ok=True)
lld, readelf = shutil.which("ld.lld"), shutil.which("readelf")
if not readelf:
    sys.exit(77)
target = "aarch64-unknown-linux-gnu"


def run(*args):
    result = subprocess.run(args, cwd=out, timeout=30, text=True, capture_output=True)
    assert result.returncode == 0, (args, result.stdout, result.stderr)
    return result.stdout


def assemble(name, source):
    (out / (name + ".s")).write_text(source)
    run(assembler, "-target", target, name + ".s", "-o", name + ".o")


def compile_unit(name, source, mode):
    (out / (name + ".x")).write_text(source)
    run(cc, "-target", target, mode, "-O2", "-c", name + ".x", "-o", name + ".o")


def elf(path):
    data = path.read_bytes()
    assert data[:6] == b"\x7fELF\x02\x01"
    assert struct.unpack_from("<H", data, 18)[0] == 183
    phoff, shoff = struct.unpack_from("<QQ", data, 32)
    phentsize, phnum, shentsize, shnum, shstrndx = struct.unpack_from("<5H", data, 54)
    phdrs = [struct.unpack_from("<II6Q", data, phoff + i * phentsize) for i in range(phnum)]
    sections = [struct.unpack_from("<IIQQQQIIQQ", data, shoff + i * shentsize) for i in range(shnum)]
    strings = sections[shstrndx]
    names = data[strings[4]:strings[4] + strings[5]]
    return phdrs, {
        names[sh[0]:].split(b"\0", 1)[0].decode(): (sh[3], data[sh[4]:sh[4] + sh[5]])
        for sh in sections
    }


def records(path, *items):
    text = run(readelf, "-W", "-d", "-V", "-r", "--dyn-syms", path)
    for item in items:
        assert item in text, (path, item, text)
    return text


def check_plt(path, interpreter, now=False):
    phdrs, sections = elf(path)
    types = {ph[0] for ph in phdrs}
    assert {2, 0x6474e551, 0x6474e552} <= types, (path, phdrs)
    assert (3 in types) == interpreter
    if interpreter:
        assert sections[".interp"][1] == b"/lib/ld-linux-aarch64.so.1\0"
    plt, code = sections[".plt"]
    got, slots = sections[".got.plt"]
    relas = list(struct.iter_unpack("<3Q", sections[".rela.plt"][1]))
    assert code[:4] == struct.pack("<I", 0xA9BF7BF0), (path, code.hex())
    assert len(code) == 32 + 16 * len(relas), (path, len(code), relas)
    assert len(slots) == 8 * (3 + len(relas)), (path, slots.hex(), relas)
    for index, (place, info, addend) in enumerate(relas):
        assert place == got + (index + 3) * 8 and info & 0xffffffff == 1026 and not addend
        assert struct.unpack_from("<Q", slots, place - got)[0] == plt
        adrp, ldr, add, branch = struct.unpack_from("<4I", code, 32 + 16 * index)
        pages = ((adrp >> 3) & 0x1ffffc) | ((adrp >> 29) & 3)
        if pages & (1 << 20):
            pages -= 1 << 21
        page = ((plt + 32 + 16 * index) & -4096) + pages * 4096
        assert (adrp & 0x9F00001F, ldr & 0xFFC003FF, add & 0xFFC003FF, branch) == (
            0x90000010, 0xF9400211, 0x91000210, 0xD61F0220)
        assert page + (((ldr >> 10) & 4095) * 8) == place
        assert page + ((add >> 10) & 4095) == place
    relro, = [ph for ph in phdrs if ph[0] == 0x6474e552]
    if now:
        assert all(relro[3] <= place < relro[3] + relro[6] for place, _, _ in relas)


compile_unit("provider", """
[[link_name("data_public")]] global i32 data_public = 8;
[[thread_local, tls_model("global-dynamic"), link_name("tls_public")]] global i32 tls_public = 12;
[[thread_local, link_name("tls_private")]] static i32 local = 4;
[[link_name("identity"), abi("aapcs64")]] i32 identity(i32 x);
[[link_name("answer"), abi("aapcs64")]] global i32 answer(i32 x) {
    local = local + 1;
    return data_public + tls_public + local + identity(x);
}
""", "-fPIC")
compile_unit("support", """
[[link_name("identity"), abi("aapcs64")]] global i32 identity(i32 value) { return value; }
""", "-fPIC")
assemble("init", """
.text
.Linit:
    ret
.section .init_array,"aw",%init_array
.quad .Linit
.section .fini_array,"aw",%fini_array
.quad .Linit
.section .note.GNU-stack,"",%progbits
""")
(out / "exports.map").write_text("ARM_ABI_1 { global: answer; data_public; tls_public; local: *; };\n")
compile_unit("pie", """
[[link_name("answer"), abi("aapcs64")]] i32 answer(i32 x);
[[thread_local, link_name("tls_public")]] i32 tls_public;
[[link_name("data_public")]] i32 data_public;
[[link_name("_start"), abi("aapcs64")]] global i32 start() {
    return answer(5) + tls_public + data_public;
}
""", "-fPIE")
assemble("copy", """
.text
.global _start
_start:
    adrp x0, data_public
    ldr w0, [x0, :lo12:data_public]
    bl answer
    ret
.section .note.GNU-stack,"",%progbits
""")

for folder, linker in (("cross", ld), ("lld", lld)):
    if not linker:
        continue
    path = out / folder
    path.mkdir(exist_ok=True)
    library = path / "libprovider.so.1"
    extra = ["--hash-style=both"] if folder == "lld" else []
    run(linker, *extra, "-shared", "-soname", "libsupport.so", "support.o", "-o", path / "libsupport.so")
    run(linker, *extra, "-shared", "-soname", library.name, "--version-script=exports.map",
        "provider.o", "init.o", "-L" + str(path), "-lsupport", "-rpath", "$ORIGIN", "-o", library)
    if folder == "cross":
        # Explicit search paths and the fallback for dependencies of a
        # cross-target shared object both refer to the target tree.
        root = path / "root"
        (root / "lib").mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path / "libsupport.so", root / "lib/libsupport.so")
        run(linker, "--sysroot", root, "-shared", "-soname", library.name,
            "--version-script=exports.map", "provider.o", "init.o", "-L=/lib", "-lsupport",
            "-o", path / "target.so")
        run(linker, "--sysroot", root, "-pie", "pie.o", path / "target.so", "-o", path / "target")
        records(path / "target", "(NEEDED)", "libprovider.so.1")
    shared = records(library, "(SONAME)", "(INIT_ARRAY)", "(FINI_ARRAY)", "(VERDEF)", "(HASH)",
                     "libsupport.so", "R_AARCH64_JUMP_SLOT",
                     "(GNU_HASH)", "R_AARCH64_TLSDESC", "R_AARCH64_RELATIVE", "R_AARCH64_GLOB_DAT",
                     "answer@@ARM_ABI_1", "tls_public@@ARM_ABI_1")
    assert "tls_private" not in shared
    assert {2, 7, 0x6474e551, 0x6474e552} <= {p[0] for p in elf(library)[0]}
    check_plt(library, False)

    for now in (False, True):
        output = path / ("now" if now else "lazy")
        run(linker, *extra, "-pie", "-z", "now" if now else "lazy",
            "--dynamic-linker=/lib/ld-linux-aarch64.so.1", "-rpath", "$ORIGIN", "pie.o", library,
            "-o", output)
        info = records(output, "(NEEDED)", "(RUNPATH)", "(HASH)", "(GNU_HASH)", "(VERNEED)",
                       "R_AARCH64_JUMP_SLOT", "R_AARCH64_GLOB_DAT", "R_AARCH64_TLS_TPREL",
                       "answer@ARM_ABI_1", "tls_public@ARM_ABI_1")
        assert bool(re.search(r"\b(?:BIND_NOW|NOW)\b", info)) == now, info
        check_plt(output, True, now)

    executable = path / "copy"
    run(linker, *extra, "--dynamic-linker=/lib/ld-linux-aarch64.so.1",
        "copy.o", library, "-o", executable)
    records(executable, "R_AARCH64_COPY", "data_public@ARM_ABI_1", "R_AARCH64_JUMP_SLOT")
    check_plt(executable, True)
