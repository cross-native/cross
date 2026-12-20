# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The relational operators are signaling comparisons and equality and truth
# tests quiet ones. Where the environment traps invalid, x86-64 $::fmin and
# $::fmax use quiet comparisons instead of MINSS/MAXSS; where it traps invalid
# or denormal operands or flushes, MIPS sign operations still preserve their
# operands' magnitudes and NaN payloads. An
# operation that may raise a trapped exception is kept even when its result
# is unused under -ffp-exception-behavior=strict, and fast-math identities
# keep it under maytrap and strict.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE MODEL OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile label)
    execute_process(COMMAND "${CC}" -S -O2 ${ARGN} "${SOURCE}" -o "${OUTPUT}/${label}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed to compile\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}/${label}.s" assembly)
    set(assembly "${assembly}" PARENT_SCOPE)
endfunction()

function(function_text result function)
    string(FIND "${assembly}" "\n${function}:\n" start)
    string(FIND "${assembly}" "\n.size ${function}," end)
    if(start EQUAL -1 OR end EQUAL -1)
        message(FATAL_ERROR "no function ${function} in\n${assembly}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} text)
    set(${result} "${text}" PARENT_SCOPE)
endfunction()

# label function pattern: the function must (or with "!" must not) match.
function(expect label function pattern)
    function_text(text ${function})
    if(pattern MATCHES "^!(.*)")
        if(text MATCHES "${CMAKE_MATCH_1}")
            message(FATAL_ERROR "${label}: ${function} matches '${CMAKE_MATCH_1}'\n${text}")
        endif()
    elseif(NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${label}: ${function} does not match '${pattern}'\n${text}")
    endif()
endfunction()

set(trapping "--model=${MODEL}" -mprofile=trapping-fp)
set(strict ${trapping} -ffp-exception-behavior=strict)

if(TEST_ARCH STREQUAL "x86_64")
    set(x86 -target x86_64-unknown-linux-gnu -DX87)

    compile(x86-default ${x86})
    expect(x86-default less "\tcomiss\t")
    expect(x86-default equal "\tucomiss\t")
    expect(x86-default equal "!\tcomiss\t")
    expect(x86-default zero "\tucomisd\t")
    expect(x86-default less80 "\tfcomip\t")
    expect(x86-default minimum "\tminss\t")
    expect(x86-default maximum "\tmaxsd\t")
    expect(x86-default discarded "!\t(sqrtsd|mulsd|comisd|cvtsd2ss)\t")

    foreach(isa default avx)
        if(isa STREQUAL avx)
            compile(x86-trapping-${isa} ${x86} ${strict} -mavx)
            set(v v)
        else()
            compile(x86-trapping-${isa} ${x86} ${strict})
            set(v "")
        endif()
        expect(x86-trapping-${isa} less "\t${v}comiss\t")
        expect(x86-trapping-${isa} minimum "!\t${v}minss\t")
        expect(x86-trapping-${isa} minimum "\t${v}ucomiss\t")
        expect(x86-trapping-${isa} maximum "!\t${v}maxsd\t")
        expect(x86-trapping-${isa} maximum "\t${v}ucomisd\t")
        foreach(operation sqrtsd mulsd comisd cvtsd2ss)
            expect(x86-trapping-${isa} discarded "\t${v}${operation}\t")
        endforeach()
    endforeach()
    # Under maytrap and the default ignore, operations whose results are unused
    # go, while operations keep the forms that raise only what the source's
    # operations raise.
    foreach(behavior maytrap default)
        if(behavior STREQUAL maytrap)
            compile(x86-${behavior} ${x86} ${trapping} -ffp-exception-behavior=maytrap)
        else()
            compile(x86-${behavior} ${x86} ${trapping})
        endif()
        expect(x86-${behavior} minimum "!\tminss\t")
        expect(x86-${behavior} discarded "!\t(sqrtsd|mulsd|comisd|cvtsd2ss)\t")
    endforeach()

    # A fast-math identity deletes an operation where nothing it may raise traps,
    # or where the behavior is ignore.
    compile(x86-fast ${x86} -ffast-math)
    expect(x86-fast scaled "!\tmulsd\t")
    compile(x86-fast-trapping ${x86} ${strict} -ffast-math)
    expect(x86-fast-trapping scaled "\tmulsd\t")
    compile(x86-fast-maytrap ${x86} ${trapping} -ffp-exception-behavior=maytrap -ffast-math)
    expect(x86-fast-maytrap scaled "\tmulsd\t")
    compile(x86-fast-ignore ${x86} ${trapping} -ffast-math)
    expect(x86-fast-ignore scaled "!\tmulsd\t")
    return()
endif()

set(vr4300 -target mips-unknown-elf -march=vr4300 -mabi=o32)
compile(mips-default ${vr4300})
expect(mips-default negated "!\tneg[.]s\t")
expect(mips-default negated "\txor\t")
expect(mips-default negated64 "!\tneg[.]d\t")
expect(mips-default negated64 "\tdmfc1\t")
expect(mips-default absolute "!\tabs[.]s\t")
expect(mips-default absolute "\tmfc1\t")
expect(mips-default absolute64 "!\tabs[.]d\t")
expect(mips-default absolute64 "\tdmfc1\t")
expect(mips-default discarded "!\t(sqrt|mul|c[.]lt|cvt[.]s)[.]d\t")

compile(mips-trapping ${vr4300} ${strict})
expect(mips-trapping negated "!\tneg[.]s\t")
expect(mips-trapping negated "\txor\t")
expect(mips-trapping negated64 "!\tneg[.]d\t")
expect(mips-trapping negated64 "\tdmfc1\t")
expect(mips-trapping less "\tc[.]lt[.]s\t")
expect(mips-trapping equal "\tc[.]eq[.]s\t")
foreach(operation "sqrt[.]d" "mul[.]d" "c[.]lt[.]d" "cvt[.]s[.]d")
    expect(mips-trapping discarded "\t${operation}\t")
endforeach()
compile(mips-ignore ${vr4300} ${trapping})
expect(mips-ignore negated "!\tneg[.]s\t")
expect(mips-ignore negated "\txor\t")
expect(mips-ignore discarded "!\t(sqrt|mul|c[.]lt|cvt[.]s)[.]d\t")

# MIPS II reaches the sign word of a double through the carrier cell.
compile(r6000-trapping -target mips-unknown-elf -march=r6000 -mabi=o32 ${strict})
expect(r6000-trapping negated64 "!\tneg[.]d\t")
expect(r6000-trapping negated64 "\tsdc1\t")

# The VR4300 still needs bitwise forms under finite-only assumptions,
# since denormals are finite and the arithmetic forms can trap on them.
compile(vr4300-finite ${vr4300} -ffinite-math-only)
expect(vr4300-finite negated "!\tneg[.]s\t")
expect(vr4300-finite absolute "!\tabs[.]s\t")
compile(74kf-finite -target mips-unknown-elf -march=74kf -mabi=o32 -ffinite-math-only)
expect(74kf-finite negated "\tneg[.]s\t")
expect(74kf-finite absolute64 "\tabs[.]d\t")
compile(74kf-strict -target mips-unknown-elf -march=74kf -mabi=o32 -ffinite-math-only ${strict})
expect(74kf-strict negated "!\tneg[.]s\t")
expect(74kf-strict absolute64 "!\tabs[.]d\t")
compile(74kf-honor-nan -target mips-unknown-elf -march=74kf -mabi=o32 -ffinite-math-only -fno-finite-math-only)
expect(74kf-honor-nan negated "!\tneg[.]s\t")
expect(74kf-honor-nan absolute64 "!\tabs[.]d\t")

foreach(cpu mips32r6 mips64r6 custom-abs2008)
    compile(${cpu} -target mips-unknown-elf -march=${cpu} -mabi=o32 ${strict})
    expect(${cpu} negated "\tneg[.]s\t")
    expect(${cpu} negated64 "\tneg[.]d\t")
    expect(${cpu} absolute "\tabs[.]s\t")
    expect(${cpu} absolute64 "\tabs[.]d\t")
endforeach()
# A selectable NaN encoding alone does not establish ABS2008 mode.
compile(nan2008 -target mips-unknown-elf -march=mips32r2 -mnan2008 -mabi=o32)
expect(nan2008 negated "!\tneg[.]s\t")
expect(nan2008 absolute64 "!\tabs[.]d\t")

set(sign_source "${CMAKE_CURRENT_LIST_DIR}/sign_mips.x")
# A naked sign operation takes its scratches from its clobber contract.
foreach(operation NEGATE ABSOLUTE)
    execute_process(COMMAND "${CC}" -mprofile=n64 -O2 -DTRAPPING -DTEST_NAKED
        -DMISSING_${operation}_SCRATCH -S "${sign_source}" -o "${OUTPUT}/missing-${operation}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(status EQUAL 0 OR NOT errors MATCHES "needs a register; declare more registers in its clobber contract")
        message(FATAL_ERROR "expected a diagnostic for the missing ${operation} scratch\n${errors}")
    endif()
endforeach()

execute_process(COMMAND "${CC}" -mprofile=psp-allegrex -O2 -DSINGLE_ONLY
    -S "${sign_source}" -o "${OUTPUT}/allegrex.s" RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Allegrex sign operations failed to compile\n${errors}")
endif()
file(READ "${OUTPUT}/allegrex.s" assembly)
expect(allegrex negate32 "!\tneg[.]s\t")
expect(allegrex negate32 "\txor\t")
expect(allegrex absolute32 "!\tabs[.]s\t")
expect(allegrex absolute32 "\tmfc1\t")
