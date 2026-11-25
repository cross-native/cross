// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

abi "scalar_word_entry" {
    architecture = "mips";
    address_bits = 32;
    compilation_selectable = true;
    stack_alignment = 8;
    stack_slot_bytes = 4;
    call_clobbers = [
        "at", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7", "t8", "t9",
        "ra", "hi", "lo", "memory"
    ];

    bank "integer" {
        class = "integer";
        register_bits = 32;
        arguments = ["a0", "a1", "a2", "a3"];
        results = ["v0"];
    }

    rule "word" {
        match = ["integer"];
        action = "split";
        bank = "integer";
        max_bits = 32;
        unit_bits = 32;
    }
}
