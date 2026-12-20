# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cpu "long-load" {
    architecture = "aarch64";
    inherits = "generic";
    instruction "ldr" { latency = 4; }
    instruction "ldrh" { latency = 4; }
}
