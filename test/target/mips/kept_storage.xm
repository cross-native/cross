# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Calls leave HI, LO, the FPRs and the temporaries from $t4 on as they were.
abi "quiet" {
    inherits = "x32";
    function_selectable = true;
    call_clobbers = [
        "at", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "k0", "k1", "ra",
        "memory"
    ];
}
