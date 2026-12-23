# The code that an interrupt entry calls: a call keeps every floating register.
abi "kept_fpu" {
    inherits = "o32";
    call_clobbers = [
        "at", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "t8", "t9", "ra", "hi", "lo", "memory",
    ];
}
