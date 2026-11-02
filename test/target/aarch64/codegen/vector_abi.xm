# AArch64 ABIs that place vectors where the shipped ones do not, and a
# profile with few SIMD and floating-point registers.

# Vectors in v20, v21, and v9, whose low half calls preserve, results in
# v30; integers as aapcs64 passes them.
abi "vector-registers" {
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

    rule "vector" {
        match = ["vector", "floating"];
        action = "direct";
        bank = "floating";
        min_bits = 32;
        max_bits = 128;
    }

    rule "memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

# Vectors in general registers: a 128-bit one as two 64-bit pieces, a
# 64-bit one in one register; results in x0 and x1.
abi "vector-pieces" {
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
        results = ["x0", "x1"];
    }

    rule "scalar" {
        match = ["integer", "pointer", "vector"];
        action = "direct";
        bank = "integer";
        max_bits = 64;
    }

    rule "wide" {
        match = ["vector"];
        action = "split";
        bank = "integer";
        min_bits = 65;
        max_bits = 128;
        unit_bits = 64;
    }

    rule "memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

# Four allocatable SIMD and floating-point registers, v0, v1, v8, and v9,
# which make vectors spill and PHI copy cycles find few free registers.
profile "vector-few" {
    target = "aarch64-none-elf";
    reserved_registers = [
        "v2", "v3", "v4", "v5", "v6", "v7", "v10", "v11", "v12", "v13", "v14",
        "v15", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24",
        "v25", "v26", "v27", "v28", "v29", "v30", "v31"
    ];
}
