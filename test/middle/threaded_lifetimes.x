// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct triple { f32 x; f32 y; f32 z; };
struct tagged_triple { f32 tag; struct triple value; };
struct sources { struct triple *left; struct tagged_triple *right; };
global f32 observed;

[[noinline]] static void consume(struct triple *first, struct triple *second) {
    observed = first->x + first->y + first->z + second->x + second->y + second->z;
}

static void combine(struct triple *result, struct sources *source) {
    if (source->left != 0) {
        struct triple saved;
        saved.x = source->left->x;
        saved.y = source->left->y;
        saved.z = source->left->z;
        result->x = saved.x + source->right->value.x;
        result->y = saved.y + source->right->value.y;
        result->z = saved.z + source->right->value.z;
    } else {
        result->x = source->right->value.x;
        result->y = source->right->value.y;
        result->z = source->right->value.z;
    }
}

[[noinline]] global void repeated_triples(struct sources *source, u32 count) {
    struct triple first;
    for (u32 i = 0u32; i < count; ++i) {
        combine(&first, source);
        struct triple second;
        if (source->left != 0) {
            struct triple saved;
            saved.x = source->left->x;
            saved.y = source->left->y;
            saved.z = source->left->z;
            second.x = saved.x + source->right->value.x;
            second.y = saved.y + source->right->value.y;
            second.z = saved.z + source->right->value.z;
        } else {
            second.x = source->right->value.x;
            second.y = source->right->value.y;
            second.z = source->right->value.z;
        }
        consume(&first, &second);
    }
}

[[noinline]] static u32 adjust(u32 value) { return value * 3u32 + 1u32; }
[[noinline]] static u32 read_edges(u32 *words) { return words[0] + words[15]; }
[[noinline]] static void write_edges(u32 *words, u32 value) {
    words[0] = value;
    words[15] = value + 2u32;
}
[[noinline]] static u32 *identity(u32 *words) { return words; }

// The join's object starts on both specialized paths. Both read it; after
// the scope ends its storage may be shared with the sibling's object.
[[noinline]] global u32 split_storage(u32 flag, u32 value) {
    u32 bias;
    if (flag != 0u32) bias = adjust(value);
    else bias = adjust(value + 7u32);
    u32 answer;
    {
        u32 words[16];
        words[0] = bias;
        words[15] = value;
        if (flag != 0u32) answer = read_edges(&words[0]) + 3u32;
        else answer = read_edges(&words[0]) + 9u32;
    }
    {
        u32 sibling[16];
        write_edges(&sibling[0], value + 11u32);
        answer = answer + read_edges(&sibling[0]);
    }
    return answer;
}

// A backedge bypasses the declaration. Its slot must remain distinct even
// when a different, correlated branch is threaded inside the scope.
[[noinline]] global u32 bypassed_storage(u32 flag, u32 count) {
    u32 *saved = 0;
    u32 result = 0u32;
    {
        u32 retained[16];
        saved = identity(&retained[0]);
        write_edges(saved, 41u32);
again:
        u32 bias;
        if (flag != 0u32) bias = adjust(count);
        else bias = adjust(count + 7u32);
        {
            u32 scratch[16];
            scratch[0] = bias;
            scratch[15] = count;
            if (flag != 0u32) result = read_edges(&scratch[0]) + 3u32;
            else result = read_edges(&scratch[0]) + 9u32;
        }
        --count;
        if (count == 0u32) return result + read_edges(saved);
    }
    goto again;
}

global u32 test_entry() {
    struct triple left = {1.0f32, 2.0f32, 4.0f32};
    struct tagged_triple right = {0.0f32, {8.0f32, 16.0f32, 32.0f32}};
    struct sources source = {&left, &right};
    for (u32 i = 0u32; i < 12u32; ++i) {
        source.left = (i & 1u32) != 0u32 ? &left : 0;
        observed = -1.0f32;
        $::runtime(repeated_triples(&source, i));
        f32 expected = i == 0u32 ? -1.0f32 :
            ((i & 1u32) != 0u32 ? 126.0f32 : 112.0f32);
        if (observed != expected) return i + 1u32;
        for (u32 flag = 0u32; flag < 2u32; ++flag) {
            u32 bias = flag != 0u32 ? i * 3u32 + 1u32 : (i + 7u32) * 3u32 + 1u32;
            u32 extra = flag != 0u32 ? 3u32 : 9u32;
            if ($::runtime(split_storage(flag, i)) != bias + i + extra + 2u32 * i + 24u32)
                return 20u32 + flag;
            if ($::runtime(bypassed_storage(flag, i + 1u32)) !=
                (flag != 0u32 ? 4u32 : 25u32) + 1u32 + extra + 84u32)
                return 30u32 + flag;
        }
    }
    return 0u32;
}

global u32 test_main() { return test_entry(); }
