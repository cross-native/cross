# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

file(MAKE_DIRECTORY "${OUTPUT}")
function(check name line column expected source)
    file(WRITE "${OUTPUT}/${name}.x" "${source}")
    execute_process(COMMAND "${CC}" -S ${FLAGS} "${OUTPUT}/${name}.x"
        -o "${OUTPUT}/${name}.s" RESULT_VARIABLE status ERROR_VARIABLE err)
    if(expected STREQUAL pass)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "${name}: unexpected rejection\n${err}")
        endif()
    elseif(NOT status EQUAL 1 OR
           NOT err MATCHES "${name}\\.x:${line}:${column}: error: [^\n]*${expected}")
        message(FATAL_ERROR "${name}: missing located '${expected}'\n${err}")
    endif()
endfunction()

check(parameter_definition 2 18 "parameter name must be unqualified" [=[
global i32 grid::size;
global i32 f(i32 grid::size) { return grid::size; }
]=])
check(parameter_prototype 1 11 "parameter name must be unqualified" "i32 f(i32 grid::size);")
check(parameter_callable 1 24 "parameter name must be unqualified"
    "typedef i32 (*Op)(i32 *grid::size);")
check(automatic 2 20 "block-scope declaration name must be unqualified" [=[
global i32 grid::size;
i32 f(i32 n) { i32 grid::size; grid::size = n; return grid::size; }
]=])
check(static_local 1 28 "block-scope declaration name must be unqualified"
    "i32 f(void) { static i32 (*grid::size); return 0; }")
check(local_typedef 1 27 "local typedef name must be unqualified"
    "i32 f(void) { typedef i32 grid::Size; return 0; }")
check(member 1 18 "record member name must be unqualified" "struct Box { i32 grid::size; };")
check(local_tag 1 22 "block-scope tag declaration name must be unqualified"
    "i32 f(void) { struct grid::Box { i32 x; } item; return item.x; }")
check(local_forward 1 20 "block-scope tag declaration name must be unqualified"
    "i32 f(void) { enum grid::Kind; return 0; }")
check(block_extern 1 26 "block-scope declaration name must be unqualified" "i32 f(void) { extern i32 grid::size; return 0; }")
check(block_extern_unqualified 1 22 "expected" "i32 f(void) { extern i32 size; return 0; }")
check(members 0 0 pass [=[
namespace grid { struct Box { i32 x; }; }
typedef i32 grid::Size;
global i32 grid::size;
global i32 grid::read(struct grid::Box *box, grid::Size n) {
    static i32 value = 1;
    return box->x + n + value + grid::size;
}
]=])
