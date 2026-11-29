# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check whole-program bindings, direct interfaces, and execution."""
import platform
import re
import shutil
import subprocess
import sys
from pathlib import Path

cc, assembler, cross_ld, arch, output = sys.argv[1:]
here = Path(__file__).resolve().parent
root = here.parents[2]
work = Path(output).resolve()
work.mkdir(parents=True, exist_ok=True)
provider = here / "whole_program_provider.x"
caller = here / "whole_program_caller.x"


def run(*args, fails=False):
    result = subprocess.run(args, cwd=work, capture_output=True, text=True, timeout=60)
    assert (result.returncode != 0) == fails, (
        args, result.returncode, result.stdout[-1200:], result.stderr[-2500:])
    return result


def require(*tools):
    missing = [tool for tool in tools if not shutil.which(tool)]
    if missing:
        print(f"skipping {arch}: unavailable tools {', '.join(missing)}")
        sys.exit(77)


def bindings(obj):
    return {fields[7]: fields[4] for line in run("llvm-readelf", "-sW", obj).stdout.splitlines()
            if len(fields := line.split()) >= 8 and fields[0].endswith(":")
            and fields[6] != "UND"}


require("llvm-readelf")
entry = "test_main"
if arch == "x86_64":
    if platform.system() != "Linux" or platform.machine() not in ("x86_64", "amd64"):
        sys.exit(77)
    require("ld.bfd")
    flags = ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"]
    abi = "sysv_abi"
    startup = work / "start.s"
    startup.write_text(".text\n.globl _start\n_start:\n call test_main\n"
                       " movl %eax,%edi\n movl $60,%eax\n syscall\n")
    gnu_ld = "ld.bfd"
    ldflags = []
elif arch == "aarch64":
    require("qemu-system-aarch64", "aarch64-linux-gnu-ld")
    flags = ["-target", "aarch64-none-elf", "-mabi=aapcs64"]
    abi = "aapcs64"
    support = root / "test/target/aarch64/codegen"
    startup = support / "start.s"
    gnu_ld = "aarch64-linux-gnu-ld"
    ldflags = ["-T", support / "bare.ld"]
else:
    require("qemu-system-mips64", "llvm-objcopy", "mips64-elf-ld")
    flags = ["-mprofile=vr4300-o32"]
    abi = "o32"
    support = root / "benchmark/mips32"
    startup = support / "startup.s"
    gnu_ld = "mips64-elf-ld"
    ldflags = ["-T", support / "bare.ld"]
    entry = "benchmark_main"


def execute(image):
    if arch == "x86_64":
        run(work / image)
    elif arch == "aarch64":
        run("qemu-system-aarch64", "-M", "virt", "-cpu", "cortex-a57", "-nographic",
            "-semihosting", "-kernel", image)
    else:
        run("llvm-objcopy", "-O", "binary", image, "program.bin")
        template = (support / "wrapper.s.in").read_text()
        (work / "wrapper.s").write_text(template.replace("@IMAGE@", "program.bin"))
        run(assembler, "-target", "mips64-unknown-elf", "-march=vr4300", "-mabi=n64",
            "wrapper.s", "-o", "wrapper.o")
        run(cross_ld, "-T", support / "wrapper.ld", "wrapper.o", "-o", "wrapper")
        run("qemu-system-mips64", "-M", "malta", "-cpu", "R4000", "-m", "64M",
            "-bios", "none", "-kernel", "wrapper", "-display", "none", "-serial", "none",
            "-serial", "none", "-serial", "stdio", "-monitor", "none", "-no-reboot",
            "-semihosting")


exports = work / "exports"
exports.write_bytes(f"{entry}\r\n\r\n".encode())
more_exports = work / "more-exports"
more_exports.write_text("wp_listed_object\n")
whole = ["-fwhole-program", f"-fwhole-program-exports={exports}",
         f"-fwhole-program-exports={more_exports}"]
compile_flags = [*flags, "-O2", "-fno-eval-calls", f'-DWP_ABI="{abi}"', f"-DWP_START={entry}"]
if arch == "x86_64":
    compile_flags += ["-DWP_HOST"]
run(assembler, *flags, startup, "-o", "start.o")
single = run(cc, *compile_flags, *whole, "-S", "--print-call-interfaces",
             provider, caller, "-o", "whole.s")
asm = (work / "whole.s").read_text()
assert not re.search(r'(?m)^\s*\.globl\s+"?wp_local"?\s*$', asm), asm[:1200]
assert re.search(r'(?m)^"?wp_local"?:', asm), asm[:1200]
# A private call that survives inlining reads the common constant object.
helper = re.search(r'(?ms)^"?(__cross_static_\w+_inspect)"?:\n(.*?)^\.size ', asm)
assert helper and re.search(r'(?<![\w.])(?:13|0xd)(?![\w.])', helper[2]), helper and helper[2]
run(assembler, *flags, "whole.s", "-o", "whole.o")
named = run(cc, *compile_flags, *whole, "-c", "--print-call-interfaces",
            f"left={provider}", f"right={caller}", "-o", "named.o")
public = {entry, "wp_listed_object", "wp_api", "wp_callback",
          "wp_object_address", "wp_used", "wp_retained", "wp_explicit"}
if arch == "x86_64":
    public |= {"wp_manual", "wp_raw"}
boundary = {"wp_provider", "wp_peer", "wp_shared"}
for obj, log, expected_public in (("whole.o", single.stderr, public),
                                  ("named.o", named.stderr, public | boundary)):
    table = bindings(obj)
    for name in expected_public:
        assert table.get(name) == "GLOBAL", (obj, name, table.get(name))
    for name in {"wp_local", "wp_local_storage", "wp_indirect", "wp_escaped",
                 "wp_initialized_address"} | (boundary - expected_public):
        assert table.get(name) == "LOCAL", (obj, name, table.get(name))
    for name in ("wp_unused", "wp_written", "wp_inline", "wp_constant",
                 "inline_seed", "private_slot", "private_target", "private_table"):
        assert name not in table, (obj, name)
    assert not any("local_seed" in name for name in table), obj
    interfaces = {name: mode for name, mode in re.findall(
        r"(?m)^call-interface\t([^\t]+)\t([^\t]+)", log)}
    assert interfaces.get("wp_local") == "private", interfaces
    assert "\twp_indirect\tfixed\treason=address-taken" in log, log[-2000:]
    for name in expected_public & interfaces.keys():
        assert interfaces[name] == "fixed", (name, interfaces[name])

run(cc, *compile_flags, "-c", provider, caller, "-o", "plain.o")
run(cc, *compile_flags, *whole, "-fno-whole-program", "-c", provider, caller, "-o", "disabled.o")
assert (work / "plain.o").read_bytes() == (work / "disabled.o").read_bytes()
assert bindings("plain.o")["wp_local"] == "GLOBAL"
deps = run(cc, *compile_flags, *whole, "-M", provider, caller).stdout
assert str(exports) in deps and str(more_exports) in deps, deps
missing = run(cc, *compile_flags, "-fwhole-program", "-fwhole-program-exports=absent",
              "-S", provider, caller, "-o", "absent.s", fails=True)
assert "cannot read whole-program exports file 'absent'" in missing.stderr, missing.stderr

(work / "bad-export.x").write_text("[[export(1)]] global i32 bad() { return 0; }\n")
bad_export = run(cc, *compile_flags, "-fwhole-program", "-S", "bad-export.x",
                 "-o", "bad-export.s", fails=True)
assert "export does not take arguments" in bad_export.stderr, bad_export.stderr

(work / "default.x").write_text('global i32 entry() [[link_name("_start")]] { return 0; }\n'
                                'global i32 main() { return 1; }\n')
default = run(cc, *compile_flags, "-fwhole-program", "-c", "--print-call-interfaces",
              "default.x", "-o", "default.o")
assert "\t_start\tfixed\t" in default.stderr, default.stderr
assert bindings("default.o").get("_start") == "GLOBAL"
assert "main" not in bindings("default.o")

(work / "outside.x").write_text("u32 wp_local(in u32 a, in u32 b, out u32 c);\n"
                                "volatile u32 wp_local_storage;\n"
                                "global u32 outside() {\n"
                                "  u32 other;\n"
                                "  return wp_local(wp_local_storage, 0u32, other) + other;\n"
                                "}\n")
run(cc, *compile_flags, "-c", "outside.x", "-o", "outside.o")
linkers = (gnu_ld,) if arch == "x86_64" else (gnu_ld, cross_ld)
for linker in linkers:
    for obj in ("whole.o", "named.o"):
        run(linker, *ldflags, "start.o", obj, "-o", "program")
        execute("program")
    failure = run(linker, *ldflags, "start.o", "whole.o", "outside.o",
                  "-o", "unresolved", fails=True)
    assert "wp_local" in failure.stderr and "wp_local_storage" in failure.stderr, failure.stderr
