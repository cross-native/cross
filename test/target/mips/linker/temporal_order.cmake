# The handler has no call edge to hot_a. A reuse edge to its first line
# should separate them on a direct-mapped cache. Two ways hold both.
set(graph "${out}/graph.prof")
set(temporal "--temporal-profile=${graph}")
set(vertices "temporal 1\npiece 0 100 main\npiece 1 100 hot_a 2 0\nlocation hot_a 2 0 96 0 32\npiece 2 100 vec_handler\n")
# Cover all of hot_a, so an absent edge means zero everywhere.
string(APPEND vertices "piece 3 10 hot_a 4 1\nlocation hot_a 4 1 96 32 64\n")
file(WRITE "${graph}" "${vertices}")
run_checked("temporal zero" ${link} ${profile} ${temporal} -march=tiny-direct ${model} -o "${out}/zero.elf")
expect_symbols("temporal zero" "${out}/zero.elf" main=80001000 hot_a=80001020)
file(APPEND "${graph}" "edge 2 1 4000\n")
run_checked("temporal overlap" ${link} ${profile} ${temporal} -march=tiny-direct ${model}
            --print-section-order=${out}/temporal.order -o "${out}/temporal.elf")
expect_symbols("temporal overlap" "${out}/temporal.elf" vec_handler=80001200 hot_a=80001080)
run_checked("two ways hold the pair" ${link} ${profile} ${temporal} -march=tiny-twoway ${model} -o "${out}/two.elf")
expect_symbols("two ways hold the pair" "${out}/two.elf" hot_a=80001000 main=80001060)
file(WRITE "${graph}" "temporal 1\npiece 0 80 absent\npiece 1 80 hot_a\nrange 1 100 0 32\nedge 0 1 80\n")
run_checked("unknown and stale temporal keys" ${link} ${profile} ${temporal} -march=tiny-direct ${model}
            -o "${out}/stale.elf")
expect_symbols("unknown and stale temporal keys" "${out}/stale.elf" main=80001080 hot_a=800010a0)
# A rebuilt body can supply a new source map for the same graph without
# changing its edges. Only the matching extent applies.
file(WRITE "${graph}" "temporal 1\npiece 0 80 absent\npiece 1 80 hot_a 2 0\nlocation hot_a 2 0 100 0 4\nlocation absent 0 0 16 0 4\nedge 0 1 80\n")
run_checked("unmatched temporal source location" ${link} ${profile} ${temporal} -march=tiny-direct ${model}
            -o "${out}/unmatched.elf")
expect_symbols("unmatched temporal source location" "${out}/unmatched.elf" hot_a=800010a0)
# A producer can explicitly describe the first third of an earlier body.
string(REPLACE "piece 1 100 hot_a 2 0\nlocation hot_a 2 0 96 0 32" "piece 1 100 hot_a\nrelative 1 192 0 64" scaled "${vertices}")
string(REPLACE "piece 3 10 hot_a 4 1\nlocation hot_a 4 1 96 32 64" "piece 3 10 hot_a\nrelative 3 192 64 128" scaled "${scaled}")
file(WRITE "${graph}" "${scaled}edge 1 2 4000\n")
run_checked("relative temporal ranges" ${link} ${profile} ${temporal} -march=tiny-direct ${model}
            -o "${out}/relative.elf")
expect_symbols("relative temporal ranges" "${out}/relative.elf" hot_a=80001080)
# Profiles may be zstd or gzip compressed, recognized by their first bytes.
# The comments make zstd code blocks; gzip members may follow one another.
string(REPEAT "# a comment that repeats often enough to make the profile compressible\n" 300 comments)
file(WRITE "${out}/head.prof" "${comments}${scaled}")
file(WRITE "${out}/tail.prof" "edge 1 2 4000\n")
foreach(part head tail)
    file(ARCHIVE_CREATE OUTPUT "${out}/${part}.prof.gz" PATHS "${out}/${part}.prof" FORMAT raw COMPRESSION GZip)
endforeach()
execute_process(COMMAND "${CMAKE_COMMAND}" -E cat "${out}/head.prof.gz" "${out}/tail.prof.gz"
                OUTPUT_FILE "${graph}.gz")
file(WRITE "${graph}" "${comments}${scaled}edge 1 2 4000\n")
file(ARCHIVE_CREATE OUTPUT "${graph}.zst" PATHS "${graph}" FORMAT raw COMPRESSION Zstd)
string(REGEX REPLACE "^--sample-profile=" "" sample "${profile}")
file(ARCHIVE_CREATE OUTPUT "${out}/sample.prof.gz" PATHS "${sample}" FORMAT raw COMPRESSION GZip)
foreach(suffix gz zst)
    run_checked("${suffix} temporal profile" ${link} --sample-profile=${out}/sample.prof.gz
                --temporal-profile=${graph}.${suffix} -march=tiny-direct ${model} -o "${out}/${suffix}.elf")
    expect_symbols("${suffix} temporal profile" "${out}/${suffix}.elf" hot_a=80001080)
endforeach()
execute_process(COMMAND "${CMAKE_COMMAND}" -E cat "${graph}.zst" "${graph}" OUTPUT_FILE "${out}/trailing.zst")
run_failing("trailing data after zstd" ${link} --temporal-profile=${out}/trailing.zst -o "${out}/invalid.elf")
expect("trailing data after zstd" "${run_stderr}" "temporal profile '[^']*trailing[.]zst' is not valid zstd data")
foreach(invalid "temporal 2" "temporal 1\npiece 0 1 f\nrelative 0 3 0 1\nrange 0 3 1 1" "temporal 1\nlocation f 1 0 12 9 18" "temporal 1\npiece 0 3 f 1 0\npiece 1 4 f 1 0" "temporal 1\npiece 2 1 f" "temporal 1\npiece 0 -1 f"
        "temporal 1\npiece 0 1 f 4" "temporal 1\nedge 0 1 5" "temporal 1\npiece 0 1 f\nrange 0 8 6 4"
        "temporal 1\npiece 0 1 f\nrange 0 8 0 4\nrange 0 8 2 4" "temporal 1\npiece 0 2 f\nedge 0 0 1"
        "temporal 1\npiece 0 1 f\npiece 1 1 g\nedge 0 1 2\nedge 1 0 1")
    file(WRITE "${graph}" "${invalid}\n")
    run_failing("invalid temporal input" ${link} ${temporal} -o "${out}/invalid.elf")
    expect("temporal input location" "${run_stderr}" "graph.prof:[0-9]+:")
endforeach()
