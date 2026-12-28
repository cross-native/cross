# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Floating values take FPRs on every hard-float CPU. FR=0 doubles and the
# singles of MIPS I-IV and FPXX MIPS32 code use even registers; a
# single-precision FPU also uses the odd ones unless -mno-odd-spreg, and so
# does FP32 MIPS32 code in functions without FR=0 doubles. MIPS I
# saves both halves of a preserved pair, separates a transfer into the odd
# half from the next use of the pair, and moves f64 words directly; floating
# comparisons branch directly into blocks with phis.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE SINGLE_SOURCE BRANCH_SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name source)
    execute_process(
        COMMAND "${CC}" -S -O2 -fno-eval-calls ${ARGN} "${source}"
                -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}.${name}.s" assembly)
    set(assembly "${assembly}" PARENT_SCOPE)
endfunction()

function(function_body assembly symbol result)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "the assembly does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

# An odd FPR named by a floating arithmetic, comparison, conversion, or move.
set(odd_arithmetic
    "\n\t[a-z]+[.][a-z.]+\t[^\n]*[$]f([0-9]*[13579])[,\n]")

foreach(cpu r3000 mips2 mips32 mips32r2 vr4300)
    # MIPS32 keeps to even registers under -mfpxx.
    set(fpu "")
    if(cpu MATCHES "^mips32")
        set(fpu -mfpxx)
    endif()
    foreach(triple mips mipsel)
        set(name "${cpu}-${triple}")
        compile(${name} "${SOURCE}"
                -target ${triple}-unknown-elf -mabi=o32 -march=${cpu} ${fpu})
        set(even "${assembly}")
        compile(${name}-single "${SINGLE_SOURCE}"
                -target ${triple}-unknown-elf -mabi=o32 -march=${cpu} ${fpu})
        string(APPEND even "${assembly}")
        compile(${name}-branch "${BRANCH_SOURCE}"
                -target ${triple}-unknown-elf -mabi=o32 -march=${cpu} ${fpu})
        string(APPEND even "${assembly}")
        function_body("${even}" fma32 body)
        if(body MATCHES "[\t ](lwc1|swc1)[\t ]" OR
           NOT body MATCHES "mul[.]s" OR NOT body MATCHES "add[.]s")
            message(FATAL_ERROR
                "${name}: f32 operands left their registers\n${body}")
        endif()
        if(even MATCHES "${odd_arithmetic}")
            message(FATAL_ERROR
                "${name}: an FR=0 FPU computes with odd register $f${CMAKE_MATCH_1}\n${even}")
        endif()
        function_body("${even}" from_u16 body)
        if(body MATCHES "bgez")
            message(FATAL_ERROR
                "${name}: a u16 conversion took the unsigned fix-up\n${body}")
        endif()
        function_body("${even}" contacts body)
        if(body MATCHES "bc1[tf]l?\t[^\n]*tmp")
            message(FATAL_ERROR
                "${name}: a floating comparison materialized a boolean for a branch\n${body}")
        endif()
    endforeach()
endforeach()

# FP32 MIPS32 code colors odd single registers where no FR=0 double could
# overlap them, and every function with a double keeps to even registers.
foreach(cpu mips32 mips32r2)
    compile(${cpu}-odd "${SINGLE_SOURCE}"
            -target mips-unknown-elf -mabi=o32 -march=${cpu})
    function_body("${assembly}" pressure32 body)
    if(NOT body MATCHES "${odd_arithmetic}")
        message(FATAL_ERROR "${cpu}: FP32 singles did not color odd registers\n${body}")
    endif()
    compile(${cpu}-pairs "${SOURCE}"
            -target mips-unknown-elf -mabi=o32 -march=${cpu})
    string(REGEX MATCHALL "\n[.]ent [a-z_0-9]+" entries "${assembly}")
    foreach(entry IN LISTS entries)
        string(REGEX REPLACE "\n[.]ent " "" symbol "${entry}")
        function_body("${assembly}" ${symbol} body)
        if(body MATCHES "\n\t[a-z]+[.]d\t" AND body MATCHES "${odd_arithmetic}")
            message(FATAL_ERROR
                "${cpu}: ${symbol} has doubles and odd register $f${CMAKE_MATCH_1}\n${body}")
        endif()
    endforeach()
endforeach()

# FP64A still has 64-bit FPRs, but single-precision values and
# Release 6 comparison results must use even registers.
foreach(cpu mips32r2 mips64r2 mips32r6)
    compile(${cpu}-fp64a "${SINGLE_SOURCE}"
            -target mips-unknown-elf -mabi=o32 -march=${cpu} -mfp64 -mno-odd-spreg)
    function_body("${assembly}" pressure32 body)
    if(body MATCHES "[$]f[0-9]*[13579][,\n]")
        message(FATAL_ERROR "${cpu}: FP64A singles used an odd register\n${body}")
    endif()
    compile(${cpu}-fp64a-branch "${BRANCH_SOURCE}"
            -target mips-unknown-elf -mabi=o32 -march=${cpu} -mfp64 -mno-odd-spreg)
    if(assembly MATCHES "\tcmp[.][^\n]*[.]s\t[$]f[0-9]*[13579],")
        message(FATAL_ERROR "${cpu}: FP64A single compare used an odd result register")
    endif()
endforeach()

# Their objects are FP32 with odd single registers; FPXX code, and MIPS II
# code, which has no odd single registers, is FPXX without them. The 32-bit
# carrier ABIs select FP32 on MIPS64 CPUs too, and MIPS IV, which has no odd
# single registers, is then FPXX; -mfp64 and x64 keep 64-bit FPRs.
find_program(LLVM_READELF NAMES llvm-readelf)
if(LLVM_READELF)
    foreach(case
            "o32|mips32||Hard float [(]double precision[)]|00000001"
            "o32|mips32r2||Hard float [(]double precision[)]|00000001"
            "o32|mips32|-mfpxx|Hard float [(]32-bit CPU, Any FPU[)]|00000000"
            "o32|mips2||Hard float [(]32-bit CPU, Any FPU[)]|00000000"
            "o32|mips64r2||Hard float [(]double precision[)]|00000001"
            "x32|mips64r2||Hard float [(]double precision[)]|00000001"
            "eabi32|mips64r2||Hard float [(]double precision[)]|00000001"
            "o32|r10000||Hard float [(]32-bit CPU, Any FPU[)]|00000000"
            "o32|mips64r2|-mfp64|Hard float [(]32-bit CPU, 64-bit FPU[)]|00000001"
            "o32|mips64r2|-mfp64 -mno-odd-spreg|Hard float compat [(]32-bit CPU, 64-bit FPU[)]|00000000"
            "x64|mips64r2||Hard float [(]32-bit CPU, 64-bit FPU[)]|00000001")
        string(REPLACE "|" ";" fields "${case}")
        list(GET fields 0 abi)
        list(GET fields 1 cpu)
        list(GET fields 2 fpu)
        list(GET fields 3 fp_abi)
        list(GET fields 4 flags)
        string(REPLACE " " "" fpu_suffix "${fpu}")
        separate_arguments(fpu UNIX_COMMAND "${fpu}")
        set(object "${OUTPUT}.${abi}-${cpu}${fpu_suffix}.o")
        execute_process(
            COMMAND "${CC}" -c -O2 -target mips-unknown-elf -mabi=${abi}
                    -march=${cpu} ${fpu} "${SINGLE_SOURCE}" -o "${object}"
            RESULT_VARIABLE status ERROR_VARIABLE stderr)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "${abi} ${cpu} ${fpu} object failed\n${stderr}")
        endif()
        execute_process(COMMAND "${LLVM_READELF}" -A "${object}"
                        OUTPUT_VARIABLE attributes)
        if(NOT attributes MATCHES "FP ABI: ${fp_abi}\n" OR
           NOT attributes MATCHES "FLAGS 1: ${flags}\n")
            message(FATAL_ERROR
                "${abi} ${cpu} ${fpu}: expected FP ABI '${fp_abi}', flags ${flags}\n${attributes}")
        endif()
    endforeach()
endif()

# FP32 doubles on a MIPS64 CPU keep to even registers; n64 selects 64-bit
# FPRs on the VR4300, whose doubles then take odd registers as well.
compile(mips64r2-o32 "${SOURCE}"
        -target mips-unknown-elf -mabi=o32 -march=mips64r2)
string(REGEX MATCHALL "\n[.]ent [a-z_0-9]+" entries "${assembly}")
foreach(entry IN LISTS entries)
    string(REGEX REPLACE "\n[.]ent " "" symbol "${entry}")
    function_body("${assembly}" ${symbol} body)
    if(body MATCHES "\n\t[a-z]+[.]d\t" AND body MATCHES "${odd_arithmetic}")
        message(FATAL_ERROR
            "mips64r2 o32: ${symbol} has doubles and odd register $f${CMAKE_MATCH_1}\n${body}")
    endif()
endforeach()
file(WRITE "${OUTPUT}.n64.x" "global f64 poly(in f64 x, in f64 a, in f64 b,
                                in f64 c, in f64 d) {
    return (((a * x + b) * x + c) * x + d) * (x + a) * (x + b) * (x + c);
}
")
compile(vr4300-n64 "${OUTPUT}.n64.x"
        -target mips64-unknown-elf -mabi=n64 -march=vr4300)
if(NOT assembly MATCHES "\n\t[a-z]+[.]d\t[^\n]*[$]f[0-9]*[13579][,\n]")
    message(FATAL_ERROR "n64 VR4300 doubles kept to even registers\n${assembly}")
endif()

# A preserved double's odd half has its own save. The callee's exact registers
# would leave the caller enough volatile ones.
compile(mips1 "${SOURCE}" -target mips-unknown-elf -mabi=o32 -march=r3000 -fno-ipa-ra)
function_body("${assembly}" across_o32 body)
string(REGEX MATCHALL "\n\t[a-z]+[.]d\t[$]f(2[02468]|30)," doubles "${body}")
if(NOT doubles)
    message(FATAL_ERROR "MIPS I across_o32 keeps no double in a preserved pair\n${body}")
endif()
foreach(double IN LISTS doubles)
    string(REGEX REPLACE ".*[$]f([0-9]+),.*" "\\1" even "${double}")
    math(EXPR odd "${even} + 1")
    if(NOT body MATCHES "swc1\t[$]f${odd},")
        message(FATAL_ERROR
            "MIPS I does not save $f${odd}, the odd half of $f${even}\n${body}")
    endif()
endforeach()
# A transfer into an odd half is separated from the next use of its pair,
# and o32 words reach the pair directly.
string(REGEX MATCHALL "mtc1\t[$][a-z0-9]+,[$]f[0-9]*[13579]\n\t[^\n]*"
       transfers "${assembly}")
if(NOT transfers)
    message(FATAL_ERROR "MIPS I moved no word into an odd half\n${assembly}")
endif()
foreach(transfer IN LISTS transfers)
    string(REGEX MATCH "^mtc1\t[$][a-z0-9]+,[$]f([0-9]+)" ignored "${transfer}")
    set(odd "${CMAKE_MATCH_1}")
    math(EXPR even "${odd} - 1")
    if(transfer MATCHES "\n\t[^\n]*[$]f(${even}|${odd})[,\n]" AND
       NOT transfer MATCHES "\n\t(mtc1|lwc1)\t")
        message(FATAL_ERROR "MIPS I uses $f${even} right after a transfer\n${transfer}")
    endif()
endforeach()
function_body("${assembly}" mixed body)
if(NOT body MATCHES "mtc1\t[$]t1,[$]f[0-9]*[13579]\n")
    message(FATAL_ERROR "MIPS I did not move an o32 high word into the odd half\n${body}")
endif()
# A value split around consecutive calls stores to its home once, and one
# that nothing reads between the calls is reloaded only after the second.
function_body("${assembly}" across body)
string(REGEX MATCHALL "swc1\t[$]f[0-9]+,[0-9]+[(][$]sp[)]" stores "${body}")
set(stored "")
foreach(store IN LISTS stores)
    if(store IN_LIST stored)
        message(FATAL_ERROR "MIPS I stores a split value's home twice: ${store}\n${body}")
    endif()
    list(APPEND stored "${store}")
endforeach()
string(REGEX MATCHALL "lwc1\t" reloads "${body}")
list(LENGTH reloads reload_count)
if(reload_count GREATER 8)
    message(FATAL_ERROR "MIPS I reloads split values between calls that do not read them\n${body}")
endif()

# MIPS32 Release 2 moves a double's high word with MTHC1/MFHC1; MIPS II
# code, which may not name the odd half, goes through the value's home.
compile(r2 "${SOURCE}" -target mips-unknown-elf -mabi=o32 -march=mips32r2)
function_body("${assembly}" mixed body)
if(NOT body MATCHES "mthc1")
    message(FATAL_ERROR "MIPS32R2 did not move a high word with MTHC1\n${body}")
endif()
compile(mips2 "${SOURCE}" -target mips-unknown-elf -mabi=o32 -march=mips2)
function_body("${assembly}" call_mixed body)
if(NOT body MATCHES "sdc1" OR body MATCHES "mfhc1|mthc1")
    message(FATAL_ERROR "MIPS II did not pass double words through memory\n${body}")
endif()

# The single-precision Allegrex FPU colors odd registers too, and declares
# no MIPS II ISA, under which assemblers reject them in arithmetic.
compile(allegrex "${SINGLE_SOURCE}" -mprofile=psp-allegrex)
if(NOT assembly MATCHES "${odd_arithmetic}" OR
   assembly MATCHES "[.]set mips2")
    message(FATAL_ERROR "Allegrex did not color odd registers\n${assembly}")
endif()
function_body("${assembly}" single_fma body)
if(body MATCHES "[\t ](lwc1|swc1)[\t ]")
    message(FATAL_ERROR "Allegrex f32 operands left their registers\n${body}")
endif()
compile(allegrex-even "${SINGLE_SOURCE}" -mprofile=psp-allegrex
        -mno-odd-spreg)
if(assembly MATCHES "${odd_arithmetic}" OR
   NOT assembly MATCHES "[.]set mips2")
    message(FATAL_ERROR "-mno-odd-spreg Allegrex used odd registers\n${assembly}")
endif()

# -fno-compare-branch-fusion keeps the materialized boolean.
compile(unfused "${BRANCH_SOURCE}" -mprofile=vr4300-o32
        -fno-compare-branch-fusion)
function_body("${assembly}" ge32 body)
if(NOT body MATCHES "bc1[tf]l?\t[^\n]*tmp")
    message(FATAL_ERROR "-fno-compare-branch-fusion fused a comparison\n${body}")
endif()
