#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""instruction_limits.py CC TARGET SOURCE: how many instructions functions of SOURCE take at -O2, and which."""
import re
import subprocess
import sys
from pathlib import Path

cc, target, source = sys.argv[1:4]
OPTIONS = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu"],
    "aarch64": ["-target", "aarch64-none-elf"],
    "vr4300": ["-mprofile=vr4300-o32"],
    "mips32r2": ["-target", "mips-unknown-elf", "-march=mips32r2"],
    "mips64r2": ["-target", "mips64-unknown-elf", "-march=mips64r2"],
    "powerpc": ["-target", "powerpc-unknown-elf"],
}[target]
# For each function, the most instructions besides the return and an empty
# delay slot, and mnemonics that must be there: `NAME*N` exactly N times.
LIMITS = {
    ("bit_moves", "x86_64"): """swap_word 2 bswapl, swap_signed 2 bswapl, swap_pairs 2 bswapl, swap_half 2 rolw,
        swap_long 2 bswapq, swap_upper 3 bswapl, swap_read 2 bswapl, swap_stored 2 bswapl, swap_colors 3 bswapl,
        swap_three 3 bswapl, swap_each_half 3 bswapl, turn_bytes 2 roll, rebuild 1, up_field 3 andl, down_field 3 andl,
        signed_field 3 andl, long_field 3 andl, flag_up 2 andl, flag_down 3 andl, flag_top 2 shrl, flag_mask 3 sarl,
        flag_byte 3 andl, is_negative 2 shrl, negative_mask 2 sarl, negated_bit 3 sarl, top_byte 2 shrl,
        top_cast 2 shrl, sign_bit 2 shrl, upper_half 2 shrl, cast_up 3 andl, cast_long 3 andl, left_plain 3 roll,
        right_plain 3 rorl, left_exclusive 3 roll, left_masked 3 roll, right_masked 3 rorl, left_long 3 rolq,
        right_long 3 rorq, left_thirteen 2 roll, left_five 2 roll, count_masked 3 shll, count_past 3 shll,
        count_signed 3 sarl, count_long 4 shrq, cast_back 2 shrl, low_word 1 movl, low_parts 3 movzbl""",
    ("bit_moves", "aarch64"): """swap_word 1 rev, swap_signed 1 rev, swap_pairs 1 rev, swap_half 1 rev16,
        swap_long 1 rev, swap_upper 2 rev, swap_read 2 rev, swap_stored 2 rev, swap_colors 2 rev, swap_three 2 rev,
        turn_bytes 1 ror, rebuild 0, up_field 2, down_field 1 ubfiz, flag_up 2 and, flag_top 1 lsr, flag_mask 1 sbfx,
        is_negative 1 lsr, negative_mask 1 asr, negated_bit 1 sbfx, top_byte 1 lsr, top_cast 1 lsr, sign_bit 1 lsr,
        upper_half 1 lsr, cast_up 2, cast_long 2, left_plain 2 rorv, right_plain 1 rorv, left_exclusive 2 rorv,
        left_masked 2 rorv, right_masked 1 rorv, right_long 1 rorv, left_thirteen 1 ror, left_five 1 ror,
        count_masked 1 lslv, count_past 1 lslv, count_signed 1 asrv, count_long 1 lsrv, count_rest 2 neg,
        cast_back 1 lsr, cast_signed 1 ubfx, clear_low 2, clear_moved 2, low_product 1 umull, low_sum 1 add,
        join_low 1 bfi, join_halves 1 bfi, join_middle 1 bfi""",
    ("bit_moves", "vr4300"): """up_field 2 andi, down_field 2 andi, signed_field 2 andi, flag_up 2 andi,
        flag_down 2 andi, flag_mask 2 sra, flag_byte 2 andi, is_negative 1 srl, negative_mask 1 sra, negated_bit 2 sra,
        top_byte 1 srl, top_cast 1 srl, sign_bit 1 srl, upper_half 1 srl, cast_up 2 andi, left_plain 4 or,
        right_plain 4 or, left_masked 4 or, right_masked 4 or, left_thirteen 3 or, count_masked 1 sllv,
        count_past 1 sllv, count_signed 1 srav, count_rest 2 subu, cast_back 1 srl, clear_low 2 andi,
        clear_moved 2 andi""",
    ("bit_moves", "mips32r2"): """swap_word 2 wsbh, swap_pairs 2 wsbh, swap_long 4 wsbh, swap_stored 3 wsbh,
        swap_three 3 wsbh, count_masked 1 sllv, count_rest 2 subu""",
    ("bit_moves", "mips64r2"): "low_word 1 dext, join_low 2 dins, join_halves 2 dinsu, join_middle 2 dinsm",
    ("bit_moves", "powerpc"): """swap_word 4 rlwimi, swap_stored 1 stwbrx, turn_bytes 1 rlwinm, up_field 1 rlwinm,
        flag_up 1 rlwinm, flag_top 1 rlwinm, top_byte 1 rlwinm, sign_bit 1 rlwinm, cast_up 1 rlwinm, left_plain 1 rlwnm,
        right_plain 2 rlwnm, left_masked 1 rlwnm, left_thirteen 1 rlwinm""",
    ("narrow_shifts", "x86_64"): "loaded_half 3 shr*0, loaded_byte 3",
    ("narrow_shifts", "aarch64"): "loaded_half 2 ubfx, loaded_byte 2 ubfx",
    ("narrow_shifts", "vr4300"): """loaded_half 3 srl, loaded_byte 3 srl, top_bit 3 srl, set_byte 3, set_signed 7,
        is_minus 4, same_low 5, as_byte 1 lbu, as_half 1 lhu, masked_half 1 lhu, tagged_half 6 lhu andi*0""",
    ("range_values", "x86_64"): """letter 4 setbe, early_letter 5 setbe, not_letter 4 seta, outside 3 seta,
        adjacent 4 setbe, nested 6 setbe, chosen 4 setbe, either_case 4 andl, neither_case 4 andl, all 1, none 1""",
    ("range_values", "aarch64"): """letter 3 cset*1, early_letter 4 cset*1, not_letter 3 cset*1, outside 3 cset*1,
        adjacent 3 cset*1, nested 5 cset*1, chosen 3 cset*1, either_case 3 orr, neither_case 3 orr, all 1, none 1""",
    ("range_values", "vr4300"): """letter 2 nop*0, early_letter 2 nop*0, not_letter 3 nop*0, outside 3 nop*0,
        adjacent 2 nop*0, signed_range 2 nop*0, nested 4 nop*0, chosen 2 nop*0, either_case 3 ori nop*0,
        neither_case 3 ori nop*0, all 1, none 1""",
    ("range_values", "powerpc"): "letter 5 cmplwi*1, adjacent 5 cmplwi*1, either_case 4 ori, all 1, none 1",
    ("returned_selects", "x86_64"): """lesser 3 cmovll, ten_or_twenty 4 cmovll, order 5 cmpl*1, sign_early 5 testl*1,
        absolute 4 maxss, absolute_greater 4 maxss, absolute_long 4 maxsd, negative 4 minss,
        negative_greater 4 minss""",
    ("returned_selects", "aarch64"): """lesser 2 csel, lesser_next 2 csinc, ten_or_twenty 4 csel, nine_or_eight 3 cinc,
        one_or 2 csinc, ones_or 2 csinv, one_or_long 2 csinc""",
    ("returned_selects", "vr4300"): "nine_or_eight 2 slt",
    ("inferred_calls", "x86_64"): """twice_computed 8 call*1, twice_looked_up 9 call*1, twice_in_branches 16 call*2,
        twice_global 8 call*1, changed_global 14 call*3, stored_global 14 call*2, twice_through 8 call*1,
        changed_through 16 call*2, twice_counted 12 call*2""",
    ("inferred_calls", "vr4300"): "twice_computed 11 jal*1, twice_looked_up 15 jal*1, changed_global 24 jal*3",
    ("inferred_calls", "aarch64"): """twice_computed 4 bl*1, twice_looked_up 8 bl*1, changed_global 12 bl*3,
        changed_through 14 bl*2""",
    ("unwritten_objects", "x86_64"): """folded_number 1 leal, folded_element 1 movl, read_written 1, read_later 6,
        read_kept 1""",
    ("unwritten_objects", "aarch64"): """folded_number 1 add, folded_element 1 movz, folded_real 2 fmov,
        read_written 2 ldr""",
    ("unwritten_objects", "vr4300"): "folded_element 1 li, read_written 2 lw",
    ("forwarded_constants", "x86_64"): """add_twice 1 movl, add_through 1 movl, members 3 movl, around_branch 5,
        decides 2 movl""",
    ("forwarded_constants", "aarch64"): "add_twice 3 ldr*0, add_through 2 ldr*0, members 6 ldr*0, decides 4 ldr*0",
    ("forwarded_constants", "vr4300"): "add_twice 3 lw*0, add_through 2 lw*0, decides 4 lw*0",
}[Path(source).stem, target]

text = subprocess.run([cc, *OPTIONS, "-O2", "-fno-eval-calls", "-S", source, "-o", "-"],
                      capture_output=True, text=True, check=True).stdout
failures = []
for limit in LIMITS.split(","):
    name, most, *wanted = limit.split()
    body = re.search(rf"^{name}:\n(.*?)^\s*\.(?:size|end)\s+{name}\b", text, re.M | re.S)[1]
    words = [line.split()[0] for line in body.splitlines() if re.match(r"\s+[a-z]", line)]
    kept = [word for word in words if word not in ("retq", "ret", "blr", "jr", "nop")]
    counts = [(word.partition("*")[0], word.partition("*")[2]) for word in wanted]
    if len(kept) + body.count("\t.word") > int(most) or any(
            words.count(word) != int(times) if times else word not in kept for word, times in counts):
        failures.append(f"{name}: at most {most} {' '.join(wanted)}\n{body}")
print(*failures, sep="\n")
sys.exit(bool(failures))
