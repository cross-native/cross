# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

foreach(fixture narrow_units narrow_units_unaligned)
    foreach(mode O0 O2 O3 Os no-vector)
        set(flags -${mode} -fno-eval-calls)
        if(mode STREQUAL no-vector)
            set(flags -O3 -fno-tree-loop-vectorize -fno-eval-calls)
        endif()
        set(source ${CMAKE_SOURCE_DIR}/test/middle/${fixture}.x)
        set(prefix ${CMAKE_CURRENT_BINARY_DIR}/${fixture}-${mode})
        set(labels "check.runtime;backend.native;middle;feature.vectorization;feature.memory;feature.alignment;opt.${mode}")
        add_test(NAME cross_${fixture}_host_${mode} COMMAND "${CMAKE_COMMAND}"
            -DCC=$<TARGET_FILE:cross_cc> -DHOST_CXX=${CMAKE_CXX_COMPILER}
            -DSOURCE=${source} -DRUNNER=${CMAKE_SOURCE_DIR}/test/support/native_entry.cpp
            -DOUTPUT=${prefix}-host -DENTRY=test_entry -DEXPECTED=0 "-DCC_FLAGS=-target;x86_64-unknown-linux-gnu;${flags}"
            -P ${CMAKE_SOURCE_DIR}/test/support/run_native.cmake)
        set_tests_properties(cross_${fixture}_host_${mode} PROPERTIES LABELS "${labels};arch.x86_64")
        string(JOIN " " a64_flags -mstrict-align ${flags})
        add_test(NAME cross_${fixture}_aarch64_${mode} COMMAND "${CMAKE_COMMAND}"
            -DCC=$<TARGET_FILE:cross_cc> -DAS=$<TARGET_FILE:cross_as> -DLD=$<TARGET_FILE:cross_ld>
            -DSOURCE=${source} -DOUTPUT=${prefix}-aarch64 "-DFLAGS=${a64_flags}"
            -P ${CMAKE_SOURCE_DIR}/test/target/aarch64/codegen/runtime.cmake)
        set_tests_properties(cross_${fixture}_aarch64_${mode} PROPERTIES
            LABELS "${labels};arch.aarch64" SKIP_REGULAR_EXPRESSION "skipping:")
        foreach(cpu r3000 vr4300 mips32r2)
            foreach(endian b l)
                if(endian STREQUAL b)
                    set(byte_order big)
                else()
                    set(byte_order little)
                endif()
                set(name cross_${fixture}_${cpu}_${endian}_${mode})
                add_test(NAME ${name} COMMAND "${CMAKE_COMMAND}"
                    -DCC=$<TARGET_FILE:cross_cc> -DSOURCE=${source}
                    -DSTARTUP=${CMAKE_SOURCE_DIR}/test/support/mips_entry_start.s
                    -DOUTPUT=${prefix}-${cpu}-${endian} -DMIPS_CPUS=${cpu}
                    -DMIPS_ENDIANS=${endian} -DMIPS_SINGLE_CASE=ON -DQEMU_CPU=MIPS64R2-generic
                    -DRUNTIME_TIMEOUT=90
                    -DEXPECTED=P "-DCC_FLAGS=${flags}"
                    -P ${CMAKE_SOURCE_DIR}/test/language/semantics/mips.cmake)
                set_tests_properties(${name} PROPERTIES LABELS
                    "${labels};arch.mips;profile.o32;isa.${cpu};endian.${byte_order}"
                    SKIP_REGULAR_EXPRESSION "skipping MIPS")
            endforeach()
        endforeach()
        string(JOIN " " n64_flags ${flags})
        foreach(endian big little)
            set(name cross_${fixture}_n64_${endian}_${mode})
            add_test(NAME ${name} COMMAND "${CMAKE_COMMAND}"
                -DCC=$<TARGET_FILE:cross_cc> -DSOURCE=${source}
                -DSTARTUP=${CMAKE_SOURCE_DIR}/test/support/mips_n64_entry_start.s
                -DLINKER=${CMAKE_SOURCE_DIR}/test/target/mips/bare-n64.ld
                -DOUTPUT=${prefix}-n64-${endian} -DN64_ENDIAN=${endian}
                -DRUNTIME_TIMEOUT=90
                "-DEXTRA_FLAGS=${n64_flags}"
                -P ${CMAKE_SOURCE_DIR}/test/target/mips/n64_runtime.cmake)
            set_tests_properties(${name} PROPERTIES LABELS
                "${labels};arch.mips;profile.n64;isa.mips64;endian.${endian}"
                SKIP_REGULAR_EXPRESSION "skipping MIPS")
        endforeach()
    endforeach()

endforeach()

add_test(NAME cross_narrow_units_codegen COMMAND "${CMAKE_COMMAND}"
    -DCC=$<TARGET_FILE:cross_cc> -DSOURCE=${CMAKE_SOURCE_DIR}/test/middle/narrow_units.x
    -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/narrow-units-codegen
    -P ${CMAKE_SOURCE_DIR}/test/middle/narrow_units_codegen.cmake)
set_tests_properties(cross_narrow_units_codegen PROPERTIES
    LABELS "check.compile;backend.native;middle;arch.mips;feature.vectorization;feature.memory")
