# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The ld tool: help and version, the default output and layout, -e, -Ttext,
# --defsym, -Map and -M, --gc-sections with --print-gc-sections, -s, the
# options of a two-step static build (-d, -nostdlib, --no-eh-frame-hdr,
# --gc-keep-exported), --fatal-warnings, and diagnostics that name files,
# sections, and symbols:
# undefined and duplicate symbols, relocation overflow, unpaired %hi,
# references into discarded sections, objects whose ABI, floating-point ABI,
# class, or byte order disagree, and abicalls objects linked with others.

cmake_minimum_required(VERSION 3.20)

include("${CMAKE_CURRENT_LIST_DIR}/common.cmake")
if(LINKER_TEST_SKIP)
    return()
endif()

function(assemble name options text)
    separate_arguments(options UNIX_COMMAND "${options}")
    file(WRITE "${OUTPUT}/${name}.s" ".set noreorder\n${text}")
    run_checked("assemble ${name}" "${AS}" ${options} "${OUTPUT}/${name}.s" -o "${OUTPUT}/${name}.o")
endfunction()

run_checked("help" "${LD}" --help)
expect("help" "${run_stdout}" "Usage: ld [[]options[]] file" "--just-symbols=FILE" "--gc-sections")
run_checked("version" "${LD}" --version)
expect("version" "${run_stdout}" "Cross")
run_failing("no inputs" "${LD}")
expect("no inputs" "${run_stderr}" "^ld: error: no input files")
run_failing("unknown option" "${LD}" --bogus)
expect("unknown option" "${run_stderr}" "ld: error: unknown option '--bogus'")
run_failing("missing file" "${LD}" "${OUTPUT}/missing.o")
expect("missing file" "${run_stderr}" "ld: error: cannot open '[^']*missing[.]o'")

assemble(main "-target mips-unknown-elf"
         ".text\n.globl _start\n_start:\njal helper\nnop\n.section .text.unused,\"ax\",@progbits\n.globl unused\nunused:\njr $31\nnop\n.section .text.helper,\"ax\",@progbits\n.globl helper\nhelper:\nlui $2, %hi(value)\njr $31\nlw $2, %lo(value)($2)\n.data\n.globl value\nvalue:\n.word 7\n")

# Without a script: GNU ld's default addresses, a.out in the working directory.
# The object's .reginfo is not allocated, as from GNU as for embedded ELF.
execute_process(COMMAND "${LD}" main.o WORKING_DIRECTORY "${OUTPUT}" RESULT_VARIABLE status
                ERROR_VARIABLE stderr)
if(NOT status EQUAL 0 OR NOT EXISTS "${OUTPUT}/a.out")
    message(FATAL_ERROR "default link failed\n${stderr}")
endif()
run_checked("default layout" "${LLVM_READELF}" -h -l -S "${OUTPUT}/a.out")
expect("default layout" "${run_stdout}" "Entry point address: +0x400018"
       "ABIFLAGS +0x001000 0x00400000 "
       "LOAD +0x001000 0x00400000 0x00400000 0x00034 0x00034 R E"
       "LOAD +0x001034 0x00401034 0x00401034 0x00004 0x00004 RW "
       "[.]text +PROGBITS +00400018 ")

run_checked("-Ttext" "${LD}" -Ttext=0x80010000 -e helper --defsym extra=0x1234 "${OUTPUT}/main.o"
            -Map "${OUTPUT}/main.map" -o "${OUTPUT}/ttext.elf")
run_checked("-Ttext headers" "${LLVM_READELF}" -h -S "${OUTPUT}/ttext.elf")
expect("-Ttext" "${run_stdout}" "[.]text +PROGBITS +80010000 " "Entry point address: +0x80010010")
symbol_value("${OUTPUT}/ttext.elf" extra extra)
if(NOT extra STREQUAL "1234")
    message(FATAL_ERROR "--defsym gave ${extra}")
endif()
file(READ "${OUTPUT}/main.map" map)
expect("map" "${map}" "\n[.]text +0x0*80010000 +0x1c\n"
       "\n [.]text +0x0*80010000 +0x8 [^\n]*main[.]o\n"
       "\n [.]text[.]helper +0x0*80010010 +0xc [^\n]*main[.]o\n"
       "\n +0x0*80010010 +helper\n" "\n +0x0*1234 +extra = 0x1234\n")
if(GNU_LD)
    file(WRITE "${OUTPUT}/map.ld" [=[
SECTIONS {
  . = 0x10000;
  repeated = 5;
  repeated += 3;
  .text : { before = . + 2; KEEP(*(SORT(.text.*))) *(.text .missing) . += 4; after = .; }
  omitted : { *(.missing) }
  PROVIDE(unused_map_name = .);
  map_addr = ADDR(.text) + 2 * 3;
  /DISCARD/ : { *(.reginfo) }
}
]=])
    foreach(tool LD GNU_LD)
        run_checked("map from ${tool}" "${${tool}}" -T "${OUTPUT}/map.ld" -M "${OUTPUT}/main.o"
                    -o "${OUTPUT}/map-${tool}.elf")
        string(REGEX MATCHALL "(^|\n)( [*][(][^\n]*| +[^\n]* = [^\n]*)" rows "${run_stdout}")
        set(rows_${tool} "${rows}")
    endforeach()
    if(NOT rows_LD STREQUAL rows_GNU_LD)
        message(FATAL_ERROR "script map rows differ\n${rows_LD}\n${rows_GNU_LD}")
    endif()
endif()
run_checked("-M" "${LD}" -Ttext=0x80010000 -M "${OUTPUT}/main.o" -o "${OUTPUT}/m.elf")
expect("-M" "${run_stdout}" "Linker script and memory map")

run_checked("gc" "${LD}" -Ttext=0x80010000 --gc-sections --print-gc-sections "${OUTPUT}/main.o"
            -o "${OUTPUT}/gc.elf")
expect("gc" "${run_stderr}" "removing unused section '[.]text[.]unused' in file '[^']*main[.]o'")
run_checked("gc symbols" "${LLVM_NM}" "${OUTPUT}/gc.elf")
if(run_stdout MATCHES " unused\n" OR NOT run_stdout MATCHES " helper\n")
    message(FATAL_ERROR "--gc-sections kept the wrong sections\n${run_stdout}")
endif()
run_checked("strip" "${LD}" -s -Ttext=0x80010000 "${OUTPUT}/main.o" -o "${OUTPUT}/strip.elf")
run_checked("strip sections" "${LLVM_READELF}" -S "${OUTPUT}/strip.elf")
if(run_stdout MATCHES "[.]symtab")
    message(FATAL_ERROR "-s kept the symbol table")
endif()
# The options of a GNU ld build that links static images in two steps.
run_checked("two steps -r" "${LD}" -r -d -dc -dp -nostdlib --no-eh-frame-hdr --gc-sections --gc-keep-exported
            "${OUTPUT}/main.o" -o "${OUTPUT}/step.o")
run_checked("two steps" "${LD}" -s -nostdlib --eh-frame-hdr --no-eh-frame-hdr --gc-sections -Ttext=0x80010000
            "${OUTPUT}/step.o" -o "${OUTPUT}/step.elf")
run_failing("fatal warnings" "${LD}" --fatal-warnings -e nowhere "${OUTPUT}/main.o" -o "${OUTPUT}/w.elf")
expect("fatal warnings" "${run_stderr}" "ld: warning: cannot find entry symbol nowhere; defaulting to 0x")

# link_error(LABEL PATTERN ARGUMENTS...): the link fails with PATTERN.
function(link_error label pattern)
    run_failing("${label}" "${LD}" ${ARGN} -o "${OUTPUT}/${label}.elf")
    expect("${label}" "${run_stderr}" "${pattern}")
endfunction()
assemble(caller "-target mips-unknown-elf" ".text\n.globl caller\ncaller:\njal absent\nnop\n")
link_error(undefined "caller[.]o:[(][.]text[+]0x0[)]: undefined reference to 'absent'" "${OUTPUT}/caller.o")
assemble(other "-target mips-unknown-elf" ".data\n.globl value\nvalue:\n.word 8\n")
link_error(duplicate "other[.]o:[(][.]data[+]0x0[)]: multiple definition of 'value'; first defined in [^\n]*main[.]o:[(][.]data[+]0x0[)]"
           "${OUTPUT}/main.o" "${OUTPUT}/other.o")
assemble(gprel "-target mips-unknown-elf" ".text\n.globl _start\n_start:\nlw $2, %gp_rel(far)($28)\n.data\n.space 0x10000\n.globl far\nfar:\n.word 1\n")
file(WRITE "${OUTPUT}/gp.ld" "SECTIONS {\n  .text 0x80010000 : { *(.text) }\n  _gp = 0x80008000;\n  .data : { *(.data) }\n}\n")
link_error(gprel "gprel[.]o:[(][.]text[+]0x0[)]: R_MIPS_GPREL16 against 'far' out of range: [0-9]+ is not in [[]-32768, 32767[]] of _gp"
           -T "${OUTPUT}/gp.ld" "${OUTPUT}/gprel.o")
file(WRITE "${OUTPUT}/plain.ld" "SECTIONS {\n  .text 0x80010000 : { *(.text) }\n  .data : { *(.data) }\n}\n")
link_error(no-gp "R_MIPS_GPREL16 against 'far' needs _gp, which nothing defines" -T "${OUTPUT}/plain.ld"
           "${OUTPUT}/gprel.o")
assemble(branch "-target mips-unknown-elf" ".text\n.globl _start\n_start:\nb away\nnop\n")
link_error(branch "branch[.]o:[(][.]text[+]0x0[)]: R_MIPS_PC16 against 'away' out of range"
           --defsym away=0x90000000 -Ttext=0x80010000 "${OUTPUT}/branch.o")
assemble(unpaired "-target mips-unknown-elf" ".text\n.globl _start\n_start:\nlui $2, %hi(value)\n")
run_checked("unpaired" "${LD}" -Ttext=0x80010000 "${OUTPUT}/unpaired.o" "${OUTPUT}/other.o" -o "${OUTPUT}/unpaired.elf")
expect("unpaired" "${run_stderr}" "warning: [^\n]*unpaired[.]o:[(][.]text[+]0x0[)]: can't find matching R_MIPS_LO16 relocation for R_MIPS_HI16 against 'value'")
assemble(discarded "-target mips-unknown-elf" ".text\n.globl _start\n_start:\njal gone\nnop\n.section .text.gone,\"ax\",@progbits\ngone:\njr $31\nnop\n")
file(WRITE "${OUTPUT}/discard.ld" "SECTIONS {\n  .text : { *(.text) }\n  /DISCARD/ : { *(.text.gone) *(.reginfo) *(.MIPS.abiflags) }\n}\n")
link_error(discarded "discarded[.]o:[(][.]text[+]0x0[)]: R_MIPS_26 refers to '[.]text[.]gone', which is in a discarded section"
           -T "${OUTPUT}/discard.ld" "${OUTPUT}/discarded.o")
assemble(eabi "-target mips-unknown-elf -mabi=eabi" ".text\n.globl e\ne:\njr $31\nnop\n")
link_error(abi "eabi[.]o: ABI 'eabi32' is incompatible with ABI 'o32' of [^\n]*main[.]o" "${OUTPUT}/main.o" "${OUTPUT}/eabi.o")
assemble(soft "-target mips-unknown-elf -msoft-float" ".text\n.globl s\ns:\njr $31\nnop\n")
run_checked("fp" "${LD}" -Ttext=0x80010000 "${OUTPUT}/main.o" "${OUTPUT}/soft.o" -o "${OUTPUT}/fp.elf")
expect("fp" "${run_stderr}" "ld: warning: [^\n]*soft[.]o: floating-point ABI '-msoft-float' is incompatible with '-mdouble-float' of [^\n]*main[.]o")
# %hi and %lo reach a sign-extended word. Four parts reach everything.
assemble(high "-target mips64-unknown-elf -mabi=64" ".text\nlui $2, %hi(place)\ndaddiu $2, $2, %lo(place)\n")
assemble(parts "-target mips64-unknown-elf -mabi=64" [=[.text
lui $2, %highest(place)
daddiu $2, $2, %higher(place)
dsll $2, $2, 16
daddiu $2, $2, %hi(place)
dsll $2, $2, 16
daddiu $2, $2, %lo(place)
]=])
link_error(high "high[.]o:[(][.]text[+]0x0[)]: R_MIPS_HI16 cannot form the address of 'place' [(]0x120000000[)]"
           -Ttext=0x10000000 --defsym place=0x120000000 "${OUTPUT}/high.o")
# Four parts for one expression do not extend the reach of another.
assemble(mixed "-target mips64-unknown-elf -mabi=64" [=[.text
lui $2, %highest(place)
daddiu $2, $2, %higher(place)
dsll $2, $2, 16
daddiu $2, $2, %hi(place)
dsll $2, $2, 16
daddiu $2, $2, %lo(place)
lui $3, %hi(place+8)
daddiu $3, $3, %lo(place+8)
lui $4, %hi(next)
daddiu $4, $4, %lo(next)
]=])
link_error(mixed "R_MIPS_HI16 cannot form the address of 'place' [(]0x120000008[)]"
           -Ttext=0x10000000 --defsym place=0x120000000 --defsym next=0x10000 "${OUTPUT}/mixed.o")
link_error(mixed-symbol "R_MIPS_HI16 cannot form the address of 'next'"
           -Ttext=0x10000000 --defsym place=0x10000 --defsym next=0x120000000 "${OUTPUT}/mixed.o")
foreach(link IN ITEMS "high|0x7fff7fff" "high|0xffffffff80001000" "parts|0x120000000")
    string(REPLACE "|" ";" link "${link}")
    list(GET link 0 object)
    list(GET link 1 place)
    run_checked(reach "${LD}" -Ttext=0x10000000 -e 0x10000000 --defsym place=${place} "${OUTPUT}/${object}.o" -o "${OUTPUT}/reach.elf")
endforeach()

assemble(wide "-target mips64-unknown-elf -mabi=64" ".text\n.globl w\nw:\njr $31\nnop\n")
link_error(class "wide[.]o: ELF64 big-endian machine 8 is incompatible with the ELF32 big-endian machine 8 output"
           "${OUTPUT}/main.o" "${OUTPUT}/wide.o")
assemble(little "-target mipsel-unknown-elf" ".text\n.globl l\nl:\njr $31\nnop\n")
link_error(order "little[.]o: ELF32 little-endian machine 8 is incompatible with the ELF32 big-endian machine 8 output"
           "${OUTPUT}/main.o" "${OUTPUT}/little.o")
link_error(emulation "ld: error: unsupported emulation 'elf_i386'" -m elf_i386 "${OUTPUT}/main.o")
find_program(LLVM_MC NAMES llvm-mc)
if(LLVM_MC)
    file(WRITE "${OUTPUT}/pic.s" ".text\n.globl _start\n_start:\nlw $2, %got(value)($28)\n")
    run_checked("PIC object" "${LLVM_MC}" --filetype=obj --triple=mips-unknown-elf "${OUTPUT}/pic.s"
                -o "${OUTPUT}/pic.o")
    # llvm-mc writes abicalls objects by default; as in GNU ld, linking them
    # with other objects only warns.
    run_checked("PIC link" "${LD}" "${OUTPUT}/pic.o" "${OUTPUT}/other.o" -o "${OUTPUT}/pic.elf")
    expect("PIC link" "${run_stderr}"
           "ld: warning: [^\n]*other[.]o: linking non-abicalls code with abicalls code of [^\n]*pic[.]o")
endif()
