#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Expand the A64 encoding classes implemented by Cross into extension_table.inc.

The opcode constants, bit fields and operand ranges below describe A64
instruction encodings. The generator has no external inputs.
"""

import argparse
import json
from pathlib import Path
import re
import sys
from typing import NamedTuple


class Operand(NamedTuple):
    kind: str
    low: int
    high: int
    divisor: int = 1
    origin: int = 0


def unsigned(bits, scale=1):
    return Operand("imm", 0, ((1 << bits) - 1) * scale, scale)


def signed(bits, scale=1):
    extent = (1 << (bits - 1)) * scale
    return Operand("imm", -extent, extent - scale, scale)


def fixed(value):
    return Operand("imm", value, value)


def register(bank, high=31):
    return Operand(bank, 0, high)


def vector_list(element, count, alignment=1):
    return Operand(f"zlist{count}{element}1", 0, 32 - alignment, alignment)


X, W, SP, WSP = (register(bank) for bank in ("x", "w", "xsp", "wsp"))
INDEX = register("x", 30)
Z, P, PG = register("z"), register("p", 15), register("p", 7)
PN = Operand("pn", 8, 15, 1, 8)
PATTERN = Operand("pattern", 0, 31)
VIEWS = "bhsd"
SVE = "sve|sme"
SVE2 = "sve2|sme"


class Form(NamedTuple):
    name: str
    feature: str
    word: int
    layout: tuple
    priority: int


def movprfx_use(form):
    """Describe the Z-register data dependencies of a prefix or follower."""
    syntax, operands, _, ties = form.layout
    if not operands or operands[0].kind != "z" or not syntax.startswith(("%0.", "%0,")):
        return ()
    name = form.name
    prefix = name == "movprfx"
    predicate = re.search(r",%(\d)/([mz])", syntax)
    if not prefix:
        if predicate:
            # Conversions that insert one half and MOV's vector-select
            # alias are constructive, as are the later REVD and loads.
            if (predicate[2] == "z" and name not in ("cpy", "mov") or
                    name in ("bfcvtnt", "fcvtlt", "fcvtnt", "fcvtxnt", "revd") or
                    name == "mov" and operands[-1].kind == "z"):
                return ()
        elif not movprfx_destructive(name, syntax):
            return ()
    # Predicated MOVPRFX compares the largest element width of the two
    # operations. A fixed-width wide shift count carries no size information.
    views = re.findall(r"%\d\.([bhsd])", syntax)
    if name in ("asr", "lsr", "lsl"):
        views = views[:1]
    element = max(("bhsd".index(view) + 1 for view in views), default=1)
    tied = {index for a, b in ties if 0 in (a, b) for index in (a, b)}
    sources = sum(1 << i for i, operand in enumerate(operands) if i and i not in tied and
                  operand.kind in ("z", "v", "b", "h", "s", "d", "q"))
    return (element, int(predicate[1]) + 1 if predicate else 0, sources, int(prefix))


def movprfx_destructive(name, syntax):
    # Explicitly tied integer, logical and extraction forms. Plain
    # three-register arithmetic belongs to a different encoding class.
    if syntax.count("%0") > 1:
        return name in {
            "add", "and", "bcax", "bic", "bsl", "bsl1n", "bsl2n", "cadd", "clasta", "clastb",
            "eon", "eor", "eor3", "ext", "extq", "ftmad", "mul", "nbsl", "orn", "orr", "smax",
            "smin", "splice", "sqadd", "sqcadd", "sqsub", "sub", "subr", "umax", "umin", "uqadd",
            "uqsub", "xar",
        }
    # Other destructive classes read their destination implicitly.
    if re.fullmatch(r"(?:sq|uq)?(?:inc|dec)[dhpw]", name):
        return True
    return name in {
        "adclb", "adclt", "bfclamp", "bfdot", "bfmla", "bfmlalb", "bfmlalt", "bfmls", "bfmlslb",
        "bfmlslt", "bfmmla", "cdot", "cmla", "eorbt", "eortb", "fclamp", "fcmla", "fdot",
        "fmla", "fmlalb", "fmlalt", "fmls", "fmlslb", "fmlslt", "fmmla", "insr", "mla", "mls",
        "saba", "sabalb", "sabalt", "sbclb", "sbclt", "sclamp", "sdot",
        "smlalb", "smlalt", "smlslb", "smlslt", "smmla", "sqdmlalb", "sqdmlalbt", "sqdmlalt",
        "sqdmlslb", "sqdmlslbt", "sqdmlslt", "sqrdcmlah", "sqrdmlah", "sqrdmlsh", "srsra", "ssra",
        "sudot", "uaba", "uabalb", "uabalt", "uclamp", "udot", "umlalb", "umlalt",
        "umlslb", "umlslt", "ummla", "ursra", "usdot", "usmmla", "usra",
    }


class Table:
    def __init__(self):
        self.forms = set()

    def add(self, name, feature, word, syntax="", operands=(), slices=(), ties=(), priority=0):
        """Record slices as (operand, instruction bit, width[, operand bit])."""
        if len(operands) > 7 or len(slices) > 6 or len(ties) > 1:
            raise ValueError(f"{name}: layout exceeds the encoder's capacity")
        indices = {int(index) for index in re.findall(r"%(\d)", syntax)}
        if indices != set(range(len(operands))):
            raise ValueError(f"{name}: syntax does not use every operand in {syntax!r}")
        fields = tuple((*field, 0) if len(field) == 3 else field for field in slices)
        used = word
        for operand, shift, width, low in fields:
            mask = ((1 << width) - 1) << shift
            if operand >= len(operands) or shift + width > 32 or used & mask or low < 0:
                raise ValueError(f"{name}: overlapping or invalid field {shift}:{width} in {word:#x}")
            used |= mask
        layout = (syntax, tuple(operands), fields, tuple(ties))
        self.forms.add(Form(name, feature, word, layout, priority))

    def emit(self):
        layouts = sorted({form.layout for form in self.forms})
        index = {layout: i for i, layout in enumerate(layouts)}

        def fmt(value):
            if isinstance(value, tuple):
                return "{" + ", ".join(map(fmt, value)) + "}"
            return json.dumps(value)

        lines = [
            "// Copyright (C) 2026 Cross contributors",
            "// SPDX-License-Identifier: GPL-3.0-or-later",
            "// Generated by generate_extensions.py from Cross's A64 encoding class rules.",
            "constexpr ExtensionLayout extension_layouts[] = {",
        ]
        for syntax, operands, slices, ties in layouts:
            arrays = ("{" + fmt(values) + "}" for values in (operands, slices, ties))
            lines.append("    {" + ", ".join([fmt(syntax), *arrays]) + "},")
        lines.extend(("};", "", "constexpr ExtensionForm extension_forms[] = {"))
        for form in sorted(self.forms, key=lambda f: (f.name, f.priority, f[1:4])):
            lines.append(
                f'    {{"{form.name}", "{form.feature}", 0x{form.word:08x}, '
                f'{index[form.layout]}, {fmt(movprfx_use(form))}}},'
            )
        return "\n".join([*lines, "};", ""])


def base_address(table, name, feature, word, reg, explicit_zero=True):
    fields = ((0, 0, 5), (1, 5, 5))
    table.add(name, feature, word, "%0,[%1]", (reg, SP), fields)
    if explicit_zero:
        table.add(name, feature, word, "%0,[%1,%2]", (reg, SP, fixed(0)), fields)


def unscaled_address(table, name, feature, word, reg, offset):
    base_address(table, name, feature, word, reg, explicit_zero=False)
    table.add(name, feature, word, "%0,[%1,%2]", (reg, SP, offset),
              ((0, 0, 5), (1, 5, 5), (2, 12, 9)))


def rcpc(table):
    # Load-acquire RCpc uses the size field at bits 31:30 and an implicit offset.
    for size, (name, reg) in enumerate((("ldaprb", W), ("ldaprh", W), ("ldapr", W), ("ldapr", X))):
        base_address(table, name, "rcpc", 0x38BFC000 | (size << 30), reg)

    # RCpc unscaled immediate. opc selects a store, zero extension, or sign
    # extension to X or W. The byte offset is independent of transfer size.
    for size, (suffix, reg) in enumerate((("b", W), ("h", W), ("", W), ("", X))):
        base = 0x19000000 | (size << 30)
        unscaled_address(table, "stlur" + suffix, "rcpc2", base, reg, signed(9))
        unscaled_address(table, "ldapur" + suffix, "rcpc2", base | (1 << 22), reg, signed(9))
        if size < 3:
            suffix = suffix or "w"
            unscaled_address(table, "ldapurs" + suffix, "rcpc2", base | (2 << 22), X, signed(9))
        if size < 2:
            unscaled_address(table, "ldapurs" + suffix, "rcpc2", base | (3 << 22), W, signed(9))

    # RCpc3 single-register writeback and pair transfers encode fixed
    # increments. The pair's addressing mode occupies bit 12.
    for width, reg in ((4, W), (8, X)):
        size = (2 if width == 4 else 3) << 30
        single = (reg, SP)
        fields = ((0, 0, 5), (1, 5, 5))
        for explicit_zero in (False, True):
            address = "[%1,%2]" if explicit_zero else "[%1]"
            ops = single + ((fixed(0),) if explicit_zero else ())
            table.add("ldapr", "rcpc3", size | 0x19C00800,
                      "%0," + address + ",%" + str(len(ops)), (*ops, fixed(width)), fields)
        table.add("stlr", "rcpc3", size | 0x19800800, "%0,[%1,%2]!",
                  (*single, fixed(-width)), fields)
        for name, code in (("ldiapp", 0x19400800), ("stilp", 0x19000800)):
            fields_pair = ((0, 0, 5), (1, 16, 5), (2, 5, 5))
            pair = (reg, reg, SP)
            table.add(name, "rcpc3", size | code | (1 << 12), "%0,%1,[%2]", pair, fields_pair)
            table.add(name, "rcpc3", size | code | (1 << 12), "%0,%1,[%2,%3]",
                      (*pair, fixed(0)), fields_pair)
            if name == "ldiapp":
                table.add(name, "rcpc3", size | code, "%0,%1,[%2],%3",
                          (*pair, fixed(2 * width)), fields_pair)
                table.add(name, "rcpc3", size | code, "%0,%1,[%2,%3],%4",
                          (*pair, fixed(0), fixed(2 * width)), fields_pair)
            else:
                table.add(name, "rcpc3", size | code, "%0,%1,[%2,%3]!",
                          (*pair, fixed(-2 * width)), fields_pair)

    # The vector/scalar transfer class adds Q using the extra size bit.
    for size, view in enumerate("bhsdq"):
        base = 0x1D000800 | ((size % 4) << 30) | ((size // 4) << 23)
        for load, name in enumerate(("stlur", "ldapur")):
            unscaled_address(table, name, "rcpc3&simd", base | (load << 22),
                             register(view), signed(9))
    for name, word in (("stl1", 0x0D018400), ("ldap1", 0x0D418400)):
        ops = (register("v"), Operand("lane", 0, 1), SP)
        fields = ((0, 0, 5), (1, 30, 1), (2, 5, 5))
        table.add(name, "rcpc3&simd", word, "{%0.d}[%1],[%2]", ops, fields)
        table.add(name, "rcpc3&simd", word, "{%0.d}[%1],[%2,%3]", (*ops, fixed(0)), fields)


def memtag(table):
    feature = "memtag"
    rrr = ((0, 0, 5), (1, 5, 5), (2, 16, 5))
    for name, word, ops in (
        ("irg", 0x9AC01000, (SP, SP, X)),
        ("gmi", 0x9AC01400, (X, SP, X)),
        ("subp", 0x9AC00000, (X, SP, SP)),
        ("subps", 0xBAC00000, (X, SP, SP)),
    ):
        table.add(name, feature, word, "%0,%1,%2", ops, rrr)
    table.add("irg", feature, 0x9ADF1000, "%0,%1", (SP, SP), rrr[:2])
    table.add("cmpp", feature, 0xBAC0001F, "%0,%1", (SP, SP), ((0, 5, 5), (1, 16, 5)))
    for name, word in (("addg", 0x91800000), ("subg", 0xD1800000)):
        table.add(name, feature, word, "%0,%1,%2,%3", (SP, SP, unsigned(6, 16), unsigned(4)),
                  (*rrr[:2], (2, 16, 6), (3, 10, 4)))

    # Tag memory offsets are signed granule counts. STGP uses a seven-bit
    # offset in the load/store pair class, with a second transfer register.
    unscaled_address(table, "ldg", feature, 0xD9600000, X, signed(9, 16))
    for name, word in (("stzgm", 0xD9200000), ("stgm", 0xD9A00000), ("ldgm", 0xD9E00000)):
        base_address(table, name, feature, word, X, explicit_zero=False)
    store_fields = ((0, 0, 5), (1, 5, 5), (2, 12, 9))
    for operation, name in enumerate(("stg", "stzg", "st2g", "stz2g")):
        base = 0xD9200000 | (operation << 22)
        base_address(table, name, feature, base | (2 << 10), SP, explicit_zero=False)
        for mode, spelling in ((1, "[%1],%2"), (2, "[%1,%2]"), (3, "[%1,%2]!")):
            table.add(name, feature, base | (mode << 10), "%0," + spelling,
                      (SP, SP, signed(9, 16)), store_fields)
    pair_fields = ((0, 0, 5), (1, 10, 5), (2, 5, 5), (3, 15, 7))
    table.add("stgp", feature, 0x69000000, "%0,%1,[%2]", (X, X, SP), pair_fields[:3])
    for mode, spelling in ((1, "[%2],%3"), (2, "[%2,%3]"), (3, "[%2,%3]!")):
        table.add("stgp", feature, 0x68000000 | (mode << 23), "%0,%1," + spelling,
                  (X, X, SP, signed(7, 16)), pair_fields)


def pauth(table):
    feature = "pauth-lr"
    # PACM uses the HINT space and remains an architectural hint without PAuth_LR.
    table.add("pacm", "", 0xD50324FF)
    for key, suffix in enumerate("ab"):
        key_bit = key << 10
        table.add("paci" + suffix + "sppc", feature, 0xDAC1A3FE | key_bit)
        # The X17/X16/X15 variant has its own opcode and a fixed register field.
        table.add("paci" + suffix + "171615", feature, 0xDAC18BFE | key_bit)
        table.add("auti" + suffix + "171615", feature, 0xDAC1BBFE | key_bit)
        table.add("pacnbi" + suffix + "sppc", feature, 0xDAC183FE | key_bit)
        table.add("retaasppcr" if key == 0 else "retabsppcr", feature,
                  0xD65F0BE0 | key_bit, "%0", (INDEX,), ((0, 0, 5),))
        table.add("auti" + suffix + "sppcr", feature, 0xDAC1901E | key_bit,
                  "%0", (X,), ((0, 5, 5),))
        table.add("auti" + suffix + "sppc", feature, 0xF380001F | (key << 21), "%0",
                  (Operand("pc", -262140, 0, -4),), ((0, 5, 16),))
        table.add("retaasppc" if key == 0 else "retabsppc", feature,
                  0x5500001F | (key << 21), "%0",
                  (Operand("pc", -262140, 0, -4),), ((0, 5, 16),))


def straight_z(table, name, feature, word, sizes=VIEWS):
    for view in sizes:
        sized = word | (VIEWS.index(view) << 22)
        table.add(name, feature, sized, f"%0.{view},%1.{view},%2.{view}", (Z, Z, Z),
                  ((0, 0, 5), (1, 5, 5), (2, 16, 5)))


def predicated_z(table, name, feature, word, sizes=VIEWS):
    for view in sizes:
        sized = word | (VIEWS.index(view) << 22)
        table.add(name, feature, sized, f"%0.{view},%1/m,%0.{view},%2.{view}",
                  (Z, PG, Z), ((0, 0, 5), (1, 10, 3), (2, 5, 5)))


def predicate_operations(table):
    for size, view in enumerate(VIEWS):
        for name, word in (("ptrue", 0x2518E000), ("ptrues", 0x2519E000)):
            word |= size << 22
            table.add(name, SVE, word, f"%0.{view},%1", (P, PATTERN),
                      ((0, 0, 4), (1, 5, 5)))
            table.add(name, SVE, word | (31 << 5), f"%0.{view}", (P,), ((0, 0, 4),))
        for name, operation in (("whilelt", 0x400), ("whilele", 0x410),
                                ("whilelo", 0xC00), ("whilels", 0xC10)):
            for sf, reg in enumerate((W, X)):
                table.add(name, SVE, 0x25200000 | (size << 22) | (sf << 12) | operation,
                          f"%0.{view},%1,%2", (P, reg, reg),
                          ((0, 0, 4), (1, 5, 5), (2, 16, 5)))
        table.add("cntp", SVE, 0x25208000 | (size << 22), f"%0,%1,%2.{view}",
                  (X, P, P), ((0, 0, 5), (1, 10, 4), (2, 5, 4)))
    table.add("pfalse", SVE, 0x2518E400, "%0.b", (P,), ((0, 0, 4),))
    for name, word in (
        ("and", 0x25004000), ("ands", 0x25404000), ("bic", 0x25004010),
        ("bics", 0x25404010), ("eor", 0x25004200), ("orr", 0x25804000),
        ("orn", 0x25804010), ("nor", 0x25804200), ("nand", 0x25804210),
    ):
        table.add(name, SVE, word, "%0.b,%1/z,%2.b,%3.b", (P, P, P, P),
                  ((0, 0, 4), (1, 10, 4), (2, 5, 4), (3, 16, 4)))
    for name, word in (("mov", 0x25804000), ("movs", 0x25C04000)):
        table.add(name, SVE, word, "%0.b,%1.b", (P, P),
                  ((0, 0, 4), (1, 5, 4), (1, 10, 4), (1, 16, 4)))
    table.add("ptest", SVE, 0x2550C000, "%0,%1.b", (P, P), ((0, 10, 4), (1, 5, 4)))
    for name, word in (("addvl", 0x04205000), ("addpl", 0x04605000)):
        table.add(name, SVE, word, "%0,%1,%2", (SP, SP, signed(6)),
                  ((0, 0, 5), (1, 16, 5), (2, 5, 6)))
    table.add("rdvl", SVE, 0x04BF5000, "%0,%1", (X, signed(6)), ((0, 0, 5), (1, 5, 6)))
    for size, view in enumerate(VIEWS):
        for name, word in (("cnt", 0x0420E000), ("inc", 0x0430E000), ("dec", 0x0430E400)):
            base = word | (size << 22)
            table.add(name + "bhwd"[size], SVE, base | (31 << 5), "%0", (X,), ((0, 0, 5),))
            table.add(name + "bhwd"[size], SVE, base, "%0,%1", (X, PATTERN),
                      ((0, 0, 5), (1, 5, 5)))
            table.add(name + "bhwd"[size], SVE, base, "%0,%1,mul %2",
                      (X, PATTERN, Operand("imm", 1, 16, 1, 1)),
                      ((0, 0, 5), (1, 5, 5), (2, 16, 4)))


def contiguous_transfer(table, name, base, element, address_shift, count=1, store=False):
    # Contiguous load/store classes use the low registers for Zt, Rn and Pg.
    # The immediate is a signed four-bit group count. Indexed forms encode Xm.
    predicate = "%" + "1" + ("" if store else "/z")
    for target, transfer in ((f"%0.{element}", Z), ("%0", vector_list(element, count))):
        if count != 1 and transfer == Z:
            continue
        head = f"{target},{predicate},"
        registers = (transfer, PG, SP)
        fields = ((0, 0, 5), (1, 10, 3), (2, 5, 5))
        table.add(name, SVE, base, head + "[%2]", registers, fields)
        table.add(name, SVE, base, head + "[%2,%3,mul vl]", (*registers, signed(4, count)),
                  (*fields, (3, 16, 4)))
        indexed = base ^ (0xA000 if store else 0xE000 if count == 1 else 0x2000)
        if store and count > 1:
            indexed = (indexed & ~(1 << 20)) | (1 << 13)
        shift = f",lsl #{address_shift}" if address_shift else ""
        table.add(name, SVE, indexed, head + "[%2,%3" + shift + "]", (*registers, INDEX),
                  (*fields, (3, 16, 5)))
        if not address_shift:
            table.add(name, SVE, indexed, head + "[%2,%3,lsl %4]",
                      (*registers, INDEX, fixed(0)), (*fields, (3, 16, 5)))


def scalable_memory(table):
    for size, view in enumerate(VIEWS):
        digit = "bhwd"[size]
        for dtype, element in enumerate(VIEWS[size:], start=size):
            bits = (size << 23) | (dtype << 21)
            contiguous_transfer(table, "ld1" + digit, 0xA400A000 | bits, element, size)
            contiguous_transfer(table, "st1" + digit, 0xE400E000 | bits, element, size, store=True)
        for count in range(2, 5):
            types = (size << 23) | ((count - 1) << 21)
            contiguous_transfer(table, f"ld{count}{digit}", 0xA400E000 | types, view, size, count)
            contiguous_transfer(table, f"st{count}{digit}", 0xE410E000 | types, view, size, count,
                                store=True)
    for name, encodings in (
        ("ld1sb", (("h", 0xA5C0A000), ("s", 0xA5A0A000), ("d", 0xA580A000))),
        ("ld1sh", (("s", 0xA520A000), ("d", 0xA500A000))),
        ("ld1sw", (("d", 0xA480A000),)),
    ):
        for element, word in encodings:
            contiguous_transfer(table, name, word, element, "bhw".index(name[-1]))
    for name, word in (("ldr", 0x85800000), ("str", 0xE5800000)):
        for vector, reg in enumerate((P, Z)):
            base = word | (vector << 14)
            fields = ((0, 0, 5 if vector else 4), (1, 5, 5))
            table.add(name, SVE, base, "%0,[%1]", (reg, SP), fields)
            table.add(name, SVE, base, "%0,[%1,%2,mul vl]", (reg, SP, signed(9)),
                      (*fields, (2, 10, 3), (2, 16, 6, 3)))


def scalable_moves(table):
    table.add("movprfx", SVE, 0x0420BC00, "%0,%1", (Z, Z), ((0, 0, 5), (1, 5, 5)))
    for size, view in enumerate(VIEWS):
        bits = size << 22
        rr = ((0, 0, 5), (1, 5, 5))
        reg = SP if view == "d" else WSP
        for name in ("dup", "mov"):
            table.add(name, SVE, 0x05203800 | bits, f"%0.{view},%1", (Z, reg), rr)
            table.add(name, SVE, 0x2538C000 | bits, f"%0.{view},%1",
                      (Z, Operand(f"sbyte{8 << size}", 0, 511)), ((0, 0, 5), (1, 5, 9)))
            table.add(name, SVE, 0x05202000 | (1 << (16 + size)), f"%0.{view},%1.{view}[%2]",
                      (Z, Z, Operand("lane", 0, (1 << (6 - size)) - 1)),
                      (*rr, (2, 17 + size, 4 - size), (2, 22, 2, 4 - size)))
        table.add("sel", SVE, 0x0520C000 | bits, f"%0.{view},%1,%2.{view},%3.{view}",
                  (Z, P, Z, Z), ((0, 0, 5), (1, 10, 4), (2, 5, 5), (3, 16, 5)))
        table.add("mov", SVE, 0x0520C000 | bits, f"%0.{view},%1/m,%2.{view}",
                  (Z, P, Z), ((0, 0, 5), (0, 16, 5), (1, 10, 4), (2, 5, 5)))
        if view == "d":
            table.add("mov", SVE, 0x04603000, "%0.d,%1.d",
                      (Z, Z), (*rr, (1, 16, 5)))
        for merge, predication in enumerate(("z", "m")):
            table.add("movprfx", SVE, 0x04102000 | bits | (merge << 16),
                      f"%0.{view},%1/{predication},%2.{view}", (Z, PG, Z),
                      ((0, 0, 5), (1, 10, 3), (2, 5, 5)))
            for name in ("cpy", "mov"):
                table.add(name, SVE, 0x05100000 | bits | (merge << 14),
                          f"%0.{view},%1/{predication},%2",
                          (Z, P, Operand(f"sbyte{8 << size}", 0, 511)),
                          ((0, 0, 5), (1, 16, 4), (2, 5, 9)))
        for name, word, source in (
            ("cpy", 0x05208000, register(view)), ("mov", 0x05208000, register(view)),
            ("cpy", 0x0528A000, reg), ("mov", 0x0528A000, reg),
        ):
            table.add(name, SVE, word | bits, f"%0.{view},%1/m,%2", (Z, PG, source),
                      ((0, 0, 5), (1, 10, 3), (2, 5, 5)))
        for name in ("dupm", "mov"):
            table.add(name, SVE, 0x05C00000, f"%0.{view},%1",
                      (Z, Operand(f"mask{8 << size}", 0, 8191)),
                      ((0, 0, 5), (1, 5, 13)), priority=1)
        if size:
            table.add("fmov", SVE, 0x2538C000 | bits, f"%0.{view},%1",
                      (Z, Operand("fpzero", 0, 0)), ((0, 0, 5),))
            for name in ("fdup", "fmov"):
                table.add(name, SVE, 0x2539C000 | bits, f"%0.{view},%1",
                          (Z, Operand("fp8", 0, 255)), ((0, 0, 5), (1, 5, 8)))
        table.add("rev", SVE, 0x05383800 | bits, f"%0.{view},%1.{view}", (Z, Z), rr)
        for operation, name in enumerate(("zip1", "zip2", "uzp1", "uzp2", "trn1", "trn2")):
            table.add(name, SVE, 0x05204000 | bits | (operation << 10),
                      f"%0.{view},%1.{view},%2.{view}", (P, P, P),
                      ((0, 0, 4), (1, 5, 4), (2, 16, 4)))
    for operation, name in enumerate(("zip1", "zip2", "uzp1", "uzp2", "trn1", "trn2")):
        straight_z(table, name, SVE, 0x05206000 | (operation << 10))
    straight_z(table, "tbl", SVE, 0x05203000)
    table.add("ext", SVE, 0x05200000, "%0.b,%0.b,%1.b,%2", (Z, Z, unsigned(8)),
              ((0, 0, 5), (1, 5, 5), (2, 10, 3), (2, 16, 5, 3)))


def scalable_arithmetic(table):
    for name, operation in (
        ("add", 0), ("sub", 1), ("sqadd", 4), ("uqadd", 5), ("sqsub", 6), ("uqsub", 7),
    ):
        straight_z(table, name, SVE, 0x04200000 | (operation << 10))
    for operation, name in enumerate(("and", "orr", "eor", "bic")):
        for view in VIEWS:
            table.add(name, SVE, 0x04203000 | (operation << 22),
                      f"%0.{view},%1.{view},%2.{view}", (Z, Z, Z),
                      ((0, 0, 5), (1, 5, 5), (2, 16, 5)))
    for name, operation, sizes in (
        ("add", 0x00, VIEWS), ("sub", 0x01, VIEWS), ("subr", 0x03, VIEWS),
        ("smax", 0x08, VIEWS), ("umax", 0x09, VIEWS), ("smin", 0x0A, VIEWS), ("umin", 0x0B, VIEWS),
        ("sabd", 0x0C, VIEWS), ("uabd", 0x0D, VIEWS),
        ("mul", 0x10, VIEWS), ("smulh", 0x12, VIEWS), ("umulh", 0x13, VIEWS),
        ("sdiv", 0x14, "sd"), ("udiv", 0x15, "sd"), ("sdivr", 0x16, "sd"), ("udivr", 0x17, "sd"),
        ("orr", 0x18, VIEWS), ("eor", 0x19, VIEWS), ("and", 0x1A, VIEWS), ("bic", 0x1B, VIEWS),
    ):
        predicated_z(table, name, SVE, 0x04000000 | (operation << 16), sizes)
    for name, operation, sizes in (
        ("sxtb", 0x10, "hsd"), ("uxtb", 0x11, "hsd"), ("sxth", 0x12, "sd"), ("uxth", 0x13, "sd"),
        ("sxtw", 0x14, "d"), ("uxtw", 0x15, "d"), ("abs", 0x16, VIEWS), ("neg", 0x17, VIEWS),
        ("cls", 0x18, VIEWS), ("clz", 0x19, VIEWS), ("cnt", 0x1A, VIEWS), ("cnot", 0x1B, VIEWS),
        ("fabs", 0x1C, "hsd"), ("fneg", 0x1D, "hsd"), ("not", 0x1E, VIEWS),
    ):
        for view in sizes:
            word = 0x0400A000 | (operation << 16) | (VIEWS.index(view) << 22)
            table.add(name, SVE, word, f"%0.{view},%1/m,%2.{view}", (Z, PG, Z),
                      ((0, 0, 5), (1, 10, 3), (2, 5, 5)))
    for name, operation in (
        ("cmpeq", 0xA000), ("cmpne", 0xA010), ("cmpge", 0x8000), ("cmpgt", 0x8010),
        ("cmphs", 0x0000), ("cmphi", 0x0010), ("cmple", 0x8000), ("cmplt", 0x8010),
        ("cmpls", 0x0000), ("cmplo", 0x0010),
    ):
        reverse = name in ("cmple", "cmplt", "cmpls", "cmplo")
        for size, view in enumerate(VIEWS):
            table.add(name, SVE, 0x24000000 | (size << 22) | operation,
                      f"%0.{view},%1/z,%2.{view},%3.{view}", (P, PG, Z, Z),
                      ((0, 0, 4), (1, 10, 3), (3 if reverse else 2, 5, 5),
                       (2 if reverse else 3, 16, 5)))
    for size, view in enumerate(VIEWS):
        for name, operation in (("add", 0), ("sub", 1), ("subr", 3), ("mul", 0x10)):
            immediate = signed(8) if name == "mul" else Operand(f"ubyte{8 << size}", 0, 511)
            table.add(name, SVE, 0x2520C000 | (size << 22) | (operation << 16),
                      f"%0.{view},%0.{view},%1", (Z, immediate),
                      ((0, 0, 5), (1, 5, 8 if name == "mul" else 9)))
        for name, base, kind in (
            ("orr", 0x05000000, "mask"), ("eor", 0x05400000, "mask"),
            ("and", 0x05800000, "mask"), ("bic", 0x05800000, "notmask"),
            ("orn", 0x05000000, "notmask"), ("eon", 0x05400000, "notmask"),
        ):
            table.add(name, SVE, base, f"%0.{view},%0.{view},%1",
                      (Z, Operand(f"{kind}{8 << size}", 0, 8191)),
                      ((0, 0, 5), (1, 5, 13)))


def scalable_float(table):
    for operation, name in enumerate(("fadd", "fsub", "fmul", "ftsmul", "", "", "frecps", "frsqrts")):
        if not name:
            continue
        straight_z(table, name, SVE, 0x65000000 | (operation << 10), "hsd")
    for name, operation in (
        ("fadd", 0), ("fsub", 1), ("fmul", 2), ("fsubr", 3), ("fmaxnm", 4), ("fminnm", 5),
        ("fmax", 6), ("fmin", 7), ("fabd", 8), ("fscale", 9), ("fmulx", 10),
        ("fdivr", 12), ("fdiv", 13),
    ):
        predicated_z(table, name, SVE, 0x65008000 | (operation << 16), "hsd")
    for operation, name in enumerate(("fadd", "fsub", "fmul", "fsubr", "fmaxnm", "fminnm", "fmax", "fmin")):
        kind = "half_two" if name == "fmul" else "half_one" if operation < 4 else "zero_one"
        for size, view in enumerate(VIEWS[1:], 1):
            table.add(name, SVE, 0x65188000 | (size << 22) | (operation << 16),
                      f"%0.{view},%1/m,%0.{view},%2", (Z, PG, Operand(kind, 0, 1)),
                      ((0, 0, 5), (1, 10, 3), (2, 5, 1)))
    for operation, name in enumerate(("fmla", "fmls", "fnmla", "fnmls", "fmad", "fmsb", "fnmad", "fnmsb")):
        for size, view in enumerate(VIEWS[1:], 1):
            table.add(name, SVE, 0x65200000 | (size << 22) | (operation << 13),
                      f"%0.{view},%1/m,%2.{view},%3.{view}", (Z, PG, Z, Z),
                      ((0, 0, 5), (1, 10, 3), (2, 5, 5), (3, 16, 5)))


def sve(table):
    predicate_operations(table)
    scalable_memory(table)
    scalable_moves(table)
    scalable_arithmetic(table)
    scalable_float(table)
    scalable_shifts(table)
    scalable_reductions(table)
    gather_loads(table)
    contiguous_faulting_loads(table)
    compare_immediates(table)
    floating_compare_and_round(table)
    replicate_loads(table)
    non_temporal_memory(table)
    scatter_stores(table)
    indexed_float(table)
    dot_and_matrix(table)
    predicate_iteration(table)
    scalable_prefetch(table)
    scalable_indices(table)
    scalable_counts(table)
    active_elements(table)
    replicated_signed_loads(table)
    vector_prefetch(table)
    scalable_control(table)
    scalable_data_motion(table)
    scalable_mac_and_special_float(table)
    scalable_conversions(table)
    scalable_wide_elements(table)
    scalable_limits(table)
    indexed_dot(table)
    wide_compare(table)
    floating_complex(table)


def scalable_shifts(table):
    shifts = ("asr", "lsr", "lsl")
    operations = (0, 1, 3)
    for name, operation in zip(shifts, operations):
        predicated_z(table, name, SVE, 0x04108000 | (operation << 16))
        predicated_z(table, name + "r", SVE, 0x04148000 | (operation << 16))
    for size, view in enumerate(VIEWS):
        lane_bits = 8 << size
        width = 3 + size
        for name, operation in (*zip(shifts, operations), ("asrd", 4)):
            amount = unsigned(width) if name == "lsl" else Operand("imm", 1, lane_bits, -1, lane_bits)
            # tsz and the shift amount occupy non-contiguous immediate fields.
            # tsz is one-hot and selects the element width.
            for predicated in ((True,) if name == "asrd" else (True, False)):
                shift = 5 if predicated else 16
                tsz_bit = shift + width if width < 5 else 22 + width - 5
                word = ((0x04008000 | operation << 16) if predicated else
                        (0x04209000 | operation << 10)) | (1 << tsz_bit)
                syntax = f"%0.{view},%1/m,%0.{view},%2" if predicated else f"%0.{view},%1.{view},%2"
                operands = (Z, PG if predicated else Z, amount)
                fields = [(0, 0, 5), (1, 10, 3) if predicated else (1, 5, 5),
                          (2, shift, min(width, 5))]
                if width > 5:
                    fields.append((2, 22, width - 5, 5))
                table.add(name, SVE, word, syntax, operands, fields)


def scalable_reductions(table):
    for name, operation in (
        ("saddv", 0x00), ("uaddv", 0x01), ("smaxv", 0x08), ("umaxv", 0x09),
        ("sminv", 0x0A), ("uminv", 0x0B), ("orv", 0x18), ("eorv", 0x19), ("andv", 0x1A),
    ):
        for size, view in enumerate(VIEWS):
            add = name in ("saddv", "uaddv")
            if name == "saddv" and view == "d":
                continue
            dest = "d" if add else view
            table.add(name, SVE, 0x04002000 | (operation << 16) | (size << 22),
                      f"%0,%1,%2.{view}", (register(dest), PG, Z),
                      ((0, 0, 5), (1, 10, 3), (2, 5, 5)))
    for name, operation in (
        ("faddv", 0), ("fmaxnmv", 4), ("fminnmv", 5), ("fmaxv", 6), ("fminv", 7),
    ):
        for size, view in enumerate(VIEWS[1:], 1):
            table.add(name, SVE, 0x65002000 | (operation << 16) | (size << 22),
                      f"%0,%1,%2.{view}", (register(view), PG, Z),
                      ((0, 0, 5), (1, 10, 3), (2, 5, 5)))


def sve2(table):
    # High-half narrowing arithmetic. The size field describes the source.
    for name, operation in (
        ("addhnb", 0), ("addhnt", 1), ("raddhnb", 2), ("raddhnt", 3),
        ("subhnb", 4), ("subhnt", 5), ("rsubhnb", 6), ("rsubhnt", 7),
    ):
        for size, (dest, source) in enumerate(zip(VIEWS, VIEWS[1:]), 1):
            table.add(name, SVE2, 0x45206000 | (size << 22) | (operation << 10),
                      f"%0.{dest},%1.{source},%2.{source}", (Z, Z, Z),
                      ((0, 0, 5), (1, 5, 5), (2, 16, 5)))
    # Widening arithmetic. The low opcode bits select top/bottom and
    # signed/unsigned. Size selects the wide destination.
    for narrow_rhs, prefix in ((False, "l"), (True, "w")):
        for sub in (False, True):
            for unsigned_form, sign in enumerate("su"):
                for top, half in enumerate("bt"):
                    name = sign + ("sub" if sub else "add") + prefix + half
                    for size, (source, dest) in enumerate(zip(VIEWS, VIEWS[1:]), 1):
                        word = 0x45000000 | (size << 22)
                        word |= (narrow_rhs << 14) | (sub << 12) | (unsigned_form << 11) | (top << 10)
                        lhs = dest if narrow_rhs else source
                        table.add(name, SVE2, word, f"%0.{dest},%1.{lhs},%2.{source}", (Z, Z, Z),
                                  ((0, 0, 5), (1, 5, 5), (2, 16, 5)))
    for name, word in (
        ("eor3", 0x04203800), ("bcax", 0x04603800), ("bsl", 0x04203C00),
        ("bsl1n", 0x04603C00), ("bsl2n", 0x04A03C00), ("nbsl", 0x04E03C00),
    ):
        for view in VIEWS:
            table.add(name, SVE2, word, f"%0.{view},%0.{view},%1.{view},%2.{view}",
                      (Z, Z, Z), ((0, 0, 5), (1, 16, 5), (2, 5, 5)))
    table.add("sm4e", "sve-sm4", 0x4523E000, "%0.s,%0.s,%1.s",
              (Z, Z), ((0, 0, 5), (1, 5, 5)))
    table.add("sm4ekey", "sve-sm4", 0x4520F000, "%0.s,%1.s,%2.s",
              (Z, Z, Z), ((0, 0, 5), (1, 5, 5), (2, 16, 5)))
    for op, name in enumerate(("bext", "bdep", "bgrp")):
        straight_z(table, name, "sve&sve-bitperm|ssve-bitperm&sve-bitperm", 0x4500B000 | (op << 10))
    for size, view in enumerate(VIEWS):
        table.add("ptrue", "sve2p1|sme2", 0x25207810 | (size << 22), f"%0.{view}",
                  (PN,), ((0, 0, 3),))
        table.add("cadd", SVE2, 0x4500D800 | (size << 22),
                  f"%0.{view},%0.{view},%1.{view},%2",
                  (Z, Z, Operand("imm", 90, 270, 180, 90)),
                  ((0, 0, 5), (1, 5, 5), (2, 10, 1)))
    scalable_crypto(table)
    sve2_arithmetic(table)
    sve2_widening_multiply(table)
    scalable2_predicated_arithmetic(table)
    scalable2_shift_immediates(table)
    scalable2_vector_base(table)
    scalable2_while(table)
    scalable2_absolute_difference(table)
    scalable2_narrow_and_carry(table)
    complex_multiply(table)
    indexed_integer_products(table)
    indexed_long_products(table)
    scalable2_permute_and_match(table)
    scalable2_fp_misc(table)
    table.add("fmmla", "f64mm", 0x64E0E400, "%0.d,%1.d,%2.d", (Z, Z, Z),
              ((0, 0, 5), (1, 5, 5), (2, 16, 5)))
    table.add("fmmla", "f32mm", 0x64A0E400, "%0.s,%1.s,%2.s", (Z, Z, Z),
              ((0, 0, 5), (1, 5, 5), (2, 16, 5)))


def tile_transfers(table):
    slice_register = Operand("w", 12, 15, 1, 12)
    for size, element in enumerate(VIEWS + "q"):
        tile = register("za", (1 << size) - 1)
        lane = unsigned(4 - size)
        size_bits = (min(size, 3) << 22) | ((size == 4) << 24)
        for vertical, direction in enumerate("hv"):
            view = f"%0{direction}.{element}[%1,%2]"
            operands = (tile, slice_register, lane, PG, SP)
            # The four-bit tile/slice selector packs the tile above its
            # lane index. Byte tiles have a single tile number.
            fields = [(1, 13, 2), (3, 10, 3), (4, 5, 5)]
            if size < 4:
                fields.append((2, 0, 4 - size))
            if size:
                fields.append((0, 4 - size, size))
            for store in (False, True):
                digit = "bhwdq"[size]
                name = ("st1" if store else "ld1") + digit
                word = 0xE0000000 | size_bits | (vertical << 15) | (store << 21)
                pg = "%3" if store else "%3/z"
                shift = f",lsl #{size}" if size else ""
                for braces in (True, False):
                    target = "{" + view + "}" if braces else view
                    syntax = f"{target},{pg},[%4"
                    table.add(name, "sme", word | (31 << 16), syntax + "]", operands, fields)
                    table.add(name, "sme", word, syntax + ",%5" + shift + "]",
                              (*operands, X), (*fields, (5, 16, 5)))
            move_fields = [(1, 13, 2), (3, 10, 3)]
            for to_tile in (True, False):
                word = 0xC0000000 | (min(size, 3) << 22) | ((size == 4) << 16) | (vertical << 15) | (not to_tile) << 17
                reg_bit, tile_bit = (5, 0) if to_tile else (0, 5)
                fields = [*move_fields, (4, reg_bit, 5)]
                if size < 4:
                    fields.append((2, tile_bit, 4 - size))
                if size:
                    fields.append((0, tile_bit + 4 - size, size))
                vector = f"%4.{element}"
                args = f"{view},%3/m,{vector}" if to_tile else f"{vector},%3/m,{view}"
                for name in ("mova", "mov"):
                    table.add(name, "sme", word, args, (*operands[:4], Z), fields)


def system_registers(table):
    # A64 system-register fields are op0:op1:CRn:CRm:op2.
    for name, feature, writable, fields in (
        ("id_aa64zfr0_el1", "sve", False, (3, 0, 0, 4, 4)),
        ("zcr_el1", "sve", True, (3, 0, 1, 2, 0)),
        ("zcr_el2", "sve", True, (3, 4, 1, 2, 0)),
        ("zcr_el3", "sve", True, (3, 6, 1, 2, 0)),
        ("zcr_el12", "sve", True, (3, 5, 1, 2, 0)),
        ("id_aa64smfr0_el1", "sme", False, (3, 0, 0, 4, 5)),
        ("smcr_el1", "sme", True, (3, 0, 1, 2, 6)),
        ("smcr_el2", "sme", True, (3, 4, 1, 2, 6)),
        ("smcr_el3", "sme", True, (3, 6, 1, 2, 6)),
        ("smcr_el12", "sme", True, (3, 5, 1, 2, 6)),
        ("smpri_el1", "sme", True, (3, 0, 1, 2, 4)),
        ("smprimap_el2", "sme", True, (3, 4, 1, 2, 5)),
        ("smidr_el1", "sme", False, (3, 1, 0, 0, 6)),
        ("svcr", "sme", True, (3, 3, 4, 2, 2)),
        ("tpidr2_el0", "sme", True, (3, 3, 13, 0, 5)),
        ("tco", "memtag", True, (3, 3, 4, 2, 7)),
        ("gmid_el1", "memtag", False, (3, 1, 0, 0, 4)),
        ("gcr_el1", "memtag", True, (3, 0, 1, 0, 6)),
        ("rgsr_el1", "memtag", True, (3, 0, 1, 0, 5)),
        ("tfsr_el1", "memtag", True, (3, 0, 5, 6, 0)),
        ("tfsre0_el1", "memtag", True, (3, 0, 5, 6, 1)),
        ("tfsr_el2", "memtag", True, (3, 4, 5, 6, 0)),
        ("tfsr_el3", "memtag", True, (3, 6, 5, 6, 0)),
        ("tfsr_el12", "memtag", True, (3, 5, 5, 6, 0)),
    ):
        bits = sum(value << shift for value, shift in zip(fields, (19, 16, 12, 8, 5)))
        table.add("mrs", feature, 0xD5200000 | bits, "%0," + name, (X,), ((0, 0, 5),))
        if writable:
            table.add("msr", feature, 0xD5000000 | bits, name + ",%0", (X,), ((0, 0, 5),))


def matrix(table):
    for name, enable in (("smstart", 1), ("smstop", 0)):
        for target, bits in (("", 3), ("sm", 1), ("za", 2)):
            table.add(name, "sme", 0xD503407F | (bits << 9) | (enable << 8), target)
    for target, bits in (("svcrsmza", 3), ("svcrsm", 1), ("svcrza", 2)):
        table.add("msr", "sme", 0xD503407F | (bits << 9), target + ",%0",
                  (unsigned(1),), ((0, 8, 1),))
    table.add("zero", "sme", 0xC0080000, "%0", (Operand("tiles", 0, 255),), ((0, 0, 8),))
    table.add("zero", "sme2", 0xC0480001, "{zt0}")
    for name, word, dest, source, gate in (
        ("fmopa", 0x80800000, "s", "s", "sme"), ("fmopa", 0x80C00000, "d", "d", "sme-f64f64"),
        ("fmopa", 0x81A00000, "s", "h", "sme"), ("bfmopa", 0x81800000, "s", "h", "sme"),
        ("smopa", 0xA0800000, "s", "b", "sme"), ("umopa", 0xA1A00000, "s", "b", "sme"),
        ("smopa", 0xA0C00000, "d", "h", "sme-i16i64"),
        ("umopa", 0xA1E00000, "d", "h", "sme-i16i64"),
        ("usmopa", 0xA1C00000, "d", "h", "sme-i16i64"),
        ("sumopa", 0xA0E00000, "d", "h", "sme-i16i64"),
        ("usmopa", 0xA1800000, "s", "b", "sme"), ("sumopa", 0xA0A00000, "s", "b", "sme"),
        ("fmopa", 0x81800008, "h", "h", "sme-f16f16"),
        ("bfmopa", 0x81A00008, "h", "h", "sme-b16b16"),
        ("bmopa", 0x80800008, "s", "s", "sme2"),
        ("smopa", 0xA0800008, "s", "h", "sme2"),
        ("umopa", 0xA1800008, "s", "h", "sme2"),
    ):
        tiles = VIEWS.index(dest)
        for subtract in (0, 1):
            table.add(name[:-1] + ("s" if subtract else "a"), gate, word | (subtract << 4),
                      f"%0.{dest},%1/m,%2/m,%3.{source},%4.{source}",
                      (register("za", (1 << tiles) - 1), PG, PG, Z, Z),
                      ((0, 0, tiles), (1, 10, 3), (2, 13, 3), (3, 5, 5), (4, 16, 5)))


def gather_loads(table):
    # Gather loads select the width of the vector addresses independently of
    # memory size. Scalar base plus vector offset has both signed and unsigned
    # 32-bit extension forms and a full-width offset form with 64-bit lanes.
    for msize, digit in enumerate("bhwd"):
        for extend in (False, True):
            for dex, element in enumerate("sd"):
                if msize > dex + 2 or (extend and msize >= dex + 2):
                    continue
                for fault in (False, True):
                    name = ("ldff1" if fault else "ld1") + ("s" if extend else "") + digit
                    lane_space = (0xC4000000 if dex else 0x84000000) | (msize << 23)
                    access = ((not extend) << 14) | (fault << 13)
                    for transfer, target in ((Z, f"%0.{element}"), (vector_list(element, 1), "%0")):
                        fields = ((0, 0, 5), (1, 10, 3), (2, 5, 5), (3, 16, 5))
                        head = f"{target},%1/z,[%2"
                        scalar_base = (transfer, PG, SP, Z)
                        for scaled in (False, True) if msize else (False,):
                            for signed_index, modifier in enumerate(("uxtw", "sxtw")):
                                bits = lane_space | access | (scaled << 21) | (signed_index << 22)
                                shift = f" #{msize}" if scaled else ""
                                syntax = head + f",%3.{element},{modifier}{shift}"
                                table.add(name, "sve", bits, syntax + "]", scalar_base, fields)
                                if not scaled:
                                    table.add(name, "sve", bits, syntax + " %4]",
                                              (*scalar_base, fixed(0)), fields)
                            if dex:
                                bits = lane_space | access | (1 << 22) | (1 << 15) | (scaled << 21)
                                syntax = head + ",%3.d"
                                table.add(name, "sve", bits,
                                          syntax + (f",lsl #{msize}" if scaled else "") + "]",
                                          scalar_base, fields)
                                if not scaled:
                                    table.add(name, "sve", bits, syntax + ",lsl %4]",
                                              (*scalar_base, fixed(0)), fields)
                        word = lane_space | access | (1 << 21) | (1 << 15)
                        table.add(name, "sve", word, head + f".{element}]",
                                  (transfer, PG, Z), fields[:3])
                        table.add(name, "sve", word, head + f".{element},%3]",
                                  (transfer, PG, Z, unsigned(5, 1 << msize)), fields)


def contiguous_faulting_loads(table):
    extension = (
        ("ld1sb", "h", 0, 0xA5C00000), ("ld1sb", "s", 0, 0xA5A00000),
        ("ld1sb", "d", 0, 0xA5800000), ("ld1sh", "s", 1, 0xA5200000),
        ("ld1sh", "d", 1, 0xA5000000), ("ld1sw", "d", 2, 0xA4800000),
    )
    same_or_widening = [
        ("ld1" + digit, view, msize, 0xA4000000 | (msize << 23) | (esize << 21))
        for msize, digit in enumerate("bhwd")
        for esize, view in enumerate(VIEWS)
        if esize >= msize
    ]
    for name, view, msize, word in (*same_or_widening, *extension):
        for list_form in (False, True):
            target = "%0" if list_form else f"%0.{view}"
            transfer = vector_list(view, 1) if list_form else Z
            ops = (transfer, PG, SP)
            fields = ((0, 0, 5), (1, 10, 3), (2, 5, 5))
            for family, feature, base in (
                ("ldff", "sve", word | 0x6000), ("ldnf", "sve", word | 0x10A000),
            ):
                mnemonic = name.replace("ld", family, 1)
                head = f"{target},%1/z,[%2"
                if family == "ldff":
                    table.add(mnemonic, feature, base | (31 << 16), head + "]", ops, fields)
                    shift = f",lsl #{msize}" if msize else ""
                    table.add(mnemonic, feature, base, head + ",%3" + shift + "]",
                              (*ops, X), (*fields, (3, 16, 5)))
                    if not msize:
                        table.add(mnemonic, feature, base, head + ",%3,lsl %4]",
                                  (*ops, X, fixed(0)), (*fields, (3, 16, 5)))
                else:
                    table.add(mnemonic, feature, base, head + "]", ops, fields)
                    table.add(mnemonic, feature, base, head + ",%3,mul vl]",
                              (*ops, signed(4)), (*fields, (3, 16, 4)))


def compare_immediates(table):
    for size, view in enumerate(VIEWS):
        for name, word in (
            ("cmpeq", 0x25008000), ("cmpne", 0x25008010), ("cmpge", 0x25000000),
            ("cmpgt", 0x25000010), ("cmplt", 0x25002000), ("cmple", 0x25002010),
            ("cmphs", 0x24200000), ("cmphi", 0x24200010), ("cmplo", 0x24202000),
            ("cmpls", 0x24202010),
        ):
            is_signed = (word & 0x01000000) != 0
            operand = signed(5) if is_signed else unsigned(7)
            encoding = (3, 16, 5) if is_signed else (3, 14, 7)
            table.add(name, SVE, word | (size << 22), f"%0.{view},%1/z,%2.{view},%3",
                      (P, PG, Z, operand), ((0, 0, 4), (1, 10, 3), (2, 5, 5), encoding))


def floating_compare_and_round(table):
    for size, view in enumerate(VIEWS[1:], 1):
        for name, operation in (
            ("frintn", 0), ("frintp", 1), ("frintm", 2), ("frintz", 3), ("frinta", 4),
            ("frintx", 6), ("frinti", 7), ("fsqrt", 13),
        ):
            table.add(name, SVE, 0x6500A000 | (size << 22) | (operation << 16),
                      f"%0.{view},%1/m,%2.{view}", (Z, PG, Z),
                      ((0, 0, 5), (1, 10, 3), (2, 5, 5)))
        for name, word in (("frecpe", 0x650E3000), ("frsqrte", 0x650F3000)):
            table.add(name, "sve", word | (size << 22), f"%0.{view},%1.{view}",
                      (Z, Z), ((0, 0, 5), (1, 5, 5)))
        for name, word in (
            ("fcmeq", 0x65006000), ("fcmne", 0x65006010), ("fcmge", 0x65004000),
            ("fcmgt", 0x65004010), ("fcmle", 0x65004000), ("fcmlt", 0x65004010),
            ("fcmuo", 0x6500C000), ("facge", 0x6500C010), ("facgt", 0x6500E010),
            ("facle", 0x6500C010), ("faclt", 0x6500E010),
        ):
            reverse = name in ("fcmle", "fcmlt", "facle", "faclt")
            fields = ((0, 0, 4), (1, 10, 3), (3 if reverse else 2, 5, 5),
                      (2 if reverse else 3, 16, 5))
            table.add(name, SVE, word | (size << 22), f"%0.{view},%1/z,%2.{view},%3.{view}",
                      (P, PG, Z, Z), fields)
        for name, word in (
            ("fcmeq", 0x65122000), ("fcmne", 0x65132000), ("fcmge", 0x65102000),
            ("fcmgt", 0x65102010), ("fcmlt", 0x65112000), ("fcmle", 0x65112010),
        ):
            table.add(name, SVE, word | (size << 22), f"%0.{view},%1/z,%2.{view},%3",
                      (P, PG, Z, Operand("fpzero", 0, 0)), ((0, 0, 4), (1, 10, 3), (2, 5, 5)))


def scalable_crypto(table):
    aes = "sve&sve-aes|ssve-aes&sve-aes"
    for name, word in (("aese", 0x4522E000), ("aesd", 0x4522E400)):
        table.add(name, aes, word, "%0.b,%0.b,%1.b", (Z, Z), ((0, 0, 5), (1, 5, 5)))
    for name, word in (("aesmc", 0x4520E000), ("aesimc", 0x4520E400)):
        table.add(name, aes, word, "%0.b,%0.b", (Z,), ((0, 0, 5),))
    table.add("rax1", "sve&sve-sha3|sme2p1&sve-sha3", 0x4520F400, "%0.d,%1.d,%2.d",
              (Z, Z, Z), ((0, 0, 5), (1, 5, 5), (2, 16, 5)))
    for top, name in enumerate(("pmullb", "pmullt")):
        table.add(name, aes, 0x45006800 | (top << 10), "%0.q,%1.d,%2.d",
                  (Z, Z, Z), ((0, 0, 5), (1, 5, 5), (2, 16, 5)))


def replicate_loads(table):
    for msize, digit in enumerate("bhwd"):
        for esize in range(msize, 4):
            element = VIEWS[esize]
            fields = ((0, 0, 5), (1, 10, 3), (2, 5, 5))
            word = 0x84408000 | (msize << 23) | (esize << 13)
            for transfer, target in ((Z, f"%0.{element}"), (vector_list(element, 1), "%0")):
                operands = (transfer, PG, SP)
                text = f"{target},%1/z,[%2"
                table.add("ld1r" + digit, SVE, word, text + "]", operands, fields)
                table.add("ld1r" + digit, SVE, word, text + ",%3]",
                          (*operands, unsigned(6, 1 << msize)), (*fields, (3, 16, 6)))
        for block, variant, gate in ((16, "q", "sve"), (32, "o", "f64mm")):
            word = 0xA4002000 | (msize << 23) | ((block == 32) << 21)
            fields = ((0, 0, 5), (1, 10, 3), (2, 5, 5))
            for transfer, target in ((Z, f"%0.{VIEWS[msize]}"), (vector_list(VIEWS[msize], 1), "%0")):
                operands = (transfer, PG, SP)
                text = f"{target},%1/z,[%2"
                name = "ld1r" + variant + digit
                table.add(name, gate, word, text + "]", operands, fields)
                table.add(name, gate, word, text + ",%3]",
                          (*operands, signed(4, block)), (*fields, (3, 16, 4)))
                shift = f",lsl #{msize}" if msize else ""
                table.add(name, gate, word ^ 0x2000, text + ",%3" + shift + "]",
                          (*operands, INDEX), (*fields, (3, 16, 5)))
                if not msize:
                    table.add(name, gate, word ^ 0x2000, text + ",%3,lsl %4]",
                              (*operands, INDEX, fixed(0)), (*fields, (3, 16, 5)))


def non_temporal_memory(table):
    for size, (view, digit) in enumerate(zip(VIEWS, "bhwd")):
        fields = ((0, 0, 5), (1, 10, 3), (2, 5, 5))
        for store, base, indexed in (
            (False, 0xA400E000, 0xA400C000), (True, 0xE410E000, 0xE4006000),
        ):
            for transfer, target in ((Z, f"%0.{view}"), (vector_list(view, 1), "%0")):
                name = ("stnt1" if store else "ldnt1") + digit
                operands = (transfer, PG, SP)
                pg = "%1" if store else "%1/z"
                head = f"{target},{pg},[%2"
                bits = size << 23
                table.add(name, SVE, base | bits, head + "]", operands, fields)
                table.add(name, SVE, base | bits, head + ",%3,mul vl]",
                          (*operands, signed(4)), (*fields, (3, 16, 4)))
                shift = f",lsl #{size}" if size else ""
                table.add(name, SVE, indexed | bits, head + ",%3" + shift + "]",
                          (*operands, INDEX), (*fields, (3, 16, 5)))
                if not size:
                    table.add(name, SVE, indexed, head + ",%3,lsl %4]",
                              (*operands, INDEX, fixed(0)), (*fields, (3, 16, 5)))


def sve2_arithmetic(table):
    for name, word in (
        ("mul", 0x04206000), ("smulh", 0x04206800), ("umulh", 0x04206C00),
        ("sqdmulh", 0x04207000), ("sqrdmulh", 0x04207400),
    ):
        straight_z(table, name, SVE2, word)
    for name, word in (
        ("addp", 0x4411A000), ("smaxp", 0x4414A000), ("umaxp", 0x4415A000),
        ("sminp", 0x4416A000), ("uminp", 0x4417A000),
        ("sqadd", 0x44188000), ("uqadd", 0x44198000), ("sqsub", 0x441A8000),
        ("uqsub", 0x441B8000), ("suqadd", 0x441C8000), ("usqadd", 0x441D8000),
        ("sqsubr", 0x441E8000), ("uqsubr", 0x441F8000),
    ):
        predicated_z(table, name, SVE2, word)
    for size, (dest, source) in enumerate(zip(VIEWS, VIEWS[1:])):
        bits = 8 << size
        width = 3 + size
        tsz_bit = 16 + width if width < 5 else 22
        immediate = Operand("imm", 1, bits, -1, bits)
        for name, word in (
            ("shrnb", 0x45201000), ("shrnt", 0x45201400),
            ("rshrnb", 0x45201800), ("rshrnt", 0x45201C00),
        ):
            table.add(name, SVE2, word | (1 << tsz_bit), f"%0.{dest},%1.{source},%2",
                      (Z, Z, immediate), ((0, 0, 5), (1, 5, 5), (2, 16, width)))


def matrix_transfers(table):
    # The whole ZA slice load/store encodes the same index in both assembly
    # operands. The zero-displacement spelling is the zero slice.
    rw = Operand("w", 12, 15, 1, 12)
    for name, word in (("ldr", 0xE1000000), ("str", 0xE1200000)):
        table.add(name, "sme", word, "za[%0,%1],[%2,%1,mul vl]",
                  (rw, unsigned(4), SP), ((0, 13, 2), (1, 0, 4), (2, 5, 5)))
        table.add(name, "sme", word, "za[%0,%1],[%2]",
                  (rw, fixed(0), SP), ((0, 13, 2), (2, 5, 5)))
    for name, word in (("ldr", 0xE11F8000), ("str", 0xE13F8000)):
        table.add(name, "sme2", word, "zt0,[%0]", (SP,), ((0, 5, 5),))
    for name, word in (("addsvl", 0x04205800), ("addspl", 0x04605800)):
        table.add(name, "sme", word, "%0,%1,%2", (SP, SP, signed(6)),
                  ((0, 0, 5), (1, 16, 5), (2, 5, 6)))
    table.add("rdsvl", "sme", 0x04BF5800, "%0,%1", (X, signed(6)), ((0, 0, 5), (1, 5, 6)))
    for vertical, name in enumerate(("addha", "addva")):
        for wide, (element, gate) in enumerate((("s", "sme"), ("d", "sme-i16i64"))):
            tile_width = 2 + wide
            word = 0xC0900000 | (wide << 22) | (vertical << 16)
            table.add(name, gate, word, f"%0.{element},%1/m,%2/m,%3.{element}",
                      (register("za", (1 << tile_width) - 1), PG, PG, Z),
                      ((0, 0, tile_width), (1, 10, 3), (2, 13, 3), (3, 5, 5)))


def scatter_stores(table):
    for msize, digit in enumerate("bhwd"):
        for wide, element in enumerate("sd"):
            if msize > 2 + wide:
                continue
            word = 0xE4008000 | (msize << 23) | ((not wide) << 22)
            fields = ((0, 0, 5), (1, 10, 3), (2, 5, 5), (3, 16, 5))
            for transfer, target in ((Z, f"%0.{element}"), (vector_list(element, 1), "%0")):
                ops = (transfer, PG, SP, Z)
                name = "st1" + digit
                head = f"{target},%1,[%2"
                for scaled in (False, True) if msize else (False,):
                    shift = f" #{msize}" if scaled else ""
                    for signed_index, modifier in enumerate(("uxtw", "sxtw")):
                        bits = word | (scaled << 21) | (signed_index << 14)
                        syntax = head + f",%3.{element},{modifier}{shift}"
                        table.add(name, "sve", bits, syntax + "]", ops, fields)
                        if not scaled:
                            table.add(name, "sve", bits, syntax + " %4]",
                                      (*ops, fixed(0)), fields)
                    if wide:
                        bits = word | (1 << 13) | (scaled << 21)
                        syntax = head + ",%3.d"
                        table.add(name, "sve", bits, syntax + (",lsl" + shift if scaled else "") + "]",
                                  ops, fields)
                        if not scaled:
                            table.add(name, "sve", bits, syntax + ",lsl %4]",
                                      (*ops, fixed(0)), fields)
                vector_base = 0xE440A000 | (msize << 23) | ((not wide) << 21)
                vg = f"{target},%1,[%2.{element}"
                table.add(name, "sve", vector_base, vg + "]", (transfer, PG, Z), fields[:3])
                table.add(name, "sve", vector_base, vg + ",%3]",
                          (transfer, PG, Z, unsigned(5, 1 << msize)), fields)



def indexed_float(table):
    for view, word, width, index_width in (
        ("h", 0x64200000, 3, 3), ("s", 0x64A00000, 3, 2), ("d", 0x64E00000, 4, 1),
    ):
        for name, operation in (("fmla", 0), ("fmls", 1 << 10), ("fmul", 1 << 13)):
            fields = [(0, 0, 5), (1, 5, 5), (2, 16, width), (3, 16 + width, 5 - width)]
            if view == "h":
                fields.append((3, 22, 1, 2))
            table.add(name, SVE, word | operation,
                      f"%0.{view},%1.{view},%2.{view}[%3]",
                      (Z, Z, register("z", (1 << width) - 1), Operand("lane", 0, (1 << index_width) - 1)),
                      fields)


def dot_and_matrix(table):
    for name, op in (("sdot", 0), ("udot", 1 << 10)):
        for size, (dest, source) in enumerate((("s", "b"), ("d", "h")), 2):
            table.add(name, SVE, 0x44000000 | (size << 22) | op,
                      f"%0.{dest},%1.{source},%2.{source}", (Z, Z, Z),
                      ((0, 0, 5), (1, 5, 5), (2, 16, 5)))
    for name, word, dest, source, gate in (
        ("usdot", 0x44807800, "s", "b", "sve&i8mm"),
        ("smmla", 0x45009800, "s", "b", "sve&i8mm"),
        ("usmmla", 0x45809800, "s", "b", "sve&i8mm"),
        ("ummla", 0x45C09800, "s", "b", "sve&i8mm"),
        ("bfdot", 0x64608000, "s", "h", "sve&bf16|sme&bf16"),
        ("bfmmla", 0x6460E400, "s", "h", "sve&bf16"),
    ):
        table.add(name, gate, word, f"%0.{dest},%1.{source},%2.{source}", (Z, Z, Z),
                  ((0, 0, 5), (1, 5, 5), (2, 16, 5)))


def sve2_widening_multiply(table):
    for base, word, sizes in (
        ("smull", 0x45007000, "hsd"), ("umull", 0x45007800, "hsd"),
        ("sqdmull", 0x45006000, "hsd"), ("smlal", 0x44004000, "hsd"),
        ("umlal", 0x44004800, "hsd"), ("smlsl", 0x44005000, "hsd"),
        ("umlsl", 0x44005800, "hsd"), ("sqdmlal", 0x44006000, "hsd"),
        ("sqdmlsl", 0x44006800, "hsd"), ("pmull", 0x45006800, "hd"),
    ):
        for dest in sizes:
            size = VIEWS.index(dest)
            source = VIEWS[size - 1]
            for top, half in enumerate("bt"):
                table.add(base + half, SVE2, word | (size << 22) | (top << 10),
                          f"%0.{dest},%1.{source},%2.{source}", (Z, Z, Z),
                          ((0, 0, 5), (1, 5, 5), (2, 16, 5)))


def predicate_iteration(table):
    table.add("pfirst", SVE, 0x2558C000, "%0.b,%1,%0.b", (P, P),
              ((0, 0, 4), (1, 5, 4)))
    for size, view in enumerate(VIEWS):
        table.add("pnext", SVE, 0x2519C400 | (size << 22), f"%0.{view},%1,%0.{view}",
                  (P, P), ((0, 0, 4), (1, 5, 4)))
        table.add("rev", SVE, 0x05344000 | (size << 22), f"%0.{view},%1.{view}",
                  (P, P), ((0, 0, 4), (1, 5, 4)))
    for name, word in (
        ("brka", 0x25104000), ("brkas", 0x25504000),
        ("brkb", 0x25904000), ("brkbs", 0x25D04000),
    ):
        table.add(name, SVE, word, "%0.b,%1/z,%2.b", (P, P, P),
                  ((0, 0, 4), (1, 10, 4), (2, 5, 4)))


def scalable_prefetch(table):
    prefetch = Operand("prf", 0, 15)
    for size, digit in enumerate("bhwd"):
        name = "prf" + digit
        ops = (prefetch, PG, SP)
        fields = ((0, 0, 4), (1, 10, 3), (2, 5, 5))
        word = 0x85C00000 | (size << 13)
        table.add(name, "sve", word, "%0,%1,[%2]", ops, fields)
        table.add(name, "sve", word, "%0,%1,[%2,%3,mul vl]", (*ops, signed(6)),
                  (*fields, (3, 16, 6)))
        shift = f",lsl #{size}" if size else ""
        table.add(name, "sve", 0x8400C000 | (size << 23),
                  "%0,%1,[%2,%3" + shift + "]", (*ops, INDEX), (*fields, (3, 16, 5)))


def floating_complex(table):
    for size, view in enumerate(VIEWS[1:], 1):
        word = 0x64008000 | (size << 22)
        table.add("fcadd", SVE, word, f"%0.{view},%1/m,%0.{view},%2.{view},%3",
                  (Z, PG, Z, Operand("imm", 90, 270, 180, 90)),
                  ((0, 0, 5), (1, 10, 3), (2, 5, 5), (3, 16, 1)))
        table.add("fcmla", SVE, 0x64000000 | (size << 22),
                  f"%0.{view},%1/m,%2.{view},%3.{view},%4",
                  (Z, PG, Z, Z, unsigned(2, 90)),
                  ((0, 0, 5), (1, 10, 3), (2, 5, 5), (3, 16, 5), (4, 13, 2)))


def scalable_indices(table):
    for size, element in enumerate(VIEWS):
        reg = X if element == "d" else W
        for first_is_register in (False, True):
            for step_is_register in (False, True):
                word = 0x04204000 | (size << 22)
                word |= (first_is_register << 10) | (step_is_register << 11)
                first = reg if first_is_register else signed(5)
                step = reg if step_is_register else signed(5)
                table.add("index", SVE, word, f"%0.{element},%1,%2", (Z, first, step),
                          ((0, 0, 5), (1, 5, 5), (2, 16, 5)))
    for element, mode, base in (
        ("d", "sxtw", 0x0420A000), ("d", "uxtw", 0x0460A000),
        ("s", "lsl", 0x04A0A000), ("d", "lsl", 0x04E0A000),
    ):
        operands = (Z, Z, Z)
        fields = ((0, 0, 5), (1, 5, 5), (2, 16, 5))
        head = f"%0.{element},[%1.{element},%2.{element}"
        table.add("adr", "sve", base, head + ("," + mode if mode != "lsl" else "") + "]",
                  operands, fields)
        table.add("adr", "sve", base, head + "," + mode + " %3]",
                  (*operands, unsigned(2)), (*fields, (3, 10, 2)))


def count_patterns(table, name, gate, word, syntax, operands, ties=()):
    """Encode an optional pattern and a four-bit multiplier minus one."""
    fields = ((0, 0, 5),)
    table.add(name, gate, word | (31 << 5), syntax, operands, fields, ties)
    pattern = len(operands)
    syntax += f",%{pattern}"
    operands = (*operands, PATTERN)
    fields = (*fields, (pattern, 5, 5))
    table.add(name, gate, word, syntax, operands, fields, ties)
    multiplier = len(operands)
    table.add(name, gate, word, syntax + f",mul %{multiplier}",
              (*operands, Operand("imm", 1, 16, 1, 1)),
              (*fields, (multiplier, 16, 4)), ties)


def scalable_counts(table):
    # Vector-length count groups share size, pattern and multiplier. Scalar
    # saturation selects W or X independently of the element size.
    for size, (element, suffix) in enumerate(zip(VIEWS, "bhwd")):
        for down, action in enumerate(("inc", "dec")):
            sized = size << 22
            if size:
                count_patterns(table, action + suffix, SVE, 0x0430C000 | sized | (down << 10),
                               f"%0.{element}", (Z,))
            for unsigned_result, sign in enumerate("su"):
                name = sign + "q" + action + suffix
                selector = (unsigned_result << 10) | (down << 11)
                scalar = 0x0420F000 | sized | selector
                count_patterns(table, name, SVE, scalar | (1 << 20), "%0", (X,))
                if unsigned_result:
                    count_patterns(table, name, SVE, scalar, "%0", (W,))
                else:
                    count_patterns(table, name, SVE, scalar, "%0,%1", (X, W), ((0, 1),))
                if size:
                    count_patterns(table, name, SVE, 0x0420C000 | sized | selector,
                                   f"%0.{element}", (Z,))

    # The predicate population-count class has independent D, U and scalar
    # register selector bits. Vector forms also accept an untyped predicate.
    for size, view in enumerate(VIEWS):
        for down, action in enumerate(("incp", "decp")):
            for prefix, operation in (("", 4), ("sq", 0), ("uq", 1)):
                word = 0x25288000 | (size << 22) | (operation << 16) | (down << (17 if prefix else 16))
                name = prefix + action
                fields = ((0, 0, 5), (1, 5, 4))
                scalar = word | (1 << 11)
                table.add(name, SVE, scalar | ((1 << 10) if prefix else 0), f"%0,%1.{view}", (X, P), fields)
                if prefix == "uq":
                    table.add(name, SVE, scalar, f"%0,%1.{view}", (W, P), fields)
                if prefix == "sq":
                    table.add(name, SVE, scalar, f"%0,%1.{view},%2",
                              (X, P, W), fields, ((0, 2),))
                if size:
                    for pred in (f"%1.{view}", "%1"):
                        table.add(name, SVE, word, f"%0.{view},{pred}", (Z, P), fields)


def active_elements(table):
    # LAST and CLAST use the same source and governing-predicate positions.
    # CLAST's first source is tied to the destination.
    for size, view in enumerate(VIEWS):
        sized = size << 22
        gpr = X if size == 3 else W
        scalar = register(view)
        fields = ((0, 0, 5), (1, 10, 3), (2, 5, 5))
        for variant, letter in enumerate("ab"):
            after = variant << 16
            for word, dest in ((0x0520A000, gpr), (0x05228000, scalar)):
                table.add("last" + letter, SVE, word | sized | after,
                          f"%0,%1,%2.{view}", (dest, PG, Z), fields)
            for word, dest, syntax in (
                (0x0530A000, gpr, "%0"), (0x052A8000, scalar, "%0"), (0x05288000, Z, f"%0.{view}"),
            ):
                table.add("clast" + letter, SVE, word | sized | after,
                          f"{syntax},%1,{syntax},%2.{view}", (dest, PG, Z), fields)
        for word, source in ((0x05243800, gpr), (0x05343800, scalar)):
            table.add("insr", SVE, word | sized, f"%0.{view},%1", (Z, source),
                      ((0, 0, 5), (1, 5, 5)))


def replicated_signed_loads(table):
    # Signed scalar replication uses the complemented memory and result sizes.
    for memory_size, suffix in enumerate("bhw"):
        for size in range(memory_size + 1, 4):
            view = VIEWS[size]
            word = 0x84400000 | ((3 - memory_size) << 23) | ((7 - size) << 13)
            fields = ((0, 0, 5), (1, 10, 3), (2, 5, 5))
            for reg, target in ((Z, f"%0.{view}"), (vector_list(view, 1), "%0")):
                operands = (reg, PG, SP)
                head = f"{target},%1/z,[%2"
                table.add("ld1rs" + suffix, SVE, word, head + "]", operands, fields)
                table.add("ld1rs" + suffix, SVE, word, head + ",%3]",
                          (*operands, unsigned(6, 1 << memory_size)), (*fields, (3, 16, 6)))


def vector_prefetch(table):
    prefetch = Operand("prf", 0, 15)
    fields = ((0, 0, 4), (1, 10, 3), (2, 5, 5))
    for size, suffix in enumerate("bhwd"):
        name = "prf" + suffix
        for view, bits in (("s", 0x84000000), ("d", 0xC4000000)):
            base = bits | (size << 23) | 0xE000
            table.add(name, "sve", base, f"%0,%1,[%2.{view}]", (prefetch, PG, Z), fields)
            table.add(name, "sve", base, f"%0,%1,[%2.{view},%3]",
                      (prefetch, PG, Z, unsigned(5, 1 << size)), (*fields, (3, 16, 5)))
            for ext, modifier in enumerate(("uxtw", "sxtw")):
                word = bits | (1 << 21) | (ext << 22) | (size << 13)
                syntax = f"%0,%1,[%2,%3.{view},{modifier}"
                word_fields = (*fields, (3, 16, 5))
                operands = (prefetch, PG, SP, Z)
                table.add(name, "sve", word, syntax + (f" #{size}" if size else "") + "]",
                          operands, word_fields)
                if not size:
                    table.add(name, "sve", word, syntax + " %4]",
                              (*operands, fixed(0)), word_fields)
        word = 0xC4608000 | (size << 13)
        shift = f",lsl #{size}" if size else ""
        table.add(name, "sve", word, "%0,%1,[%2,%3.d" + shift + "]",
                  (prefetch, PG, SP, Z), (*fields, (3, 16, 5)))
        if not size:
            table.add(name, "sve", 0x8400C000, "%0,%1,[%2,%3,lsl %4]",
                      (prefetch, PG, SP, INDEX, fixed(0)), (*fields, (3, 16, 5)))


def scalable_control(table):
    table.add("setffr", "sve", 0x252C9000)
    table.add("wrffr", "sve", 0x25289000, "%0.b", (P,), ((0, 5, 4),))
    table.add("rdffr", "sve", 0x2519F000, "%0.b", (P,), ((0, 0, 4),))
    for name, flags in (("rdffr", 0), ("rdffrs", 1)):
        table.add(name, "sve", 0x2518F000 | (flags << 22), "%0.b,%1/z", (P, P),
                  ((0, 0, 4), (1, 5, 4)))

    for name, word in (("brka", 0x25104000), ("brkb", 0x25904000)):
        table.add(name, SVE, word | 0x10, "%0.b,%1/m,%2.b", (P, P, P),
                  ((0, 0, 4), (1, 10, 4), (2, 5, 4)))
    for mnemonic, bits in (("brkpa", 0), ("brkpb", 1 << 4)):
        for flags in (False, True):
            table.add(mnemonic + ("s" if flags else ""), SVE, 0x2500C000 | bits | (flags << 22),
                      "%0.b,%1/z,%2.b,%3.b", (P, P, P, P),
                      ((0, 0, 4), (1, 10, 4), (2, 5, 4), (3, 16, 4)))
    for flags in (False, True):
        table.add("brkns" if flags else "brkn", SVE, 0x25184000 | (flags << 22),
                  "%0.b,%1/z,%2.b,%0.b", (P, P, P), ((0, 0, 4), (1, 10, 4), (2, 5, 4)))
    for name, word in (
        ("eor", 0x25004200), ("orr", 0x25804000), ("orn", 0x25804010),
        ("nor", 0x25804200), ("nand", 0x25804210),
    ):
        table.add(name + "s", SVE, word | (1 << 22), "%0.b,%1/z,%2.b,%3.b", (P, P, P, P),
                  ((0, 0, 4), (1, 10, 4), (2, 5, 4), (3, 16, 4)))
    for name, word, predication in (
        ("mov", 0x25004000, "z"), ("movs", 0x25404000, "z"),
        ("mov", 0x25004210, "m"), ("not", 0x25004200, "z"), ("nots", 0x25404200, "z"),
    ):
        # MOV uses an AND or SEL with the source repeated. NOT uses EOR
        # with the governing predicate as the other source.
        fields = ((0, 0, 4), (1, 10, 4), (2, 5, 4),
                  (0 if predication == "m" else 1 if name.startswith("not") else 2, 16, 4))
        table.add(name, SVE, word, f"%0.b,%1/{predication},%2.b", (P, P, P), fields)
    table.add("sel", SVE, 0x25004210, "%0.b,%1,%2.b,%3.b", (P, P, P, P),
              ((0, 0, 4), (1, 10, 4), (2, 5, 4), (3, 16, 4)))


def scalable_data_motion(table):
    for size, view in enumerate(VIEWS):
        sized = size << 22
        tied = f"%0.{view},%1,%0.{view},%2.{view}"
        table.add("splice", SVE, 0x052C8000 | sized, tied, (Z, PG, Z),
                  ((0, 0, 5), (1, 10, 3), (2, 5, 5)))
        table.add("tbl", SVE, 0x05203000 | sized, f"%0.{view},%1,%2.{view}",
                  (Z, vector_list(view, 1), Z), ((0, 0, 5), (1, 5, 5), (2, 16, 5)))
        table.add("mov", SVE, 0x05202000 | (1 << (16 + size)), f"%0.{view},%1",
                  (Z, register(view)), ((0, 0, 5), (1, 5, 5)))
        for name, bits, smallest in (
            ("revb", 0x05248000, 1), ("revh", 0x05258000, 2),
            ("revw", 0x05268000, 3), ("rbit", 0x05278000, 0),
        ):
            if size >= smallest:
                table.add(name, SVE, bits | sized, f"%0.{view},%1/m,%2.{view}", (Z, PG, Z),
                          ((0, 0, 5), (1, 10, 3), (2, 5, 5)))
        if size >= 2:
            table.add("compact", "sve|sme2p2", 0x05218000 | sized,
                      f"%0.{view},%1,%2.{view}", (Z, PG, Z),
                      ((0, 0, 5), (1, 10, 3), (2, 5, 5)))
    for name in ("dup", "mov"):
        table.add(name, SVE, 0x05302000, "%0.q,%1.q[%2]", (Z, Z, Operand("lane", 0, 3)),
                  ((0, 0, 5), (1, 5, 5), (2, 22, 2)))
    table.add("mov", SVE, 0x05302000, "%0.q,%1", (Z, register("q")),
              ((0, 0, 5), (1, 5, 5)))


def scalable_mac_and_special_float(table):
    for name, op in (("mla", 2), ("mls", 3), ("mad", 6), ("msb", 7)):
        for size, view in enumerate(VIEWS):
            table.add(name, SVE, 0x04000000 | (size << 22) | (op << 13),
                      f"%0.{view},%1/m,%2.{view},%3.{view}", (Z, PG, Z, Z),
                      ((0, 0, 5), (1, 10, 3), (2, 16 if op >= 6 else 5, 5),
                       (3, 5 if op >= 6 else 16, 5)))
    for size, view in enumerate(VIEWS[1:], 1):
        sized = size << 22
        scalar = register(view)
        table.add("fadda", SVE, 0x65182000 | sized, f"%0,%1,%0,%2.{view}",
                  (scalar, PG, Z), ((0, 0, 5), (1, 10, 3), (2, 5, 5)))
        table.add("ftmad", "sve", 0x65108000 | sized, f"%0.{view},%0.{view},%1.{view},%2",
                  (Z, Z, unsigned(3)), ((0, 0, 5), (1, 5, 5), (2, 16, 3)))
        table.add("frecpx", SVE, 0x650CA000 | sized, f"%0.{view},%1/m,%2.{view}",
                  (Z, PG, Z), ((0, 0, 5), (1, 10, 3), (2, 5, 5)))
        table.add("fexpa", "sve|ssve-fexpa", 0x0420B800 | sized, f"%0.{view},%1.{view}",
                  (Z, Z), ((0, 0, 5), (1, 5, 5)))
        for mnemonic in ("fcpy", "fmov"):
            table.add(mnemonic, SVE, 0x0510C000 | sized, f"%0.{view},%1/m,%2",
                      (Z, P, Operand("fp8", 0, 255)), ((0, 0, 5), (1, 16, 4), (2, 5, 8)))
        table.add("fmov", SVE, 0x05104000 | sized, f"%0.{view},%1/m,%2",
                  (Z, P, Operand("fpzero", 0, 0)), ((0, 0, 5), (1, 16, 4)))
    straight_z(table, "ftssel", "sve", 0x0420B000, "hsd")


def scalable2_predicated_arithmetic(table):
    # Predicated integer arithmetic class: the operation occupies bits 20:16.
    for offset, name in enumerate((
        "srshl", "urshl", "srshlr", "urshlr", "sqshl", "uqshl", "sqrshl", "uqrshl",
        "sqshlr", "uqshlr", "sqrshlr", "uqrshlr",
    ), 2):
        operation = offset + 2 if offset >= 4 else offset
        predicated_z(table, name, SVE2, 0x44008000 | (operation << 16))
    for operation, name in enumerate((
        "shadd", "uhadd", "shsub", "uhsub", "srhadd", "urhadd", "shsubr", "uhsubr",
    )):
        predicated_z(table, name, SVE2, 0x44108000 | (operation << 16))
    for name, operation in (
        ("faddp", 0), ("fmaxnmp", 4), ("fminnmp", 5), ("fmaxp", 6), ("fminp", 7),
    ):
        predicated_z(table, name, SVE2, 0x64108000 | (operation << 16), "hsd")
    for size, view in enumerate(VIEWS):
        for operation, name in enumerate(("sqabs", "sqneg")):
            table.add(name, SVE2, 0x4408A000 | (operation << 16) | (size << 22),
                      f"%0.{view},%1/m,%2.{view}", (Z, PG, Z),
                      ((0, 0, 5), (1, 10, 3), (2, 5, 5)))


def shift_immediate(size, shift, *, left):
    """The tsize field contains a one-hot size above the shift amount."""
    bits = 8 << size
    width = 3 + size
    marker = 1 << (shift + width if width < 5 else 22 + width - 5)
    value = unsigned(width) if left else Operand("imm", 1, bits, -1, bits)
    fields = ((shift, min(width, 5), 0),)
    if width > 5:
        fields += ((22, width - 5, 5),)
    return marker, value, fields


def scalable2_shift_immediates(table):
    for size, view in enumerate(VIEWS):
        for name, operation, left in (
            ("srshr", 12, False), ("urshr", 13, False), ("sqshl", 6, True),
            ("uqshl", 7, True), ("sqshlu", 15, True),
        ):
            marker, amount, slices = shift_immediate(size, 5, left=left)
            table.add(name, SVE2, 0x04008000 | (operation << 16) | marker,
                      f"%0.{view},%1/m,%0.{view},%2", (Z, PG, amount),
                      ((0, 0, 5), (1, 10, 3), *((2, *field) for field in slices)))
        for operation, (name, left) in enumerate((
            ("ssra", False), ("usra", False), ("srsra", False), ("ursra", False),
            ("sri", False), ("sli", True),
        )):
            marker, amount, slices = shift_immediate(size, 16, left=left)
            table.add(name, SVE2, 0x4500E000 | (operation << 10) | marker,
                      f"%0.{view},%1.{view},%2", (Z, Z, amount),
                      ((0, 0, 5), (1, 5, 5), *((2, *field) for field in slices)))

    for size, (narrow, wide) in enumerate(zip(VIEWS, VIEWS[1:])):
        marker, amount, slices = shift_immediate(size, 16, left=False)
        for operation, name in enumerate((
            "sqshrun", "sqrshrun", "sqshrn", "sqrshrn", "uqshrn", "uqrshrn",
        )):
            bases = (0x45200000, 0x45200800, 0x45202000, 0x45202800, 0x45203000, 0x45203800)
            for top, suffix in enumerate("bt"):
                table.add(name + suffix, SVE2, bases[operation] | marker | (top << 10),
                          f"%0.{narrow},%1.{wide},%2", (Z, Z, amount),
                          ((0, 0, 5), (1, 5, 5), *((2, *field) for field in slices)))
        marker, amount, slices = shift_immediate(size, 16, left=True)
        for sign, unsigned_form in enumerate("su"):
            for top, suffix in enumerate("bt"):
                table.add(unsigned_form + "shll" + suffix, SVE2,
                          0x4500A000 | marker | (sign << 11) | (top << 10),
                          f"%0.{wide},%1.{narrow},%2", (Z, Z, amount),
                          ((0, 0, 5), (1, 5, 5), *((2, *field) for field in slices)))


def scalable2_vector_base(table):
    # Non-temporal vector-base indexing uses the scalar zero register for
    # omitted offsets, with a distinct opcode for each address element width.
    for size, suffix in enumerate("bhwd"):
        for wide, element in enumerate("sd"):
            if size > wide + 2:
                continue
            for store in (False, True):
                for signed_result in ((False, True) if not store and size < wide + 2 else (False,)):
                    if store:
                        base = 0xE4002000 | ((not wide) << 22)
                    else:
                        base = 0xC4008000 if wide else 0x84008000
                        base |= (0x4000 if wide else 0x2000) if not signed_result else 0
                    base |= size << 23
                    name = ("stnt1" if store else "ldnt1") + ("s" if signed_result else "") + suffix
                    predicate = "%1" if store else "%1/z"
                    fields = ((0, 0, 5), (1, 10, 3), (2, 5, 5))
                    for operand, target in ((Z, f"%0.{element}"), (vector_list(element, 1), "%0")):
                        text = f"{target},{predicate},[%2.{element}"
                        operands = (operand, PG, Z)
                        table.add(name, SVE2, base | (31 << 16), text + "]", operands, fields)
                        table.add(name, SVE2, base, text + ",%3]", (*operands, X), (*fields, (3, 16, 5)))


def scalable2_while(table):
    for size, view in enumerate(VIEWS):
        for op, name in enumerate(("whilege", "whilegt", "whilehs", "whilehi")):
            condition = ((op >> 1) << 11) | ((op & 1) << 4)
            for sf, reg in enumerate((W, X)):
                table.add(name, SVE2, 0x25200000 | (size << 22) | condition | (sf << 12),
                          f"%0.{view},%1,%2", (P, reg, reg),
                          ((0, 0, 4), (1, 5, 5), (2, 16, 5)))
        for operation, name in enumerate(("whilewr", "whilerw")):
            table.add(name, SVE2, 0x25203000 | (size << 22) | (operation << 4),
                      f"%0.{view},%1,%2", (P, X, X), ((0, 0, 4), (1, 5, 5), (2, 16, 5)))


def scalable2_absolute_difference(table):
    for unsigned_result, prefix in enumerate("su"):
        straight_z(table, prefix + "aba", SVE2, 0x4500F800 | (unsigned_result << 10))
        for esize, wide in enumerate(VIEWS[1:], 1):
            narrow = VIEWS[esize - 1]
            for top, suffix in enumerate("bt"):
                code = (esize << 22) | (unsigned_result << 11) | (top << 10)
                for stem, base in (("abdl", 0x45003000), ("abal", 0x4500C000)):
                    table.add(prefix + stem + suffix, SVE2, base | code,
                              f"%0.{wide},%1.{narrow},%2.{narrow}", (Z, Z, Z),
                              ((0, 0, 5), (1, 5, 5), (2, 16, 5)))
            table.add(prefix + "adalp", SVE2, 0x4404A000 | (esize << 22) | (unsigned_result << 16),
                      f"%0.{wide},%1/m,%2.{narrow}", (Z, PG, Z),
                      ((0, 0, 5), (1, 10, 3), (2, 5, 5)))


def scalable_conversions(table):
    # Width changes use the conversion opcode to identify both element sizes.
    # Integer conversions share the U bit for the unsigned counterpart.
    conversions = {
        "fcvt": (
            ("hs", 0x6588A000), ("sh", 0x6589A000), ("hd", 0x65C8A000),
            ("dh", 0x65C9A000), ("sd", 0x65CAA000), ("ds", 0x65CBA000),
        ),
        "fcvtzs": (
            ("hh", 0x655AA000), ("sh", 0x655CA000), ("dh", 0x655EA000),
            ("ss", 0x659CA000), ("ds", 0x65DCA000), ("sd", 0x65D8A000), ("dd", 0x65DEA000),
        ),
        "scvtf": (
            ("hh", 0x6552A000), ("hs", 0x6554A000), ("ss", 0x6594A000),
            ("ds", 0x65D0A000), ("hd", 0x6556A000), ("sd", 0x65D4A000), ("dd", 0x65D6A000),
        ),
    }
    for name, widths in conversions.items():
        unsigned_name = {"fcvtzs": "fcvtzu", "scvtf": "ucvtf"}.get(name)
        for (dest, source), word in widths:
            syntax = f"%0.{dest},%1/m,%2.{source}"
            fields = ((0, 0, 5), (1, 10, 3), (2, 5, 5))
            table.add(name, SVE, word, syntax, (Z, PG, Z), fields)
            if unsigned_name:
                table.add(unsigned_name, SVE, word | (1 << 16), syntax, (Z, PG, Z), fields)


def scalable_wide_elements(table):
    for op, name in ((0, "asr"), (1, "lsr"), (3, "lsl")):
        for size, view in enumerate(VIEWS[:-1]):
            table.add(name, "sve", 0x04208000 | (size << 22) | (op << 10),
                      f"%0.{view},%1.{view},%2.d", (Z, Z, Z),
                      ((0, 0, 5), (1, 5, 5), (2, 16, 5)))
            table.add(name, SVE, 0x04188000 | (size << 22) | (op << 16),
                      f"%0.{view},%1/m,%0.{view},%2.d", (Z, PG, Z),
                      ((0, 0, 5), (1, 10, 3), (2, 5, 5)))
    for sign, stem in enumerate(("sunpk", "uunpk")):
        for high, half in enumerate(("lo", "hi")):
            for size, (dst, src) in enumerate(zip(VIEWS[1:], VIEWS), 1):
                word = 0x05303800 | (size << 22) | (sign << 17) | (high << 16)
                table.add(stem + half, SVE, word, f"%0.{dst},%1.{src}", (Z, Z),
                          ((0, 0, 5), (1, 5, 5)))
    for high, suffix in enumerate(("lo", "hi")):
        table.add("punpk" + suffix, SVE, 0x05304000 | (high << 16), "%0.h,%1.b",
                  (P, P), ((0, 0, 4), (1, 5, 4)))


def scalable_limits(table):
    for size, view in enumerate(VIEWS):
        for operation, name in enumerate((
            "sqadd", "uqadd", "sqsub", "uqsub", "smax", "umax", "smin", "umin",
        ), 4):
            if operation < 8:
                kind = "ubyte" if operation % 2 else "sbyte"
                imm, width = Operand(f"{kind}{8 << size}", 0, 511), 9
            else:
                imm, width = (unsigned(8) if operation % 2 else signed(8)), 8
            table.add(name, SVE, 0x2520C000 | (size << 22) | (operation << 16),
                      f"%0.{view},%0.{view},%1", (Z, imm), ((0, 0, 5), (1, 5, width)))
    for sf, reg in enumerate((W, X)):
        for negate, name in enumerate(("ctermeq", "ctermne")):
            table.add(name, "sve", 0x25A02000 | (sf << 22) | (negate << 4), "%0,%1", (reg, reg),
                      ((0, 5, 5), (1, 16, 5)))


def indexed_dot(table):
    for unsigned_product, name in enumerate(("sdot", "udot")):
        for wide, (result, element) in enumerate((("s", "b"), ("d", "h"))):
            width = 3 + wide
            table.add(name, SVE, 0x44A00000 | (wide << 22) | (unsigned_product << 10),
                      f"%0.{result},%1.{element},%2.{element}[%3]",
                      (Z, Z, register("z", (1 << width) - 1), Operand("lane", 0, (1 << (5 - width)) - 1)),
                      ((0, 0, 5), (1, 5, 5), (2, 16, width), (3, 16 + width, 5 - width)))


def wide_compare(table):
    # Narrow-versus-64-bit compare has its own comparison selector and
    # keeps both source registers in order, including LT and LE.
    for size, element in enumerate(VIEWS[:-1]):
        for name, group, low in (
            ("cmpeq", 1, 0), ("cmpne", 1, 1),
            ("cmpge", 2, 0), ("cmpgt", 2, 1), ("cmplt", 3, 0), ("cmple", 3, 1),
            ("cmphs", 6, 0), ("cmphi", 6, 1), ("cmplo", 7, 0), ("cmpls", 7, 1),
        ):
            word = 0x24000000 | (size << 22) | (group << 13) | (low << 4)
            table.add(name, "sve", word, f"%0.{element},%1/z,%2.{element},%3.d",
                      (P, PG, Z, Z), ((0, 0, 4), (1, 10, 3), (2, 5, 5), (3, 16, 5)))


def complex_multiply(table):
    rotations = unsigned(2, 90)
    for name, opcode, gate in (
        ("cmla", 0x44002000, SVE2), ("sqrdcmlah", 0x44003000, SVE2),
    ):
        for size, element in enumerate(VIEWS):
            table.add(name, gate, opcode | (size << 22),
                      f"%0.{element},%1.{element},%2.{element},%3", (Z, Z, Z, rotations),
                      ((0, 0, 5), (1, 5, 5), (2, 16, 5), (3, 10, 2)))
    for wide, (dest, source) in enumerate((("s", "b"), ("d", "h"))):
        table.add("cdot", SVE2, 0x44801000 | (wide << 22),
                  f"%0.{dest},%1.{source},%2.{source},%3", (Z, Z, Z, rotations),
                  ((0, 0, 5), (1, 5, 5), (2, 16, 5), (3, 10, 2)))
    for name, opcode, gate, src, dst in (
        ("fcmla", 0x64A01000, "sve", "hs", "hs"),
        ("cmla", 0x44A06000, SVE2, "hs", "hs"),
        ("sqrdcmlah", 0x44A07000, SVE2, "hs", "hs"),
        ("cdot", 0x44A04000, SVE2, "bh", "sd"),
    ):
        for wide, (dview, sview) in enumerate(zip(dst, src)):
            width = 3 + wide
            table.add(name, gate, opcode | (wide << 22), f"%0.{dview},%1.{sview},%2.{sview}[%3],%4",
                      (Z, Z, register("z", (1 << width) - 1), Operand("lane", 0, (1 << (5 - width)) - 1), rotations),
                      ((0, 0, 5), (1, 5, 5), (2, 16, width), (3, 16 + width, 5 - width), (4, 10, 2)))
    for size, view in enumerate(VIEWS):
        table.add("sqcadd", SVE2, 0x4501D800 | (size << 22),
                  f"%0.{view},%0.{view},%1.{view},%2", (Z, Z, Operand("imm", 90, 270, 180, 90)),
                  ((0, 0, 5), (1, 5, 5), (2, 10, 1)))


def scalable2_narrow_and_carry(table):
    for size, (narrow, wide) in enumerate(zip(VIEWS, VIEWS[1:])):
        marker, _, _ = shift_immediate(size, 16, left=False)
        for name, opcode in (("sqxtn", 0x45204000), ("uqxtn", 0x45204800), ("sqxtun", 0x45205000)):
            for top, suffix in enumerate("bt"):
                table.add(name + suffix, SVE2, opcode | marker | (top << 10), f"%0.{narrow},%1.{wide}",
                          (Z, Z), ((0, 0, 5), (1, 5, 5)))
    for subtract, stem in enumerate(("adcl", "sbcl")):
        for top, suffix in enumerate("bt"):
            for wide, view in enumerate("sd"):
                table.add(stem + suffix, SVE2, 0x4500D000 | (subtract << 23) | (top << 10) | (wide << 22),
                          f"%0.{view},%1.{view},%2.{view}", (Z, Z, Z),
                          ((0, 0, 5), (1, 5, 5), (2, 16, 5)))
    for size, view in enumerate(VIEWS):
        marker, shift, slices = shift_immediate(size, 16, left=False)
        table.add("xar", SVE2, 0x04203400 | marker, f"%0.{view},%0.{view},%1.{view},%2",
                  (Z, Z, shift), ((0, 0, 5), (1, 5, 5), *((2, *field) for field in slices)))


def indexed_integer_products(table):
    for name, opcode in (
        ("mla", 0x0800), ("mls", 0x0C00), ("mul", 0xF800),
        ("sqdmulh", 0xF000), ("sqrdmulh", 0xF400),
        ("sqrdmlah", 0x1000), ("sqrdmlsh", 0x1400),
    ):
        for size, view in enumerate("hsd"):
            width = 4 if view == "d" else 3
            lane_bits = 3 - size
            word = 0x44200000 | (0 if size == 0 else 1 << 23) | ((size == 2) << 22) | opcode
            fields = [(0, 0, 5), (1, 5, 5), (2, 16, width), (3, 16 + width, 5 - width)]
            if not size:
                fields.append((3, 22, 1, 2))
            table.add(name, SVE2, word, f"%0.{view},%1.{view},%2.{view}[%3]",
                      (Z, Z, register("z", (1 << width) - 1), Operand("lane", 0, (1 << lane_bits) - 1)),
                      fields)
    for subtract, name in enumerate(("sqrdmlah", "sqrdmlsh")):
        straight_z(table, name, SVE2, 0x44007000 | (subtract << 10))


def indexed_long_products(table):
    # The low lane bit sits beside the top/bottom selector. The remaining
    # lane bits share the third register field with the narrowed register.
    for name, operation, floating in (
        ("smlal", 8, False), ("smlsl", 10, False),
        ("umlal", 9, False), ("umlsl", 11, False),
        ("smull", 12, False), ("umull", 13, False), ("sqdmull", 14, False),
        ("sqdmlal", 2, False), ("sqdmlsl", 3, False),
        ("fmlal", 4, True), ("fmlsl", 6, True),
    ):
        for wide, (dest, src) in enumerate((("s", "h"), ("d", "s"))):
            if floating and wide:
                continue
            width = 3 + wide
            for top, suffix in enumerate("bt"):
                word = (0x64A00000 if floating else 0x44A00000) | (wide << 22) | (operation << 12) | (top << 10)
                table.add(name + suffix, SVE2, word, f"%0.{dest},%1.{src},%2.{src}[%3]",
                          (Z, Z, register("z", (1 << width) - 1), Operand("lane", 0, (1 << (3 - wide)) - 1)),
                          ((0, 0, 5), (1, 5, 5), (2, 16, width), (3, 16 + width, 5 - width, 1), (3, 11, 1)))
    for subtract, stem in enumerate(("fmlal", "fmlsl")):
        for top, suffix in enumerate("bt"):
            table.add(stem + suffix, SVE2, 0x64A08000 | (subtract << 13) | (top << 10),
                      "%0.s,%1.h,%2.h", (Z, Z, Z),
                      ((0, 0, 5), (1, 5, 5), (2, 16, 5)))

    for size, (dest, source) in enumerate(zip(VIEWS[1:], VIEWS), 1):
        for name, opcode in (
            ("saddlbt", 0x45008000), ("ssublbt", 0x45008800), ("ssubltb", 0x45008C00),
            ("sqdmlalbt", 0x44000800), ("sqdmlslbt", 0x44000C00),
        ):
            table.add(name, SVE2, opcode | (size << 22), f"%0.{dest},%1.{source},%2.{source}",
                      (Z, Z, Z), ((0, 0, 5), (1, 5, 5), (2, 16, 5)))


def scalable2_permute_and_match(table):
    straight_z(table, "eorbt", SVE2, 0x45009000)
    straight_z(table, "eortb", SVE2, 0x45009400)
    straight_z(table, "tbx", SVE2, 0x05202C00)
    straight_z(table, "pmul", SVE2, 0x04206400, "b")
    straight_z(table, "histseg", "sve2", 0x4520A000, "b")
    for size, view in enumerate(VIEWS):
        word = 0x05202800 | (size << 22)
        table.add("tbl", SVE2, word, f"%0.{view},%1,%2.{view}", (Z, vector_list(view, 2), Z),
                  ((0, 0, 5), (1, 5, 5), (2, 16, 5)))
        table.add("splice", SVE2, 0x052D8000 | (size << 22), f"%0.{view},%1,%2",
                  (Z, PG, vector_list(view, 2)), ((0, 0, 5), (1, 10, 3), (2, 5, 5)))
        if size < 2:
            for negate, name in enumerate(("match", "nmatch")):
                table.add(name, "sve2", 0x45208000 | (size << 22) | (negate << 4),
                          f"%0.{view},%1/z,%2.{view},%3.{view}", (P, PG, Z, Z),
                          ((0, 0, 4), (1, 10, 3), (2, 5, 5), (3, 16, 5)))
        else:
            table.add("histcnt", "sve2", 0x4520C000 | (size << 22),
                      f"%0.{view},%1/z,%2.{view},%3.{view}", (Z, PG, Z, Z),
                      ((0, 0, 5), (1, 10, 3), (2, 5, 5), (3, 16, 5)))
    table.add("ext", SVE2, 0x05600000, "%0.b,%1,%2", (Z, vector_list("b", 2), unsigned(8)),
              ((0, 0, 5), (1, 5, 5), (2, 10, 3), (2, 16, 5, 3)))


def scalable2_fp_misc(table):
    fields = ((0, 0, 5), (1, 10, 3), (2, 5, 5))
    for size, view in enumerate(VIEWS[1:], 1):
        table.add("flogb", SVE2, 0x6518A000 | (size << 17), f"%0.{view},%1/m,%2.{view}", (Z, PG, Z), fields)
    for word, name in ((0x4480A000, "urecpe"), (0x4481A000, "ursqrte")):
        table.add(name, "sve2", word, "%0.s,%1/m,%2.s", (Z, PG, Z), fields)
    for name, widths in (
        ("fcvtlt", (("sh", 0x6489A000), ("ds", 0x64CBA000))),
        ("fcvtnt", (("hs", 0x6488A000), ("sd", 0x64CAA000))),
        ("fcvtx", (("sd", 0x650AA000),)),
        ("fcvtxnt", (("sd", 0x640AA000),)),
    ):
        for (dest, source), word in widths:
            table.add(name, SVE2, word, f"%0.{dest},%1/m,%2.{source}", (Z, PG, Z), fields)


def scalable_bfloat_and_matrix(table):
    bfloat = "sve&bf16|sme&bf16"
    fields = ((0, 0, 5), (1, 5, 5), (2, 16, 5))
    for name, word in (("bfcvt", 0x658AA000), ("bfcvtnt", 0x648AA000)):
        table.add(name, bfloat, word, "%0.h,%1/m,%2.s", (Z, PG, Z),
                  ((0, 0, 5), (1, 10, 3), (2, 5, 5)))
    for name, word, view, gate in (
        ("bfdot", 0x64604000, "h", bfloat),
        ("usdot", 0x44A01800, "b", "sve&i8mm"),
        ("sudot", 0x44A01C00, "b", "sve&i8mm"),
    ):
        table.add(name, gate, word, f"%0.s,%1.{view},%2.{view}[%3]",
                  (Z, Z, register("z", 7), Operand("lane", 0, 3)),
                  (*fields[:2], (2, 16, 3), (3, 19, 2)))
    for top, name in enumerate(("bfmlalb", "bfmlalt")):
        table.add(name, bfloat, 0x64E08000 | (top << 10), "%0.s,%1.h,%2.h", (Z, Z, Z), fields)
        table.add(name, bfloat, 0x64E04000 | (top << 10), "%0.s,%1.h,%2.h[%3]",
                  (Z, Z, register("z", 7), Operand("lane", 0, 7)),
                  (*fields[:2], (2, 16, 3), (3, 19, 2, 1), (3, 11, 1)))
    for op, name in ((0, "zip"), (2, "uzp"), (6, "trn")):
        for high in range(2):
            table.add(name + str(high + 1), "f64mm", 0x05A00000 | ((op + high) << 10),
                      "%0.q,%1.q,%2.q", (Z, Z, Z), fields)


def predicate_counter_memory(table):
    # Bit 15 selects a group of four. A strided group spells its half
    # selector separately from its starting register within that half.
    for store, mnemonic in enumerate(("ld", "st")):
        for nontemporal, access in enumerate(("1", "nt1")):
            for size, view in enumerate(VIEWS):
                name = mnemonic + access + "bhwd"[size]
                for four, count in enumerate((2, 4)):
                    for strided, gate in enumerate(("sve2p1|sme2", "sme2")):
                        word = (0xA0000000 | (strided << 24) | (store << 21) | (four << 15) |
                                (size << 13) | (nontemporal << (3 * strided)))
                        if strided:
                            stride = 16 // count
                            group = Operand(f"zlist{count}{view}{stride}", 0, 2 * stride - 1)
                            group_bits = ((0, 0, 3 - four), (0, 4, 1, 3 - four))
                        else:
                            group = vector_list(view, count, count)
                            group_bits = ((0, 1 + four, 4 - four),)
                        operands = (group, PN, SP)
                        fields = (*group_bits, (1, 10, 3), (2, 5, 5))
                        predicate = "%1" if store else "%1/z"
                        address = f"%0,{predicate},[%2"
                        table.add(name, gate, word | (1 << 22), address + "]", operands, fields)
                        table.add(name, gate, word | (1 << 22), address + ",%3,mul vl]",
                                  (*operands, signed(4, count)), (*fields, (3, 16, 4)))
                        for shift in ((f",lsl #{size}",) if size else ("", ",lsl #0")):
                            table.add(name, gate, word, address + ",%3" + shift + "]",
                                      (*operands, X), (*fields, (3, 16, 5)))


def paired_predicates(table):
    gate = "sve2p1|sme2"
    vl = Operand("vl", 0, 1)
    condition = ("ge", "gt", "lt", "le", "hs", "hi", "lo", "ls")
    for size, view in enumerate(VIEWS):
        pair = Operand(f"plist2{view}1", 0, 14, 2)
        for op, suffix in enumerate(condition):
            word = 0x25204000 | (size << 22) | ((op >> 1) << 10)
            fields = ((1, 5, 5), (2, 16, 5))
            table.add("while" + suffix, gate, word | 0x10 | ((op & 1) << 3),
                      f"%0.{view},%1,%2,%3", (PN, X, X, vl),
                      ((0, 0, 3), *fields, (3, 13, 1)))
            table.add("while" + suffix, gate, word | 0x1010 | (op & 1),
                      "%0,%1,%2", (pair, X, X), ((0, 1, 3), *fields))

        # PSEL packs a one-hot element size below the lane index and splits
        # the result around the fixed bit at position 21.
        lanes = unsigned(4 - size)
        select = Operand("w", 12, 15, 1, 12)
        size_bit = (18, 19, 20, 22)[size]
        lane_fields = (((4, size_bit + 1, 2 - size), (4, 22, 2, 2 - size)) if size < 2 else
                       ((4, 20 + size, 4 - size),))
        table.add("psel", "sve2p1|sme", 0x25204000 | (1 << size_bit),
                  f"%0,%1,%2.{view}[%3,%4]", (P, P, P, select, lanes),
                  ((0, 0, 4), (1, 10, 4), (2, 5, 4), (3, 16, 2), *lane_fields))
        word = 0x25207010 | (size << 22)
        table.add("pext", gate, word, f"%0.{view},%1[%2]", (P, PN, Operand("lane", 0, 3)),
                  ((0, 0, 4), (1, 5, 3), (2, 8, 2)))
        pair = Operand(f"plist2{view}1", 0, 15)
        table.add("pext", gate, word | 0x400, "%0,%1[%2]", (pair, PN, Operand("lane", 0, 1)),
                  ((0, 0, 4), (1, 5, 3), (2, 8, 1)))
        table.add("cntp", gate, 0x25208200 | (size << 22), f"%0,%1.{view},%2",
                  (X, register("pn", 15), vl), ((0, 0, 5), (1, 5, 4), (2, 10, 1)))


def predicate_portion_moves(table):
    gate = "sve2p1|sme2p1"
    for size, (view, word) in enumerate(zip(VIEWS, (0x052A3800, 0x052C3800, 0x05683800, 0x05A83800))):
        lane = Operand("lane", 0, (1 << size) - 1)
        lane_fields = ((2, 17, min(size, 2)),) if size else ()
        if size == 3:
            lane_fields += ((2, 22, 1, 2),)
        for to_vector in (False, True):
            fields = ((0, 5, 4), (1, 0, 5)) if to_vector else ((0, 0, 4), (1, 5, 5))
            base = word | (to_vector << 16)
            for explicit in (False, True):
                vector = "%1[%2]" if explicit else "%1"
                predicate = f"%0.{view}"
                syntax = f"{vector},{predicate}" if to_vector else f"{predicate},{vector}"
                table.add("pmov", gate, base, syntax, (P, Z, lane) if explicit else (P, Z),
                          (*fields, *lane_fields) if explicit else fields)


def quadword_operations(table):
    gate = "sve2p1|sme2p1"
    reductions = (
        ("addqv", 0b000101001), ("andqv", 0b011110001),
        ("eorqv", 0b011101001), ("orqv", 0b011100001),
        ("smaxqv", 0b001100001), ("umaxqv", 0b001101001),
        ("sminqv", 0b001110001), ("uminqv", 0b001111001),
    )
    float_reductions = (
        ("faddqv", 0b010000101), ("fmaxnmqv", 0b010100101),
        ("fminnmqv", 0b010101101), ("fmaxqv", 0b010110101),
        ("fminqv", 0b010111101),
    )
    fields = ((0, 0, 5), (1, 10, 3), (2, 5, 5))
    for size, view in enumerate(VIEWS):
        syntax = f"%0.{16 >> size}{view},%1,%2.{view}"
        for name, op in reductions:
            table.add(name, gate, 0x04000000 | (size << 22) | (op << 13),
                      syntax, (register("v"), PG, Z), fields)
        if size:
            for name, op in float_reductions:
                table.add(name, gate, 0x64000000 | (size << 22) | (op << 13),
                          syntax, (register("v"), PG, Z), fields)
        table.add("dupq", gate, 0x05202400 | (1 << (16 + size)), f"%0.{view},%1.{view}[%2]",
                  (Z, Z, Operand("lane", 0, (16 >> size) - 1)),
                  ((0, 0, 5), (1, 5, 5), (2, 17 + size, 4 - size)))
        table.add("tblq", gate, 0x4400F800 | (size << 22), f"%0.{view},%1,%2.{view}",
                  (Z, vector_list(view, 1), Z), ((0, 0, 5), (1, 5, 5), (2, 16, 5)))
    for op, name in enumerate(("zipq1", "zipq2", "uzpq1", "uzpq2")):
        straight_z(table, name, gate, 0x4400E000 | (op << 10))
    straight_z(table, "tbxq", gate, 0x05203400)
    straight_z(table, "sclamp", "sve2p1|sme", 0x4400C000)
    straight_z(table, "uclamp", "sve2p1|sme", 0x4400C400)
    straight_z(table, "fclamp", "sve2p1|sme2", 0x64202400, VIEWS[1:])
    table.add("extq", gate, 0x05602400, "%0.b,%0.b,%1.b,%2", (Z, Z, unsigned(4)),
              ((0, 0, 5), (1, 5, 5), (2, 16, 4)))
    table.add("revd", "sve2p1|sme", 0x052E8000, "%0.q,%1/m,%2.q", (Z, PG, Z), fields)


def scalable2p1_products(table):
    gate = "sve2p1|sme2"
    fields = ((0, 0, 5), (1, 5, 5))
    for name, word, indexed in (
        ("fdot", 0x64208000, 0x64204000),
        ("sdot", 0x4400C800, 0x4480C800),
        ("udot", 0x4400CC00, 0x4480CC00),
        ("bfmlslb", 0x64E0A000, 0x64E06000),
        ("bfmlslt", 0x64E0A400, 0x64E06400),
    ):
        syntax = "%0.s,%1.h,%2.h"
        table.add(name, gate, word, syntax, (Z, Z, Z), (*fields, (2, 16, 5)))
        bfloat = name.startswith("bf")
        size = 3 if bfloat else 2
        lanes = ((3, 19, 2, 1), (3, 11, 1)) if bfloat else ((3, 19, 2),)
        table.add(name, gate, indexed, syntax + "[%3]",
                  (Z, Z, register("z", 7), Operand("lane", 0, (1 << size) - 1)),
                  (*fields, (2, 16, 3), *lanes))


def quadword_transfers(table):
    def contiguous(name, gate, imm, reg, shift, count, store):
        pg = "%1" if store else "%1/z"
        fields = ((0, 0, 5), (1, 10, 3), (2, 5, 5))
        targets = (("%0.q", Z), ("%0", vector_list("q", count))) if count == 1 else (
            ("%0", vector_list("q", count)),)
        for target, transfer in targets:
            head = f"{target},{pg},[%2"
            ops = (transfer, PG, SP)
            table.add(name, gate, imm, head + "]", ops, fields)
            table.add(name, gate, imm, head + ",%3,mul vl]",
                      (*ops, signed(4, count)), (*fields, (3, 16, 4)))
            table.add(name, gate, reg, head + f",%3,lsl #{shift}]",
                      (*ops, INDEX), (*fields, (3, 16, 5)))

    for size, suffix in ((2, "w"), (3, "d")):
        wide = (size == 3) << 23
        contiguous("ld1" + suffix, "sve2p1", 0xA5102000 | wide, 0xA5008000 | wide, size, 1, False)
        contiguous("st1" + suffix, "sve2p1", 0xE500E000 | wide | (wide >> 1),
                   0xE5004000 | wide | (wide >> 1), size, 1, True)
    for count, load in enumerate((0xA4900000, 0xA5100000, 0xA5900000), 2):
        gate = "sve2p1|sme2p1"
        contiguous(f"ld{count}q", gate, load | 0xE000, (load + 0x100000) | 0x8000, 4, count, False)
        store = 0xE4000000 | ((count - 1) << 22)
        contiguous(f"st{count}q", gate, store, store | (1 << 21), 4, count, True)
    for name, word, pg in (("ld1q", 0xC400A000, "%1/z"), ("st1q", 0xE4202000, "%1")):
        ops = (vector_list("q", 1), PG, Z)
        fields = ((0, 0, 5), (1, 10, 3), (2, 5, 5))
        head = f"%0,{pg},[%2.d"
        table.add(name, "sve2p1", word | (31 << 16), head + "]", ops, fields)
        table.add(name, "sve2p1", word, head + ",%3]", (*ops, X), (*fields, (3, 16, 5)))


def interleaved_narrowing(table):
    fields = ((0, 0, 5), (1, 6, 4))
    regs = (Z, vector_list("s", 2, 2))
    gate = "sve2p1|sme2"
    for operation, narrow, shift in (
        ("sqcvtn", 0x45314000, 0x45B02800),
        ("sqcvtun", 0x45315000, 0x45B00800),
        ("uqcvtn", 0x45314800, 0x45B03800),
    ):
        table.add(operation, gate, narrow, "%0.h,%1", regs, fields)
        name = operation.replace("cvt", "rshr")
        table.add(name, gate, shift, "%0.h,%1,%2", (*regs, Operand("imm", 1, 16, -1, 16)),
                  (*fields, (2, 16, 4)))


ZA_SELECT = Operand("w", 8, 11, 1, 8)


def matrix_group_moves(table):
    slice_select = Operand("w", 12, 15, 1, 12)
    for log_group in (1, 2):
        count = 1 << log_group
        four = log_group - 1
        for size, view in enumerate(VIEWS):
            group = vector_list(view, count, count)
            for to_za in (False, True):
                word = 0xC0060000 ^ (to_za << 17) | (four << 10)
                z_start, za_start = (5 + log_group, 0) if to_za else (log_group, 5)
                fields = ((0, 13, 2), (2, z_start, 5 - log_group))
                for vgx in ("", f",vgx{count}"):
                    za = f"za.{view}[%0,%1{vgx}]"
                    args = f"{za},%2" if to_za else f"%2,{za}"
                    for name in ("mov", "mova"):
                        table.add(name, "sme2", word | 0x800, args,
                                  (ZA_SELECT, unsigned(3), group), (*fields, (1, za_start, 3)))
                # A range of slices selects one aligned group within a
                # tile. The wide cases encode the tile alone.
                range_width = max(4 - size - log_group, 0)
                lanes = Operand("range", 0, ((1 << range_width) - 1) * count, count)
                tile = register("za", (1 << size) - 1)
                field_list = list(fields)
                if range_width:
                    field_list.append((1, za_start, range_width))
                if size:
                    field_list.append((3, za_start + range_width, size))
                for vertical, direction in enumerate("hv"):
                    za = f"%3{direction}.{view}[%0,%1]"
                    args = f"{za},%2" if to_za else f"%2,{za}"
                    for name in ("mov", "mova"):
                        table.add(name, "sme2", word | (size << 22) | (vertical << 15),
                                  args, (slice_select, lanes, group, tile), field_list)


def matrix_group_arithmetic(table):
    # Two destructive groups share a group-aligned destination. The final
    # operand is either a group or a single vector from the low 16 registers.
    operations = (
        ("smax", 0x000, VIEWS), ("umax", 0x001, VIEWS),
        ("smin", 0x020, VIEWS), ("umin", 0x021, VIEWS),
        ("fmax", 0x100, "hsd"), ("fmin", 0x101, "hsd"),
        ("fmaxnm", 0x120, "hsd"), ("fminnm", 0x121, "hsd"),
        ("srshl", 0x220, VIEWS), ("urshl", 0x221, VIEWS),
        ("sqdmulh", 0x400, VIEWS), ("add", 0x300, VIEWS),
    )
    for log_group in (1, 2):
        count = 1 << log_group
        four = log_group - 1
        for name, op, views in operations:
            for view in views:
                group = vector_list(view, count, count)
                base = 0xC1200000 | (VIEWS.index(view) << 22) | (four << 11)
                dest = (0, log_group, 5 - log_group)
                table.add(name, "sme2", base | 0xA000 | op, f"%0,%0,%1.{view}",
                          (group, register("z", 15)), (dest, (1, 16, 4)))
                if name != "add":
                    table.add(name, "sme2", base | 0xB000 | op, "%0,%0,%1",
                              (group, group), (dest, (1, 16 + log_group, 5 - log_group)))
        for size, view in enumerate(VIEWS):
            group = vector_list(view, count, count)
            base = 0xC1200000 | (size << 22)
            width = 5 - log_group
            for name, op, views in (("sclamp", 0x400, VIEWS), ("uclamp", 0x401, VIEWS),
                                    ("fclamp", 0, "hsd")):
                if view in views:
                    table.add(name, "sme2", base | 0xC000 | (four << 11) | op,
                              f"%0,%1.{view},%2.{view}", (group, Z, Z),
                              ((0, log_group, width), (1, 5, 5), (2, 16, 5)))
            table.add("sel", "sme2", base | 0x8000 | (four << 16), "%0,%1,%2,%3", (group, PN, group, group),
                      ((0, log_group, width), (1, 10, 3),
                       (2, 5 + log_group, width), (3, 16 + log_group, width)))


def matrix_array_arithmetic(table):
    for log_group in (1, 2):
        count = 1 << log_group
        four = log_group - 1
        width = 5 - log_group
        for wide, view in enumerate("sd"):
            gate = "sme2&sme-i16i64" if wide else "sme2"
            group = vector_list(view, count, count)
            fixed_bits = (wide << 22)
            for name, sub in (("add", 0), ("sub", 1)):
                for vgx in ("", f",vgx{count}"):
                    za = f"za.{view}[%0,%1{vgx}],%2"
                    ops = (ZA_SELECT, unsigned(3))
                    fields = ((0, 13, 2), (1, 0, 3))
                    table.add(name, gate, 0xC1A01C10 | fixed_bits | (four << 16) | (sub << 3),
                              za, (*ops, group), (*fields, (2, 5 + log_group, width)))
                    table.add(name, gate, 0xC1A01810 | fixed_bits | (four << 16) | (sub << 3),
                              za + ",%3", (*ops, group, group),
                              (*fields, (2, 5 + log_group, width), (3, 16 + log_group, width)))
                    table.add(name, gate, 0xC1201810 | fixed_bits | (four << 20) | (sub << 3),
                              za + f",%3.{view}", (*ops, vector_list(view, count), register("z", 15)),
                              (*fields, (2, 5, 5), (3, 16, 4)))


def matrix_interleave(table):
    for op, name in enumerate(("zip", "uzp")):
        for size, view in enumerate(VIEWS + "q"):
            two, four = (vector_list(view, count, count) for count in (2, 4))
            word2 = (0xC120D000 | (size << 22)) if size < 4 else 0xC120D400
            word4 = (0xC136E000 | (size << 22)) if size < 4 else 0xC137E000
            table.add(name, "sme2", word2 | op, f"%0,%1.{view},%2.{view}", (two, Z, Z),
                      ((0, 1, 4), (1, 5, 5), (2, 16, 5)))
            table.add(name, "sme2", word4 | (op << 1), "%0,%1", (four, four),
                      ((0, 2, 3), (1, 7, 3)))
    for op, name in enumerate(("sunpk", "uunpk")):
        for size, (dest, src) in enumerate(zip("hsd", "bhs"), 1):
            word = 0xC125E000 | (size << 22) | op
            table.add(name, "sme2", word, f"%0,%1.{src}", (vector_list(dest, 2, 2), Z),
                      ((0, 1, 4), (1, 5, 5)))
            table.add(name, "sme2", word | (1 << 20), "%0,%1",
                      (vector_list(dest, 4, 4), vector_list(src, 2, 2)), ((0, 2, 3), (1, 6, 4)))


def matrix_dot_and_fused(table):
    # Common ZA single-vector group forms (offset rather than slice range).
    # The first two bases encode a scalar and a group respectively. The
    # indexed form splits the FP16 lane across the top and bottom of Zn.
    half = "sme-f16f16"
    bfloat = "sme-b16b16"
    double = "sme2&sme-f64f64"
    integer64 = "sme2&sme-i16i64"
    rules = (
        ("sdot", "sme2", "s", "b", 0xC1201400, 0xC1A01400, 0xC1501020, 2),
        ("udot", "sme2", "s", "b", 0xC1201410, 0xC1A01410, 0xC1501030, 2),
        ("sdot", "sme2", "s", "h", 0xC1601408, 0xC1E01408, 0xC1501000, 2),
        ("udot", "sme2", "s", "h", 0xC1601418, 0xC1E01418, 0xC1501010, 2),
        ("sdot", integer64, "d", "h", 0xC1601400, 0xC1E01400, 0xC1D00008, 1),
        ("udot", integer64, "d", "h", 0xC1601410, 0xC1E01410, 0xC1D00018, 1),
        ("usdot", "sme2", "s", "b", 0xC1201408, 0xC1A01408, 0xC1501028, 2),
        ("sudot", "sme2", "s", "b", 0xC1201418, None, 0xC1501038, 2),
        ("fdot", "sme2", "s", "h", 0xC1201000, 0xC1A01000, 0xC1501008, 2),
        ("bfdot", "sme2", "s", "h", 0xC1201010, 0xC1A01010, 0xC1501018, 2),
        ("fmla", "sme2", "s", "s", 0xC1201800, 0xC1A01800, 0xC1500000, 2),
        ("fmls", "sme2", "s", "s", 0xC1201808, 0xC1A01808, 0xC1500010, 2),
        ("fmla", double, "d", "d", 0xC1601800, 0xC1E01800, 0xC1D00000, 1),
        ("fmls", double, "d", "d", 0xC1601808, 0xC1E01808, 0xC1D00010, 1),
        ("fmla", half, "h", "h", 0xC1201C00, 0xC1A01008, 0xC1101000, 3),
        ("fmls", half, "h", "h", 0xC1201C08, 0xC1A01018, 0xC1101010, 3),
        ("bfmla", bfloat, "h", "h", 0xC1601C00, 0xC1E01008, 0xC1101020, 3),
        ("bfmls", bfloat, "h", "h", 0xC1601C08, 0xC1E01018, 0xC1101030, 3),
    )
    for name, gate, dest, src, single, multi, indexed, lane_bits in rules:
        for log_group in (1, 2):
            count = 1 << log_group
            four = log_group - 1
            width = 5 - log_group
            group = vector_list(src, count, count)
            fields = ((0, 13, 2), (1, 0, 3))
            held = ((2, 5 + log_group, width), (3, 16 + log_group, width))
            lane = Operand("lane", 0, (1 << lane_bits) - 1)
            lane_fields = ((4, 10, lane_bits),) if lane_bits < 3 else ((4, 10, 2, 1), (4, 3, 1))
            for vgx in ("", f",vgx{count}"):
                head = f"za.{dest}[%0,%1{vgx}],%2"
                array = (ZA_SELECT, unsigned(3))
                table.add(name, gate, single | (four << 20), head + f",%3.{src}",
                          (*array, vector_list(src, count), register("z", 15)),
                          (*fields, (2, 5, 5), (3, 16, 4)))
                if multi is not None:
                    table.add(name, gate, multi | (four << 16), head + ",%3",
                              (*array, group, group), (*fields, *held))
                table.add(name, gate, indexed | (four << 15), head + f",%3.{src}[%4]",
                          (*array, group, register("z", 15), lane),
                          (*fields, held[0], (3, 16, 4), *lane_fields))


def matrix_halfword_products(table):
    # Long products name an even-offset pair of ZA slices. Ungrouped
    # forms have three offset bits. Grouped forms have two, and split
    # the low lane bit away from the upper two.
    gate = "sme2"
    rhs = register("z", 15)
    lane = Operand("lane", 0, 7)
    for integer, names in enumerate((
        ("fmlal", "fmlsl", "bfmlal", "bfmlsl"),
        ("smlal", "smlsl", "umlal", "umlsl"),
    )):
        for op, name in enumerate(names):
            bits = (integer << 22) | (op << 3)
            dest = "za.s[%0,%1],%2.h,%3.h"
            fields = ((0, 13, 2), (1, 0, 3), (2, 5, 5), (3, 16, 4))
            ops = (ZA_SELECT, Operand("range", 0, 14, 2), Z, rhs)
            table.add(name, gate, 0xC1200C00 | bits, dest, ops, fields)
            table.add(name, gate, 0xC1801000 | bits, dest + "[%4]", (*ops, lane),
                      (*fields, (4, 10, 2), (4, 15, 1, 2)))
            for log_group in (1, 2):
                count = 1 << log_group
                four = log_group - 1
                width = 5 - log_group
                range_ops = (ZA_SELECT, Operand("range", 0, 6, 2))
                range_fields = ((0, 13, 2), (1, 0, 2))
                group = vector_list("h", count, count)
                aligned = (2, 5 + log_group, width)
                for vgx in ("", f",vgx{count}"):
                    head = f"za.s[%0,%1{vgx}],%2"
                    table.add(name, gate, 0xC1200800 | bits | (four << 20), head + ",%3.h",
                              (*range_ops, vector_list("h", count), rhs),
                              (*range_fields, (2, 5, 5), (3, 16, 4)))
                    table.add(name, gate, 0xC1A00800 | bits | (four << 16), head + ",%3",
                              (*range_ops, group, group),
                              (*range_fields, aligned, (3, 16 + log_group, width)))
                    table.add(name, gate, 0xC1901000 | bits | (four << 15), head + ",%3.h[%4]",
                              (*range_ops, group, rhs, lane),
                              (*range_fields, aligned, (3, 16, 4), (4, 2, 1), (4, 10, 2, 1)))


def matrix_float_accumulates(table):
    for name, view, gate, word in (
        ("fadd", "s", "sme2", 0xC1A01C00),
        ("fadd", "d", "sme2&sme-f64f64", 0xC1E01C00),
        ("fadd", "h", "sme-f16f16", 0xC1A41C00),
        ("bfadd", "h", "sme-b16b16", 0xC1E41C00),
    ):
        sub = "bfsub" if name.startswith("bf") else "fsub"
        for operation, subtract in ((name, 0), (sub, 8)):
            for lg in (1, 2):
                count = 1 << lg
                for vgx in ("", f",vgx{count}"):
                    table.add(operation, gate, word | ((lg - 1) << 16) | subtract, f"za.{view}[%0,%1{vgx}],%2",
                              (ZA_SELECT, unsigned(3), vector_list(view, count, count)),
                              ((0, 13, 2), (1, 0, 3), (2, 5 + lg, 5 - lg)))


def matrix_long_products(table):
    rhs = register("z", 15)
    for wide, (dest, src) in enumerate(("sb", "dh")):
        gate = "sme2&sme-i16i64" if wide else "sme2"
        lane = Operand("lane", 0, (16 >> wide) - 1)
        for name, op in (("smlall", 0), ("smlsll", 2), ("umlall", 4), ("umlsll", 6),
                         ("usmlall", 1), ("sumlall", 5)):
            if wide and op & 1:
                continue
            fields = ((0, 13, 2), (1, 0, 2), (2, 5, 5), (3, 16, 4))
            head = f"za.{dest}[%0,%1],%2.{src},%3.{src}"
            scalar = (ZA_SELECT, Operand("range", 0, 12, 4), Z, rhs)
            if name != "sumlall":
                table.add(name, gate, 0xC1200400 | (wide << 22) | (op << 2), head, scalar, fields)
            table.add(name, gate, 0xC1000000 | (wide << 23) | (op << 2), head + "[%4]",
                      (*scalar, lane), (*fields, (4, 10, 3 - wide), (4, 15, 1, 3 - wide)))
            array = (ZA_SELECT, Operand("range", 0, 4, 4))
            offset = ((0, 13, 2), (1, 0, 1))
            for lg in (1, 2):
                count = 1 << lg
                four = lg - 1
                width = 5 - lg
                group = vector_list(src, count, count)
                first = (2, 5 + lg, width)
                for vgx in ("", f",vgx{count}"):
                    head = f"za.{dest}[%0,%1{vgx}],%2"
                    table.add(name, gate, 0xC1200000 | (wide << 22) | (four << 20) | (op << 2),
                              head + f",%3.{src}", (*array, vector_list(src, count), rhs),
                              (*offset, (2, 5, 5), (3, 16, 4)))
                    if name != "sumlall":
                        table.add(name, gate, 0xC1A00000 | (wide << 22) | (four << 16) | (op << 2),
                                  head + ",%3", (*array, group, group), (*offset, first, (3, 16 + lg, width)))
                    indexed_op = (op >> 1) | ((op & 1) << 2)
                    table.add(name, gate, 0xC1100000 | (wide << 23) | (four << 15) | (indexed_op << 3),
                              head + f",%3.{src}[%4]", (*array, group, rhs, lane),
                              (*offset, first, (3, 16, 4), (4, 1, 2), (4, 10, 2 - wide, 2)))


def matrix_lookup(table):
    for name, log_group, word, bits, views in (
        ("luti2", 0, 0xC0CC0000, 4, "bhs"),
        ("luti2", 1, 0xC08C4000, 3, "bhs"),
        ("luti2", 2, 0xC08C8000, 2, "bhs"),
        ("luti4", 0, 0xC0CA0000, 3, "bhs"),
        ("luti4", 1, 0xC08A4000, 2, "bhs"),
        ("luti4", 2, 0xC08A8000, 1, "hs"),
    ):
        count = 1 << log_group
        lane = Operand("lane", 0, (1 << bits) - 1)
        for view in views:
            operand = vector_list(view, count, count) if log_group else Z
            dest = "%0" if log_group else f"%0.{view}"
            table.add(name, "sme2", word | (VIEWS.index(view) << 12), dest + ",zt0,%1[%2]",
                      (operand, Z, lane), ((0, log_group, 5 - log_group), (1, 5, 5), (2, 14 + log_group, bits)))
    for word, syntax in ((0xC04C03E0, "%0,zt0[%1]"), (0xC04E03E0, "zt0[%1],%0")):
        table.add("movt", "sme2", word, syntax, (X, Operand("lane", 0, 56, 8)),
                  ((0, 0, 5), (1, 12, 3)))


def matrix_vertical_dot(table):
    for name, dst, src, lg, word in (
        ("fvdot", "s", "h", 1, 0xC1500008),
        ("bfvdot", "s", "h", 1, 0xC1500018),
        ("svdot", "s", "h", 1, 0xC1500020),
        ("uvdot", "s", "h", 1, 0xC1500030),
        ("svdot", "s", "b", 2, 0xC1508020),
        ("uvdot", "s", "b", 2, 0xC1508030),
        ("usvdot", "s", "b", 2, 0xC1508028),
        ("suvdot", "s", "b", 2, 0xC1508038),
        ("svdot", "d", "h", 2, 0xC1D08808),
        ("uvdot", "d", "h", 2, 0xC1D08818),
    ):
        wide = dst == "d"
        gate = "sme2&sme-i16i64" if wide else "sme2"
        count = 1 << lg
        lane = Operand("lane", 0, (4 >> wide) - 1)
        ops = (ZA_SELECT, unsigned(3), vector_list(src, count, count), register("z", 15), lane)
        fields = ((0, 13, 2), (1, 0, 3), (2, 5 + lg, 5 - lg), (3, 16, 4), (4, 10, 2 - wide))
        for vgx in ("", f",vgx{count}"):
            table.add(name, gate, word, f"za.{dst}[%0,%1{vgx}],%2,%3.{src}[%4]", ops, fields)


def matrix_conversions(table):
    for name, word in (
        ("fcvt", 0xC120E000), ("fcvtn", 0xC120E020),
        ("bfcvt", 0xC160E000), ("bfcvtn", 0xC160E020),
    ):
        table.add(name, "sme2", word, "%0.h,%1", (Z, vector_list("s", 2, 2)),
                  ((0, 0, 5), (1, 6, 4)))
    for op, name in enumerate(("fcvt", "fcvtl")):
        table.add(name, "sme-f16f16", 0xC1A0E000 | op, "%0,%1.h", (vector_list("s", 2, 2), Z),
                  ((0, 1, 4), (1, 5, 5)))
    for name, word in (
        ("fcvtzs", 0xC121E000), ("fcvtzu", 0xC121E020),
        ("scvtf", 0xC122E000), ("ucvtf", 0xC122E020),
        ("frintn", 0xC1A8E000), ("frintp", 0xC1A9E000),
        ("frintm", 0xC1AAE000), ("frinta", 0xC1ACE000),
    ):
        for lg in (1, 2):
            count = 1 << lg
            group = vector_list("s", count, count)
            table.add(name, "sme2", word | ((lg - 1) << 20), "%0,%1", (group, group),
                      ((0, lg, 5 - lg), (1, 5 + lg, 5 - lg)))


def matrix_narrowing(table):
    for op, (convert, shift) in enumerate((("sqcvt", "sqrshr"),
                                           ("uqcvt", "uqrshr"), ("sqcvtu", "sqrshru"))):
        src = (Z, vector_list("s", 2, 2))
        fields = ((0, 0, 5), (1, 6, 4))
        word = 0xC123E000 | ((op & 1) << 5) | ((op & 2) << 21)
        table.add(convert, "sme2", word, "%0.h,%1", src, fields)
        word = 0xC1E0D400 | ((op & 1) << 5) | ((op & 2) << 19)
        table.add(shift, "sme2", word, "%0.h,%1,%2", (*src, Operand("imm", 1, 16, -1, 16)),
                  (*fields, (2, 16, 4)))
        for wide, (dest, view) in enumerate(("bs", "hd")):
            group = (Z, vector_list(view, 4, 4))
            fields = ((0, 0, 5), (1, 7, 3))
            amount = 32 << wide
            shifts = (*fields, (2, 16, 5))
            if wide:
                shifts += ((2, 22, 1, 5),)
            for interleave in (False, True):
                suffix = "n" if interleave else ""
                convert_word = (0xC133E000 | (wide << 23) | ((op & 1) << 5) |
                                ((op & 2) << 21) | (interleave << 6))
                shift_word = (0xC120D800 | (1 << (22 + wide)) | (op << 5) | (interleave << 10))
                table.add(convert + suffix, "sme2", convert_word, f"%0.{dest},%1", group, fields)
                table.add(shift + suffix, "sme2", shift_word, f"%0.{dest},%1,%2",
                          (*group, Operand("imm", 1, amount, -1, amount)), shifts)


def non_widening_bfloat(table):
    gate = "sve-b16b16"
    registers = (Z, Z, Z)
    fields = ((0, 0, 5), (1, 5, 5), (2, 16, 5))
    for op, name in ((0, "bfadd"), (1, "bfsub"), (2, "bfmul")):
        table.add(name, gate, 0x65000000 | (op << 10), "%0.h,%1.h,%2.h", registers, fields)
    table.add("bfclamp", gate, 0x64202400, "%0.h,%1.h,%2.h", registers, fields)
    for op, name in (
        (0, "bfadd"), (1, "bfsub"), (2, "bfmul"), (4, "bfmaxnm"), (5, "bfminnm"),
        (6, "bfmax"), (7, "bfmin"),
    ):
        table.add(name, gate, 0x65008000 | (op << 16), "%0.h,%1/m,%0.h,%2.h",
                  (Z, PG, Z), ((0, 0, 5), (1, 10, 3), (2, 5, 5)))
    for op, name in enumerate(("bfmla", "bfmls")):
        table.add(name, gate, 0x65200000 | (op << 13), "%0.h,%1/m,%2.h,%3.h",
                  (Z, PG, Z, Z), ((0, 0, 5), (1, 10, 3), (2, 5, 5), (3, 16, 5)))
    for name, word in (("bfmla", 0x64200800), ("bfmls", 0x64200C00), ("bfmul", 0x64202800)):
        table.add(name, gate, word, "%0.h,%1.h,%2.h[%3]",
                  (Z, Z, register("z", 7), Operand("lane", 0, 7)),
                  (*fields[:2], (2, 16, 3), (3, 19, 2), (3, 22, 1, 2)))

    gate = "sme2&sve-b16b16"
    for lg in (1, 2):
        count = 1 << lg
        width = 5 - lg
        group = vector_list("h", count, count)
        base = 0xC1200000 | ((lg - 1) << 11)
        dest = (0, lg, width)
        table.add("bfclamp", gate, base | 0xC000, "%0,%1.h,%2.h",
                  (group, Z, Z), (dest, (1, 5, 5), (2, 16, 5)))
        for op, name in ((0, "bfmax"), (1, "bfmin"), (0x20, "bfmaxnm"), (0x21, "bfminnm")):
            table.add(name, gate, base | 0xA100 | op, "%0,%0,%1.h",
                      (group, register("z", 15)), (dest, (1, 16, 4)))
            table.add(name, gate, base | 0xB100 | op, "%0,%0,%1",
                      (group, group), (dest, (1, 16 + lg, width)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="check the checked-in table")
    parser.add_argument("output", nargs="?", type=Path, default=Path(__file__).with_name("extension_table.inc"))
    args = parser.parse_args()
    table = Table()
    for family in (rcpc, memtag, pauth, sve, sve2, scalable_bfloat_and_matrix,
                   predicate_counter_memory, paired_predicates, predicate_portion_moves,
                   quadword_operations, scalable2p1_products, quadword_transfers, interleaved_narrowing,
                   matrix, tile_transfers, matrix_group_moves, matrix_group_arithmetic,
                   matrix_array_arithmetic, matrix_interleave, matrix_dot_and_fused,
                   matrix_halfword_products, matrix_float_accumulates, matrix_long_products,
                   matrix_lookup, matrix_vertical_dot, matrix_conversions, matrix_narrowing, non_widening_bfloat,
                   matrix_transfers, system_registers):
        family(table)
    contents = table.emit()
    if args.check:
        if args.output.read_text() != contents:
            sys.exit(f"{args.output}: regenerate the A64 extension table")
    else:
        args.output.write_text(contents)
    print(f"{len(table.forms)} forms, {len({form.name for form in table.forms})} mnemonics")


if __name__ == "__main__":
    main()
