# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise static x86-64 ELF links against the host ELF tools."""
from pathlib import Path
import platform
import shutil
import struct
import subprocess
import sys

cc_cross, assembler, linker, case, output = sys.argv[1:]
src = Path(__file__).resolve().parent
work = Path(output).resolve()
work.mkdir(parents=True, exist_ok=True)
if platform.system() != "Linux" or platform.machine() not in ("x86_64", "amd64"):
    sys.exit(77)


def run(*args, fails=False):
    p = subprocess.run(args, cwd=work, capture_output=True, timeout=30)
    assert (p.returncode != 0) == fails, (args, p.returncode, p.stderr[-1200:])
    return p.stdout


def sections(path):
    data = (work / path).read_bytes()
    table, = struct.unpack_from("<Q", data, 40)
    stride, count, names = struct.unpack_from("<3H", data, 58)
    headers = [struct.unpack_from("<II4QII2Q", data, table + i * stride) for i in range(count)]
    strings = data[headers[names][4]:][:headers[names][5]]
    return {strings[h[0]:].split(b"\0", 1)[0].decode(): (h[3], data[h[4]:][:h[5]])
            for h in headers}


def symbols(path):
    rows = run("llvm-nm", "-n", path).decode().splitlines()
    return {r[2]: int(r[0], 16) for row in rows if len(r := row.split()) == 3}


references = [ld for ld in ("ld.bfd", "ld.lld") if shutil.which(ld)]
assemblers = [[assembler, "-target", "x86_64-unknown-linux-gnu"]]
if shutil.which("as"):
    assemblers.append(["as", "--64"])

if case == "static":
    for asm in assemblers:
        for stem in ("static", "definitions"):
            run(*asm, src / (stem + ".s"), "-o", stem + ".o")
        objects = ["static.o", "definitions.o"]
        run(linker, "-r", *objects, "-o", "combined.o")
        for inputs in (objects, ["combined.o"]):
            expected = None
            for ld in [linker, *references]:
                run(ld, "-z", "norelro", "--eh-frame-hdr", "-T", src / "static.ld", *inputs, "-o", "image")
                run(work / "image")
                info, syms = sections("image"), symbols("image")
                if ld == linker:
                    text = info[".text"][1]
                    assert b"\x4c\x8d\x05" in text and b"\x67\xe8" in text
                    assert struct.unpack("<Q", info[".got"][1]) == (0,)
                assert struct.unpack("<QQ", info[".init_array"][1]) == (syms["function"], syms["_start"])
                assert struct.unpack("<Q", info[".fini_array"][1]) == (syms["function"],)
                assert struct.unpack_from("<I", info[".eh_frame_hdr"][1], 8)[0] == 2
                values = ([syms[n] for n in ("_start", "function", "item")],
                          [info[n][0] for n in (".text", ".data", ".init_array", ".fini_array")])
                if expected is None:
                    expected = values
                assert values == expected, (ld, values, expected)
            run(linker, *inputs, "-o", "image")
            run(work / "image")
    # The signed immediate fits -1, and rejects a positive 2^31.
    (work / "signed.s").write_text(".text\n.globl _start\n_start: mov $address,%rax\n")
    run(*assemblers[0], "signed.s", "-o", "signed.o")
    run(linker, "--defsym=address=-1", "signed.o", "-o", "signed")
    run(linker, "--defsym=address=0x80000000", "signed.o", "-o", "bad", fails=True)

if case == "tls":
    # GAS and the integrated assembler both produce LE and IE records.
    for asm in assemblers:
        run(*asm, src / "tls.s", "-o", "start.o")
        for cc in ("gcc", "clang"):
            if not shutil.which(cc):
                continue
            models = [[], ["-fno-plt"], ["-mcmodel=large"]]
            if cc == "gcc":
                models.append(["-mtls-dialect=gnu2"])
            for flags in models:
                run(cc, "-O2", "-fPIC", *flags, "-c", src / "tls.c", "-o", "tls.o")
                run(linker, "-r", "start.o", "tls.o", "-o", "combined.o")
                for ld in [linker, *references]:
                    # Older LLD versions reject GCC's large-model TLSLD/PLTOFF64 pair.
                    if ld == "ld.lld" and cc == "gcc" and "-mcmodel=large" in flags:
                        probe = subprocess.run([ld, "combined.o", "-o", "image"], cwd=work, capture_output=True)
                        if probe.returncode and b"after R_X86_64_TLSLD" in probe.stderr:
                            continue
                    run(ld, "combined.o", "-o", "image")
                    run(work / "image")
                    data = (work / "image").read_bytes()
                    off, = struct.unpack_from("<Q", data, 32)
                    stride, count = struct.unpack_from("<HH", data, 54)
                    phdrs = [struct.unpack_from("<II6Q", data, off + i * stride) for i in range(count)]
                    tls, = [h for h in phdrs if h[0] == 7]
                    assert tls[5:] == (4, 68, 64), tls
                    assert data[tls[2]:][:4] == struct.pack("<I", 37)
                    syms = symbols("image")
                    assert syms["initialized"] == 0 and syms["empty"] == 64
    run(cc_cross, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-O2", "-fPIC", "-c",
        src.parents[2] / "backend/native/tls_models.x", "-o", "cross.o")
    run(*assemblers[0], src / "tls_cross.s", "-o", "cross-start.o")
    for ld in [linker, *references]:
        run(ld, "cross-start.o", "cross.o", "-o", "image")
        run(work / "image")
    # A reference outside the psABI sequence must still be diagnosed.
    (work / "bad.s").write_text(".text\n.globl wrong\nwrong: call __tls_get_addr@PLT\n")
    run(*assemblers[0], "bad.s", "-o", "bad.o")
    run(linker, "combined.o", "bad.o", "-o", "bad", fails=True)

if case == "pie":
    run(*assemblers[0], src / "pie.s", "-o", "pie.o")
    for layout in ([], ["-T", src / "pie.ld"]):
        expected = None
        for ld in [linker, *references]:
            run(ld, "-pie", "--no-dynamic-linker", "-z", "norelro", *layout, "pie.o", "-o", "image")
            run(work / "image")
            info, syms = sections("image"), symbols("image")
            records = sorted(struct.iter_unpack("<3Q", info[".rela.dyn"][1]))
            assert records == sorted([(syms["pointer"], 8, syms["item"] + 3),
                                      (info[".got"][0], 8, syms["item"])])
            if layout:
                if expected is None:
                    expected = records
                assert records == expected
    for statement in (".data\n.long _start", ".text\n.quad _start",
                      ".text\n.long address-."):
        (work / "bad.s").write_text(".globl _start\n.text\n_start: ret\n" + statement + "\n")
        run(*assemblers[0], "bad.s", "-o", "bad.o")
        run(linker, "-pie", "--defsym=address=1", "bad.o", "-o", "bad", fails=True)

    (work / "readonly.s").write_text(".globl _start\n.text\n_start: mov $60,%eax\nxor %edi,%edi\nsyscall\n"
                                     ".section .rodata\n.quad _start\n")
    run(*assemblers[0], "readonly.s", "-o", "readonly.o")
    run(linker, "-pie", "-z", "notext", "-z", "text", "readonly.o", "-o", "bad", fails=True)
    run(linker, "-pie", "-z", "notext", "readonly.o", "-o", "readonly")
    run(work / "readonly")
    tags = run("llvm-readelf", "-lWd", "readonly").decode()
    assert all(word in tags for word in ("PHDR ", "(TEXTREL)", "(HASH)", "(GNU_HASH)"))
    info = sections("readonly")
    assert info[".hash"][1] == struct.pack("<4I", 1, 1, 0, 0)
    assert info[".gnu.hash"][1] == struct.pack("<7I", 1, 1, 1, 0, 0, 0, 0)

if case == "options":
    run(*assemblers[0], src / "order.s", "-o", "order.o")
    run(linker, "-m", "elf_x86_64", "--oformat=elf64-x86-64", "order.o", "-Map", "order.map", "-o", "image")
    run(work / "image")
    before = symbols("image")
    assert before["_start"] < before["idle"] < before["active"]
    info = sections("image")
    default = [info[s][0] for s in (".text", ".rodata", ".data", ".bss")]
    maps = run("llvm-readelf", "-lW", "image").decode()
    loads = [line.split() for line in maps.splitlines() if line.lstrip().startswith("LOAD ")]
    assert len(loads) == 4 and int(loads[0][1], 16) == 0 and "E" in loads[1]
    assert "active" in (work / "order.map").read_text()
    if "ld.bfd" in references:
        run("ld.bfd", "-z", "norelro", "order.o", "-o", "gnu")
        info = sections("gnu")
        assert default == [info[s][0] for s in (".text", ".rodata", ".data", ".bss")]
        assert symbols("gnu")["pending"] == before["pending"]
    (work / "counts.prof").write_text("_start:5:1\n 1: 5 active:5\nactive:900:5\n 0: 900\n")
    run(linker, "--sample-profile=counts.prof", "-march=znver2", "--print-section-order=order.ld",
        "order.o", "-o", "ordered")
    run(work / "ordered")
    after = symbols("ordered")
    assert max(after["active"], after["_start"]) < after["idle"]
    assert "cache interference score" in (work / "order.ld").read_text()
    run(linker, "-r", "-d", "order.o", "-o", "common.o")
    run(linker, "--gc-sections", "-s", "-Ttext=501000", "common.o", "-o", "stripped")
    run(work / "stripped")
    assert sections("stripped")[".text"][0] == 0x501000 and ".symtab" not in sections("stripped")
    # Feed a named group to the image-script front end and emit the same code as raw bytes.
    (work / "image.ld").write_text("image app (.v = 0x401000) { text { main:*(.text*) }; "
                                   "data { main:*(.rodata* .data*) }; [[noload]] rest { *:*(*) }; }")
    run(linker, "-T", "image.ld", "main=common.o", "-o", "app=raw", "-o", "grouped")
    run(work / "grouped")
    assert (work / "raw").read_bytes().startswith(sections("grouped")["app.text"][1])

if case == "ifunc":
    gas = shutil.which("as")
    if not gas:
        sys.exit(77)
    run(gas, src / "ifunc.s", "-o", "ifunc.o")
    for ld in (linker, *references):
        for opts in ([], ["--gc-sections"]):
            run(ld, *opts, "ifunc.o", "-o", "image")
            run(work / "image")
            rows = run("llvm-readelf", "-Wr", "image").decode()
            assert "R_X86_64_IRELATIVE" in rows
            syms = symbols("image")
            assert syms["__rela_iplt_end"] - syms["__rela_iplt_start"] == 24 * rows.count("R_X86_64_IRELATIVE")

    gcc = shutil.which("gcc")
    if gcc:
        def library(name):
            return Path(run(gcc, "-print-file-name=" + name).decode().strip())
        archives = [library(name) for name in ("libgcc.a", "libgcc_eh.a", "libc.a")]
        for pie in (False, True):
            head = [library(name) for name in (("rcrt1.o", "crti.o", "crtbeginS.o") if pie else
                                               ("crt1.o", "crti.o", "crtbeginT.o"))]
            tail = [library(name) for name in (("crtendS.o", "crtn.o") if pie else ("crtend.o", "crtn.o"))]
            if not all(path.is_file() for path in [*head, *archives, *tail]):
                continue
            run(gcc, "-fPIE" if pie else "-fno-pie", "-O2", "-c", src / "ifunc.c", "-o", "main.o")
            run(linker, *(["-pie"] if pie else []), *head, "main.o", "--start-group", *archives,
                "--end-group", *tail, "-o", "glibc")
            run(work / "glibc")
