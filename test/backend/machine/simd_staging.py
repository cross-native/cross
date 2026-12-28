# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import argparse
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("--cc", required=True)
parser.add_argument("--host", required=True)
parser.add_argument("--abi", choices=("sysv_abi", "ms_abi"), required=True)
parser.add_argument("--operations", choices=("simd", "compound"), default="simd")
parser.add_argument("--isa", choices=("sse2", "avx2", "avx512"), required=True)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()
fixture = Path(__file__).resolve().parent
args.output.mkdir(parents=True, exist_ok=True)


def run(*command):
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode:
        raise AssertionError(f"{command}\n{result.stdout}{result.stderr}")
    return result.stderr


arch, required, forms = {
    "sse2": ("x86-64", set(), ("pcmpgtd", "psubq", "psrad", "pshufd", "cmpps", "addsd")),
    "avx2": ("x86-64-v3", {"avx2", "fma"},
             ("vpcmpgtd", "vcmpps", "vpshufb.literal", "vbroadcastss.address",
              "vextracti128", "vaddsd")),
    "avx512": ("x86-64-v4", {"avx512f", "avx512bw", "avx512cd", "avx512dq", "avx512vl"},
               ("vpcmpud", "vpbroadcastd.mask", "vcmpps", "vpshufb.literal",
                "vbroadcastss.address", "vextracti64x4", "vextractf32x4", "vaddsd")),
}[args.isa]
cpuinfo = Path("/proc/cpuinfo").read_text()
missing_features = required - set(cpuinfo.split())
compound = args.operations == "compound"
stem = f"{args.operations}_staging"
if compound:
    forms = ("adcq", "sbbq", "divq", "fucomip", "fcomip", "fsqrt", "fcmovu", "testb",
             "rclq", "shldq", "fildq", "fchs", "fldl", "fstpl")
    forms += ("movdqu.address",) if args.isa == "sse2" else ("vmovdqu.address",)
    forms += ("comisd",) if args.isa == "sse2" else ("vcomisd",)
    if args.isa == "avx2":
        forms += ("vpmovmskb", "vpmuludq", "vblendvpd")
else:
    forms += ("movss.frame.load", "movss.frame.store", "unpcklpd")
    if args.isa != "sse2":
        forms += ("vextractps.address",)


def check_result(mode, obj):
    if not missing_features:
        exe = args.output / mode
        run(args.host, "-no-pie", "-O2", f"-DTEST_MS_ABI={int(args.abi == 'ms_abi')}",
            fixture / f"{stem}.cpp", obj, "-o", exe)
        run(exe)


for mode, flags in (("colored", []), ("spilled", ["-fno-register-allocation"])):
    obj = args.output / f"{mode}.o"
    dump = run(args.cc, "-target", "x86_64-unknown-linux-gnu", f"-mabi={args.abi}",
               "-O3", f"-march={arch}", "-fno-eval-calls", *flags, "--print-machine-after=final",
               "-c", fixture / f"{stem}.x", "-o", obj)
    if not compound and mode == "colored" and args.isa == "sse2":
        asm = args.output / "colored.s"
        run(args.cc, "-target", "x86_64-unknown-linux-gnu", f"-mabi={args.abi}", "-O3",
            "-fno-eval-calls", "-fcheck-machine-writes", "-S", fixture / f"{stem}.x", "-o", asm)
        text = asm.read_text()
        def body(name):
            return text.split(f"\n{name}:\n")[1].split(f"\n.size {name},")[0]

        abc = body("simd_abc")
        assert "movaps" not in abc and all(f"%xmm{i}" in abc for i in range(3)), abc
        call = body("simd_call")
        assert re.search(r"movb\s+\$3, %al", call), call
        pressure = body("simd_pressure")
        assert len(set(re.findall(r"%xmm[0-9]+", pressure))) == 16, pressure
        if args.abi == "sysv_abi":
            assert "%rsp" not in pressure, pressure
            rounded = body("simd_round")
            assert "cmpltss" in rounded and "andnps" in rounded, rounded
            assert "movaps" not in rounded.split("cmpltss")[1], rounded
            reciprocals = body("simd_reciprocals")
            assert "divss" in reciprocals and "movaps" not in reciprocals, reciprocals
        else:
            for i in range(6, 16):
                save = re.search(rf"movdqu\s+%xmm{i}, (\d+\(%rsp\))", pressure)
                assert save and re.search(rf"movdqu\s+{re.escape(save[1])}, %xmm{i}\b", pressure), pressure
    if compound and args.isa == "avx2":
        assert dump.count("x86.simd.vptest") >= 4
        if mode == "colored":
            assert "x86.flags.backedge.eq" in dump
            assert "x86.flags.backedge.ult" in dump
    for form in forms:
        assert f"x86.simd.{form}" in dump, f"{mode} {args.isa} lacks {form}\n{dump}"
    assert not re.search(r"x86\.(vcmp\.|vreduce\.|vextract |vinsert |vsplat[ .]|vbroadcast\.|vbswap16)", dump)
    if compound:
        assert "x86.split.label" in dump and "x86.split.jump" in dump, dump
        assert not re.search(r"x86\.(vcast|vselect|vneg|vnot|vindexed\.|vglobal\.|vpointer\.)", dump), dump
    if compound and mode == "colored":
        assert "x86.simd.cmpl.address" in dump, dump
    check_result(mode, obj)

if compound and args.isa == "sse2" and args.abi == "sysv_abi":
    # A division starts by clearing its scratch registers. Their old
    # contents need not survive address expansion or a preceding store.
    for flag in ("tree-copy-prop", "tree-fre"):
        obj = args.output / f"{flag}.o"
        run(args.cc, "-target", "x86_64-unknown-linux-gnu", f"-mabi={args.abi}",
            "-O0", f"-f{flag}", "-fcheck-machine-writes", "-c", fixture / f"{stem}.x", "-o", obj)
        check_result(flag, obj)

if missing_features:
    print(f"Compiled and assembled explicit {args.isa} forms. Host runtime lacks {sorted(missing_features)}.")
    raise SystemExit(77)
