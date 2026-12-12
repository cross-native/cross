# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run x86-64 dynamic links under the host glibc loader."""

import os
from pathlib import Path
import platform
import shutil
import struct
import subprocess
import sys

cc, ld, directory = sys.argv[1:]
gcc, readelf, ar, gnu_ld = (shutil.which(tool) for tool in ("gcc", "readelf", "ar", "ld"))
if sys.platform != "linux" or platform.machine() != "x86_64" or not all((gcc, readelf, ar)):
    sys.exit(77)
out = Path(directory).resolve()
out.mkdir(parents=True, exist_ok=True)


def run(*args, env=None):
    result = subprocess.run(args, cwd=out, timeout=30, capture_output=True, text=True, env=env)
    assert result.returncode == 0, (args, result.returncode, result.stdout, result.stderr)
    return result.stdout


def host_file(name):
    return Path(run(gcc, "-print-file-name=" + name).strip())


libc = host_file("libc.so.6")
libc_script = host_file("libc.so")
loader = Path("/lib64/ld-linux-x86-64.so.2")
crt = {name: host_file(name + ".o") for name in ("crt1", "Scrt1", "crti", "crtn")}
if not all(path.is_absolute() and path.is_file() for path in (libc, libc_script, loader, *crt.values())):
    sys.exit(77)
if "GLIBC_" not in run(readelf, "-V", libc):
    sys.exit(77)


def source(name, content):
    (out / name).write_text(content)


def compile_cross(source, obj):
    run(cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-O2", "-fPIC",
        "-c", source, "-o", obj)


def tags(file, *options):
    return run(readelf, "-W", *options, file)


def assert_records(text, *items):
    for item in items:
        assert item in text, (item, text)


def headers(file):
    data = (out / file).read_bytes()
    phoff, = struct.unpack_from("<Q", data, 32)
    stride, count = struct.unpack_from("<HH", data, 54)
    return [struct.unpack_from("<II6Q", data, phoff + i * stride) for i in range(count)]


source("weak.s", """
.weak optional_hook
.globl main
.text
main:
    movl $optional_hook, %eax
    ret
.section .note.GNU-stack,"",@progbits
""")
run(gcc, "-c", "weak.s", "-o", "weak.o")
begin, end = host_file("crtbegin.o"), host_file("crtend.o")
for name, objects in (("weak", ["weak.o"]), ("startup", [begin, "weak.o", end])):
    if name == "startup" and not (begin.is_file() and end.is_file()):
        continue
    run(ld, "-dynamic-linker", loader, crt["crt1"], crt["crti"], *objects,
        libc_script, crt["crtn"], "-o", name)
    records = tags(name, "-r")
    assert "optional_hook" not in records and "_ITM_" not in records, records
    assert run("./" + name) == ""


source("library.x", """
[[link_name("shared_value")]] global i32 shared_value = 7;
[[thread_local, tls_model("initial-exec"), link_name("cross_tls")]]
static i32 state = 9;

[[link_name("cross_add"), abi("sysv_abi")]]
global i32 add(i32 value) { return shared_value + value; }
[[link_name("bump_cross_tls"), abi("sysv_abi")]]
global i32 bump() { state = state + 1; return state; }

[[link_name("private_helper"), abi("sysv_abi")]]
global i32 helper() { return -5; }
""")
source("hooks.c", """
#include <stdio.h>
extern int shared_value, cross_add(int);
int (*address_from_library(void))(int) { return cross_add; }
static __thread int gd_value = 4;
int increment_gd(void) { return ++gd_value; }
__attribute__((constructor)) static void initialize(void) { ++shared_value; }
__attribute__((destructor)) static void finalize(void) { puts("fini"); }
""")
source("exports.map", """
ABI_1 {
  global: cross_add; shared_value; bump_cross_tls; increment_gd; address_from_library;
  local: *;
};
""")
compile_cross("library.x", "library.o")
run(gcc, "-fPIC", "-c", "hooks.c", "-o", "hooks.o")
library = "libcross_dynamic.so.1"
run(ld, "-shared", "-soname", library, "--version-script=exports.map",
    "library.o", "hooks.o", libc, "-o", library)
info = tags(library, "-d", "-V", "-r", "--dyn-syms")
assert_records(info, "(SONAME)", library, "(INIT_ARRAY)", "(FINI_ARRAY)", "(VERDEF)",
               "cross_add@@ABI_1", "R_X86_64_TPOFF64", "R_X86_64_DTPMOD64", "R_X86_64_RELATIVE")
assert "private_helper" not in info
assert 3 not in [h[0] for h in headers(library)]
assert [h[1] for h in headers(library) if h[0] == 0x6474e551] == [6]

source("cross-main.x", """
[[link_name("puts"), abi("sysv_abi")]] i32 puts(const u8 *s);
[[link_name("cross_add"), abi("sysv_abi")]] i32 cross_add(i32 value);
[[link_name("bump_cross_tls"), abi("sysv_abi")]] i32 bump_cross_tls();
[[link_name("increment_gd"), abi("sysv_abi")]] i32 increment_gd();
[[link_name("main"), abi("sysv_abi")]]
global i32 main() {
    puts("Cross main");
    return cross_add(34) == 42 && bump_cross_tls() == 10 && increment_gd() == 5 ? 0 : 1;
}
""")
compile_cross("cross-main.x", "cross-main.o")

source("choice.c", "int choice(void) { return PICK; }\n")
run(gcc, "-fPIC", "-DPICK=20", "-c", "choice.c", "-o", "archive.o")
run(ar, "rcs", "libpick.a", "archive.o")
run(gcc, "-fPIC", "-DPICK=21", "-c", "choice.c", "-o", "choice.o")
run(ld, "-shared", "-soname", "libpick.so", "choice.o", "-o", "libpick.so")
run(ld, "-shared", "-soname", "libunused.so", "choice.o", "-o", "libunused.so")
source("libwrapped.so", f"GROUP ( {library} AS_NEEDED ( libunused.so ) )\n")

run(ld, "-pie", "-z", "now", "--dynamic-linker=" + str(loader), crt["Scrt1"], crt["crti"],
    "cross-main.o", "-L.", "-lwrapped", libc, crt["crtn"], "-rpath", "$ORIGIN", "-o", "cross")
assert run("./cross") == "Cross main\nfini\n"
info = tags("cross", "-d", "-V", "-r", "-l")
assert_records(info, "BIND_NOW",
               "(RUNPATH)", "(NEEDED)", "libc.so.6", library, "R_X86_64_JUMP_SLOT", "R_X86_64_GLOB_DAT",
               "GLIBC_", "ABI_1", "INTERP", "GNU_RELRO", "GNU_STACK")
assert "libunused.so" not in info

source("c-main.c", """
#include <stdio.h>
extern int shared_value, cross_add(int), choice(void);
extern int (*address_from_library(void))(int);
extern void *old_memcpy(void *, const void *, unsigned long);
__asm__(".symver old_memcpy,memcpy@GLIBC_2.2.5");
int main(void) {
    char message[6];
    old_memcpy(message, "C main", 6);
    printf("%.*s %d %d\\n", 6, message, shared_value, choice());
    return !(shared_value++ == 8 && cross_add(33) == 42 && address_from_library() == cross_add);
}
""")
run(gcc, "-fno-pic", "-fno-pie", "-c", "c-main.c", "-o", "c-main.o")
starts = [crt["crt1"], crt["crti"], "c-main.o"]
for now in (False, True):
    name = "c-now" if now else "c-lazy"
    binding = "now" if now else "lazy"
    run(ld, "-z", binding, *starts, "-L.", "-Bstatic", "-lpick", "-Bdynamic",
        "--as-needed", "-lunused", "-lwrapped", "-L" + str(libc_script.parent), "-lc",
        crt["crtn"], "--disable-new-dtags", "-rpath", "$ORIGIN", "-o", name)
    assert run("./" + name) == "C main 8 20\nfini\n"
    assert run("./" + name, env={**os.environ, "LD_BIND_NOW": "1"}) == "C main 8 20\nfini\n"
    info = tags(name, "-d", "-V", "-r", "-l")
    assert_records(info, "R_X86_64_COPY", "R_X86_64_GLOB_DAT", "R_X86_64_JUMP_SLOT",
                   "memcpy@GLIBC_2.2.5", "(RPATH)", "GNU_RELRO", "GNU_STACK", "DYNAMIC",
                   "(HASH)", "(GNU_HASH)", "(VERNEED)", "libc.so.6", library)
    assert ("BIND_NOW" in info) == now and "(RUNPATH)" not in info
    assert "libunused.so" not in info and "libpick.so" not in info
    relro, = (h for h in headers(name) if h[0] == 0x6474e552)
    relro_end = (relro[3] + relro[6]) & -4096
    slots = [int(line.split()[0], 16) for line in info.splitlines() if "R_X86_64_JUMP_SLOT" in line]
    assert slots and all((slot < relro_end) == now for slot in slots)

run(ld, *starts, "-L.", "--as-needed", "-lpick", "-lwrapped", libc, crt["crtn"],
    "-rpath", "$ORIGIN", "-o", "dynamic-choice")
assert run("./dynamic-choice") == "C main 8 21\nfini\n"

source("dependent.c", "extern int choice(void); int dependent(void) { return choice(); }\n")
source("dependency-main.c", "extern int dependent(void); int main(void) { return dependent() != 21; }\n")
run(gcc, "-fPIC", "-c", "dependent.c", "dependency-main.c")
run(ld, "-shared", "-soname", "libdependent.so", "dependent.o", "-o", "libdependent.so")
run(ld, crt["crt1"], crt["crti"], "dependency-main.o", "-L.", "--as-needed", "-ldependent", "-lpick",
    libc, crt["crtn"], "-rpath", "$ORIGIN", "-o", "dependency-main")
assert run("./dependency-main") == ""
assert_records(tags("dependency-main", "-d"), "libdependent.so", "libpick.so")

source("dlopen.c", """
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
int main(void) {
    void *handle = dlopen("./libcross_dynamic.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (!handle) { puts(dlerror()); return 1; }
    int (*add)(int) = dlvsym(handle, "cross_add", "ABI_1");
    int (*tls)(void) = dlsym(handle, "bump_cross_tls");
    int (*gd)(void) = dlsym(handle, "increment_gd");
    if (!add || !tls || !gd || dlsym(handle, "private_helper") || add(34) != 42 ||
        tls() != 10 || gd() != 5) return 2;
    puts("dlopen");
    return dlclose(handle);
}
""")
run(gcc, "dlopen.c", "-ldl", "-o", "dlopen")
assert run("./dlopen") == "dlopen\nfini\n"

if gnu_ld and "GNU ld" in run(gnu_ld, "--version"):
    run(gnu_ld, "--dynamic-linker=" + str(loader), *starts, "archive.o", "-L" + str(libc_script.parent), "-lc",
        "./" + library, crt["crtn"], "-rpath", "$ORIGIN", "-o", "gnu")
    assert run("./gnu") == "C main 8 20\nfini\n"
    assert_records(tags("gnu", "-r", "-V"), "R_X86_64_COPY", "R_X86_64_GLOB_DAT",
                   "R_X86_64_JUMP_SLOT", "memcpy@GLIBC_2.2.5", "ABI_1")
