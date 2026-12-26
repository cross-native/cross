# Floating environments for the speculation, evaluation, and runtime tests.

# Threads of an N64 program: the invalid-operation trap enabled and denormal
# results flushed to zero; the VR4300 also traps on a denormal operand.
profile "trapping-fp" {
    fp_traps = ["invalid"];
    fp_denormal_operand = "trap";
    fp_denormal_result = "flush";
}

# Observe discarded fractions as well as invalid operations in the MXCSR test.
profile "flags-fp" {
    fp_traps = ["invalid", "inexact"];
    fp_denormal_operand = "trap";
    fp_denormal_result = "flush";
}

# Only divide-by-zero traps, which reassociation cannot raise.
profile "divide-trap-fp" {
    fp_traps = ["divide-by-zero"];
}

# Overflow and underflow trap, which a fused multiply-add can raise.
profile "range-trap-fp" {
    fp_traps = ["overflow", "underflow"];
}

# The trapping-fp environment with the maytrap exception behavior.
profile "trapping-fp-maytrap" {
    fp_traps = ["invalid"];
    fp_denormal_operand = "trap";
    fp_denormal_result = "flush";
    f.fp-exception-behavior = "maytrap";
}

profile "flush-fp" {
    fp_denormal_result = "flush";
}

profile "flush-inexact-fp" {
    fp_traps = ["inexact"];
    fp_denormal_result = "flush";
}

cpu "abs2008-fpu" {
    architecture = "mips";
    features = ["abs2008"];
}

cpu "custom-abs2008" {
    architecture = "mips";
    inherits = ["mips32r2", "abs2008-fpu"];
}
