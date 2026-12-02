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
set(x86_read "\t[a-z]+\t-?[0-9]*[(]%[a-z0-9]+(,%[a-z0-9]+,[0-9])?[)], ")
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

set(mips -target mips-unknown-elf -march=vr4300 -mabi=o32)
set(mips_branch "\tb[a-z]+\t")
foreach(mode "O2" "O3")
    compile(mips-${mode} -${mode} ${mips})
    expect(mips-${mode} "${mips_branch}" FALSE)
    expect_count(mips-${mode} "\tlw\t" 4)
endforeach()
compile(mips-no-peel -O2 -fno-peel-loops ${mips})
expect(mips-no-peel "${mips_branch}" TRUE)

# The search over table[8] makes at most eight passes: seven reads and
# tests, since the last pass leaves without testing, and no backward branch
# (on MIPS the last test may branch on equality, with the last pass's
# result in its branch-likely slot). Without the bound it stays a loop.
set(function searched)
set(mips_read "\tlw\t")
foreach(mode O2 O3)
    compile(x86-search-${mode} -${mode} ${x86})
    expect_count(x86-search-${mode} "${x86_read}" 7)
    expect_count(x86-search-${mode} "\tjne\t" 7)
    expect(x86-search-${mode} "\tje\t" FALSE)
    compile(mips-search-${mode} -${mode} ${mips})
    expect_count(mips-search-${mode} "${mips_read}" 7)
    expect_count(mips-search-${mode} "\tb(ne|eq)l?\t" 7)
    expect(mips-search-${mode} "\tbeq\t" FALSE)
endforeach()
foreach(target x86 mips)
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
foreach(target mips aarch64)
    compile(${target}-corners-O3 -O3 ${${target}})
    expect_count(${target}-corners-O3 "${${target}_halfword_store}" 8)
    foreach(mode "O3;-fno-peel-loops" "O2")
        string(REPLACE ";" "" label "${target}-corners-${mode}")
        compile(${label} -${mode} ${${target}})
        expect_count(${label} "${${target}_halfword_store}" 2)
    endforeach()
endforeach()

# The 64 copies of `mixed` keep 256 operations: with 64 passes allowed,
# -fpeel-limit=256 makes them, and 255 leaves one loop with one
# multiplication.
set(function mixed)
set(x86_multiply "\timull\t")
set(mips_multiply "\tmultu?\t")
set(aarch64_multiply "\t(mul|madd) ")
foreach(target x86 mips aarch64)
    compile(${target}-mixed-256 -O3 -fno-unroll-loops -fpeel-times=64
            -fpeel-limit=256 ${${target}})
    expect_count(${target}-mixed-256 "${${target}_multiply}" 64)
    compile(${target}-mixed-255 -O3 -fno-unroll-loops -fpeel-times=64
            -fpeel-limit=255 ${${target}})
    expect_count(${target}-mixed-255 "${${target}_multiply}" 1)
endforeach()

# `seventeen` makes one pass more than the default -fpeel-times allows and
# stays one loop; -fpeel-times=17 makes its copies, which keep 68
# operations, so -fpeel-limit=67 still leaves the loop.
set(function seventeen)
foreach(target x86 mips aarch64)
    compile(${target}-seventeen -O2 -fno-unroll-loops ${${target}})
    expect_count(${target}-seventeen "${${target}_multiply}" 1)
    compile(${target}-seventeen-times -O2 -fpeel-times=17 ${${target}})
    expect_count(${target}-seventeen-times "${${target}_multiply}" 17)
    compile(${target}-seventeen-limit -O2 -fno-unroll-loops -fpeel-times=17
            -fpeel-limit=67 ${${target}})
    expect_count(${target}-seventeen-limit "${${target}_multiply}" 1)
endforeach()

# `padded_digits` leaves its digit loop into another loop's header: the exit
# edge gets a block of its own, and at -O3 the ten passes that digits[10]
# allows become copies that each divide by ten, while -O2's limit and
# -fno-peel-loops keep one loop.
set(function padded_digits)
set(x86_divide "\timull\t[$]10, ")
set(mips_divide "\tmultu\t")
set(aarch64_divide "\tudiv ")
foreach(target x86 mips aarch64)
    compile(${target}-padded-O3 -O3 ${${target}})
    expect_count(${target}-padded-O3 "${${target}_divide}" 10)
    foreach(mode "O3;-fno-peel-loops" "O2")
        string(REPLACE ";" "" label "${target}-padded-${mode}")
        compile(${label} -${mode} ${${target}})
        expect_count(${label} "${${target}_divide}" 1)
    endforeach()
endforeach()

# Copies read what other copies stored. The copies of `forwarded_product`
# multiply view entries by forwarded constants, and the equal products
# merge: eight multiplications on x86-64, whose backend would keep sixteen.
# With every loop of `forwarded_transform` peeled, the vertices' reads of the
# product and the product's reads of the model forward on AArch64, leaving
# at most the view rows that each pass reads.
set(function forwarded_product)
compile(x86-forwarded-O3 -O3 ${x86})
expect_count(x86-forwarded-O3 "\tmulss\t" 8)
set(function forwarded_transform)
compile(aarch64-forwarded-peeled -O3 -fpeel-limit=4096 ${aarch64})
string(REGEX MATCHALL "\tldr s[0-9]+, " loads "${text}")
list(LENGTH loads count)
if(count GREATER 16)
    message(FATAL_ERROR
        "aarch64-forwarded-peeled: forwarded_transform makes ${count} floating loads\n${text}")
endif()

# Digit loops bounded by the values they divide: two copies of the minutes'
# loop at -O2, and ten of a u32's at -O3 but not at -O2 or within nine
# passes; each copy stores its digit.
set(x86_store "\tmovb\t%[a-z0-9]+, ")
set(mips_store "\tsb\t")
set(aarch64_store "\tstrb ")
foreach(target x86 mips aarch64)
    set(function minute_digits)
    compile(${target}-minutes -O2 ${${target}})
    expect_count(${target}-minutes "${${target}_store}" 2)
    compile(${target}-minutes-no-peel -O2 -fno-peel-loops ${${target}})
    expect_count(${target}-minutes-no-peel "${${target}_store}" 1)
    set(function word_digits)
    compile(${target}-words-O3 -O3 ${${target}})
    expect_count(${target}-words-O3 "${${target}_store}" 10)
    foreach(mode "O2" "O3;-fpeel-times=9" "O3;-fpeel-limit=72")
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
foreach(target x86 mips aarch64)
    foreach(mode O2 O3 "O3;-fpeel-limit=4096")
        string(REPLACE ";" "" label "${target}-observed-${mode}")
        compile(${label} -${mode} ${${target}})
        expect_count(${label} "${${target}_call}" 1)
    endforeach()
endforeach()
