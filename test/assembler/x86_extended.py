# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check extended x86 instruction bytes and feature and operand diagnostics."""

from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory


def elf_sections(path):
    data = path.read_bytes()
    headers = struct.unpack_from("<Q", data, 40)[0]
    size, count, strings = struct.unpack_from("<HHH", data, 58)
    sections = [
        struct.unpack_from("<I20xQQ", data, headers + index * size)
        for index in range(count)
    ]
    names = sections[strings][1]
    return {
        data[names + name:data.index(0, names + name)].decode(): data[offset:offset + length]
        for name, offset, length in sections
    }


def assemble(source, options, expected=None, error=None, warning=None, relocations=None):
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
            if warning:
                assert warning in result.stderr, (source, result.stderr)
            sections = elf_sections(obj)
            actual = sections[".text"]
            assert actual == bytes.fromhex(expected), (source, actual.hex(), expected)
            if relocations is not None:
                got = [(offset, info & 0xffffffff, addend)
                       for offset, info, addend in struct.iter_unpack("<QQq", sections[".rela.text"])]
                assert got == relocations, (source, got, relocations)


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
    "vpscatterdd %zmm4, (%rax,%zmm2,4){%k1}{z}",
    "vpscatterdd %zmm4, (%rax,%zmm2,4)",
    "vgatherpf1qps (%rax,%zmm2,4)",
    "v4fmaddps %zmm3, %zmm2, %zmm4",
):
    assemble(text + "\n", ["-mavx10.2", "-mavx512pf", "-mavx5124fmaps"],
             error="invalid operands")

assemble("vpgatherdd (%rax,%zmm4,4), %zmm4{%k1}\n", ["-mavx512f"],
         "62 f2 7d 49 90 24 a0", warning="index and destination registers should be distinct")
assemble(
    """
addq %r16, %rax
movq 64(%r21,%r20,2), %r28
bswapq %r31
addq %r17, %r18, %r19
{nf} subq $1234, 17(%r20,%r25,8), %r24
{rex2} addb %bl, %dil
{evex} addq %r17, %r19
ccmpneq {dfv=of,cf} %r20, %r21
ctesttq {dfv=} %r20, %r21
push2 %r20, %r21
pop2p %r20, %r21
pushp %r20
vaddph 32(%r20,%r25,2), %zmm18, %zmm17{%k3}
.intel_syntax noprefix
shld r23, qword ptr [r21 + r20*4], r25, 7
{nf} andn r23, r25, qword ptr [r21 + r20*4]
ccmpbe {dfv=zf,sf} r22d, dword ptr [r20 - 4]
""",
    ["-mapx-f", "-mbmi", "-mavx10.2"],
    """
d5 48 01 c0
d5 7c 8b 64 65 40
d5 99 cf
62 ec e4 10 01 ca
62 bc b8 14 81 6c cc 11 d2 04 00 00
d5 00 00 df
62 ec fc 08 01 cb
62 ec cc 05 39 e5
62 ec 84 0a 85 e5
62 fc 54 10 ff f4
62 fc d4 10 8f c4
d5 18 54
62 ad 68 43 58 8c 4c 20 00 00 00
62 6c c0 10 24 4c a5 00 07
62 ea b0 04 f2 7c a5 00
62 ec 34 06 3b 74 24 fc
""",
)
assemble("addq %r16,%rax\n", ["-march=novalake"], "d5 48 01 c0")
assemble("addq %r16,%rax\n", ["-march=novalake", "-mno-apx-f"], error="unavailable")
assemble("addq %r16,%rax\n", [], error="unavailable")
assemble(".code32\n{nf} addl %eax,%edx\n", ["-mapx-f"], error="invalid operands")
for text in (
    "movb %ah, %r16b",
    "{nf} cmpq %rax, %rbx",
    "{rex2} xsave (%rax)",
    "push2 %rsp,%r21",
    "pop2 %r20,%r20",
):
    assemble(text + "\n", ["-mapx-f"], error="invalid operands")

assemble(
    """
movq tls_a@GOTTPOFF(%rip),%r16
{evex} addq tls_b@GOTTPOFF(%rip),%r17
addq tls_c@GOTTPOFF(%rip),%r17,%r18
leaq tls_d@TLSDESC(%rip),%r18
movq %fs:got_a@GOTPCREL(%rip),%r16
movw got_b@GOTPCREL(%rip),%r16w
movq %r17,got_c@GOTPCREL(%rip)
""",
    ["-mapx-f"],
    """
d5 48 8b 05 00 00 00 00
62 e4 fc 08 03 0d 00 00 00 00
62 e4 ec 10 03 0d 00 00 00 00
d5 48 8d 15 00 00 00 00
64 d5 48 8b 05 00 00 00 00
66 d5 40 8b 05 00 00 00 00
d5 48 89 0d 00 00 00 00
""",
    relocations=[(4, 44, -4), (14, 50, -4), (24, 50, -4), (32, 45, -4),
                 (41, 43, -4), (50, 9, -4), (58, 9, -4)],
)
assemble("vaddph slot@GOTTPOFF(%rip), %zmm2, %zmm3\n", ["-mavx10.1"],
         error="@GOTTPOFF needs a 64-bit MOV or ADD register destination")
assemble("addq slot@TLSDESC(%rip), %r17\n", ["-mapx-f"],
         error="@TLSDESC needs a 64-bit LEA register destination")

for statement in (
    "vaddps %zmm1,%zmm2,%zmm3{z}",
    "vaddps {sae},%zmm1,%zmm2,%zmm3",
    "vaddps %zmm1,{rn-sae},%zmm2,%zmm3",
    ".intel_syntax noprefix\nvcmpps k3,zmm2,zmm1,2,{sae}",
):
    assemble(statement + "\n", ["-mavx512f"], error="invalid operands")
assemble("vcmpps $2,{sae},%zmm1,%zmm2,%k3\n", ["-mavx512f"], "62 f1 6c 18 c2 d9 02")
assemble("fs addr32 lock addq $123456,sym(%r12d,%r13d,8)\n", [],
         "64 67 f0 4b 81 84 ec 00 00 00 00 40 e2 01 00", relocations=[(7, 10, 0)])
assemble("fs addr32 notrack lock addq $123456,sym(%r12d,%r13d,8)\n", [],
         error="exceeds 15 bytes")
assemble(
    """
movl slot@GOTPCREL(%rip),%eax
movl slot@GOTPCREL(%rip),%r8d
leaq slot@GOTPCREL(%rip),%r8
call *slot@GOTPCREL(%rip)
movw slot@GOTPCREL(%rip),%ax
vaddps slot@GOTPCREL(%rip),%xmm1,%xmm2
""", [], "8b 05 00000000 44 8b 05 00000000 4c 8d 05 00000000 ff 15 00000000 "
         "66 8b 05 00000000 c5 f0 58 15 00000000",
    relocations=[(2, 41, -4), (9, 42, -4), (16, 9, -4), (22, 41, -4),
                 (29, 9, -4), (37, 9, -4)],
)
