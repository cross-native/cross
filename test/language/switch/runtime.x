// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
[[noinline]] global i32 case_value(in i32 value) { return value + 11; }
[[noinline]] global i32 case_other(in i32 value) { return value * 3; }

global i32 dispatch(in i32 op) {
    i32 result = 0;
    switch (op) {
    case 0:
        result += case_value(op);
    case 1:
        result += 2;
        break;
    case 2:
        result = 7;
        switch (op) {
        case 2:
            result += 5;
            break;
        default:
            result += 99;
        }
        break;
    case 3:
        result = case_other(op);
        break;
    default:
        result = 40;
    }
    return result;
}

global i32 dense(in i32 op) {
    i32 result = 0;
    switch (op) {
    case 0: result += case_value(op); break;
    case 1: result += case_other(op); break;
    case 2: result += case_value(op); break;
    case 3: result += case_other(op); break;
    case 4: result += case_value(op); break;
    case 5: result += case_other(op); break;
    case 6: result += case_value(op); break;
    case 7: result += case_other(op); break;
    case 8: result += case_value(op); break;
    case 9: result += case_other(op); break;
    default: result = -1;
    }
    return result;
}

// Keep the selector live on both routes to the default.
global i32 reordered(in i32 op) {
    i32 result;
    switch (op) {
    case 0: result = 10; break;
    case 1: result = 13; break;
    case 2: result = 9; break;
    case 3: result = 5; break;
    case 4: result = 8; break;
    case 5: result = 19; break;
    case 7: result = 11; break;
    case 6: result = 14; break;
    case 8:
    case -4: result = 15; break;
    case -1: result = 3; break;
    case -2: result = 6; break;
    default: result = 21; break;
    }
    return result ^ op;
}

// The compare and the table bias both need a full-width constant.
global u64 wide_range(in u64 op) {
    switch (op) {
    case 0xf000000000000001u64: return op + 11u64;
    case 0xf000000000000002u64: return op + 3u64;
    case 0xf000000000000003u64: return op + 8u64;
    case 0xf000000000000004u64: return op + 9u64;
    case 0xf000000000000005u64: return op + 2u64;
    case 0xf000000000000006u64: return op + 7u64;
    case 0xf000000000000007u64: return op + 6u64;
    case 0xf000000000000008u64: return op + 1u64;
    case 0xf000000000000009u64: return op + 4u64;
    case 0xf00000000000000au64: return op + 5u64;
    case 0xf00000000000000bu64: return op + 10u64;
    case 0xf00000000000000cu64: return op + 12u64;
    default: return op;
    }
}

// With loop motion disabled the only use of op is the dispatch itself.
global u32 roll(in u32 op, u32 x, u32 n) {
    while (n--) {
        switch (op) {
        case 0: x ^= 21u32; break;
        case 1: x += 16u32; break;
        case 2: x *= 5u32; break;
        case 3: x += 29u32; break;
        case 4: x >>= 2u32; break;
        case 5: x ^= 1u32; break;
        case 6: x += 7u32; break;
        case 7: x *= 2u32; break;
        case 8: x -= 5u32; break;
        case 9: x += 10u32; break;
        default: x++; break;
        }
    }
    return x;
}

global i32 dense_unreachable(in i32 op) {
    switch (op) {
    case 0: return case_value(op);
    case 1: return case_other(op);
    case 2: return case_value(op);
    case 3: return case_other(op);
    case 4: return case_value(op);
    case 5: return case_other(op);
    case 6: return case_value(op);
    case 7: return case_other(op);
    case 8: return case_value(op);
    case 9: return case_other(op);
    default: $::unreachable();
    }
}

global i32 dense_assumed(in i32 op) {
    $::assume(op < 10u32);
    switch (op) {
    case 0: return case_value(op);
    case 1: return case_other(op);
    case 2: return case_value(op);
    case 3: return case_other(op);
    case 4: return case_value(op);
    case 5: return case_other(op);
    case 6: return case_value(op);
    case 7: return case_other(op);
    case 8: return case_value(op);
    case 9: return case_other(op);
    default: return -2;
    }
}

enum Mode [[underlying(u32)]] { Zero = 0, One = 1, Two = 2 };
global i32 enum_dispatch(in enum Mode mode) {
    switch (mode) {
    // Enumerators are intentionally matched by their underlying values.
    case 0u32: return 10;
    case 1u32: return 20;
    default: return 30;
    }
}

global i32 switch_entry(in i32 op) {
    i32 total = dispatch(op) + dense(op);
    if (op >= 0 && op < 10) total += dense_assumed(op);
    total += enum_dispatch(1u32);
    i32 i = 0;
    while (i < 3) {
        switch (op) {
        case 11:
            ++i;
            continue;
        default:
            break;
        }
        total += i;
        ++i;
    }
    return total;
}

global i32 no_default(in i32 op) {
    i32 result = 0;
    switch (op) {
    case 4:
        result = 44;
        break;
    }
    return result;
}

global i32 single_case(in i32 op) {
    switch (op) case 1: return 71;
    return 0;
}

global i32 selector_counter = 0;
global i32 next_selector() {
    ++selector_counter;
    return selector_counter;
}
global i32 selector_once() {
    switch (next_selector()) {
    case 1: return 10;
    default: return selector_counter;
    }
}

[[eval_only]] static i32 eval_switch(in i32 op) {
    i32 result = 0;
    switch (op) {
    case -1:
    case 0:
        result = 10;
        result += 3;
        break;
    case 1: {
        i32 result = 5;
        switch (result) {
        case 5: result += 7; break;
        default: return 99;
        }
        return result;
    }
    default: result = 20;
    }
    switch (op) { result = 99; }
    return result;
}
global i32 evaluated_switch() {
    return eval_switch(-1) + eval_switch(0) + eval_switch(1) + eval_switch(8);
}

global i32 conditional_assume(in u32 op, in u32 flag) {
    if (flag) $::assume(op < 10u32);
    switch (op) {
    case 0: return case_value(op);
    case 1: return case_other(op);
    case 2: return case_value(op);
    case 3: return case_other(op);
    case 4: return case_value(op);
    case 5: return case_other(op);
    case 6: return case_value(op);
    case 7: return case_other(op);
    case 8: return case_value(op);
    case 9: return case_other(op);
    default: return -3;
    }
}
