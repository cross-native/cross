# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise transitive ELF inputs and version scripts under the host loader."""

import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys

ld, directory = sys.argv[1:]
gcc, readelf, gnu_ld = (shutil.which(tool) for tool in ("gcc", "readelf", "ld.bfd"))
if sys.platform != "linux" or platform.machine() != "x86_64" or not (gcc and readelf):
    sys.exit(77)
out = Path(directory).resolve()
out.mkdir(parents=True, exist_ok=True)
environment = os.environ.copy()
for variable in ("LD_LIBRARY_PATH", "LD_RUN_PATH", "LD_PRELOAD", "LD_AUDIT"):
    environment.pop(variable, None)


def run(*args, error=None, **variables):
    result = subprocess.run(args, cwd=out, timeout=30, capture_output=True,
                            text=True, env={**environment, **variables})
    if error is not None:
        assert result.returncode and error in result.stderr, (args, result)
        return result.stderr
    assert result.returncode == 0, (args, result)
    return result.stdout


def host_file(name):
    return Path(run(gcc, "-print-file-name=" + name).strip())


crt1, libc = (host_file(name) for name in ("crt1.o", "libc.so.6"))
loader = Path("/lib64/ld-linux-x86-64.so.2")
if not all(path.is_absolute() and path.is_file() for path in (crt1, libc, loader)):
    sys.exit(77)
if "GLIBC_" not in run(readelf, "-V", libc):
    sys.exit(77)


def source(name, text):
    (out / name).write_text(text)
    return name


def compile_source(name, text):
    run(gcc, "-fPIC", "-c", source(name + ".c", text), "-o", name + ".o")
    return name + ".o"


def shared(output, *inputs, tool=ld):
    run(tool, "-shared", "-soname", Path(output).name, *inputs, "-o", output)


def executable(output, obj, *flags, tool=ld, **kwargs):
    return run(tool, "--dynamic-linker=" + str(loader), crt1, obj, *flags, libc, "-o", output, **kwargs)


def dynamic(file):
    return run(readelf, "-dW", file)


def needed(file):
    return re.findall(r"\(NEEDED\).*\[([^]]+)\]", dynamic(file))


for directory in ("leaf", "middle", "wrong", "chain", "chain/deps", "chain/deps/lib64"):
    (out / directory).mkdir(parents=True, exist_ok=True)

leaf = "libdl_leaf.so.1"
middle = "libdl_middle.so.1"
outer = "libdl_outer.so.1"
leaf_object = compile_source("leaf", "int leaf_value(void) { return 19; }\n")
wrong_object = compile_source("wrong", "int other_value(void) { return 99; }\n")
leaf_map = source("leaf.map", "LEAF_1 { global: leaf_value; local: *; };\n")
middle_object = compile_source("middle", """
extern int leaf_value(void);
int middle_value(void) { return leaf_value() + 2; }
""")
outer_object = compile_source("outer", """
extern int middle_value(void);
int outer_value(void) { return 2 * middle_value(); }
""")
shared("leaf/" + leaf, leaf_object, "--version-script=" + leaf_map)
shared("wrong/" + leaf, wrong_object)
shared("middle/" + middle, middle_object, "leaf/" + leaf)
shared(outer, outer_object, "middle/" + middle)

main_object = compile_source("main", r"""
#include <stdio.h>
extern int outer_value(void);
int main(void) {
    int value = outer_value();
    printf("%d\n", value);
    return value != 42;
}
""")
indirect_object = compile_source("indirect", """
extern int leaf_value(void);
int main(void) { return leaf_value() != 19; }
""")
library_path = ":".join(str(out / dir) for dir in ("leaf", "middle", "."))
rpath = ("-rpath", "$ORIGIN")

# Explicit -L directories serve -l. They don't search DT_NEEDED on Linux.
error = executable("missing", main_object, outer, "-Lmiddle", "-Lleaf", error="middle_value")
assert middle in error and "not found" in error, error
executable("allowed", main_object, outer, "--allow-shlib-undefined")
shared("allowed.so", outer_object, outer)
run(ld, "-shared", "--no-allow-shlib-undefined", outer_object, outer, "-o", "broken.so",
    error="middle_value")

# A supplied target tree excludes the host environment. Its configuration,
# including absolute include globs, supplies indirect dependencies.
root = out / "sysroot"
(root / "etc/ld.so.conf").unlink(missing_ok=True)
for directory in ("etc/ld.so.conf.d", "vendor", "usr/lib", "app"):
    (root / directory).mkdir(parents=True, exist_ok=True)
shutil.copyfile(out / outer, root / "app" / outer)
shutil.copyfile(out / "leaf" / leaf, root / "usr/lib" / leaf)
shutil.copyfile(out / "middle" / middle, root / "vendor" / middle)
rooted = ("-L=/app", "-l:" + outer, "--sysroot=sysroot")
run(ld, "-shared", "--no-allow-shlib-undefined", *rooted, "-o", "unresolved.so",
    LD_LIBRARY_PATH=library_path, error="middle_value")
(root / "etc/ld.so.conf").write_text("include /etc/ld.so.conf.d/*.conf\n")
(root / "etc/ld.so.conf.d/vendor.conf").write_text("/vendor\n")
run(ld, "-shared", "--no-allow-shlib-undefined", *rooted, "-o", "resolved.so")
assert needed("resolved.so") == [outer]
run(ld, "-shared", "--no-allow-shlib-undefined", "-nostdlib", *rooted, "-o", "missing.so",
    error="middle_value")
search = source("sysroot.ld", 'SEARCH_DIR(=/app); SEARCH_DIR("=/usr/lib");\n')
run(ld, "-shared", "--no-allow-shlib-undefined", "-nostdlib", "--sysroot", root, search,
    "-l:" + outer, "-rpath-link", "$SYSROOT/vendor", "-o", "script.so")
run(ld, "-shared", "--no-allow-shlib-undefined", "-nostdlib", "--sysroot", root,
    "-L$SYSROOT/app", "-l:" + outer, "-rpath", "/vendor:/usr/lib", "-o", "rooted.so")
assert "[/vendor:/usr/lib]" in dynamic("rooted.so")
run(ld, "--sysroot=", error="needs a directory")

# Both option spellings work, and rpath-link wins over rpath and stays out of RUNPATH.
executable("paths", main_object, outer, "-rpath-link=middle", "--rpath-link", "leaf",
           *rpath, "-rpath", "wrong")
assert needed("paths") == [outer, "libc.so.6"]
assert "[$ORIGIN:wrong]" in dynamic("paths")
assert run("./paths", LD_LIBRARY_PATH=library_path) == "42\n"
executable("wrong-path", main_object, outer, "-rpath-link", "middle:wrong",
           "-rpath", "leaf", error="leaf_value@LEAF_1")
executable("rpath-only", main_object, outer, "-rpath", "$ORIGIN:middle:leaf")
assert run("./rpath-only", LD_LIBRARY_PATH=library_path) == "42\n"
search_script = source("search.ld", "SEARCH_DIR(middle); SEARCH_DIR(leaf);\n")
executable("script-paths", main_object, outer, search_script, *rpath)
assert run("./script-paths", LD_LIBRARY_PATH=library_path) == "42\n"
executable("library-env", main_object, outer, *rpath, LD_LIBRARY_PATH=library_path)
assert run("./library-env", LD_LIBRARY_PATH=library_path) == "42\n"
executable("run-env", main_object, outer, LD_RUN_PATH=library_path)
assert "[" + library_path + "]" in dynamic("run-env")
assert run("./run-env", LD_LIBRARY_PATH=library_path) == "42\n"

# A command-line as-needed library can be found indirectly by its recorded name.
executable("deferred", main_object, outer, "-rpath-link", "middle",
           "--as-needed", "leaf/" + leaf, *rpath)
assert needed("deferred") == [outer, "libc.so.6"]
assert run("./deferred", LD_LIBRARY_PATH=library_path) == "42\n"

executable("no-copy", indirect_object, outer, "-rpath-link", "middle:leaf",
           error="DSO missing from command line")
executable("copy", indirect_object, "--copy-dt-needed-entries", outer, "--no-copy-dt-needed-entries",
           "-rpath-link", "middle:leaf", *rpath)
assert needed("copy") == [outer, "libc.so.6", leaf]
assert "LEAF_1" in run(readelf, "-VW", "copy")
run("./copy", LD_LIBRARY_PATH=library_path)

# DSO-relative paths resolve a two-level chain without a runtime environment.
shutil.copyfile(out / "leaf" / leaf, out / "chain/deps/lib64" / leaf)
shared("chain/deps/" + middle, middle_object, "chain/deps/lib64/" + leaf,
       "--disable-new-dtags", "-rpath", "${ORIGIN}/lib64")
shared("chain/" + outer, outer_object, "chain/deps/" + middle, "-rpath", "$ORIGIN/deps")
executable("relative", main_object, "chain/" + outer, "-rpath", "$ORIGIN/chain")
assert run("./relative") == "42\n"
executable("link-lib-token", main_object, outer, "-rpath-link", "$ORIGIN/chain/deps:$ORIGIN/chain/deps/${LIB}")
assert needed("link-lib-token") == [outer, "libc.so.6"]

# A sectionless chain still supplies the SONAME, search paths and version
# requirements. Include a DSO with only a GNU hash when GNU ld is installed.
if gnu_ld:
    shared("chain/deps/lib64/" + leaf, leaf_object, "--version-script=" + leaf_map,
           "--hash-style=gnu", "-Ttext-segment=0x100000", tool=gnu_ld)
for path in (out / "chain" / outer, out / "chain/deps" / middle, out / "chain/deps/lib64" / leaf):
    image = bytearray(path.read_bytes())
    image[40:48] = bytes(8)
    image[58:64] = bytes(6)
    path.write_bytes(image)
executable("sectionless", main_object, "chain/" + outer, "-rpath", "$ORIGIN/chain")
assert needed("sectionless") == [outer, "libc.so.6"]
assert run("./sectionless") == "42\n"

if gnu_ld:
    executable("gnu-paths", main_object, outer, "-rpath-link", "middle:leaf", *rpath, tool=gnu_ld)
    assert needed("gnu-paths") == needed("paths")
    assert run("./gnu-paths", LD_LIBRARY_PATH=library_path) == "42\n"
    executable("gnu-no-copy", indirect_object, outer, "-rpath-link", "middle:leaf",
               tool=gnu_ld, error="DSO missing from command line")
    executable("gnu-copy", indirect_object, "--copy-dt-needed-entries", outer,
               "--no-copy-dt-needed-entries", "-rpath-link", "middle:leaf", *rpath, tool=gnu_ld)
    assert set(needed("gnu-copy")) == set(needed("copy"))
    run("./gnu-copy", LD_LIBRARY_PATH=library_path)

version_object = compile_source("version", """
int api_old(void) { return 11; }
int api_new(void) { return 22; }
int api_noble(void) { return 23; }
int grp_a(void) { return 31; }
int grp_b(void) { return 32; }
int grp_c(void) { return 33; }
int hidden_value(void) { return 41; }
int hidden_other(void) { return 42; }
int spare(void) { return 51; }
int literal_decoy(void) { return 61; }
__asm__(".globl \\"literal*\\"\\n.set \\"literal*\\", spare");
""")
named = source("named.map", """
API_1 { global: api_*; hidden_*; grp_[ab]; "literal*"; local: *; };
EXTRA_1 { global: spare; };
API_2 { global: api_new; api_n?ble; local: hidden_value; } API_1 EXTRA_1;
""")
anonymous = source("anonymous.map", """
{ global: api_?ld; literal_decoy; local: *; };
""")
shared("named.so", version_object, "--version-script=" + named)
shared("anonymous.so", version_object, "--version-script=" + anonymous)


for bad, expected in (
    ('V { global:\n  extern "C++" { "foo()"; }; };', "2:3: error: C++ version patterns require demangling"),
    ("V { global: api_new\n};", "2:1: error: expected ';'"),
    ("V { global: *; };\n  V { };", "2:3: error: invalid or duplicate"),
    ('V { global:\n  "api_*', "2:3: error: unterminated"),
    ("V { };\n /* unfinished", "2:2: error: unterminated"),
):
    script = source("bad.map", bad)
    run(ld, "-shared", version_object, "--version-script=" + script, "-o", "bad.so",
        error="bad.map:" + expected)


def exported_functions(file):
    symbols = run(readelf, "--dyn-syms", "-W", file)
    return {line.split()[7] for line in symbols.splitlines() if " FUNC " in line and " UND " not in line}


named_exports = {"api_old@@API_1", "api_new@@API_2", "api_noble@@API_2",
                 "grp_a@@API_1", "grp_b@@API_1", "hidden_other@@API_1",
                 "spare@@EXTRA_1", "literal*@@API_1"}
assert exported_functions("named.so") == named_exports
assert exported_functions("anonymous.so") == {"api_old", "literal_decoy"}
assert "(VERDEF)" not in dynamic("anonymous.so")
versions = run(readelf, "-VW", "named.so")
assert "Parent 1: EXTRA_1" in versions and "Parent 2: API_1" in versions, versions

if gnu_ld:
    for script in (named, anonymous):
        library = Path(script).stem + ".so"
        reference = "gnu-" + library
        shared(reference, version_object, "--version-script=" + script, tool=gnu_ld)
        assert exported_functions(reference) == exported_functions(library)
        reference_versions = run(readelf, "-VW", reference)
        actual_parents = re.findall(r"Parent \d+: .+", run(readelf, "-VW", library))
        assert re.findall(r"Parent \d+: .+", reference_versions) == actual_parents

run(gcc, source("load.c", """
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
int main(void) {
    void *named = dlopen("./named.so", RTLD_NOW);
    void *anonymous = dlopen("./anonymous.so", RTLD_NOW);
    if (!named || !anonymous) return 1;
    int (*old)(void) = dlvsym(named, "api_old", "API_1");
    int (*new)(void) = dlvsym(named, "api_new", "API_2");
    int (*literal)(void) = dlvsym(named, "literal*", "API_1");
    int (*plain)(void) = dlsym(anonymous, "api_old");
    if (!old || !new || !literal || !plain) return 2;
    if (dlsym(named, "hidden_value") || dlsym(named, "literal_decoy") ||
        dlsym(anonymous, "api_new") || dlvsym(named, "api_new", "API_1")) return 3;
    printf("%d %d %d %d\\n", old(), new(), literal(), plain());
    return 0;
}
"""), "-ldl", "-o", "load")
assert run("./load") == "11 22 51 11\n"
