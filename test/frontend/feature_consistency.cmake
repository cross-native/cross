# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE_DIR OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()

function(preprocess label source)
    execute_process(
        COMMAND "${CC}" -E ${ARGN} "${SOURCE_DIR}/${source}"
                -o "${OUTPUT}-${label}.x"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} feature query failed\n${stdout}\n${stderr}")
    endif()
endfunction()

# Check both query interfaces against the architecture CPU, including
# inherited facts, disabled facts and the always-enabled ISA baseline.
function(cpu_facts label target cpu enabled)
    set(flags -target "${target}" "-march=${cpu}" ${ARGN})
    execute_process(COMMAND "${CC}" --print-features ${flags}
                    RESULT_VARIABLE status OUTPUT_VARIABLE listing ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} --print-features failed\n${stderr}")
    endif()
    set(source "${OUTPUT}-${label}.x")
    set(checks "")
    foreach(name mips1 mips32r6 mips64r6 allegrex load-interlocks
                 fpu-transfer-interlocks fpu-compare-interlocks hilo-interlocks)
        if(name IN_LIST enabled)
            set(state enabled)
            set(value 1)
        else()
            set(state disabled)
            set(value 0)
        endif()
        string(FIND "${listing}" "$::feature::${name} CPU fact [${state}]\n" line)
        if(line EQUAL -1)
            message(FATAL_ERROR "${label} does not list ${name} as ${state}")
        endif()
        string(APPEND checks "#if $::has_feature($::feature::${name}) != ${value}\n"
                             "#error wrong value for ${name}\n#endif\n")
    endforeach()
    file(WRITE "${source}" "${checks}")
    execute_process(COMMAND "${CC}" -E ${flags} "${source}" -o "${OUTPUT}-${label}.i"
                    RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} CPU query failed\n${stderr}")
    endif()
endfunction()

if(TEST_ARCH STREQUAL "mips")
    set(interlocks "load-interlocks;fpu-transfer-interlocks;fpu-compare-interlocks;hilo-interlocks")
    cpu_facts(r6-32 mips-unknown-elf mips32r6 "mips1;mips32r6;${interlocks}")
    cpu_facts(r6-64 mips64-unknown-elf mips64r6 "mips1;mips64r6;${interlocks}")
    cpu_facts(r3000 mips-unknown-elf r3000 mips1 -mtune=mips32r6)
    file(WRITE "${OUTPUT}-cpu.xm" "cpu \"derived-core\" { architecture = \"mips\"; inherits = \"allegrex\"; }\n")
    cpu_facts(derived mipsel-unknown-elf derived-core
              "mips1;allegrex;load-interlocks;fpu-transfer-interlocks;hilo-interlocks"
              "--model=${OUTPUT}-cpu.xm" -mtune=r3000)
    preprocess(mips mips_features.x -target mips64-unknown-elf -mno-llsc)
    preprocess(mips-llsc mips_llsc_features.x -mprofile=vr4300-o32 -mllsc)

    execute_process(
        COMMAND "${CC}" --print-features -target mips64-unknown-elf -mno-llsc
        RESULT_VARIABLE status OUTPUT_VARIABLE features ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "MIPS --print-features failed\n${stderr}")
    endif()
    foreach(feature binary128_storage binary128_arithmetic fixed_vectors
                    atomics variadics address_spaces)
        if(features MATCHES "[$]::feature::${feature}([\r\n]|$)")
            message(FATAL_ERROR
                "MIPS --print-features over-reports ${feature}\n${features}")
        endif()
    endforeach()
    if(NOT features MATCHES "[$]::feature::integer128([\r\n]|$)")
        message(FATAL_ERROR "MIPS --print-features omits integer128\n${features}")
    endif()
    if(NOT features MATCHES "[$]::feature::thread_local([\r\n]|$)")
        message(FATAL_ERROR "MIPS --print-features omits thread_local\n${features}")
    endif()
elseif(TEST_ARCH STREQUAL "x86_64")
    preprocess(x86 x86_64_features.x)
    execute_process(
        COMMAND "${CC}" --print-features
        RESULT_VARIABLE status OUTPUT_VARIABLE features ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0 OR
       NOT features MATCHES "[$]::feature::thread_local([\r\n]|$)")
        message(FATAL_ERROR
            "x86-64 --print-features omits thread_local\n${features}\n${stderr}")
    endif()
    if(NOT features MATCHES "[$]::feature::embedded_assets([\r\n]|$)")
        message(FATAL_ERROR "--print-features omits embedded_assets\n${features}")
    endif()
endif()
