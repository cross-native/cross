# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Under the n64 profile, static functions whose addresses are taken with the
# default ABI keep their own names, sections, and table entries with no
# wrapper, also when a conditional chooses between two of them; a pointer of
# another ABI goes through an adapter named after the function and that ABI.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
execute_process(COMMAND "${CC}" -S -O2 -fno-eval-calls -mprofile=n64 -DOTHER_X32
                        -ffunction-sections -fdata-sections "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "compilation failed\n${out}${err}")
endif()
file(READ "${OUTPUT}.s" text)
foreach(pattern "\"[.]text[.]hit_unit\"" "\"[.]text[.]near\"" "\"[.]text[.]far\""
                "\nunit_handlers:\n\t[.]long hit_unit\n\t[.]long heal_unit\n"
                "\"[.]text[.]triple[.]x32\"")
    if(NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "missing '${pattern}'\n${text}")
    endif()
endforeach()
string(REGEX MATCHALL "\n[^ \t\n.][^\n:]*[.]o32:\n" wrappers "${text}")
if(wrappers)
    message(FATAL_ERROR "default-ABI wrappers remain: ${wrappers}\n${text}")
endif()
