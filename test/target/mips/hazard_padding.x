// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global f32 set_rounding(in u32 control, in f32 x, in f32 y) {
    $::_ctc1(control, 31);
    return x + y;
}

#if $::has_instruction($::_cache)
global void external_step();

global void cache_after_call(in u32 *line) {
    external_step();
    $::_cache(17, line[0]);
}
#endif

[[naked]]
global void padded_branch(in u32 control "a0", in u32 choice "a1") {
    register void *link "ra";
again:
    $::_mtc0(control, 12);
    $::_beqz(choice, again);
    $::_jr(link);
}
