# An x86-64 ABI that places integers as sysv_abi does and promotes those
# narrower than 32 bits by type both as arguments and as results.
abi "promoted" {
    architecture = "x86-64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    call_clobbers = [
        "rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11",
        "zmm0", "zmm1", "zmm2", "zmm3", "zmm4", "zmm5", "zmm6", "zmm7",
        "zmm8", "zmm9", "zmm10", "zmm11", "zmm12", "zmm13", "zmm14", "zmm15",
        "zmm16", "zmm17", "zmm18", "zmm19", "zmm20", "zmm21", "zmm22", "zmm23",
        "zmm24", "zmm25", "zmm26", "zmm27", "zmm28", "zmm29", "zmm30", "zmm31",
        "k0", "k1", "k2", "k3", "k4", "k5", "k6", "k7",
        "st0", "st1", "st2", "st3", "st4", "st5", "st6", "st7",
        "memory", "flags"
    ];

    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["rdi", "rsi", "rdx", "rcx", "r8", "r9"];
        results = ["rax", "rdx"];
    }

    rule "integer" {
        match = ["integer", "pointer"];
        action = "direct";
        bank = "integer";
        max_bits = 64;
        carrier_bits = 32;
        promotion = "type";
    }

    rule "memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

abi "extended_byte" {
    architecture = "x86-64";
    address_bits = 64;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 8;
    call_clobbers = ["rax", "rdi", "rsi", "memory", "flags"];
    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["rdi", "rsi"];
        results = ["rax"];
    }
    rule "integer" {
        match = ["integer"];
        action = "direct";
        bank = "integer";
        carrier_bits = 8;
        extension = "sign";
    }
}
