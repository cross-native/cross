# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# -mabicalls code of SOURCE: the o32, n64, and x64 PIC and -mno-shared
# assembly sets up $gp, reaches objects, functions, and labels through the
# GOT, calls through $t9, and reloads $gp after calls where the callee may
# change it; thread-local objects use initial-exec or local-exec accesses
# off `rdhwr $3,$29`. -mno-abicalls code is the default and uses neither.
# cc -c and GNU as, when installed, encode each assembly alike with the same
# relocations. MODEL's ABIs show that pic_call_clobbers decides whether
# callers reload $gp, and invalid combinations are diagnosed.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE MODEL OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
find_program(LLVM_READELF NAMES llvm-readelf REQUIRED)
find_program(GNU_AS NAMES mips64-elf-as)
find_program(GNU_OBJDUMP NAMES mips64-elf-objdump)
file(REMOVE_RECURSE "${OUTPUT}")
file(MAKE_DIRECTORY "${OUTPUT}")

function(run_cc label)
    execute_process(COMMAND "${CC}" ${ARGN} RESULT_VARIABLE status OUTPUT_VARIABLE stdout
                    ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed\n${stdout}\n${stderr}")
    endif()
endfunction()

# The second call needs the GOT again. The frame puts its saved base
# beyond a signed displacement, including for the initial save.
file(WRITE "${OUTPUT}/distant.x" [=[// SPDX-License-Identifier: GPL-3.0-or-later
u32 use_buffer(u8 *p);
global u32 two_calls() {
    stack u8 bytes[40000];
    u32 x = use_buffer(bytes);
    return x + use_buffer(bytes);
}
]=])
run_cc("distant GOT save" -target mips-unknown-linux-gnu -march=vr4300 -mabi=o32
       -mabicalls -O2 -fcheck-machine-writes -c "${OUTPUT}/distant.x" -o "${OUTPUT}/distant.o")

function(expect label text)
    foreach(pattern IN LISTS ARGN)
        if(NOT text MATCHES "${pattern}")
            message(FATAL_ERROR "${label} lacks '${pattern}'\n${text}")
        endif()
    endforeach()
endfunction()

function(reject label text)
    foreach(pattern IN LISTS ARGN)
        if(text MATCHES "${pattern}")
            message(FATAL_ERROR "${label} has '${pattern}'\n${text}")
        endif()
    endforeach()
endfunction()

# The instruction words and the relocations of an object, through GNU
# objdump.
function(object_listing object result)
    execute_process(COMMAND "${GNU_OBJDUMP}" -d -r "${object}" OUTPUT_VARIABLE text
                    RESULT_VARIABLE status)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "cannot disassemble ${object}")
    endif()
    string(REPLACE ";" "," text "${text}")
    string(REPLACE "\n" ";" lines "${text}")
    set(listing "")
    foreach(line IN LISTS lines)
        if(line MATCHES "^ *[0-9a-f]+:\t([0-9a-f]+)[ \t]")
            string(APPEND listing " ${CMAKE_MATCH_1}")
        elseif(line MATCHES "^\t+([0-9a-f]+): (R_MIPS_[A-Z0-9_]+)\t(.*)$")
            string(APPEND listing "\n${CMAKE_MATCH_1} ${CMAKE_MATCH_2} ${CMAKE_MATCH_3}\n")
        endif()
    endforeach()
    set(${result} "${listing}" PARENT_SCOPE)
endfunction()

# variant(NAME "GNU-AS-OPTIONS" CC-OPTION...): the assembly in NAME.s, its
# cc -c object, which -mabicalls flags PIC and CPIC, and GNU as's object
# of the assembly with the same words and relocations.
function(variant name gnu_options)
    set(base "${OUTPUT}/${name}")
    # The checks read address pairs, which scheduling would part.
    list(APPEND ARGN -fno-schedule-insns2)
    run_cc("${name} assembly" -S -O2 ${ARGN} "${SOURCE}" -o "${base}.s")
    run_cc("${name} object" -c -O2 ${ARGN} "${SOURCE}" -o "${base}.o")
    execute_process(COMMAND "${LLVM_READELF}" -h "${base}.o" OUTPUT_VARIABLE header)
    if(NOT header MATCHES "Flags: +0x[0-9a-f]+, noreorder, pic, cpic")
        message(FATAL_ERROR "${name} object is not flagged PIC and CPIC\n${header}")
    endif()
    if(GNU_AS AND GNU_OBJDUMP)
        separate_arguments(gnu_options UNIX_COMMAND "${gnu_options}")
        execute_process(COMMAND "${GNU_AS}" ${gnu_options} --fatal-warnings "${base}.s"
                                -o "${base}.gnu.o"
                        RESULT_VARIABLE status ERROR_VARIABLE stderr)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "GNU as rejected ${name}\n${stderr}")
        endif()
        object_listing("${base}.o" cross)
        object_listing("${base}.gnu.o" gnu)
        if(NOT cross STREQUAL gnu)
            message(FATAL_ERROR "cc -c and GNU as encode ${name} differently\n"
                                "cc -c:${cross}\nGNU as:${gnu}")
        endif()
    endif()
    file(READ "${base}.s" assembly)
    set(assembly "${assembly}" PARENT_SCOPE)
endfunction()

set(static "__cross_static_[0-9]+_")
function(body name output)
    string(FIND "${assembly}" "\n${name}:\n" start)
    if(start LESS 0)
        message(FATAL_ERROR "missing function ${name}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 rest)
    string(FIND "${rest}" "\n.end ${name}\n" end)
    if(end LESS 0)
        message(FATAL_ERROR "missing end of function ${name}")
    endif()
    string(SUBSTRING "${rest}" 0 ${end} text)
    set(${output} "${text}" PARENT_SCOPE)
endfunction()

function(count_matches label text pattern expected)
    string(REGEX MATCHALL "${pattern}" matches "${text}")
    list(LENGTH matches count)
    if(NOT count EQUAL expected)
        message(FATAL_ERROR "${label}: expected ${expected} matches of ${pattern}, found ${count}\n${text}")
    endif()
endfunction()

function(check_reuse abi)
    body(pic_loop loop)
    body(pic_tls_pair tls)
    body(pic_call_twice calls)
    body(pic_indirect indirect)
    count_matches(${abi}-loop "${loop}" "%got(_disp)?\\(pic_loop_cell\\)" 1)
    count_matches(${abi}-tls "${tls}" "\trdhwr\t" 1)
    count_matches(${abi}-lazy-binding "${calls}" "%call16\\(scramble_gp\\)" 2)
    count_matches(${abi}-call-hint "${calls}" "R_MIPS_JALR,scramble_gp" 2)
    reject(${abi}-indirect "${indirect}" "R_MIPS_JALR")
    expect(${abi}-loop-preheader "${loop}" "%got(_disp)?\\(pic_loop_cell\\)[^\n]*\n[^:]*\tbeq")
    if(abi STREQUAL "n64")
        expect(n64-volatile-got "${loop}" "%got_disp\\(pic_loop_cell\\)\\(\\$25\\)")
        expect(n64-indirect-got "${indirect}" "%got_disp\\(pic_loop_cell\\)\\(\\$25\\)")
        reject(n64-volatile-got "${loop}" "\t(sd|ld)\t\\$28," "\tlui\t\\$28,")
    endif()
endfunction()

variant(o32-pic "-EB -32 -march=vr4300" -target mips-unknown-elf -march=vr4300 -fPIC)
expect(o32-pic "${assembly}"
    "^\\.abicalls\n\\.option pic2\n"
    "\tlui\t\\$gp,%hi\\(_gp_disp\\)\n\taddiu\t\\$gp,\\$gp,%lo\\(_gp_disp\\)\n\taddu\t\\$gp,\\$gp,\\$t9\n"
    "\tlw\t\\$t9,%call16\\(scramble_gp\\)\\(\\$gp\\)\n(\t\\.reloc[^\n]*\n)?\tjalr\t\\$t9\n[^\n]*\n\tlw\t\\$gp,[0-9]+\\(\\$sp\\)\n"
    "\tlw\t\\$t9,%got\\(${static}square\\)\\(\\$gp\\)\n\taddiu\t\\$t9,\\$t9,%lo\\(${static}square\\)\n(\t\\.reloc[^\n]*\n)?\tjalr\t\\$t9\n"
    "\tlw\t\\$[a-z0-9]+,%got\\(exported\\)\\(\\$gp\\)\n"
    "%got\\(${static}hidden\\)\\(\\$gp\\)\n\tlw\t\\$[a-z0-9]+,%lo\\(${static}hidden\\)"
    "\tlw\t\\$[a-z0-9]+,%got\\(twice\\)\\(\\$gp\\)\n"
    "%got\\(\\.Lcross\\.mips\\.[0-9_]+\\.bb\\.[0-9]+\\)\\(\\$gp\\)\n\taddiu"
    "%gottprel\\(tls_counter\\)" "\\.set push\n\\.set mips32r2\n\trdhwr\t\\$v1,\\$29\n\\.set pop\n"
    "%gottprel\\(partner_tls\\)" "%gottprel\\(${static}tls_bytes\\)"
    "\tlui\t\\$at,%tprel_hi\\(tls_table\\)\n" "%tprel_lo\\(tls_table\\)"
    "%gottprel\\(${static}tls_seed\\)"
    "\\.section \"\\.tdata\",\"awT\",@progbits" "\\.section \"\\.tbss\",\"awT\",@nobits")
reject(o32-pic "${assembly}" "\\.option pic0" "\tjal\t" "%hi\\(exported\\)")

check_reuse(o32)

# The caller can keep the high half of its value across the callback
# without making the wrapper save every callee-saved GPR at full width.
run_cc(callback -S -O2 -target mips-unknown-elf -march=vr4300 -mabi=o32
       -mabicalls -mno-shared -fcheck-machine-writes "${SOURCE}" -o "${OUTPUT}/callback.s")
file(READ "${OUTPUT}/callback.s" assembly)
string(REGEX MATCH "${static}invoke" wrapper "${assembly}")
body("${wrapper}" callback)
expect(o32-wrapper "${callback}" "\tjalr\t")
reject(o32-wrapper "${callback}" "\t(sd|ld)\t")

string(REGEX MATCH "${static}drop_result" dropped "${assembly}")
body("${dropped}" direct)
expect(o32-drop-result "${direct}" "partner_tls_bump")
reject(o32-drop-result "${direct}" "\t(sd|ld)\t")

# Private word arguments arrive in their canonical form even when
# position-independent calls keep the ABI's register order.
string(REGEX MATCH "${static}private_words" words "${assembly}")
body("${words}" inputs)
reject(o32-private-words "${inputs}" "\tsll\t[^\n]*,0\n")

variant(o32-no-shared "-EL -32 -march=r3000" -target mipsel-unknown-elf -march=r3000 -mabicalls
        -mno-shared)
expect(o32-no-shared "${assembly}"
    "\tlui\t\\$gp,%hi\\(__gnu_local_gp\\)\n\taddiu\t\\$gp,\\$gp,%lo\\(__gnu_local_gp\\)\n"
    "\\.option pic0\n\tjal\t__cross_group_triple\n\\.option pic2\n"
    "\tlw\t\\$t9,%call16\\(partner_add\\)\\(\\$gp\\)\n"
    "\tlw\t\\$[a-z0-9]+,%got\\(partner_value\\)\\(\\$gp\\)\n"
    "%hi\\(exported\\)")
reject(o32-no-shared "${assembly}" "_gp_disp" "%got\\(exported\\)")

variant(n64-pic "-EB -64 -march=mips3" -target mips64-unknown-elf -march=mips3 -mabi=n64 -fPIC)
expect(n64-pic "${assembly}"
    "\tsd\t\\$28,[0-9]+\\(\\$29\\)\n\tlui\t\\$28,%hi\\(%neg\\(%gp_rel\\(runtime_check\\)\\)\\)\n\tdaddu\t\\$28,\\$28,\\$25\n\tdaddiu\t\\$28,\\$28,%lo\\(%neg\\(%gp_rel\\(runtime_check\\)\\)\\)\n"
    "\tld\t\\$25,%call16\\(partner_add\\)\\(\\$28\\)\n"
    "\tld\t\\$[0-9]+,%got_disp\\(exported\\)\\(\\$28\\)\n"
    "\tld\t\\$[0-9]+,%got_page\\(${static}hidden\\)\\(\\$28\\)\n"
    "%got_ofst\\(${static}hidden\\)"
    "%gottprel\\(tls_counter\\)" "\\.set push\n\\.set mips32r2\n\trdhwr\t\\$3,\\$29\n\\.set pop\n"
    "\tlui\t\\$1,%tprel_hi\\(tls_table\\)\n")

check_reuse(n64)

variant(n64-no-shared "-EL -64 -march=mips64r2" -target mips64el-unknown-elf -march=mips64r2
        -mabi=n64 -mabicalls -mno-shared)
expect(n64-no-shared "${assembly}" "%hi\\(%neg\\(%gp_rel\\(runtime_check\\)\\)\\)"
       "\trdhwr\t\\$3,\\$29\n")
reject(n64-no-shared "${assembly}" "\\.set mips32r2\n\trdhwr")

variant(o32-pie "-EB -32 -march=mips32r2" -target mips-unknown-elf -march=mips32r2 -fpie)
expect(o32-pie "${assembly}" "_gp_disp" "%call16\\(partner_add\\)")

# Under x64, which lets calls change $gp, a function keeps no incoming $gp
# and reloads its own after calls.
variant(x64-pic "-EB -64 -march=mips3" -target mips64-unknown-elf -march=mips3 -mabi=x64 -fPIC)
expect(x64-pic "${assembly}"
    "\nruntime_check:\n[^\n]*\n\tlui\t\\$28,%hi\\(%neg\\(%gp_rel\\(runtime_check\\)\\)\\)\n"
    "\tld\t\\$25,%call16\\(scramble_gp\\)\\(\\$28\\)\n(\t\\.reloc[^\n]*\n)?\tjalr\t\\$25\n[^\n]*\n\tld\t\\$28,[0-9]+\\(\\$29\\)\n")

# -mno-abicalls code is the default: absolute addresses, direct calls, and
# local-exec accesses only.
run_cc(absolute -S -O2 -target mips-unknown-elf -march=vr4300 "${SOURCE}"
       -o "${OUTPUT}/absolute.s")
run_cc(no-abicalls -S -O2 -target mips-unknown-elf -march=vr4300 -mno-abicalls "${SOURCE}"
       -o "${OUTPUT}/no-abicalls.s")
file(READ "${OUTPUT}/absolute.s" absolute)
file(READ "${OUTPUT}/no-abicalls.s" no_abicalls)
if(NOT absolute STREQUAL no_abicalls)
    message(FATAL_ERROR "-mno-abicalls changed the default assembly")
endif()
expect(absolute "${absolute}" "\tjal\t" "%hi\\(exported\\)" "%tprel_hi\\(tls_counter\\)"
       "%tprel_hi\\(partner_tls\\)")
reject(absolute "${absolute}" "abicalls" "%got" "%call16" "%gottprel" "\\$gp")

# pic_call_clobbers: callers of gp_reload64 functions reload $gp under
# -mabicalls, and those functions keep no incoming $gp, unlike n64 ones.
set(model_source "${OUTPUT}/model.x")
file(WRITE "${model_source}" "u64 other(u64 x);\nglobal u64 value;\nglobal u64 model_call(u64 x) { return other(x) + value; }\n")
run_cc(gp_reload64 -S -O2 --model=${MODEL} -target mips64-unknown-elf -march=mips3
       -mabi=gp_reload64 -fPIC "${model_source}" -o "${OUTPUT}/gp_reload64.s")
file(READ "${OUTPUT}/gp_reload64.s" assembly)
expect(gp_reload64 "${assembly}"
       "\nmodel_call:\n[^\n]*\n\tlui\t\\$28,%hi\\(%neg\\(%gp_rel\\(model_call\\)\\)\\)\n"
       "\tjalr\t\\$25\n[^\n]*\n\tld\t\\$28,[0-9]+\\(\\$29\\)\n\tld\t\\$[0-9]+,%got_disp\\(value\\)")
run_cc(n64-model -S -O2 -target mips64-unknown-elf -march=mips3 -mabi=n64 -fPIC
       "${model_source}" -o "${OUTPUT}/n64-model.s")
file(READ "${OUTPUT}/n64-model.s" assembly)
expect(n64-model "${assembly}" "\tjalr\t\\$25\n[^\n]*\n\tld\t\\$[0-9]+,%got_disp\\(value\\)"
       "\tld\t\\$28,[0-9]+\\(\\$29\\)\n\tjr\t\\$31\n")

# A short call passes the GOT base directly. An ordinary external
# call between two such calls still requires a reload.
file(WRITE "${OUTPUT}/local.x" [=[// SPDX-License-Identifier: GPL-3.0-or-later
global volatile u32 cell;
u32 external(u32 x);
[[noinline]] static u32 read_cell(u32 x) { return x + cell; }
global u32 other(u32 x) { return x ^ cell; }
global u32 combine(u32 x) {
    u32 a = read_cell(x);
    u32 b = external(x);
    return a + read_cell(b);
}
]=])
function(local_calls name short)
    set(base "${OUTPUT}/${name}")
    set(flags -target mips-unknown-linux-gnu -march=mips32r2 -mabi=o32 -fPIC
              -fcheck-machine-writes ${ARGN})
    run_cc("${name}" -S ${flags} "${OUTPUT}/local.x" -o "${base}.s")
    run_cc("${name}" -c ${flags} "${OUTPUT}/local.x" -o "${base}.o")
    file(READ "${base}.s" assembly)
    body(combine calls)
    if(short)
        # Only the two exported functions form their own base.
        count_matches("${name}" "${assembly}" "_gp_disp" 4)
        count_matches("${name}" "${calls}" "\tbal\t" 2)
        count_matches("${name}" "${calls}" "\tlw\t\\$gp," 1)
        expect("${name}" "${calls}" "%call16\\(external\\)")
    else()
        reject("${name}" "${calls}" "\tbal\t")
    endif()
endfunction()
local_calls(local-size TRUE -Os)
local_calls(local-minimum TRUE -Oz)
local_calls(local-long FALSE -Os -mlong-calls)
local_calls(local-far FALSE -Os -falign-functions=65536)
local_calls(local-sections FALSE -Os -ffunction-sections)
local_calls(local-fixed FALSE -Os -fno-private-abi)
local_calls(local-opaque FALSE -Os -fno-ipa-ra)
local_calls(local-speed FALSE -O2)

# With the registered clobber contract, the recursive call cannot
# force the exported caller to save the entire preserved FPR bank.
file(WRITE "${OUTPUT}/recursive.x" [=[// SPDX-License-Identifier: GPL-3.0-or-later
global volatile u32 cell;
[[noinline]] static u32 sum(u32 x) {
    if (!x) return cell;
    return (sum(x - 1u32) ^ x) + cell;
}
global u32 exported(u32 x) { return sum(x) + cell; }
]=])
foreach(cpu IN ITEMS mips32r2 vr4300)
    set(base "${OUTPUT}/recursive-${cpu}")
    run_cc("recursive-${cpu}" -S -target mips-unknown-linux-gnu -march=${cpu} -mabi=o32
           -fPIC -Os -fcheck-machine-writes "${OUTPUT}/recursive.x" -o "${base}.s")
    file(READ "${base}.s" assembly)
    count_matches("recursive-${cpu}" "${assembly}" "\tbal\t" 2)
    reject("recursive-${cpu}" "${assembly}" "\tsdc1\t" "\tldc1\t")
endforeach()

# A private scalar call passes words in the same registers as o32.
run_cc(word-pic -S -target mips-unknown-linux-gnu -march=vr4300 -mabi=o32 -fPIC -Os
       -fcheck-machine-writes "${OUTPUT}/local.x" -o "${OUTPUT}/word-pic.s")
file(READ "${OUTPUT}/word-pic.s" assembly)
count_matches(word-pic "${assembly}" "\tbal\t" 2)
reject(word-pic "${assembly}" "\tsll\t")

# expect_error(LABEL PATTERN SOURCE-TEXT CC-OPTION...)
function(expect_error label pattern text)
    set(source "${OUTPUT}/${label}.x")
    file(WRITE "${source}" "${text}")
    execute_process(COMMAND "${CC}" -S ${ARGN} "${source}" -o "${OUTPUT}/${label}.s"
                    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(status EQUAL 0 OR NOT stderr MATCHES "${pattern}")
        message(FATAL_ERROR "${label}: expected '${pattern}'\n${stdout}${stderr}")
    endif()
endfunction()
set(plain "u32 g;\nglobal u32 read(u32 x) { return x + g; }\n")
expect_error(no-abicalls "MIPS position-independent code needs -mabicalls" "${plain}"
             -target mips-unknown-elf -fPIC -mno-abicalls)
expect_error(eabi "-mabicalls code is not defined for the 'eabi32' ABI" "${plain}"
             -target mips-unknown-elf -march=mips32 -mabi=eabi -fPIC)
expect_error(data-base "data_base 'mips-gp' uses \\$gp, which holds the GOT pointer" "${plain}"
             -target mips-unknown-elf -fPIC -mdata-bases=mips-gp)
expect_error(keep32 "keep32.x:2:8: error: the ABI preserves \\$gp, which -mabicalls code with 32-bit addresses sets up at entry"
             "${plain}" --model=${MODEL} -target mips-unknown-elf -mabi=gp_keep32 -fPIC)
expect_error(global-dynamic "TLS model 'global-dynamic' requires a hidden resolver call"
             "[[thread_local, tls_model(\"global-dynamic\")]] u32 tls;\nglobal u32 read() { return tls; }\n"
             -target mips-unknown-elf -fPIC)
expect_error(naked "naked.x:[0-9]+:[0-9]+: error: a naked function cannot reach symbols through the GOT"
             "u32 g;\n[[naked, clobber(\"t0\")]]\nglobal u32 bare(in u32 base \"a0\") -> \"v0\" {\n    register u32 result \"v0\";\n    register void *link \"ra\";\n    result = base + g;\n    $::_jr(link);\n}\n"
             -target mips-unknown-elf -fPIC)
set(wide_call "u32 sum(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, u32 i, u32 j, u32 k, u32 l, u32 m, u32 n);\n")
expect_error(t9-call "the call passes a value in \\$t9, which an -mabicalls call takes"
             "${wide_call}global u32 call() { return sum(1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32, 9u32, 10u32, 11u32, 12u32, 13u32, 14u32); }\n"
             -target mips-unknown-elf -mabi=x32 -fPIC)
expect_error(t9-function "the function takes a value in \\$t9, which -mabicalls callers set"
             "global u32 sum(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, u32 i, u32 j, u32 k, u32 l, u32 m, u32 n) { return a + n; }\n"
             -target mips-unknown-elf -mabi=x32 -fPIC)
