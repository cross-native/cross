# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

foreach(required CC CPP OUTPUT MODE MODEL)
    if(NOT DEFINED ${required})
        message(FATAL_ERROR "${required} is required")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")
set(flags)
if(MODE STREQUAL custom)
    list(APPEND flags "--model=${MODEL}" -mabi=odd_abi)
elseif(MODE MATCHES "^mips")
    list(APPEND flags -target "${MODE}-unknown-linux-gnu")
endif()
function(check name expected source)
    file(WRITE "${OUTPUT}/${name}.x" "${source}")
    foreach(level O0 O2)
        execute_process(COMMAND "${CC}" -S -${level} -fno-eval-calls ${flags}
            "${OUTPUT}/${name}.x" -o "${OUTPUT}/${name}-${level}.s"
            RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 20)
        if(expected STREQUAL pass)
            if(NOT status EQUAL 0)
                message(FATAL_ERROR "${name}/${level}: unexpected rejection\n${out}\n${err}")
            endif()
        elseif(NOT status EQUAL 1 OR NOT err MATCHES "${expected}" OR
               NOT err MATCHES "${name}.x:[0-9]+:[0-9]+: (error|note):")
            message(FATAL_ERROR "${name}/${level}: missing located '${expected}'\n${out}\n${err}")
        endif()
    endforeach()
endfunction()
foreach(name "$::missing" "$::target::missing" "$::meta::missing" "$::syntax::missing")
    string(MAKE_C_IDENTIFIER "${name}" key)
    foreach(query sizeof "$::alignof")
        string(MAKE_C_IDENTIFIER "${query}" query_key)
        check(${key}_${query_key} "unknown compiler builtin"
            "$::static_assert(${query}((u32)${name}()) > 0uptr, \"unknown call\");")
    endforeach()
    check(${key}_unselected "unknown compiler builtin"
        "$::static_assert(1u32 || (u32)${name}(), \"unknown unselected call\");")
    foreach(role helper macro syntax_expander)
        set(attribute "")
        set(type "$::meta::tokens")
        set(result "input")
        if(NOT role STREQUAL helper)
            set(attribute "[[${role}]]")
        endif()
        if(role STREQUAL syntax_expander)
            set(type "$::meta::syntax_match")
            set(result "$::quote { 1u32 }")
        endif()
        check(${key}_${role} "unknown compiler builtin"
            "${attribute} static $::meta::tokens apply(in ${type} input) {
                if (0u32) { ${name}(); } return ${result};
            }
            global u32 entry() { return 1u32; }")
    endforeach()
endforeach()
check(unknown_value "unknown compiler builtin" [=[
$::static_assert(sizeof((u32)$::memory::missing) == sizeof(u32), "unknown constant");
]=])
check(unknown_generic "unknown compiler builtin" [=[
static $::meta::tokens helper<T>(in T value, in $::meta::tokens input) {
    if (0u32) { $::missing(); } return input;
}
[[macro]] static $::meta::tokens apply(in $::meta::tokens input) { return helper(1u32, input); }
global u32 entry() { return apply!(1u32); }
]=])
set(capture [=[
[[syntax_expander]] static $::meta::tokens drop(in $::meta::syntax_match input) { return $::quote { 1u32 }; }
[[syntax_expander]] static $::meta::tokens keep(in $::meta::syntax_match input) {
    return $::quote { $::unquote($::syntax::node(input, "value")) };
}
syntax Drop : expression { prefix "drop"; match "(" value:expr ")"; expand drop; }
syntax Keep : expression { prefix "keep"; match "(" value:expr ")"; expand keep; }
syntax Drop, Keep;
]=])
check(discard pass "${capture}
$::static_assert(drop($::missing()) == 1u32, \"discarded call\");
$::static_assert(drop($::memory::missing) == 1u32, \"discarded value\");
global u32 entry() { return 1u32; }")
check(survival "unknown compiler builtin" "${capture}
$::static_assert(keep(sizeof((u32)$::missing())) > 0uptr, \"surviving call\");")
check(quoted pass [=[
[[macro]] static $::meta::tokens apply(in $::meta::tokens input) {
    $::meta::tokens raw = $::quote { $::missing(); $::memory::missing; };
    if ($::meta::len(raw) == 0uptr) return $::quote { 0u32 };
    return input;
}
global u32 entry() { return apply!(1u32); }
]=])
# Keywords are reserved too: no declaration may use one as its name, whether
# it is written directly or supplied by an expansion.
foreach(case
        "stack|static i32 stack(in i32 n) { return n; }"
        "while|global u32 while = 3u32;"
        "return|global u32 f(in u32 return) { return 0u32; }"
        "if|struct S { u32 if; };"
        "switch|typedef u32 switch;"
        "for|global u32 g() { u32 for = 1u32; return 1u32; }"
        "goto|global u32 ns::goto;"
        "in|global u32 k<u32 in>() { return 0u32; }"
        "out|global u32 k<out>() { return 0u32; }"
        "do|struct do { u32 value; };"
        "union|enum union { first };"
        "case|enum Kind { case = 1 };"
        "inline|namespace inline { global u32 value; }"
        "const|global u32 f() { const: return 1u32; }"
        "volatile|global void f() { global label volatile: ; }"
        "label|[[macro]] static $::meta::tokens declare(in $::meta::tokens input) { return $::quote { global u32 $::unquote(input) = 1u32; }; }\ndeclare!(label)")
    string(FIND "${case}" "|" split)
    string(SUBSTRING "${case}" 0 ${split} keyword)
    math(EXPR start "${split} + 1")
    string(SUBSTRING "${case}" ${start} -1 source)
    check(keyword_name_${keyword} "reserved keyword '${keyword}' cannot be a declared name" "${source}\n")
endforeach()
# A built-in operation is called; naming it as a value is an error.
foreach(case
        "local|typedef f64 (*unary)(in f64 x);\nglobal f64 apply(in f64 x) { unary f = $::fabs; return f(x); }"
        "cast|global u64 entry() { return (u64)$::expect; }"
        "statement|global void entry() { $::trap; }"
        "global|typedef f64 (*unary)(in f64 x);\nglobal unary pointer = $::sqrt;"
        "instruction|global u64 entry() { return (u64)$::_nop; }")
    string(FIND "${case}" "|" split)
    string(SUBSTRING "${case}" 0 ${split} key)
    math(EXPR start "${split} + 1")
    string(SUBSTRING "${case}" ${start} -1 source)
    check(builtin_value_${key} "built-in '[$]::[a-z_]+' has no address; it can only be called" "${source}\n")
endforeach()
# $::expect evaluates to its value.
check(expect_evaluation pass [=[
global u32 hinted(in u32 x) { return $::expect(x, 1); }
$::static_assert(hinted(3u32) == 3u32, "expect in a call");
$::static_assert($::eval($::expect(4u32, 1)) == 4u32, "expect evaluated");
global u32 entry() { return hinted(5u32); }
]=])
check(keyword_prefixes pass [=[
static i32 stacked(in i32 in_value) { return in_value; }
global u32 whiles<u32 inner>() { return inner; }
global u32 entry() { return (u32)stacked(1) + whiles<2u32>(); }
]=])
check(known_operations pass [=[
global u32 [[atomic]] shared;
static $::meta::tokens helper(in $::meta::tokens input) {
    if (0u32) {
        $::atomic_thread_fence($::memory::seq_cst);
        $::atomic_signal_fence($::memory::acquire);
        $::atomic_load(&shared, $::memory::relaxed);
        $::expect(1u32, 1u32); $::assume(1u32);
        $::trap(); $::unreachable();
    }
    return input;
}
[[macro]] static $::meta::tokens apply(in $::meta::tokens input) { return helper(input); }
global u32 entry() {
#if $::has_instruction($::_nop)
    $::_nop();
#endif
    return apply!(1u32);
}
]=])

# Every listed core operation/constant must agree with both query paths.
# Machine names are deliberately tested through the selected target instead.
execute_process(COMMAND "${CC}" ${flags} --print-builtins
    RESULT_VARIABLE status OUTPUT_VARIABLE listed ERROR_VARIABLE err)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "builtin inspection failed\n${listed}\n${err}")
endif()
string(REPLACE "\n" ";" lines "${listed}")
set(queries "")
foreach(line IN LISTS lines)
    string(STRIP "${line}" line)
    string(REGEX MATCH "^([$]::[a-zA-Z_][a-zA-Z_0-9:]*) (.+)$" entry "${line}")
    if(NOT entry)
        continue()
    endif()
    set(name "${CMAKE_MATCH_1}")
    set(description "${CMAKE_MATCH_2}")
    if(description MATCHES "instruction|macro" OR description STREQUAL "query")
        continue()
    endif()
    if(description STREQUAL "floating intrinsic")
        # A square root needs a target form; both queries must agree.
        string(APPEND queries "#if $::has_builtin(${name}) != $::has_intrinsic(${name})\n#error builtin registry mismatch ${name}\n#endif\n")
        continue()
    endif()
    if(description STREQUAL "atomic-order constant" OR description STREQUAL "call checker")
        set(is_intrinsic 0)
    else()
        set(is_intrinsic 1)
    endif()
    string(APPEND queries "#if !$::has_builtin(${name}) || $::has_intrinsic(${name}) != ${is_intrinsic}\n#error builtin registry mismatch ${name}\n#endif\n")
endforeach()
foreach(name "$::embed" "$::meta::len" "$::meta::at" "$::meta::slice" "$::meta::data" "$::meta::alloc" "$::meta::cap" "$::meta::freeze" "$::syntax::context"
             "$::clz" "$::ctz" "$::popcount" "$::rotl" "$::rotr" "$::bswap")
    string(FIND "${listed}" "${name} " found)
    if(found EQUAL -1)
        message(FATAL_ERROR "implemented intrinsic missing from inspection: ${name}")
    endif()
endforeach()
string(APPEND queries [=[
#if $::has_builtin($::missing) || $::has_intrinsic($::missing)
#error unknown operation was advertised
#endif
#if $::has_instruction($::_nop) != $::has_builtin($::_nop) || $::has_intrinsic($::_nop)
#error instruction category must remain target-owned
#endif
global u32 entry() { return 1u32; }
]=])
check(queries pass "${queries}")
execute_process(COMMAND "${CPP}" ${flags} "${OUTPUT}/queries.x" -o "${OUTPUT}/queries.i"
    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "standalone cpp registry mismatch\n${out}\n${err}")
endif()
