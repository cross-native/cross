# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# cc compiles two groups into one object, and an image script links each
# group into its own image: the overlay runs at its slot, calls between the
# images resolve, and target metadata and empty sections stay outside images.
cmake_minimum_required(VERSION 3.20)

foreach(required CC LD SOURCE_DIR OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()
file(REMOVE_RECURSE "${OUTPUT}")
file(MAKE_DIRECTORY "${OUTPUT}")
function(run label)
    execute_process(COMMAND ${ARGN} WORKING_DIRECTORY "${OUTPUT}"
                    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed\n${out}\n${err}")
    endif()
endfunction()
run(compile "${CC}" -mprofile=vr4300-o32 -O2 "app=${SOURCE_DIR}/main.x"
    "ovl=${SOURCE_DIR}/ovl.x" -o wpo.o)
run(link "${LD}" -T "${SOURCE_DIR}/layout.ld" -e boot -Map all.map -o all.elf
    -o app=app.bin -o ovl=ovl.bin wpo.o)
foreach(image app ovl)
    file(SIZE "${OUTPUT}/${image}.bin" size)
    if(size EQUAL 0)
        message(FATAL_ERROR "image ${image} is empty")
    endif()
endforeach()
# Each group lands in its own image at that image's run address.
file(READ "${OUTPUT}/all.map" map)
foreach(expected "app.text +0x80000400" "0x80000400 +main_helper"
        "ovl.text +0x80100000" "0x80100000 +overlay_entry")
    if(NOT map MATCHES "${expected}")
        message(FATAL_ERROR "map lacks '${expected}'\n${map}")
    endif()
endforeach()
