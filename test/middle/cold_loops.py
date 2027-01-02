# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Cold functions, and those that a sampling run never observed, keep their loops rolled."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

cc = sys.argv[1]
source = Path(__file__).with_suffix('.x')


def words(*options):
    """The instructions of each function."""
    text = subprocess.check_output([cc, '-mprofile=vr4300-o32', '-O2', '-fno-eval-calls', *options,
                                    '-S', source, '-o', '-'], text=True)
    return {name: len(re.findall(r'^\t[a-z]', body, re.M))
            for name, body in re.findall(r'^(\w+):\n(.*?)^\.end', text, re.M | re.S)}


plain = words()
assert plain['mark_cold'] * 2 < plain['mark'] and plain['steps_cold'] * 2 < plain['steps'], plain
with tempfile.TemporaryDirectory() as folder:
    profile = Path(folder) / 'samples'
    lines = ':20000:100\n 1: 100\n 2: 10000\n'
    profile.write_text('clear' + lines)
    sampled = words('-fprofile-sample-use=' + str(profile))
    # The loop that the samples show busy is unrolled.
    assert sampled['clear'] > 12 and sampled['mark'] == plain['mark_cold'], (plain, sampled)
    # A load that leaves the loop keeps the line of the body, whose samples
    # do not tell how often the loop is entered.
    profile.write_text('mark' + lines)
    sampled = words('-fprofile-sample-use=' + str(profile))
    assert sampled['mark'] * 2 > plain['mark_cold'] * 3, (plain, sampled)
