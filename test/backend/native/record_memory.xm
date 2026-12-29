# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
abi "relocated" {
    inherits = "aapcs64";
    bank "result-address" {
        class = "integer";
        cursor = "result-address";
        register_bits = 64;
        arguments = ["x10"];
        results = ["x12"];
    }
    rule "composite-reference" {
        match = ["aggregate", "array", "vector"];
        action = "indirect";
        bank = "integer";
        min_bits = 129;
        applies_to = ["arguments"];
        copy = "callee";
    }
}
