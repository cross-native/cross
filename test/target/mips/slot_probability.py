# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check competing MIPS slots with fixed successors and with trace layout."""

from pathlib import Path
import re
import subprocess
import sys

cc, source = sys.argv[1:]
profile = Path(source).with_suffix(".prof")
for target in ("mips-unknown-elf", "mipsel-unknown-elf"):
    for layout in ("-freorder-blocks", "-fno-reorder-blocks"):
        flags = ["-target", target, "-march=vr4300", "-mabi=o32", "-O2",
                 "-fno-if-conversion", "-fno-reorder-blocks-and-partition", layout]

        def compile_asm(*extra):
            return subprocess.check_output([cc, "-S", *flags, *extra, source, "-o", "-"], text=True)

        def expect(name, pattern):
            body = asm.split(f"\n{name}:\n")[1].split(f".end {name}")[0]
            if not re.search(pattern, body):
                raise AssertionError(f"{flags} {name}\n{body}")

        asm = compile_asm(f"-fprofile-sample-use={profile}")
        if layout == "-fno-reorder-blocks":
            expect("pick", r"\tbeq\t[^\n]+\n\tlw\t\$\w+,16\(\$a0\)")
            # A measured 70% outweighs the taken fill and the extra
            # execution. A weak static preference for avoiding a store
            # does not.
            expect("write_low", r"\tbne\t[^\n]+\n\tsrl\t")
            asm = compile_asm()
            expect("write_low", r"\tbnel\t[^\n]+\n\taddiu\t[^\n]+,13\n")
        else:
            # Layout puts the rare return behind the same load.
            expect("pick", r"\tbeq\t[^\n]+\n\tlw\t\$\w+,16\(\$a0\)\n(?s:.*)\tlw\t\$\w+,0\(\$a1\)")
            # The comparisons leave for one exit and fall into each other.
            # The second starts the third.
            expect("filter", r"(?s)\A(?!.*\tb\t)")
            expect("filter", r"\tlw\t\$\w+,16\(\$a1\)\n\tbne\t[^\n]+\n"
                             r"\tlw\t\$\w+,20\(\$a0\)\n(?:\.[^\n]+:\n)*\tlw\t\$\w+,20\(\$a1\)")
            asm = compile_asm()
            # Without counts the exit follows the first comparison, which
            # starts the second instead of jumping over it.
            expect("filter", r"\tbeql\t[^\n]+\n\tlw\t\$\w+,16\(\$a0\)\n"
                             r"(?:\.[^\n]+:\n)*\tjr\t\$ra\n\tmove\t\$v0,\$a2\n")
