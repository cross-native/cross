# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A loop with a constant trip count is completely peeled under -fpeel-loops
# within -fpeel-limit, and its reads of values stored before it become those
# values, on x86-64 and MIPS. A search bounded by the extent of the array it
# reads is peeled too under -floop-bounds-from-extents, also where it leaves
# into another loop, and stays a loop without it; so are loops whose exit
# test the bounds of their values decide. The limit counts the operations
# that the copies keep, without the ones that fold in them, and -fpeel-times
# bounds the passes, on x86-64, MIPS, and AArch64.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

set(function weighted)

function(compile label)
    execute_process(COMMAND "${CC}" -S ${ARGN} "${SOURCE}"
                            -o "${OUTPUT}/${label}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed to compile\n${stdout}\n${stderr}")
    endif()
    read_function(${label})
    set(text "${text}" PARENT_SCOPE)
endfunction()

function(read_function label)
    file(READ "${OUTPUT}/${label}.s" assembly)
    string(REPLACE ";" "," assembly "${assembly}")
    string(FIND "${assembly}" "\n${function}:\n" start)
    string(FIND "${assembly}" "\n.size ${function}," end)
    if(end EQUAL -1)
        string(FIND "${assembly}" "\n.end ${function}" end)
    endif()
    if(start EQUAL -1 OR end EQUAL -1)
        message(FATAL_ERROR "${label}: no function ${function} in\n${assembly}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} text)
    set(text "${text}" PARENT_SCOPE)
endfunction()

function(expect label pattern present)
    if(present AND NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${label}: ${function} lacks '${pattern}'\n${text}")
    elseif(NOT present AND text MATCHES "${pattern}")
        message(FATAL_ERROR "${label}: ${function} has '${pattern}'\n${text}")
    endif()
endfunction()

# Address arithmetic is not a read.
function(expect_count label pattern count)
    string(REGEX REPLACE "\tlea[a-z]*\t[^\n]*" "" reads "${text}")
    string(REGEX MATCHALL "${pattern}" matches "${reads}")
    list(LENGTH matches found)
    if(NOT found EQUAL count)
        message(FATAL_ERROR
            "${label}: ${function} has ${found} '${pattern}', not ${count}\n${text}")
    endif()
endfunction()

set(x86 -target x86_64-unknown-linux-gnu)
set(x86_branch "\tj[a-z]+\t")
# Of an address, or of a global with an index.
set(x86_read "\t[a-z]+\t(-?[0-9]*[(]%[a-z0-9]+|[a-z_]+[-+0-9]*[(])(,%[a-z0-9]+,[0-9])?[)], ")
if(TEST_ARCH STREQUAL "x86_64")
    foreach(mode O2 O3)
        compile(x86-${mode} -${mode} ${x86})
        expect(x86-${mode} "${x86_branch}" FALSE)
        expect_count(x86-${mode} "${x86_read}" 4)
        expect(x86-${mode} "\timull\t[$]11, " TRUE)
    endforeach()
    # O1 keeps values in memory and does not forward them.
    compile(x86-O1-peel -O1 -fpeel-loops -fpeel-limit=96 ${x86})
    expect(x86-O1-peel "${x86_branch}" FALSE)
    foreach(mode "O2;-fno-peel-loops" "O2;-fpeel-limit=8" "Os")
        string(REPLACE ";" "" label "x86-${mode}")
        compile(${label} -${mode} ${x86})
        expect(${label} "${x86_branch}" TRUE)
    endforeach()
endif()

set(mips -target mips-unknown-elf -march=vr4300 -mabi=o32)
set(mips_branch "\tb[a-z]+\t")
if(TEST_ARCH STREQUAL "mips")
    foreach(mode "O2" "O3")
        compile(mips-${mode} -${mode} ${mips})
        expect(mips-${mode} "${mips_branch}" FALSE)
        expect_count(mips-${mode} "\tlw\t" 4)
    endforeach()
    compile(mips-no-peel -O2 -fno-peel-loops ${mips})
    expect(mips-no-peel "${mips_branch}" TRUE)
endif()

# The search over table[8] makes at most eight passes: seven reads and
# tests, since the last pass leaves without testing, and no backward branch
# (on MIPS the last test may branch on equality, with the last pass's
# result in its branch-likely slot). Without the bound it stays a loop.
set(function searched)
set(mips_read "\tlw\t")
foreach(mode O2 O3)
    if(TEST_ARCH STREQUAL "x86_64")
        compile(x86-search-${mode} -${mode} ${x86})
        expect_count(x86-search-${mode} "${x86_read}" 7)
        expect_count(x86-search-${mode} "\tjne\t" 7)
        expect(x86-search-${mode} "\tje\t" FALSE)
    elseif(TEST_ARCH STREQUAL "mips")
        compile(mips-search-${mode} -${mode} ${mips})
        expect_count(mips-search-${mode} "${mips_read}" 7)
        expect_count(mips-search-${mode} "\tb(ne|eq)l?\t" 7)
        expect(mips-search-${mode} "\tbeq\t" FALSE)
    endif()
endforeach()
set(search_x86_64 x86)
set(search_mips mips)
foreach(target IN LISTS search_${TEST_ARCH})
    compile(${target}-search-no-bound -O2 -fno-loop-bounds-from-extents
            ${${target}})
    expect_count(${target}-search-no-bound "${${target}_read}" 1)
endforeach()

# The corners of a constant square become four copies of the projection at
# -O3 on the VR4300 and AArch64, and stay one loop at -O2 and without
# -fpeel-loops. Each copy stores two coordinates; the copies may share the
# matrix loads and their products.
set(function corners)
set(aarch64 -target aarch64-none-elf)
set(mips_halfword_store "\tsh\t")
set(aarch64_halfword_store "\tst(u)?rh ")
set(corners_mips mips)
set(corners_aarch64 aarch64)
foreach(target IN LISTS corners_${TEST_ARCH})
    compile(${target}-corners-O3 -O3 ${${target}})
    expect_count(${target}-corners-O3 "${${target}_halfword_store}" 8)
    foreach(mode "O3;-fno-peel-loops" "O2")
        string(REPLACE ";" "" label "${target}-corners-${mode}")
        compile(${label} -${mode} ${${target}})
        expect_count(${label} "${${target}_halfword_store}" 2)
    endforeach()
endforeach()

# The 64 copies of `mixed` keep three arithmetic operations each and
# share eight reads. The 200-operation limit makes all copies.
set(function mixed)
set(x86_multiply "\timull\t")
set(mips_multiply "\tmultu?\t")
set(aarch64_multiply "\t(mul|madd) ")
set(native_x86_64 x86)
set(native_mips mips)
set(native_aarch64 aarch64)
foreach(target IN LISTS native_${TEST_ARCH})
    compile(${target}-mixed-200 -O3 -fno-unroll-loops -fpeel-times=64
            -fpeel-limit=200 ${${target}})
    expect_count(${target}-mixed-200 "${${target}_multiply}" 64)
    compile(${target}-mixed-199 -O3 -fno-unroll-loops -fpeel-times=64
            -fpeel-limit=199 ${${target}})
    expect_count(${target}-mixed-199 "${${target}_multiply}" 1)
endforeach()

# `seventeen` makes one pass more than the default -fpeel-times allows and
# stays one loop; -fpeel-times=17 makes its copies, which keep 59
# operations, so -fpeel-limit=58 still leaves the loop.
set(function seventeen)
foreach(target IN LISTS native_${TEST_ARCH})
    compile(${target}-seventeen -O2 -fno-unroll-loops ${${target}})
    expect_count(${target}-seventeen "${${target}_multiply}" 1)
    compile(${target}-seventeen-times -O2 -fpeel-times=17 ${${target}})
    expect_count(${target}-seventeen-times "${${target}_multiply}" 17)
    compile(${target}-seventeen-limit -O2 -fno-unroll-loops -fpeel-times=17
            -fpeel-limit=58 ${${target}})
    expect_count(${target}-seventeen-limit "${${target}_multiply}" 1)
endforeach()

# `padded_digits` leaves its digit loop into another loop's header: the exit
# edge gets a block of its own. The ten passes that digits[10] allows
# become copies at both speed presets. Count the store in each copy and
# the padding store. The last digit may already be below ten.
set(function padded_digits)
set(x86_store "\tmovb\t%[a-z0-9]+, ")
set(mips_store "\tsb\t")
set(aarch64_store "\tstrb ")
foreach(target IN LISTS native_${TEST_ARCH})
    foreach(mode O2 O3)
        compile(${target}-padded-${mode} -${mode} ${${target}})
        expect_count(${target}-padded-${mode} "${${target}_store}" 11)
    endforeach()
    foreach(mode "O3;-fno-peel-loops" "O2;-fpeel-limit=59")
        string(REPLACE ";" "" label "${target}-padded-${mode}")
        compile(${label} -${mode} ${${target}})
        expect_count(${label} "${${target}_store}" 2)
    endforeach()
endforeach()

if(TEST_ARCH STREQUAL "mips")
    # Merged copies can leave the literal's register free before the branch.
    foreach(target mips-unknown-elf mipsel-unknown-elf)
        compile(${target}-padded-O2 -O2 -fno-cprop-registers -target ${target} -march=vr4300 -mabi=o32)
        expect(${target}-padded-O2 "\tbeql\t[^\n]*\n\tli\t[^\n]*,[2468]\n" TRUE)
    endforeach()
    compile(mips-padded-no-delay -O2 -fno-delayed-branch ${mips})
    expect(mips-padded-no-delay "\tbeql\t" FALSE)
endif()

# Price the three executable cases at their exact boundaries. Only the
# disjoint store permits both repeating loads to be shared. Narrowing and
# numeric conversion still spend budget even when their operands are read
# at fixed offsets.
set(codegen_source "${SOURCE}")
get_filename_component(directory "${SOURCE}" DIRECTORY)
set(SOURCE "${directory}/loop_peeling.x")
set(x86_convert "	v?cvtsi2ss[a-z]*	")
set(mips_convert "	cvt.s.[wl]	")
set(aarch64_convert "	scvtf ")
foreach(target IN LISTS native_${TEST_ARCH})
    set(flags -O2 -fno-unroll-loops -fno-move-loop-invariants -fno-tree-pre ${${target}})
    set(function repeated_extent)
    compile(${target}-extent-43 ${flags} -fpeel-limit=43)
    expect_count(${target}-extent-43 "${${target}_multiply}" 8)
    compile(${target}-extent-42 ${flags} -fpeel-limit=42)
    expect_count(${target}-extent-42 "${${target}_multiply}" 1)
    set(function aliased_extent)
    compile(${target}-alias-45 ${flags} -fpeel-limit=45)
    expect_count(${target}-alias-45 "${${target}_multiply}" 1)
    compile(${target}-alias-46 ${flags} -fpeel-limit=46)
    expect_count(${target}-alias-46 "${${target}_multiply}" 8)
    set(function casting_extent)
    compile(${target}-casting-47 ${flags} -fpeel-limit=47)
    expect_count(${target}-casting-47 "${${target}_convert}" 1)
    compile(${target}-casting-48 ${flags} -fpeel-limit=48)
    expect_count(${target}-casting-48 "${${target}_convert}" 8)
endforeach()
set(SOURCE "${codegen_source}")

# Copies read what other copies stored. The copies of `forwarded_product`
# multiply view entries by forwarded constants. Each of the four entries
# keeps one product by zero after merging and loses its product by one.
set(function forwarded_product)
if(TEST_ARCH STREQUAL "x86_64")
    compile(x86-forwarded-O3 -O3 ${x86})
    expect_count(x86-forwarded-O3 "\tmulss\t" 4)
endif()
# Digit loops bounded by the values they divide: two copies of the minutes'
# loop at -O2 and ten of a u32's at both speed presets when the extent also
# bounds it. Each copy stores its digit.
foreach(target IN LISTS native_${TEST_ARCH})
    set(function minute_digits)
    compile(${target}-minutes -O2 ${${target}})
    expect_count(${target}-minutes "${${target}_store}" 2)
    compile(${target}-minutes-no-peel -O2 -fno-peel-loops ${${target}})
    expect_count(${target}-minutes-no-peel "${${target}_store}" 1)
    set(function word_digits)
    foreach(mode O2 O3)
        compile(${target}-words-${mode} -${mode} ${${target}})
        expect_count(${target}-words-${mode} "${${target}_store}" 10)
    endforeach()
    foreach(mode "O2;-fno-loop-bounds-from-extents" "O3;-fpeel-times=9" "O3;-fpeel-limit=48")
        string(REPLACE ";" "" label "${target}-words-${mode}")
        compile(${label} -${mode} ${${target}})
        expect_count(${label} "${${target}_store}" 1)
    endforeach()
endforeach()

# A loop that makes a call is peeled only when that does not grow it, so
# `observed` keeps one call at every level that peels.
set(function observed)
set(x86_call "\tcall[q]?\t")
set(mips_call "\tjal\t")
set(aarch64_call "\tbl ")
foreach(target IN LISTS native_${TEST_ARCH})
    foreach(mode O2 O3 "O3;-fpeel-limit=4096")
        string(REPLACE ";" "" label "${target}-observed-${mode}")
        compile(${label} -${mode} ${${target}})
        expect_count(${label} "${${target}_call}" 1)
    endforeach()
endforeach()

# The three tests of `number_flags` do not grow it, and a conversion between
# an enumeration and its integer type is not an operation in `name_flags`.
if(TEST_ARCH STREQUAL "mips")
    foreach(function number_flags name_flags)
        compile(mips-${function} -O2 ${mips})
        expect_count(mips-${function} "${mips_call}" 3)
    endforeach()
endif()

# Exit at either comparison in any copy. The induction selects a u16 and
# scales it. Only the writable array remains in the specialized body.
set(mipsel -target mipsel-unknown-elf -march=vr4300 -mabi=o32)
set(x86_volatile_read "\tmovl\tvisits[(]")
set(aarch64_volatile_read "\tldr w[0-9]+, \\[x[0-9]+, :lo12:visits\\]")
set(mips_volatile_read "\tlw\t[^\n]*visits")
set(mipsel_volatile_read "${mips_volatile_read}")
set(x86_tag_read "\tmovzwl\t")
set(aarch64_tag_read "\tldrh ")
set(mips_tag_read "\tlhu\t")
set(mipsel_tag_read "${mips_tag_read}")
set(both_orders_x86_64 x86)
set(both_orders_aarch64 aarch64)
set(both_orders_mips mips mipsel)
foreach(target IN LISTS both_orders_${TEST_ARCH})
    foreach(function find_tag limited_tag)
        foreach(mode O2 O3)
            set(label "${target}-${function}-${mode}")
            compile(${label} -${mode} ${${target}})
            expect(${label} "_tags" FALSE)
            expect(${label} "samples" TRUE)
            if(function STREQUAL "limited_tag")
                expect(${label} "_tag_weights" FALSE)
                expect_count(${label} "${${target}_volatile_read}" 4)
            endif()
        endforeach()
        foreach(mode "-fno-peel-loops" "-fpeel-times=2")
            set(label "${target}-${function}${mode}")
            compile(${label} -O2 ${mode} ${${target}})
            expect(${label} "_tags" TRUE)
        endforeach()
    endforeach()
    set(function limited_tag)
    compile(${target}-limited-four -O3 -fpeel-times=4 ${${target}})
    expect(${target}-limited-four "_tags" FALSE)
    foreach(mode Os Oz)
        compile(${target}-limited-${mode} -${mode} ${${target}})
        expect(${target}-limited-${mode} "_tags" TRUE)
        compile(${target}-limited-${mode}-enabled -${mode} -fpeel-loops ${${target}})
        expect(${target}-limited-${mode}-enabled "_tags" TRUE)
    endforeach()
    set(function read_observed_tag)
    compile(${target}-observed-tag -O3 ${${target}})
    expect(${target}-observed-tag "_tags" TRUE)
    expect(${target}-observed-tag "${${target}_tag_read}" TRUE)
endforeach()

# An extent bounds the backedge even when the last header can enter a
# body that takes a different exit. Disabling the extent proof keeps it rolled.
set(function weighted_sentinel)
foreach(target IN LISTS both_orders_${TEST_ARCH})
    compile(${target}-extent-exits -O3 ${${target}})
    expect(${target}-extent-exits "_tags" FALSE)
    expect(${target}-extent-exits "samples" TRUE)
    compile(${target}-extent-exits-disabled -O3 -fno-loop-bounds-from-extents ${${target}})
    expect(${target}-extent-exits-disabled "_tags" TRUE)
endforeach()

if(TEST_ARCH STREQUAL "mips")
    # Samples before the loop can include calls that never reach its header.
    # Only the profile that samples the loop itself pays for its copied text.
    file(WRITE "${OUTPUT}/find-tag-cold.prof"
        "find_tag:30000:10000\n 0: 10000\n 1: 10000\n 2: 10000\n 3: 0\n 4: 0\n 5: 0\n 6: 0\n 7: 0\n 9: 0\n")
    file(WRITE "${OUTPUT}/find-tag-hot.prof"
        "find_tag:230000:10000\n 0: 10000\n 1: 10000\n 2: 10000\n 3: 40000\n 4: 40000\n 5: 40000\n 6: 40000\n 7: 30000\n 9: 10000\n")
    file(READ "${OUTPUT}/find-tag-hot.prof" sampled_loop)
    file(WRITE "${OUTPUT}/find-tag-rare.prof" "${sampled_loop}find_sample:100000000:100000000\n 0: 100000000\n")
    set(function find_tag)
    foreach(target mips mipsel)
        foreach(heat cold hot rare)
            compile(${target}-sampled-${heat} -O2 "-fprofile-sample-use=${OUTPUT}/find-tag-${heat}.prof" ${${target}})
            if(heat STREQUAL "hot")
                expect(${target}-sampled-${heat} "_tags" FALSE)
            else()
                expect(${target}-sampled-${heat} "_tags" TRUE)
            endif()
        endforeach()
    endforeach()

    # A once-per-call search in mutable data keeps the shared load and loop
    # when specializing its induction would only duplicate the match sites.
    set(function find_sample)
    foreach(target mips mipsel)
        compile(${target}-mutable-search -O3 ${${target}})
        expect(${target}-mutable-search "samples" TRUE)
        expect(${target}-mutable-search "\tlw\t[^\n]*,12[(]" FALSE)
    endforeach()
endif()

# Only the multiply and add on the accumulator of prime_weights survive
# each copy. The product of the immutable halfword and its weight folds.
set(SOURCE "${directory}/loop_peeling.x")
set(function prime_weights)
foreach(target IN LISTS both_orders_${TEST_ARCH})
    foreach(limit 15 16)
        set(label "${target}-prime-${limit}")
        compile(${label} -O2 -fno-unroll-loops -fpeel-limit=${limit} ${${target}})
        if(limit EQUAL 16)
            expect(${label} "_primes" FALSE)
        else()
            expect(${label} "_primes" TRUE)
        endif()
    endforeach()
endforeach()

# Price decided conversions, distinct wide literals and offsets that do not
# fit in a memory operand. Disable grouping and packing to isolate the limit.
set(sysv ${x86} -mabi=sysv_abi)
set(ms ${x86} -mabi=ms_abi)
set(cross_x ${x86} -mabi=x)
set(abis_x86_64 cross_x sysv ms)
set(abis_aarch64 aarch64)
set(abis_mips mips mipsel)
foreach(target IN LISTS abis_${TEST_ARCH})
    set(weighted_steps_limit 10)
    set(repeated_terms_limit 12)
    set(changed_terms_limit 20)
    set(pointer_steps_limit 7)
    set(literal_steps_limit 8)
    set(distant_steps_limit 15)
    if(target MATCHES "^mips")
        set(loop_branch "${mips_branch}")
        set(literal_steps_limit 16)
    elseif(target STREQUAL "aarch64")
        set(loop_branch "\tb[.][a-z]+ ")
    else()
        set(loop_branch "${x86_branch}")
        set(distant_steps_limit 12)
    endif()
    set(SOURCE "${directory}/peel_values.x")
    foreach(function weighted_steps repeated_terms changed_terms literal_steps
                     distant_steps pointer_steps)
        set(label "${target}-${function}")
        set(flags -O2 -ffp-contract=off -fno-unroll-loops -fno-tree-slp-vectorize ${${target}})
        set(limit ${${function}_limit})
        math(EXPR below "${limit} - 1")
        compile(${label}-below ${flags} -fpeel-limit=${below})
        expect(${label}-below "${loop_branch}" TRUE)
        compile(${label}-fits ${flags} -fpeel-limit=${limit})
        expect(${label}-fits "${loop_branch}" FALSE)
    endforeach()

    # Distinct fields of the same object cannot overlap. Reading through
    # another pointer must still observe an overlapping write, including
    # a may_alias view or an object backed by storage.
    if(target MATCHES "^mips")
        set(word_read "\tlw\t")
    elseif(target STREQUAL "aarch64")
        set(word_read "\tld[pr] w")
    else()
        set(word_read "\t(mov|add)l\t[^,\n]*[(][^\n]*[)], %")
    endif()
    set(function disjoint_sum)
    compile(${target}-alias-rows -O3 -fpeel-limit=4096 ${${target}})
    expect(${target}-alias-rows "${word_read}" FALSE)
    foreach(function row_sum loose_sum storage_sum)
        read_function(${target}-alias-rows)
        expect(${target}-alias-rows "${word_read}" TRUE)
    endforeach()

    # Only the preset trial can use the eliminated work to pay for
    # the stores and their literals beyond the default pass count.
    set(function fill_keys)
    compile(${target}-keys -O3 ${${target}})
    expect(${target}-keys "${loop_branch}" FALSE)
    compile(${target}-keys-limit -O3 -fpeel-times=16 ${${target}})
    expect(${target}-keys-limit "${loop_branch}" TRUE)

    # A grouped integer stream in a runtime parent must pay for the
    # extra groups and fit the unchanged operation budget. One element
    # of this stream is supplied by the store in the parent.
    if(target MATCHES "^mips")
        set(function stream_hash)
        read_function(${target}-keys)
        expect_count(${target}-keys "\tlhu\t" 39)
        read_function(${target}-keys-limit)
        expect_count(${target}-keys-limit "\tlhu\t" 4)
        compile(${target}-stream-below -O3 -fpeel-limit=159 ${${target}})
        expect_count(${target}-stream-below "\tlhu\t" 4)
        compile(${target}-stream-fits -O3 -fpeel-limit=160 ${${target}})
        expect_count(${target}-stream-fits "\tlhu\t" 39)

        # Address setup takes the price from 66 to 82. The 30 redundant
        # reads pay for it under the preset, even with fetch charged.
        set(function copy_rows)
        set(flags -O2 -fno-unroll-loops ${${target}})
        compile(${target}-copy-rows ${flags})
        expect(${target}-copy-rows "${mips_branch}" FALSE)
        foreach(limit 72 81 82)
            compile(${target}-copy-rows-${limit} ${flags} -fpeel-limit=${limit})
            if(limit LESS 82)
                expect(${target}-copy-rows-${limit} "${mips_branch}" TRUE)
            else()
                expect(${target}-copy-rows-${limit} "${mips_branch}" FALSE)
            endif()
        endforeach()
    endif()

    # A frame reload can have the same opcode as a view read. Check
    # directly that no reference to the internal backing object remains.
    set(SOURCE "${codegen_source}")
    set(function forwarded_transform)
    set(flags -O3 -ffp-contract=off -fpeel-limit=4096 ${${target}})
    compile(${target}-views ${flags})
    expect(${target}-views "view_matrix" FALSE)
    compile(${target}-views-no-fre ${flags} -fno-tree-fre)
    expect(${target}-views-no-fre "view_matrix" TRUE)
endforeach()

# Copying six live recurrences can consume the available text and registers.
# Compare the resulting code in the speed presets and both MIPS byte orders.
set(SOURCE "${codegen_source}")
set(function tag_accumulators)
foreach(target IN LISTS both_orders_${TEST_ARCH})
    compile(${target}-accumulators-O3 -O3 ${${target}})
    expect(${target}-accumulators-O3 "_tags" FALSE)
    expect(${target}-accumulators-O3 "samples" TRUE)
endforeach()
if(TEST_ARCH STREQUAL "mips")
    foreach(triple mips-unknown-elf mipsel-unknown-elf)
        foreach(cpu r3000 mips32r2)
            compile(${triple}-${cpu}-accumulators -O3 -target ${triple} -march=${cpu} -mabi=o32)
            expect(${triple}-${cpu}-accumulators "_tags" TRUE)
        endforeach()
    endforeach()
endif()

# Equal loads within a copy also count once after the inner loop peels.
set(function forwarded_transform)
set(mipsel -target mipsel-unknown-elf -march=vr4300 -mabi=o32)
foreach(target IN LISTS both_orders_${TEST_ARCH})
    if(target STREQUAL "x86")
        set(product "\tmulss\t")
    elseif(target MATCHES "^mips")
        set(product "\tmul[.]s\t")
    else()
        set(product "\tfmul ")
    endif()
    compile(${target}-below -O3 -ffp-contract=off -fpeel-limit=175 ${${target}})
    string(REGEX MATCHALL "${product}" rolled "${text}")
    list(LENGTH rolled before)
    compile(${target}-fits -O3 -ffp-contract=off -fpeel-limit=176 ${${target}})
    string(REGEX MATCHALL "${product}" peeled "${text}")
    list(LENGTH peeled after)
    if(target STREQUAL "aarch64")
        if(NOT after EQUAL before)
            message(FATAL_ERROR "paired loads should keep the ordinary peel limit")
        endif()
        compile(aarch64-singles -O3 -ffp-contract=off -fpeel-limit=176 -fno-peephole2 ${aarch64})
        string(REGEX MATCHALL "${product}" peeled "${text}")
        list(LENGTH peeled after)
    endif()
    if(NOT after GREATER before)
        message(FATAL_ERROR "${target} did not peel the outer product at its folded cost")
    endif()
endforeach()

set(SOURCE "${CMAKE_CURRENT_LIST_DIR}/nested_loops.x")
set(ranges_x86_64 x86)
set(ranges_aarch64 aarch64)
foreach(target IN LISTS ranges_${TEST_ARCH})
    # Native scaled operands need no guarded pair of address recurrences.
    set(function paired_ranges)
    compile(${target}-ranges -O3 ${${target}})
    if(target STREQUAL "x86")
        expect(x86-ranges "imull[^\n]*,4[)]" TRUE)
    else()
        expect(aarch64-ranges "ldr w[^\n]*uxtw #2" TRUE)
    endif()
    # The count is exact, so the two reads have fixed offsets, or take the
    # bytes that the path stored.
    set(function fill_pair)
    compile(${target}-pair -O3 ${${target}})
    expect(${target}-pair "\tmovzbl\t[^\n]*,%[^\n]*[)],|\tldrb [^\n]*, [wx][0-9]+" FALSE)
    expect(${target}-pair "\tmovzbl\t1[(]|\tldrb [^\n]*, #1\\]" TRUE)

    set(function accumulate_columns)
    compile(${target}-nested -O3 -ffp-contract=off ${${target}})
    set(ordinary "${text}")
    compile(${target}-limited -O3 -ffp-contract=off -fpeel-times=16 ${${target}})
    if(NOT text STREQUAL ordinary)
        message(FATAL_ERROR "${target} changed the native indexed loop")
    endif()
endforeach()
if(TEST_ARCH STREQUAL "mips")
    foreach(triple mips-unknown-elf mipsel-unknown-elf)
        foreach(cpu vr4300 r3000 mips32r2)
            set(label ${triple}-${cpu})
            set(flags -O3 -target ${triple} -mabi=o32 -march=${cpu} -ffp-contract=off)
            set(function fill_pair)
            compile(${label}-pair ${flags})
            expect(${label}-pair "\tsb\t[^\n]*,1[(]" TRUE)
            expect(${label}-pair "\tlbu\t[^\n]*,-1[(]" FALSE)

            set(function accumulate_columns)
            compile(${label}-nested ${flags})
            expect_count(${label}-nested "\tmul[.]s\t" 20)
            compile(${label}-limited ${flags} -fpeel-times=16)
            expect_count(${label}-limited "\tmul[.]s\t" 4)

            set(function paired_ranges)
            compile(${label}-guard ${flags})
            expect(${label}-guard "(\tand\t|mov[nz] )" FALSE)
            if(cpu STREQUAL "mips32r2")
                expect(${label}-guard "\tmadd\t" TRUE)
                compile(${label}-separate ${flags} -fno-machine-combine)
                expect(${label}-separate "\tmadd\t" FALSE)
            endif()
            compile(${label}-masked ${flags} -fno-tree-loop-rotate)
            expect(${label}-masked "(\tand\t|mov[nz] )" TRUE)
            if(cpu STREQUAL "mips32r2")
                set(function scaled_sum)
                compile(${label}-conflict ${flags})
                expect(${label}-conflict "\tmadd\t" FALSE)
            endif()
        endforeach()
    endforeach()
endif()
