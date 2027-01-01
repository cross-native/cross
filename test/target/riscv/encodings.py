# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Assemble every scalar form with varied operands, comparing ELF text."""
import ast
import pathlib
import random
import re
import shutil
import struct
import subprocess
import sys

assembler, model, oracle, _ = sys.argv[1:]
gnu = "riscv64-linux-gnu-as"
llvm = "llvm-mc"
if oracle != "cross" and not shutil.which(gnu if oracle == "gnu" else llvm):
    sys.exit(77)
rng = random.Random(1510000)
source = pathlib.Path(model).read_text()
table = re.findall(r'instruction "([^"]+)" \{([^}]+)\}', source)
assert len(table) >= 447
groups = {}
for label, body in table:
    props = dict(re.findall(r'(\w+) = ([^;]+);', body))
    name = props.get("mnemonic", label).strip('"')
    exclude = ast.literal_eval(props.get("excludes", "[]"))
    bits = 32 if "rv64" in exclude else 64
    compact = name.startswith(("c.", "cm."))
    zcmp = name.startswith("cm.")
    group = groups.setdefault((bits, compact, zcmp), [])
    for sample in range(4):
        args = []
        mnemonic = name
        for op in ast.literal_eval(props.get("operands", "[]")):
            role, ty = op.split(":")
            if role == "order":
                mnemonic += ["", ".aq", ".rl", ".aqrl"][sample]
                continue
            if ty.endswith("pr"):
                n = rng.randrange(8, 16) if ty.startswith("c") else rng.randrange(1, 32)
                if name.startswith("amocas."):
                    n &= ~1
                if name == "c.lui" and n == 2:
                    n = 3
                value = ("f" if ty.endswith("fpr") else "x") + str(n)
            elif ty in ("mem", "prefetch", "base") or ty.startswith(("cm", "sp")) and ty != "spimm":
                base = rng.randrange(1, 32)
                if ty.startswith("cm"):
                    base = rng.randrange(8, 16)
                    count = {"cm1": 4, "cm2": 2, "cm4": 32, "cm8": 32}[ty]
                    off = rng.randrange(count) * int(ty[-1])
                elif ty.startswith("sp"):
                    base = 2
                    off = rng.randrange(64) * int(ty[-1])
                elif ty == "base":
                    off = ""
                elif ty == "prefetch":
                    off = 32 * rng.randrange(-64, 64)
                else:
                    off = rng.randrange(-2048, 2048)
                value = f"{off}(x{base})"
            elif ty in ("b8", "b11", "b12", "b20"):
                value = "."
            elif ty == "sreg":
                value = f"s{sample + (role == 'r2')}"
            elif ty == "rlist":
                value = "{ra,s0-s1}"
            elif ty == "spimm":
                value = str((-1 if name == "cm.push" else 1) * (32 + 16 * sample))
            elif ty == "fli":
                value = ["1.0", "min", "inf", "nan"][sample]
            elif ty == "rm":
                if name in ("fcvt.d.s", "fcvt.d.w", "fcvt.d.wu", "fcvt.d.h", "fcvt.s.h"):
                    continue
                value = ["rne", "rtz", "rmm", "dyn"][sample]
            elif ty == "csr":
                value = "0x340"
            elif ty == "fence":
                value = rng.choice(["r", "w", "rw", "iorw"])
            else:
                limit = 1 << (int(ty[1:]) - (ty[0] == "s"))
                n = rng.randrange(-limit if ty[0] == "s" else 0, limit)
                if name.startswith("c.") and not n:
                    n = 1
                if name == "c.addi16sp":
                    args.append("sp")
                    n *= 16
                if name == "c.addi4spn":
                    args.append("sp")
                    n *= 4
                if name == "cm.jt":
                    n &= 31
                if name == "cm.jalt":
                    n |= 32
                if name == "c.lui":
                    n &= 0xfffff
                value = str(n)
            args.append(value)
        if name == "fcvtmod.w.d":
            args.append("rtz")
        group.append(mnemonic + " " + ",".join(args))


def text(path):
    data = pathlib.Path(path).read_bytes()
    wide = data[4] == 2
    assert data[5] == 1 and struct.unpack_from("<H", data, 18)[0] == 243
    at = struct.unpack_from("<Q" if wide else "<I", data, 40 if wide else 32)[0]
    size, count, strings = struct.unpack_from("<HHH", data, 58 if wide else 46)
    def section(i):
        return struct.unpack_from("<IIQQQQ" if wide else "<IIIIII", data, at + size * i)
    names = section(strings)[4]
    for index in range(count):
        name, _, _, _, offset, length = section(index)
        if data[names+name:].startswith(b".text\0"):
            return data[offset:offset+length]
    raise AssertionError("missing text")


checked = 0
compressible = 0
if oracle == "llvm":
    help_text = subprocess.run([llvm, "-triple=riscv64", "-mattr=help"], text=True, stdin=subprocess.DEVNULL,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT).stdout
for (bits, compact, zcmp), group in groups.items():
    isa = "ima" if zcmp else "imafd"
    if compact:
        isa += "c"
    extensions = ("zicsr_zifencei_zba_zbb_zbc_zbs_zbkb_zbkc_zicond_zfa_zfh_zacas_zabha_zawrs_"
                  "zicbom_zicboz_zicbop_zimop_zihintpause_zihintntl_svinval_smrnmi_smctr")
    if compact:
        extensions = "zicsr_zba_zbb_zcb_zcmop_zihintntl" + ("_zcmp_zcmt" if zcmp else "")
    else:
        isa += "h"
    arch = f"rv{bits}{isa}_{extensions}"
    abi = "lp64" if bits == 64 else "ilp32"
    cross = [assembler, "-target", f"riscv{bits}-unknown-elf", "-march="+arch, "-mabi="+abi]
    if oracle == "gnu":
        peer = [gnu, "-march="+arch, "-mabi="+abi]
    elif oracle == "llvm":
        attrs = ",".join("+"+x for x in list(isa[1:])+extensions.split("_"))
        if "experimental-smctr" in help_text:
            attrs = attrs.replace("+smctr", "+experimental-smctr")
        peer = [llvm, "-triple=riscv"+str(bits), "-mattr="+attrs, "-filetype=obj"]
    def write():
        pathlib.Path("forms.s").write_text("\n".join(group)+"\n")
    write()
    if oracle != "cross":
        p = subprocess.run(peer+["-o","peer.o","forms.s"], capture_output=True, text=True)
        if p.returncode:
            if "unknown prefixed ISA extension" in p.stderr or "is not a recognized feature" in p.stderr:
                print("oracle lacks ISA support", p.stderr[:400])
                sys.exit(77)
            raise AssertionError(p.stderr[:1200])
    subprocess.run(cross+["-o","cross.o","forms.s"], check=True)
    data = text("cross.o")
    stride = 2 if compact else 4
    assert len(data) == stride * len(group), (arch, len(data), len(group))
    if oracle != "cross":
        ref = text("peer.o")
        errors = [(s, data[i:i+stride].hex(), ref[i:i+stride].hex())
                  for i,s in enumerate(group, start=0) for i in [i*stride]
                  if data[i:i+stride] != ref[i:i+stride]]
        assert not errors and len(ref) == len(data), (len(errors), errors[:12])
    checked += len(group)
    if compact:
        continue
    # Repeat full-width source forms with automatic compression enabled.
    compressed_arch = arch.replace("imafdh", "imafdch")
    cross[3] = "-march="+compressed_arch
    subprocess.run(cross+["-o","compressed.o","forms.s"], check=True)
    short = text("compressed.o")
    if oracle != "cross":
        if oracle == "gnu":
            peer[1] = cross[3]
        else:
            peer[2] += ",+c"
        subprocess.run(peer+["-o","compressed-peer.o","forms.s"], check=True)
        ref = text("compressed-peer.o")
        def split_words(buf):
            off = 0
            for line in group:
                n = 4 if buf[off] & 3 == 3 else 2
                yield buf[off:off+n].hex()
                off += n
        errors = [(s,a,b) for s,a,b in zip(group,split_words(short),split_words(ref)) if a != b]
        # LLVM 21 leaves NTL hints wide even with C. Check the exact
        # explicit C.NTL encoding and the wide NTL independently above.
        ntl = {"ntl.p1": "0a90", "ntl.pall": "0e90", "ntl.s1": "1290", "ntl.all": "1690"}
        if oracle == "llvm":
            errors = [(s,a,b) for s,a,b in errors if a != ntl.get(s.strip()) or
                      b != data[group.index(s)*4:group.index(s)*4+4].hex()]
        assert not errors, (len(errors),errors[:10])
    compressible += len(group)
print(checked, "instructions checked,", compressible, "repeated with C,", oracle)
assert checked == len(table) * 4
