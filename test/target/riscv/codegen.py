# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the compiler, assembler and linker with both address models."""
from pathlib import Path
import shutil
import subprocess
import sys

cc, assembler, ld, bits, _ = sys.argv[1:]
start = Path(__file__).resolve().parents[2] / "backend/native/linux_start.x"
qemu = shutil.which("qemu-riscv" + bits) or shutil.which("qemu-riscv" + bits + "-static")
root = Path(__file__).resolve().parent
objdump = shutil.which("llvm-objdump")


def run(*cmd):
    return subprocess.run(cmd, check=True, capture_output=False, timeout=45)


for model, system in (("medlow", "elf"), ("medany", "linux-gnu")):
    target = ["-target", f"riscv{bits}-unknown-{system}", f"-march=rv{bits}imac"]
    for source, entry in ((root / "word.x", "test_main"), (root / "../../language/switch/tables.x", "test_entry")):
        run(cc, *target, "-O2", "-DTEST_MAIN=" + entry, "-c", start, "-o", "start.o")
        for level in ("O0", "O1", "O2", "O3", "Os", "Oz"):
            opts = [*target, "-" + level, "-mcmodel=" + model, "-fcheck-machine-writes", "-g"]
            if level == "Os" and entry == "test_main":
                # Leave the mask on the shift count for instruction selection.
                opts.extend(["-fno-tree-ccp", "-fno-tree-fre"])
            run(cc, *opts, "-c", source, "-o", "test.o")
            run(ld, "-e", "_start", "start.o", "test.o", "-o", "test")
            if qemu:
                run(qemu, "./test")
            if level == "Os" and entry == "test_entry" and bits == "64":
                run(cc, *opts, "-S", source, "-o", "test.s")
                assert any(".long " in line and "-.Lcross.rv." in line
                           for line in Path("test.s").read_text().splitlines())
            if level == "O2":
                if objdump:
                    dump = [objdump, "-dr", "--no-show-raw-insn", "test.o"]
                    debug_code = subprocess.check_output(dump)
                    run(cc, *[arg for arg in opts if arg != "-g"], "-c", source, "-o", "test.o")
                    assert subprocess.check_output(dump) == debug_code
                run(cc, *opts, "-S", source, "-o", "test.s")
                text = Path("test.s").read_text()
                if entry == "test_main":
                    assert ("%hi(" if model == "medlow" else "%pcrel_lo(") in text
                else:
                    assert ".table." in text
                assert ".cfi_startproc" in text and ".loc " in text
run(cc, *target, "-O2", "-c", start, "-o", "start.o")
run(cc, *target, "-O2", "-fcheck-machine-writes", "-S", root / "names.x", "-o", "names.s")
assert "addi t0,a0,1" in Path("names.s").read_text()
run(assembler, *target, "names.s", "-o", "names.o")
run(ld, "-e", "_start", "start.o", "names.o", "-o", "names")
if qemu:
    run(qemu, "./names")
for spelling in (["t0", "t1", "t2"], ["x5", "x6", "x7"]):
    run(cc, *target, "-O2", *["-ffixed-" + name for name in spelling], "-S",
        root / "frame_scratch.x", "-o", spelling[0] + ".s")
assert Path("x5.s").read_text() == Path("t0.s").read_text()
short = ["-target", f"riscv{bits}-unknown-elf", f"-march=rv{bits}imac_zicond_zcmp"]
run(cc, *short, "-O2", "-c", start, "-o", "start.o")
for level in ("-O2", "-Os", "-Oz"):
    run(cc, *short, level, "-g", "-fcheck-machine-writes", "-fno-ipa-ra", "-S",
        root / "short.x", "-o", "short.s")
    text = Path("short.s").read_text()
    assert "%lo(word)(" in text
    frame = text.split("distant:", 1)[1].split(".size", 1)[0]
    assert ",sp,2047" in frame and "ra,0(" not in frame
    if level == "-O2":
        assert "czero.eqz" in text and "czero.nez" in text
        fields = text.split("sum_bytes:", 1)[1].split(".size", 1)[0]
        assert all("addi " not in line or line.endswith(",0") for line in fields.splitlines())
        assert all(f",{n}(" in fields for n in (1, 7, 13))
        assert "lbu t" not in fields  # Keep byte operands in the compact subset for ADDW.
        assert "andi " not in fields  # An XOR of two zero-extended bytes fits in a byte.
        small = text.split("small_slot:", 1)[1].split(".size", 1)[0]
        assert any("lw " in line and "(sp)" in line for line in small.splitlines())
        half = text.split("from_half:", 1)[1].split(".size", 1)[0]
        assert "lh " in half and "slli " not in half
        for name in ("from_byte", "same"):
            assert "andi " not in text.split(name + ":", 1)[1].split(".size", 1)[0]
    else:
        assert "cm.push {ra,s0" in text and "cm.popret " in text
    run(assembler, *short, "short.s", "-o", "short.o")
    run(ld, "-e", "_start", "start.o", "short.o", "-o", "short")
    if qemu:
        cpu = f"rv{bits},d=false,zcd=false,zcmp=true,zicond=true"
        result = subprocess.run([qemu, "-cpu", cpu, "./short"], capture_output=True, timeout=30)
        if b"Property" not in result.stderr:
            result.check_returncode()
run(cc, *target, "-O2", "-c", start, "-o", "start.o")

run(cc, "-target", f"riscv{bits}-unknown-elf", f"-march=rv{bits}imac_zba", "-O2",
    "-S", root / "../../language/switch/tables.x", "-o", "dispatch.s")
masked = Path("dispatch.s").read_text().split("masked_default:", 1)[1].split(".size", 1)[0]
assert ("sh3add " if bits == "64" else "sh2add ") in masked
assert "bltu " not in masked and "bgeu " not in masked
assert "add.uw " not in masked
assert any(("%lo(" in line and ("lw " in line or "ld " in line)) for line in masked.splitlines())

if bits == "64":
    for cpu in ("generic-rv64", "sifive-u74", "thead-c906", "thead-c910"):
        run(cc, *short, "-O2", "-mtune=" + cpu, "-S", root / "short.x", "-o", "loads.s")
        body = Path("loads.s").read_text().split("sum_bytes:", 1)[1].split(".size", 1)[0]
        # U74 bypasses a load to the late integer ALU without a stall.
        assert (body.rindex("lbu ") < body.index("addw ")) == (cpu != "sifive-u74")

# Force an alternate frame temporary, then leave no preserved color for
# the indirect function pointer live across the calls that use it.
preserved = [8, 9, *range(18, 28)]
for source, fixed, flags in [("frame_scratch.x", [5, 6, 7], []), ("indirect.x", preserved, ["-fno-ipa-ra"])]:
    run(cc, *target, "-O2", *flags, *[f"-ffixed-x{n}" for n in fixed], "-fcheck-machine-writes",
        "-c", root / source, "-o", "test.o")
    run(ld, "-e", "_start", "start.o", "test.o", "-o", "test")
    if qemu:
        run(qemu, "./test")

# Give the linked TLS block its own space and initialize through both
# access models, without depending on a particular section order.
Path("start.s").write_text(""".text
.globl _start
_start:
  addi sp,sp,-32
  mv tp,sp
  call tls_address_entry
  li a1,5
  sw a1,0(a0)
  sw zero,4(a0)
  call tls_external_address_entry
  li a1,11
  sw a1,0(a0)
  sw zero,4(a0)
  call tls_models_entry
  addi a0,a0,-17
  li a7,93
  ecall
.section .tdata,"awT",@progbits
.globl external_tls
.type external_tls,@tls_object
.balign 8
external_tls:
  .quad 11
""")
run(assembler, *target, "start.s", "-o", "start.o")
run(cc, *target, "-O2", "-fcheck-machine-writes", "-c", root / "../../backend/native/tls_models.x", "-o", "test.o")
run(ld, "-e", "_start", "start.o", "test.o", "-o", "test")
if qemu:
    run(qemu, "./test")

for visibility in ("default", "hidden"):
    opts = [*target, "-O2", "-fPIC", "-fcheck-machine-writes", "-fvisibility=" + visibility]
    run(cc, *opts, "-S", root / "pic.x", "-o", "pic.s")
    text = Path("pic.s").read_text()
    assert ("%got_pcrel_hi(item)" in text) == (visibility == "default")
    assert "%tlsdesc_hi(" in text and "%tlsdesc_call(" in text
    run(assembler, *target, "pic.s", "-o", "pic.o")
    run(ld, "-shared", "-o", "pic.so", "pic.o")

run(cc, *target, "-O2", "-DTEST_MAIN=test_entry", "-c", start, "-o", "start.o")
run(cc, *target, "-O2", "-fpie", "-c", root / "../../language/switch/tables.x", "-o", "tables.o")
run(ld, "-e", "_start", "start.o", "tables.o", "-o", "tables")
if qemu:
    run(qemu, "./tables")

for isa in ["i", "ia", "i_zmmul", "imac_zba_zbb_zbs"] + (["e", "ec"] if bits == "32" else []):
    target = ["-target", f"riscv{bits}-unknown-elf", f"-march=rv{bits}{isa}"]
    if isa == "e":
        target.append("-mabi=ilp32e")
    run(cc, *target, "-O2", "-c", start, "-o", "start.o")
    sources = [root / "integer.x", root / "soft.x"]
    if bits == "64":
        sources.append(root / "extended.x")
        if "zba" in isa:
            run(cc, *target, "-O2", "-S", sources[-1], "-o", "extended.s")
            text = Path("extended.s").read_text()
            for op in ("addw", "mulw", "divuw", "add.uw", "sh2add.uw"):
                assert op + " " in text, op
            assert "addiw " not in text.split("signed_sum:", 1)[1].split(".size", 1)[0]
    if "a" in isa:
        sources.append(root / "atomic.x")
    else:
        result = subprocess.run([cc, *target, "-S", root / "atomic.x"], capture_output=True, text=True)
        assert result.returncode and "atomic operation" in result.stderr
    for source in sources:
        for level in ["-O0", "-O2", "-Os"]:
            run(cc, *target, level, "-fcheck-machine-writes", "-c", source, "-o", "test.o")
            run(ld, "-e", "_start", "start.o", "test.o", "-o", "test")
            if qemu:
                run(qemu, "./test")

abi = "lp64d" if bits == "64" else "ilp32d"
result = subprocess.run([cc, "-target", f"riscv{bits}-unknown-elf", f"-march=rv{bits}imac",
                         "-mabi=" + abi, "-S", root / "soft.x"], capture_output=True, text=True)
assert result.returncode and "requires the D extension" in result.stderr


flags = ["-target", f"riscv{bits}-unknown-linux-gnu", f"-march=rv{bits}gc"]
run(cc, *flags, "-g", "-O2", "-fno-ipa-ra", "-fcheck-machine-writes", "-S", root / "system.x", "-o", "system.s")
text = Path("system.s").read_text()
for token in ("fence rw,iorw", "ecall", "ebreak", "wfi", "csrrci", ".cfi_signal_frame"):
    assert token in text, token
assert text.count("\tmret\n") == 2 and text.count("\tsret\n") == 2
run(assembler, *flags, "system.s", "-o", "system.o")
# The architecture CPU supplies both inherited and local operand names.
# The same spelling can denote different fields in one instruction.
Path("board.xm").write_text(f"""cpu "board" {{
    architecture = "riscv";
    inherits = "generic-rv{bits}";
    operand_names = ["csr.lights=1984", "u5.lights=3", "csr.toolarge=4096", "u6.half=32",
                     "fence.rw=12", "fence.both=3"];
}}
""")
board = [*flags[:2], "--model=board.xm", "-march=board"]
for csr, mask in (("lights", "lights"), ("1984", "3")):
    Path("board.s").write_text(f".text\ncsrrsi a0,{csr},{mask}\ncsrrs a0,mhartid,zero\n")
    run(assembler, *board, "board.s", "-o", csr + ".o")
assert Path("lights.o").read_bytes() == Path("1984.o").read_bytes()
Path("board.s").write_text(".text\ncsrrsi a0,toolarge,0\n")
assert subprocess.run([assembler, *board, "board.s", "-o", "bad.o"], capture_output=True).returncode > 0

Path("board.s").write_text(".text\nslli a0,a0,half\n")
shift = subprocess.run([assembler, *board, "board.s", "-o", "shift.o"], capture_output=True)
assert (shift.returncode == 0) == (bits == "64"), shift.stderr

Path("board.x").write_text('global void order() { $::_fence(3, "rw"); }')
run(cc, *board, "-S", "board.x", "-o", "board.s")
assert "fence both,io" in Path("board.s").read_text()
run(assembler, *board, "board.s", "-o", "board.o")

reader = 'global uptr read() { uptr x; $::_csrrsi(x, "%s", "lights"); return x; }'
Path("board.x").write_text(reader % "lights")
run(cc, *board, "-S", "board.x", "-o", "board.s")
assert ",1984,3" in Path("board.s").read_text()
for name in ("light", "toolarge", "mhartdi"):
    Path("board.x").write_text(reader % name)
    result = subprocess.run([cc, *board, "-S", "board.x"], capture_output=True, text=True)
    assert result.returncode > 0, name
    if name != "toolarge":
        guess = "lights" if name == "light" else "mhartid"
        assert "operand type 'csr'" in result.stderr and f"did you mean '{guess}'?" in result.stderr, result.stderr

# Exercise the save and restore sequences in user mode. Replace only
# the privileged returns, so a normal call can simulate trap entry.
Path("stub.s").write_text(text.replace("\tmret\n", "\tret\n").replace("\tsret\n", "\tret\n"))
Path("start.s").write_text(""".text
.globl _start
_start:
  li t0,42
  li a0,42
  li a7,42
  fcvt.s.w fa0,t0
  csrrwi zero,fflags,1
  call tick
  call increment
  li t1,42
  bne t0,t1,fail
  bne a0,t1,fail
  bne a7,t1,fail
  fcvt.w.s t0,fa0,rtz
  bne t0,t1,fail
  csrrs t0,fflags,zero
  li t1,1
  bne t0,t1,fail
  la t0,ticks
  lw t0,0(t0)
  li t1,5
  bne t0,t1,fail
  call exit_zero
fail:
  li a0,1
  li a7,93
  ecall
""")
run(assembler, *flags, "stub.s", "-o", "stub.o")
run(assembler, *flags, "start.s", "-o", "start.o")
run(ld, "-e", "_start", "start.o", "stub.o", "-o", "system")
if qemu:
    run(qemu, "./system")

if not qemu:
    print("missing qemu-riscv" + bits)
    sys.exit(77)
