# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check module-relative TLS offsets and read them in two live threads."""
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys

cc, ld, mode, arch, directory = sys.argv[1:]
work = Path(directory).resolve()
work.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix(".x")
gdb, gcc, dump, readobj = map(shutil.which, ("gdb", "gcc", "llvm-dwarfdump", "llvm-readobj"))
if mode == "runtime":
    if platform.machine() != "x86_64" or platform.system() != "Linux" or not gdb or not gcc:
        sys.exit(77)
elif not dump or not readobj:
    sys.exit(77)

target, relocation = {
    "x86_64": (["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"], "R_X86_64_DTPOFF64"),
    "aarch64": (["-target", "aarch64-none-elf"], "R_AARCH64_TLS_DTPREL64"),
    "mips32": (["-target", "mips-unknown-elf", "-march=mips32r2", "-mabi=o32"],
               "R_MIPS_TLS_DTPREL32"),
    "mips64": (["-target", "mips64el-unknown-elf", "-march=mips64r2", "-mabi=n64"],
               "R_MIPS_TLS_DTPREL64"),
}[arch]


def run(*args):
    result = subprocess.run(args, text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=60)
    print(result.stdout, end="")
    result.check_returncode()
    return result.stdout


objects = []
for dynamic in ((False,) if arch.startswith("mips") else (False, True)):
    variant = "dynamic" if dynamic else "static"
    obj = work / (variant + ".o")
    objects.append(obj)
    flags = ["-fPIC", "-DDYNAMIC_TLS"] if dynamic else []
    run(cc, *target, "-O2", "-g", "-c", *flags, source, "-o", obj)
    if mode != "structure":
        continue
    run(dump, "--verify", obj)
    relocs = run(readobj, "--relocations", obj)
    debug = re.search(r"\.rela?\.debug_info \{(.*?)\}", relocs, re.S)[1]
    assert debug.count(relocation) == 2, debug
    if arch.startswith("mips"):
        assert (arch == "mips32" or debug.count("0x8000") == 2), debug
    if dynamic:
        image = work / "dynamic.so"
        run(ld, "-shared", obj, "-o", image)
        names = ("global_tls", "local_tls")
    else:
        image = work / "static.elf"
        run(ld, "-e", "touch_static", obj, "-o", image)
        names = ("exec_tls", "initial_tls")
    run(dump, "--verify", image)
    info = run(dump, "--debug-info", image)
    for name, offset in zip(names, (0, 4)):
        entry = next(die for die in info.split("DW_TAG_variable")[1:]
                     if f'("{name}")' in die)
        assert re.search(rf"DW_OP_const[48]u 0x{offset:x}, DW_OP_form_tls_address", entry), entry

if mode == "structure":
    dead = work / "discarded.x"
    dead.write_text("[[thread_local, used]] static i32 abandoned = 17;\n"
                    "global i32 entry() { return 0; }\n")
    run(cc, *target, "-g", "-fdata-sections", "-c", dead, "-o", work / "discarded.o")
    run(ld, "--gc-sections", "-e", "entry", work / "discarded.o", "-o", work / "discarded.elf")
    run(dump, "--verify", work / "discarded.elf")

if mode == "runtime":
    harness = work / "driver.c"
    harness.write_text("""#include <pthread.h>
void touch_static(int);
void touch_dynamic(int);
__attribute__((noinline)) void inspect(void) { __asm__ volatile("" ::: "memory"); }
static void *worker(void *ignored) {
    touch_static(22);
    touch_dynamic(22);
    inspect();
    return ignored;
}
int main(void) {
    pthread_t thread;
    touch_static(11);
    touch_dynamic(11);
    inspect();
    return pthread_create(&thread, 0, worker, 0) || pthread_join(thread, 0);
}
""")
    library = work / "libdebug-tls.so"
    image = work / "tls"
    run(gcc, "-shared", objects[1], "-o", library)
    run(gcc, "-g", "-pthread", "-no-pie", harness, objects[0], library, "-o", image)
    commands = ["break inspect", "run"]
    for _ in range(2):
        commands.extend(f"print {name}" for name in
                        ("exec_tls", "initial_tls", "global_tls", "'debug_info_tls.x'::local_tls"))
        commands.append("continue")
    output = run(gdb, "-nx", "-batch", image,
                 *(arg for command in commands for arg in ("-ex", command)))
    values = re.findall(r"^\$\d+ = (-?\d+)$", output, re.M)
    assert list(map(int, values)) == [28, 11, 42, 11, 39, 22, 53, 22], output
