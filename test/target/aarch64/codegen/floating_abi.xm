# AArch64 ABIs that place floating values where the shipped ones do not:
# in general registers, and in SIMD and floating-point registers that the
# shipped ABIs use otherwise.

# Floating and integer arguments in x3, x4, and x5, results in x6; calls
# preserve all of v16 and change the other SIMD and floating-point
# registers.
abi "general-floats" {
    architecture = "aarch64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    call_clobbers = [
        "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10",
        "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18", "x30",
        "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10",
        "v11", "v12", "v13", "v14", "v15", "v17", "v18", "v19", "v20", "v21",
        "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31",
        "nzcv", "fpsr", "memory"
    ];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["x3", "x4", "x5"];
        results = ["x6"];
    }

    rule "scalar" {
        match = ["integer", "pointer", "floating"];
        action = "direct";
        bank = "integer";
        max_bits = 64;
    }

    rule "memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

# Floating arguments in v20, v21, and v9 and results in v30, integers as
# aapcs64 passes them; calls preserve the low halves of v8-v15.
abi "vector-floats" {
    architecture = "aarch64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    call_clobbers = [
        "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10",
        "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18", "x30",
        "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7",
        "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25",
        "v26", "v27", "v28", "v29", "v30", "v31",
        "nzcv", "fpsr", "memory"
    ];
    call_preserved_views = [
        "d8", "d9", "d10", "d11", "d12", "d13", "d14", "d15"
    ];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7"];
        results = ["x0"];
    }

    bank "floating" {
        class = "simd";
        register_bits = 128;
        arguments = ["v20", "v21", "v9"];
        results = ["v30"];
    }

    rule "integer" {
        match = ["integer", "pointer"];
        action = "direct";
        bank = "integer";
        max_bits = 64;
    }

    rule "floating" {
        match = ["floating"];
        action = "direct";
        bank = "floating";
        min_bits = 32;
        max_bits = 64;
    }

    rule "memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

# Four allocatable SIMD and floating-point registers, v0, v1, v8, and v9,
# which make floating values spill and PHI copy cycles find few free
# registers.
profile "fp-few" {
    target = "aarch64-none-elf";
    reserved_registers = [
        "v2", "v3", "v4", "v5", "v6", "v7", "v10", "v11", "v12", "v13", "v14",
        "v15", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24",
        "v25", "v26", "v27", "v28", "v29", "v30", "v31"
    ];
}
