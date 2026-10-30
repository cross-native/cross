abi "ra-narrow" {
    architecture = "aarch64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    reserved_registers = ["x18"];
    call_clobbers = ["x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9",
                     "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18", "x30", "nzcv", "memory"];
    bank "integer" {
        class = "integer";
        register_bits = 32;
        arguments = ["w0", "w1", "w2", "w3"];
        results = ["w0"];
    }
    rule "integer" {
        match = ["integer"];
        action = "direct";
        bank = "integer";
        max_bits = 32;
    }
}
profile "ra-few" {
    target = "aarch64-none-elf";
    reserved_registers = ["x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9",
                          "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18"];
}

abi "ra-fp-volatile" {
    architecture = "aarch64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    call_clobbers = ["x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18", "x30", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31", "nzcv", "memory"];
    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["x0"];
        results = ["x0"];
    }
    rule "integer" {
        match = ["integer"];
        action = "direct";
        bank = "integer";
        max_bits = 64;
    }
}
