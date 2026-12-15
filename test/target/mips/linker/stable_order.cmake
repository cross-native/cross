# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

set(out "${OUTPUT}/stable")
file(MAKE_DIRECTORY "${out}")

function(stable_object name)
    set(assembly ".set noreorder\n")
    foreach(spec IN LISTS ARGN)
        string(REPLACE ":" ";" fields "${spec}")
        list(GET fields 0 function)
        list(GET fields 1 size)
        list(GET fields 2 byte)
        string(APPEND assembly ".section .text.${function},\"ax\",@progbits\n.balign 4\n"
               ".globl ${function}\n.type ${function}, @function\n${function}:\n.space ${size}, ${byte}\n"
               ".size ${function}, . - ${function}\n")
    endforeach()
    file(WRITE "${out}/${name}.s" "${assembly}")
    run_checked("assemble ${name}" "${AS}" -target mips-unknown-elf "${out}/${name}.s"
                -o "${out}/${name}.o")
endfunction()

function(stable_profile name rename first second)
    file(WRITE "${out}/${name}.prof"
         "start:4000:1\n 1: 200 ${rename}:100 grow:100 follower:${first} old:100 added:100\n"
         "${rename}:600:100\ngrow:500:100\nold:300:100\nadded:300:100\n"
         "follower:500:100\nother:3500:1\n 1: 100 follower:${second}\n")
endfunction()

function(stable_link name object profile)
    set(order "${out}/${name}.order")
    set(script "${out}/${name}.ld")
    file(WRITE "${script}"
         "ENTRY(start)\nSECTIONS {\n  . = 0x80004000;\n"
         "  .text : { INCLUDE ${order} *(.text.*) }\n"
         "  /DISCARD/ : { *(.text .data .bss .reginfo .MIPS.abiflags .pdr .gnu.attributes) }\n}\n")
    run_checked("${name}" "${LD}" -T "${script}" "${out}/${object}.o"
                "--sample-profile=${out}/${profile}.prof" "--print-section-order=${order}"
                --section-order-slack=32 --section-order-reserve=0 "--section-order-report=${out}/${name}.tsv"
                -o "${out}/${name}.elf" ${ARGN})
endfunction()

stable_object(original start:16:17 kept:16:34 old:16:51 follower:16:68 grow:16:85 other:16:102)
stable_object(edit start:16:17 renamed:16:34 follower:16:68 grow:28:85 other:16:102 added:12:119)
stable_object(overflow start:16:17 renamed:16:34 follower:16:68 grow:80:85 other:16:102 added:12:119)
stable_profile(original kept 51 49)
stable_profile(edit renamed 49 51)
stable_profile(retuned renamed 5 95)
file(WRITE "${out}/legacy.order"
    "/* .text: legacy.ld:3 */\n*(.text.start)\n*(.text.kept)\n*(.text.old)\n"
    "*(.text.follower)\n*(.text.grow)\n*(.text.other)\n")

stable_link(seed original original "--section-order-seed=${out}/legacy.order")
expect_symbols("stable seed" "${out}/seed.elf" start=80004000 kept=80004010 old=80004020
               follower=80004030 grow=80004040 other=80004070)

stable_link(edit edit edit "--section-order-seed=${out}/seed.order")
expect_symbols("stable edit" "${out}/edit.elf" start=80004000 renamed=80004010 added=80004020
               follower=80004030 grow=80004040 other=80004070)
file(READ "${out}/edit.tsv" churn)
expect("stable rename" "${churn}" "renamed\trenamed\t16\t16\t[^\t]*kept[^\t]*\t16\t16\t")
expect("stable remove" "${churn}" "removed\tremoved\t32\t16\t[^\t]*old[^\t]*\t-\t-\t-")
expect("stable add" "${churn}" "added\tnew\t-\t-\t-\t32\t12\t[^\t]*added[^\t]*")
expect("stable resize" "${churn}" "resized\tsize\t64\t16\t[^\t]*grow[^\t]*\t64\t28\t")
if(churn MATCHES "\nmoved\t")
    message(FATAL_ERROR "the minor profile change or in-slot growth moved code: ${churn}")
endif()

stable_link(edit-repeat edit edit "--section-order-seed=${out}/seed.order")
foreach(suffix order elf tsv)
    file(SHA256 "${out}/edit.${suffix}" first)
    file(SHA256 "${out}/edit-repeat.${suffix}" second)
    if(NOT first STREQUAL second)
        message(FATAL_ERROR "seeded ${suffix} differs between identical links")
    endif()
endforeach()
stable_link(edit-reseed edit edit "--section-order-seed=${out}/edit.order")
file(READ "${out}/edit-reseed.tsv" churn)
if(churn MATCHES "\n(moved|added|removed|renamed|resized)\t")
    message(FATAL_ERROR "identical inputs churned after adopting the new seed: ${churn}")
endif()

# A seed that spells the same sections with literal selectors keeps every
# slot and reports only the respelling.
file(READ "${out}/seed.order" literal)
foreach(name start kept old follower grow other)
    string(REPLACE "source(\\\"${name}\\\")" ".text.${name}" literal "${literal}")
    string(REPLACE "source(\"${name}\")" ".text.${name}" literal "${literal}")
endforeach()
file(WRITE "${out}/literal.order" "${literal}")
stable_link(respelled original original "--section-order-seed=${out}/literal.order")
expect_symbols("respelled seed" "${out}/respelled.elf" start=80004000 kept=80004010 old=80004020
               follower=80004030 grow=80004040 other=80004070)
file(READ "${out}/respelled.tsv" churn)
expect("stable respelling" "${churn}"
       "respelled\tsource\t16\t16\t[^\t]*text\\.kept[^\t]*\t16\t16\t[^\t]*source[^\t]*kept")
if(churn MATCHES "\n(moved|added|removed|renamed|resized)\t")
    message(FATAL_ERROR "a respelled seed churned: ${churn}")
endif()

stable_link(retuned edit retuned "--section-order-seed=${out}/edit.order")
expect_symbols("stable profile change" "${out}/retuned.elf" follower=80004080 other=80004070)
file(READ "${out}/retuned.tsv" churn)
expect("stable profile move" "${churn}" "moved\tprofile\t48\t16\t[^\t]*follower[^\t]*\t128\t16\t")

stable_link(overflow overflow edit "--section-order-seed=${out}/edit.order")
expect_symbols("stable overflow" "${out}/overflow.elf" other=80004070 grow=800040a0)
file(READ "${out}/overflow.tsv" churn)
expect("stable overflow reason" "${churn}" "moved\tsize-or-alignment\t64\t28\t[^\t]*grow[^\t]*\t160\t80\t")

# Growth that exhausts its home can use an unrelated cluster's reserve.
# A caller prefers that cluster to an earlier hole, then an unconnected
# addition takes the first remaining hole.
stable_object(holes start:16:17 kept:28:34 old:16:51 follower:16:68 grow:44:85
              other:16:102 caller:4:119 unconnected:12:136)
file(READ "${out}/original.prof" holes_profile)
file(WRITE "${out}/holes.prof" "${holes_profile}caller:10:1\n 1: 10 other:10\n")
stable_link(holes holes holes "--section-order-seed=${out}/seed.order")
expect_symbols("weighted and unconnected holes" "${out}/holes.elf" kept=80004080 caller=8000409c
               unconnected=80004010 grow=80004040 other=80004070)
file(READ "${out}/holes.tsv" churn)
expect("existing capacity used" "${churn}" "# capacity\t2\t")

# The reserve of a cluster appended in this link is available to its caller.
stable_object(join start:16:17 renamed:16:34 follower:16:68 grow:80:85 other:16:102 added:12:119 caller:24:136)
file(READ "${out}/edit.prof" join_profile)
file(WRITE "${out}/join.prof" "${join_profile}caller:10:1\n 1: 10 grow:10\n")
stable_link(join join join "--section-order-seed=${out}/edit.order")
expect_symbols("new cluster reserve" "${out}/join.elf" grow=800040a0 caller=800040f0)

# A fresh generation omits the seed and can overwrite its existing INCLUDE.
file(WRITE "${out}/refreshed.order" "stale order\n")
stable_link(refreshed edit edit)
file(READ "${out}/refreshed.order" refreshed)
expect("fresh stable order" "${refreshed}" "^/\\* cross-order-v1 \\*/")
file(READ "${out}/refreshed.tsv" churn)
if(churn MATCHES "\n(moved|added|removed|renamed|resized)\t")
    message(FATAL_ERROR "refresh compared against a seed: ${churn}")
endif()

run_checked("consume stable fragment" "${LD}" -T "${out}/edit.ld" "${out}/edit.o" -o "${out}/consumed.elf")
expect_symbols("consumed stable edit" "${out}/consumed.elf" renamed=80004010 added=80004020 grow=80004040 other=80004070)
if(GNU_LD)
    gnu_order_script("${out}/edit.ld" "${out}/edit.order" "${out}/consumed-gnu.ld")
    run_checked("consume stable fragment in GNU ld" "${GNU_LD}" -EB -T "${out}/consumed-gnu.ld" "${out}/edit.o"
                -o "${out}/consumed-gnu.elf")
    same_as_gnu("stable fragment GNU ld" "${out}/consumed.elf" "${out}/consumed-gnu.elf")
endif()

# A removal can alter the distribution of the surviving call edges even
# though the profile itself is the same.
stable_object(removal start:16:17 follower:16:68 grow:16:85 other:16:102)
stable_link(removal removal original "--section-order-seed=${out}/seed.order")
expect_symbols("same profile after removals" "${out}/removal.elf" follower=80004030
               grow=80004040 other=80004070)

# Growth reuses the trailing gap and advances the following range by a cache period.
stable_object(split-before start:16:17 grow:16:85 late_a:16:34 late_b:16:51)
stable_object(split-after start:16:17 grow:80:85 late_a:16:34 late_b:16:51)
file(WRITE "${out}/split.prof" "start:200:1\ngrow:180:1\nlate_a:200:1\nlate_b:180:1\n")
file(WRITE "${out}/split-legacy.order" "*(.text.start)\n*(.text.grow)\n*(.text.late_a)\n*(.text.late_b)\n")
set(split_seed "${out}/split-legacy.order")
foreach(pass before after)
    set(order "${out}/split-${pass}.order")
    file(WRITE "${out}/split.ld"
         "ENTRY(start)\nSECTIONS {\n  . = 0x80004000;\n"
         "  .text : { INCLUDE ${order} *(.text.start .text.grow) *(.text.late*) }\n"
         "  /DISCARD/ : { *(.text .data .bss .reginfo .MIPS.abiflags .pdr .gnu.attributes) }\n}\n")
    run_checked("split ${pass}" "${LD}" -T "${out}/split.ld" "${out}/split-${pass}.o" "${model}"
                -march=tiny-direct "--sample-profile=${out}/split.prof" "--print-section-order=${order}"
                "--section-order-seed=${split_seed}" --section-order-reserve=0 --section-order-padding=0
                "--section-order-report=${out}/split-${pass}.tsv"
                -o "${out}/split-${pass}.elf")
    if(pass STREQUAL before)
        # This case exercises the cache padding policy of a prior v1
        # fragment whose slots were relative to the output section.
        file(READ "${order}" relative)
        string(REGEX REPLACE "/\\* cross-order-start [^\n]*\n" "" relative "${relative}")
        set(split_seed "${out}/split-before-relative.order")
        file(WRITE "${split_seed}" "${relative}")
    endif()
endforeach()
expect_symbols("second description before" "${out}/split-before.elf" late_a=80004020 late_b=80004030)
expect_symbols("second description after" "${out}/split-after.elf" grow=80004010 late_a=80004120 late_b=80004130)
file(READ "${out}/split-after.tsv" churn)
expect("stable prefix reason" "${churn}" "moved\tprefix\t32\t16\t[^\t]*late_a[^\t]*\t288\t16\t")

# Use the same seed and section names with different heat and displacement
# costs. The end of the 79-byte body rounds up to four-byte alignment.
stable_object(split-unaligned start:16:17 grow:79:85 late_a:16:34 late_b:16:51)
stable_object(split-near start:16:17 grow:252:85 late_a:16:34 late_b:16:51)
file(WRITE "${out}/low.prof" "start:200:1\ngrow:180:1\nlate_a:5:1\nlate_b:3:1\n")
file(WRITE "${out}/none.prof" "start:200:1\ngrow:180:1\n")
foreach(case "unaligned;none;80004060" "unaligned;low;80004060" "near;low;8000410c" "near;none;8000410c")
    list(GET case 0 object)
    list(GET case 1 profile)
    list(GET case 2 address)
    run_checked("split ${object} ${profile}" "${LD}" -T "${out}/split.ld" "${out}/split-${object}.o" "${model}"
                -march=tiny-direct "--sample-profile=${out}/${profile}.prof" "--print-section-order=${order}"
                "--section-order-seed=${split_seed}" --section-order-padding=0 -o "${out}/split-cost.elf")
    expect_symbols("split ${object} ${profile}" "${out}/split-cost.elf" late_a=${address})
endforeach()

# The total of the range offset and the old end can exceed the address
# space even when the range itself fits and needs no displacement.
set(high_seed "${out}/split-legacy.order")
foreach(pass first repeat)
    set(order "${out}/high-${pass}.order")
    file(WRITE "${out}/high.ld"
         "ENTRY(start)\nSECTIONS {\n  .text 0xffff8000 : { . = 20480; INCLUDE ${order} *(.text.*) }\n"
         "  /DISCARD/ : { *(.text .data .bss .reginfo .MIPS.abiflags .pdr .gnu.attributes) }\n}\n")
    run_checked("high stable ${pass}" "${LD}" -T "${out}/high.ld" "${out}/split-before.o"
                "--sample-profile=${out}/split.prof" "--print-section-order=${order}"
                "--section-order-seed=${high_seed}" --section-order-reserve=0 -o "${out}/high.elf")
    set(high_seed "${order}")
endforeach()
expect_symbols("high stable range" "${out}/high.elf" start=ffffd000 late_b=ffffd030)

set(cli "${LD}" -T "${out}/refreshed.ld" "${out}/edit.o" "--sample-profile=${out}/edit.prof")
set(print "--print-section-order=${out}/refreshed.order")
run_checked("explicit zero stable slack" ${cli} ${print} --section-order-slack=0 -o "${out}/zero.elf")
file(READ "${out}/refreshed.order" zero_order)
expect("explicit zero stable slack" "${zero_order}" "^/\\* cross-order-v1 \\*/")
run_checked("default zero stable slack" ${cli} ${print} "--section-order-report=${out}/zero.tsv" -o "${out}/zero.elf")
expect_file("default zero stable slack" "${out}/refreshed.order" "${zero_order}")
run_failing("stable options without print" ${cli} --section-order-slack=0 -o "${out}/bad.elf")
expect("stable options without print" "${run_stderr}" "stable section order options require --print-section-order")
run_failing("missing stable seed" ${cli} ${print}
            "--section-order-seed=${out}/missing.order" -o "${out}/bad.elf")
expect("missing stable seed" "${run_stderr}" "cannot read section order seed")
foreach(slack -1 4294967296 16x)
    run_failing("invalid stable slack ${slack}" ${cli} ${print}
                "--section-order-slack=${slack}" -o "${out}/bad.elf")
    expect("invalid stable slack ${slack}" "${run_stderr}" "--section-order-slack expects a byte count")
endforeach()

# Seeded links use measured cross-section reuse even without call weights.
#
# A second description has to see the same starting layout when the link
# also saves an order. Equal-size fillers span two objects to exercise ties
# in either command-line order. Conflicts span both descriptions.
stable_object(shared_a main:160:17 lead:112:34 one:128:51 work:192:68 late:64:85 two:80:102)
stable_object(shared_b side:128:119 three:112:136)
file(WRITE "${out}/shared.temporal"
     "temporal 1\npiece 0 300 main\npiece 1 200 lead\npiece 2 100 work\npiece 3 75 late\n"
     "edge 0 1 200\nedge 0 2 500\nedge 0 3 200\n")
file(WRITE "${out}/shared.ld"
     "ENTRY(main)\nSECTIONS { . = 0x80004000;\n"
     "  .text : { INCLUDE ${out}/shared.order *(.text.main .text.lead .text.one .text.side) *(.text.*) }\n"
     "  /DISCARD/ : { *(.text .data .bss .reginfo .MIPS.abiflags .pdr .gnu.attributes) }\n}\n")
set(shared "${LD}" -T "${out}/shared.ld" "${model}" -march=tiny-direct
           "--temporal-profile=${out}/shared.temporal")
set(shared_positions one=80004000 main=80004080 lead=80004120 side=80004190
                     two=80004210 work=80004260 late=80004320 three=80004360)
foreach(inputs forward reverse)
    set(objects "${out}/shared_a.o" "${out}/shared_b.o")
    if(inputs STREQUAL reverse)
        list(REVERSE objects)
    endif()
    file(WRITE "${out}/shared.order" "")
    run_checked("plain temporal ${inputs}" ${shared} ${objects} -o "${out}/shared-plain-${inputs}.elf")
    expect_symbols("plain temporal ${inputs}" "${out}/shared-plain-${inputs}.elf" ${shared_positions})
    run_checked("ordinary temporal fragment ${inputs}" ${shared} ${objects}
                "--print-section-order=${out}/shared.order" -o "${out}/shared-ordinary-${inputs}.elf")
    file(STRINGS "${out}/shared.order" ordinary_scores REGEX "cache interference score")
    if(NOT ordinary_scores STREQUAL "/* cache interference score = 2700 */;/* cache interference score = 2500 */")
        message(FATAL_ERROR "ordinary temporal scores ${inputs}: ${ordinary_scores}")
    endif()
    expect_symbols("ordinary temporal fragment ${inputs}" "${out}/shared-ordinary-${inputs}.elf" ${shared_positions})
    run_checked("fresh temporal fragment ${inputs}" ${shared} ${objects}
                "--print-section-order=${out}/shared.order" --section-order-slack=0 --section-order-reserve=0
                -o "${out}/shared-fresh-${inputs}.elf")
    expect_symbols("fresh temporal fragment ${inputs}" "${out}/shared-fresh-${inputs}.elf" ${shared_positions})
    file(STRINGS "${out}/shared.order" fresh_scores REGEX "cache interference score")
    if(NOT fresh_scores STREQUAL ordinary_scores)
        message(FATAL_ERROR "fresh temporal scores ${inputs}: ${fresh_scores}, expected ${ordinary_scores}")
    endif()
    if(inputs STREQUAL forward)
        file(READ "${out}/shared.order" shared_fragment)
        file(WRITE "${out}/shared.seed" "${shared_fragment}")
    endif()
    expect_file("fresh temporal fragment ${inputs}" "${out}/shared.order" "${shared_fragment}")
    run_checked("seeded temporal fragment ${inputs}" ${shared} ${objects} "--print-section-order=${out}/shared.order"
                "--section-order-seed=${out}/shared.seed" -o "${out}/shared-seeded-${inputs}.elf")
    expect_symbols("seeded temporal fragment ${inputs}" "${out}/shared-seeded-${inputs}.elf" ${shared_positions})
    expect_file("seeded temporal fragment ${inputs}" "${out}/shared.order" "${shared_fragment}")
endforeach()

# Two independently anchored ranges follow a growing output section, with
# an unaligned prefix in the first range's output section.
stable_object(anchors start:32:17 peer:32:34 late_a:32:51 late_b:32:68)
file(READ "${out}/anchors.s" assembly)
string(REPLACE ".balign 4" ".balign 32" assembly "${assembly}")
file(WRITE "${out}/anchors.s" "${assembly}")
run_checked("assemble aligned ranges" "${AS}" -target mips-unknown-elf "${out}/anchors.s" -o "${out}/anchors.o")
file(WRITE "${out}/anchors.ld"
     "ENTRY(start)\nSECTIONS { . = 0x80005000;\n"
     "  .data : { . += prefix_bytes; }\n"
     "  .text : { . += 3; INCLUDE ${out}/anchors.order *(.text.start .text.peer) *(.text.late*) }\n"
     "  /DISCARD/ : { *(.text .data .bss .reginfo .MIPS.abiflags .pdr .gnu.attributes) }\n}\n")
file(WRITE "${out}/anchors.prof" "start:200:1\npeer:100:1\nlate_a:200:1\nlate_b:100:1\n")
set(anchors "${LD}" -T "${out}/anchors.ld" "${out}/anchors.o")
set(anchor_flags "--sample-profile=${out}/anchors.prof" "--print-section-order=${out}/anchors.order"
                 "--section-order-report=${out}/anchors.tsv")
foreach(case "fresh;32;80005080;800050a0;80005100;80005120;0;93"
             "grow;96;80005080;800050a0;80005100;80005120;0;29"
             "overflow;128;800050a0;800050c0;80005100;80005120;32;29"
             "shrink;0;80005080;800050a0;80005100;80005120;0;125"
             "refresh;128;800050e0;80005100;80005160;80005180;0;93")
    list(GET case 0 name)
    list(GET case 1 length)
    list(GET case 2 first)
    list(GET case 3 second)
    list(GET case 4 third)
    list(GET case 5 fourth)
    list(GET case 6 advance)
    list(GET case 7 reserve_left)
    set(seed_args)
    if(NOT name MATCHES "^(fresh|refresh)$")
        set(seed_args "--section-order-seed=${out}/anchors.seed")
    endif()
    run_checked("write anchored range ${name}" ${anchors} "--defsym=prefix_bytes=${length}"
                ${anchor_flags} ${seed_args} -o "${out}/anchored.elf")
    expect_symbols("anchored range ${name}" "${out}/anchored.elf"
                   start=${first} peer=${second} late_a=${third} late_b=${fourth})
    file(READ "${out}/anchors.tsv" churn)
    expect("range start churn ${name}" "${churn}" "# start\t[0-9-]+\t[0-9]+\t${advance}\t${reserve_left}\n")
    if(churn MATCHES "\nmoved\t")
        message(FATAL_ERROR "a range displacement was reported as a slot move: ${churn}")
    endif()
    if(name STREQUAL fresh)
        configure_file("${out}/anchors.order" "${out}/anchors.seed" COPYONLY)
    endif()
    run_checked("consume anchored range ${name}" ${anchors} "--defsym=prefix_bytes=${length}"
                -o "${out}/anchor-consumed.elf")
    run_checked("anchored consume identity ${name}" "${CMAKE_COMMAND}" -E compare_files
                "${out}/anchored.elf" "${out}/anchor-consumed.elf")
endforeach()
run_checked("round custom reserve" ${anchors} --defsym=prefix_bytes=32 ${anchor_flags}
            --section-order-reserve=1 -o "${out}/anchored-custom.elf")
expect_symbols("round custom reserve" "${out}/anchored-custom.elf"
               start=80005060 peer=80005080 late_a=800050c0 late_b=800050e0)
if(GNU_LD)
    gnu_order_script("${out}/anchors.ld" "${out}/anchors.order" "${out}/anchors-gnu.ld")
    run_checked("GNU consume absolute range" "${GNU_LD}" -EB -T "${out}/anchors-gnu.ld"
                --defsym=prefix_bytes=32 "${out}/anchors.o" -o "${out}/anchors-gnu.elf")
    expect_symbols("GNU consume absolute range" "${out}/anchors-gnu.elf"
                   start=80005060 peer=80005080 late_a=800050c0 late_b=800050e0)
endif()
run_checked("packed range" ${anchors} --defsym=prefix_bytes=32 ${anchor_flags} --section-order-reserve=0
            -o "${out}/anchors-packed.elf")
configure_file("${out}/anchors.order" "${out}/anchors-packed.seed" COPYONLY)
expect_symbols("packed range" "${out}/anchors-packed.elf" start=80005040 peer=80005060)
run_checked("keep packed range after shrinkage" ${anchors} --defsym=prefix_bytes=0 ${anchor_flags}
            "--section-order-seed=${out}/anchors-packed.seed" -o "${out}/anchors-packed-shrink.elf")
expect_symbols("kept packed range" "${out}/anchors-packed-shrink.elf" start=80005040 peer=80005060)
run_failing("invalid range reserve" ${anchors} --defsym=prefix_bytes=32 ${anchor_flags}
            --section-order-reserve=-1 -o "${out}/bad.elf")
expect("invalid range reserve" "${run_stderr}" "--section-order-reserve expects a byte count")

# A manually constructed seed can offer gaps without assigning every input.
function(temporal_seed name)
    file(WRITE "${out}/${name}.seed" "/* cross-order-v1 */\n/* cross-order-profile 0 */\n" ${ARGN})
endfunction()

function(temporal_update name object seed profile patterns)
    set(order "${out}/${name}.order")
    set(script "${out}/${name}.ld")
    file(WRITE "${script}"
         "ENTRY(start)\nSECTIONS {\n  . = 0x80004000;\n"
         "  .text : { INCLUDE ${order} ${patterns} }\n"
         "  /DISCARD/ : { *(.text .data .bss .reginfo .MIPS.abiflags .pdr .gnu.attributes) }\n}\n")
    run_checked("${name}" "${LD}" -T "${script}" "${out}/${object}.o" "${model}" -march=tiny-direct
                "--temporal-profile=${out}/${profile}.temporal" "--print-section-order=${order}"
                "--section-order-seed=${out}/${seed}.seed" "--section-order-report=${out}/${name}.tsv"
                -o "${out}/${name}.elf" ${ARGN})
endfunction()

file(WRITE "${out}/reuse.temporal" "temporal 1\npiece 0 100 \"start\"\npiece 1 100 \"work\"\nedge 0 1 100\n")
stable_object(gap start:32:17 fill:224:34 work:32:51)
stable_object(gap-reversed work:32:51 fill:224:34 start:32:17)
set(anchor "/* cross-order-slot 0 32 0 0 0 \"*(.text.start)\" */\n"
           "/* cross-order-slot 32 224 0 0 0 \"*(.text.fill)\" */\n")
temporal_seed(gap "/* cross-order-range \".text\" 0 0 256 288 320 */\n" ${anchor})
temporal_update(gap gap gap reuse "*(.text.*)")
expect_symbols("seeded cleaner gap" "${out}/gap.elf" start=80004000 work=80004120)
temporal_update(gap-reversed gap-reversed gap reuse "*(.text.*)")
expect_symbols("reversed seeded cleaner gap" "${out}/gap-reversed.elf" start=80004000 work=80004120)
foreach(suffix order tsv)
    file(SHA256 "${out}/gap.${suffix}" first)
    file(SHA256 "${out}/gap-reversed.${suffix}" second)
    if(NOT first STREQUAL second)
        message(FATAL_ERROR "reversing section input order changed seeded ${suffix}")
    endif()
endforeach()

# Two missing members compete for the free sets. The first goes in
# set 1. The second can either collide with it or with the seed in set 0.
stable_object(compete start:32:17 fill:192:34 peer:32:51 work:32:68)
file(WRITE "${out}/compete.temporal"
     "temporal 1\npiece 0 200 \"start\"\npiece 1 200 \"peer\"\npiece 2 200 \"work\"\n"
     "edge 0 1 200\nedge 0 2 30\nedge 1 2 10\n")
temporal_seed(compete
    "/* cross-order-range \".text\" 0 0 256 320 */\n"
    "/* cross-order-slot 0 32 0 0 0 \"*(.text.start)\" */\n"
    "/* cross-order-slot 64 192 0 0 0 \"*(.text.fill)\" */\n")
temporal_update(compete compete compete compete "*(.text.*)" --section-order-padding=0)
expect_symbols("avoid a second mover in the same set" "${out}/compete.elf"
               start=80004000 fill=80004040 peer=80004020 work=80004100)
configure_file("${out}/compete.order" "${out}/compete-stable.seed" COPYONLY)
temporal_update(compete-stable compete compete-stable compete "*(.text.*)" --section-order-padding=0)
expect_symbols("fitting sections retain their homes" "${out}/compete-stable.elf"
               start=80004000 fill=80004040 peer=80004020 work=80004100)

# The first fitting gap can hold two copies of the unmeasured section.
# Only the front would evict the entry point. A smaller gap keeps first fit.
stable_object(unmeasured start:32:17 fill:224:34 work:64:51)
file(WRITE "${out}/unmeasured.temporal" "temporal 1\npiece 0 100 start\n")
foreach(limit 352 384)
    math(EXPR end "${limit} + 32")
    temporal_seed(unmeasured-${limit}
        "/* cross-order-range \".text\" 0 0 256 ${limit} ${end} */\n"
        "/* cross-order-slot 0 32 0 0 0 \"*(.text.start)\" */\n"
        "/* cross-order-slot 32 224 0 0 0 \"*(.text.fill)\" */\n"
        "/* cross-order-slot ${limit} 32 2 0 0 \"*(.text.work)\" */\n")
    temporal_update(unmeasured-${limit} unmeasured unmeasured-${limit} unmeasured "*(.text.*)"
                    --section-order-padding=0)
endforeach()
expect_symbols("unmeasured overlapping placements" "${out}/unmeasured-352.elf" work=80004100)
expect_symbols("unmeasured disjoint placements" "${out}/unmeasured-384.elf" work=80004140)

# A forced append crosses the next absolute start even at zero padding.
# The predicted shift is two lines. Only a projection from a smaller
# body gives back one line of discretionary padding.
stable_object(projected start:64:17 pad:192:34 work:96:51 fill:224:68 late:16:85)
math(EXPR projected_origin "0x80004000")
math(EXPR projected_next "0x80004200")
temporal_seed(projected
    "/* cross-order-range \".text\" 0 0 512 */\n"
    "/* cross-order-start ${projected_origin} 4 */\n"
    "/* cross-order-slot 0 64 0 0 0 \"*(.text.start)\" */\n"
    "/* cross-order-slot 64 192 0 0 0 \"*(.text.pad)\" */\n"
    "/* cross-order-slot 256 32 0 0 0 \"*(.text.work)\" */\n"
    "/* cross-order-slot 288 224 0 0 0 \"*(.text.fill)\" */\n"
    "/* cross-order-range \".text\" 1 512 528 */\n"
    "/* cross-order-start ${projected_next} 4 */\n"
    "/* cross-order-slot 512 16 0 0 0 \"*(.text.late)\" */\n")
foreach(body 32 96)
    file(WRITE "${out}/projected-${body}.temporal"
         "temporal 1\npiece 0 200 start\npiece 1 200 work\nrelative 1 ${body} 0 16\nedge 0 1 200\n")
    temporal_update(projected-${body} projected projected projected-${body}
                    "*(.text.start .text.pad .text.work .text.fill) *(.text.late)" --section-order-padding=64)
endforeach()
expect_symbols("reclaim a projected shift" "${out}/projected-32.elf" work=80004220 late=80004280)
expect_symbols("keep the measured shift" "${out}/projected-96.elf" work=80004240 late=800042a0)
temporal_update(projected-tight projected projected projected-32
                "*(.text.start .text.pad .text.work .text.fill) *(.text.late)" --section-order-padding=0)
expect_symbols("mandatory growth stays intact" "${out}/projected-tight.elf" work=80004200 late=80004260)

temporal_seed(append "/* cross-order-range \".text\" 0 0 256 */\n" ${anchor})
temporal_update(append gap append reuse "*(.text.*)")
expect_symbols("seeded shifted append" "${out}/append.elf" start=80004000 work=80004120)
temporal_update(append-tight gap append reuse "*(.text.*)" --section-order-padding=31)
expect_symbols("the line shift exceeds the budget" "${out}/append-tight.elf" work=80004100)
temporal_update(append-budget gap append reuse "*(.text.*)" --section-order-padding 32)
expect_symbols("large interference gain buys exactly one line" "${out}/append-budget.elf" work=80004120)
temporal_update(append-zero gap append reuse "*(.text.*)" --section-order-padding=0)
expect_symbols("zero budget allows a compact append" "${out}/append-zero.elf" work=80004100)
run_checked("consume temporal update" "${LD}" -T "${out}/append.ld" "${out}/gap.o" -o "${out}/append-use.elf")
expect_symbols("consumed temporal update" "${out}/append-use.elf" start=80004000 work=80004120)

file(WRITE "${out}/light.temporal" "temporal 1\npiece 0 1000 \"start\"\npiece 1 100 \"work\"\nedge 0 1 5\n")
temporal_seed(growth-slack
    "/* cross-order-range \".text\" 0 0 288 */\n" ${anchor}
    "/* cross-order-slot 256 16 0 0 0 \"*(.text.work)\" */\n")
temporal_update(growth-slack gap growth-slack light "*(.text.*)" --section-order-padding=128)
expect_symbols("small growth uses the existing slack" "${out}/growth-slack.elf" work=80004100)

temporal_seed(light-gap "/* cross-order-range \".text\" 0 0 288 */\n" ${anchor})
temporal_update(light-gap gap light-gap light "*(.text.*)" --section-order-padding=128)
expect_symbols("small interference gain leaves the range size alone" "${out}/light-gap.elf" work=80004100)

stable_object(two-appends start:32:17 idle:32:34 other:32:51 fill:160:68 job_a:32:85 job_b:64:102)
file(WRITE "${out}/two-appends.temporal"
     "temporal 1\npiece 0 100 start\npiece 1 100 job_a\npiece 2 100 other\npiece 3 100 job_b\n"
     "edge 0 1 200\nedge 2 3 100\n")
temporal_seed(two-appends
    "/* cross-order-range \".text\" 0 0 256 */\n"
    "/* cross-order-slot 0 32 0 0 0 \"*(.text.start)\" */\n"
    "/* cross-order-slot 32 32 0 0 0 \"*(.text.idle)\" */\n"
    "/* cross-order-slot 64 32 0 0 0 \"*(.text.other)\" */\n"
    "/* cross-order-slot 96 160 0 0 0 \"*(.text.fill)\" */\n")
temporal_update(one-line two-appends two-appends two-appends "*(.text.*)" --section-order-padding=32)
expect_symbols("first append spends the range budget" "${out}/one-line.elf" job_a=80004120 job_b=80004140)
temporal_update(two-lines two-appends two-appends two-appends "*(.text.*)" --section-order-padding=64)
expect_symbols("remaining budget buys the second shift" "${out}/two-lines.elf" job_a=80004120 job_b=80004160)

stable_object(spill start:32:17 fill:224:34 work:32:51 late:16:68)
file(WRITE "${out}/spill.temporal" "temporal 1\npiece 0 1000 start\npiece 1 300 work\nedge 0 1 180\n")
foreach(next 288 320)
    math(EXPR end "${next} + 16")
    temporal_seed(spill-${next}
        "/* cross-order-range \".text\" 0 0 288 */\n" ${anchor}
        "/* cross-order-range \".text\" 1 ${next} ${end} */\n"
        "/* cross-order-slot ${next} 16 0 0 0 \"*(.text.late)\" */\n")
    temporal_update(spill-${next} spill spill-${next} spill "*(.text.start .text.fill .text.work) *(.text.late)"
                    --section-order-padding=64)
endforeach()
expect_symbols("a displaced slot costs one line" "${out}/spill-288.elf" work=80004100 late=80004120)
expect_symbols("room before the next seed permits the append" "${out}/spill-320.elf" work=80004120 late=80004140)

file(WRITE "${out}/spill-hot.temporal" "temporal 1\npiece 0 1000 start\npiece 1 300 work\nedge 0 1 500\n")
temporal_update(spill-hot spill spill-288 spill-hot "*(.text.start .text.fill .text.work) *(.text.late)"
                --section-order-padding=64)
expect_symbols("a large gain can justify both the space and the displacement"
               "${out}/spill-hot.elf" work=80004120 late=80004140)

temporal_seed(partial-slack
    "/* cross-order-range \".text\" 0 0 272 */\n" ${anchor}
    "/* cross-order-range \".text\" 1 272 288 */\n"
    "/* cross-order-slot 272 16 0 0 0 \"*(.text.late)\" */\n")
temporal_update(partial-slack spill partial-slack spill "*(.text.start .text.fill .text.work) *(.text.late)"
                --section-order-padding=0)
expect_symbols("compulsory growth consumes trailing slack before advancing the next range"
               "${out}/partial-slack.elf" work=80004100 late=80004120)
run_checked("consume the extended cluster" "${LD}" -T "${out}/partial-slack.ld" "${out}/spill.o"
            -o "${out}/partial-slack-use.elf")
expect_symbols("consumed cluster preserves both slots" "${out}/partial-slack-use.elf" work=80004100 late=80004120)

run_failing("padding without a seed" ${cli} ${print} --section-order-padding=0 -o "${out}/bad.elf")
expect("padding without a seed" "${run_stderr}" "--section-order-padding requires --section-order-seed")
run_failing("invalid padding budget" ${cli} ${print} "--section-order-seed=${out}/append.seed"
            --section-order-padding=-1 -o "${out}/bad.elf")
expect("invalid padding budget" "${run_stderr}" "--section-order-padding expects a byte count")

stable_object(outgrown start:32:17 work:32:51 fill:208:34)
temporal_seed(outgrown
    "/* cross-order-range \".text\" 0 0 256 320 */\n"
    "/* cross-order-slot 0 32 0 0 0 \"*(.text.start)\" */\n"
    "/* cross-order-slot 32 16 0 0 0 \"*(.text.work)\" */\n"
    "/* cross-order-slot 48 208 0 0 0 \"*(.text.fill)\" */\n")
temporal_update(outgrown outgrown outgrown reuse "*(.text.*)")
expect_symbols("seeded outgrown section" "${out}/outgrown.elf" start=80004000 work=80004120 fill=80004030)

stable_object(profile-move start:32:17 work:32:51 peer:32:68)
file(WRITE "${out}/move.prof" "work:100:10\n 1: 100 peer:10\npeer:100:10\n")
temporal_seed(profile-move
    "/* cross-order-range \".text\" 0 0 256 352 */\n"
    "/* cross-order-slot 0 32 0 0 0 \"*(.text.start)\" */\n"
    "/* cross-order-slot 32 32 0 0 10000 \"*(.text.work)\" */\n"
    "/* cross-order-slot 320 32 1 0 0 \"*(.text.peer)\" */\n")
temporal_update(profile-move profile-move profile-move reuse "*(.text.*)" "--sample-profile=${out}/move.prof")
expect_symbols("profile move prices its new slot" "${out}/profile-move.elf" work=80004120 peer=80004140)
file(READ "${out}/profile-move.tsv" churn)
expect("priced profile move" "${churn}" "moved\tprofile\t32\t32\t[^\t]*work[^\t]*\t288\t32\t")

stable_object(in-place start:32:17 work:32:51 next:16:34)
temporal_seed(in-place
    "/* cross-order-range \".text\" 0 0 320 */\n"
    "/* cross-order-slot 0 32 0 0 0 \"*(.text.start)\" */\n"
    "/* cross-order-slot 32 16 0 0 0 \"*(.text.work)\" */\n"
    "/* cross-order-slot 48 16 0 0 0 \"*(.text.next)\" */\n")
temporal_update(in-place in-place in-place reuse "*(.text.*)")
expect_symbols("cluster grows in place" "${out}/in-place.elf" work=80004020 next=80004130)
file(READ "${out}/in-place.tsv" churn)
expect("cluster growth reason" "${churn}" "moved\tcluster-growth\t48\t16\t[^\t]*next[^\t]*\t304\t16\t")

stable_object(packed start:32:17 work:36:34 next:16:51 follow:16:68 rest:16:85 late:16:102)
file(WRITE "${out}/packed.temporal" "temporal 1\npiece 0 100 start\n")
set(packed_slots
    "/* cross-order-slot 0 32 0 0 0 \"*(.text.start)\" */\n"
    "/* cross-order-slot 32 32 0 0 0 \"*(.text.work)\" */\n"
    "/* cross-order-slot 64 16 1 0 0 \"*(.text.next)\" */\n"
    "/* cross-order-slot 80 16 2 0 0 \"*(.text.follow)\" */\n")
math(EXPR packed_origin "0x80004000")
math(EXPR packed_late "${packed_origin} + 120")
math(EXPR packed_tail_late "${packed_origin} + 100")
temporal_seed(packed
    "/* cross-order-range \".text\" 0 0 64 80 120 */\n"
    "/* cross-order-start ${packed_origin} 4 */\n" ${packed_slots}
    "/* cross-order-slot 104 16 2 0 0 \"*(.text.rest)\" */\n"
    "/* cross-order-range \".text\" 1 120 136 */\n"
    "/* cross-order-start ${packed_late} 4 */\n"
    "/* cross-order-slot 120 16 0 0 0 \"*(.text.late)\" */\n")
temporal_update(packed packed packed packed "*(.text.start .text.work .text.next .text.follow .text.rest) *(.text.late)"
                --section-order-padding=0)
expect_symbols("growth reaches a gap across cluster boundaries" "${out}/packed.elf"
               work=80004020 next=80004044 follow=80004054 rest=80004068 late=80004078)
file(READ "${out}/packed.tsv" churn)
expect("packed growth reason" "${churn}" "moved\tcluster-growth\t64\t16\t[^\t]*next[^\t]*\t68\t16\t")
run_checked("consume repaired cluster boundaries" "${LD}" -T "${out}/packed.ld" "${out}/packed.o"
            -o "${out}/packed-use.elf")
expect_symbols("consumed growth preserves the repaired layout" "${out}/packed-use.elf"
               work=80004020 next=80004044 follow=80004054 rest=80004068 late=80004078)

temporal_seed(packed-cost
    "/* cross-order-range \".text\" 0 0 64 80 120 */\n"
    "/* cross-order-start ${packed_origin} 4 */\n" ${packed_slots}
    "/* cross-order-slot 96 16 2 0 0 \"*(.text.rest)\" */\n"
    "/* cross-order-range \".text\" 1 120 136 */\n"
    "/* cross-order-start ${packed_late} 4 */\n"
    "/* cross-order-slot 120 16 0 0 0 \"*(.text.late)\" */\n")
temporal_update(packed-cost packed packed-cost packed "*(.text.start .text.work .text.next .text.follow .text.rest) *(.text.late)"
                --section-order-padding=0)
expect_symbols("moving three retained slots costs more than the append" "${out}/packed-cost.elf"
               work=80004070 next=80004040 follow=80004050 rest=80004060 late=80004094)

stable_object(packed-tail start:32:17 work:36:34 next:16:51 follow:16:68 late:16:102)
temporal_seed(packed-tail
    "/* cross-order-range \".text\" 0 0 64 80 96 */\n"
    "/* cross-order-start ${packed_origin} 4 */\n" ${packed_slots}
    "/* cross-order-range \".text\" 1 100 116 */\n"
    "/* cross-order-start ${packed_tail_late} 4 */\n"
    "/* cross-order-slot 100 16 0 0 0 \"*(.text.late)\" */\n")
temporal_update(packed-tail packed-tail packed-tail packed "*(.text.start .text.work .text.next .text.follow) *(.text.late)"
                --section-order-padding=4)
expect_symbols("padding budget can extend the repaired range" "${out}/packed-tail.elf"
               work=80004020 next=80004044 follow=80004054 late=80004064)
temporal_update(packed-tail-zero packed-tail packed-tail packed "*(.text.start .text.work .text.next .text.follow) *(.text.late)"
                --section-order-padding=0)
expect_symbols("range repair cannot overspend the padding budget" "${out}/packed-tail-zero.elf"
               work=80004060 next=80004040 follow=80004050 late=80004084)

stable_object(advance start:32:17 lead:32:51 fill:192:34 extra:32:68 late:32:102)
file(WRITE "${out}/advance.temporal" "temporal 1\npiece 0 100 \"lead\"\npiece 1 30 \"late\"\nedge 0 1 30\n")
temporal_seed(advance
    "/* cross-order-range \".text\" 0 0 256 */\n"
    "/* cross-order-slot 0 32 0 0 0 \"*(.text.start)\" */\n"
    "/* cross-order-slot 32 32 0 0 0 \"*(.text.lead)\" */\n"
    "/* cross-order-slot 64 192 0 0 0 \"*(.text.fill)\" */\n"
    "/* cross-order-range \".text\" 1 256 288 */\n"
    "/* cross-order-slot 256 32 0 0 0 \"*(.text.late)\" */\n")
temporal_update(advance advance advance advance "*(.text.start .text.lead .text.fill .text.extra) *(.text.late)")
expect_symbols("temporal range takes cheap line shift" "${out}/advance.elf" extra=80004100 late=80004140)

# Eligibility for a profile move does not imply a new slot. When the
# preferred gap conflicts, retaining the shifted home is only a prefix move.
stable_object(profile-prefix start:32:17 fill:224:34 extra:32:68 work:32:51 peer:32:102
              before:64:119 after:128:136)
temporal_seed(profile-prefix
    "/* cross-order-range \".text\" 0 0 256 */\n" ${anchor}
    "/* cross-order-range \".text\" 1 256 480 544 */\n"
    "/* cross-order-slot 256 64 0 0 0 \"*(.text.before)\" */\n"
    "/* cross-order-slot 320 32 0 0 10000 \"*(.text.work)\" */\n"
    "/* cross-order-slot 352 128 0 0 0 \"*(.text.after)\" */\n"
    "/* cross-order-slot 512 32 1 0 0 \"*(.text.peer)\" */\n")
temporal_update(profile-prefix profile-prefix profile-prefix reuse
                "*(.text.start .text.fill .text.extra) *(.text.before .text.work .text.after .text.peer)"
                "--sample-profile=${out}/move.prof")
expect_symbols("profile candidate stays in shifted home" "${out}/profile-prefix.elf" work=80004160 peer=80004220)
file(READ "${out}/profile-prefix.tsv" churn)
expect("profile candidate staying at home reports prefix" "${churn}"
       "moved\tprefix\t320\t32\t[^\t]*work[^\t]*\t352\t32\t")

include("${CMAKE_CURRENT_LIST_DIR}/range_conflicts.cmake")
