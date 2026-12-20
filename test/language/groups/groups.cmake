# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Compilation groups in one object: private names per group, global names
# across groups, response files, the .cross.groups table on each ELF target,
# and a host link that drops the table.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE_DIR OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} is required")
    endif()
endforeach()
find_program(LLVM_READELF NAMES llvm-readelf REQUIRED)
if(NOT PYTHON)
    find_program(PYTHON NAMES python3 python REQUIRED)
endif()
file(REMOVE_RECURSE "${OUTPUT}")
file(MAKE_DIRECTORY "${OUTPUT}")

# Response file paths are relative to the working directory.
function(compile name)
    execute_process(COMMAND "${CC}" ${ARGN}
        WORKING_DIRECTORY "${SOURCE_DIR}"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: compilation failed\n${out}\n${err}")
    endif()
    set(out "${out}" PARENT_SCOPE)
endfunction()

set(inputs app=app.x lib=util.x lib=lib.x plain.x app=util.x)
set(members app_bump=app shared_value=app lib_bump=lib plain_value=)
set(cases_x86_64 "x86_64-unknown-linux-gnu\;R_X86_64_64")
set(cases_mips "mips-unknown-elf\;R_MIPS_32" "mips64el-unknown-elf\;R_MIPS_64")
set(cases_aarch64 "aarch64-unknown-linux-gnu\;R_AARCH64_ABS64")
foreach(case IN LISTS cases_${TEST_ARCH})
    list(GET case 0 triple)
    list(GET case 1 relocation)
    foreach(level O0 O2)
        set(object "${OUTPUT}/${triple}-${level}.o")
        compile(${triple} -target ${triple} -${level} -c ${inputs} -o "${object}")
        execute_process(COMMAND "${PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/check_table.py"
            "${LLVM_READELF}" "${object}" ${relocation} app,lib ${members}
            RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "${triple} -${level}: ${out}${err}")
        endif()
    endforeach()
endforeach()

# Each compilation unit owns its line program.
find_program(LLVM_DWARFDUMP NAMES llvm-dwarfdump REQUIRED)
set(triples_x86_64 x86_64-unknown-linux-gnu)
set(triples_mips mips-unknown-elf mips64el-unknown-elf)
set(triples_aarch64 aarch64-unknown-linux-gnu)
foreach(triple IN LISTS triples_${TEST_ARCH})
    set(object "${OUTPUT}/${triple}-g.o")
    compile(${triple}-g -target ${triple} -g -O0 -c ${inputs} -o "${object}")
    execute_process(COMMAND "${LLVM_DWARFDUMP}" --debug-info "${object}"
        RESULT_VARIABLE status OUTPUT_VARIABLE info ERROR_VARIABLE err)
    string(REGEX MATCHALL "DW_TAG_compile_unit" units "${info}")
    string(REGEX MATCHALL "DW_AT_name[ \t]+\\(\"bump\"\\)" bumps "${info}")
    list(LENGTH units unit_count)
    list(LENGTH bumps bump_count)
    if(NOT status EQUAL 0 OR NOT unit_count EQUAL 3 OR NOT bump_count EQUAL 2)
        message(FATAL_ERROR "${triple} -g: expected three units and two bump functions\n${info}${err}")
    endif()
    execute_process(COMMAND "${LLVM_DWARFDUMP}" --verify "${object}"
        RESULT_VARIABLE status OUTPUT_VARIABLE verified ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${triple} -g: invalid DWARF\n${verified}${err}")
    endif()
endforeach()

if(TEST_ARCH STREQUAL "mips")
    # The assembly names each group's sections with GNU as's unique form, and
    # the object of the assembly is the object of -c.
    compile(assembly -target mips-unknown-elf -S ${inputs} -o "${OUTPUT}/groups.s")
    file(READ "${OUTPUT}/groups.s" assembly)
    foreach(pattern "\\.section \"\\.text\",\"ax\",@progbits,unique,1\n"
                    "\\.section \"\\.text\",\"ax\",@progbits,unique,2\n"
                    "\\.section \\.cross\\.groups,\"e\",@progbits\n"
                    "__cross_group_app\\.bump" "__cross_group_lib\\.bump")
        if(NOT assembly MATCHES "${pattern}")
            message(FATAL_ERROR "assembly lacks ${pattern}")
        endif()
    endforeach()
elseif(TEST_ARCH STREQUAL "x86_64")
    # No call is inlined from one group into another: lib calls app's global,
    # which one group would fold into lib_bump.
    compile(inline -target x86_64-unknown-linux-gnu -O2 -S ${inputs} -o "${OUTPUT}/inline.s")
    file(READ "${OUTPUT}/inline.s" assembly)
    string(FIND "${assembly}" "\nlib_bump:" start)
    string(SUBSTRING "${assembly}" ${start} -1 body)
    string(FIND "${body}" ".size lib_bump" stop)
    string(SUBSTRING "${body}" 0 ${stop} body)
    if(start EQUAL -1 OR NOT body MATCHES "call[ \t]+shared_value")
        message(FATAL_ERROR "a call was inlined across groups\n${body}")
    endif()

    # Without named groups, the output has no table and no unique sections.
    compile(plain -target x86_64-unknown-linux-gnu -S app.x plain.x -o "${OUTPUT}/plain.s")
    file(READ "${OUTPUT}/plain.s" assembly)
    if(assembly MATCHES "unique|cross\\.groups")
        message(FATAL_ERROR "a command without groups emitted group sections")
    endif()

    # Each group bumps its own counter, and lib calls app's global; a host
    # linker drops the table.
    if(DEFINED HOST_CXX AND NOT WIN32 AND NOT APPLE)
        compile(runtime -target x86_64-unknown-linux-gnu -mabi=sysv_abi -O2 -c ${inputs}
            -o "${OUTPUT}/runtime.o")
        execute_process(COMMAND "${HOST_CXX}" "${SOURCE_DIR}/runner.cpp" "${OUTPUT}/runtime.o"
                -o "${OUTPUT}/runtime"
            RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "runtime: link failed\n${out}\n${err}")
        endif()
        execute_process(COMMAND "${OUTPUT}/runtime" RESULT_VARIABLE status)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "runtime: groups shared private state")
        endif()
        # A debugger finds a line of a source compiled into two groups in both.
        find_program(GDB NAMES gdb)
        if(GDB)
            compile(debug -target x86_64-unknown-linux-gnu -mabi=sysv_abi -g -O0 -c ${inputs}
                -o "${OUTPUT}/debug.o")
            execute_process(COMMAND "${HOST_CXX}" "${SOURCE_DIR}/runner.cpp" "${OUTPUT}/debug.o"
                    -o "${OUTPUT}/debug"
                RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
            if(NOT status EQUAL 0)
                message(FATAL_ERROR "debug: link failed\n${out}\n${err}")
            endif()
            execute_process(COMMAND "${GDB}" -q -batch -nx -ex "set debuginfod enabled off"
                    -ex "break util.x:7" -ex "run" -ex "backtrace 2" -ex "print count"
                    "${OUTPUT}/debug"
                OUTPUT_VARIABLE out ERROR_VARIABLE err)
            if(NOT out MATCHES "\\(2 locations\\)" OR NOT out MATCHES "in app_bump \\(\\) at [^\n]*app\\.x:5"
               OR NOT out MATCHES "\\$1 = 0")
                message(FATAL_ERROR "debug: gdb did not resolve both groups\n${out}\n${err}")
            endif()
        endif()
    endif()

    # A global defined in two groups is an error.
    execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -c app=app.x lib=duplicate.x
            -o "${OUTPUT}/duplicate.o"
        WORKING_DIRECTORY "${SOURCE_DIR}"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(status EQUAL 0 OR NOT err MATCHES "duplicate\\.x:4:8: error: global symbol 'app_bump' is defined in group 'lib' and in group 'app'"
       OR NOT err MATCHES "app\\.x:5:8: note: first defined here")
        message(FATAL_ERROR "duplicate global across groups was not diagnosed\n${err}")
    endif()

    # Response files: quotes, escapes, nesting, a group's list, and -M listing
    # each of them.
    compile(response -target x86_64-unknown-linux-gnu -c @command.rsp plain.x
        -o "${OUTPUT}/response.o")
    execute_process(COMMAND "${PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/check_table.py"
        "${LLVM_READELF}" "${OUTPUT}/response.o" R_X86_64_64 app,lib
        app_bump=app lib_bump=lib plain_value=
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "response files: ${out}${err}")
    endif()
    compile(dependencies -target x86_64-unknown-linux-gnu -M @command.rsp plain.x)
    string(REPLACE "\\\n" "" rule "${out}")
    foreach(file app.x util.x lib.x plain.x command.rsp nested.lst lib.lst)
        if(NOT rule MATCHES "(^| )${file}( |\n)")
            message(FATAL_ERROR "-M lacks ${file}: ${out}")
        endif()
    endforeach()
    foreach(case "missing.lst;cannot read response file 'missing.lst'"
                 "loop.lst;response file 'loop.lst' includes itself")
        list(GET case 0 file)
        list(GET case 1 message)
        file(WRITE "${OUTPUT}/loop.lst" "@${OUTPUT}/loop.lst\n")
        if(file STREQUAL "loop.lst")
            set(file "${OUTPUT}/loop.lst")
            set(message "response file '${OUTPUT}/loop.lst' includes itself")
        endif()
        execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -S lib=@${file}
            WORKING_DIRECTORY "${SOURCE_DIR}"
            RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
        string(FIND "${err}" "${message}" found)
        if(status EQUAL 0 OR found EQUAL -1)
            message(FATAL_ERROR "${file}: expected '${message}'\n${err}")
        endif()
    endforeach()
endif()

# A named group's code and data may use the same section name as another
# group's data and code. Within one group the later placement is the error.
file(WRITE "${OUTPUT}/code.x" "[[section(\".custom\")]] global void entry() {}\n")
file(WRITE "${OUTPUT}/data.x" "[[section(\".custom\")]] global u32 value = 1;\n")
set(triples_x86_64 x86_64-unknown-linux-gnu)
set(triples_mips mips-unknown-elf mipsel-unknown-elf mips64-unknown-elf mips64el-unknown-elf)
set(triples_aarch64 aarch64-none-elf)
foreach(triple IN LISTS triples_${TEST_ARCH})
    foreach(first code data)
        if(first STREQUAL "code")
            set(second data)
        else()
            set(second code)
        endif()
        execute_process(COMMAND "${CC}" -target ${triple} -S g=${first}.x g=${second}.x -o conflict.s
            WORKING_DIRECTORY "${OUTPUT}" RESULT_VARIABLE status ERROR_VARIABLE err)
        if(status EQUAL 0 OR NOT err MATCHES "${second}[.]x:1:[0-9]+: error: section '.custom' cannot hold both function and object definitions"
           OR NOT err MATCHES "${first}[.]x:1:[0-9]+: note: first placed in this section here")
            message(FATAL_ERROR "${triple} ${first} then ${second}: ${err}")
        endif()
    endforeach()
    file(WRITE "${OUTPUT}/both.x" "[[section(\".custom\")]] global u32 z = 1;\n[[section(\".custom\")]] global void a() {}\n")
    execute_process(COMMAND "${CC}" -target ${triple} -S g=both.x -o conflict.s
        WORKING_DIRECTORY "${OUTPUT}" RESULT_VARIABLE status ERROR_VARIABLE err)
    if(status EQUAL 0 OR NOT err MATCHES "both[.]x:2:[0-9]+: error:" OR NOT err MATCHES "both[.]x:1:[0-9]+: note:")
        message(FATAL_ERROR "${triple}: wrong placement order inside one unit: ${err}")
    endif()
    compile(separate -target ${triple} -c a=${OUTPUT}/code.x b=${OUTPUT}/data.x -o "${OUTPUT}/separate.o")
endforeach()

if(TEST_ARCH STREQUAL "x86_64")
    # Mach-O may place the same short name in different segments. Explicitly
    # identical segment, section and attributes also describe a valid placement.
    foreach(section __mix "__DATA,__mix,regular")
        file(WRITE "${OUTPUT}/mach.x" "[[section(\"${section}\")]] global u32 obj = 1;\n[[section(\"${section}\")]] global void fn() {}\n")
        compile(mach-sections -target x86_64-apple-darwin -c "${OUTPUT}/mach.x" -o "${OUTPUT}/mach.o")
    endforeach()
endif()
