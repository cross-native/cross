# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check output-channel locations across entry, a call and its return."""
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys

cc, mode, arch, directory = sys.argv[1:]
work = Path(directory).resolve()
work.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix(".x")
gdb, gcc, dump = map(shutil.which, ("gdb", "gcc", "llvm-dwarfdump"))
if mode == "runtime":
    if platform.machine() != "x86_64" or platform.system() != "Linux" or not gdb or not gcc:
        sys.exit(77)
elif not dump:
    sys.exit(77)

target = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"],
    "aarch64": ["-target", "aarch64-none-elf", "-mabi=aapcs64"],
    "mips": ["-mprofile=vr4300-o32"],
}[arch]


def run(*args):
    result = subprocess.run(args, text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=60)
    print(result.stdout, end="")
    result.check_returncode()
    return result.stdout


for level in ("-O0", "-O2"):
    obj = work / (level + ".o")
    run(cc, *target, level, "-g", "-fno-eval-calls", "-c", source, "-o", obj)
    if mode == "structure":
        run(dump, "--verify", obj)
        info = run(dump, "--debug-info", obj)
        for name in ("result", "running"):
            channels = [die for die in info.split("DW_TAG_formal_parameter")[1:]
                        if f'DW_AT_name\t("{name}")' in die.split("DW_TAG_")[0]]
            assert len(channels) == 2, (name, channels)
            for channel in channels:
                assert re.search(r'DW_AT_type[^\n]*"[^"]+ ?\*"', channel), channel
                assert "DW_AT_location" in channel, channel
        if level == "-O2" and arch in ("aarch64", "mips"):
            delivered = next(die.split("DW_TAG_")[0] for die in info.split("DW_TAG_formal_parameter")[1:]
                             if 'DW_AT_name\t("delivered")' in die.split("DW_TAG_")[0])
            assert re.search(r'DW_AT_type[^\n]*"u32"', delivered), delivered
        continue

    harness = work / "driver.c"
    harness.write_text("""struct Pair { int first, second; };
int channels(struct Pair *, int *);
int stack_channels(int, int, int, int, int, int, int, int, struct Pair *, int *);
__attribute__((noinline)) int inspect(int value) { return value + 11; }
int main(void) {
    struct Pair pair = {3, 5};
    int x = 17;
    if (channels(&pair, &x) != 45 || x != 45 || pair.first != 45 || pair.second != 89)
        return 1;
    pair = (struct Pair){7, 13};
    x = 19;
    return stack_channels(1, 2, 3, 4, 5, 6, 7, 8, &pair, &x) != 66 ||
           x != 66 || pair.first != 66 || pair.second != 97;
}
""")
    image = work / (level + ".elf")
    run(gcc, "-g", harness, obj, "-o", image)
    commands = ["set debuginfod enabled off", "break inspect", "run"]
    for _ in range(2):
        commands.extend(("up", "print result->first", "print *running",
                         "set $result = result", "set $running = running", "finish",
                         "print $result->first", "print *$running", "continue"))
    output = run(gdb, "-nx", "-batch", image,
                 *(arg for command in commands for arg in ("-ex", command)))
    values = [int(value) for value in re.findall(r"^\$\d+ = (-?\d+)$", output, re.M)]
    assert values == [3, 17, 45, 45, 7, 19, 66, 66], output
    assert "exited normally" in output, output
