# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""What tests a comparison's byte reads the comparison's flags."""
import re
import subprocess
import sys

cc, source, _ = sys.argv[1:]


def bodies(*flags):
    text = subprocess.check_output([cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-S", *flags, source, "-o", "-"],
                                   text=True)
    return dict(re.findall(r"^(\w+):\n(.*?)^\.size", text, re.M | re.S))


for level in ("-O2", "-Os"):
    code, apart = bodies(level), bodies(level, "-fno-compare-branch-fusion")
    for name, reader in (("stored", "(?:j|cmov)(?:l|ge)"), ("selected", "cmova|ja|jbe"), ("selected_zero", "cmova|ja|jbe"),
                         ("selected_pair", "cmov(?:e|ne)|j(?:e|ne)")):
        if name == "selected_pair" and level != "-O2":
            continue
        # The shift between the two selections writes the flags.
        tests = len(re.findall(r"\ttestb\t", code[name]))
        assert tests <= (name == "selected_pair"), (level, name, code[name])
        assert re.search(rf"\t(?:{reader})[lq]?\t", code[name]), (level, name, code[name])
    assert re.search(r"\ttestb\t", apart["stored"]), (level, apart["stored"])
    # Only the byte that is stored is formed.
    assert not re.search(r"\tset", code["selected"] + code["selected_zero"]), (level, code["selected"])
    assert len(re.findall(r"\tset", code["stored"])) == 1, (level, code["stored"])
