// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct lanes { f32 x; f32 y; f32 z; };
struct padded_lanes { f32 pad; struct lanes data; };
struct inputs { struct lanes *left; struct padded_lanes *right; };
global f32 observed[6];

[[noinline]] global void observe_lanes(struct lanes *a, struct lanes *b) {
    observed[0] = a->x; observed[1] = a->y; observed[2] = a->z;
    observed[3] = b->x; observed[4] = b->y; observed[5] = b->z;
}
static void fill_lanes(struct lanes *dst, struct inputs *src) {
    if (src->left != 0) {
        struct lanes copy = *src->left;
        dst->x = copy.x + src->right->data.x;
        dst->y = copy.y + src->right->data.y;
        dst->z = copy.z + src->right->data.z;
    } else *dst = src->right->data;
}
[[noinline]] global void reuse_lanes(struct inputs *src) {
    struct lanes a, b;
    fill_lanes(&a, src);
    fill_lanes(&b, src);
    observe_lanes(&a, &b);
}

// Publishing the address makes later loaded pointers potential aliases.
global u32 *published;
global u32 anchor;
[[noinline]] global void publish_word(u32 *p) { published = p; }
[[noinline]] global u32 after_publication(u32 seed) {
    u32 cell[2] = {seed, 0u32};
    publish_word(cell);
    u32 *p = published;
    u32 before = *p;
    cell[0] = seed + 7u32;
    return *p - before;
}

// A capture in the body reaches the next iteration's loads.
[[noinline]] global u32 next_iteration(u32 n) {
    u32 cell[2] = {0u32, 0u32};
    u32 total = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        u32 *p = published;
        u32 before = *p;
        cell[0] = i + 10u32;
        total += *p - before;
        publish_word(cell);
    }
    return total;
}

// The merge passes both origins to the capturing call.
[[noinline]] global u32 merged_publication(bool choose, u32 seed) {
    u32 a[2] = {seed, 0u32};
    u32 b[2] = {seed, 0u32};
    u32 *selected;
    if (choose) selected = a;
    else selected = b;
    publish_word(selected);
    u32 *p = published;
    u32 before = *p;
    a[0] = seed + 3u32;
    b[0] = seed + 5u32;
    return *p - before;
}

// Address decomposition stops at the second variable displacement. It is
// still a pointer into the local, even without any capture.
[[noinline]] global u32 derived_address(u32 i, u32 j, u32 k) {
    u32 cell[8] = {1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32};
    u32 *p = cell + i;
    u32 *q = p + j;
    u32 before = *q;
    cell[k] += 9u32;
    return *q - before;
}

// A conversion to an integer also captures the address.
global uptr encoded;
[[noinline]] global void encode_word(u32 *p) { encoded = (uptr)p; }
[[noinline]] global u32 integer_publication(u32 seed) {
    u32 cell[2] = {seed, 0u32};
    encode_word(cell);
    u32 *p = (u32 *)encoded;
    u32 before = *p;
    cell[0] += 11u32;
    return *p - before;
}
[[noinline]] global u32 *return_word(u32 *p) { return p; }
[[noinline]] global u32 returned_address(u32 seed) {
    u32 cell[2] = {seed, 0u32};
    u32 *p = return_word(cell);
    u32 before = *p;
    cell[0] += 13u32;
    return *p - before;
}

// A callee can use or return an integer argument as an address.
[[noinline]] global void write_at(uptr address, u32 value) { *(u32 *)address = value; }
[[noinline]] global uptr pass_address(uptr address) { return address; }
[[noinline]] global u32 integer_argument(u32 value) {
    u32 cell = 3u32;
    write_at((uptr)&cell, value);
    return cell;
}
[[noinline]] global u32 integer_result(u32 value) {
    u32 cell = 3u32;
    *(u32 *)pass_address((uptr)&cell) = value;
    return cell;
}

// Both inputs and the previously computed sum arrive through PHIs.
[[noinline]] global f32 sum_at_join(bool choose, f32 *p) {
    f32 x, y, prior;
    if (choose) { x = p[0]; y = p[1]; prior = x + y; }
    else { x = p[2]; y = p[3]; prior = x + y; }
    observed[0] = prior;
    return x + y;
}

global u32 test_entry() {
    struct lanes lhs = {1.0f32, 2.0f32, 4.0f32};
    struct padded_lanes rhs = {0.0f32, {8.0f32, 16.0f32, 32.0f32}};
    struct inputs src = {&lhs, &rhs};
    $::runtime(reuse_lanes(&src));
    if (observed[0] != 9.0f32 || observed[1] != 18.0f32 || observed[2] != 36.0f32 ||
        observed[3] != 9.0f32 || observed[4] != 18.0f32 || observed[5] != 36.0f32) return 1u32;
    src.left = 0;
    $::runtime(reuse_lanes(&src));
    if (observed[0] != 8.0f32 || observed[1] != 16.0f32 || observed[2] != 32.0f32 ||
        observed[3] != 8.0f32 || observed[4] != 16.0f32 || observed[5] != 32.0f32) return 2u32;
    if ($::runtime(after_publication(23u32)) != 7u32) return 3u32;
    anchor = 91u32;
    published = &anchor;
    if ($::runtime(next_iteration(4u32)) != 3u32 || anchor != 91u32) return 4u32;
    if ($::runtime(merged_publication((bool)1u32, 31u32)) != 3u32 ||
        $::runtime(merged_publication((bool)0u32, 31u32)) != 5u32) return 5u32;
    if ($::runtime(derived_address(1u32, 2u32, 3u32)) != 9u32 ||
        $::runtime(derived_address(1u32, 2u32, 4u32)) != 0u32) return 6u32;
    if ($::runtime(integer_publication(37u32)) != 11u32) return 7u32;
    if ($::runtime(returned_address(41u32)) != 13u32) return 8u32;
    f32 values[4] = {1.0f32, 2.0f32, 4.0f32, 8.0f32};
    if ($::runtime(sum_at_join((bool)1u32, values)) != 3.0f32 || observed[0] != 3.0f32 ||
        $::runtime(sum_at_join((bool)0u32, values)) != 12.0f32 || observed[0] != 12.0f32) return 9u32;
    if ($::runtime(integer_argument(37u32)) != 37u32) return 10u32;
    if ($::runtime(integer_result(41u32)) != 41u32) return 11u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
