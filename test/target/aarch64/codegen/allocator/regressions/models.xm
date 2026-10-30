# Custom AArch64 ABIs for the allocator fuzzer.

# Unusual argument registers, preserved x9/x10, narrow views of x19/x20.
abi "fz-odd" {
    architecture = "aarch64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    call_clobbers = ["x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8",
                     "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18",
                     "x19", "x20", "x30", "nzcv", "memory"];
    call_preserved_views = ["w19", "w20"];
    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["x20", "x9", "x3", "x15", "x21"];
        results = ["x10"];
    }
    rule "integer" {
        match = ["integer", "pointer"];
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

# Preserved registers keep only their low 32 bits.
abi "fz-narrow" {
    architecture = "aarch64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    call_clobbers = ["x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9",
                     "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18",
                     "x30", "nzcv", "memory"];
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
    rule "memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

# Calls preserve no general register.
abi "fz-clob" {
    architecture = "aarch64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    call_clobbers = ["x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9",
                     "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18",
                     "x19", "x20", "x21", "x22", "x23", "x24", "x25", "x26", "x27",
                     "x28", "x30", "nzcv", "memory"];
    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7"];
        results = ["x0"];
    }
    rule "integer" {
        match = ["integer", "pointer"];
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

# Calls preserve almost every general register, x16-x18 included.
abi "fz-keep" {
    architecture = "aarch64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    call_clobbers = ["x0", "x1", "x30", "nzcv", "memory"];
    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["x0", "x1", "x2", "x3"];
        results = ["x0"];
    }
    rule "integer" {
        match = ["integer", "pointer"];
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

# Results in the preserved x19; arguments in preserved and volatile
# registers; 32-bit integers sign-extended into their registers.
abi "fz-res19" {
    architecture = "aarch64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    call_clobbers = ["x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8",
                     "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18", "x30",
                     "nzcv", "memory"];
    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["x22", "x10", "x1"];
        results = ["x19"];
    }
    rule "integer" {
        match = ["integer", "pointer"];
        action = "direct";
        bank = "integer";
        max_bits = 64;
        carrier_bits = 32;
        extension = "sign";
    }
    rule "memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

# AAPCS64-like transport with registers reserved by the ABI.
abi "fz-resv" {
    architecture = "aarch64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    reserved_registers = ["x9", "x10", "w11", "x12", "x19", "x20", "x21", "x22"];
    call_clobbers = ["x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9",
                     "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18",
                     "x30", "nzcv", "memory"];
    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7"];
        results = ["x0"];
    }
    rule "integer" {
        match = ["integer", "pointer"];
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

# A profile that leaves few allocatable registers.
profile "fz-few" {
    target = "aarch64-none-elf";
    reserved_registers = ["x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8",
                          "x9", "x10", "x11", "x12", "x13", "x19", "x20", "x21",
                          "x22", "x23", "x24"];
}
