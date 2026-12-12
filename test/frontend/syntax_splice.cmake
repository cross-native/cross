# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} is required")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(accept_splice case source)
    set(input "${OUTPUT}/${case}.x")
    file(WRITE "${input}" "${source}")
    execute_process(COMMAND "${CC}" -S "${input}" -o "${OUTPUT}/${case}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${case} failed\n${out}\n${err}")
    endif()
endfunction()
function(reject_splice case expected source)
    # An error in generated code is anchored to the case by a note.
    set(anchor "(error|note):")
    if(ARGC GREATER 3)
        set(anchor "${ARGV3}:")
    endif()
    set(input "${OUTPUT}/${case}.x")
    file(WRITE "${input}" "${source}")
    execute_process(COMMAND "${CC}" -S "${input}" -o "${OUTPUT}/${case}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 1 OR NOT err MATCHES "${expected}" OR
       NOT err MATCHES ":[0-9]+:[0-9]+: error:" OR
       NOT err MATCHES "${case}.x:[0-9]+:[0-9]+: ${anchor}")
        message(FATAL_ERROR "${case} was not diagnosed correctly\n${out}\n${err}")
    endif()
endfunction()

reject_splice(unary_cast_address "address-of requires an object or function lvalue" [=[
    global void entry() { u32 value = 1u32; u32 *invalid = &(u32)value; }
]=])
reject_splice(unary_cast_dereference "dereference requires a pointer operand" [=[
    global void entry() { u32 value = 1u32; *(u32)value; }
]=])

reject_splice(operator_expression_parse "could not recognize complete bounded input" [=[
    [[syntax_expander]] static $::meta::tokens expand(in $::meta::syntax_match input) {
        $::meta::syntax assignment = $::meta::parse("expr", $::quote { value = 1u32 }, $::syntax::context(input));
        $::meta::syntax operation = $::meta::child(assignment, 1uptr);
        $::meta::syntax invalid = $::meta::parse("expr", $::quote { $::unquote(operation) }, $::syntax::context(input));
        return $::quote { 7u32 };
    }
    syntax Check : expression { prefix "check"; match body:paren; expand expand; }
    syntax Check;
    global u32 entry() { return check (); }
]=])
reject_splice(operator_expression_replace "structured splice requires one category-compatible child" [=[
    [[syntax_expander]] static $::meta::tokens expand(in $::meta::syntax_match input) {
        $::meta::syntax assignment = $::meta::parse("expr", $::quote { value = 1u32 }, $::syntax::context(input));
        $::meta::syntax operation = $::meta::child(assignment, 1uptr);
        $::meta::syntax wrapper = $::meta::parse("expr", $::quote { $::unquote(assignment) }, $::syntax::context(input));
        while (!$::meta::is_production(wrapper, "primary_expression")) wrapper = $::meta::child(wrapper, 0uptr);
        $::meta::syntax invalid = $::meta::replace_child(wrapper, 0uptr, operation);
        return $::quote { 7u32 };
    }
    syntax Check : expression { prefix "check"; match body:paren; expand expand; }
    syntax Check;
    global u32 entry() { return check (); }
]=])

file(READ "${CMAKE_CURRENT_LIST_DIR}/tag_lookup.x" tag_lookup_source)
file(READ "${CMAKE_CURRENT_LIST_DIR}/local_tag_scope.x" local_tag_scope_source)
accept_splice(local_tag_scope_core "${local_tag_scope_source}")
accept_splice(local_tag_scope_syntax "syntax Enabled : rule { match \"unused\"; }\n${local_tag_scope_source}")
file(READ "${CMAKE_CURRENT_LIST_DIR}/local_tag_generic.x" local_tag_generic_source)
accept_splice(local_tag_generic_core "${local_tag_generic_source}")
accept_splice(local_tag_generic_syntax "syntax Enabled : rule { match \"unused\"; }\n${local_tag_generic_source}")
reject_splice(anonymous_missing_record_body "anonymous record requires a definition" "typedef struct *Alias;")
reject_splice(anonymous_missing_enum_body "anonymous enumeration requires a definition" "typedef enum [[underlying(u16)]] Alias;")
reject_splice(anonymous_record_distinct "conflicting|incompatible|different|deduc" [=[
    static u32 pair<T>(in T left, in T right) { return 7u32; }
    global u32 entry() {
        struct { u32 value; } first = {1u32};
        struct { u32 value; } second = {2u32};
        return pair(&first, &second);
    }
]=])
reject_splice(anonymous_enum_distinct "conflicting|incompatible|different|deduc" [=[
    static u32 pair<T>(in T left, in T right) { return 7u32; }
    global u32 entry() {
        enum [[underlying(u16)]] { A = 1u16 };
        enum [[underlying(u16)]] { B = 2u16 };
        return pair(A, B);
    }
]=])
reject_splice(anonymous_enum_local_scope "unknown|unresolved" [=[
    static u32 first() { enum { Value = 7 }; return (u32)Value; }
    $::static_assert((u32)Value == 7u32, "outside local scope");
]=])
reject_splice(anonymous_enum_duplicate "local enumerator 'Value' conflicts" [=[
    global u32 entry() { enum { Value = 1 }; enum { Value = 2 }; return (u32)Value; }
]=])
reject_splice(anonymous_enum_splice_collision "spliced local value 'Value' was declared more than once" [=[
    [[syntax_expander]] static $::meta::tokens collide(in $::meta::syntax_match input) {
        $::meta::tokens name = $::meta::call_site($::meta::parse("Value"));
        return $::quote { { u32 $::unquote(name) = 0u32; $::unquote($::syntax::node(input, "body")) } };
    }
    syntax Collide : statement { prefix "collide"; match body:stmt; expand collide; }
    global u32 entry() { syntax Collide; collide enum { Value = 1 }; return 0u32; }
]=] "note")
reject_splice(local_tag_generic_invalid_member "record member has an incomplete or non-object type" [=[
    static u32 broken<T>() { struct Local { T value; }; return 1u32; }
    global u32 entry() { return broken<void>(); }
]=])
reject_splice(local_tag_generic_enum_overflow "not representable" [=[
    static u32 broken<u32 N>() { enum Local [[underlying(u16)]] { A = N }; return (u32)A; }
    global u32 entry() { return broken<65536u32>(); }
]=])
reject_splice(member_bound_zero "fixed array bound must be a positive integer" [=[
    static uptr bad<u32 N>() { struct Local { u8 data[N]; }; return sizeof(struct Local); }
    global uptr entry() { return bad<0u32>(); }
]=])
reject_splice(member_bound_negative "fixed array bound must be a positive integer" [=[
    static uptr bad<i32 N>() { struct Local { u8 data[N]; }; return sizeof(struct Local); }
    global uptr entry() { return bad<(-1)>(); }
]=])
reject_splice(member_bound_overflow "fixed array bound must be a positive integer" [=[
    static uptr bad<u64 N>() { struct Local { u8 data[N]; }; return sizeof(struct Local); }
    global uptr entry() { return bad<4294967296u64>(); }
]=])
# The required bound is now checked before final record layout; its cyclic
# sizeof has no complete fixed-size type at that point.
reject_splice(member_bound_cycle "sizeof requires a complete object type with fixed size" [=[
    struct Local { u8 data[sizeof(struct Local)]; };
]=])
reject_splice(member_bound_runtime "runtime local or parameter is not a translation-time value" [=[
    global uptr bad(in u32 count) { struct Local { u8 data[count]; }; return sizeof(struct Local); }
]=])
reject_splice(member_bound_bad_address_space "address space 999 is not registered" [=[
    struct Local { u8 data[sizeof([[address_space(999)]] u8 *)]; };
]=])
accept_splice(member_required_bounds [=[
    struct Other { u16 value; };
    static uptr width() { return sizeof(struct Unknown *) + sizeof(struct Other); }
    struct Cell { u8 data[width()]; };
    struct Matrix { u8 data[sizeof(struct Other)]; };
    $::static_assert(sizeof(struct Cell) == sizeof(uptr) + 2uptr, "required pointer-sized bound");
    $::static_assert(sizeof(struct Matrix) == 2uptr, "required record-sized bound");
]=])
accept_splice(early_record_layout [=[
    static u32 width<u32 N>() {
        struct Local { u32 value; } object = {N};
        enum Size [[underlying(uptr)]] { Bytes = sizeof(struct Local) };
        return object.value + (u32)Bytes;
    }
    enum First [[underlying(u32)]] { Count = width<0u32>() };
    struct Cell [[aligned(width<4u32>())]] {
        u8 values[(u32)Count];
        u32 bits : width<0u32>();
    };
    struct Matrix { [[aligned($::alignof(struct Cell))]] u8 data[sizeof(struct Cell)]; };
    enum Second [[underlying(uptr)]] { Bytes = sizeof(struct Matrix), Next };
    $::static_assert((uptr)Bytes == 8uptr && (uptr)Next == 9uptr, "early layout chain");
    $::static_assert($::alignof(struct Matrix) == 8uptr, "member layout dependency");
]=])
accept_splice(record_attribute_capture [=[
    [[syntax_expander]] static $::meta::tokens copy(in $::meta::syntax_match input) {
        return $::quote { $::unquote($::syntax::node(input, "body")) };
    }
    syntax Copy : item { prefix "copy"; match body:declaration; expand copy; }
    syntax Copy;
    copy struct Record [[packed, aligned(8)]] { u8 first; u32 second; };
    $::static_assert(sizeof(struct Record) == 8uptr, "attributed captured record");
]=])
accept_splice(discard_record_attribute [=[
    [[syntax_expander]] static $::meta::tokens drop(in $::meta::syntax_match input) {
        return $::quote { ; };
    }
    syntax Drop : statement { prefix "drop"; match body:stmt; expand drop; }
    global u32 entry() {
        syntax Drop;
        drop struct Invalid [[aligned(3)]] { u32 value; };
        return 7u32;
    }
]=])
reject_splice(surviving_record_attribute "positive power-of-two integer constant" [=[
    [[syntax_expander]] static $::meta::tokens copy(in $::meta::syntax_match input) {
        return $::quote { $::unquote($::syntax::node(input, "body")) };
    }
    syntax Copy : statement { prefix "copy"; match body:stmt; expand copy; }
    global u32 entry() {
        syntax Copy;
        copy struct Invalid [[aligned(3)]] { u32 value; };
        return 7u32;
    }
]=] "note")
reject_splice(early_layout_cycle "required constant expression|cyclic|cycle" [=[
    struct Local { u8 data[sizeof(struct Local)]; };
    enum Size [[underlying(uptr)]] { Bytes = sizeof(struct Local) };
]=])
reject_splice(early_alignment_cycle "required constant expression|cyclic|cycle" [=[
    struct Local;
    struct Local [[aligned(sizeof(struct Local))]] { u8 value; };
    enum Size [[underlying(uptr)]] { Bytes = sizeof(struct Local) };
]=])
reject_splice(early_layout_invalid_alignment "sizeof requires a complete object type with fixed size" [=[
    static uptr bad<u32 N>() {
        struct Local [[aligned(N)]] { u8 value; };
        enum Size [[underlying(uptr)]] { Bytes = sizeof(struct Local) };
        return (uptr)Bytes;
    }
    global uptr entry() { return bad<3u32>(); }
]=])
reject_splice(early_layout_later_enum "'Count' has no value in this syntax context" [=[
    static u32 next();
    struct Local { u8 data[next()]; };
    enum Size [[underlying(uptr)]] { Bytes = sizeof(struct Local) };
    enum Later [[underlying(u32)]] { Count = 4u32 };
    static u32 next() { return (u32)Count; }
]=])
reject_splice(early_layout_bad_address_space "address space 999 is not registered" [=[
    struct Local { u8 data[sizeof([[address_space(999)]] u8 *)]; };
    enum Size [[underlying(uptr)]] { Bytes = sizeof(struct Local) };
]=])
reject_splice(local_enum_not_visible "unknown|unresolved"
    "static u32 first() { enum E { Value }; return (u32)Value; } $::static_assert((u32)Value == 0u32, \"scope\");")
reject_splice(local_enum_duplicate_value "local enumerator 'Value' conflicts"
    "global u32 entry() { enum E { Value }; enum F { Value }; return 0u32; }")
reject_splice(local_tag_kind_conflict "previously declared as a record"
    "global u32 entry() { struct Tag { u16 value; }; enum Tag { Value }; return 0u32; }")
reject_splice(local_tag_outer_kind_shadow "previously declared as a record"
    "enum Tag { Value }; global u32 entry() { struct Tag { u16 value; }; enum Tag wrong; return 0u32; }")
reject_splice(local_tag_duplicate_definition "duplicate definition of record 'Tag'"
    "global u32 entry() { struct Tag { u16 value; }; struct Tag { u32 value; }; return 0u32; }")
reject_splice(projected_tag_wrong_kind "previously declared with the other record kind" [=[
    [[syntax_expander]] static $::meta::tokens wrong(in $::meta::syntax_match input) {
        $::meta::tokens name = $::meta::at($::meta::tokens($::syntax::node(input, "value")), 1uptr);
        return $::quote { { struct $::unquote(name) *pointer; } };
    }
    syntax Wrong : statement { prefix "wrong"; match value:type ";"; expand wrong; }
    global u32 entry() { union Tag { u16 value; }; syntax Wrong; wrong union Tag; return 0u32; }
]=])
accept_splice(enum_tag_visible_in_initializer [=[
    enum Tag [[underlying(u16)]] { Value = (enum Tag)7u16 };
    $::static_assert((u16)Value == 7u16, "enum tag visible in its definition");
]=])
foreach(kind struct enum)
    if(kind STREQUAL struct)
        set(tag_attributes "")
        set(tag_members "u16 value;")
        set(tag_size 2)
    else()
        set(tag_attributes "[[underlying(u16)]]")
        set(tag_members "Value = 7u16")
        set(tag_size 2)
    endif()
    accept_splice(local_${kind}_forward_to_complete "
        [[syntax_expander]] static $::meta::tokens move(in $::meta::syntax_match input) {
            $::meta::tokens tag = $::meta::call_site($::meta::parse(\"Tag\"));
            return $::quote { {
                ${kind} $::unquote(tag) ${tag_attributes} { ${tag_members} };
                $::unquote($::syntax::node(input, \"body\"))
                ${kind} $::unquote(tag) object;
                if (sizeof(object) != ${tag_size}uptr) return 0u32;
            } };
        }
        syntax Move : statement { prefix \"move\"; match body:stmt; expand move; }
        static u32 run() { syntax Move; move ${kind} Tag ${tag_attributes}; return 1u32; }
        $::static_assert(run() == 1u32, \"forward splice into complete destination\");")
endforeach()
accept_splice(tag_lookup_macro_only "${tag_lookup_source}")
accept_splice(tag_lookup_syntax_enabled
    "syntax Enabled : rule { match \"unused\"; }\n${tag_lookup_source}")
foreach(kind struct union)
    reject_splice(tag_${kind}_skips_nearer_enum "previously declared as an enumeration"
        "${kind} Tag { u32 value; }; namespace N { enum Tag { Value }; ${kind} Tag *wrong; }")
    reject_splice(tag_enum_skips_nearer_${kind} "previously declared as a record"
        "enum Tag { Value }; namespace N { ${kind} Tag { u32 value; }; enum Tag wrong; }")
    reject_splice(tag_enum_redefines_${kind} "previously declared as a record"
        "${kind} Tag; enum Tag { Value };")
    reject_splice(tag_${kind}_redefines_enum "previously declared as an enumeration"
        "enum Tag { Value }; ${kind} Tag { u32 value; };")
    reject_splice(tag_inline_enum_redefines_${kind} "previously declared as a record"
        "${kind} Tag; enum Tag { Value } object;")
    reject_splice(tag_inline_${kind}_redefines_enum "previously declared as an enumeration"
        "enum Tag { Value }; ${kind} Tag { u32 value; } object;")
    reject_splice(tag_imported_${kind}_skips_enum "previously declared as an enumeration"
        "namespace First { enum Tag { Value }; } namespace Second { ${kind} Tag { u32 value; }; }
         using First; using Second; ${kind} Tag *wrong;")
    reject_splice(tag_imported_enum_skips_${kind} "previously declared as a record"
        "namespace First { ${kind} Tag { u32 value; }; } namespace Second { enum Tag { Value }; }
         using First; using Second; enum Tag wrong;")
endforeach()

foreach(category stmt type declaration external)
    set(owner statement)
    set(scope "{")
    set(record_body "struct Tag { u16 value; } moved;")
    set(enum_body "enum Tag [[underlying(u16)]] { Later } moved;")
    set(capture "body:${category}")
    set(tail "")
    if(category STREQUAL type)
        set(record_body "struct Tag { u16 value; }")
        set(enum_body "enum Tag [[underlying(u16)]] { Later }")
        set(capture "\"(\" body:type \")\"")
        set(record_body "(${record_body})")
        set(enum_body "(${enum_body})")
        set(tail "moved;")
    elseif(category STREQUAL external)
        set(owner item)
        set(scope "namespace Destination {")
        set(capture "body:declaration")
    endif()
    foreach(destination record enumeration)
        if(destination STREQUAL record)
            set(prior "struct $::unquote(tag) { u32 value; };")
            set(body "${enum_body}")
            set(expected "spliced enumeration '.*Tag' conflicts with a destination record")
        else()
            set(prior "enum $::unquote(tag) { Earlier };")
            set(body "${record_body}")
            set(expected "spliced record tag '.*Tag' conflicts with a destination enumeration")
        endif()
        # Exercise the declaration-with-object form here; tag-only declarations
        # are covered independently by the local scope/splice fixtures.
        if(NOT category STREQUAL external)
            string(REGEX REPLACE ";$" " prior;" prior "${prior}")
        endif()
        set(source "[[syntax_expander]] static $::meta::tokens move(in $::meta::syntax_match input) {
            $::meta::tokens tag = $::meta::call_site($::meta::parse(\"Tag\"));
            return $::quote { ${scope} ${prior} $::unquote($::syntax::node(input, \"body\")) ${tail} } };
        }
        syntax Move : ${owner} { prefix \"move\"; match ${capture}; expand move; }")
        if(category STREQUAL external)
            string(APPEND source " syntax Move; move ${body}")
        else()
            string(APPEND source " global u32 entry() { syntax Move; move ${body} return 0u32; }")
        endif()
        reject_splice(tag_transfer_${category}_${destination} "${expected}" "${source}")
    endforeach()
endforeach()

reject_splice(leading_type_attribute_unknown_space "address space 17 is not registered"
    "[[syntax_expander]] static $::meta::tokens declare(in $::meta::syntax_match input) { return $::quote { $::unquote($::syntax::node(input, \"body\")) value; }; } syntax Value : statement { prefix \"value\"; match \"(\" body:type \")\"; expand declare; } global u32 entry() { syntax Value; value ([[address_space(17)]] u32 *) return 0u32; }\n"
    note)

set(parameter_list_macros [=[
[[macro]] static $::meta::tokens parameters(in $::meta::tokens input) { return input; }
[[macro]] static $::meta::tokens nested_parameters(in $::meta::tokens input) {
    return $::quote { parameters!($::unquote(input)) };
}
]=])
foreach(mode macro_only syntax_enabled)
    set(parameter_prefix "${parameter_list_macros}")
    if(mode STREQUAL "syntax_enabled")
        string(APPEND parameter_prefix "syntax ParserEnabled : rule { match \"not_used\"; }\n")
    endif()
    accept_splice(parameter_empty_${mode} "${parameter_prefix}
static u32 empty(parameters!()) { return 1u32; }
static u32 nested(nested_parameters!()) { return empty(); }
typedef u32 (*Callback)(parameters!());
static u32 call(in Callback function) { return function(); }
global u32 entry() { return call(&nested); }")
    accept_splice(parameter_void_${mode} "${parameter_prefix}
static u32 empty(parameters!(void)) { return 1u32; }
static u32 trailing(void parameters!()) { return empty(); }
typedef u32 (*Callback)(nested_parameters!(void));
static u32 call(in Callback function) { return function(); }
global u32 entry() { return call(&trailing); }")
    accept_splice(parameter_variadic_${mode} "${parameter_prefix}
global u32 first(parameters!(in u32 value, ...));
global u32 second(in u32 value, parameters!(...) parameters!());
typedef u32 (*Callback)(nested_parameters!(in u32 value, ...));
global u32 call(in Callback function) { return function(2u32, 3u32); }")
    accept_splice(parameter_void_pointer_${mode} "${parameter_prefix}
static void *first(void parameters!(*value)) { return value; }
static void *second(parameters!(void) parameters!(*value)) { return value; }
global void *entry(in void *value) { return first(second(value)); }")
    accept_splice(parameter_empty_prefix_${mode} "${parameter_prefix}
static u32 first(parameters!() in u32 value) { return value; }
static u32 second(in u32 a, parameters!() in u32 b) { return a + b; }
global u32 entry() { return first(second(2u32, 3u32)); }")
    reject_splice(parameter_trailing_comma_${mode} "expected Cross type" "${parameter_prefix}
global u32 function(in u32 value, parameters!());")
    accept_splice(parameter_unnamed_variadic_${mode} "${parameter_prefix}
global u32 function(parameters!(...));
typedef u32 (*Callback)(nested_parameters!(...));
global u32 call(in Callback callback) { return function() + callback(3u8); }")
    accept_splice(token_macro_statements_${mode} "${parameter_prefix}
global u32 entry() {
    u32 value = 1u32;
    parameters!(value += 2u32; value += 3u32;)
    parameters!()
    return value;
}")
    accept_splice(token_macro_precedence_${mode} "${parameter_prefix}
static u32 precedence() { return parameters!(1u32 + 2u32) * 3u32; }
$::static_assert(precedence() == 7u32, \"token macro was implicitly grouped\");
static u32 operators() { return 1u32 parameters!(+) 2u32 parameters!(*) 3u32; }
$::static_assert(operators() == 7u32, \"operator fragments were not spliced\");")
    accept_splice(token_macro_type_parts_${mode} "${parameter_prefix}
static u32 value = 3u32;
parameters!(global u32 *) pointer = &value, scalar = 4u32;
$::static_assert(sizeof(scalar) == sizeof(u32), \"token type macro was treated as an alias\");
static parameters!(const) u32 qualifier = 5u32;
global u32 entry() { return *pointer + scalar + qualifier; }")
    accept_splice(token_macro_type_lookahead_${mode} "${parameter_prefix}
static T identity<T>(in T value) { return value; }
global u32 entry() {
    return (parameters!(u32))4u16 + sizeof(parameters!(u16)) + identity<parameters!(u32)>(5u32);
}")
    accept_splice(token_macro_lists_${mode} "${parameter_prefix}
static u32 sum(in u32 a, in u32 b) { return a + b; }
static u32 lists() {
    u32 array[] = { parameters!(2u32, 3u32) };
    return sum(parameters!(array[0], array[1]));
}
$::static_assert(lists() == 5u32, \"token list fragments did not compose\");")
    accept_splice(token_macro_header_attribute_${mode} "${parameter_prefix}
static T identity<T>(in T value) parameters!([[noinline]]) { return value; }
global u32 entry() { return identity(5u32); }")
    accept_splice(token_macro_nested_header_attribute_${mode} "${parameter_prefix}
static T first<T>(in T value) [[parameters!(noinline)]] { return value; }
static T second<parameters!(T)>(in T value) [[parameters!(noinline)]] { return value; }
static T third<parameters!(T)>(in T value) { return value; }
static U fourth<parameters!(T, U)>(in T a, in U b) { return b; }
global u32 entry() { return first(second(third(fourth(1u16, 5u32)))); }")
    accept_splice(token_macro_qualified_type_${mode} "${parameter_prefix}
namespace names { typedef u32 Value; global u32 amount = 5u32; }
global u32 entry() {
    names parameters!(::Value) value = 3u32;
    names parameters!() parameters!(::Value) second = 4u32;
    return value + second + (names parameters!(::Value))2u16 + sizeof(names parameters!(::Value));
}")
    accept_splice(token_macro_composed_qualified_invocation_${mode} "${parameter_prefix}
namespace fragments {
    [[macro]] static $::meta::tokens type(in $::meta::tokens input) { return $::quote { u32 }; }
    [[macro]] static $::meta::tokens value(in $::meta::tokens input) { return $::quote { 7u32 }; }
}
static fragments parameters!(::type)!() header_type() { return 3u32; }
static u32 composed() {
    fragments parameters!(::type)!() result = fragments parameters!(::value)!();
    return result;
}
$::static_assert(composed() == 7u32 && header_type() == 3u32, \"assembled invocation was classified too early\");")
    accept_splice(token_macro_private_generic_${mode} "${parameter_prefix}
[[macro]] static $::meta::tokens make(in $::meta::tokens input) {
    $::meta::tokens type = $::meta::gensym(\"Type\");
    return $::quote {
        static $::unquote(type) $::unquote(input)<$::unquote(type)>(in $::unquote(type) value) {
            return value;
        }
    };
}
make!(identity)
$::static_assert(identity(7u32) == 7u32, \"private generic identity was lost in lookahead\");")
    accept_splice(token_macro_owner_first_${mode} "${parameter_prefix}
[[macro]] static $::meta::tokens discard(in $::meta::tokens input) { return $::quote {}; }
discard! { [[macro]] invalid declaration; unknown!{ not Cross } }
global u32 entry() { return 1u32; }")
    reject_splice(token_macro_cycle_${mode} "expansion depth exceeded"
        "${parameter_prefix}
[[macro]] static $::meta::tokens recur(in $::meta::tokens input) { return $::quote { recur!() }; }
global u32 entry() { return recur!(); }")
    reject_splice(token_macro_registration_${mode} "cannot introduce syntax registration"
        "${parameter_prefix}
parameters!([[macro]] static $::meta::tokens introduced(in $::meta::tokens input) { return input; })")
endforeach()

set(failing_header_macro [=[
[[macro]] static $::meta::tokens bad(in $::meta::tokens input) {
    u32 value = 1u32 / 0u32;
    return input;
}
]=])
foreach(mode macro_only syntax_enabled)
    foreach(position result attribute angle qualified)
        set(source "${failing_header_macro}")
        if(mode STREQUAL syntax_enabled)
            string(APPEND source "syntax Unused : rule { match \"unused\"; }\n")
        endif()
        if(position STREQUAL result)
            string(APPEND source "static bad!(unknown!{ discarded }) broken() { return 0u32; }\n")
        elseif(position STREQUAL attribute)
            string(APPEND source "static u32 broken() [[section(bad!(unknown!{ discarded }))]] { return 0u32; }\n")
        elseif(position STREQUAL angle)
            string(APPEND source "static u32 broken<bad!(unknown!{ discarded })>() { return 0u32; }\n")
        else()
            string(APPEND source "namespace names { typedef u32 Value; }\nnames bad!(unknown!{ discarded }) broken;\n")
        endif()
        string(APPEND source
            "[[macro]] static $::meta::tokens later(in $::meta::tokens input) { return input; }\n"
            "later!{ static u32 valid() { return 1u32; } }\n")
        set(input "${OUTPUT}/failed-header-${mode}-${position}.x")
        file(WRITE "${input}" "${source}")
        execute_process(COMMAND "${CC}" -S "${input}"
            -o "${OUTPUT}/failed-header-${mode}-${position}.s"
            RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 10)
        string(REGEX MATCHALL "error: division by zero during translation-time evaluation" failures "${err}")
        list(LENGTH failures failure_count)
        if(NOT status EQUAL 1 OR NOT failure_count EQUAL 1 OR
           err MATCHES "procedural macro is not visible" OR
           NOT err MATCHES "(failed-header-${mode}-${position}.x|<expansion of '[^']+'>):[0-9]+:[0-9]+: error:")
            message(FATAL_ERROR "${mode}/${position}: failed header macro retried or lost recovery\n${out}\n${err}")
        endif()
    endforeach()
endforeach()

accept_splice(header_attribute_owner_first "${parameter_list_macros}
[[syntax_expander]] static $::meta::tokens alignment(in $::meta::syntax_match input) {
    return $::quote { 16u32 };
}
syntax Alignment : expression { prefix \"alignment\"; match body:paren; expand alignment; }
syntax Alignment;
static T identity<parameters!(T)>(in T value)
    [[aligned(alignment(unknown!{ discarded input }))]] { return value; }
global u32 entry() { return identity(7u32); }")

set(raw_header_prefix [=[
[[syntax_expander]] static $::meta::tokens discard_raw(in $::meta::syntax_match input) {
    return $::quote {};
}
[[syntax_expander]] static $::meta::tokens copy_raw(in $::meta::syntax_match input) {
    return $::syntax::capture(input, "body");
}
syntax DiscardRaw : item { prefix "discard_raw"; match body:function_raw; expand discard_raw; }
syntax CopyRaw : item { prefix "copy_raw"; match body:function_raw; expand copy_raw; }
syntax DiscardRaw, CopyRaw;
]=])
accept_splice(raw_header_discard_parameters "${raw_header_prefix}
discard_raw static u32 discarded(unknown!(in u32 value)) { not core syntax; }
discard_raw static T generic<T>(unknown!()) { unknown!{unbalanced semantics}; }
discard_raw static u32 (*callback(in u32 seed))(unknown!()) { not core syntax; }")
accept_splice(raw_header_copy_parameters "${parameter_list_macros}${raw_header_prefix}
copy_raw static u32 copied(parameters!(in u32 value)) { return value + 1u32; }
copy_raw static u32 empty(parameters!()) { return copied(4u32); }
$::static_assert(empty() == 5u32, \"raw header was not expanded after its owner\");")
reject_splice(raw_header_pointer_object "syntax-match error for active prefix"
    "${raw_header_prefix}
discard_raw static u32 (*object)(unknown!()) { not a function; }")
reject_splice(raw_header_opaque_declarator "syntax-match error for active prefix"
    "${raw_header_prefix}
discard_raw static u32 unknown!(declarator) { cannot prove a function; }")

set(declaration_expander [=[
[[syntax_expander]] static $::meta::tokens copy_decl(in $::meta::syntax_match input) {
    return $::quote { $::unquote($::syntax::node(input, "body")) };
}
]=])
set(header_expander [=[
[[syntax_expander]] static $::meta::tokens compose_header(in $::meta::syntax_match input) {
    return $::quote {
        [[noinline]] $::unquote($::syntax::node(input, "header")) [[aligned(16)]]
        $::unquote($::syntax::capture(input, "body"))
    };
}
syntax ComposeHeader : item {
    prefix "compose_header"; match header:function_header body:block; expand compose_header;
}
syntax ComposeHeader;
]=])
accept_splice(function_header_body "${header_expander}
compose_header static u32 composed(in u32 value) { return value + 1u32; }
global u32 entry() { return composed(4u32); }")
accept_splice(function_header_generic_body "${header_expander}
compose_header static T composed<T>(in T value) { T copy = value; return copy; }
global u32 entry() { return composed(4u32); }")
reject_splice(function_header_attribute_conflict "a function cannot be both always_inline and noinline"
    "${header_expander}
compose_header [[always_inline]] static u32 composed(in u32 value) { return value; }
global u32 entry() { return composed(4u32); }" note)
accept_splice(function_header_prototype [=[
[[syntax_expander]] static $::meta::tokens declare(in $::meta::syntax_match input) {
    return $::quote { $::unquote($::syntax::node(input, "header")) [[noinline]]; };
}
syntax Declare : item { prefix "declare"; match header:function_header ";"; expand declare; }
syntax Declare;
declare global u32 composed(in u32 value);
global u32 composed(in u32 value) { return value; }
]=])
set(attribute_expander [=[
[[syntax_expander]] static $::meta::tokens decorate(in $::meta::syntax_match input) {
    return $::quote {
        $::unquote($::syntax::capture(input, "attrs"))
        $::unquote($::syntax::node(input, "header"))
        $::unquote($::syntax::capture(input, "body"))
    };
}
syntax Decorate : item {
    prefix "decorate"; match attrs:tokens_until(";") ";" header:function_header body:block;
    expand decorate;
}
syntax Decorate;
]=])
accept_splice(function_header_generic_attribute "${attribute_expander}
decorate [[noinline, aligned(sizeof(T))]]; static T composed<T>(in T value) { return value; }
global u32 entry() { return composed(4u32); }")
accept_splice(function_header_value_generic_attribute "${attribute_expander}
decorate [[noinline, aligned(N)]]; static u32 composed<u32 N>(in u32 value) { return value; }
global u32 entry() { return composed<16u32>(4u32); }")
reject_splice(function_header_unknown_attribute "unknown attribute" "${attribute_expander}
decorate [[not_a_cross_attribute]]; static u32 composed() { return 1u32; }" note)
reject_splice(function_header_registration_attribute "expansion output cannot introduce syntax registration"
    "${attribute_expander}
decorate [[macro]]; static u32 composed() { return 1u32; }")
accept_splice(function_header_repeated_decoration [=[
[[syntax_expander]] static $::meta::tokens wrap(in $::meta::syntax_match input) {
    $::meta::syntax header = $::syntax::node(input, "header");
    for (uptr at = 0uptr; at < 4uptr; ++at) {
        header = $::meta::parse("function_header", $::quote {
            [[noinline]] $::unquote(header) [[aligned(16)]]
        }, $::syntax::context(input));
        if ($::meta::child_count(header) != 3uptr ||
            !$::meta::is_production($::meta::child(header, 0uptr), "attribute_specifier") ||
            !$::meta::is_production($::meta::child(header, 1uptr), "function_header") ||
            !$::meta::is_production($::meta::child(header, 2uptr), "attribute_specifier"))
            $::syntax::error($::syntax::span(input), "decorated header lost its public shape");
    }
    $::meta::syntax original = header;
    for (uptr at = 0uptr; at < 4uptr; ++at) original = $::meta::child(original, 1uptr);
    if (!$::meta::is_production($::meta::child(original, 0uptr), "declaration_specifiers"))
        $::syntax::error($::syntax::span(input), "nested decoration flattened the input");
    return $::quote { $::unquote(header) $::unquote($::syntax::capture(input, "body")) };
}
syntax Wrap : item { prefix "wrap"; match header:function_header body:block; expand wrap; }
syntax Wrap;
wrap static u32 composed(in u32 value) { return value; }
global u32 entry() { return composed(4u32); }
]=])
set(header_reparse_expander [=[
[[syntax_expander]] static $::meta::tokens compose(in $::meta::syntax_match input) {
    $::meta::syntax header = $::syntax::node(input, "header");
    header = $::meta::parse("function_header", $::quote {
        [[noinline]] $::unquote(header) [[aligned(16)]]
    },
        $::syntax::context(input));
    $::meta::syntax definition = $::meta::parse("function_def", $::quote {
        $::unquote(header) $::unquote($::syntax::capture(input, "body"))
    }, $::syntax::context(input));
    if ($::meta::is_kind(header, "deferred")) {
        if (!$::meta::is_kind(definition, "deferred"))
            $::syntax::error($::syntax::span(input), "composed function must defer");
    } else if (!$::meta::is_production(definition, "function_definition") ||
               $::meta::child_count(definition) != 2uptr ||
               !$::meta::is_production($::meta::child(definition, 0uptr), "function_header")) {
        $::syntax::error($::syntax::span(input), "composed function lost its header root");
    }
    return $::quote { $::unquote(definition) };
}
syntax Compose : item { prefix "compose"; match header:function_header body:block; expand compose; }
syntax Compose;
]=])
accept_splice(function_header_reparse "${header_reparse_expander}
compose static T composed<T>(in T value) { T copy = value; return copy; }
global u32 entry() { return composed(4u32); }")
accept_splice(function_header_deferred_reparse "${header_reparse_expander}
[[macro]] static $::meta::tokens parameter(in $::meta::tokens name) {
    return $::quote { in u32 $::unquote(name) };
}
compose static u32 composed(parameter!(value)) { return value + 1u32; }
global u32 entry() { return composed(4u32); }")
accept_splice(function_header_discard_deferred [=[
[[syntax_expander]] static $::meta::tokens discard(in $::meta::syntax_match input) {
    $::meta::syntax header = $::meta::parse("function_header", $::quote {
        [[noinline]] $::unquote($::syntax::node(input, "header")) [[aligned(16)]]
    }, $::syntax::context(input));
    $::meta::syntax definition = $::meta::parse("function_def", $::quote {
        $::unquote(header)
        $::unquote($::syntax::capture(input, "body"))
    }, $::syntax::context(input));
    if (!$::meta::is_kind(definition, "deferred"))
        $::syntax::error($::syntax::span(input), "composed function must defer");
    return $::quote {};
}
syntax Discard : item { prefix "discard"; match header:function_header body:block; expand discard; }
syntax Discard;
discard static u32 unused(undefined_parameter!()) { NotYetTyped value; return value; }
global u32 entry() { return 1u32; }
]=])
accept_splice(function_header_prototype_reparse [=[
[[syntax_expander]] static $::meta::tokens declare(in $::meta::syntax_match input) {
    $::meta::syntax node = $::meta::parse("function_decl", $::quote {
        [[noinline]] $::unquote($::syntax::node(input, "header"));
    }, $::syntax::context(input));
    if (!$::meta::is_production(node, "declaration") ||
        $::meta::child_count(node) != 3uptr ||
        !$::meta::is_production($::meta::child(node, 0uptr), "attribute_specifier") ||
        !$::meta::is_production($::meta::child(node, 1uptr), "function_header"))
        $::syntax::error($::syntax::span(input), "prototype lost its header root");
    return $::quote { $::unquote(node) };
}
syntax Declare : item { prefix "declare"; match header:function_header ";"; expand declare; }
syntax Declare;
declare global u32 composed(in u32 value);
global u32 composed(in u32 value) { return value; }
]=])
accept_splice(function_header_namespace_hygiene [=[
[[syntax_expander]] static $::meta::tokens move(in $::meta::syntax_match input) {
    return $::quote {
        namespace Destination {
            typedef u8 Result;
            $::unquote($::syntax::node(input, "header"))
            $::unquote($::syntax::capture(input, "body"))
        }
    };
}
syntax Move : item { prefix "move"; match header:function_header body:block; expand move; }
namespace Source {
    typedef u16 Result;
    syntax Move;
    move global Result composed(in Result value) { return value; }
}
global u32 entry() {
    $::static_assert(sizeof(Source::Destination::composed(4u16)) == sizeof(u16),
        "header lookup must remain in its captured context");
    return Source::Destination::composed(4u16);
}
]=])
reject_splice(function_header_missing_tail "structured function header requires a body or ';'" [=[
[[syntax_expander]] static $::meta::tokens incomplete(in $::meta::syntax_match input) {
    return $::quote { $::unquote($::syntax::node(input, "header")) };
}
syntax Incomplete : item { prefix "incomplete"; match header:function_header ";"; expand incomplete; }
syntax Incomplete;
incomplete static u32 composed();
]=])
reject_splice(function_header_cannot_escape
    "structured function header must contain one complete direct-function header" [=[
[[macro]] static $::meta::tokens escape(in $::meta::tokens ignored) {
    return $::quote { in u32 value; u32 injected };
}
[[syntax_expander]] static $::meta::tokens compose(in $::meta::syntax_match input) {
    return $::quote { $::unquote($::syntax::node(input, "header")) { return 1u32; } };
}
syntax Compose : item { prefix "compose"; match header:function_header ";"; expand compose; }
syntax Compose;
compose static u32 function(escape!());
]=])
accept_splice(declaration_block "${declaration_expander}
syntax Copy : statement { prefix \"copy\"; match body:declaration; expand copy_decl; }
global u32 entry() { syntax Copy; copy u32 copied = 5u32; return copied; }")
accept_splice(declaration_block_storage "${declaration_expander}
syntax Copy : statement { prefix \"copy\"; match body:declaration; expand copy_decl; }
global u32 entry() { syntax Copy; copy register u32 copied = 5u32; return copied; }")
accept_splice(declaration_block_typedef "${declaration_expander}
syntax Copy : statement { prefix \"copy\"; match body:declaration; expand copy_decl; }
global u32 entry() { syntax Copy; copy typedef u16 Copied; Copied value = 5u16; return value; }")
accept_splice(declaration_external "${declaration_expander}
syntax Copy : item { prefix \"copy\"; match body:declaration; expand copy_decl; }
syntax Copy;
copy global u32 copied = 5u32;
global u32 entry() { return copied; }")
accept_splice(declaration_external_typedef "${declaration_expander}
syntax Copy : item { prefix \"copy\"; match body:declaration; expand copy_decl; }
syntax Copy;
copy typedef u16 Copied;
global Copied copied = 5u16;
global u32 entry() { return copied; }")
accept_splice(declaration_external_namespace "${declaration_expander}
syntax Copy : item { prefix \"copy\"; match body:declaration; expand copy_decl; }
syntax Copy;
namespace Destination { copy global u32 copied = 5u32; }
global u32 entry() { return Destination::copied; }")
set(reparse_declaration_expander [=[
[[syntax_expander]] static $::meta::tokens reparse_decl(in $::meta::syntax_match input) {
    $::meta::syntax body = $::syntax::node(input, "body");
    $::meta::syntax parsed = $::meta::parse("declaration",
        $::quote { $::unquote(body) }, $::syntax::context(input));
    if (!$::meta::is_production(parsed, "declaration"))
        return $::quote { invalid_declaration(); };
    return $::quote { $::unquote(parsed) };
}
]=])
accept_splice(declaration_reparse_block "${reparse_declaration_expander}
syntax Reparse : statement { prefix \"reparse\"; match body:declaration; expand reparse_decl; }
global u32 entry() { syntax Reparse; reparse register u32 copied = 5u32; return copied; }")
accept_splice(declaration_public_statement_wrapper [=[
[[syntax_expander]] static $::meta::tokens inspect_decl(in $::meta::syntax_match input) {
    $::meta::syntax body = $::syntax::node(input, "body");
    $::meta::syntax statement = $::meta::parse("stmt",
        $::quote { $::unquote(body) }, $::syntax::context(input));
    if (!$::meta::is_production(statement, "statement") ||
        !$::meta::is_production($::meta::child(statement, 0uptr), "unattributed_statement") ||
        !$::meta::is_production(
            $::meta::child($::meta::child(statement, 0uptr), 0uptr), "declaration"))
        return $::quote { invalid_declaration(); };
    return $::quote { $::unquote(statement) };
}
syntax Inspect : statement { prefix "inspect"; match body:declaration; expand inspect_decl; }
global u32 entry() { syntax Inspect; inspect u32 copied = 5u32; return copied; }
]=])
accept_splice(declaration_reparse_external "${reparse_declaration_expander}
syntax Reparse : item { prefix \"reparse\"; match body:declaration; expand reparse_decl; }
syntax Reparse;
reparse global u32 copied = 5u32;
global u32 entry() { return copied; }")
accept_splice(function_declaration_reparse [=[
[[syntax_expander]] static $::meta::tokens reparse(in $::meta::syntax_match input) {
    $::meta::syntax body = $::syntax::node(input, "body");
    $::meta::syntax parsed = $::meta::parse("function_decl",
        $::quote { $::unquote(body) }, $::syntax::context(input));
    return $::quote { $::unquote(parsed) };
}
syntax Reparse : item { prefix "reparse"; match body:function_decl; expand reparse; }
syntax Reparse;
reparse global u32 declared(in u32 value);
global u32 declared(in u32 value) { return value; }
]=])
accept_splice(function_definition_deferred_body [=[
[[macro]] static $::meta::tokens introduce(in $::meta::tokens name) {
    return $::quote { typedef u32 $::unquote(name); };
}
[[syntax_expander]] static $::meta::tokens copy(in $::meta::syntax_match input) {
    return $::quote { $::unquote($::syntax::node(input, "body")) };
}
syntax Copy : item { prefix "copy"; match body:function_def; expand copy; }
syntax Copy;
copy static u32 function(in u32 value) {
    introduce!(Local);
    Local result = value + 1u32;
    return result;
}
global u32 entry() { return function(4u32); }
]=])
reject_splice(function_declaration_reparse_object "could not recognize complete bounded input" [=[
[[syntax_expander]] static $::meta::tokens reparse(in $::meta::syntax_match input) {
    $::meta::syntax parsed = $::meta::parse("function_decl",
        $::quote { $::unquote($::syntax::node(input, "body")) }, $::syntax::context(input));
    return $::quote { $::unquote(parsed) };
}
syntax Reparse : item { prefix "reparse"; match body:declaration; expand reparse; }
syntax Reparse;
reparse global u32 object;
]=])
reject_splice(function_definition_deferred_assertion "copied generic assertion" [=[
[[macro]] static $::meta::tokens introduce(in $::meta::tokens name) {
    return $::quote { typedef u32 $::unquote(name); };
}
[[syntax_expander]] static $::meta::tokens copy(in $::meta::syntax_match input) {
    return $::quote { $::unquote($::syntax::node(input, "body")) };
}
syntax Copy : item { prefix "copy"; match body:function_def; expand copy; }
syntax Copy;
copy static u32 function<u32 N>(in u32 value) {
    introduce!(Local);
    Local result = value;
    $::static_assert(N == 1u32, "copied generic assertion");
    return result;
}
global u32 entry() { return function<2u32>(4u32); }
]=] note)
reject_splice(declaration_external_wrong_category
    "structured syntax splice requires a declaration or function-definition node at external position" [=[
[[syntax_expander]] static $::meta::tokens wrong(in $::meta::syntax_match input) {
    return $::quote { $::unquote($::syntax::node(input, "value")) };
}
syntax Wrong : item { prefix "wrong"; match value:expr ";"; expand wrong; }
syntax Wrong;
wrong 5u32;
]=])
reject_splice(declaration_external_typedef_collision
    "spliced typedef 'Clash' has a different destination type" [=[
[[syntax_expander]] static $::meta::tokens collide(in $::meta::syntax_match input) {
    return $::quote { typedef u16 Clash;
        $::unquote($::syntax::node(input, "body")) };
}
syntax Collide : item { prefix "collide"; match body:declaration; expand collide; }
syntax Collide;
collide typedef u32 Clash;
]=])
reject_splice(declaration_block_collision
    "spliced local value 'copied' was declared more than once" [=[
[[syntax_expander]] static $::meta::tokens collide(in $::meta::syntax_match input) {
    $::meta::tokens name = $::meta::call_site($::meta::parse("copied"));
    return $::quote { { u32 $::unquote(name) = 0u32;
        $::unquote($::syntax::node(input, "body")) } };
}
syntax Collide : statement { prefix "collide"; match body:declaration; expand collide; }
global u32 entry() { syntax Collide; collide u32 copied = 1u32; return 0u32; }
]=])

set(source [=[
[[syntax_expander]] static $::meta::tokens wrong(in $::meta::syntax_match input) {
    return $::quote { return $::unquote($::syntax::node(input, "body")); };
}
syntax Wrong : statement {
    prefix "wrong"; match body:stmt; expand wrong;
}
global u32 entry() {
    syntax Wrong;
    wrong return 1u32;
}
]=])
set(input "${OUTPUT}/category.x")
file(WRITE "${input}" "${source}")
execute_process(COMMAND "${CC}" -S "${input}" -o "${OUTPUT}/category.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT status EQUAL 1 OR
   NOT err MATCHES "structured syntax splice requires an expression node" OR
   NOT err MATCHES "(category.x|<expansion of '[^']+'>):[0-9]+:[0-9]+: error:")
    message(FATAL_ERROR "incompatible splice category was not diagnosed\n${out}\n${err}")
endif()

set(reverse_source [=[
[[syntax_expander]] static $::meta::tokens wrong(in $::meta::syntax_match input) {
    return $::quote { $::unquote($::syntax::node(input, "value")) };
}
syntax Wrong : statement { prefix "wrong"; match value:expr ";"; expand wrong; }
global u32 entry() { syntax Wrong; wrong 1u32; return 0u32; }
]=])
set(reverse_input "${OUTPUT}/reverse-category.x")
file(WRITE "${reverse_input}" "${reverse_source}")
execute_process(COMMAND "${CC}" -S "${reverse_input}" -o "${OUTPUT}/reverse-category.s"
    RESULT_VARIABLE reverse_status OUTPUT_VARIABLE reverse_out ERROR_VARIABLE reverse_err)
if(NOT reverse_status EQUAL 1 OR
   NOT reverse_err MATCHES "expected ';'" OR
   NOT reverse_err MATCHES "(reverse-category.x|<expansion of '[^']+'>):[0-9]+:[0-9]+: error:")
    message(FATAL_ERROR "reverse splice category was not diagnosed\n${reverse_out}\n${reverse_err}")
endif()

set(type_source [=[
[[syntax_expander]] static $::meta::tokens wrong_type(in $::meta::syntax_match input) {
    return $::quote { typedef $::unquote($::syntax::node(input, "body")) Alias; };
}
syntax WrongType : statement { prefix "wrong_type"; match body:stmt; expand wrong_type; }
global u32 entry() { syntax WrongType; wrong_type return 1u32; return 0u32; }
]=])
set(type_input "${OUTPUT}/wrong-type-category.x")
file(WRITE "${type_input}" "${type_source}")
execute_process(COMMAND "${CC}" -S "${type_input}" -o "${OUTPUT}/wrong-type-category.s"
    RESULT_VARIABLE type_status OUTPUT_VARIABLE type_out ERROR_VARIABLE type_err)
if(NOT type_status EQUAL 1 OR
   NOT type_err MATCHES "structured syntax splice requires a type node at type position" OR
   NOT type_err MATCHES "wrong-type-category.x:[0-9]+:[0-9]+:")
    message(FATAL_ERROR "wrong type splice category was not diagnosed\n${type_out}\n${type_err}")
endif()

set(type_expression_source [=[
[[syntax_expander]] static $::meta::tokens wrong_expression(in $::meta::syntax_match input) {
    return $::quote { return $::unquote($::syntax::node(input, "value")); };
}
syntax WrongExpression : statement {
    prefix "wrong_expression"; match value:type ";"; expand wrong_expression;
}
global u32 entry() { syntax WrongExpression; wrong_expression u32; return 0u32; }
]=])
set(type_expression_input "${OUTPUT}/type-at-expression.x")
file(WRITE "${type_expression_input}" "${type_expression_source}")
execute_process(COMMAND "${CC}" -S "${type_expression_input}" -o "${OUTPUT}/type-at-expression.s"
    RESULT_VARIABLE type_expression_status OUTPUT_VARIABLE type_expression_out ERROR_VARIABLE type_expression_err)
if(NOT type_expression_status EQUAL 1 OR
   NOT type_expression_err MATCHES "structured syntax splice requires an expression node at expression position" OR
   NOT type_expression_err MATCHES "type-at-expression.x:[0-9]+:[0-9]+:")
    message(FATAL_ERROR "type at expression position was not diagnosed\n${type_expression_out}\n${type_expression_err}")
endif()

set(type_tag_source [=[
[[syntax_expander]] static $::meta::tokens duplicate_type_tag(in $::meta::syntax_match input) {
    $::meta::tokens tag = $::meta::call_site($::meta::parse("TypeTag"));
    return $::quote { { struct $::unquote(tag) { u32 first; } earlier;
                       $::unquote($::syntax::node(input, "value")) later; } };
}
syntax DuplicateTypeTag : statement {
    prefix "duplicate_type_tag"; match value:type ";"; expand duplicate_type_tag;
}
global u32 entry() {
    syntax DuplicateTypeTag;
    duplicate_type_tag struct TypeTag { u32 second; };
    return 0u32;
}
]=])
set(type_tag_input "${OUTPUT}/destination-type-tag-collision.x")
file(WRITE "${type_tag_input}" "${type_tag_source}")
execute_process(COMMAND "${CC}" -S "${type_tag_input}" -o "${OUTPUT}/destination-type-tag-collision.s"
    RESULT_VARIABLE type_tag_status OUTPUT_VARIABLE type_tag_out ERROR_VARIABLE type_tag_err)
if(NOT type_tag_status EQUAL 1 OR
   NOT type_tag_err MATCHES "spliced record tag 'TypeTag' duplicates a destination definition" OR
   NOT type_tag_err MATCHES "destination-type-tag-collision.x:[0-9]+:[0-9]+:")
    message(FATAL_ERROR "type splice destination tag collision was not diagnosed\n${type_tag_out}\n${type_tag_err}")
endif()

set(collision_source [=[
[[syntax_expander]] static $::meta::tokens duplicate(in $::meta::syntax_match input) {
    $::meta::tokens name = $::meta::call_site($::meta::parse("copied"));
    $::meta::syntax body = $::syntax::node(input, "body");
    return $::quote { { u32 $::unquote(name) = 0u32; $::unquote(body) } };
}
syntax Duplicate : statement { prefix "duplicate"; match body:stmt; expand duplicate; }
global u32 entry() { syntax Duplicate; duplicate u32 copied = 1u32; return 0u32; }
]=])
set(collision_input "${OUTPUT}/destination-collision.x")
file(WRITE "${collision_input}" "${collision_source}")
execute_process(COMMAND "${CC}" -S "${collision_input}" -o "${OUTPUT}/destination-collision.s"
    RESULT_VARIABLE collision_status OUTPUT_VARIABLE collision_out ERROR_VARIABLE collision_err)
if(NOT collision_status EQUAL 1 OR
   NOT collision_err MATCHES "spliced local value 'copied' was declared more than once" OR
   NOT collision_err MATCHES "(destination-collision.x|<expansion of '[^']+'>):[0-9]+:[0-9]+: error:")
    message(FATAL_ERROR "destination collision was not diagnosed\n${collision_out}\n${collision_err}")
endif()

set(tag_source [=[
[[syntax_expander]] static $::meta::tokens duplicate_tag(in $::meta::syntax_match input) {
    $::meta::tokens tag = $::meta::call_site($::meta::parse("Tag"));
    return $::quote { { struct $::unquote(tag) { u32 first; } earlier; $::unquote($::syntax::node(input, "body")) } };
}
syntax DuplicateTag : statement { prefix "duplicate_tag"; match body:stmt; expand duplicate_tag; }
global u32 entry() { syntax DuplicateTag; duplicate_tag struct Tag { u32 second; } later; return 0u32; }
]=])
set(tag_input "${OUTPUT}/destination-tag-collision.x")
file(WRITE "${tag_input}" "${tag_source}")
execute_process(COMMAND "${CC}" -S "${tag_input}" -o "${OUTPUT}/destination-tag-collision.s"
    RESULT_VARIABLE tag_status OUTPUT_VARIABLE tag_out ERROR_VARIABLE tag_err)
if(NOT tag_status EQUAL 1 OR
   NOT tag_err MATCHES "spliced record tag 'Tag' duplicates a destination definition" OR
   NOT tag_err MATCHES "(destination-tag-collision.x|<expansion of '[^']+'>):[0-9]+:[0-9]+: error:")
    message(FATAL_ERROR "destination record collision was not diagnosed\n${tag_out}\n${tag_err}")
endif()

set(enum_source [=[
[[syntax_expander]] static $::meta::tokens duplicate_enum(in $::meta::syntax_match input) {
    $::meta::tokens tag = $::meta::call_site($::meta::parse("Tag"));
    return $::quote { { enum $::unquote(tag) [[underlying(u32)]] { earlier = 1u32 } earlier_value;
                       $::unquote($::syntax::node(input, "body")) } };
}
syntax DuplicateEnum : statement { prefix "duplicate_enum"; match body:stmt; expand duplicate_enum; }
global u32 entry() {
    syntax DuplicateEnum;
    duplicate_enum enum Tag [[underlying(u16)]] { later = 2u16 } later_value;
    return 0u32;
}
]=])
set(enum_input "${OUTPUT}/destination-enum-collision.x")
file(WRITE "${enum_input}" "${enum_source}")
execute_process(COMMAND "${CC}" -S "${enum_input}" -o "${OUTPUT}/destination-enum-collision.s"
    RESULT_VARIABLE enum_status OUTPUT_VARIABLE enum_out ERROR_VARIABLE enum_err)
if(NOT enum_status EQUAL 1 OR
   NOT enum_err MATCHES "spliced enumeration 'Tag' conflicts with the destination underlying type" OR
   NOT enum_err MATCHES "(destination-enum-collision.x|<expansion of '[^']+'>):[0-9]+:[0-9]+: error:")
    message(FATAL_ERROR "destination enum collision was not diagnosed\n${enum_out}\n${enum_err}")
endif()

set(switch_source [=[
[[syntax_expander]] static $::meta::tokens duplicate_default(in $::meta::syntax_match input) {
    return $::quote { { default: return 1u32; $::unquote($::syntax::node(input, "body")) } };
}
syntax DuplicateDefault : statement { prefix "duplicate_default"; match body:stmt; expand duplicate_default; }
global u32 entry() {
    syntax DuplicateDefault;
    switch (1u32) { duplicate_default default: return 2u32; }
    return 0u32;
}
]=])
set(switch_input "${OUTPUT}/destination-switch-collision.x")
file(WRITE "${switch_input}" "${switch_source}")
execute_process(COMMAND "${CC}" -S "${switch_input}" -o "${OUTPUT}/destination-switch-collision.s"
    RESULT_VARIABLE switch_status OUTPUT_VARIABLE switch_out ERROR_VARIABLE switch_err)
if(NOT switch_status EQUAL 1 OR
   NOT switch_err MATCHES "duplicate default label in switch" OR
   NOT switch_err MATCHES "destination-switch-collision.x:[0-9]+:[0-9]+: note: token supplied from here")
    message(FATAL_ERROR "destination switch collision was not diagnosed\n${switch_out}\n${switch_err}")
endif()
