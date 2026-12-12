# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Use 32-bit pieces, with narrow integers promoted by signedness.
abi "promoted32" {
    inherits = "x32";
    rule "integer" {
        match = ["integer", "pointer"];
        action = "split";
        bank = "integer";
        min_bits = 1;
        max_bits = 128;
        unit_bits = 32;
        carrier_bits = 32;
        extension = "sign";
        promotion = "type";
    }
}
