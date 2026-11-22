// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile f32 output[40];
global volatile u32 words[32];

// The input PHIs and the available result describe the same edge sums.
[[noinline]] global f32 edge_sum(bool side, f32 *p) {
    f32 x, y, sum;
    if (side) { x = p[0]; y = p[1]; sum = x + y; }
    else { x = p[2]; y = p[3]; sum = x + y; }
    output[0] = sum;
    return x + y;
}

// There is no result PHI yet: reuse must insert one on every edge.
[[noinline]] global f32 inserted_sum(bool side, f32 *p) {
    f32 x, y;
    if (side) { x = p[0]; y = p[1]; output[0] = x + y; }
    else { x = p[2]; y = p[3]; output[1] = x + y; }
    return x + y;
}

// A missing edge computation must leave the join's operation intact.
[[noinline]] global f32 missing_sum(bool side, f32 *p) {
    f32 x, y;
    if (side) { x = p[0]; y = p[1]; output[0] = x + y; }
    else { x = p[2]; y = p[3]; output[0] = x; }
    return x + y;
}

// Translation must preserve operand order for a noncommutative operation.
[[noinline]] global f32 edge_difference(bool side, f32 *p) {
    f32 x, y, result;
    if (side) { x = p[0]; y = p[1]; result = x - y; }
    else { x = p[2]; y = p[3]; result = x - y; }
    output[0] = result;
    return x - y;
}

// Dominating reuse also remains valid when both operands have later users
// and many values are live in the intervening loop.
[[noinline]] global f32 crowded_loop(f32 *p, u32 count) {
    f32 x = p[0], y = p[1];
    output[0] = x + y;
    for (u32 i = 0u32; i < count; ++i) {
        f32 lane0 = p[2];
        f32 lane1 = p[3];
        f32 lane2 = p[4];
        f32 lane3 = p[5];
        f32 lane4 = p[6];
        f32 lane5 = p[7];
        f32 lane6 = p[8];
        f32 lane7 = p[9];
        f32 lane8 = p[10];
        f32 lane9 = p[11];
        f32 lane10 = p[12];
        f32 lane11 = p[13];
        f32 lane12 = p[14];
        f32 lane13 = p[15];
        f32 lane14 = p[16];
        f32 lane15 = p[17];
        f32 lane16 = p[18];
        f32 lane17 = p[19];
        f32 lane18 = p[20];
        f32 lane19 = p[21];
        f32 lane20 = p[22];
        f32 lane21 = p[23];
        f32 lane22 = p[24];
        f32 lane23 = p[25];
        f32 lane24 = p[26];
        f32 lane25 = p[27];
        f32 lane26 = p[28];
        f32 lane27 = p[29];
        f32 lane28 = p[30];
        f32 lane29 = p[31];
        f32 lane30 = p[32];
        f32 lane31 = p[33];
        f32 lane32 = p[34];
        f32 lane33 = p[35];
        output[1] = lane0;
        output[2] = lane1;
        output[3] = lane2;
        output[4] = lane3;
        output[5] = lane4;
        output[6] = lane5;
        output[7] = lane6;
        output[8] = lane7;
        output[9] = lane8;
        output[10] = lane9;
        output[11] = lane10;
        output[12] = lane11;
        output[13] = lane12;
        output[14] = lane13;
        output[15] = lane14;
        output[16] = lane15;
        output[17] = lane16;
        output[18] = lane17;
        output[19] = lane18;
        output[20] = lane19;
        output[21] = lane20;
        output[22] = lane21;
        output[23] = lane22;
        output[24] = lane23;
        output[25] = lane24;
        output[26] = lane25;
        output[27] = lane26;
        output[28] = lane27;
        output[29] = lane28;
        output[30] = lane29;
        output[31] = lane30;
        output[32] = lane31;
        output[33] = lane32;
        output[34] = lane33;
        p += 36;
    }
    output[35] = x;
    output[36] = y;
    return x + y;
}

[[noinline]] global void touch() { words[15] += 1u32; }
[[noinline]] global u32 call_sum(u32 x, u32 y) {
    words[0] = x + y;
    touch();
    words[1] = x;
    words[2] = y;
    return x + y;
}

// Exercise the original reuse policy across a call under pressure.
[[noinline]] global u32 crowded_call(u32 *p) {
    u32 x = p[0], y = p[1];
    words[0] = x + y;
    u32 lane0 = p[2];
    u32 lane1 = p[3];
    u32 lane2 = p[4];
    u32 lane3 = p[5];
    u32 lane4 = p[6];
    u32 lane5 = p[7];
    u32 lane6 = p[8];
    u32 lane7 = p[9];
    u32 lane8 = p[10];
    u32 lane9 = p[11];
    u32 lane10 = p[12];
    u32 lane11 = p[13];
    u32 lane12 = p[14];
    u32 lane13 = p[15];
    u32 lane14 = p[16];
    u32 lane15 = p[17];
    u32 lane16 = p[18];
    u32 lane17 = p[19];
    u32 lane18 = p[20];
    u32 lane19 = p[21];
    u32 lane20 = p[22];
    u32 lane21 = p[23];
    u32 lane22 = p[24];
    u32 lane23 = p[25];
    touch();
    words[1] = lane0;
    words[2] = lane1;
    words[3] = lane2;
    words[4] = lane3;
    words[5] = lane4;
    words[6] = lane5;
    words[7] = lane6;
    words[8] = lane7;
    words[9] = lane8;
    words[10] = lane9;
    words[11] = lane10;
    words[12] = lane11;
    words[13] = lane12;
    words[14] = lane13;
    words[15] = lane14;
    words[16] = lane15;
    words[17] = lane16;
    words[18] = lane17;
    words[19] = lane18;
    words[20] = lane19;
    words[21] = lane20;
    words[22] = lane21;
    words[23] = lane22;
    words[24] = lane23;
    words[25] = x;
    words[26] = y;
    return x + y;
}

// Forwarding retains its original policy, including call register room.
[[noinline]] global void touch_cell(u32 *p) { *p += 1u32; }
[[noinline]] global u32 call_load(u32 *p) {
    u32 cell[2] = {*p, 0u32};
    touch_cell(cell);
    return *p + cell[0];
}
[[noinline]] global u32 local_load(u32 *p) {
    u32 value = *p;
    return *p + value;
}

// A speculative loop-header PHI is first read in its successor body.
global u32 carried_word;
[[noinline]] global u32 carry_memory(u32 count) {
    carried_word = 7u32;
    u32 total = 0u32;
    for (u32 i = 0u32; i < count; ++i) {
        total += carried_word;
        carried_word += 3u32;
    }
    return total;
}

global u32 test_entry() {
    f32 values[72];
    for (u32 i = 0u32; i < 72u32; ++i) values[i] = (f32)(i + 1u32);
    if ($::runtime(edge_sum((bool)1u32, values)) != 3.0f32 || output[0] != 3.0f32)
        return 1u32;
    if ($::runtime(edge_sum((bool)0u32, values)) != 7.0f32 || output[0] != 7.0f32)
        return 2u32;
    if ($::runtime(inserted_sum((bool)1u32, values)) != 3.0f32 ||
        $::runtime(inserted_sum((bool)0u32, values)) != 7.0f32) return 8u32;
    if ($::runtime(missing_sum((bool)1u32, values)) != 3.0f32 ||
        $::runtime(missing_sum((bool)0u32, values)) != 7.0f32) return 9u32;
    if ($::runtime(edge_difference((bool)1u32, values)) != -1.0f32 ||
        $::runtime(edge_difference((bool)0u32, values)) != -1.0f32) return 10u32;
    if ($::runtime(crowded_loop(values, 2u32)) != 3.0f32 || output[34] != 72.0f32 ||
        output[35] != 1.0f32 || output[36] != 2.0f32) return 3u32;
    if ($::runtime(call_sum(19u32, 23u32)) != 42u32 || words[1] != 19u32 ||
        words[2] != 23u32) return 4u32;
    u32 input[26];
    for (u32 i = 0u32; i < 26u32; ++i) input[i] = i + 10u32;
    if ($::runtime(crowded_call(input)) != 21u32 || words[24] != 35u32 ||
        words[25] != 10u32 || words[26] != 11u32) return 5u32;
    if ($::runtime(call_load(input)) != 21u32 ||
        $::runtime(local_load(input)) != 20u32) return 6u32;
    if ($::runtime(carry_memory(0u32)) != 0u32 || carried_word != 7u32 ||
        $::runtime(carry_memory(4u32)) != 46u32 || carried_word != 19u32 ||
        $::runtime(carry_memory(9u32)) != 171u32 || carried_word != 34u32) return 7u32;
    return 0u32;
}
global u32 test_main() { return test_entry(); }
