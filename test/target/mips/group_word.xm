# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

abi "wordbank" {
    inherits = "x32";
    stack_alignment = 8;
    bank "integer" {
        class = "integer";
        register_bits = 32;
        arguments = ["a0", "a1", "a2", "a3", "t4", "t5"];
        results = ["v0", "v1", "a0", "a1"];
    }
}

abi "widebank" {
    inherits = "x64";
    stack_alignment = 8;
}
