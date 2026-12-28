# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The forms of selects by the costs: without a conditional move, arithmetic
# where it costs no more than the branch, delay slot, and moves of the
# select otherwise, and the branches that cost less; Release 6 absolute
# values; unchanged conditional moves; and the moves of an edge that falls
# through empty blocks into its target or fills an empty delay slot instead
# of following a jump.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE MODEL OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -fno-eval-calls ${ARGN} "${SOURCE}"
                -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(body name symbol result)
    file(READ "${OUTPUT}.${name}.s" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${name} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".end ${symbol}\n" length)
    string(SUBSTRING "${tail}" 0 ${length} text)
    set(${result} "${text}" PARENT_SCOPE)
endfunction()

function(expect name symbol pattern)
    body(${name} ${symbol} text)
    if(NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${name} ${symbol} lacks '${pattern}':\n${text}")
    endif()
endfunction()

function(reject name symbol pattern)
    body(${name} ${symbol} text)
    if(text MATCHES "${pattern}")
        message(FATAL_ERROR "${name} ${symbol} has '${pattern}':\n${text}")
    endif()
endfunction()

set(branch "\t(beq|bne|beqz|bnez|bltz|bgez|blez|bgtz)l?\t")
set(absolute "\tsra\t[^\n]*,31\n\txor\t[^\n]*\n(\t[^\n]*\n)?\tsubu\t")

# A select reaches the backend where a budget asks if-conversion for it.
foreach(cpu r3000 vr4300)
    compile(${cpu}_forced -O2 -mprofile=${cpu}-o32 -fif-conversion-limit=12)
    foreach(symbol abs32 abs32_if abs32_ge)
        expect(${cpu}_forced ${symbol} "${absolute}")
        reject(${cpu}_forced ${symbol} "${branch}")
    endforeach()
    # -c, and c - 1, mask the kept value.
    expect(${cpu}_forced keep_if "subu\t[^\n]*,\\$zero,[^\n]*\n(\t[^\n]*\n)?\tand\t")
    reject(${cpu}_forced keep_if "${branch}")
    expect(${cpu}_forced keep_unless "addiu\t[^\n]*,-1\n(\t[^\n]*\n)?\tand\t")
    reject(${cpu}_forced keep_unless "${branch}")
    # f ^ ((t ^ f) & -c) costs no more than the branch around one move.
    expect(${cpu}_forced min32 "\tslt\t[^\n]*\n\tsubu\t")
    reject(${cpu}_forced min32 "${branch}")
    expect(${cpu}_forced pick_less "\txor\t[^\n]*\n(\t[^\n]*\n)?\tand\t")
    reject(${cpu}_forced pick_less "${branch}")
    # A zero test branches on the integer itself, which costs less than its
    # comparison and the arithmetic, and the two selects of one condition
    # share one branch; at size the arithmetic is shorter.
    expect(${cpu}_forced pick "${branch}")
    expect(${cpu}_forced pick_two "${branch}")
    # Only count branches chosen by if-conversion, before sharing returns.
    compile(${cpu}_forced_size -Os -fno-merge-function-tails -mprofile=${cpu}-o32 -fif-conversion
            -fif-conversion-limit=12)
    reject(${cpu}_forced_size pick "${branch}")
    reject(${cpu}_forced_size pick_two "${branch}")
    # A branch with its delay slot costs less than these sequences, so
    # if-conversion keeps it.
    compile(${cpu}_default -O3 -mprofile=${cpu}-o32)
    expect(${cpu}_default abs32 "${branch}")
    expect(${cpu}_default min32 "${branch}")
endforeach()
expect(vr4300_forced abs64 "\tdsra32\t[^\n]*,31\n")
reject(vr4300_forced abs64 "${branch}")
# The walk's minimum branches to its join, whose empty arm block the moves
# of the other edge fall through.
reject(r3000_default walk "\tb\t")
# Without branch-likely forms, the one move of the taken edge runs in the
# branch's slot where the fallthrough edge does not read its register,
# instead of after a jump.
compile(r3000_O2 -O2 -mprofile=r3000-o32)
foreach(symbol abs32 min32)
    expect(r3000_O2 ${symbol} "${branch}[^\n]*\n\tmove\t")
    reject(r3000_O2 ${symbol} "\tb\t")
endforeach()

# Costlier branches make if-conversion form these selects in the first
# place.
compile(costly -O2 -mprofile=r3000-o32 "--model=${MODEL}"
        -mtune=r3000-costly-branches)
foreach(symbol abs32 abs32_if min32 maxu32 pick_two)
    reject(costly ${symbol} "${branch}")
endforeach()
expect(costly abs32 "${absolute}")
expect(costly walk "${absolute}")

# Release 6 prefers SRA, XOR, and SUBU to a negation, comparison, and
# SELEQZ/SELNEZ/OR; its other selects, and the conditional moves of MIPS32
# Release 2 and Allegrex, keep their forms.
compile(release6 -O2 -target mips-unknown-elf -mabi=o32 -march=mips32r6)
expect(release6 abs32 "${absolute}")
reject(release6 abs32 "sel(eq|ne)z")
expect(release6 min32 "seleqz")
compile(release2 -O2 -target mips-unknown-elf -mabi=o32 -march=mips32r2)
compile(allegrex -O2 -mprofile=psp-allegrex)
foreach(name release2 allegrex)
    expect(${name} abs32 "mov[nz]")
    reject(${name} abs32 "\tsra\t")
    expect(${name} min32 "mov[nz]")
endforeach()
