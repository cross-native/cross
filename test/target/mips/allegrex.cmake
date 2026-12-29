# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE PAIR_SOURCE MIPS1_SOURCE F64_SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

find_program(LLVM_READOBJ NAMES llvm-readobj REQUIRED)
find_program(LLVM_READELF NAMES llvm-readelf REQUIRED)

function(run_cc label)
    execute_process(
        COMMAND "${CC}" ${ARGN}
        RESULT_VARIABLE status
        OUTPUT_VARIABLE stdout
        ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "${label} MIPS compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

set(eabi_assembly "${OUTPUT}.eabi.s")
set(baseline_assembly "${OUTPUT}.baseline.s")
set(eabi_object "${OUTPUT}.eabi.o")
set(o32_object "${OUTPUT}.o32.o")
set(mips1_assembly "${OUTPUT}.mips1.s")
set(mips1_object "${OUTPUT}.mips1.o")
set(mips2_object "${OUTPUT}.mips2.o")
set(pair_assembly "${OUTPUT}.pair.s")
set(pair_baseline_assembly "${OUTPUT}.pair-baseline.s")
set(pair_object "${OUTPUT}.pair.o")
set(pair_mips1_assembly "${OUTPUT}.pair-mips1.s")
set(pair_mips1_object "${OUTPUT}.pair-mips1.o")
set(pair_cross_be_assembly "${OUTPUT}.pair-cross-be.s")
set(pair_cross_be_object "${OUTPUT}.pair-cross-be.o")
set(pair_cross_le_assembly "${OUTPUT}.pair-cross-le.s")
set(pair_cross_le_object "${OUTPUT}.pair-cross-le.o")

run_cc(allegrex-assembly -S -O2 -mprofile=psp-allegrex "${SOURCE}"
       -o "${eabi_assembly}")
run_cc(allegrex-baseline-assembly -S -O2 -mprofile=psp-allegrex
       -mno-rotate -mno-cond-move "${SOURCE}" -o "${baseline_assembly}")
run_cc(allegrex-eabi-object -c -O2
       -target mipsallegrexel-sony-psp-elf "${SOURCE}" -o "${eabi_object}")
run_cc(allegrex-o32-object -c -O2 -mprofile=allegrex-o32 "${SOURCE}"
       -o "${o32_object}")
# Exercise the explicit load-delay NOP with no useful return slot.
run_cc(mips1-assembly -S -O1 -fno-delayed-branch -mprofile=r3000-o32
       "${MIPS1_SOURCE}" -o "${mips1_assembly}")
run_cc(mips1-object -c -O1 -mprofile=r3000-o32 "${MIPS1_SOURCE}"
       -o "${mips1_object}")
run_cc(mips2-object -c -O1 -mprofile=r6000-eabi "${MIPS1_SOURCE}"
       -o "${mips2_object}")
run_cc(allegrex-i64-pair-assembly -S -O2 -mprofile=psp-allegrex
       "${PAIR_SOURCE}" -o "${pair_assembly}")
run_cc(allegrex-i64-pair-baseline-assembly -S -O2
       -fno-machine-combine -mprofile=psp-allegrex
       "${PAIR_SOURCE}" -o "${pair_baseline_assembly}")
run_cc(allegrex-i64-pair-object -c -O2 -mprofile=psp-allegrex
       "${PAIR_SOURCE}" -o "${pair_object}")
run_cc(mips1-i64-pair-assembly -S -O2 -mprofile=r3000-o32
       "${PAIR_SOURCE}" -o "${pair_mips1_assembly}")
run_cc(mips1-i64-pair-object -c -O2 -mprofile=r3000-o32
       "${PAIR_SOURCE}" -o "${pair_mips1_object}")
run_cc(mips-cross-be-i64-pair-assembly -S -O2
       -target mips-unknown-elf "${PAIR_SOURCE}"
       -o "${pair_cross_be_assembly}")
run_cc(mips-cross-be-i64-pair-object -c -O2
       -target mips-unknown-elf "${PAIR_SOURCE}"
       -o "${pair_cross_be_object}")
run_cc(mips-cross-le-i64-pair-assembly -S -O2
       -target mipsel-unknown-elf "${PAIR_SOURCE}"
       -o "${pair_cross_le_assembly}")
run_cc(mips-cross-le-i64-pair-object -c -O2
       -target mipsel-unknown-elf "${PAIR_SOURCE}"
       -o "${pair_cross_le_object}")

file(READ "${eabi_assembly}" assembly)
foreach(pattern
        "\\.section \\.mdebug\\.eabi32"
        "\\.section \\.gcc_compiled_long32"
        "\\.word[^\n]*# rotrv"
        "\\.word[^\n]*# movn"
        # The EABI32 cursors place the floats in f12 and f13, and the
        # single-precision FPU compares them where they arrive.
        "c[.]eq[.]s[	 ]+[$]f12,[$]f13")
    if(NOT assembly MATCHES "${pattern}")
        message(FATAL_ERROR
            "Allegrex/EABI32 assembly is missing '${pattern}'\n${assembly}")
    endif()
endforeach()
if(assembly MATCHES "[	 ](daddu|dsubu|ld|sd|ldc1|sdc1)[	 ]")
    message(FATAL_ERROR
        "Allegrex assembly contains a MIPS-III/64-bit instruction\n${assembly}")
endif()

# A select against zero moves on the tested integer, without computing
# a boolean and without staging the result in $at.
foreach(symbol allegrex_nonzero allegrex_zero)
    string(FIND "${assembly}" "\n${symbol}:" start)
    string(SUBSTRING "${assembly}" ${start} -1 body)
    string(FIND "${body}" "\n.end ${symbol}" end)
    string(SUBSTRING "${body}" 0 ${end} body)
    if(body MATCHES "[\t ](sltu|sltiu|xori)[\t ]" OR
       body MATCHES "[$]1[^0-9]" OR
       NOT body MATCHES "\\.word[^\n]*# mov[nz] [$]2,[$][0-9]+,[$]4(\n|$)")
        message(FATAL_ERROR
            "Allegrex select against zero did not move on the integer\n${body}")
    endif()
endforeach()
# A function that ends in a conditional move or a rotation returns with
# its word in the delay slot.
foreach(case "allegrex_choose|movn" "allegrex_rotr|rotrv")
    string(REPLACE "|" ";" parts "${case}")
    list(GET parts 0 symbol)
    list(GET parts 1 mnemonic)
    string(FIND "${assembly}" "\n${symbol}:" start)
    string(SUBSTRING "${assembly}" ${start} -1 body)
    string(FIND "${body}" "\n.end ${symbol}" end)
    string(SUBSTRING "${body}" 0 ${end} body)
    if(NOT body MATCHES "\tjr\t[$]31\n\t[.]word\t0x[0-9a-f]+\t# ${mnemonic} [^\n]*$")
        message(FATAL_ERROR "${symbol} did not fill its return's delay slot\n${body}")
    endif()
endforeach()

file(READ "${pair_assembly}" pair)
# GNU as reads $t0-$t3 as registers 12-15 in EABI objects, so their GPRs
# are spelled by number.
foreach(text assembly pair)
    if("${${text}}" MATCHES "[$](t[0-9]|a[0-7]|v[01]|s[0-8]|ra|sp|fp|gp|at)[^0-9a-z_]")
        message(FATAL_ERROR
            "EABI32 assembly names a general register symbolically\n${${text}}")
    endif()
endforeach()
file(READ "${pair_baseline_assembly}" pair_baseline)
file(READ "${pair_mips1_assembly}" pair_mips1)
file(READ "${pair_cross_be_assembly}" pair_cross_be)
file(READ "${pair_cross_le_assembly}" pair_cross_le)
foreach(text pair pair_mips1 pair_cross_be pair_cross_le)
    if("${${text}}" MATCHES "[	 ](dadd|dsub|dmult|ddiv|dsll|dsrl|dsra|ld|sd)[a-z0-9.]*[	 ]")
        message(FATAL_ERROR
            "pre-MIPS-III i64 legalization emitted a 64-bit GPR instruction\n${${text}}")
    endif()
    foreach(pattern "[	 ]addu[	 ]" "[	 ]multu[	 ]"
                    "[	 ]sll[	 ]" "[	 ]srl[	 ]")
        if(NOT "${${text}}" MATCHES "${pattern}")
            message(FATAL_ERROR
                "pre-MIPS-III i64 legalization is missing '${pattern}'\n${${text}}")
        endif()
    endforeach()
endforeach()

# Wide shifts are legalized in MIR at every optimization setting. Both
# machine-combine settings must use word shifts instead of a per-bit loop.
foreach(text pair pair_baseline)
    if(NOT "${${text}}" MATCHES "[\t ]sllv[\t ]" OR
       NOT "${${text}}" MATCHES "[\t ]srlv[\t ]")
        message(FATAL_ERROR "i64 shift legalization is missing word shifts\n${${text}}")
    endif()
endforeach()

file(READ "${baseline_assembly}" baseline)
if(baseline MATCHES "# rotrv|# movn" OR
   NOT baseline MATCHES "[	 ]srlv[	 ]" OR
   NOT baseline MATCHES "[	 ](beq|bne)l?[	 ]")
    message(FATAL_ERROR
        "Allegrex extension disable switches did not affect selection\n${baseline}")
endif()
if(NOT assembly MATCHES "c\\.[a-z]+\\.s[^\r\n]*[\r\n]+[\t ][a-z][^\r\n]*[\r\n]+[\t ]bc1")
    message(FATAL_ERROR
        "Allegrex floating compare hazard was not separated\n${assembly}")
endif()

file(READ "${mips1_assembly}" mips1)
if(NOT mips1 MATCHES "\\.set mips1" OR
   NOT mips1 MATCHES "[\t ]lw[^\r\n]*[\r\n]+[\t ]nop")
    message(FATAL_ERROR
        "MIPS-I assembly is missing its ISA or load-delay marker\n${mips1}")
endif()

execute_process(
    COMMAND "${LLVM_READOBJ}" --file-headers "${eabi_object}"
    RESULT_VARIABLE eabi_status OUTPUT_VARIABLE eabi_header
    ERROR_VARIABLE eabi_error)
execute_process(
    COMMAND "${LLVM_READOBJ}" --file-headers "${o32_object}"
    RESULT_VARIABLE o32_status OUTPUT_VARIABLE o32_header
    ERROR_VARIABLE o32_error)
if(NOT eabi_status EQUAL 0 OR NOT o32_status EQUAL 0)
    message(FATAL_ERROR
        "cannot inspect Allegrex objects\n${eabi_error}\n${o32_error}")
endif()
foreach(pattern "Format: elf32-mips" "DataEncoding: LittleEndian"
                "EF_MIPS_ABI_EABI32" "EF_MIPS_ARCH_2")
    if(NOT eabi_header MATCHES "${pattern}")
        message(FATAL_ERROR
            "Allegrex EABI32 object is missing '${pattern}'\n${eabi_header}")
    endif()
endforeach()
foreach(pattern "Format: elf32-mips" "DataEncoding: LittleEndian"
                "EF_MIPS_ABI_O32" "EF_MIPS_ARCH_2")
    if(NOT o32_header MATCHES "${pattern}")
        message(FATAL_ERROR
            "Allegrex o32 object is missing '${pattern}'\n${o32_header}")
    endif()
endforeach()

execute_process(
    COMMAND "${LLVM_READOBJ}" --file-headers "${mips1_object}"
    RESULT_VARIABLE mips1_status OUTPUT_VARIABLE mips1_header
    ERROR_VARIABLE mips1_error)
execute_process(
    COMMAND "${LLVM_READOBJ}" --file-headers "${mips2_object}"
    RESULT_VARIABLE mips2_status OUTPUT_VARIABLE mips2_header
    ERROR_VARIABLE mips2_error)
if(NOT mips1_status EQUAL 0 OR NOT mips2_status EQUAL 0)
    message(FATAL_ERROR
        "cannot inspect early-MIPS objects\n${mips1_error}\n${mips2_error}")
endif()
foreach(pattern "DataEncoding: BigEndian" "EF_MIPS_ABI_O32")
    if(NOT mips1_header MATCHES "${pattern}")
        message(FATAL_ERROR
            "R3000/o32 object is missing '${pattern}'\n${mips1_header}")
    endif()
endforeach()
if(mips1_header MATCHES "EF_MIPS_ARCH_[2-9]")
    message(FATAL_ERROR
        "R3000 object was tagged with a later MIPS ISA\n${mips1_header}")
endif()
foreach(pattern "DataEncoding: BigEndian" "EF_MIPS_ABI_EABI32"
                "EF_MIPS_ARCH_2")
    if(NOT mips2_header MATCHES "${pattern}")
        message(FATAL_ERROR
            "R6000/EABI32 object is missing '${pattern}'\n${mips2_header}")
    endif()
endforeach()

execute_process(
    COMMAND "${LLVM_READELF}" -A "${eabi_object}"
    RESULT_VARIABLE abi_status OUTPUT_VARIABLE abi_flags
    ERROR_VARIABLE abi_error)
execute_process(
    COMMAND "${LLVM_READELF}" -A "${o32_object}"
    RESULT_VARIABLE o32_abi_status OUTPUT_VARIABLE o32_abi_flags
    ERROR_VARIABLE o32_abi_error)
if(NOT abi_status EQUAL 0 OR
   NOT abi_flags MATCHES "ISA: MIPS2" OR
   NOT abi_flags MATCHES "GPR size: 32" OR
   NOT abi_flags MATCHES "CPR1 size: 32" OR
   NOT abi_flags MATCHES "FP ABI: Hard float [(]single precision[)]")
    message(FATAL_ERROR
        "Allegrex object has incorrect ABI flags\n${abi_flags}\n${abi_error}")
endif()
if(NOT o32_abi_status EQUAL 0 OR
   NOT o32_abi_flags MATCHES "FP ABI: Hard float [(]single precision[)]")
    message(FATAL_ERROR
        "Allegrex o32 object lost single-float metadata\n${o32_abi_flags}\n${o32_abi_error}")
endif()

execute_process(
    COMMAND "${CC}" -S -O0 -mprofile=psp-allegrex "${F64_SOURCE}"
            -o "${OUTPUT}.f64.s"
    RESULT_VARIABLE f64_status OUTPUT_VARIABLE f64_stdout
    ERROR_VARIABLE f64_stderr)
if(f64_status EQUAL 0)
    file(READ "${OUTPUT}.f64.s" f64_assembly)
endif()
if(NOT f64_status EQUAL 0 OR f64_assembly MATCHES "[.]d[\t ]|[sl]dc1")
    message(FATAL_ERROR
        "Allegrex f64 code needs more than its FPU\n${f64_stderr}\n${f64_assembly}")
endif()

execute_process(
    COMMAND "${CC}" -S -O0 -mprofile=psp-allegrex -mno-single-float
            "${F64_SOURCE}" -o "${OUTPUT}.invalid-cpu.s"
    RESULT_VARIABLE cpu_status OUTPUT_VARIABLE cpu_stdout
    ERROR_VARIABLE cpu_stderr)
if(cpu_status EQUAL 0 OR
   NOT cpu_stderr MATCHES "CPU baseline cannot be disabled")
    message(FATAL_ERROR
        "Allegrex CPU-baseline validation is missing\n${cpu_stdout}\n${cpu_stderr}")
endif()

execute_process(
    COMMAND "${CC}" -S -O0 -mprofile=psp-allegrex -mvfpu "${SOURCE}"
            -o "${OUTPUT}.vfpu.s"
    RESULT_VARIABLE vfpu_status OUTPUT_VARIABLE vfpu_stdout
    ERROR_VARIABLE vfpu_stderr)
if(vfpu_status EQUAL 0 OR
   NOT vfpu_stderr MATCHES "overlapping scalar/vector/matrix register lowering")
    message(FATAL_ERROR
        "Allegrex VFPU boundary diagnostic is missing\n${vfpu_stdout}\n${vfpu_stderr}")
endif()
