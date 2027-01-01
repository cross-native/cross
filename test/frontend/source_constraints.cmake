# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

foreach(required CC OUTPUT MODE MODEL)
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
set(definitions [=[
struct Pair { u32 value; };
struct Other { u32 value; };
struct Bits { u32 value : 3; };
struct Incomplete;
static struct Pair make() { struct Pair value = {1u32}; return value; }
static struct Other other() { struct Other value = {1u32}; return value; }
static void empty() {}
static u32 take(in u32 value) { return value; }
static u32 output(out u32 value) { value = 1u32; return 1u32; }
static u32 update(inout u32 value) { value += 1u32; return value; }
#ifdef VOID_VARIADIC_CASE
global u32 tail(in u32 first, ...);
#endif
typedef u32 Words [[ext_vector_type(4)]];
global const u32 readonly = 1u32;
global u32 writable;
global struct Pair array[2];
global struct Pair held;
global struct Bits bits;
global struct Incomplete *incomplete;
global void *opaque;
typedef struct Incomplete IncompleteRow[2];
global IncompleteRow *incomplete_row;
global u32 (*callback)(in u32 value);
]=])
function(check name expected source)
    file(WRITE "${OUTPUT}/${name}.x" "${definitions}\n${source}")
    foreach(level O0 O2)
        execute_process(COMMAND "${CC}" -S -${level} -fno-eval-calls ${flags} ${ARGN}
            "${OUTPUT}/${name}.x" -o "${OUTPUT}/${name}-${level}.s"
            RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 20)
        if(expected STREQUAL pass)
            if(NOT status EQUAL 0)
                message(FATAL_ERROR "${name}/${level}: expected success\n${out}\n${err}")
            endif()
        elseif(NOT status EQUAL 1 OR NOT err MATCHES "${expected}" OR
               NOT err MATCHES "${name}.x:[0-9]+:[0-9]+: (error|note):")
            message(FATAL_ERROR "${name}/${level}: missing located '${expected}'\n${out}\n${err}")
        endif()
    endforeach()
endfunction()
check(function_result "cannot return a function or array by value"
    "typedef void *Callback(); global Callback entry() { return (Callback)0; }")
check(array_result "cannot return a function or array by value"
    "typedef u32 Row[2]; global Row entry() { Row x; return x; }")
check(callback_result "cannot return a function or array by value"
    "typedef void Callback(); global Callback (*entry)();")
check(result_pointers pass [=[
typedef void Callback();
typedef u32 Row[2];
global Callback *select(Callback fn) { return fn; }
global Row *select_row(Row *p) { return p; }
]=])
function(reject_expression name expression expected)
    foreach(query sizeof "$::alignof")
        string(MAKE_C_IDENTIFIER "${query}" query_case)
        check(${name}_${query_case} "${expected}"
            "$::static_assert(${query}(${expression}) > 0uptr, \"source constraint\");" ${ARGN})
    endforeach()
endfunction()
reject_expression(address_rvalue "&1u32" "address-of requires an object or function lvalue")
reject_expression(assign_rvalue "1u32 = 2u32" "assignment or update requires an object lvalue")
reject_expression(update_rvalue "++1u32" "assignment or update requires an object lvalue")
reject_expression(assign_const "readonly = 2u32" "cannot write a const cell")
reject_expression(update_const "++readonly" "cannot write a const cell")
reject_expression(scalar_member "(u32)((1u32).field)" "member access requires a record object")
reject_expression(missing_member "(u32)make().missing" "no member named 'missing'")
reject_expression(array_member "(u32)array->missing" "no member named 'missing'")
reject_expression(incomplete_member "(u32)incomplete->field" "member access requires a complete record type")
reject_expression(pointer_member "(u32)((struct Pair *)0uptr)->missing" "no member named 'missing'")
reject_expression(scalar_index "(u32)1u32[0uptr]" "subscript requires an array, pointer, or vector")
reject_expression(floating_index "array[1.0f64]" "subscript index must have an integer type")
reject_expression(dereference "(u32)*1u32" "dereference requires a pointer operand")
set(index_element "subscript requires a complete object element type")
reject_expression(void_index "opaque[0uptr]" "${index_element}")
reject_expression(incomplete_index "incomplete[0uptr]" "${index_element}")
reject_expression(incomplete_row_index "incomplete_row[0uptr]" "${index_element}")
reject_expression(function_index "callback[0uptr]" "${index_element}")
reject_expression(address_void_index "&opaque[0uptr]" "address-of requires an object or function lvalue")
reject_expression(address_incomplete_index "&incomplete[0uptr]" "${index_element}")
reject_expression(address_incomplete_row_index "&incomplete_row[0uptr]" "${index_element}")
reject_expression(void_dereference "*opaque" "dereference requires a pointer to an object or function type")
reject_expression(incomplete_read_cast "(struct Incomplete)*incomplete" "value access requires a complete object type")
reject_expression(incomplete_layout "*incomplete" "requires a complete object type")
reject_expression(temporary_write "(u32)(make().value = 2u32)" "record value is not an object designator")
reject_expression(temporary_address "&make().value" "record value is not an object designator")
reject_expression(bitfield_address "&bits.value" "cannot take the address of a bit-field")
reject_expression(record_scalar "(u32)make()" "same nominal record type in cast")
reject_expression(record_condition "1u32 ? make() : other()" "conditional record operands must have the same nominal record type")
reject_expression(record_sum "make() + make()" "built-in operator.*cannot consume record values")
reject_expression(record_comparison "make() == make()" "built-in operator.*cannot consume record values")
reject_expression(record_cast "(struct Pair)1u32" "same nominal record type in cast")
reject_expression(record_assignment "held = other()" "same nominal record type in assignment")
reject_expression(record_update "++held" "record values do not support update or compound assignment")
reject_expression(record_compound "held += make()" "record values do not support update or compound assignment")
set(whole_array "an array cannot be assigned or updated as a whole")
reject_expression(array_assignment "array = array" "${whole_array}")
reject_expression(array_pointer_assignment "array = &held" "${whole_array}")
reject_expression(array_update "++array" "${whole_array}")
check(unselected_address "address-of requires an object or function lvalue"
    "$::static_assert(1u32 || (uptr)&1u32, \"unselected address\");")
check(unselected_member "no member named 'missing'"
    "$::static_assert(1u32 || (u32)make().missing, \"unselected member\");")
check(unselected_record "same nominal record type in cast"
    "$::static_assert(1u32 || (u32)make(), \"unselected record\");")
check(unselected_incomplete_index "${index_element}"
    "$::static_assert(1u32 || (uptr)&incomplete[0uptr], \"unselected element stride\");")

function(reject_pointer_body name body expected)
    set(helper "static $::meta::tokens helper(in $::meta::tokens input) { if (0u32) { ${body} } return input; }")
    check(${name}_unused "${expected}" "${helper} global u32 entry() { return 1u32; }")
    check(${name}_called "${expected}" "${helper}
        [[macro]] static $::meta::tokens apply(in $::meta::tokens input) { return helper(input); }
        global u32 entry() { return apply!(1u32); }")
    check(${name}_runtime "${expected}"
        "global u32 entry() { if (0u32) { ${body} } return 1u32; }")
    check(${name}_macro "${expected}"
        "[[macro]] static $::meta::tokens apply(in $::meta::tokens input) {
            if (0u32) { ${body} } return input;
        } global u32 entry() { return apply!(1u32); }")
    check(${name}_expander "${expected}"
        "[[syntax_expander]] static $::meta::tokens expand(in $::meta::syntax_match input) {
            if (0u32) { ${body} } return $::quote { 1u32 };
        }
        syntax Form : expression { prefix \"form\"; match \"(\" \")\"; expand expand; }
        syntax Form;
        global u32 entry() { return form(); }")
endfunction()
reject_pointer_body(void_element "opaque[0uptr];" "${index_element}")
reject_pointer_body(incomplete_element "incomplete[0uptr];" "${index_element}")
reject_pointer_body(incomplete_row_element "&incomplete_row[0uptr];" "${index_element}")
reject_pointer_body(function_element "callback[0uptr];" "${index_element}")
reject_pointer_body(void_target "*opaque;" "dereference requires a pointer to an object or function type")
reject_pointer_body(incomplete_value "*incomplete;" "value access requires a complete object type")
check(generic_incomplete_element "${index_element}" [=[
static $::meta::tokens select<T>(in $::meta::tokens input, in T *pointer) {
    if (0u32) { pointer[0uptr]; }
    return input;
}
[[macro]] static $::meta::tokens apply(in $::meta::tokens input) {
    return select<struct Incomplete>(input, (struct Incomplete *)0uptr);
}
global u32 entry() { return apply!(1u32); }
]=])
check(generic_void_element "${index_element}" [=[
static $::meta::tokens select<T>(in $::meta::tokens input, in T *pointer) {
    if (0u32) { pointer[0uptr]; }
    return input;
}
[[macro]] static $::meta::tokens apply(in $::meta::tokens input) {
    return select<void>(input, (void *)0uptr);
}
global u32 entry() { return apply!(1u32); }
]=])
check(generic_incomplete_value "value access requires a complete object type" [=[
static $::meta::tokens read<T>(in $::meta::tokens input, in T *pointer) {
    if (0u32) { *pointer; }
    return input;
}
[[macro]] static $::meta::tokens apply(in $::meta::tokens input) {
    return read<struct Incomplete>(input, (struct Incomplete *)0uptr);
}
global u32 entry() { return apply!(1u32); }
]=])
check(out_incomplete_not_read "same nominal record type in parameter copy-out"
    "$::static_assert(sizeof(output(*incomplete)) == sizeof(u32), \"out does not read\");")

# Void calls retain effects but provide no input value, even where an outer
# query, unused helper or unselected branch would otherwise erase the error.
check(conditional_mixed_exit "conditional operands must both be void or both produce values"
    "[[noreturn]] void stop(); global u32 entry(u32 x) { return x ? stop() : 3u32; }")
check(conditional_statement_expression "expected expression"
    "global void entry(u32 x) { x ? ({ empty(); }) : empty(); }")
check(conditional_comma "expected '[)]'"
    "global void entry(u32 x) { x ? (empty(), empty()) : empty(); }")
set(void_value "void expression cannot supply a value")
foreach(type u32 u128 f64 bool "u32 *" label Words)
    string(MAKE_C_IDENTIFIER "${type}" type_case)
    reject_expression(void_cast_${type_case} "(${type})empty()" "${void_value}")
endforeach()
reject_expression(void_assignment "writable = empty()" "${void_value}")
reject_expression(void_input "take(empty())" "${void_value}")
reject_expression(void_inout "update(empty())" "${void_value}")
reject_expression(void_output "output(empty())" "an 'out' argument must be a modifiable lvalue or '_'")
reject_expression(rvalue_output "output(1u32)" "an 'out' argument must be a modifiable lvalue or '_'")
reject_expression(const_output "output(readonly)" "an 'out' argument must be a modifiable lvalue or '_'")
reject_expression(rvalue_inout "update(1u32)" "an 'inout' argument must be a modifiable lvalue")
reject_expression(discard_inout "update(_)" "'_' can only discard the result of an 'out' argument")
reject_expression(void_variadic "tail(1u32, empty())" "${void_value} in variadic argument" -DVOID_VARIADIC_CASE)
check(void_unselected "${void_value}"
    "$::static_assert(1u32 || (u32)empty(), \"unselected void cast\");")
function(reject_void_body name body)
    set(helper "static $::meta::tokens helper(in $::meta::tokens input) { if (0u32) { ${body} } return input; }")
    check(${name}_unused "${void_value}" "${helper} global u32 entry() { return 1u32; }" ${ARGN})
    check(${name}_called "${void_value}" "${helper}
        [[macro]] static $::meta::tokens apply(in $::meta::tokens input) { return helper(input); }
        global u32 entry() { return apply!(1u32); }" ${ARGN})
endfunction()
reject_void_body(void_initializer "u32 value = empty();")
reject_void_body(void_brace "u32 values[1] = {empty()};")
reject_void_body(void_assign "u32 value; value = empty();")
reject_void_body(void_call "take(empty());")
reject_void_body(void_update_call "update(empty());")
reject_void_body(void_tail_call "tail(1u32, empty());" -DVOID_VARIADIC_CASE)
check(void_reached "${void_value}" [=[
[[macro]] static $::meta::tokens apply(in $::meta::tokens input) {
    u32 value = empty();
    return input;
}
global u32 entry() { return apply!(1u32); }
]=])
check(void_generic "${void_value}" [=[
static T helper<T>(in $::meta::tokens input) { if (0u32) { T value = empty(); } return 1; }
[[macro]] static $::meta::tokens apply(in $::meta::tokens input) { helper<u32>(input); return input; }
global u32 entry() { return apply!(1u32); }
]=])
check(void_expander "${void_value}" [=[
[[syntax_expander]] static $::meta::tokens expand(in $::meta::syntax_match input) {
    if (0u32) { u32 value = empty(); }
    return $::quote { 1u32 };
}
syntax Form : expression { prefix "form"; match "(" ")"; expand expand; }
syntax Form;
global u32 entry() { return form(); }
]=])

check(valid_controls pass [=[
$::static_assert(sizeof(&writable) == sizeof(u32 *), "valid address without read");
$::static_assert(sizeof(++writable) == sizeof(u32), "no static update");
$::static_assert(sizeof(writable = 7u32) == sizeof(u32), "no static assignment");
$::static_assert(sizeof(array[0uptr]) == sizeof(struct Pair), "valid array selection");
$::static_assert(sizeof(array->value) == sizeof(u32), "array decay for arrow");
$::static_assert(sizeof(make().value) == sizeof(u32), "temporary member value");
$::static_assert(sizeof(((struct Pair *)0uptr)->value) == sizeof(u32), "no null dereference");
$::static_assert(sizeof((struct Pair)make()) == sizeof(struct Pair), "nominal copy cast");
$::static_assert(sizeof(held = make()) == sizeof(struct Pair), "record copy assignment");
$::static_assert(sizeof(1u32 ? make() : make()) == sizeof(struct Pair), "same record selection");
$::static_assert($::alignof(&readonly) == $::alignof(const u32 *), "const address is valid");
$::static_assert(sizeof(output(_)) == sizeof(u32), "the discard supplies no value");
$::static_assert(sizeof(&(*incomplete)) == sizeof(struct Incomplete *), "incomplete designator does not read");
$::static_assert(sizeof(&(*incomplete_row)) == sizeof(IncompleteRow *), "incomplete array designator");
$::static_assert(sizeof((*callback)(1u32)) == sizeof(u32), "function designator remains callable");
$::static_assert(sizeof(&*callback) == sizeof(callback), "function address without call");
static void forward() { return empty(); }
global struct Incomplete *retain(in struct Incomplete *pointer) { return &(*pointer); }
global IncompleteRow *retain_row(in IncompleteRow *pointer) { return &(*pointer); }
global u32 invoke(in u32 (*function)(in u32 value)) { return (*function)(1u32); }
static $::meta::tokens inspect(in $::meta::tokens input) {
    u32 local;
    uptr width = sizeof(++local) + sizeof(&local);
    if (0u32) { empty(); output(_); forward(); }
    return input;
}
global u32 entry() { return 1u32; }
]=])

set(capture [=[
[[syntax_expander]] static $::meta::tokens drop(in $::meta::syntax_match input) {
    return $::quote { 1u32 };
}
[[syntax_expander]] static $::meta::tokens keep(in $::meta::syntax_match input) {
    return $::quote { $::unquote($::syntax::node(input, "value")) };
}
syntax Drop : expression { prefix "drop"; match "(" value:expr ")"; expand drop; }
syntax Keep : expression { prefix "keep"; match "(" value:expr ")"; expand keep; }
syntax Drop, Keep;
]=])
check(discard pass "${capture}
$::static_assert(drop(sizeof(&1u32)) == 1u32, \"discarded address\");
$::static_assert(drop(sizeof((u32)make().missing)) == 1u32, \"discarded member\");
$::static_assert(drop(sizeof(held = other())) == 1u32, \"discarded nominal constraint\");
$::static_assert(drop(sizeof((u32)empty())) == 1u32, \"discarded void cast\");
$::static_assert(drop(sizeof(opaque[0uptr])) == 1u32, \"discarded invalid stride\");
$::static_assert(drop(sizeof(&incomplete[0uptr])) == 1u32, \"discarded incomplete stride\");
$::static_assert(drop((struct Incomplete)*incomplete) == 1u32, \"discarded incomplete read\");
global u32 entry() { return 1u32; }")
check(survival "no member named 'missing'"
    "${capture} $::static_assert(keep(sizeof((u32)make().missing)) > 0uptr, \"surviving member\");")
check(void_survival "${void_value}"
    "${capture} $::static_assert(keep(sizeof((u32)empty())) > 0uptr, \"surviving void cast\");")
check(index_survival "${index_element}"
    "${capture} $::static_assert(keep(sizeof(&incomplete[0uptr])) > 0uptr, \"surviving incomplete stride\");")
check(incomplete_value_survival "value access requires a complete object type"
    "${capture} global u32 entry() { keep((struct Incomplete)*incomplete); return 1u32; }")

# The predeclared constants are values without storage, and a qualified name
# does not reach them.
check(qualified_true "unresolved name '::true'" "global i32 f() { return ::true; }")
check(assigned_true "assignment or update requires an object lvalue" "global i32 f() { true = 1; return 0; }")
check(addressed_false "address-of requires an object or function lvalue" "global i32 f() { return (i32)*&false; }")

# A suffixed literal names its type, which must represent its value, and an
# unsuffixed one takes the first literal type that does: every context
# reports the literal itself. C's numeric suffixes with `l` do not exist.
set(literal_error "integer literal is not representable in its type")
set(integer_suffix "unsupported integer suffix")
set(floating_error "unsupported floating suffix")
function(reject_literal name literal source)
    set(error "${literal_error}")
    if(ARGC GREATER 3)
        set(error "${ARGV3}")
    endif()
    string(FIND "${source}" "${literal}" offset)
    string(SUBSTRING "${source}" 0 ${offset} before)
    string(FIND "${before}" "\n" line_start REVERSE)
    math(EXPR column "${offset} - ${line_start}")
    string(REGEX MATCHALL "\n" newlines "${definitions}\n${before}")
    list(LENGTH newlines lines)
    math(EXPR line "${lines} + 1")
    check(literal_${name} "literal_${name}[.]x:${line}:${column}: error: ${error}" "${source}")
endfunction()
reject_literal(generic_suffix 7UL "static T unused<T>(T x) { if (0) return 7UL; return x; }"
    "${integer_suffix} 'UL'")
reject_literal(generic_float 1.0l "static T unused<T>(T x) { f32 y = 1.0l; return x; }" "${floating_error}")
reject_literal(generic_bound 3ul "static T unused<T>(T x) { u8 a[3ul]; return x; }"
    "${integer_suffix} 'ul'")
reject_literal(generic_range 256u8 "static T unused<T>(T x) { return 256u8; }")
reject_literal(return 128i8 "global i8 entry() { return 128i8; }")
reject_literal(negated 128i8 "global i8 entry() { return -128i8; }")
reject_literal(short 32768i16 "global i16 entry() { return -32768i16; }")
reject_literal(word 2147483648i32 "global i32 entry() { return -2147483648i32; }")
reject_literal(double_word 9223372036854775808i64
    "global i64 entry() { return -9223372036854775808i64; }")
reject_literal(unsigned 256u8 "global u8 entry() { u8 value = 256u8; return value; }")
reject_literal(brace_entry 256u8 "global u8 entry() {
    u8 values[2] = { 0, 256u8 };
    return values[1];
}")
reject_literal(hexadecimal 0x80i8 "global i8 entry() { return 0x80i8; }")
reject_literal(unsuffixed 1999999999999999999999999999999999999999
    "global i32 entry() { return (i32)1999999999999999999999999999999999999999; }")
reject_literal(unselected 128i8 "global i8 entry() { if (0u32) return 128i8; return 1i8; }")
reject_literal(layout 128i8 "global uptr entry() { return sizeof(128i8); }")
reject_literal(constant 128i8 "const i8 value = 128i8;")
reject_literal(static_assert 128i8 "$::static_assert(sizeof(128i8) == 1uptr, \"literal\");")
reject_literal(helper 128i8 "static $::meta::tokens helper(in $::meta::tokens input) {
    if (0u32) { 128i8; }
    return input;
}
global u32 entry() { return 1u32; }")
reject_literal(macro 128i8 "[[macro]] static $::meta::tokens apply(in $::meta::tokens input) {
    if (0u32) { 128i8; }
    return input;
}
global u32 entry() { return apply!(1u32); }")
reject_literal(generic_body 300u8 "static T add<T>(in T value) { return value + 300u8; }
global u8 entry() { return add<u8>(1u8); }")
reject_literal(float_suffix 0.5fl "global f32 entry() { return (f32)0.5fl; }"
    "${floating_error} 'fl', use f32")
reject_literal(integer_suffix 1uL "global u32 entry() { return 1uL; }"
    "${integer_suffix} 'uL', use a type suffix such as u32")
reject_literal(unsigned_zero 0ull "global u32 entry() { return 0ull; }"
    "${integer_suffix} 'ull', use a type suffix such as u32")
reject_literal(any_unsigned 340282366920938463463374607431768211456u
    "global u128 entry() { return 340282366920938463463374607431768211456u; }")
reject_literal(small_float 1e60f "global f32 entry() { return 1e60f; }" "floating literal is invalid")
reject_literal(long_double 1.5L "global f64 entry() { return 1.5L; }" "${floating_error}")
reject_literal(hex_float_suffix 0x1p3l "global f64 entry() { return 0x1p3l; }" "${floating_error}")
reject_literal(hex_float_digit 0x1.8f "global f64 entry() { return 0x1.8f; }" "floating literal is invalid")
reject_literal(unselected_float 2.l
    "global f64 entry() { if (0u32) return 2.l; return 1.0; }" "${floating_error}")
reject_literal(constant_float 1e3l "const f64 value = 1e3l;" "${floating_error}")
reject_literal(generic_argument 300u8 "static T same<T>(in T value) { return value; }
global u8 entry() { return same(300u8); }")
set(pointer_width "global uptr entry() { return 0x100000000uptr; }")
if(MODE STREQUAL mips OR MODE STREQUAL mipsel)
    reject_literal(pointer_width 0x100000000uptr "${pointer_width}")
else()
    check(literal_pointer_width pass "${pointer_width}")
endif()
check(exponent_sign pass [=[
#define TWO 2
$::static_assert(0x1e+TWO == 32 && 0X2E-1 == 45, "hex digits");
$::static_assert(1e+2 == 100.0 && 0x1p-1 == 0.5, "exponents");
]=])
check(literal_bounds pass [=[
global i8 low() { return -127i8 - 1i8; }
global i8 high() { return 127i8; }
global u8 top() { return 0xffu8; }
global i16 short_high() { return 32767i16; }
global i32 word_high() { return 0x7fffffffi32; }
global i128 widest() { return 170141183460469231731687303715884105727i128; }
global u128 widest_unsigned() { return 0xffffffffffffffffffffffffffffffffu128; }
global iptr pointer_high() { return 0x7fffffffiptr; }
]=])
