# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
.set noreorder
.text
        lui $2, %hi(external+0x7ffc)       # 3c020001
        addiu $2, $2, %lo(external+0x8000) # 24428000
        lui $3, %hi(local+0x7ff0)          # 3c030001
        addiu $3, $3, %lo(local+0x7ffc)    # 24638000
.data
.word 0
local: .word 0
