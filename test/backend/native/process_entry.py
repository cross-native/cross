# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the manual's Linux program and check the initial stack after calls."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, ld, arch = sys.argv[1:]
manual = Path(__file__).resolve().parents[3] / "doc/language.md"
program = manual.read_text().split("## Program entry\n")[1].split("```x\n")[1].split("```")[0]
Path("args.x").write_text(program)

# A call with more arguments than there are argument registers, made
# before walking the list. Force a real frame and check both ends of it.
Path("stack.x").write_text(program.split('[[abi("linux-start")')[0] + """
[[noinline]] global uptr check(u8 *p, uptr a, uptr b, uptr c, uptr d,
                              uptr e, uptr f, uptr g, uptr h, uptr i) {
    if ((uptr)p % 64 || a+b+c+d+e+f+g+h+i != 45) return 1;
    p[0] = 17;
    p[65536] = 29;
    return 0;
}

[[abi("linux-start"), noreturn, link_name("_start"), variadic(void *ap "va_list")]]
global void start(uptr argc, ...) {
    [[aligned(64)]] stack u8 data[65537];
    if (check(data, 1,2,3,4,5,6,7,8,9) || data[0] != 17 || data[65536] != 29) exit(2);
    for (uptr i = 0; i < argc; ++i) print($::variadic_next(ap, const u8 *));
    if ($::variadic_next(ap, uptr)) exit(3);
    for (;;) {
        const u8 *s = $::variadic_next(ap, const u8 *);
        if (!s) break;
        print(s);
    }
    uptr page = 0;
    for (;;) {
        uptr tag = $::variadic_next(ap, uptr);
        uptr value = $::variadic_next(ap, uptr);
        if (!tag) break;
        if (tag == 6) page = value;
    }
    exit(page ? 0 : 4);
}
""")

Path("dynamic.x").write_text(Path("stack.x").read_text().replace("data[65537]", "data[65537 + argc]"))

targets = {
    "x86_64": ["x86_64"],
    "aarch64": ["aarch64"],
    "arm": ["armv7"],
    "powerpc": ["powerpc"],
    "mips": ["mips", "mipsel", "mips64", "mips64el", "mipsn32", "mipsn32el"],
    "riscv": ["riscv32", "riscv64"],
}


def run(*args):
    return subprocess.run(args, check=True, timeout=60)


def diagnostics(flags):
    entry = '[[abi("linux-start"), noreturn]] global void start()'
    for source, expected in (
        (entry + ' { return; }', "return statement in noreturn"),
        (entry.replace("start()", "start(u16 argc)") + ' { $::trap(); }', "cannot place"),
        (entry + ' {}', "control reaches end of entry"),
        (entry + ' { if ($::stack_address()) $::trap(); }', "control reaches end of entry"),
        (entry + ' { uptr a = $::return_address(); $::trap(); }', "no return address"),
        (entry + '; global void f() { start(); }', "entry function"),
        (entry + ' { $::trap(); } $::eval(start());', "entry function"),
        (entry + '; global uptr f() { return (uptr)&start; }', "entry function"),
        ('typedef void (*P)() [[abi("linux-start")]]; global void f(P p) { p(); }', "entry ABI"),
        ('[[abi("linux-start")]] global void start() { $::trap(); }', "managed noreturn"),
        ('[[abi("linux-start"), noreturn, naked]] global void start();', "managed noreturn"),
    ):
        Path("bad.x").write_text(source)
        p = subprocess.run([cc, *flags, "-Wno-invalid-noreturn", "-S", "bad.x", "-o", "bad.s"],
                           capture_output=True, text=True, timeout=30)
        assert p.returncode and "bad.x:1:" in p.stderr and expected in p.stderr, (source, p.stderr)

    Path("end.x").write_text('[[noreturn]] global void stop(); ' + entry + ' { stop(); }')
    run(cc, *flags, "-O2", "-S", "end.x", "-o", "end.s")
    trap = {"x86_64": "ud2", "aarch64": "brk", "arm": ".inst 0xe7f000f0",
            "mips": "break", "powerpc": "trap", "riscv": "ebreak"}[arch]
    assert trap in Path("end.s").read_text().split("stop", 1)[1]

    if arch == "arm":
        # A live argument may occupy LR until it is stored for the call.
        # There is no incoming LR save slot for the verifier to find.
        params = ", ".join(["uptr"] * 14)
        args = ", ".join(f"words[{i}]" for i in range(14))
        Path("pressure.x").write_text(f"""
global volatile uptr words[14];
global void take({params});
{entry} {{
    take({args});
    $::trap();
}}
""")
        run(cc, *flags, "-O2", "-fcheck-machine-writes", "-c", "pressure.x", "-o", "pressure.o")

    if arch == "x86_64":
        # The contract also applies to a user model with another name.
        model = 'abi "boot" { architecture = "x86-64"; inherits = "linux-start"; '
        Path("boot.x").write_text(entry.replace("linux-start", "boot") + ' { $::trap(); }')
        for option, reason in (("", ""), ("return_address_bytes = 8;", "no_caller ABI")):
            Path("boot.xm").write_text(model + option + "}")
            p = subprocess.run([cc, *flags, "--model=boot.xm", "-g", "-S", "boot.x", "-o", "boot.s"],
                               capture_output=True, text=True, timeout=30)
            if reason:
                assert p.returncode and reason in p.stderr, p.stderr
            else:
                p.check_returncode()
                assert ".cfi_undefined %rip" in Path("boot.s").read_text()


missing = []
for machine in targets[arch]:
    triple = machine + ("-unknown-linux-gnueabihf" if arch == "arm" else "-unknown-linux-gnu")
    flags = ["-target", triple]
    if machine.startswith("mipsn32"):
        flags = ["-target", machine.replace("n32", "64") + "-unknown-linux-gnuabin32", "-DLINUX_N32"]
    elif arch == "mips":
        flags += ["-mabi=n64", "-march=mips64r2"] if "64" in machine else ["-mabi=o32", "-march=mips32r2"]
    if machine == targets[arch][0]:
        diagnostics(flags)
    emulator = "qemu-" + {"powerpc": "ppc", "armv7": "arm"}.get(machine, machine)
    qemu = shutil.which(emulator) or shutil.which(emulator + "-static")
    if not qemu:
        missing.append(emulator)
    for pie in (False, True):
        for name, opt in (("args", "-O2"), ("stack", "-O0"), ("stack", "-Oz"), ("dynamic", "-O2")):
            image = machine + "-" + name + opt + ("-pie" if pie else "")
            obj = image + ".o"
            run(cc, *flags, opt, "-g", "-fcheck-machine-writes", "-save-temps",
                *(["-fPIE"] if pie else []), "-c", name + ".x", "-o", obj)
            body = Path(image + ".s").read_text().split("\n_start:")[1].split(".size")[0]
            assert re.search(r"\.cfi_undefined\s+", body), image
            run(ld, "-static", *(["-pie"] if pie else []), "-e", "_start", obj, "-o", image)
            if not qemu:
                continue
            for args in ([], ["one"], ["two", "", "four words", *map(str, range(25))]):
                env = {"ENTRY": "env with spaces"}
                wanted = ["./" + image, *args]
                if name != "args":
                    wanted.append("ENTRY=" + env["ENTRY"])
                out = subprocess.check_output([qemu, "./" + image, *args], env=env, timeout=20)
                assert out == ("\n".join(wanted) + "\n").encode(), (image, out)
if missing:
    print("Missing", *missing)
    sys.exit(77)
