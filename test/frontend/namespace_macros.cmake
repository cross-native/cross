# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

file(MAKE_DIRECTORY "${OUTPUT}")
set(source "${OUTPUT}/scopes.x")
file(WRITE "${OUTPUT}/scope.inc" [=[
#define INCLUDED 9
#if defined(ITEM) && ITEM == 3
#define FROM_INCLUDE 10
#endif
]=])
file(WRITE "${source}" [=[
#define ITEM 1
#define north::TOUCH(n) ((n) + 3)
#define north::CHECK(n) TOUCH(n)
#define west::INLET 20
#define east::INLET 30
using west;
using east;
namespace north ::
leaf
{
#define ITEM 3
#include "scope.inc"
#require defined(north::leaf::ITEM) && ITEM == 3 && INCLUDED == 9 && FROM_INCLUDE == 10
#if 0
} namespace wrong {
#endif
    global i32 a = CHECK(ITEM);
    global i32 b = INLET;
}
#ifndef north::leaf::ITEM
#error namespace macro lost after scope exit
#endif
#ifdef INCLUDED
#error namespace macro escaped
#endif
namespace north {
#define leaf::ITEM 4
#define leaf::SELF leaf::SELF
#define leaf::IDENTITY(n) n
#define leaf::SAY(n) #n
#define leaf::SPELL(n) SAY(n)
    global i32 c = leaf::ITEM;
    namespace leaf {
#ifdef SELF
        const u8 spelling[] = SPELL(SELF);
#endif
        global i32 inner(void) {
            using east;
            return TOUCH(
                INLET + ITEM);
        }
#undef SELF
#ifdef SELF
#error undef missed namespace member
#endif
        global i32 d = INLET;
#undef ITEM
#require ITEM == 1
    }
}
namespace east { using north::leaf; }
namespace east {
#ifdef INCLUDED
#error reopened namespace recovered an expired import
#endif
    global i32 e = north::leaf::IDENTITY(3);
}
#require !defined(north::leaf::ITEM) && defined(north::leaf::INCLUDED)
#undef INLET
#require INLET == 30
#undef east::INLET
#require !defined(INLET)
$::static_assert(north::leaf::IDENTITY(3) == 3, "qualified macro use");
]=])
if(TEST_ARCH STREQUAL "x86_64")
    foreach(tool CPP CC)
        execute_process(COMMAND "${${tool}}" -E "${source}" -o "${OUTPUT}/${tool}.x"
            RESULT_VARIABLE status ERROR_VARIABLE err)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "${tool}: ${err}")
        endif()
    endforeach()
    file(READ "${OUTPUT}/CPP.x" cpp)
    file(READ "${OUTPUT}/CC.x" cc)
    if(NOT cpp STREQUAL cc)
        message(FATAL_ERROR "standalone and integrated preprocessing disagree")
    endif()
    foreach(text "global i32 a = ((3) + 3)" "global i32 b = 20" "global i32 c = 4"
            "return ((30 + 4) + 3)" "global i32 d = 20" "leaf::SELF")
        string(FIND "${cpp}" "${text}" found)
        if(found EQUAL -1)
            message(FATAL_ERROR "preprocessed output is missing '${text}'\n${cpp}")
        endif()
    endforeach()
endif()
set(targets_x86_64 -target=x86_64-unknown-linux-gnu)
set(targets_aarch64 -target=aarch64-unknown-linux-gnu)
set(targets_mips -mprofile=vr4300-o32)
foreach(target IN LISTS targets_${TEST_ARCH})
    string(MAKE_C_IDENTIFIER "${target}" name)
    execute_process(COMMAND "${CC}" "${target}" -S "${source}" -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${target}: ${err}")
    endif()
endforeach()
