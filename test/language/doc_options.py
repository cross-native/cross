# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare the option reference with the installed command-line interfaces."""

from pathlib import Path
import re
import subprocess
import sys


cc, cpp, assembler, ld, directory, arch = sys.argv[1:]
targets = {
    "x86_64": ("x86-64", "x86_64-unknown-linux-gnu"),
    "aarch64": ("AArch64", "aarch64-unknown-linux-gnu"),
    "mips": ("MIPS", "mips-unknown-elf"),
    "powerpc": ("PowerPC", "powerpc-none-eabi"),
    "riscv": ("RISC-V", "riscv64-unknown-elf"),
    "arm": ("ARM", "arm-none-eabi"),
}
cpu, triple = targets[arch]
errors = []


def output(*args):
    return subprocess.check_output(args, text=True, encoding="utf-8")


def options(*args, target=triple):
    rows = {}
    for line in output(cc, "-target", target, *args, "--print-options").splitlines():
        name, kind, value, _, rest = line.split("  ", 4)
        flag = "-" + (name[0].replace("w", "W") + name[2:] if "." in name else name)
        rows[flag] = kind.removeprefix("type: "), value.removeprefix("value:").strip() or "empty", rest
    return rows


# Match spellings in the synopsis column, including alternatives on the same line.
spelling = re.compile(r"(?<![\w-])(-z [\w-]+|--?[\w.][\w.-]*|-[()])")
families = {"-fOPTION", "-fno-OPTION", "-mOPTION", "-mno-OPTION",
            "-mFEATURE", "-mno-FEATURE", "-WNAME", "-Wno-NAME"}


help_text = {tool: output(tool, "--help") for tool in (cc, cpp, assembler, ld)}


def advertised(tool):
    flags = {"--help", "--version"}
    for line in help_text[tool].splitlines():
        if not line.startswith("  -"):
            continue
        synopsis = re.split(r"  +", line.strip(), maxsplit=1)[0]
        for prefix in ("", "no-"):
            for flag in spelling.findall(synopsis.replace("[no-]", prefix)):
                flag = {"-Dname": "-D", "-Uname": "-U", "-Ipath": "-I"}.get(flag, flag)
                flags.add(flag)
    return flags - families


def positive(flag):
    return re.sub(r"^(-[fmW])no-", r"\1", flag)


def compare(label, expected, actual):
    for action, diff in (("missing", expected - actual), ("unknown", actual - expected)):
        if diff:
            errors.append(f"{label} {action}: {', '.join(sorted(diff))}")


# Option definitions are the first cells of reference tables. Examples,
# cross-references and alternative argument forms do not add definitions.
docs = {name: (Path(directory) / name).read_text(encoding="utf-8")
        for name in ("invoke.md", "targets.md", "assembly.md", "linker-scripts.md")}
entries = {name: {} for name in ("cc", "as", "ld", "target")}
mentioned = set()
for name, text in docs.items():
    section = ""
    table = False
    for number, line in enumerate(text.splitlines(), 1):
        if line.startswith("## "):
            section = line[3:]
        if not line.startswith("|"):
            table = False
        if line.startswith(("| Option |", "| Warning |")):
            table = True
        if not table or not line.startswith("| `"):
            continue
        cells = re.split(r"(?<!\\)\|", line)[1:-1]
        first, default, *other = (cell.strip() for cell in cells)
        tool = {"Assembling": "as", "Linking": "ld"}.get(section, "cc")
        if name == "targets.md":
            tool = "target"
        flags = set()
        forms = re.findall(r"`([^`]+)`", first)
        if len(set(forms)) != len(forms):
            errors.append(f"{name}:{number}: duplicate form in {first}")
        for form in forms:
            if form == "+profile":
                flags.add("-mprofile")
            elif match := spelling.match(form):
                flags.add(match[0])
        mentioned.update(flags)
        if tool == "target" and section not in {t[0] for t in targets.values()}:
            errors.append(f"{name}:{number}: unknown architecture {section}")
        if tool == "target" and section != cpu:
            continue
        for flag in sorted(flags):
            here = f"{name}:{number}"
            if flag in entries[tool]:
                errors.append(f"{here}: duplicate {flag}, see {entries[tool][flag][0]}")
            entries[tool][flag] = here, first, default, other


# The target sections give profiles in the same column order.
profiles = {}
for name, target, abi in re.findall(r"^(\S+)  target: (\S+)  abi: (\S+)",
                                    output(cc, "--print-profiles"), re.MULTILINE):
    if target.startswith(arch) or (arch == "arm" and target.startswith("thumb")):
        rows = options("-mprofile=" + name, target=target)
        profiles[name] = target, rows["-march"][1], abi

section = docs["targets.md"].split(f"\n## {cpu}\n", 1)[1].split("\n## ", 1)[0]
table = section.split("| Profile | Triple | CPU | ABI |\n", 1)[1].split("\n\n", 1)[0]
listed = {}
for line in table.splitlines()[1:]:
    _, names, triples, processor, abi, _ = line.split("|")
    for name, target in zip(re.findall(r"`([^`]+)`", names), re.findall(r"`([^`]+)`", triples), strict=True):
        if name in listed:
            errors.append(f"{cpu}: duplicate profile {name}")
        listed[name] = target, processor.split("`")[1], abi.strip(" `")
compare(cpu + " profiles", set(profiles), set(listed))
for name in profiles.keys() & listed.keys():
    if profiles[name] != listed[name]:
        errors.append(f"{cpu}: {name} expects {profiles[name]}, found {listed[name]}")


# Use effective values so that target profile overrides count.
levels = re.findall(r"^(O\w+)", output(cc, "-target", triple, "--print-optimizations"), re.MULTILINE)
compare("presets", {"-" + level for level in levels},
        {f for f in entries["cc"] if f.startswith("-O") and f != "-O"})
by_level = {level: options("-" + level) for level in levels}
baseline = by_level["O0"]
if "-O0" in entries["cc"] and "(default)" not in entries["cc"]["-O0"][2]:
    errors.append("the default optimization preset must be marked -O0")
if "-O" in entries["cc"] and "`-O1`" not in entries["cc"]["-O"][2]:
    errors.append("bare -O must identify its preset")
for alias, level in (((), "O0"), (("-O",), "O1"), (("-O=O2",), "O2")):
    if options(*alias) != by_level[level]:
        errors.append(f"{alias or 'default'} differs from {level}")
common_target = {"-march", "-mtune", "-mrisc-cisc-balance", "-mms-bitfields", "-mdata-bases"}
machine = {flag for flag in baseline if flag.startswith("-m")} - common_target
compare(cpu, machine, set(entries["target"]))
# Supplement each help listing with aliases accepted by its driver.
expected = {positive(f) for f in advertised(cc)} | (baseline.keys() - machine)
expected.update({"-O", "-D", "-U", "-v", "-save-temps", "-fPIC", "-fPIE"})
compare("cc", expected, set(entries["cc"]))
cpp_flags = {positive(f) for f in advertised(cpp)}
if missing := cpp_flags - entries["cc"].keys():
    errors.append(f"cpp missing: {sorted(missing)}")
compare("as", advertised(assembler) | {
    "-O", "-v", "-mtune", "-mFEATURE", "-mno-FEATURE", "-mips16", "-no-mips16", "-msym32",
    "-mno-sym32", "-mabicalls", "--gen-debug", "-trap", "-break", "--no-break", "--no-trap",
}, set(entries["as"]))
compare("ld", advertised(ld) | {
    "-v", "-V", "-static", "-dn", "-dy", "-call_shared", "-non_shared", "-i", "-r",
    "--relocatable", "--shared", "-dynamic-linker", "--soname", "-h", "--rpath",
    "--rpath-link", "--no-gc-sections", "-(", "-)", "--Map", "--print-map", "--gpsize",
    "--output", "--library", "--library-path", "--undefined", "--Ttext", "--Tdata", "--Tbss",
    "--disable-dynamicbase", "--disable-high-entropy-va", "--disable-nxcompat",
}, set(entries["ld"]))


# The Windows layout supplies defaults that ld's help does not print.
layout = (Path(__file__).resolve().parents[2] / "model/windows.ld").read_text(encoding="utf-8")
defaults = dict(re.findall(r"^#define (PE_\w+) (\w+)", layout, re.MULTILINE))
documented = {}
for here, _, macros, values_cell in entries["ld"].values():
    names = re.findall(r"`(PE_\w+)`", macros)
    if names:
        numbers = re.findall(r"`(\w+)`", values_cell[0])
        if len(names) != len(numbers):
            errors.append(f"{here}: expected one default per Windows macro")
        documented.update(zip(names, numbers))
compare("Windows defaults", set(defaults), set(documented))
for name in defaults.keys() & documented.keys():
    if defaults[name] != documented[name]:
        errors.append(f"{name}: expected {defaults[name]}, found {documented[name]}")


# Check numeric defaults and output names exposed in the driver synopses.
for exe, tool, flags in ((cc, "cc", ["-j"]), (assembler, "as", ["-o", "-G"]),
                         (ld, "ld", ["-o", "-G", "--section-order-slack", "--section-order-reserve"])):
    for flag in flags:
        text = re.sub(r"\n {10,}", " ", help_text[exe])
        match = re.search(rf"^  {flag}\b.*?\(default (\S+?)\)", text, re.MULTILINE)
        if not match:
            errors.append(f"missing default in {tool} help for {flag}")
        elif flag in entries[tool]:
            here, _, description, other = entries[tool][flag]
            default = match[1]
            if flag == "-j":
                agrees = other == [default]
            else:
                agrees = re.search(rf"(?:default(?: is)?|Default) `?{re.escape(default)}(?!\w)", description)
            if not agrees:
                errors.append(f"{here}: expected {tool} {flag} default {default}")


if "-O2" in entries["as"]:
    here, _, description, _ = entries["as"]["-O2"]
    if "(default -O2)" not in help_text[assembler] or "(default `-O2`)" not in description:
        errors.append(f"{here}: check the assembler optimization default")
if "-g0" in entries["cc"]:
    here, _, description, _ = entries["cc"]["-g0"]
    if description != "default" or options("-g", "-g0")["-g"][1] != baseline["-g"][1]:
        errors.append(f"{here}: -g0 must restore the debug default")


def values(default, kind):
    base, *overrides = default.split(" / ")
    if kind == "boolean" and base.startswith("O"):
        result = {k: "on" if k in base.split() else "off" for k in levels}
        if set(base.split()) - set(levels):
            raise ValueError(base)
    else:
        result = dict.fromkeys(levels, base)
    for override in overrides:
        value, *names = override.split()
        if value in (t[0] for t in targets.values()) and len(names) == 1:
            if value == cpu:
                result = dict.fromkeys(levels, names[0])
        elif names and set(names) <= set(levels):
            result.update(dict.fromkeys(names, value))
        else:
            raise ValueError(override)
    return result


for flag, (kind, _, detail) in baseline.items():
    tool = "target" if flag in machine else "cc"
    if flag not in entries[tool]:
        continue
    here, first, default, other = entries[tool][flag]
    if kind == "boolean" and flag != "-Werror" and f"`{flag}=" in first:
        errors.append(f"{here}: {flag} is a switch")
    if kind != "boolean" and f"`{flag}=" not in first:
        errors.append(f"{here}: {flag} needs an argument")
    if kind.startswith(("unsigned[", "enum{")):
        domain = re.split(r"[\[{]", kind)[1][:-1].replace("|", ", ")
        if first.rsplit("`", 1)[1].strip() != domain:
            errors.append(f"{here}: {flag} expects {domain}")
    if flag.startswith("-W"):
        groups = detail.partition("enabled_by: ")[2] or "—"
        if not other or other[0].replace("`", "") != groups:
            errors.append(f"{here}: {flag} enabled by {groups}")
    try:
        stated = values(default, kind)
    except (ValueError, TypeError):
        errors.append(f"{here}: invalid {flag} default {default}")
        continue
    for level, rows in by_level.items():
        if stated[level] != rows[flag][1]:
            errors.append(f"{here}: {flag} at -{level}: expected {rows[flag][1]}, found {stated[level]}")

# Check references as well as definitions. GNU ld options and COFF
# directives in the format notes belong to other command languages.
for name, text in docs.items():
    continuation = False
    for number, line in enumerate(text.splitlines(), 1):
        if continuation or line.startswith(("awk ", "qemu-system-arm ", "xcrun ")):
            continuation = line.endswith("\\")
            continue
        for flag in spelling.findall(line):
            if flag in mentioned or positive(flag) in mentioned or flag in families:
                continue
            if flag in {"--secure-plt", "-aligncomm", "-exclude-symbols", "-export", "-mregnames", "-OPTION", "-x.x", "-fno-", "-z"}:
                continue
            if re.fullmatch(r"-ffixed-[\w.]+|-mips\d+(?:r\d)?|-[GDIUjl]\w+|-[fmW]-?|-\d+(?:\.\d+)?|-x", flag):
                continue
            errors.append(f"{name}:{number}: unknown reference {flag}")

if errors:
    sys.exit("\n".join(errors))
print(f"{cpu}: checked {len(baseline)} typed options across {len(levels)} levels, {len(profiles)} profiles and four help listings")
