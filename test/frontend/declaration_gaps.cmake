# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
function(check name source diagnostic)
    file(WRITE "${OUTPUT}/${name}.x" "${source}")
    execute_process(COMMAND "${CC}" -target ${TARGET} ${FLAGS} ${ARGN}
        -S "${OUTPUT}/${name}.x" -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE error)
    if(diagnostic STREQUAL "")
        if(NOT status EQUAL 0 OR NOT error STREQUAL "")
            message(FATAL_ERROR "${name}: expected clean compilation, got ${status}\n${error}")
        endif()
    elseif(NOT error MATCHES "${diagnostic}")
        message(FATAL_ERROR "${name}: missing diagnostic '${diagnostic}' (${status})\n${error}")
    endif()
    set(result "${status}" PARENT_SCOPE)
    set(diagnostics "${error}" PARENT_SCOPE)
endfunction()
check(forwards [=[
struct Sealed;
const struct Sealed seal;
global const void *seal_location() { return &seal; }
global const void *seal_constant = &seal;
i32 private_count;
static i32 private_count = 13;
global i32 private_value() { return private_count; }
global i32 shelf_value(i32 n) {
    [[section(".rodata.shelf")]] static const u16 shelf[3] = { 7, 11, 19 };
    return shelf[n];
}
]=] "")
file(READ "${OUTPUT}/forwards.s" assembly)
if(assembly MATCHES "\nseal:" OR NOT assembly MATCHES "\.rodata.shelf")
    message(FATAL_ERROR "incomplete import allocated storage or block static lost its section\n${assembly}")
endif()
check(incomplete_read [=[
struct Sealed;
const struct Sealed seal;
global void read_seal() { seal; }
]=] "value access requires a complete object type")
check(incomplete_copy [=[
struct Sealed;
const struct Sealed seal;
global void copy_seal() { const struct Sealed duplicate = seal; }
]=] "complete.*(type|record)")
check(incomplete_definition "struct Sealed; static struct Sealed seal;" "object has incomplete type")
check(double_static "static i32 counter; static i32 counter = 5;" "duplicate definition of object")
check(double_static_note "static i32 counter;\nstatic i32 counter = 5;"
    "double_static_note.x:1:[0-9]+: note: 'static' defines the object even without an initializer")
check(double_global_note "global i32 counter = 5;\nglobal i32 counter;"
    "double_global_note.x:2:[0-9]+: note: 'global' defines the object even without an initializer")
check(double_definition_note "static i32 counter = 4;\nstatic i32 counter = 5;"
    "double_definition_note.x:1:[0-9]+: note: earlier definition is here")
check(incompatible_forward "u32 counter; static i32 counter = 5;" "incompatible redeclaration of object")
check(automatic_section [=[
global void bad_section() { [[section(".data.shelf")]] i32 value = 1; }
]=] "section.*not valid on a local object")
set(alias [=[
typedef struct Capsule { u8 bytes[19]; } [[aligned(16)]] CapsuleView;
global uptr capsule_extent() { return sizeof(CapsuleView); }
]=])
check(alias_default "${alias}" "put.*after the record's tag.*\\[-Waligned-typedef-size\\]")
if(NOT result EQUAL 0)
    message(FATAL_ERROR "default alignment warning failed compilation")
endif()
check(alias_inherited "${alias}\ntypedef CapsuleView CapsuleAlias;" "\\[-Waligned-typedef-size\\]")
if(diagnostics MATCHES "typedef 'CapsuleAlias'")
    message(FATAL_ERROR "inherited alignment warned without an alignment request")
endif()
check(alias_disabled "${alias}" "" -Wno-aligned-typedef-size)
check(alias_error "${alias}" "\\[-Werror=aligned-typedef-size\\]" -Werror=aligned-typedef-size)
if(result EQUAL 0)
    message(FATAL_ERROR "alignment warning was not promoted")
endif()
check(aligned_record [=[
typedef struct Capsule [[aligned(16)]] { u8 bytes[19]; } CapsuleView;
typedef struct Exact { u8 bytes[32]; } [[aligned(16)]] ExactView;
typedef u32 [[aligned(16)]] WideWord;
]=] "")
check(local_alias [=[
global void local_view() {
    typedef struct LocalCapsule { u8 byte; } [[aligned(16)]] LocalView;
}
]=] "\\[-Waligned-typedef-size\\]")
check(function_pointer_bridge [=[
global void signal_point() {}
global void *signal_address = (void *)(uptr)signal_point;
global uptr signal_bits = (uptr)(void *)(uptr)signal_point;
global void (*signal_call)() = (void (*)())(uptr)(void *)(uptr)signal_point;
]=] "")
check(direct_pointer_kind [=[
global void signal_point() {}
global void *signal_address = (void *)signal_point;
]=] "explicit cast cannot convert between a function pointer and an object pointer")
# A qualifier without a type is an error, not a crash, at block and file scope.
function(reject_qualifier name source)
    check(${name} "${source}" "expected Cross type")
    if(NOT result EQUAL 1)
        message(FATAL_ERROR "${name}: expected exit status 1, got ${result}\n${diagnostics}")
    endif()
endfunction()
reject_qualifier(lone_volatile [=[global void lone() { volatile; }]=])
reject_qualifier(lone_const [=[global void lone() { const; }]=])
reject_qualifier(named_volatile [=[global void lone() { volatile x; }]=])
reject_qualifier(grouped_volatile [=[global void lone() { volatile(t); }]=])
reject_qualifier(file_volatile [=[volatile;]=])
reject_qualifier(file_const [=[const x;]=])
