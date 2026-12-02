# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check extended x86 instruction bytes and feature and operand diagnostics."""

from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory


def text_section(path):
    data = path.read_bytes()
    headers = struct.unpack_from("<Q", data, 40)[0]
    size, count, strings = struct.unpack_from("<HHH", data, 58)
    sections = [
        struct.unpack_from("<I20xQQ", data, headers + index * size)
        for index in range(count)
    ]
    names = sections[strings][1]
    for name, offset, length in sections:
        if data.startswith(b".text\x00", names + name):
            return data[offset:offset + length]
    raise AssertionError("object has no .text section")


def assemble(source, options, expected=None, error=None):
    with TemporaryDirectory() as work:
        obj = Path(work) / "out.o"
        result = subprocess.run(
            [sys.argv[1], "-target", "x86_64-unknown-linux-gnu", *options, "-o", obj, "-"],
            input=source, capture_output=True, text=True,
        )
        if error:
            assert result.returncode and error in result.stderr, (source, result.stderr)
        else:
            assert result.returncode == 0, (source, result.stderr)
            actual = text_section(obj)
            assert actual == bytes.fromhex(expected), (source, actual.hex(), expected)


assemble(
    """
vpgatherdq 64(%r13,%ymm20,4), %zmm17{%k3}
vpscatterqd %ymm17, 64(%r13,%zmm20,4){%k3}
vgatherpf1dpd 64(%r13,%ymm20,4){%k3}
v4fmaddps 64(%r13), %zmm20, %zmm17{%k3}{z}
vaddph 64(%r13){1to32}, %zmm18, %zmm17{%k3}{z}
vcvtpd2phz 64(%r13), %xmm17{%k3}
vcvttph2qq {sae}, %xmm18, %zmm17{%k3}
vdivsh {rd-sae}, %xmm19, %xmm18, %xmm17
vaddbf16 %zmm19, %zmm18, %zmm17
vminmaxph $5, {sae}, %zmm19, %zmm18, %zmm17
.intel_syntax noprefix
.code32
vpscatterdd [ebp + zmm4*4 + 64]{k3}, zmm2
vcvthf82ph zmm2{k3}{z}, ymmword ptr [ebp + 64]
vcvt2ps2phx zmm2{k3}, zmm3, dword ptr [ebp + 64]{1to16}
""",
    ["-mavx10.2", "-mavx512pf", "-mavx5124fmaps"],
    """
62 c2 fd 43 90 4c a5 08
62 c2 7d 43 a1 4c a5 10
62 d2 fd 43 c6 54 a5 08
62 c2 5f c3 9a 4d 04
62 c5 6c d3 58 4d 20
62 c5 fd 4b 5a 4d 01
62 a5 7d 1b 7a ca
62 a5 6e 30 5e cb
62 a5 6d 40 58 cb
62 a3 6c 10 52 cb 05
62 f2 7d 4b a0 54 a5 10
62 f5 7f cb 1e 55 02
62 f2 65 5b 67 55 10
""",
)
assemble(
    "vaddph %xmm2,%xmm3,%xmm4\n", ["-march=graniterapids"],
    "62 f5 64 08 58 e2",
)
assemble(
    "vaddph %xmm2,%xmm3,%xmm4\n", ["-mavx512fp16"], error="unavailable",
)
assemble(
    "vaddbf16 %xmm2,%xmm3,%xmm4\n", ["-mavx10.1"], error="unavailable",
)
assemble(
    "vgatherpf0dps (%rax,%zmm2,4){%k1}\n", ["-mavx10.2"], error="unavailable",
)
for text in (
    "vpgatherdd (%rax,%zmm2,4), %zmm4",
    "vpgatherdd (%rax,%zmm2,4), %zmm2{%k1}",
    "vpscatterdd %zmm4, (%rax,%zmm2,4){%k1}{z}",
    "vpscatterdd %zmm4, (%rax,%zmm2,4)",
    "vgatherpf1qps (%rax,%zmm2,4)",
    "v4fmaddps %zmm3, %zmm2, %zmm4",
):
    assemble(text + "\n", ["-mavx10.2", "-mavx512pf", "-mavx5124fmaps"],
             error="invalid operands")
