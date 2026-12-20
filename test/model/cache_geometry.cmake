# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

foreach(required CC CPP OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(run)
    execute_process(COMMAND ${ARGN}
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "command failed: ${ARGN}\n${stdout}\n${stderr}")
    endif()
    set(stdout "${stdout}" PARENT_SCOPE)
endfunction()

if(TEST_ARCH STREQUAL "mips")
    set(model "${OUTPUT}/geometry.xm")
    file(WRITE "${model}" [=[
cpu "geometry" {
    architecture = "mips";
    cache "outer" { level = 2; kind = "unified"; size = 24576; line = 64; ways = 3; replacement = "fifo"; }
    cache "first" { level = 1; kind = "data"; size = 8192; line = 16; ways = 1; }
    memory "mapped" { size = 1024; address = 0; holds = ["code", "data"]; }
    memory "floating" { size = 18446744073709551615; holds = ["data"]; }
}
cpu "left" { architecture = "mips"; inherits = "geometry"; }
cpu "right" { architecture = "mips"; inherits = "geometry"; }
cpu "custom" {
    architecture = "mips";
    inherits = ["left", "right", "mips3"];
    cache "first" { level = 1; kind = "data"; size = 4096; line = 32; fully_associative = true; replacement = "random"; }
    cache "shared" { level = 1; kind = "unified"; size = 2048; line = 128; ways = 1; }
    cache "instructions" { level = 1; kind = "instruction"; size = 16384; line = 64; ways = 2; replacement = "lru"; }
    memory "mapped" { size = 512; address = 18446744073709551104; holds = ["code"]; }
}
]=])
    set(source "${OUTPUT}/queries.x")
    file(WRITE "${source}" [=[
#require defined($::target::data_cache_line)
#require $::target::data_cache_line == 32
[[aligned($::target::data_cache_line)]] global u8 buffer[$::target::data_cache_line];
$::static_assert(sizeof(buffer) == 32, "buffer bound");
global u32 geometry_value() { return $::target::data_cache_line; }
]=])
    run("${CC}" "--model=${model}" -target mips-unknown-elf -march=custom -mtune=r3000 -S "${source}" -o "${OUTPUT}/queries.s")
    run("${CPP}" "--model=${model}" -target mips-unknown-elf -march=custom -mtune=r3000 "${source}" -o "${OUTPUT}/queries.i")
    run("${CC}" -target mips-unknown-elf -S "${OUTPUT}/queries.i" -o "${OUTPUT}/queries.pp.s")
    run("${CC}" "--model=${model}" -target mips-unknown-elf --print-cpus)
    foreach(pattern
        "cache instructions  level: 1  kind: instruction  size: 16384  line: 64  ways: 2  fully_associative: no  replacement: lru"
        "cache first  level: 1  kind: data  size: 4096  line: 32  ways: 128  fully_associative: yes  replacement: random"
        "cache outer  level: 2  kind: unified  size: 24576  line: 64  ways: 3  fully_associative: no  replacement: fifo"
        "memory mapped  size: 512  address: 18446744073709551104  holds: code"
        "memory floating  size: 18446744073709551615  holds: data"
        "memory mapped  size: 1024  address: 0  holds: code,data")
        if(NOT stdout MATCHES "${pattern}")
            message(FATAL_ERROR "inspection lacks ${pattern}\n${stdout}")
        endif()
    endforeach()
endif()

# The same user format is valid for every architecture. A lower-level unified
# cache wins over a higher-level data cache; fixed address zero is retained.
set(architectures_x86_64 "x86-64|x86_64-unknown-linux-gnu|generic")
set(architectures_aarch64 "aarch64|aarch64-none-elf|generic")
set(architectures_mips "mips|mips-unknown-elf|mips3")
foreach(arch IN LISTS architectures_${TEST_ARCH})
    string(REPLACE "|" ";" fields "${arch}")
    list(GET fields 0 architecture)
    list(GET fields 1 triple)
    list(GET fields 2 base)
    set(user "${OUTPUT}/${architecture}.xm")
    file(WRITE "${user}" "cpu \"own\" {
    architecture = \"${architecture}\"; inherits = \"${base}\";
    cache \"shared\" { level = 3; kind = \"unified\"; size = 1024; line = 128; ways = 8; replacement = \"pseudo-lru\"; }
    cache \"data\" { level = 4; kind = \"data\"; size = 1024; line = 64; ways = 1; }
    memory \"local\" { size = 16; address = 0; holds = [\"data\"]; }
}")
    file(WRITE "${OUTPUT}/own.x" "#require $::target::data_cache_line == 128
$::static_assert($::target::data_cache_line == 128, \"line length\");
global u32 value() { return $::target::data_cache_line; }")
    run("${CC}" "--model=${user}" -target "${triple}" --print-cpus)
    if(NOT stdout MATCHES "memory local  size: 16  address: 0  holds: data")
        message(FATAL_ERROR "fixed address zero missing from inspection\n${stdout}")
    endif()
    foreach(tool "${CC}" "${CPP}")
        if("${tool}" STREQUAL "${CC}")
            set(mode -S)
        else()
            set(mode)
        endif()
        run("${tool}" "--model=${user}" -target "${triple}" -march=own ${mode} "${OUTPUT}/own.x" -o "${OUTPUT}/${architecture}.out")
    endforeach()
endforeach()

if(TEST_ARCH STREQUAL "mips")
    # No declared facts, even when -mtune has them.
    file(WRITE "${OUTPUT}/empty.x" "#require $::target::data_cache_line == 0
global u32 value() { return $::target::data_cache_line; }")
    foreach(tool "${CC}" "${CPP}")
        if("${tool}" STREQUAL "${CC}")
            set(mode -S)
        else()
            set(mode)
        endif()
        run("${tool}" -target mips-unknown-elf -march=mips3 -mtune=vr4300 ${mode}
            "${OUTPUT}/empty.x" -o "${OUTPUT}/empty.out")
    endforeach()

    # Instruction-only facts do not supply a data-cache line.
    file(WRITE "${OUTPUT}/instructions.xm" [=[cpu "instructions" {
 architecture = "mips"; inherits = "mips3";
 cache "i" { level = 1; kind = "instruction"; size = 128; line = 16; ways = 1; }
}]=])
    run("${CC}" "--model=${OUTPUT}/instructions.xm" -target mips-unknown-elf
        -march=instructions -S "${OUTPUT}/empty.x" -o "${OUTPUT}/instructions.s")

    function(reject label line diagnostic text)
        set(bad "${OUTPUT}/${label}.xm")
        file(WRITE "${bad}" "${text}")
        foreach(tool "${CC}" "${CPP}")
            if("${tool}" STREQUAL "${CC}")
                set(mode --print-cpus)
            else()
                set(mode "${OUTPUT}/empty.x" -o "${OUTPUT}/rejected.pp.x")
            endif()
            execute_process(COMMAND "${tool}" "--model=${bad}" -target mips-unknown-elf ${mode}
                RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
            if(status EQUAL 0 OR NOT stderr MATCHES "${label}[.]xm:${line}: error: .*${diagnostic}")
                message(FATAL_ERROR "${label}: expected ${diagnostic} on line ${line}\n${stdout}\n${stderr}")
            endif()
        endforeach()
    endfunction()
    function(bad_cache label diagnostic properties)
        reject("${label}" 3 "${diagnostic}" "cpu \"bad\" {\n architecture = \"mips\";\n cache \"x\" { ${properties} }\n}\n")
    endfunction()
    bad_cache(line "cache line must be a power of two" "level = 1; kind = \"data\"; size = 1024; line = 24; ways = 1;")
    bad_cache(zero-line "must be a positive unsigned integer" "level = 1; kind = \"data\"; size = 1024; line = 0; ways = 1;")
    bad_cache(size "cache size must be a multiple of line times ways" "level = 1; kind = \"data\"; size = 1000; line = 64; ways = 2;")
    bad_cache(large-product "cache size must be a multiple" "level = 1; kind = \"data\"; size = 18446744073709551615; line = 2147483648; ways = 18446744073709551615;")
    bad_cache(zero-size "must be a positive unsigned integer" "level = 1; kind = \"data\"; size = 0; line = 64; ways = 1;")
    bad_cache(zero-ways "must be a positive unsigned integer" "level = 1; kind = \"data\"; size = 1024; line = 64; ways = 0;")
    bad_cache(level "must be a positive unsigned integer" "level = 0; kind = \"data\"; size = 1024; line = 64; ways = 1;")
    bad_cache(kind "cache kind must be" "level = 1; kind = \"texture\"; size = 1024; line = 64; ways = 1;")
    bad_cache(missing "missing required model property 'size'" "level = 1; kind = \"data\"; line = 64; ways = 1;")
    bad_cache(neither "cache requires either ways or fully_associative = true" "level = 1; kind = \"data\"; size = 1024; line = 64;")
    bad_cache(both "cache requires either ways or fully_associative = true" "level = 1; kind = \"data\"; size = 1024; line = 64; ways = 1; fully_associative = true;")
    bad_cache(false "cache requires either ways or fully_associative = true" "level = 1; kind = \"data\"; size = 1024; line = 64; fully_associative = false;")
    bad_cache(full-size "cache size must be a multiple" "level = 1; kind = \"data\"; size = 1000; line = 64; fully_associative = true;")
    bad_cache(replacement "cache replacement must be" "level = 1; kind = \"data\"; size = 1024; line = 64; ways = 1; replacement = \"magic\";")
    bad_cache(unknown "unknown model property 'colour'" "level = 1; kind = \"data\"; size = 1024; line = 64; ways = 1; colour = 1;")
    reject(duplicate-name 4 "duplicate cache 'same'" [=[cpu "bad" {
 architecture = "mips";
 cache "same" { level = 1; kind = "data"; size = 1024; line = 64; ways = 1; }
 cache "same" { level = 2; kind = "data"; size = 1024; line = 64; ways = 1; }
}]=])
    reject(duplicate-kind 4 "duplicates level 1 kind 'data'" [=[cpu "bad" {
 architecture = "mips";
 cache "one" { level = 1; kind = "data"; size = 1024; line = 64; ways = 1; }
 cache "two" { level = 1; kind = "data"; size = 2048; line = 64; ways = 1; }
}]=])
    reject(inherited-kind 2 "has caches 'one' and 'two' at level 1 with kind 'data'" [=[cpu "base" { architecture = "mips"; cache "one" { level = 1; kind = "data"; size = 1024; line = 64; ways = 1; } }
cpu "bad" { architecture = "mips"; inherits = "base"; cache "two" { level = 1; kind = "data"; size = 1024; line = 64; ways = 1; } }
]=])
    reject(ambiguous 3 "inherits different values of cache 'x' from 'a' and 'b'" [=[cpu "a" { architecture = "mips"; cache "x" { level = 1; kind = "data"; size = 1024; line = 64; ways = 1; } }
cpu "b" { architecture = "mips"; cache "x" { level = 1; kind = "data"; size = 2048; line = 64; ways = 1; } }
cpu "bad" { architecture = "mips"; inherits = ["a", "b"]; }
]=])
    reject(ambiguous-memory 3 "inherits different values of memory 'x'" [=[cpu "a" { architecture = "mips"; memory "x" { size = 1; holds = ["data"]; } }
cpu "b" { architecture = "mips"; memory "x" { size = 2; holds = ["data"]; } }
cpu "bad" { architecture = "mips"; inherits = ["a", "b"]; }
]=])
    reject(holds 2 "memory holds must list 'code' or 'data'" [=[cpu "bad" { architecture = "mips";
 memory "x" { size = 1; holds = ["cache"]; }
}]=])
    reject(holds-empty 2 "memory holds must be a nonempty list" [=[cpu "bad" { architecture = "mips";
 memory "x" { size = 1; holds = []; }
}]=])
    reject(holds-duplicate 2 "memory holds must list 'code' or 'data', each at most once" [=[cpu "bad" { architecture = "mips";
 memory "x" { size = 1; holds = ["code", "code"]; }
}]=])
    reject(address-overflow 2 "memory address range exceeds unsigned 64-bit addresses" [=[cpu "bad" { architecture = "mips";
 memory "x" { size = 2; address = 18446744073709551615; holds = ["data"]; }
}]=])
    reject(memory-duplicate 3 "duplicate memory 'x'" [=[cpu "bad" { architecture = "mips";
 memory "x" { size = 1; holds = ["data"]; }
 memory "x" { size = 2; holds = ["data"]; }
}]=])
endif()

# Sourced shipped geometry, aliases, and -march selection independent of tune.
set(cases_mips
    "mips-unknown-elf|vr4300|16|16384|32|1"
    "mips-unknown-elf|r4300|16|16384|32|1"
    "mips-unknown-elf|r5900|64|16384|64|2"
    "mips-unknown-elf|5900|64|16384|64|2")
set(cases_x86_64
    "x86_64-unknown-linux-gnu|znver2|64|32768|64|8"
    "x86_64-unknown-linux-gnu|btver2|64|32768|64|2")
set(cases_aarch64 "aarch64-none-elf|cortex-a76|64|65536|64|4" "aarch64-none-elf|cortex-x1|64|65536|64|4")
foreach(case IN LISTS cases_${TEST_ARCH})
    string(REPLACE "|" ";" fields "${case}")
    list(GET fields 0 triple)
    list(GET fields 1 cpu)
    list(GET fields 2 data_line)
    list(GET fields 3 size)
    list(GET fields 4 line)
    list(GET fields 5 ways)
    file(WRITE "${OUTPUT}/shipped.x" "#require $::target::data_cache_line == ${data_line}
global u32 line_bytes() { return $::target::data_cache_line; }")
    foreach(tool "${CC}" "${CPP}")
        if("${tool}" STREQUAL "${CC}")
            set(mode -S)
        else()
            set(mode)
        endif()
        run("${tool}" -target "${triple}" -march=${cpu} -mtune=generic ${mode}
            "${OUTPUT}/shipped.x" -o "${OUTPUT}/${cpu}.out")
    endforeach()
    run("${CC}" -target "${triple}" --print-cpus)
    string(REGEX MATCH "(^|\n)${cpu}  [^\n]*\n(  [^\n]*\n)*" entry "${stdout}")
    if(NOT entry MATCHES "cache l1i  level: 1  kind: instruction  size: ${size}  line: ${line}  ways: ${ways}")
        message(FATAL_ERROR "${cpu}: missing inherited instruction cache\n${entry}")
    endif()
    if(cpu STREQUAL "znver2" AND NOT entry MATCHES "cache l2  level: 2  kind: unified  size: 524288  line: 64  ways: 8")
        message(FATAL_ERROR "Zen 2 L2 geometry missing\n${entry}")
    endif()
    if((cpu STREQUAL "r5900" OR cpu STREQUAL "5900") AND
       (NOT entry MATCHES "replacement: lrf" OR
        NOT entry MATCHES "memory scratchpad  size: 16384  holds: data"))
        message(FATAL_ERROR "R5900 replacement or scratchpad facts missing\n${entry}")
    endif()
endforeach()

if(TEST_ARCH STREQUAL "x86_64")
    run("${CC}" --print-builtins)
    if(NOT stdout MATCHES "[$]::target::data_cache_line predefined macro")
        message(FATAL_ERROR "data_cache_line missing from builtin inspection")
    endif()
endif()

if(NOT TEST_ARCH STREQUAL "mips")
    return()
endif()

reject(property-position 8 "cache line must be a power of two" [=[cpu "bad" {
 architecture = "mips";
 cache "x" {
   level = 1;
   kind = "data";
   ways = 1;
   size = 1024;
   line = 48;
 }
}]=])
reject(negative-address 2 "model property 'address' must be an unsigned integer" [=[cpu "bad" { architecture = "mips";
 memory "x" { size = 16; address = -1; holds = ["data"]; }
}]=])
reject(memory-missing-size 2 "missing required model property 'size'" [=[cpu "bad" { architecture = "mips";
 memory "x" { holds = ["data"]; }
}]=])
reject(memory-missing-holds 2 "memory holds must be a nonempty list" [=[cpu "bad" { architecture = "mips";
 memory "x" { size = 16; }
}]=])
bad_cache(line-type "model property 'line' must be a positive unsigned integer" "level = 1; kind = \"data\"; size = 1024; line = \"64\"; ways = 1;")
bad_cache(line-range "cache line must be a power of two" "level = 1; kind = \"data\"; size = 8589934592; line = 4294967296; ways = 1;")
bad_cache(level-range "cache level exceeds 4294967295" "level = 4294967296; kind = \"data\"; size = 1024; line = 64; ways = 1;")
bad_cache(negative-size "model property 'size' must be a positive unsigned integer" "level = 1; kind = \"data\"; size = -1024; line = 64; ways = 1;")
