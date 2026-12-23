# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

# Adjacent string literals form one wherever a string literal is expected.
file(MAKE_DIRECTORY "${OUTPUT}")
function(compile name source)
    file(WRITE "${OUTPUT}/${name}.x" "${source}")
    execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -O2 -S "${name}.x" -o "${name}.s"
        WORKING_DIRECTORY "${OUTPUT}" RESULT_VARIABLE status ERROR_VARIABLE errors)
    set(status "${status}" PARENT_SCOPE)
    set(errors "${errors}" PARENT_SCOPE)
endfunction()

set(function [=[ [[section(PLACE ".hot")]] global i64 take(i64 value "r" "di") -> "r" "ax" {
    register i64 kept "rb" "x" = value;
    $::static_assert(sizeof(i64) == 8, "first " "second");
    return kept;
}
]=])
set(prefix "#define PLACE \".text\"\n")
# The copy also checks the tree that expanders receive.
set(syntax [=[
[[syntax_expander]] static $::meta::tokens copy(in $::meta::syntax_match input) {
    return $::quote { $::unquote($::syntax::node(input, "body")) };
}
syntax Copy : item { prefix "copied"; match body:function_def; expand copy; }
syntax Copy;
copied ]=])
foreach(name direct copied)
    if(name STREQUAL direct)
        compile(direct "${prefix}${function}")
    else()
        compile(copied "${prefix}${syntax}${function}")
    endif()
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: ${errors}")
    endif()
    file(READ "${OUTPUT}/${name}.s" assembly)
    foreach(expected "[.]section \"[.]text[.]hot\"" "%rdi" "%rbx" "%rax")
        if(NOT assembly MATCHES "${expected}")
            message(FATAL_ERROR "${name}: missing ${expected}\n${assembly}")
        endif()
    endforeach()
endforeach()

function(reject name expected source)
    compile("${name}" "${source}")
    if(NOT status EQUAL 1 OR NOT errors MATCHES "${name}.x:${expected}")
        message(FATAL_ERROR "${name}: missing '${expected}'\n${errors}")
    endif()
endfunction()
reject(message "1:1: error: [$]::static_assert failed: first second"
    [=[$::static_assert(sizeof(i32) == 8, "first " "second");]=])
reject(location "1:32: error: invalid location string"
    [=[global i64 take(i64 value "rd" "\q") { return value; }]=])
reject(escape "1:22: error: invalid UTF-8 string literal"
    [=[const u8 text[] = "" "\q" "";]=])
