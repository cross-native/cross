# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

file(MAKE_DIRECTORY "${OUTPUT}")
set(source "${OUTPUT}/shadow.x")
file(WRITE "${source}" [=[
i32 start(i32 n) { return n + 1; }
typedef i32 Count;
struct Packet { i32 item; };
enum Kind { Code = 3 };
namespace util { i32 step(i32 n) { return n + 2; } }
namespace stage::util { i32 step(i32 n) { return n + 3; } }
namespace stage {
    i32 start(i32 n) { return n + 4; }
    typedef u32 Count;
    struct Packet { u32 item; };
    enum Kind { Code = 5 };
    namespace inner {
        global i32 check(Count n, struct Packet packet, enum Kind kind) {
            return start(n) + util::step(kind) + ::start(n) + ::util::step(n) +
                packet.item + Code;
        }
    }
}
namespace hidden { i32 start(i32 n) { return n + 5; } }
namespace importing {
    using hidden;
    global i32 from_import(i32 n) { return start(n); }
}
i32 verify(i32 n) { return start(n); }
]=])

function(run target name status warnings)
    execute_process(COMMAND "${CC}" "${target}" ${ARGN} -S "${source}" -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE result ERROR_VARIABLE err)
    if(NOT result EQUAL status)
        message(FATAL_ERROR "${target}/${name}: unexpected exit ${result}\n${err}")
    endif()
    string(REGEX MATCHALL "\\[-W(error=)?namespace-shadow\\]" matches "${err}")
    list(LENGTH matches count)
    if(NOT count EQUAL warnings)
        message(FATAL_ERROR "${target}/${name}: expected ${warnings} namespace warnings, saw ${count}\n${err}")
    endif()
    if(warnings)
        foreach(pair "start|stage::start" "util::step|stage::util::step" "Count|stage::Count"
                "Packet|stage::Packet" "Kind|stage::Kind" "Code|stage::Code" "start|hidden::start")
            string(REPLACE "|" ";" pair "${pair}")
            list(GET pair 0 spelling)
            list(GET pair 1 selected)
            if(NOT err MATCHES "shadow\\.x:[0-9]+:[0-9]+: (warning|error): '${spelling}' resolves to '${selected}'\\. Use '::${spelling}'")
                message(FATAL_ERROR "${target}/${name}: missing located '${selected}' or rooted suggestion\n${err}")
            endif()
        endforeach()
    endif()
endfunction()

set(targets_x86_64 -target=x86_64-unknown-linux-gnu)
set(targets_aarch64 -target=aarch64-unknown-linux-gnu)
set(targets_mips -mprofile=vr4300-o32)
foreach(target IN LISTS targets_${TEST_ARCH})
    run("${target}" default 0 0)
    run("${target}" groups 0 0 -Wall -Wextra)
    run("${target}" enabled 0 7 -Wnamespace-shadow)
    file(READ "${OUTPUT}/default.s" default_assembly)
    file(READ "${OUTPUT}/enabled.s" warning_assembly)
    if(NOT default_assembly STREQUAL warning_assembly)
        message(FATAL_ERROR "${target}: warning changed assembly")
    endif()
    run("${target}" disabled 0 0 -Wnamespace-shadow -Wno-namespace-shadow)
    run("${target}" silent 0 0 -Wnamespace-shadow -w)
    run("${target}" promoted 1 7 -Werror=namespace-shadow)
    run("${target}" exempt 0 7 -Wnamespace-shadow -Werror -Wno-error=namespace-shadow)
endforeach()
