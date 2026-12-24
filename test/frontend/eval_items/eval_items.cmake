# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# File-scope $::eval items: their order across inputs and groups, standard
# and declared outputs, the calling rule of $::io::write, effects never
# running outside an item, and cc without an output as a script.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE_DIR OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} is required")
    endif()
endforeach()
file(REMOVE_RECURSE "${OUTPUT}")
file(MAKE_DIRECTORY "${OUTPUT}/script")
set(target -target x86_64-unknown-linux-gnu)

# Runs cc in the empty directory script/, so that a script writes nothing
# else there.
function(run name expected_status expected_out)
    execute_process(COMMAND "${CC}" ${target} ${ARGN}
        WORKING_DIRECTORY "${OUTPUT}/script"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(expected_status EQUAL 0 AND NOT status EQUAL 0 OR
       NOT expected_status EQUAL 0 AND status EQUAL 0)
        message(FATAL_ERROR "${name}: exit status ${status}\n${out}\n${err}")
    endif()
    if(NOT out STREQUAL expected_out)
        message(FATAL_ERROR "${name}: standard output\n${out}\nexpected\n${expected_out}")
    endif()
    set(err "${err}" PARENT_SCOPE)
endfunction()

function(expect_error name pattern)
    if(NOT err MATCHES "${pattern}")
        message(FATAL_ERROR "${name}: expected ${pattern}\n${err}")
    endif()
endfunction()

# Items run in command-line order of their inputs, whatever their groups,
# then in source order; a macro's item runs at its invocation.
set(one "one: first\none: later\n")
set(two "two: first\ntwo: namespace\ntwo: macro\n")
run(order 0 "${two}${one}" "${SOURCE_DIR}/order_two.x" "${SOURCE_DIR}/order_one.x")
run(groups 0 "${one}${two}${one}" app=${SOURCE_DIR}/order_one.x
    "${SOURCE_DIR}/order_two.x" app=${SOURCE_DIR}/order_one.x)
file(GLOB written "${OUTPUT}/script/*")
if(written)
    message(FATAL_ERROR "a script wrote ${written}")
endif()

# Converting an already typed null pointer can require declaration
# alignment proofs. Each invocation pays for these, unless the alignment is
# a literal, and for the target null.
file(WRITE "${OUTPUT}/address_steps.x" [=[
struct Entry [[aligned(8 + 8)]] { u8 x; };
static struct Entry item [[aligned(16 * 2)]] = {0};
static u32 is_null(in u8 *p) { return !p; }
[[eval_only]] static void check() {
    u32 count = 0;
    for (i32 i = 0; i < 3; ++i) count += is_null((u8 *)0);
    $::io::write("-", count == 3 ? "ok" : "bad");
}
$::eval(check());
]=])
run(address_limit 1 "" -feval-step-limit=92 "${OUTPUT}/address_steps.x")
expect_error(address_limit "instruction budget exceeded 92")
run(address_steps 0 "ok" -feval-step-limit=93 "${OUTPUT}/address_steps.x")

# Items read through pointers that lie in constant tables, before and after
# one that completes a record of its own.
file(WRITE "${OUTPUT}/table_strings.x" [=[
typedef struct Row { const u8 *name; const i32 *value; } Row;
static const i32 values[] = { 3, 5 };
static const Row rows[] = { { "one", &values[0] }, { "three", &values[1] } };
[[eval_only]] static u32 sum() {
    u32 total = 0;
    for (u32 i = 0; i < 2; ++i) {
        for (const u8 *p = rows[i].name; *p; ++p) total += *p;
        total += *rows[i].value * 1000;
    }
    return total;
}
$::eval($::io::write("-", sum() == 8858 ? "a" : "bad"));
[[eval_only]] static u32 own() {
    struct Pair { const u8 *text; u8 length; } pair = { rows[1].name, 5 };
    u32 total = 0;
    for (u8 i = 0; i < pair.length; ++i) total += pair.text[i];
    return total;
}
$::eval($::io::write("-", own() == 536 ? "b" : "bad"));
$::eval($::io::write("-", sum() == 8858 ? "c" : "bad"));
]=])
run(table_strings 0 "abc" "${OUTPUT}/table_strings.x")

# A string is a literal, whatever pointer leads to it, or the bytes before the
# first zero of other storage.
file(WRITE "${OUTPUT}/strings.x" [=[
static const u8 *pick(u32 i) { if (i == 1) return "one\n"; return "two\n"; }
static const u8 *const names[2] = { "three\n", "four\n" };
static const u8 padded[16] = "five\n";
[[eval_only]] static void run() {
    $::io::write("-", pick(1));
    $::io::write("-", pick(2) + 1);
    $::io::write("-", names[1]);
    $::io::write("-", padded);
    u8 local[8] = "six\n";
    local[0] = padded[0];
    $::io::write("-", local);
    const $::meta::bytes tail = $::embed("tail.txt");
    $::io::write("-", tail == pick(3) && names[0] != tail && tail == "two\n" ? "equal\n" : "bad\n");
}
$::eval(run());
]=])
file(WRITE "${OUTPUT}/tail.txt" "two\n")
run(strings 0 "one\nwo\nfour\nfive\nfix\nequal\n" "${OUTPUT}/strings.x")
file(WRITE "${OUTPUT}/open_string.x" [=[
static const u8 open[2] = { 65, 66 };
[[eval_only]] static void run() { $::io::write("-", open); }
$::eval(run());
]=])
run(open_string 1 "" "${OUTPUT}/open_string.x")
expect_error(open_string "open_string.x:2:53: error: meta pointer read is outside its view")

# Tables of calls whose addresses need arrays that earlier tables completed.
file(WRITE "${OUTPUT}/step_tables.x" [=[
typedef struct Step { const void *place; i32 a; i32 b; } Step;
[[eval_only]] static Step wait(i32 n) { return (Step){ .a = n }; }
[[eval_only]] static Step at(const void *place, i32 n) { return (Step){ .place = place, .a = n }; }
static const u8 name[] = "steps";
const Step first[];
global const Step first[] = { wait(1), wait(2), wait(3) };
global const Step second[] = { at(&first[2], 4), at(&first + 1, (i32)sizeof(first)), at(&name + 1, 6) };
global const Step third[] = { at(&second + 1, (i32)sizeof(second)) };
]=])
execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -S -o - "${OUTPUT}/step_tables.x"
    RESULT_VARIABLE status OUTPUT_VARIABLE assembly ERROR_VARIABLE errors)
foreach(expected "first[+]32\n[^\n]*byte 4," "first[+]48\n[^\n]*byte 48," "name[+]6\n[^\n]*byte 6," "second[+]48\n[^\n]*byte 48,")
    if(NOT status EQUAL 0 OR NOT assembly MATCHES "${expected}")
        message(FATAL_ERROR "step_tables: missing ${expected}\n${errors}\n${assembly}")
    endif()
endforeach()

# A declared output receives the bytes of each write in order; an output
# that nothing writes is still written, empty.
run(outputs 0 "stdout\n" "${SOURCE_DIR}/outputs.x"
    -o data=${OUTPUT}/data.bin -o empty=${OUTPUT}/empty.bin)
file(READ "${OUTPUT}/data.bin" bytes HEX)
if(NOT bytes STREQUAL "00ff0d0a78007461696c")
    message(FATAL_ERROR "outputs: data.bin holds ${bytes}")
endif()
file(SIZE "${OUTPUT}/empty.bin" size)
if(NOT size EQUAL 0)
    message(FATAL_ERROR "outputs: empty.bin holds ${size} bytes")
endif()
# With -c, the items run and the object is written too; -MD names the
# declared output as a target and the embedded file as a prerequisite.
run(object 0 "stdout\n" -c "${SOURCE_DIR}/outputs.x" -o ${OUTPUT}/outputs.o
    -o data=${OUTPUT}/object.bin -MD -MF ${OUTPUT}/outputs.d)
file(READ "${OUTPUT}/object.bin" bytes HEX)
if(NOT EXISTS "${OUTPUT}/outputs.o" OR NOT bytes STREQUAL "00ff0d0a78007461696c")
    message(FATAL_ERROR "object: missing object or output ${bytes}")
endif()
file(READ "${OUTPUT}/outputs.d" rule)
if(NOT rule MATCHES "outputs\\.o .*object\\.bin:")
    message(FATAL_ERROR "object: dependency targets\n${rule}")
endif()
run(script_dependencies 0 "one: first\none: later\n" "${SOURCE_DIR}/order_one.x"
    -o data=${OUTPUT}/unused.bin -MD -MF ${OUTPUT}/script.d)
file(READ "${OUTPUT}/script.d" rule)
if(NOT rule MATCHES "^[^ ]*unused\\.bin: [^\n]*order_one\\.x [^\n]*later\\.txt")
    message(FATAL_ERROR "script: dependency rule\n${rule}")
endif()

run(undeclared 1 "" "${SOURCE_DIR}/undeclared.x")
expect_error(undeclared "undeclared\\.x:4:22: error: output 'missing' is not declared; declare it with -o missing=FILE")

# The calling rule: an ordinary function may not call $::io::write.
run(ordinary 1 "" -S "${SOURCE_DIR}/ordinary.x" -o ${OUTPUT}/ordinary.s)
expect_error(ordinary "ordinary\\.x:6:5: error: \\$::io::write can be called only in an eval_only function or a file-scope \\$::eval item")

# Effects never run outside an item, so none runs when runtime code or a
# static initializer evaluates an eval-only call.
foreach(case runtime initializer)
    run(${case} 1 "" -S "${SOURCE_DIR}/${case}.x" -o ${OUTPUT}/${case}.s)
    expect_error(${case} "${case}\\.x:7:5: error: \\$::io::write runs only while a file-scope \\$::eval item is evaluated")
endforeach()

# A static function that only an item calls is not unused.
run(used 0 "" -Wall -Werror "${SOURCE_DIR}/used.x")

# An item may evaluate an ordinary function that runtime code also uses.
run(folded 0 "6\n" -S -O2 "${SOURCE_DIR}/folded.x" -o ${OUTPUT}/folded.s)
file(READ "${OUTPUT}/folded.s" assembly)
if(NOT assembly MATCHES "runtime:")
    message(FATAL_ERROR "folded: runtime function missing")
endif()

# A failing item stops the later ones, and no declared output is written.
run(failing 1 "before\n" "${SOURCE_DIR}/failing.x" -o data=${OUTPUT}/failing.bin)
expect_error(failing "failing\\.x:8:44: error: division by zero")
if(EXISTS "${OUTPUT}/failing.bin")
    message(FATAL_ERROR "failing: a declared output was written")
endif()

file(WRITE "${OUTPUT}/kept.bin" "original")
run(row_error 1 "" "${SOURCE_DIR}/diagnostic_error.x" -o data=${OUTPUT}/error.bin -o kept=${OUTPUT}/kept.bin)
expect_error(row_error "t\\.tsv:67:1: error: bad row")
file(READ "${OUTPUT}/kept.bin" original)
if(EXISTS "${OUTPUT}/error.bin" OR NOT original STREQUAL "original")
    message(FATAL_ERROR "row_error: wrote a partial table")
endif()

# Equal warnings at two distinct positions survive diagnostic deduplication.
foreach(mode warning promoted)
    if(mode STREQUAL promoted)
        run(promoted 1 "" -Werror "${SOURCE_DIR}/diagnostic_positions.x" -o data=${OUTPUT}/promoted.bin)
        set(level error)
        if(EXISTS "${OUTPUT}/promoted.bin")
            message(FATAL_ERROR "promoted: wrote a table under -Werror")
        endif()
    else()
        run(warning 0 "" "${SOURCE_DIR}/diagnostic_positions.x" -o data=${OUTPUT}/warning.bin)
        set(level warning)
        file(READ "${OUTPUT}/warning.bin" written)
        if(NOT written STREQUAL "complete")
            message(FATAL_ERROR "warning: missing table")
        endif()
    endif()
    foreach(line 9 10)
        expect_error(${mode} "in//\\./data\\.tsv:${line}: ${level}: missing value")
    endforeach()
    expect_error(${mode} "generated//reader\\.x:44:8: note: reading table")
    if(err MATCHES "executing this expansion|expansion function is defined here")
        message(FATAL_ERROR "script diagnostic has expansion notes\n${err}")
    endif()
endforeach()

# Direct item arguments may be computed byte sequences, including slices.
file(WRITE "${OUTPUT}/script/text" "xt.tsvbad row!")
file(WRITE "${OUTPUT}/script/bytes.x" [=[
$::eval($::meta::error($::meta::span($::meta::slice($::embed("text"), 1, 5), 67, 1),
                       $::meta::slice($::embed("text"), 6, 7)));
]=])
run(bytes 1 "" bytes.x)
expect_error(bytes "t\\.tsv:67:1: error: bad row\n")

# Line 0 with column 0 names a whole file.
file(WRITE "${OUTPUT}/script/whole.x" [=[
$::eval($::meta::warning($::meta::span("res/stage.tsv", 0, 0), "count must be 1..256"));
$::eval($::meta::error($::meta::span("res/shop.tsv", 0, 0), "missing final newline"));
]=])
run(whole_file 1 "" whole.x)
expect_error(whole_file "(^|\n)res/stage\\.tsv: warning: count must be 1\\.\\.256")
expect_error(whole_file "(^|\n)res/shop\\.tsv: error: missing final newline\n")

foreach(position "0, 1" "-1, 1" "1, -1" "4294967296u64, 0" "1, 4294967296u64")
    file(WRITE "${OUTPUT}/script/range.x" "$::eval($::meta::span(\"row\", ${position}));\n")
    run(range 1 "" range.x)
    expect_error(range "error: [$]::meta::span (line|column)")
endforeach()

# An item can also use the single-token overload without an invocation.
file(WRITE "${OUTPUT}/script/tokens.x" [=[
[[eval_only]] static void report() {
    $::meta::tokens words = $::meta::parse("key bad");
    $::meta::tokens value = $::meta::at(words, 1);
    $::meta::error($::meta::span(value), $::meta::spelling(value));
}
$::eval(report());
]=])
run(tokens 1 "" tokens.x)
expect_error(tokens "tokens\\.x:2:[0-9]+: error: bad\n")

# A non-item evaluation still cannot emit a diagnostic.
file(WRITE "${OUTPUT}/script/initializer.x" [=[
[[eval_only]] static i32 value() {
    $::meta::note($::meta::span("input", 1, 1), "unexpected");
    return 1;
}
global i32 result = value();
]=])
run(non_item 1 "" initializer.x)
expect_error(non_item "requires an active expansion context")
if(err MATCHES "note: unexpected")
    message(FATAL_ERROR "initializer ran a diagnostic\n${err}")
endif()
