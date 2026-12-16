# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The required append leaves the next range in set 0. Sets 0 and 1
# both conflict, the latter with code outside this output section.
stable_object(advance start:32:17 pad:160:34 work:64:51 late:32:68 resident:32:85)
stable_object(advance-reverse resident:32:85 late:32:68 work:64:51 pad:160:34 start:32:17)
# On tiny-direct a 32-byte step costs 1000 * 32 / 256 = 125.
# Clearing both sets must save more than 250, even with padding to spare.
foreach(weight 1 250 251)
    file(WRITE "${out}/advance-${weight}.temporal"
         "temporal 1\npiece 0 1000 start\npiece 1 ${weight} late\npiece 2 1000 resident\npiece 3 800 work\npiece 4 5 pad\n"
         "edge 0 1 ${weight}\nedge 1 2 ${weight}\nedge 0 3 800\n")
endforeach()
set(early "/* cross-order-range \".text\" 0 0 224 */\n"
    "/* cross-order-slot 0 32 0 0 0 \"*(.text.start)\" */\n"
    "/* cross-order-slot 32 160 0 0 0 \"*(.text.pad)\" */\n"
    "/* cross-order-slot 192 32 0 0 0 \"*(.text.work)\" */\n")
set(late "/* cross-order-range \".text\" 1 224 256 */\n")
set(member "/* cross-order-slot 224 32 0 0 0 \"*(.text.late)\" */\n")
math(EXPR base "0x80004000 + 224")
temporal_seed(advance ${early} ${late} "/* cross-order-start ${base} 32 */\n" ${member})
temporal_seed(relative ${early} ${late} ${member})

function(advance name obj seed profile)
    set(order "${out}/${name}.order")
    file(WRITE "${out}/${name}.ld"
         "ENTRY(start)\nSECTIONS {\n"
         " .text 0x80004000 : { INCLUDE ${order} *(.text.start .text.pad .text.work) *(.text.late) }\n"
         " .other 0x80004220 : { *(.text.resident) }\n"
         " /DISCARD/ : { *(.text .data .bss .reginfo .MIPS.abiflags .pdr .gnu.attributes) }\n}\n")
    run_checked("${name}" "${LD}" -T "${out}/${name}.ld" "${out}/${obj}.o" "${model}" -march=tiny-direct
                "--temporal-profile=${out}/${profile}.temporal" "--print-section-order=${order}"
                "--section-order-seed=${out}/${seed}.seed" "--section-order-report=${out}/${name}.tsv"
                -o "${out}/${name}.elf" ${ARGN})
endfunction()

set(on --section-order-range-conflicts)
set(off --no-section-order-range-conflicts)
advance(disabled advance advance advance-251 ${on} ${off})
advance(priced advance advance advance-251 ${off} ${on})
advance(reversed advance-reverse advance advance-251 ${on})
advance(priced-relative advance relative advance-251 ${on})
foreach(weight 1 250)
    advance(compact-${weight} advance advance advance-${weight} ${on} --section-order-padding=224)
    expect_symbols("keep compact start" "${out}/compact-${weight}.elf" late=80004100)
endforeach()
file(WRITE "${out}/two.temporal" "temporal 1\npiece 0 1000 start\npiece 1 1 late\nedge 0 1 1\n")
advance(two-ways advance advance two ${on} -march=tiny-twoway)
expect_symbols("disable whole-range pricing" "${out}/disabled.elf" work=800040c0 late=80004100)
expect_symbols("no associativity overflow" "${out}/two-ways.elf" late=80004100)
foreach(name priced reversed priced-relative)
    expect_symbols("move clear of both sets" "${out}/${name}.elf" work=800040c0 late=80004140)
endforeach()
foreach(suffix order tsv)
    run_checked("stable range ${suffix}" "${CMAKE_COMMAND}" -E compare_files
                "${out}/priced.${suffix}" "${out}/reversed.${suffix}")
endforeach()
file(READ "${out}/priced.tsv" churn)
expect("price only base padding" "${churn}" "# start\t${base}\t[0-9]+\t96\t64")

# No room for a shift. The last range has no conflict at its original
# address, and the growing section itself is outside the measured pair.
file(WRITE "${out}/spill.temporal" "temporal 1\npiece 0 1000 start\npiece 1 1 late\nedge 0 1 1\n")
advance(spill advance advance spill ${on} --section-order-padding=0)
expect_symbols("prefer after the last range" "${out}/spill.elf" late=800040e0 work=80004100)
run_checked("consume spill" "${LD}" -T "${out}/spill.ld" "${out}/advance.o" -o "${out}/consume-spill.elf")
expect_symbols("consume spill" "${out}/consume-spill.elf" late=800040e0 work=80004100)
configure_file("${out}/spill.order" "${out}/again.seed" COPYONLY)
foreach(flag IN ITEMS on off)
    advance(again-${flag} advance again spill ${${flag}})
    foreach(suffix order elf)
        run_checked("spill reseed ${flag} ${suffix}" "${CMAKE_COMMAND}" -E compare_files
                    "${out}/spill.${suffix}" "${out}/again-${flag}.${suffix}")
    endforeach()
endforeach()

# Exposing fewer hot lines to unseen code cannot pay for padding.
file(WRITE "${out}/exposure.temporal" "temporal 1\npiece 0 1000 start\npiece 1 200 resident\n")
advance(exposure advance advance exposure ${on})
expect_symbols("unseen late code" "${out}/exposure.elf" late=80004100)

# Check each trial with the real script. The unconstrained optimum at
# 0x140 ends beyond the region. Set 1 costs less than set 0.
file(WRITE "${out}/limited.temporal"
     "temporal 1\npiece 0 1000 start\npiece 1 350 late\npiece 2 1000 resident\npiece 3 800 work\npiece 4 5 pad\n"
     "edge 0 1 350\nedge 1 2 150\nedge 0 3 800\n")
file(WRITE "${out}/limited.ld"
     "ENTRY(start)\nMEMORY { rom (rx) : ORIGIN = 0x80004000, LENGTH = 320 }\n"
     "SECTIONS { .text : { INCLUDE ${out}/limited.order *(.text.start .text.pad .text.work) *(.text.late) } >rom\n"
     " .other 0x80004220 : { *(.text.resident) }\n"
     " /DISCARD/ : { *(.text .data .bss .reginfo .MIPS.abiflags .pdr .gnu.attributes) }\n}\n")
run_checked("bounded range" "${LD}" -T "${out}/limited.ld" "${out}/advance.o" "${model}" -march=tiny-direct
            "--temporal-profile=${out}/limited.temporal" "--print-section-order=${out}/limited.order"
            "--section-order-seed=${out}/advance.seed" ${on} -o "${out}/limited.elf")
expect_symbols("reject region overflow" "${out}/limited.elf" late=80004120)

# The apparent set 1 conflict belongs to a mutually exclusive member
# of the same overlay. The conflict with start still matters.
file(WRITE "${out}/exclusive.ld"
     "ENTRY(start)\nSECTIONS { OVERLAY 0x80004000 : AT (0x80008000) {\n"
     " .text { INCLUDE ${out}/exclusive.order *(.text.start .text.pad .text.work) *(.text.late) }\n"
     " .swap { . += 32; *(.text.resident) } }\n"
     " /DISCARD/ : { *(.text .data .bss .reginfo .MIPS.abiflags .pdr .gnu.attributes) }\n}\n")
run_checked("exclusive members" "${LD}" -T "${out}/exclusive.ld" "${out}/advance.o" "${model}" -march=tiny-direct
            "--temporal-profile=${out}/advance-251.temporal" "--print-section-order=${out}/exclusive.order"
            "--section-order-seed=${out}/advance.seed" ${on} -o "${out}/exclusive.elf")
expect_symbols("exclusive overlay peer" "${out}/exclusive.elf" resident=80004020 late=80004120)

# The trial anchor used for a relative seed must remain output-relative.
configure_file("${out}/priced-relative.order" "${out}/moved.seed" COPYONLY)
file(READ "${out}/priced-relative.tsv" changes)
expect("relative change at final offset" "${changes}" "moved\tprefix\t224\t32\t[^\t]+\t320\t32")
foreach(flag IN ITEMS on off)
    advance(moved-${flag} advance moved advance-251 ${${flag}})
    foreach(suffix order elf)
        run_checked("relative reseed ${flag} ${suffix}" "${CMAKE_COMMAND}" -E compare_files
                    "${out}/priced-relative.${suffix}" "${out}/moved-${flag}.${suffix}")
    endforeach()
endforeach()

# A third tag in a mutually exclusive member cannot push a resident
# pair over the two-way limit, even when all three map to set zero.
file(READ "${out}/exclusive.ld" exclusive)
string(REPLACE "exclusive.order" "two-overlay.order" exclusive "${exclusive}")
string(REPLACE ". += 32;" ". += 128;" exclusive "${exclusive}")
file(WRITE "${out}/two-overlay.ld" "${exclusive}")
file(WRITE "${out}/two-overlay.temporal"
     "temporal 1\npiece 0 1000 start\npiece 1 1 late\npiece 2 1000 resident\nedge 0 1 1\n")
run_checked("exclusive tags" "${LD}" -T "${out}/two-overlay.ld" "${out}/advance.o" "${model}" -march=tiny-twoway
            "--temporal-profile=${out}/two-overlay.temporal" "--print-section-order=${out}/two-overlay.order"
            "--section-order-seed=${out}/advance.seed" ${on} -o "${out}/two-overlay.elf")
expect_symbols("exclusive associativity" "${out}/two-overlay.elf" resident=80004080 late=80004100)

# A 200-unit saving pays for one step, but not the extra line charged
# when that step would also displace the following seed slot.
stable_object(following start:32:17 fill:224:34 late:32:51 tail:32:68)
file(WRITE "${out}/following.temporal" "temporal 1\npiece 0 1000 start\npiece 1 200 late\nedge 0 1 200\n")
foreach(offset 288 320)
    math(EXPR end "${offset} + 32")
    math(EXPR at "0x80004000 + ${offset}")
    temporal_seed(following-${offset} ${late} "/* cross-order-start ${base} 32 */\n" ${member}
        "/* cross-order-range \".text\" 2 ${offset} ${end} */\n"
        "/* cross-order-start ${at} 32 */\n"
        "/* cross-order-slot ${offset} 32 0 0 0 \"*(.text.tail)\" */\n")
    temporal_update(following-${offset} following following-${offset} following
                    "*(.text.start .text.fill) *(.text.late) *(.text.tail)" ${on})
endforeach()
expect_symbols("charge displaced slot" "${out}/following-288.elf" late=80004100 tail=80004120)
expect_symbols("step fits in gap" "${out}/following-320.elf" late=80004120 tail=80004140)

# The range still fits. The smaller body conflicts in set 0, then
# set 1. Only its own released bytes are available for a shift.
stable_object(shrink start:32:17 next:32:34 work:32:51 tail:32:68)
file(WRITE "${out}/shrink.temporal"
     "temporal 1\npiece 0 1000 start\npiece 1 500 next\npiece 2 1000 work\nedge 0 2 500\nedge 1 2 200\n")
foreach(size 32 64 96)
    temporal_seed(shrink-${size} "/* cross-order-range \".text\" 0 0 384 */\n"
        "/* cross-order-slot 0 32 0 0 0 \"*(.text.start)\" */\n"
        "/* cross-order-slot 32 32 0 0 0 \"*(.text.next)\" */\n"
        "/* cross-order-slot 256 ${size} 0 0 0 \"*(.text.work)\" */\n"
        "/* cross-order-slot 352 32 0 0 0 \"*(.text.tail)\" */\n")
    temporal_update(shrink-${size} shrink shrink-${size} shrink "*(.text.*)" ${on} --section-order-padding=0)
endforeach()
expect_symbols("preserve unchanged slot" "${out}/shrink-32.elf" work=80004100 tail=80004160)
expect_symbols("stay within old size" "${out}/shrink-64.elf" work=80004120 tail=80004160)
expect_symbols("clear both sets" "${out}/shrink-96.elf" work=80004140 tail=80004160)
temporal_update(shrink-off shrink shrink-96 shrink "*(.text.*)" ${off})
temporal_update(shrink-ways shrink shrink-96 shrink "*(.text.*)" ${on} -march=tiny-twoway)
temporal_update(shrink-tie shrink shrink-96 reuse "*(.text.*)" ${on})
expect_symbols("disabled shift" "${out}/shrink-off.elf" work=80004100)
expect_symbols("associative cache" "${out}/shrink-ways.elf" work=80004100)
expect_symbols("prefer smaller shift" "${out}/shrink-tie.elf" work=80004120)
configure_file("${out}/shrink-96.order" "${out}/shrunk.seed" COPYONLY)
temporal_update(shrunk shrink shrunk shrink "*(.text.*)" ${on})
foreach(suffix order elf)
    run_checked("shrink reseed ${suffix}" "${CMAKE_COMMAND}" -E compare_files
                "${out}/shrink-96.${suffix}" "${out}/shrunk.${suffix}")
endforeach()
