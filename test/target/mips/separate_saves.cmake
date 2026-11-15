# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# In separate_saves.x, one_path saves the preserved registers that only its
# calling path uses on that path, after its branch, under o32 on the VR4300
# and R3000 and under n64, and saves them all before the branch with
# -fno-shrink-wrap-separate.

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -fno-eval-calls ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(function_body name symbol result)
    file(READ "${OUTPUT}.${name}.s" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${name} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

# Register names are symbolic except under n64, where they are numeric.
set(saved "\n\t(sw|sd)\t\\$(s[0-7]|1[6-9]|2[0-3]),")

foreach(config
        "vr4300|-O2;-mprofile=vr4300-o32"
        "r3000|-O2;-mprofile=r3000-o32"
        "n64|-O2;-mprofile=mips64-n64;-mabi=n64")
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(REMOVE_AT fields 0)
    compile(${name} ${fields})
    compile(${name}_whole ${fields} -fno-shrink-wrap-separate)
    foreach(variant ${name} ${name}_whole)
        function_body(${variant} one_path body)
        string(REGEX MATCH "\n\t(bne|beq)l?\t[^\n]*\n[^\n]*\n" branch "${body}")
        string(FIND "${body}" "${branch}" at)
        if(branch STREQUAL "" OR at EQUAL -1)
            message(FATAL_ERROR "${variant} one_path has no branch\n${body}")
        endif()
        string(SUBSTRING "${body}" ${at} -1 after)
        if(variant STREQUAL name AND NOT after MATCHES "${saved}")
            message(FATAL_ERROR
                "${variant} one_path saves nothing on its calling path\n${body}")
        elseif(NOT variant STREQUAL name AND after MATCHES "${saved}")
            message(FATAL_ERROR
                "${variant} one_path saves a register after its branch\n${body}")
        endif()
    endforeach()
endforeach()
