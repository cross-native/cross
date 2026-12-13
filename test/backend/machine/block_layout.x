// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[runtime_only, noinline]]
static i32 layout_choice(in i32 condition) {
    i32 result;
    if (condition) {
        result = 11;
    } else {
        result = 7;
    }
    return result + 3;
}

// Its calls are specialized at -O3; `used` keeps the body the test inspects.
[[runtime_only, noinline, used]]
static u64 scheduled_choice(in bool choose, in u64 left, in u64 right) {
    if (choose) {
        return left + right;
    }
    u64 product = left * right;
    return (product ^ 9) + 1;
}

[[runtime_only, noinline, link_name("small_choice")]]
global i32 small_choice(in u64 source) {
    switch (source & 7u64) {
    case 0: return 3;
    case 1: return 5;
    case 2: return 7;
    case 3: return 11;
    case 4: return 13;
    case 5: return 17;
    case 6: return 19;
    default: return 23;
    }
}

[[runtime_only, noinline, link_name("dense_choice")]]
global i32 dense_choice(in u64 source) {
    u64 selector = source & 15u64;
    i32 result;
    if (selector == 0u64) {
        result = 3;
    } else if (selector == 1u64) {
        result = 5;
    } else if (selector == 2u64) {
        result = 7;
    } else if (selector == 3u64) {
        result = 11;
    } else if (selector == 4u64) {
        result = 13;
    } else if (selector == 5u64) {
        result = 17;
    } else if (selector == 6u64) {
        result = 19;
    } else if (selector == 7u64) {
        result = 23;
    } else if (selector == 8u64) {
        result = 29;
    } else if (selector == 9u64) {
        result = 31;
    } else if (selector == 10u64) {
        result = 37;
    } else if (selector == 11u64) {
        result = 41;
    } else if (selector == 12u64) {
        result = 43;
    } else if (selector == 13u64) {
        result = 47;
    } else if (selector == 14u64) {
        result = 53;
    } else {
        result = 59;
    }
    return result;
}

[[runtime_only, noinline, link_name("dense_choice_wide")]]
global i32 dense_choice_wide(in u64 selector) {
    i32 result;
    if (selector == 0u64) {
        result = 3;
    } else if (selector == 1u64) {
        result = 5;
    } else if (selector == 2u64) {
        result = 7;
    } else if (selector == 3u64) {
        result = 11;
    } else if (selector == 4u64) {
        result = 13;
    } else if (selector == 5u64) {
        result = 17;
    } else if (selector == 6u64) {
        result = 19;
    } else if (selector == 7u64) {
        result = 23;
    } else if (selector == 8u64) {
        result = 29;
    } else if (selector == 9u64) {
        result = 31;
    } else if (selector == 10u64) {
        result = 37;
    } else if (selector == 11u64) {
        result = 41;
    } else {
        result = 43;
    }
    return result;
}

[[runtime_only, noinline, link_name("nested_layout")]]
global u64 nested_layout(in u64 extent) {
    u64 total = 0u64;
    u64 outer = 0u64;
    while (outer < extent) {
        u64 inner = 0u64;
        while (inner < outer + 3u64) {
            total += (outer ^ inner) + 1u64;
            inner += 1u64;
        }
        total ^= outer * 5u64;
        outer += 1u64;
    }
    return total;
}

global i32 block_layout_entry() {
    if (layout_choice(1) + layout_choice(0) != 24) {
        return 0;
    }
    if (scheduled_choice(1, 2, 3) != 5) {
        return 0;
    }
    if (small_choice(0) != 3 || small_choice(6) != 19 || small_choice(15) != 23) {
        return 0;
    }
    if (dense_choice(0) != 3 || dense_choice(3) != 11 ||
        dense_choice(6) != 19 || dense_choice(14) != 53 || dense_choice(31) != 59) {
        return 0;
    }
    if (dense_choice_wide(0) != 3 || dense_choice_wide(7) != 23 ||
        dense_choice_wide(11) != 41 || dense_choice_wide(99) != 43) {
        return 0;
    }
    if (nested_layout(4u64) != 74u64) {
        return 0;
    }
    return scheduled_choice(0, 2, 3) == 16;
}
