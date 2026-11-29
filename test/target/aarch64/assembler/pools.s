// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

.text
// The two 32-bit loads share a pool entry. Rebinding the alias changes
// the next load's width. The final load uses the pool at end of assembly.
slot .req w11
scratch .req x8
lanes .req v3
ldr slot, =0x12345678                // 1800006b
ldr s7, =0x12345678                  // 1c000047
ldr scratch, =0x1122334455667788      // 58000048
.ltorg
// pool // 12345678
// pool // 55667788
// pool // 11223344
mla v1.4h, v2.4h, lanes.h[7]         // 2f730841
.unreq slot
slot .req x7
ldr slot, =1                         // 58000067
ldr q4, =-1                          // 9c000084
.pool
// pool // 00000000
// pool // 00000001
// pool // 00000000
// pool // ffffffff
// pool // ffffffff
// pool // ffffffff
// pool // ffffffff
.unreq slot
.unreq scratch
.unreq lanes
ldr d1, =0x3ff0000000000000           // 5c000041
// pool // 00000000
// pool // 00000000
// pool // 3ff00000
