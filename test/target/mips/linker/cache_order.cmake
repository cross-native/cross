# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# --sample-profile: the order of hot code sections for the instruction cache
# of the -march CPU (cache_order.xm's 256-byte caches): call-chain
# clustering, a gap of code that never ran where a direct-mapped cache would
# put the hot loop on the sets of code that runs elsewhere in the output
# section and none for two ways, call targets of the profile, sections named
# by file where their names repeat, the same layout with the order that
# --print-section-order writes included by Cross ld (which reads that file
# as empty while it writes it), equivalence with GNU section selectors,
# deterministic output, both byte orders, and diagnostics.

cmake_minimum_required(VERSION 3.20)

include("${CMAKE_CURRENT_LIST_DIR}/common.cmake")
if(LINKER_TEST_SKIP)
    return()
endif()
set(sources "${CMAKE_CURRENT_LIST_DIR}")
set(model "--model=${sources}/cache_order.xm")
set(profile "--sample-profile=${sources}/cache_order.prof")

function(expect_file label path text)
    file(READ "${path}" contents)
    if(NOT contents STREQUAL text)
        message(FATAL_ERROR "${label}: ${path} is\n${contents}\nexpected\n${text}")
    endif()
endfunction()

# These fixtures pair each function with .text.FUNCTION unless listed below.
# Give GNU ld the equivalent literal selectors for independent layout checks.
function(gnu_order_script script fragment output)
    file(READ "${fragment}" contents)
    foreach(pair IN LISTS ARGN)
        string(REPLACE "=" ";" fields "${pair}")
        list(GET fields 0 name)
        list(GET fields 1 section)
        string(REPLACE "source(\"${name}\")" "${section}" contents "${contents}")
    endforeach()
    string(REGEX REPLACE [[source\("([^"]+)"\)]] [[.text.\1]] contents "${contents}")
    file(WRITE "${output}.order" "${contents}")
    file(READ "${script}" contents)
    string(REPLACE "INCLUDE ${fragment}" "INCLUDE ${output}.order" contents "${contents}")
    file(WRITE "${output}" "${contents}")
endfunction()

function(expect_symbols label image)
    run_checked("${label} symbols" "${LLVM_NM}" --format=posix "${image}")
    foreach(pair IN LISTS ARGN)
        string(REPLACE "=" ";" pair "${pair}")
        list(GET pair 0 name)
        list(GET pair 1 value)
        if(NOT run_stdout MATCHES "(^|\n)${name} [Tt] ${value}")
            message(FATAL_ERROR "${label}: ${name} is not at ${value}\n${run_stdout}")
        endif()
    endforeach()
endfunction()

set(header "/* .text: cache_order.ld:5 */\n")
set(zero "/* cache interference score = 0 */\n")
foreach(endian big little)
    set(out "${OUTPUT}/${endian}")
    file(MAKE_DIRECTORY "${out}")
    if(endian STREQUAL big)
        set(triple mips-unknown-elf)
        set(gnu_endian -EB)
    else()
        set(triple mipsel-unknown-elf)
        set(gnu_endian -EL)
    endif()
    run_checked("assemble ${endian}" "${AS}" -target ${triple} "${sources}/cache_order.s" -o "${out}/loop.o")
    set(link "${LD}" -T "${sources}/cache_order.ld" "${out}/loop.o")

    # Without the option, input order; without cache facts, the cluster of
    # main and the hot_a it calls, which keeps two ways' sets too.
    run_checked("plain ${endian}" ${link} -o "${out}/plain.elf")
    expect_symbols("plain ${endian}" "${out}/plain.elf" main=80001000 hot_a=80001020 cold_c=80001100
                   vec_handler=80001200)
    foreach(cpu none tiny-twoway)
        set(march)
        if(NOT cpu STREQUAL none)
            set(march -march=${cpu} ${model})
            set(score "${zero}")
        else()
            set(score "")
        endif()
        run_checked("${cpu} ${endian}" ${link} ${profile} ${march} --print-section-order=${out}/${cpu}.order
                    -o "${out}/${cpu}.elf")
        expect_file("${cpu} ${endian}" "${out}/${cpu}.order" "${header}${score}*(source(\"main\"))\n*(source(\"hot_a\"))\n")
        expect_symbols("${cpu} ${endian}" "${out}/${cpu}.elf" main=80001000 hot_a=80001020)
    endforeach()
    # Direct mapped, hot_a would share sets 0-3 with vec_handler: cold_c
    # moves main and hot_a to sets 4-7.
    run_checked("direct ${endian}" ${link} ${profile} -march=tiny-direct ${model}
                --print-section-order=${out}/direct.order -o "${out}/direct.elf")
    expect_file("direct ${endian}" "${out}/direct.order"
                "${header}${zero}*(source(\"cold_c\"))\n*(source(\"main\"))\n*(source(\"hot_a\"))\n")
    expect_symbols("direct ${endian}" "${out}/direct.elf" cold_c=80001000 main=80001080 hot_a=800010a0
                   cold_a=80001100 vec_handler=80001200)

    include("${CMAKE_CURRENT_LIST_DIR}/temporal_order.cmake")

    # The handler covers every set. Uniform weights tie at every shift.
    # Its block counts favor the sets occupied by the rarely used half.
    file(READ "${sources}/cache_order.s" assembly)
    string(REPLACE "vec_handler:\n    .space 120" "vec_handler:\n    .space 248" assembly "${assembly}")
    file(WRITE "${out}/blocks-plain.s" "${assembly}")
    run_checked("assemble uniform handler ${endian}" "${AS}" -target ${triple} "${out}/blocks-plain.s"
                -o "${out}/blocks-plain.o")
    run_checked("uniform handler ${endian}" "${LD}" -T "${sources}/cache_order.ld" "${out}/blocks-plain.o"
                ${profile} -march=tiny-direct ${model} -o "${out}/blocks-plain.elf")
    expect_symbols("uniform handler ${endian}" "${out}/blocks-plain.elf" main=80001000 hot_a=80001020)
    file(WRITE "${out}/blocks.s" "${assembly}
.pushsection .debug_cross_block_profile,\"e\",@progbits
.balign 4
.4byte 1,2,vec_handler
.4byte 0,128
.8byte 100
.4byte 128,128
.8byte 0
.popsection
")
    run_checked("assemble blocks ${endian}" "${AS}" -target ${triple} "${out}/blocks.s" -o "${out}/blocks.o")
    run_checked("extract block profile ${endian}" "${LLVM_OBJCOPY}"
                "--dump-section=.debug_cross_block_profile=${out}/blocks.dat" "${out}/blocks.o")
    file(READ "${out}/blocks.dat" block_bytes HEX)
    if(endian STREQUAL big)
        set(block_header "00000001000000020000000000000000000000800000000000000064")
    else()
        set(block_header "01000000020000000000000000000000800000006400000000000000")
    endif()
    expect("block profile format ${endian}" "${block_bytes}" "^${block_header}")
    run_checked("Cross partial link blocks ${endian}" "${LD}" -r --gc-sections --gc-keep-exported
                "${out}/blocks.o" -o "${out}/blocks-cross-r.o")
    set(block_objects "${out}/blocks.o" "${out}/blocks-cross-r.o")
    if(GNU_LD)
        run_checked("GNU partial link blocks ${endian}" "${GNU_LD}" ${gnu_endian} -r --gc-sections
                    --gc-keep-exported "${out}/blocks.o" -o "${out}/blocks-r.o")
        list(APPEND block_objects "${out}/blocks-r.o")
        run_checked("GNU final link blocks ${endian}" "${GNU_LD}" ${gnu_endian}
                    -T "${sources}/cache_order.ld" "${out}/blocks-r.o" -o "${out}/blocks-gnu.elf")
        run_checked("GNU final sections ${endian}" "${LLVM_READELF}" -SW "${out}/blocks-gnu.elf")
        if(run_stdout MATCHES "debug_cross_block_profile")
            message(FATAL_ERROR "GNU ld kept the block profile in its image")
        endif()
    endif()
    foreach(block_object IN LISTS block_objects)
        run_checked("block placement ${block_object}" "${LD}" -T "${sources}/cache_order.ld" "${block_object}"
                    ${profile} -march=tiny-direct ${model} --print-section-order=${out}/blocks.order
                    -o "${out}/blocks.elf")
        expect_file("block order ${block_object}" "${out}/blocks.order"
                    "${header}/* cache interference score = 125 */\n*(source(\"cold_c\"))\n*(source(\"main\"))\n*(source(\"hot_a\"))\n")
        expect_symbols("block placement ${block_object}" "${out}/blocks.elf" main=80001080 hot_a=800010a0)
        run_checked("Cross final sections ${endian}" "${LLVM_READELF}" -SW "${out}/blocks.elf")
        if(run_stdout MATCHES "debug_cross_block_profile")
            message(FATAL_ERROR "Cross ld kept the block profile in its image")
        endif()
    endforeach()

    run_checked("again ${endian}" ${link} ${profile} -march=tiny-direct ${model}
                --print-section-order=${out}/again.order -o "${out}/again.elf")
    foreach(suffix order elf)
        file(SHA256 "${out}/direct.${suffix}" first)
        file(SHA256 "${out}/again.${suffix}" second)
        if(NOT first STREQUAL second)
            message(FATAL_ERROR "${endian}: the ${suffix} differs between two links")
        endif()
    endforeach()

    # A script that includes the order in place of its catch-all, which the
    # Cross ld reads as empty while it writes it.
    file(WRITE "${out}/include.ld"
         "ENTRY(main)\nSECTIONS\n{\n  . = 0x80001000;\n"
         "  .text : { INCLUDE ${out}/include.order *(.text.*) *(.vectors) }\n"
         "  /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.gnu.attributes) }\n}\n")
    file(REMOVE "${out}/include.order")
    foreach(pass first second)
        run_checked("include ${pass} ${endian}" "${LD}" -T "${out}/include.ld" "${out}/loop.o" ${profile}
                    -march=tiny-direct ${model} --print-section-order=${out}/include.order
                    -o "${out}/include.elf")
        expect_file("include ${pass} ${endian}" "${out}/include.order"
                    "/* .text: include.ld:5 */\n${zero}*(source(\"cold_c\"))\n*(source(\"main\"))\n*(source(\"hot_a\"))\n")
        expect_symbols("include ${pass} ${endian}" "${out}/include.elf" main=80001080 hot_a=800010a0)
    endforeach()
    # The generated source selectors give the same layout as GNU section selectors.
    run_checked("included ${endian}" "${LD}" -T "${out}/include.ld" "${out}/loop.o" -o "${out}/included.elf")
    expect_symbols("included ${endian}" "${out}/included.elf" cold_c=80001000 main=80001080 hot_a=800010a0)
    if(GNU_LD)
        gnu_order_script("${out}/include.ld" "${out}/include.order" "${out}/include-gnu.ld")
        run_checked("GNU ld ${endian}" "${GNU_LD}" ${gnu_endian} -T "${out}/include-gnu.ld" "${out}/loop.o"
                    -o "${out}/included-gnu.elf")
        same_as_gnu("included ${endian}" "${out}/included.elf" "${out}/included-gnu.elf")
    endif()
endforeach()

# Call-chain clustering puts callers before callees; the call targets of
# cache_order_targets.prof bring cb after disp, which calls it through a
# table. The helpers of two files share a section name.
set(out "${OUTPUT}/chain")
file(MAKE_DIRECTORY "${out}")
run_checked("assemble chain" "${AS}" -target mips-unknown-elf "${sources}/cache_order_chain.s" -o "${out}/chain.o")
run_checked("assemble other" "${AS}" -target mips-unknown-elf "${sources}/cache_order_other.s" -o "${out}/other.o")
foreach(name chain targets)
    run_checked("${name}" "${LD}" -e main "${out}/chain.o" "${out}/other.o"
                --sample-profile=${sources}/cache_order_${name}.prof --print-section-order=${out}/${name}.order
                -o "${out}/${name}.elf")
endforeach()
set(tail "*(source(\"a\"))\n*(source(\"b\"))\n*(source(\"c\"))\n${out}/chain.o(source(\"helper\"))\n*(source(\"other\"))\n${out}/other.o(source(\"helper\"))\n")
set(header "/* .text: <default script>:7 */\n")
expect_file("chain" "${out}/chain.order" "${header}*(source(\"cb\"))\n*(source(\"main\"))\n*(source(\"disp\"))\n${tail}")
expect_file("targets" "${out}/targets.order" "${header}*(source(\"main\"))\n*(source(\"disp\"))\n*(source(\"cb\"))\n${tail}")

set(out "${OUTPUT}/placement")
file(MAKE_DIRECTORY "${out}")
run_checked("assemble placement" "${AS}" -target mips-unknown-elf "${sources}/cache_order_paths.s"
            -o "${out}/placement.o")
set(cached -march=tiny-direct ${model})
set(discard "*(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.gnu.attributes)")

# The root and middle fill seven sets. The bystander fills the eighth.
# The leaf would start on the root's sets. A recorded path through middle
# puts one of its lines on the bystander's set instead. The control keeps
# the relocation-derived root-to-middle edge for C3.
file(WRITE "${out}/depth.ld"
     "ENTRY(root)\nSECTIONS { . = 0x80001000; .text : { *(.text.depth.*) }\n"
     "/DISCARD/ : { ${discard} *(.text.shift.*) *(.outside) } }\n")
foreach(case depth control)
    set(target "")
    if(case STREQUAL depth)
        set(target " middle:128")
    endif()
    file(WRITE "${out}/${case}.prof"
         "root:20000:1\n 0: 20000${target}\nmiddle:6000:128\n 0: 6000 leaf:64\n"
         "bystander:2000:0\n 0: 2000\nleaf:128:64\n 0: 128\n")
    run_checked("${case}" "${LD}" -T "${out}/depth.ld" "${out}/placement.o"
                "--sample-profile=${out}/${case}.prof" ${cached} -o "${out}/${case}.elf")
endforeach()
expect_symbols("direct edges only" "${out}/control.elf" root=80001000 middle=800010a0 leaf=80001100)
expect_symbols("depth-two interference" "${out}/depth.elf" root=80001000 middle=800010a0 leaf=800011c0)

# Middle also calls the bystander, adding sibling interference with leaf.
# The root-to-leaf path outweighs that sibling edge. With the depth
# discount alone, keeping both leaf lines on the root was cheaper.
file(WRITE "${out}/sibling.prof"
     "root:20000:1\n 0: 20000 middle:128\nmiddle:6000:128\n 0: 6000 leaf:64 bystander:40\n"
     "bystander:3200:512\n 0: 3200\nleaf:128:64\n 0: 128\n")
run_checked("depth-two versus sibling" "${LD}" -T "${out}/depth.ld" "${out}/placement.o"
            "--sample-profile=${out}/sibling.prof" ${cached} -o "${out}/sibling.elf")
expect_symbols("depth-two versus sibling" "${out}/sibling.elf" root=80001000 middle=800010a0 leaf=800011c0)

# Four one-line fillers can move the large cluster off the fixed obstacle.
# The greedy start puts the first cluster on the only set that would allow
# that move. Starting it one line later gives a zero-score placement.
file(WRITE "${out}/shift.ld"
     "ENTRY(first)\nSECTIONS { . = 0x80001000;\n"
     "  .text : { *(.text.shift.*) . = 0x180; *(.outside) }\n"
     "  /DISCARD/ : { ${discard} *(.text.depth.*) } }\n")
file(WRITE "${out}/shift.prof" "first:8:0\n 0: 8\nsecond:24:0\n 0: 24\noutside:1:0\n 0: 1\n")
run_checked("shift selection" "${LD}" -T "${out}/shift.ld" "${out}/placement.o"
            "--sample-profile=${out}/shift.prof" ${cached} --print-section-order=${out}/shift.order
            -o "${out}/shift.elf")
expect_symbols("shift selection" "${out}/shift.elf" first=80001020 second=800010a0 outside=80001180)
file(READ "${out}/shift.order" contents)
string(FIND "${contents}" "${zero}" score_pos)
if(score_pos LESS 0)
    message(FATAL_ERROR "shift selection: ${contents}")
endif()

# The first description's unprofiled tail must precede the next description
# when one INCLUDE names sections from both.
file(WRITE "${out}/adjacent.ld"
     "ENTRY(first)\nSECTIONS { . = 0x80001000; .text : {\n"
     "  INCLUDE ${out}/adjacent.order\n"
     "  *(.text.shift.*)\n  KEEP(*(.outside))\n  *(.text.depth.*)\n"
     "} /DISCARD/ : { ${discard} } }\n")
file(WRITE "${out}/adjacent.prof" "first:8:0\nsecond:24:0\nroot:24:0\nbystander:12:0\n")
run_checked("adjacent descriptions" "${LD}" -T "${out}/adjacent.ld" "${out}/placement.o"
            "--sample-profile=${out}/adjacent.prof" --print-section-order=${out}/adjacent.order
            -o "${out}/adjacent.elf")
run_checked("adjacent descriptions included" "${LD}" -T "${out}/adjacent.ld" "${out}/placement.o"
            -o "${out}/adjacent-included.elf")
same_as_gnu("adjacent descriptions included" "${out}/adjacent.elf" "${out}/adjacent-included.elf")
if(GNU_LD)
    set(gnu_names first=.text.shift.first second=.text.shift.second outside=.outside)
    foreach(name root middle bystander leaf)
        list(APPEND gnu_names "${name}=.text.depth.${name}")
    endforeach()
    foreach(rank RANGE 1 7)
        list(APPEND gnu_names "depth_space${rank}=.text.depth.space${rank}")
    endforeach()
    foreach(rank RANGE 1 4)
        list(APPEND gnu_names "shift_space${rank}=.text.shift.space${rank}")
    endforeach()
    gnu_order_script("${out}/adjacent.ld" "${out}/adjacent.order" "${out}/adjacent-gnu.ld" ${gnu_names})
    run_checked("adjacent descriptions GNU ld" "${GNU_LD}" -EB -T "${out}/adjacent-gnu.ld" "${out}/placement.o"
                -o "${out}/adjacent-gnu.elf")
    same_as_gnu("adjacent descriptions GNU ld" "${out}/adjacent.elf" "${out}/adjacent-gnu.elf")
endif()

# Diagnostics.
set(object "${OUTPUT}/big/loop.o")
run_failing("relocatable" "${LD}" -r "${object}" ${profile} -o "${OUTPUT}/x.o")
expect("relocatable" "${run_stderr}" "ld: error: -r and --sample-profile may not be used together")
run_failing("order alone" "${LD}" "${object}" --print-section-order=${OUTPUT}/x.order -o "${OUTPUT}/x.elf")
expect("order alone" "${run_stderr}" "ld: error: --print-section-order requires --sample-profile")
run_failing("cpu" "${LD}" "${object}" ${profile} -march=nonesuch -o "${OUTPUT}/x.elf")
expect("cpu" "${run_stderr}" "ld: error: unknown mips CPU 'nonesuch'")
file(WRITE "${OUTPUT}/bad.prof" "main:1:1\nnot a line\n")
run_failing("profile" "${LD}" "${object}" --sample-profile=${OUTPUT}/bad.prof -o "${OUTPUT}/x.elf")
expect("profile" "${run_stderr}" "bad[.]prof:2: error: ")
run_failing("missing" "${LD}" "${object}" --sample-profile=${OUTPUT}/none.prof -o "${OUTPUT}/x.elf")
expect("missing" "${run_stderr}" "cannot read sample profile")

include("${CMAKE_CURRENT_LIST_DIR}/stable_order.cmake")
