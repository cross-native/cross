# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# --print-machine-after prints Machine IR after a named pass and at the
# points every target has, and leaves the assembly unchanged.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT ARCH)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must be set")
    endif()
endforeach()

if(ARCH STREQUAL "mips")
    set(flags -mprofile=vr4300-o32 -O2)
    set(names selection,fold-narrow-extensions,allocation,final)
elseif(ARCH STREQUAL "aarch64")
    set(flags -target aarch64-none-elf -O2)
    set(names selection,allocation,final)
else()
    set(flags -target x86_64-unknown-linux-gnu -O2)
    set(names selection,allocate-registers,allocation,final)
endif()

execute_process(
    COMMAND "${CC}" -S ${flags} "${SOURCE}" -o "${OUTPUT}-plain.s"
    RESULT_VARIABLE status ERROR_VARIABLE plain_stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "compilation failed\n${plain_stderr}")
endif()
execute_process(
    COMMAND "${CC}" -S ${flags} "${SOURCE}" -o "${OUTPUT}.s"
            --print-machine-after=${names}
    RESULT_VARIABLE status ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "compilation with --print-machine-after failed\n${stderr}")
endif()
file(WRITE "${OUTPUT}.dump" "${stderr}")
file(READ "${OUTPUT}-plain.s" plain)
file(READ "${OUTPUT}.s" printed)
if(NOT plain STREQUAL printed)
    message(FATAL_ERROR "--print-machine-after changed the assembly")
endif()

# The text printed after NAME for FUNCTION, up to the blank line ending it;
# its position in the output goes to `position`.
function(machine_dump result name function)
    foreach(header "# Machine IR after ${name}\nfunction ${function}\n"
                   "# Machine IR after ${name} (unchanged)\nfunction ${function}\n")
        string(FIND "${stderr}" "${header}" begin)
        if(begin GREATER_EQUAL 0)
            string(SUBSTRING "${stderr}" ${begin} -1 rest)
            string(FIND "${rest}" "\n\n" end)
            if(end GREATER_EQUAL 0)
                math(EXPR end "${end} + 1")
            endif()
            string(SUBSTRING "${rest}" 0 ${end} dump)
            set(${result} "${dump}" PARENT_SCOPE)
            set(position ${begin} PARENT_SCOPE)
            return()
        endif()
    endforeach()
    message(FATAL_ERROR "nothing printed after ${name} for ${function}\n${stderr}")
endfunction()

function(expect dump expected)
    string(FIND "${dump}" "${expected}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "expected '${expected}' in\n${dump}")
    endif()
endfunction()

machine_dump(selected selection machine_print_widen)
set(selected_at ${position})
machine_dump(allocated allocation machine_print_widen)
set(allocated_at ${position})
machine_dump(final final machine_print_widen)
if(NOT selected_at LESS allocated_at OR NOT allocated_at LESS position)
    message(FATAL_ERROR "the points are out of order\n${stderr}")
endif()
machine_dump(sum final machine_print_sum)
expect("${selected}" "\n  entry bb0\n")
expect("${selected}" "\nbb0 \"mir.bb.0\"\n")
expect("${final}" " finalized\n")

if(ARCH STREQUAL "mips")
    expect("${selected}" "\n  abi o32\n")
    expect("${selected}" "\n  %1:i32 = mips.sext %0:i8\n")
    # The parameter arrives sign-extended, so the extension folds away.
    machine_dump(folded fold-narrow-extensions machine_print_widen)
    expect("${folded}" "\n  $v0:i32 = copy uses(%0:i8)\n  return $v0:i32\n")
    string(FIND "${folded}" "mips.sext" extension)
    if(NOT extension EQUAL -1)
        message(FATAL_ERROR "the extension was not folded\n${folded}")
    endif()
    expect("${allocated}" "\n  %0:i8 integer -> $a0\n")
    expect("${selected}" "\n  %0:i8 = copy uses($a0:i8)\n")
    expect("${final}" "\n  frame-program stack-pointer $sp:i32 ")
    expect("${sum}" " = mips.phi bb")
    expect("${sum}" " load")

    # `all` names every pass and point.
    execute_process(
        COMMAND "${CC}" -S ${flags} "${SOURCE}" -o "${OUTPUT}-all.s"
                --print-machine-after=all
        RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "compilation with --print-machine-after=all failed\n${stderr}")
    endif()
    machine_dump(ignored hoist-parameter-captures machine_print_widen)
    machine_dump(ignored allocate-registers machine_print_widen)
    machine_dump(ignored elide-unused-spill-slots machine_print_widen)
    machine_dump(ignored final machine_print_sum)
elseif(ARCH STREQUAL "aarch64")
    expect("${selected}" "\n  %0:i8 = copy uses($w0:i8)\n")
    expect("${selected}" "\n  %1:i32 = aarch64.sxtb %0:i8\n")
    expect("${allocated}" "\n  %0:i8 integer -> $w0\n")
    # Finalization rewrites every register to its physical one.
    expect("${final}" "\n  return [aarch64.ret] uses($w0:i32)\n")
    expect("${final}" "\n  frame-program stack-pointer $sp:i64 ")
    expect("${sum}" " = aarch64.add ")
    expect("${sum}" " = aarch64.cmp ")
else()
    expect("${selected}" "\n  %1:i32 = x86.sext %0:i8\n")
    machine_dump(assigned allocate-registers machine_print_widen)
    expect("${assigned}" "\n  %1:i32($eax) = x86.sext %0:i8(")
    expect("${allocated}" "\n  %1:i32 integer -> $eax\n")
    expect("${final}" "\n  frame-program stack-pointer $rsp:i64 ")
    set(gpr "\\$[a-z][a-z0-9]*")
    if(NOT sum MATCHES " = x86[.]simd[.]movdqu[.]address [^\n]+, ${gpr}:i64, ${gpr}:i64, 4:u64, 0:s64 uses\\(${gpr}:i64, ${gpr}:i64\\) load\n")
        message(FATAL_ERROR "missing typed indexed load in\n${sum}")
    endif()
endif()
