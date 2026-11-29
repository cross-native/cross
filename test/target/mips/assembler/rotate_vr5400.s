# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

        .text
        .set noreorder
        ror $2,$3,1           # 00231042
        ror $2,$3,7           # 002311c2
        ror $2,$3,$4          # 00831046
        rorv $2,$3,$4         # 00831046
