# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC BINDING HIDDEN VISIBILITY ERRORS OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile_assembly output_var source target suffix)
    execute_process(
        COMMAND "${CC}" -S -O2 -target "${target}" ${ARGN} "${source}"
                -o "${OUTPUT}-${suffix}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "${suffix} symbol metadata compile failed\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}-${suffix}.s" text)
    set(${output_var} "${text}" PARENT_SCOPE)
endfunction()

if(TEST_ARCH STREQUAL "x86_64")
    compile_assembly(binding_elf "${BINDING}" x86_64-unknown-linux-gnu binding-elf)
    compile_assembly(binding_coff "${BINDING}" x86_64-w64-windows-gnu binding-coff)
    compile_assembly(binding_macho "${BINDING}" x86_64-apple-darwin binding-macho)
elseif(TEST_ARCH STREQUAL "mips")
    compile_assembly(binding_mips "${BINDING}" mips64el-unknown-elf binding-mips)
endif()
set(pairs_x86_64
    "binding_elf\;[.]weak cross_weak_function\;[.]weak cross_weak_object"
    "binding_coff\;[.]weak cross_weak_function\;[.]weak cross_weak_object"
    "binding_macho\;[.]weak_definition _cross_weak_function\;[.]weak_definition _cross_weak_object")
set(pairs_mips "binding_mips\;[.]weak cross_weak_function\;[.]weak cross_weak_object")
foreach(pair IN LISTS pairs_${TEST_ARCH})
    list(GET pair 0 variable)
    list(GET pair 1 function_pattern)
    list(GET pair 2 object_pattern)
    if(NOT "${${variable}}" MATCHES "${function_pattern}" OR
       NOT "${${variable}}" MATCHES "${object_pattern}")
        message(FATAL_ERROR
            "${variable} lacks weak symbol directives\n${${variable}}")
    endif()
endforeach()

if(TEST_ARCH STREQUAL "x86_64")
    set(elf_target x86_64-unknown-linux-gnu)
elseif(TEST_ARCH STREQUAL "mips")
    set(elf_target mips64el-unknown-elf)
endif()
if(elf_target)
    foreach(mode default hidden)
        compile_assembly(assembly "${VISIBILITY}" "${elf_target}" "visibility-${mode}" -fvisibility=${mode})
        foreach(kind hidden protected internal)
            foreach(symbol function object)
                if(NOT assembly MATCHES "[.]${kind} cross_${kind}_${symbol}")
                    message(FATAL_ERROR "${mode} lost ${kind} on ${symbol}\n${assembly}")
                endif()
            endforeach()
        endforeach()
        foreach(symbol function object)
            if(NOT assembly MATCHES "[.]protected declared_protected_${symbol}" OR
               assembly MATCHES "[.](hidden|internal|protected) (imported|public|declared_public)_${symbol}" OR
               NOT assembly MATCHES "imported_${symbol}")
                message(FATAL_ERROR "${mode} changed a ${symbol} declaration or attribute\n${assembly}")
            endif()
            if((mode STREQUAL "hidden" AND NOT assembly MATCHES "[.]hidden plain_${symbol}") OR
               (mode STREQUAL "default" AND assembly MATCHES "[.]hidden plain_${symbol}"))
                message(FATAL_ERROR "${mode} visibility missing on plain_${symbol}\n${assembly}")
            endif()
        endforeach()
    endforeach()
endif()

if(TEST_ARCH STREQUAL "x86_64")
    compile_assembly(hidden_macho "${HIDDEN}" x86_64-apple-darwin hidden-macho)
    foreach(pattern
            "[.]private_extern _cross_hidden_function"
            "[.]private_extern _cross_hidden_object")
        if(NOT hidden_macho MATCHES "${pattern}")
            message(FATAL_ERROR "Mach-O lacks hidden symbol directive ${pattern}")
        endif()
    endforeach()
endif()

find_program(LLVM_READOBJ NAMES llvm-readobj REQUIRED)
set(targets_x86_64 x86_64-unknown-linux-gnu x86_64-w64-windows-gnu x86_64-apple-darwin)
set(targets_mips mips64el-unknown-elf)
foreach(target IN LISTS targets_${TEST_ARCH})
    execute_process(
        COMMAND "${CC}" -c -O2 -target "${target}" "${BINDING}"
                -o "${OUTPUT}-binding-${target}.o"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "${target} weak object compile failed\n${stdout}\n${stderr}")
    endif()
endforeach()
# A relocation in code or data imports the symbol on each native format.
find_program(LLVM_NM NAMES llvm-nm REQUIRED)
set(targets_x86_64 x86_64-unknown-linux-gnu x86_64-w64-windows-gnu x86_64-apple-darwin)
set(targets_mips mips-unknown-elf mips64el-unknown-elf)
set(targets_aarch64 aarch64-none-elf)
foreach(target IN LISTS targets_${TEST_ARCH})
    set(source "${CMAKE_CURRENT_LIST_DIR}/object_imports.x")
    compile_assembly(assembly "${source}" "${target}" "imports-${target}")
    if(assembly MATCHES "[.]extern " OR assembly MATCHES "spare_(count|palette)")
        message(FATAL_ERROR "${target} emitted an external declaration")
    endif()
    execute_process(COMMAND "${CC}" -c -O2 -target ${target} "${source}"
                            -o "${OUTPUT}-imports-${target}.o" COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND "${LLVM_NM}" -u "${OUTPUT}-imports-${target}.o"
                    OUTPUT_VARIABLE imports COMMAND_ERROR_IS_FATAL ANY)
    foreach(name sample_count palette)
        if(NOT imports MATCHES "(^|[ \n])_?${name}(\n|$)")
            message(FATAL_ERROR "${target} is missing import ${name}: ${imports}")
        endif()
    endforeach()
    if(imports MATCHES "spare_")
        message(FATAL_ERROR "${target} imported an unreferenced declaration")
    endif()
endforeach()

if(NOT TEST_ARCH STREQUAL "x86_64")
    return()
endif()

execute_process(
    COMMAND "${CC}" -c -O2 -target x86_64-unknown-linux-gnu "${VISIBILITY}"
            -o "${OUTPUT}-visibility-elf.o"
    RESULT_VARIABLE visibility_object_status
    OUTPUT_VARIABLE visibility_object_stdout ERROR_VARIABLE visibility_object_stderr)
if(NOT visibility_object_status EQUAL 0)
    message(FATAL_ERROR
        "ELF visibility object failed\n${visibility_object_stdout}\n${visibility_object_stderr}")
endif()
execute_process(
    COMMAND "${LLVM_READOBJ}" --symbols "${OUTPUT}-binding-x86_64-unknown-linux-gnu.o"
    RESULT_VARIABLE read_status OUTPUT_VARIABLE binding_symbols
    ERROR_VARIABLE read_stderr)
if(NOT read_status EQUAL 0 OR NOT binding_symbols MATCHES "Binding: Weak")
    message(FATAL_ERROR "ELF weak binding missing\n${binding_symbols}\n${read_stderr}")
endif()
execute_process(
    COMMAND "${LLVM_READOBJ}" --symbols
            "${OUTPUT}-binding-x86_64-apple-darwin.o"
    RESULT_VARIABLE read_status OUTPUT_VARIABLE macho_symbols
    ERROR_VARIABLE read_stderr)
if(NOT read_status EQUAL 0 OR NOT macho_symbols MATCHES "WeakDef")
    message(FATAL_ERROR
        "Mach-O weak definitions are missing\n${macho_symbols}\n${read_stderr}")
endif()
execute_process(
    COMMAND "${LLVM_READOBJ}" --symbols "${OUTPUT}-visibility-elf.o"
    RESULT_VARIABLE read_status OUTPUT_VARIABLE visibility_symbols
    ERROR_VARIABLE read_stderr)
foreach(kind HIDDEN PROTECTED INTERNAL)
    if(NOT visibility_symbols MATCHES "STV_${kind}")
        message(FATAL_ERROR
            "ELF ${kind} visibility missing\n${visibility_symbols}\n${read_stderr}")
    endif()
endforeach()

compile_assembly(hidden_coff "${HIDDEN}" x86_64-w64-windows-gnu hidden-coff)
if(NOT hidden_coff MATCHES "-exclude-symbols:.*cross_hidden_function" OR
   NOT hidden_coff MATCHES "-exclude-symbols:.*cross_hidden_object")
    message(FATAL_ERROR "missing COFF exclusion directives")
endif()

foreach(case coff-protected macho-protected)
    if(case STREQUAL "coff-protected")
        set(target x86_64-w64-windows-gnu)
        set(source "${VISIBILITY}")
        set(pattern "protected visibility is only representable in ELF")
    else()
        set(target x86_64-apple-darwin)
        set(source "${VISIBILITY}")
        set(pattern "protected visibility is only representable in ELF")
    endif()
    execute_process(
        COMMAND "${CC}" -S -target "${target}" "${source}"
                -o "${OUTPUT}-${case}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(status EQUAL 0 OR NOT stderr MATCHES "${pattern}")
        message(FATAL_ERROR
            "${case} did not diagnose '${pattern}'\n${stdout}\n${stderr}")
    endif()
endforeach()

foreach(source_name binding visibility)
    string(TOUPPER "${source_name}" source_variable)
    execute_process(
        COMMAND "${CC}" -emit-llvm -O2 "${${source_variable}}"
                -o "${OUTPUT}-${source_name}.ll"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "LLVM ${source_name} metadata failed\n${stdout}\n${stderr}")
    endif()
endforeach()
file(READ "${OUTPUT}-binding.ll" binding_llvm)
if(NOT binding_llvm MATCHES "define weak [^\n]*@\"cross_weak_function\"" OR
   NOT binding_llvm MATCHES "@\"cross_weak_object\" = weak global")
    message(FATAL_ERROR "LLVM weak metadata missing\n${binding_llvm}")
endif()
file(READ "${OUTPUT}-visibility.ll" visibility_llvm)
foreach(pattern
        "define hidden [^\n]*@\"cross_hidden_function\""
        "define protected [^\n]*@\"cross_protected_function\""
        "define hidden [^\n]*@\"cross_internal_function\""
        "@\"cross_hidden_object\" = hidden global"
        "@\"cross_protected_object\" = protected global"
        "@\"cross_internal_object\" = hidden global")
    if(NOT visibility_llvm MATCHES "${pattern}")
        message(FATAL_ERROR "LLVM visibility metadata lacks ${pattern}\n${visibility_llvm}")
    endif()
endforeach()
find_program(LLVM_AS NAMES llvm-as REQUIRED)
foreach(source_name binding visibility)
    execute_process(
        COMMAND "${LLVM_AS}" "${OUTPUT}-${source_name}.ll"
                -o "${OUTPUT}-${source_name}.bc"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "LLVM rejected ${source_name} metadata\n${stdout}\n${stderr}")
    endif()
endforeach()

execute_process(
    COMMAND "${CC}" -emit-gimple -O2 "${VISIBILITY}"
            -o "${OUTPUT}-visibility.gimple.c"
    RESULT_VARIABLE gimple_status OUTPUT_VARIABLE gimple_stdout
    ERROR_VARIABLE gimple_stderr)
if(NOT gimple_status EQUAL 0)
    message(FATAL_ERROR
        "GIMPLE visibility metadata failed\n${gimple_stdout}\n${gimple_stderr}")
endif()
file(READ "${OUTPUT}-visibility.gimple.c" gimple)
foreach(kind hidden protected internal)
    if(NOT gimple MATCHES "visibility\\(\"${kind}\"\\)")
        message(FATAL_ERROR "GIMPLE visibility metadata lacks ${kind}")
    endif()
endforeach()
find_program(HOST_GCC NAMES gcc)
if(HOST_GCC)
    execute_process(
        COMMAND "${HOST_GCC}" -c -O2 -fgimple "${OUTPUT}-visibility.gimple.c"
                -o "${OUTPUT}-visibility-gimple.o"
        RESULT_VARIABLE gcc_status OUTPUT_VARIABLE gcc_stdout
        ERROR_VARIABLE gcc_stderr)
    if(NOT gcc_status EQUAL 0)
        message(FATAL_ERROR
            "GCC rejected visibility metadata\n${gcc_stdout}\n${gcc_stderr}")
    endif()
endif()

set(error_case 0)
foreach(pattern
        "weak does not take arguments"
        "weak requires an external definition"
        "weak requires global linkage"
        "visibility requires one visibility-kind string"
        "visibility requires one visibility-kind string"
        "visibility must be default, hidden, protected, or internal"
        "visibility requires global linkage"
        "conflicting visibility attributes")
    execute_process(
        COMMAND "${CC}" -S "-DSYMBOL_METADATA_ERROR=${error_case}" "${ERRORS}"
                -o "${OUTPUT}-errors-${error_case}.s"
        RESULT_VARIABLE error_status OUTPUT_VARIABLE error_stdout ERROR_VARIABLE error_stderr)
    if(NOT error_status EQUAL 1 OR NOT error_stderr MATCHES "${pattern}" OR
       NOT error_stderr MATCHES "symbol_metadata_errors[.]x:[0-9]+:[0-9]+: error:")
        message(FATAL_ERROR
            "symbol metadata diagnostic lacks '${pattern}'\n${error_stderr}")
    endif()
    math(EXPR error_case "${error_case} + 1")
endforeach()
