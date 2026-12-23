# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Large functions compile in time roughly linear in their size. Record chains
# must not rescan the source table per record, revalidate the chain for each
# record laid out, or lay the chain out again for each layout query. Each case
# takes a second or two; the timeout catches a return to that work.
cmake_minimum_required(VERSION 3.20)

foreach(required CC OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} is required")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile case level source)
    set(input "${OUTPUT}/${case}.x")
    file(WRITE "${input}" "${source}")
    set(triple x86_64-unknown-linux-gnu)
    if(ARGC GREATER 3)
        set(triple "${ARGV3}")
    endif()
    execute_process(COMMAND "${CC}" -S ${level} -target ${triple}
                            "${input}" -o "${OUTPUT}/${case}.s"
        TIMEOUT 15
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${case} ${level} failed or timed out (${status})\n${out}\n${err}")
    endif()
endfunction()

if(TEST_ARCH STREQUAL "aarch64")
    # Each loop forms an address that occupies a register on AArch64.
    # Moving it to the preheader must only refresh its own live range.
    set(address_loops "")
    foreach(index RANGE 1 640)
        math(EXPR lane "${index} % 32")
        string(APPEND address_loops
            "    for (u32 k = 0; k < n; ++k) sum += table[${lane}] ^ k ^ ${index};\n")
    endforeach()
    compile(native_address_loops -O2
        "global volatile u32 table[32];\nglobal u32 chain(in u32 n) {\n    u32 sum = n;\n${address_loops}    return sum;\n}\n"
        aarch64-unknown-linux-gnu)
    return()
endif()

string(REPEAT " + x" 16000 chain)
compile(operator_chain -O0 "global u32 f(in u32 x) {\n    return x${chain};\n}\n")

set(branches "")
set(cases "")
set(temporaries "")
foreach(index RANGE 1 8000)
    string(APPEND branches "    if (x == ${index}u32) y += ${index}u32;\n")
    string(APPEND cases "    case ${index}u32: y = ${index}u32; break;\n")
    math(EXPR previous "${index} - 1")
    string(APPEND temporaries "    u32 v${index} = v${previous} + ${index}u32;\n")
endforeach()
set(prologue "global u32 f(in u32 x) {\n    u32 y = 0u32;\n")
# At -O0 every join keeps its phi copies; emitting and verifying them must not
# rescan the function's blocks or stack slots per edge.
compile(sequential_ifs -O0 "${prologue}${branches}${branches}    return y;\n}\n")
compile(sequential_ifs -O2 "${prologue}${branches}    return y;\n}\n")
compile(large_switch -O2
    "${prologue}    switch (x) {\n${cases}    default: break;\n    }\n    return y;\n}\n")
compile(many_locals -O2
    "global u32 f(in u32 x) {\n    u32 v0 = x;\n${temporaries}    return v8000;\n}\n")

# Sequential loops exercise both failed peel plans and successful peels.
# Each loop has its own counter and passes the running sum to the next.
set(loops "")
foreach(index RANGE 1 1536)
    math(EXPR lane "${index} % 16")
    string(APPEND loops "    for (u32 k = 0; k < bound; ++k) sum += lanes[${lane}] ^ k ^ ${index};\n")
endforeach()
set(loop_source "global volatile u32 lanes[16];\n\
global u32 chain(in u32 n) {\n    u32 bound = n;\n    u32 sum = n;\n${loops}    return sum;\n}\n")
compile(sequential_loops -O2 "${loop_source}")
string(REPLACE "bound = n;" "bound = n & 3u32;" bounded_source "${loop_source}")
compile(sequential_bounded_loops -O2 "${bounded_source}")

# Nested blocks leave a chain of forwarding joins at -O2.
string(REPEAT "    if (x) {\n" 4000 nested_open)
string(REPEAT "    }\n" 4000 nested_close)
compile(nested_ifs -O2
    "global u32 f(in u32 x) {\n${nested_open}    x += 1u32;\n${nested_close}    return x;\n}\n")

# Translation-time copies of a by-value record chain query the layout of each
# level; each query of the file-scope chain checks the rest of the chain, and
# each layout context validates what it lays out. The local chain resolves
# through private evaluation views.
set(records "")
set(local_records "")
foreach(index RANGE 0 479)
    math(EXPR next "${index} + 1")
    string(APPEND records "struct R${index} { struct R${next} child; };\n")
    if(index LESS 360)
        string(APPEND local_records "    struct L${index} { struct L${next} child[1]; };\n")
    endif()
endforeach()
compile(record_chain -O0 "${records}struct R480 { uptr value; };\n\
[[eval_only]] static uptr copy_chain() {\n    struct R0 first = {};\n\
    *((uptr *)&first) = 7uptr;\n    struct R0 second = first;\n\
    return *((uptr *)&second) == 7uptr ? sizeof(second) : 0uptr;\n}\n\
$::static_assert($::eval(copy_chain()) == sizeof(uptr), \"record chain\");\n")
compile(local_record_chain -O0 "[[eval_only]] static uptr copy_local_chain() {\n\
${local_records}    struct L360 { uptr value; };\n    struct L0 first = {};\n\
    *((uptr *)&first) = 7uptr;\n    struct L0 second = first;\n\
    return *((uptr *)&second) == 7uptr ? sizeof(second) : 0uptr;\n}\n\
$::static_assert($::eval(copy_local_chain()) == sizeof(uptr), \"local record chain\");\n")

# Semantic preparation checks the by-value closure of each record in a chain
# once, not once per record: a file-scope chain behind one layout query and a
# chain of local records in a runtime function.
set(chain_records "")
set(chain_locals "")
foreach(index RANGE 0 7999)
    math(EXPR next "${index} + 1")
    string(APPEND chain_records "struct G${index} { struct G${next} child; };\n")
    if(index LESS 4000)
        string(APPEND chain_locals "    struct V${index} { struct V${next} child; };\n")
    endif()
endforeach()
compile(record_validation -O0 "${chain_records}struct G8000 { uptr value; };\n\
$::static_assert(sizeof(struct G0) == sizeof(uptr), \"record validation\");\n")
compile(local_record_validation -O0 "global uptr f() {\n${chain_locals}\
    struct V4000 { uptr value; };\n    return sizeof(struct V0);\n}\n")

# Translation-time evaluation sizes a deeply nested array in one pass over its
# layers, not once more for every layer.
string(REPEAT "[1]" 2400 dimensions)
compile(deep_array_object -O0 "[[eval_only]] static uptr deep_array() {\n\
    u8 value${dimensions};\n    *((u8 *)&value) = 7u8;\n    return (uptr)*((u8 *)&value);\n}\n\
$::static_assert($::eval(deep_array()) == 7uptr, \"deep array object\");\n")

# The evaluators of one pass share the generic instances whose bodies they
# have validated.
set(generic_callers "")
foreach(index RANGE 0 499)
    string(APPEND generic_callers "[[eval_only]] static i32 call${index}(i32 x) { return twice::<${index}>(x); }\n\
global const i32 table${index}[] = { call${index}(${index}) };\n")
endforeach()
compile(generic_validation -O0
    "[[eval_only]] static i32 twice<i32 N>(i32 x) { return x * 2 + N; }\n${generic_callers}")

# Interning the layers of a deep array for an initializer plan finds each
# type by hash instead of scanning every interned type.
string(REPEAT "[1]" 3600 dimensions)
compile(deep_array_initializer -O0 "[[eval_only]] static uptr deep_array_zero() {\n\
    u8 value${dimensions} = {};\n    return sizeof(value);\n}\n\
$::static_assert($::eval(deep_array_zero()) == 1uptr, \"deep array initializer\");\n")

# A demand-driven layout context creates shells only for the records it
# reaches and looks them up through the program's shared index.
set(unrelated_records "")
set(queried_locals "")
foreach(index RANGE 0 5999)
    string(APPEND unrelated_records "struct U${index} { u8 value; };\n")
    if(index LESS 3000)
        math(EXPR extent "${index} + 1")
        string(APPEND queried_locals
            "    struct Q${index} { u8 value[${extent}]; };\n    total += sizeof(struct Q${index});\n")
    endif()
endforeach()
compile(layout_contexts -O0 "${unrelated_records}[[eval_only]] static uptr total_size() {\n\
    uptr total = 0uptr;\n${queried_locals}    return total;\n}\n\
$::static_assert($::eval(total_size()) == 4501500uptr, \"layout contexts\");\n")

# Evaluation prepares a chain of local records level by level, and each level
# queries the layout of the rest of the chain. Each query extends the view the
# previous one built instead of laying out that rest again.
set(levels "")
foreach(index RANGE 0 3999)
    math(EXPR next "${index} + 1")
    string(APPEND levels "    struct C${index} { struct C${next} child[1]; };\n")
endforeach()
compile(local_layout_chain -O0 "[[eval_only]] static uptr chain_size() {\n\
${levels}    struct C4000 { uptr value; };\n    return sizeof(struct C0);\n}\n\
$::static_assert($::eval(chain_size()) == sizeof(uptr), \"local layout chain\");\n")

# The overlap check of a flat brace list looks each destination up instead
# of comparing it with every earlier entry.
string(REPEAT "1u8, " 199999 bytes)
compile(flat_initializer -O0 "global u8 bytes[200000] = {${bytes}1u8};\n")

# Readers of a constant object in one evaluation phase share its value, and a
# value of literals alone serves every phase: enumerators, bounds, generic
# arguments, assertions, initializers, and macro expansions in separate
# declarations do not each evaluate a large table again. A table that calls
# a function is evaluated once per phase.
set(literal_entries "")
foreach(index RANGE 0 4095)
    string(APPEND literal_entries "${index}u32, ")
endforeach()
set(computed_entries "")
foreach(index RANGE 0 1023)
    string(APPEND computed_entries "twice(${index}u32), ")
endforeach()
set(readers "")
foreach(index RANGE 0 999)
    string(APPEND readers "enum e${index} { v${index} = table[${index}] };\n\
global u8 b${index}[table[${index}] + 1u32];\n\
$::static_assert(table[${index}] == ${index}u32 * scale, \"entry\");\n\
global const u32 r${index} = table[${index}];\n")
endforeach()
set(generic_readers "")
set(macro_readers "")
foreach(index RANGE 0 249)
    string(APPEND generic_readers "global u32 g${index}() { return pick<table[${index}]>(); }\n")
endforeach()
foreach(index RANGE 0 999)
    string(APPEND macro_readers "static const u32 m${index} = last_entry!();\n")
endforeach()
compile(literal_table_readers -O2 "static const u32 scale = 1u32;\n\
static const u32 table[4096] = { ${literal_entries}};\n\
static u32 pick<u32 N>() { return N; }\n${readers}${generic_readers}")
compile(literal_table_macro_readers -O2 "static const u32 table[4096] = { ${literal_entries}};\n\
[[macro]]\nstatic $::meta::tokens last_entry($::meta::tokens input) {\n\
    if (table[4095] == 4095u32) return $::quote { 1u32 };\n    return $::quote { 0u32 };\n}\n\
${macro_readers}")
compile(computed_table_readers -O2 "static const u32 scale = 2u32;\n\
static u32 twice(in u32 x) { return x * 2u32; }\n\
static const u32 table[1024] = { ${computed_entries}};\n\
static u32 pick<u32 N>() { return N; }\n${readers}${generic_readers}")

# A macro can look up every name that is visible where it is declared or used.
# The declarations of a file share those names instead of copying them, so a
# file with thousands of names and one macro stays within the default budgets.
set(names "[[macro]] static $::meta::tokens empty(in $::meta::tokens input) { return $::quote { }; }\n")
foreach(index RANGE 0 3999)
    string(APPEND names "enum E${index} { NAME_${index} = ${index} };\n\
global i32 add_${index}(in i32 x) { return x + NAME_${index}; }\n")
endforeach()
compile(macro_names -O0 "${names}")
