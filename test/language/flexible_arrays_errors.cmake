# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile name source)
    file(WRITE "${OUTPUT}/${name}.x" "${source}")
    execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -S -O1 -Wextra
        "${OUTPUT}/${name}.x" -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 20)
    set(status "${status}" PARENT_SCOPE)
    set(log "${out}\n${err}" PARENT_SCOPE)
endfunction()

# Each case must fail with the message on the given line.
function(reject name line expected source)
    compile("${name}" "${source}")
    if(status EQUAL 0 OR NOT log MATCHES "${name}.x:${line}:[0-9]+: error: [^\n]*${expected}")
        message(FATAL_ERROR "${name}: missing '${expected}' at line ${line}\n${log}")
    endif()
endfunction()

set(place "only the last member of a structure, after another named member, may omit its array bound")
reject(first 1 "${place}" "struct s { u8 a[]; u32 n; };\n")
reject(middle 1 "${place}" "struct s { u32 n; u8 a[]; u32 b; };\n")
reject(alone 1 "${place}" "struct s { u8 a[]; };\n")
reject(unnamed 1 "${place}" "struct s { u32 : 3; u8 a[]; };\n")
reject(union 1 "${place}" "union s { u32 n; u8 a[]; };\n")
reject(inner_bound 1 "record member cannot have variable-length or incomplete array type"
    "struct s { u32 n; u8 a[][]; };\n")
reject(same_name 1 "duplicate record member 'n'" "struct s { u32 n; u8 n[]; };\n")
reject(incomplete_element 1 "incomplete record type 'q'" "struct q; struct s { u32 n; struct q a[]; };\n")
reject(own_element 1 "record contains itself by value" "struct s { u32 n; struct s a[]; };\n")

set(header "struct s { u32 n; u32 a[]; };\n")
set(holder "a structure with a flexible array member cannot be a record member or an array element")
reject(member 2 "${holder}" "${header}struct t { struct s s; };\n")
reject(embedded 2 "${holder}" "${header}struct t { u32 b; struct s; };\n")
reject(union_member 2 "${holder}" "${header}union t { struct s s; u8 room[64]; };\n")
reject(array_member 2 "${holder}" "${header}struct t { struct s s[2]; };\n")
reject(flexible_element 2 "${holder}" "${header}struct t { u32 b; struct s s[]; };\n")
reject(object_array 2 "${holder}" "${header}static struct s table[3];\n")
reject(open_array 2 "${holder}" "${header}struct s table[];\n")
reject(local_array 2 "${holder}" "${header}global u32 f() { struct s t[3]; t[0].n = 1; return t[0].n; }\n")
reject(cast_array 2 "${holder}" "${header}global u32 f(in void *p) { return (*(struct s (*)[3])p)[1].n; }\n")
reject(later_definition 1 "${holder}"
    "struct s; typedef struct s many[3];\nstruct s { u32 n; u8 a[]; };\nglobal u32 f(in many *p) { return (*p)[1].n; }\n")
reject(generic_element 1 "${holder}"
    "struct list<T> { u32 n; T a[]; };\n${header}global u32 f(in struct list<struct s> *p) { return p->n; }\n")

reject(size 2 "sizeof requires a complete object type" "${header}global uptr f(in struct s *p) { return sizeof(p->a); }\n")
reject(positional 2 "excess entry in aggregate initializer" "${header}static struct s x = { 3, { 1, 2 } };\n")
set(elements "an initializer cannot give elements to the flexible array member 'a'")
reject(designated 2 "${elements}" "${header}static struct s x = { .n = 3, .a = { 1, 2 } };\n")
reject(designated_element 2 "${elements}" "${header}global u32 f() { struct s x = { .n = 3, .a[2] = 1 }; return x.n; }\n")
reject(assigned 2 "an array cannot be assigned or updated as a whole"
    "${header}global void f(in struct s *p, in struct s *q) { p->a = q->a; }\n")
reject(const_element 2 "cannot write a const subobject" "${header}global void f(in const struct s *p) { p->a[1] = 2; }\n")
reject(evaluated_outside 5 "meta pointer read is outside its view" "${header}
static u32 past() {
    struct s h = { 1 };
    return h.a[0];
}
\$::static_assert(\$::eval(past()) == 0, \"no such element\");\n")

# The member needs no value, also in an exhaustive structure.
compile(initialized "struct s [[exhaustive]] { u32 n; u32 a[]; };
static struct s one = { 3 };
global u32 f() { struct s two = { .n = 4 }; return one.n + two.n; }\n")
if(NOT status EQUAL 0 OR log MATCHES "warning")
    message(FATAL_ERROR "initialized: expected silence\n${log}")
endif()
