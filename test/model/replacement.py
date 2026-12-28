# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise model replacement through the driver and source ABI lookup."""
from pathlib import Path
import re
import subprocess
import sys

cc, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(exist_ok=True, parents=True)
target = ["-target", "mips-unknown-elf"]


def run(*args):
    result = subprocess.run([cc, *target, *args], capture_output=True)
    assert result.returncode == 0, result.stderr.decode()
    return result.stdout.decode()


def model(filename, source):
    path = out / filename
    path.write_text(source)
    return f"--model={path}"


def rejected(source, problem):
    option = model("invalid.xm", source)
    result = subprocess.run([cc, *target, option, "--print-abis"], capture_output=True)
    assert result.returncode and problem in result.stderr.decode(), result.stderr.decode()


def show(kind, name, *models):
    return run(*models, f"--print-model-entry={kind}:{name}")


def arguments(text, registers):
    return re.sub(r'(bank "integer" \{[^}]*?arguments = )\[[^]]*\]',
                  rf'\g<1>[{registers}]', text, count=1)


original = show("abi", "x32")
bank = re.search(r'bank "integer" \{[^}]*\}', original).group()
first = model("one.xm", 'abi "x32" { replaces = true; inherits = "x32"; ' +
              arguments(bank, '"a1", "a0", "a2", "a3"') + ' }\n')
second = model("two.xm", 'abi "x32" { inherits = "x32"; replaces = true; ' +
               arguments(bank, '"a2", "a0", "a1", "a3"') + ' stack_alignment = 32; }\n')
final = show("abi", "x", first, second)
assert 'private_carrier_bits = 32;' in final and 'aliases = ["x"];' in final
assert 'stack_alignment = 32;' in show("abi", "x64", first, second)
for filename, attr, options in [
    ("annotated", '[[abi("x32")]] ', ["-mprofile=n64"]),
    ("selected", "", ["-mprofile=n64", "-mabi=x"]),
]:
    unit = out / (filename + ".x")
    unit.write_text(attr + "global u32 take(in u32 a) { return a; }\n")
    compile_args = [*options, "-S", "-O2", unit, "-o", "-"]
    for layers, register in [([], "a0"), ([first], "a1"), ([first, second], "a2"),
                             ([second, first], "a1")]:
        assembly = run(*layers, *compile_args)
        assert f"${register}" in assembly, assembly

# The shipped n64 profile selects o32 even without an explicit ABI flag.
o32 = show("abi", "o32")
scratch = arguments(o32, '"a3", "a2", "a1", "a0"')
scratch = re.sub(r'    aliases = [^;]*;\n', '', scratch)
flat = model("flat.xm", scratch)
assert 'aliases = ["32", "abi32"];' in show("abi", "o32", flat)
unit = out / "selected.x"
assert "$a3" in run(flat, "-mprofile=n64", "-O2", "-S", unit, "-o", "-")
# Scratch bodies receive defaults for omitted nonidentity properties.
cleared = model("clear.xm", 'debug "dwarf-lines" { replaces = true; format = "dwarf"; }')
assert 'variables = false' not in show("debug", "dwarf-lines", cleared)
identity = model("identity.xm", 'abi "x32" { replaces = true; inherits = "x32"; '
                 'aliases = ["custom"]; remove private_carrier_bits; }')
updated = show("abi", "custom", identity)
assert 'private_carrier_bits' not in updated and 'aliases = ["custom"]' in updated
base_identity = model("keep.xm", re.sub(r'    (aliases|private_carrier_bits) = [^;]*;\n', '', original))
assert show("abi", "x", base_identity).count("private_carrier_bits = 32;") == 1
rejected('debug "dwarf" { format = "dwarf"; }', "duplicate debug model")
rejected('debug "new" { replaces = true; }', "replaces no loaded entry")
rejected('optimization "dwarf" { replaces = true; }', "replaces no loaded entry")
rejected('cpu "vr4300" { replaces = true; architecture = "aarch64"; }', "replaces no loaded entry")
rejected('abi "32" { replaces = true; architecture = "mips"; }', "replaces no loaded entry")

# Self inheritance of every other kind, including DSL expressions,
# instruction aliases, CPU blocks and inherited preset options.
for kind, name in [
    ("profile", "n64"), ("debug", "dwarf-lines"), ("address_space", "flat32"),
    ("mangling", "itanium"), ("cpu", "vr4300"), ("optimization", "O3"),
    ("instruction", "addu"), ("data_base", "mips-gp"), ("init_table", "x86_64-elf-init"),
]:
    option = model("tune.xm", f'{kind} "{name}" {{ replaces = true; inherits = "{name}"; }}')
    before, after = show(kind, name), show(kind, name, option)
    # Property order is immaterial. A second print checks that emitted syntax loads.
    roundtrip = model("replay.xm", after)
    assert show(kind, name, roundtrip) == after
    if kind == "cpu":
        assert run("--print-costs", "-march=vr4300", option) == run("--print-costs", "-march=vr4300")
    if kind == "optimization":
        assert "f.inline-limit" in after and "f.inline-limit" in before
    assert "inherits =" not in after

# A price-only replacement keeps the selected forms. Adding an encoding
# beside it must also preserve the price when the table is checked again.
price = model("price.xm", 'instruction "addu" { architecture = "mips"; '
              'replaces = true; inherits = "addu"; latency = 7; }')
extra = "--model=" + str(Path(__file__).parent / "instruction_entries" / "vmix.xm")
for models in [(price,), (price, extra)]:
    costs = run("--print-costs", *models)
    assert "addu  latency: 7  issue: 1" in costs
    assert ("vmix  latency: 4" in costs) == (extra in models)

# Rebinding a formerly ambiguous alias also affects architecture inference.
aliases = model("old-alias.xm", '''
abi "word-a" { inherits = "x32"; aliases = ["public-word"]; }
abi "word-b" { inherits = "aapcs64"; aliases = ["public-word"]; }
''')
chosen = model("new-alias.xm", '''
abi "word-b" { replaces = true; inherits = "word-b"; aliases = []; }
abi "via-public" { inherits = "public-word"; }
''')
assert 'architecture = "mips";' in show("abi", "via-public", aliases, chosen)

# References to other entries bind to their final version even inside a
# historical definition reached through self inheritance.
layers = model("layers.xm", '''
cpu "root" { architecture = "mips"; issue_width = 2; }
cpu "leaf" { architecture = "mips"; inherits = "root"; }
cpu "leaf" { replaces = true; inherits = "leaf"; function_alignment = 16; }
cpu "root" { replaces = true; inherits = "root"; issue_width = 3; }
optimization "a" { targets = ["mips"]; }
optimization "b" { targets = ["aarch64"]; }
optimization "unselectable" { inherits = ["a", "b"]; }
mangling "plain" { replaces = true; inherits = "plain"; entity = concat("q", name); }
''')
assert "issue_width = 3;" in show("cpu", "leaf", layers)
assert "function_alignment = 16;" in show("cpu", "leaf", layers)
assert 'concat("q", name)' in show("mangling", "plain", layers)
restricted = show("optimization", "unselectable", layers)
assert "targets = none;" in restricted
assert show("optimization", "unselectable", layers, model("restricted.xm", restricted)) == restricted

# Width belongs to the resolved ABI even when only its base declares it.
widths = model("widths.xm", '''
abi "word" { inherits = "x32"; }
abi "word" { inherits = "x64"; address_bits = 64; }
''')
for triple, width in [("mips-unknown-elf", 32), ("mips64-unknown-elf", 64)]:
    flags = ["-target", triple, widths]
    printed = run(*flags, "--print-model-entry=abi:word")
    assert f"address_bits = {width};" in printed
    replay = model("width.xm", printed)
    assert run(*flags, "--print-abis") == run(*flags, replay, "--print-abis")
