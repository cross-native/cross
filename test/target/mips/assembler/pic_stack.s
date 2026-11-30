# SPDX-License-Identifier: GPL-3.0-or-later
.abicalls
.set noreorder
.ent sample
sample:
.frame $fp, 0, $31
.cpload $25
.cprestore 98304
jal destination
nop
.cplocal $16
.cpsetup $25, 98304, sample
.cpreturn
.cpsetup $25, $17, sample
.cpreturn
.end sample
