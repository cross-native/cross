# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check TLS relocations on all ELF targets and run the x86-64 shared and PIE cases."""

from pathlib import Path
import platform
import shutil
import subprocess
import sys

cc, ld, directory, test_arch = sys.argv[1:]
out = Path(directory).resolve()
out.mkdir(parents=True, exist_ok=True)


def run(*args):
    result = subprocess.run(args, cwd=out, timeout=30, capture_output=True, text=True)
    assert result.returncode == 0, (args, result.returncode, result.stdout, result.stderr)
    return result.stdout


def write(name, content):
    (out / name).write_text(content)


def compile_unit(target, mode, action, source, output):
    abi = ["-mabi=sysv_abi"] if target == "x86_64-unknown-linux-gnu" else []
    return run(cc, "-target", target, *abi, mode, "-O2", action, source, "-o", output)


def build(target, mode, source, output):
    compile_unit(target, mode, "-c", source, output)


write("models.x", """
[[thread_local, link_name("exported_tls")]] global i32 exported_tls = 20;
[[thread_local, link_name("private_tls")]] static i32 private_tls = 10;
[[thread_local, link_name("remote_tls")]] i32 remote_tls;
[[thread_local, tls_model("local-dynamic"), link_name("bound_tls")]]
global i32 bound_tls = 30;
[[thread_local, tls_model("global-dynamic"), link_name("explicit_gd")]]
static i32 explicit_gd = 40;

[[link_name("bump_tls")]] global i32 bump_tls() {
    exported_tls = exported_tls + 1;
    private_tls = private_tls + 1;
    bound_tls = bound_tls + 1;
    explicit_gd = explicit_gd + 1;
    return exported_tls + private_tls + remote_tls + bound_tls + explicit_gd;
}
""")
write("static-models.x", """
[[thread_local, link_name("exported_tls")]] global i32 exported_tls = 20;
[[thread_local, link_name("private_tls")]] static i32 private_tls = 10;
[[thread_local, link_name("remote_tls")]] i32 remote_tls;
[[thread_local, tls_model("initial-exec"), link_name("explicit_ie")]]
static i32 explicit_ie = 40;

[[link_name("read_tls")]] global i32 read_tls() {
    return exported_tls + private_tls + remote_tls + explicit_ie;
}
""")

x86 = "x86_64-unknown-linux-gnu"
arm = "aarch64-unknown-linux-gnu"
mips = "mips-unknown-elf"
if test_arch != "mips":
    target = x86 if test_arch == "x86_64" else arm
    build(target, "-fPIC", "models.x", target + ".o")
    pic = compile_unit(target, "-fPIC", "-S", "models.x", "-")
    # Only the explicit dynamic models call the loader's resolver.
    ie = "@GOTTPOFF" if target == x86 else ":gottprel:"
    for name in ("exported_tls", "private_tls", "remote_tls"):
        assert any(ie in line and name in line for line in pic.splitlines()), pic
    calls = [line for line in pic.splitlines() if "tlsdesc_call" in line.lower()]
    assert calls and all("bound_tls" in line or "explicit_gd" in line or ".Lcross.tls." in line
                         for line in calls), calls
    assert "__tls_get_addr" not in pic
    assert ".Lcross.tls." in pic

    le = "@TPOFF" if target == x86 else ":tprel_hi12:"
    for mode in ("-fPIE", "-fno-pic"):
        build(target, mode, "static-models.x", target + mode + ".o")
        assembly = compile_unit(target, mode, "-S", "static-models.x", "-")
        for name in ("remote_tls", "explicit_ie"):
            assert any(ie in line and name in line for line in assembly.splitlines()), assembly
        if target == x86:
            assert assembly.count("%fs:(%r11)") == 2 and "addq\t%fs:" not in assembly, assembly
        for name in ("exported_tls", "private_tls"):
            marker = "%fs:" + name + le if target == x86 else le + name
            assert marker in assembly, assembly

if test_arch == "mips":
    for mode in ("-fPIC", "-fPIE"):
        build(mips, mode, "static-models.x", "mips" + mode + ".o")
        assembly = run(cc, "-target", mips, mode, "-O2", "-S", "static-models.x", "-o", "-")
        assert "%gottprel(remote_tls)" in assembly
        assert "%gottprel(explicit_ie)" in assembly
        for name in ("exported_tls", "private_tls"):
            marker = "%gottprel" if mode == "-fPIC" else "%tprel_hi"
            assert f"{marker}({name})" in assembly, assembly

write("remote.x", """
[[thread_local, link_name("remote_tls")]] global i32 remote_tls = 50;
""")
qemu = shutil.which("qemu-aarch64")
assembler = Path(ld).with_name("as")
if test_arch == "aarch64" and qemu and assembler.is_file():
    write("arm-start.s", """
.text
.global _start
_start:
    adrp x0, __tdata_start
    add x0, x0, :lo12:__tdata_start
    sub x0, x0, #16
    msr tpidr_el0, x0
    bl bump_tls
    cmp w0, #154
    b.ne 1f
    bl bump_tls
    cmp w0, #158
1:
    cset w0, ne
    mov x8, #93
    svc #0
.section .note.GNU-stack,"",%progbits
""")
    run(assembler, "-target", arm, "arm-start.s", "-o", "arm-start.o")
    build(arm, "-fPIC", "remote.x", "arm-remote.o")
    run(ld, "arm-start.o", arm + ".o", "arm-remote.o", "-o", "arm-static")
    run(qemu, "./arm-static")

if test_arch != "x86_64":
    sys.exit(0)

gcc = shutil.which("gcc")
if sys.platform != "linux" or platform.machine() != "x86_64" or not gcc:
    sys.exit(0)


def host_file(name):
    return Path(run(gcc, "-print-file-name=" + name).strip())


libc = host_file("libc.so.6")
crt = [host_file(name + ".o") for name in ("Scrt1", "crti", "crtn")]
loader = Path("/lib64/ld-linux-x86-64.so.2")
if not all(path.is_absolute() and path.is_file() for path in (libc, loader, *crt)):
    sys.exit(0)

build(x86, "-fPIC", "remote.x", "remote.o")
run(ld, "-shared", "-soname", "libremote.so", "remote.o", "-o", "libremote.so")
run(ld, "-shared", "-soname", "libmodels.so", x86 + ".o", "./libremote.so",
    "-rpath", "$ORIGIN", "-o", "libmodels.so")

write("dlopen.c", """
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

__thread int bound_tls = 700;
static int (*bump)(void);
static pthread_barrier_t barrier;
static void *check(void *unused) {
    (void)unused;
    pthread_barrier_wait(&barrier);
    pthread_barrier_wait(&barrier);
    if (bump() != 154 || bump() != 158 || bound_tls != 700) abort();
    return NULL;
}
int main(void) {
    pthread_t thread;
    pthread_barrier_init(&barrier, NULL, 2);
    if (pthread_create(&thread, NULL, check, NULL)) return 1;
    pthread_barrier_wait(&barrier);
    void *dso = dlopen("./libmodels.so", RTLD_NOW);
    if (!dso) { puts(dlerror()); return 2; }
    bump = dlsym(dso, "bump_tls");
    if (!bump) return 3;
    pthread_barrier_wait(&barrier);
    if (bump() != 154 || bump() != 158 || bound_tls != 700) return 4;
    if (pthread_join(thread, NULL)) return 5;
    return dlclose(dso);
}
""")
run(gcc, "-rdynamic", "-pthread", "dlopen.c", "-ldl", "-o", "dlopen")
run("./dlopen")

write("pie.x", """
[[thread_local, link_name("defined_tls")]] global i32 defined_tls = 13;
[[thread_local, link_name("remote_tls")]] i32 remote_tls;
[[thread_local, link_name("cells")]] global i32 cells[4] = {4, 6, 8, 10};
[[noinline, link_name("change")]] global i32 change(in uptr index, in i32 n) {
    cells[index] = n;
    return cells[2];
}
[[link_name("main"), abi("sysv_abi")]] global i32 main() {
    if (change(1, 67) != 8 || cells[1] != 67 || change(2, 26) != 26) return 2;
    defined_tls = defined_tls + 1;
    remote_tls = remote_tls + 2;
    return defined_tls == 14 && remote_tls == 52 ? 0 : 1;
}
""")
for mode in ("-fno-pic", "-fPIE"):
    assembly = compile_unit(x86, mode, "-S", "pie.x", "-")
    assert "%fs:cells@TPOFF(,%" in assembly and "%fs:cells@TPOFF+8" in assembly, assembly
build(x86, "-fno-pic", "pie.x", "exec.o")
run(gcc, "-no-pie", "exec.o", "./libremote.so", "-Wl,-rpath,$ORIGIN", "-o", "exec")
run("./exec")
build(x86, "-fPIE", "pie.x", "pie.o")
run(ld, "-pie", crt[0], crt[1], "pie.o", libc, "./libremote.so", crt[2],
    "-rpath", "$ORIGIN", "-o", "pie")
run("./pie")

# The cursor of a large copy needs the thread pointer in a register.
write("tls-record.x", """
typedef struct Block { u64 data[1200]; } Block;
[[thread_local, link_name("items")]] global Block items = {};
[[link_name("put_block")]] global void put_block(Block *src) { items = *src; }
[[link_name("get_block")]] global void get_block(Block *dst) { *dst = items; }
""")
write("tls-record.c", """
extern void put_block(unsigned long *);
extern void get_block(unsigned long *);
int main(void) {
    unsigned long src[1200], dst[1200] = {0};
    for (int i = 0; i < 1200; ++i) src[i] = 77 + i * 3;
    put_block(src);
    get_block(dst);
    for (int i = 0; i < 1200; ++i) if (src[i] != dst[i]) return 1;
    return 0;
}
""")
for level in ("-O0", "-Os"):
    run(cc, "-target", x86, "-mabi=sysv_abi", level, "-fcheck-machine-writes",
        "-c", "tls-record.x", "-o", "tls-record.o")
    run(gcc, "-no-pie", "tls-record.o", "tls-record.c", "-o", "tls-record")
    run("./tls-record")
