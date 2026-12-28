# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check derived ABI/profile loading at the driver and code generation boundary."""
from pathlib import Path
import re
import subprocess
import sys

cc, mips_model, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(parents=True, exist_ok=True)


def run(*args):
    result = subprocess.run([cc, *args], capture_output=True)
    assert result.returncode == 0, result.stderr.decode()
    return result.stdout


def reject(body, *fragments):
    model = out / "invalid.xm"
    model.write_text(body)
    result = subprocess.run([cc, f"--model={model}", "--print-profiles"], capture_output=True)
    assert result.returncode != 0
    error = result.stderr.decode()
    assert all(fragment in error for fragment in fragments), error


profile = out / "profile.xm"
for unit, reason in [("0", "power of two"), ("96", "power of two"), ("true", "unsigned integer")]:
    reject(f'profile "bad" {{ minimum_protection_unit = {unit}; }}', "minimum_protection_unit", reason)
profile.write_text('''profile "small" { minimum_protection_unit = 128; }
profile "child" { inherits = "small"; target = "x86_64-unknown-linux-gnu"; }
profile "bare" { inherits = "small"; remove minimum_protection_unit; }
''')
profiles = run(f"--model={profile}", "--print-profiles")
assert profiles.count(b"minimum_protection_unit = 128\n") == 2
assert b"minimum_protection_unit = 32\n" in profiles
assert b"minimum_protection_unit = 4096\n" in profiles
reject('profile "bad" { tls_models = ["unsupported"]; }', "invalid.xm:1:", "unknown TLS model")
profile.write_text('profile "tls" { tls_models = ["initial-exec"]; }\nprofile "inherited" { inherits = "tls"; }')
profiles = run(f"--model={profile}", "--print-profiles")
assert profiles.count(b'tls_models = ["initial-exec"]') == 2 and b"tls_models = []" in profiles
for setting, error in [
    ("gqr8=0", "unknown register"), ("gqr0=0x100000000", "does not fit"),
    ("gqr0", "register=value"), ("gqr0=23z", "register=value"),
    ('gqr0=1", "gqr0=2', "duplicate"),
]:
    reject(f'profile "bad" {{ inherits = "gamecube"; known_registers = ["{setting}"]; }}',
           "known_registers", error)
profile.write_text('''profile "fixed" {
    inherits = "gamecube"; reserved_registers = ["r17"];
    known_registers = ["r17=4294967295", "gqr7=0"];
}
profile "child" { inherits = "fixed"; }
profile "conflict" { inherits = "gamecube"; known_registers = ["ps2=0"]; }
''')
assert run(f"--model={profile}", "--print-profiles").count(b"known_registers: r17=4294967295") == 2
probe = out / "known.x"
probe.write_text("global i32 f() { return 1i32; }\n")
args = [cc, f"--model={profile}", "-S", probe, "-o", out / "known.s"]
run(*args[1:], "-mprofile=child")
conflict = subprocess.run([*args, "-mprofile=conflict"], capture_output=True)
assert conflict.returncode and b"allocatable" in conflict.stderr, conflict.stderr

profile.write_text('profile "board" { inherits = "n64"; abi = "board-abi"; }\n')
clobbers = ["at", "v0", "v1", *(f"a{i}" for i in range(4)),
            *(f"t{i}" for i in range(10)), "k0", "k1", "gp", "ra", "hi", "lo",
            *(f"f{i}" for i in range(20)), "memory"]
clobber_setting = "call_clobbers = [" + ", ".join(f'"{r}"' for r in clobbers) + "];"
bank = '''bank "integer" {
        class = "integer"; cursor = "integer"; register_bits = 32;
        arguments = ["a2", "a3", "a0", "a1"];
        results = ["v0", "v1", "a0", "a1"];
    }'''
rule = '''rule "integer" {
        match = ["integer", "pointer"]; action = "split"; bank = "integer";
        min_bits = 1; max_bits = 128; unit_bits = 32; carrier_bits = 32;
        extension = "sign";
    }'''
derived = out / "derived.xm"
derived.write_text('abi "board-abi" { inherits = "word-base";\n' +
                   '\n'.join([clobber_setting, bank, rule, '}']))
later = out / "later.xm"
later.write_text('abi "word-base" { inherits = "x32"; }\n')

# Expand the independent full model from the shipped x32 text. The compiler
# reads this as an ordinary flat definition with the same external ABI name.
shipped = Path(mips_model).read_text()
flat = re.search(r'^abi "x32" \{.*?^\}', shipped, re.M | re.S).group()
flat = flat.replace('abi "x32"', 'abi "board-abi"')
flat = re.sub(r'^    (aliases|private_carrier_bits) = [^;]+;\n', '', flat, flags=re.M)
flat = re.sub(r'call_clobbers = \[.*?\];', clobber_setting, flat, count=1, flags=re.S)
flat = re.sub(r'bank "integer" \{.*?\n    \}', bank, flat, count=1, flags=re.S)
flat = re.sub(r'rule "integer" \{.*?\n    \}', rule, flat, count=1, flags=re.S)
explicit = out / "flat.xm"
explicit.write_text(flat)
source = out / "transport.x"
source.write_text('''global i8 transform(i8 a, i8 b);
global i32 call_small(i8 a, i8 b) { return transform(b, a); }
global f64 touch(f64 x);
global f64 live_across(f64 x, f64 y) { return y + touch(x); }
''')
flags = [f"--model={profile}", "-mprofile=board"]
forms = [[f"--model={derived}", f"--model={later}"], [f"--model={explicit}"]]
listing = run(*flags, *forms[0], "--print-profiles").decode()
entries = re.findall(r'^(n64|board)  (.*(?:\n    [^\n]*)*)', listing, re.M)
profiles = dict(entries)
assert profiles["board"] == profiles["n64"].replace("abi: o32", "abi: board-abi"), entries
for level in ["-O0", "-O2"]:
    assemblies = [run(*flags, *models, level, "-S", source, "-o", "-") for models in forms]
    assert assemblies[0] == assemblies[1], level
    control = run("-mprofile=n64", "-mabi=x32", level, "-S", source, "-o", "-")
    assert assemblies[0] != control, "probe did not distinguish the custom ABI"
    if level == "-O2":
        assert b"$f20" in assemblies[0] and b"\tsra\t$a2," in assemblies[0], assemblies[0]
    for models in forms:
        run(*flags, *models, level, "-c", source, "-o", out / "transport.o")
        obj = (out / "transport.o").read_bytes()
        if models == forms[0]:
            derived_object = obj
        else:
            assert obj == derived_object, level

# A distinct nearest declaration of a rule is ambiguous even if identical.
same_rule = 'rule "extra" { match = ["zero"]; action = "ignore"; }'
pair = ('abi "left" { inherits = "x32"; SETTING }\n'
        'abi "right" { inherits = "x32"; OTHER }\n'
        'abi "both" { inherits = ["left", "right"]; }')
reject(pair.replace("SETTING", same_rule).replace("OTHER", same_rule),
       "both", "rule 'extra'", "'left' and 'right'")
reject(pair.replace("SETTING", "stack_alignment = 16;").replace("OTHER", "stack_alignment = 32;"),
       "both", "stack_alignment", "'left' and 'right'")
reject(pair.replace("SETTING", bank).replace("OTHER", bank.replace('"a2", "a3"', '"t0", "t1"')),
       "both", "bank 'integer'", "'left' and 'right'")
reject('abi "bad" { inherits = "x32"; remove bank "integer"; }',
       "bad", "x32", "bank", "integer")
reject('abi "bad" { inherits = "x32"; remove rule "absent"; }',
       "bad", "x32", "rule 'absent'")
reject('abi "bad" { inherits = "x32"; rule "extra" { before = "absent"; } }',
       "bad", "x32", "extra", "absent")
reject('abi "bad" { inherits = "x32"; rule "integer" { after = "zero"; } }',
       "bad", "x32", "integer", "new rule")
reject('abi "bad" { architecture = "aarch64"; inherits = "x32"; }',
       "bad", "x32", "aarch64")
reject('profile "bad" { inherits = "n64"; target = "aarch64-none-elf"; }',
       "bad", "target", "n64")
reject('profile "p" { inherits = "q"; } profile "q" { inherits = "p"; }',
       "cycle", "p -> q -> p")
reject('profile "wrong-kind" { inherits = "x32"; }', "wrong-kind", "x32")

reject('abi "ambiguous" { inherits = "x"; }', "ambiguous", "architecture", "'x'")
reject('profile "bad" { inherits = "n64"; abi = "no-such-abi"; }',
       "bad", "n64", "no-such-abi")
reject('abi "bad" { inherits = "x32"; bank "integer" { register_bits = 32; } }',
       "bad", "x32", "bank 'integer'", "class")

# The shared x alias selects x32 at 32 bits and x64 at 64 bits. A second
# declaration can also derive its architecture from an alias in a later file.
aliases = out / "aliases.xm"
aliases.write_text('''abi "word" { inherits = "x"; architecture = "mips"; address_bits = 32; }
abi "wide" { inherits = "x"; architecture = "mips"; address_bits = 64; }
abi "via-alias" { inherits = "custom-word"; }
abi "has-alias" { inherits = "x32"; aliases = ["custom-word"]; }
''')
listing = run(f"--model={aliases}", "-target", "mips64-unknown-elf", "--print-abis").decode()
counts = dict(re.findall(r"^  (\S+) .* rules: (\d+)$", listing, re.M))
assert counts["x32"] != counts["x64"], listing
for name, base in [("word", "x32"), ("wide", "x64"), ("via-alias", "x32")]:
    assert counts[name] == counts[base], listing
reject('abi "bad" { inherits = ["x32", "x"]; architecture = "mips"; address_bits = 32; }',
       "bad", "base 'x32' twice")

parts = out / "parts.xm"
parts.write_text('''profile "left" { inherits = "n64"; fp_traps = ["invalid", "overflow"]; }
profile "right" { inherits = "n64"; fp_traps = ["overflow", "inexact"]; }
profile "joined" { inherits = ["left", "right"]; }
profile "reset" { inherits = "joined"; fp_traps = []; }
''')
profiles = dict(re.findall(r'^(joined|reset)  (.*(?:\n    [^\n]*)*)',
                           run(f"--model={parts}", "--print-profiles").decode(), re.M))
assert "fp_traps = invalid, overflow, inexact" in profiles["joined"], profiles
assert "fp_traps" not in profiles["reset"], profiles
reject('''profile "left" { inherits = "n64"; m.tune = "vr4300"; }
profile "right" { inherits = "n64"; m.tune = "r3000"; }
profile "bad" { inherits = ["left", "right"]; }''', "bad", "m.tune", "'left' and 'right'")
