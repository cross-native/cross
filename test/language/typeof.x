// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static u16 sample = 17;
#include "typeof.xh"
#include "typeof.xh"

reading read_sample(reading x) { return x; }
struct packet { typeof(sample) tag; typeof(u8[2]) data; };
static struct packet source = {7, {1, 2}};
static typeof(source) copy = {11, {8, 9}};
struct incomplete;
struct incomplete *opaque;
typedef typeof(*opaque) incomplete;
void missing(out i32 result);
i32 sink;
typeof(missing(sink)) *unused_result;

typedef u32 big [[byte_order("big")]];
typedef u32 line [[aligned(16)]];
typedef i16 lanes [[ext_vector_type(4)]];
volatile big [[atomic]] counter;
typedef typeof(counter) counter_type;
typedef volatile big [[atomic]] counter_type;
typedef u32 [[address_space("flat32")]] *flat;
flat restrict base;
typedef typeof(base) restricted;
typedef flat restrict restricted;
$::static_assert(sizeof(typeof(base)) == 4, "address space");
struct flags { u32 f : 3; };
struct flags bits;
$::static_assert(sizeof(typeof(+bits.f)) == 4, "promoted bit-field");

static line aligned_word = 0;
static u32 plain_word [[aligned(16)]] = 0;

$::static_assert(sizeof(typeof(copy.data)) == 2, "member array");
$::static_assert(sizeof(typeof("abc")) == 4, "string array");
$::static_assert($::alignof(typeof(aligned_word)) == 16, "type alignment");
$::static_assert($::alignof(typeof(plain_word)) == $::alignof(u32), "object alignment");
$::static_assert($::offsetof(typeof(copy), data[1]) == 3, "member offset");
$::static_assert(sizeof(typeof(1)) == 4 && sizeof(typeof(sample + 1u64)) == 8, "values");

[[abi("x"), noinline]] static i32 step(i32 x) { return x + 1; }
typedef typeof(step) *callback;
typedef i32 (*callback)(i32) [[abi("x")]];
typeof(step) next;
[[abi("x")]] i32 next(i32 x) { return x + 1; }
static i32 apply(typeof(step) f, i32 x) {
    typeof(f) copy_fn = f;
    return copy_fn(x);
}
static i32 tail(typeof(source.data) p) {
    typeof(p) q = p;
    return sizeof(q) == sizeof(u8 *) ? q[1] : -1;
}

struct box<T> { typeof(*(T *)0) item; };
struct box<u16> packet_box;
typedef typeof(packet_box.item) word;
static typeof(T) select_second<T>(T x, typeof(x) y) {
    struct box<typeof(x)> b = {y};
    typeof(b.item) result = b.item;
    return result;
}
static struct cell { typeof(T) value; } wrap<T>(T v) {
    struct cell c = {v};
    return c;
}
T declared<T>(T x);
typedef typeof(declared(1u16)) word;
typedef u16 word;
typedef typeof(declared<u16>) *generic_callback;
typedef u16 (*generic_callback)(u16);
static T identity<T>(T x) { return x; }
static u32 compute(u16 x) {
    typeof(x + 1u32) y = (typeof(x + 1u32))x;
    return y + select_second(x, 3);
}
$::static_assert(compute(9) == 12, "translation-time types");

[[macro]]
static $::meta::tokens save($::meta::tokens input) {
    $::meta::tokens temp = $::meta::gensym("tmp");
    return $::quote {
        typeof($::unquote(input)) $::unquote(temp) = $::unquote(input);
        if ($::unquote(temp) != 20) return 7;
    };
}

[[macro]]
static $::meta::tokens reflected($::meta::tokens input) {
    $::meta::type t = $::meta::type($::quote { typeof($::unquote(input)) });
    $::static_assert($::meta::same_type(t, $::meta::type($::quote { u16 })) ||
                     $::meta::same_type(t, $::meta::type($::quote { u16[3] })), "caller type");
    return $::meta::type_tokens(t);
}

[[noinline]] static i32 arrays(uptr n) {
    u16 a[n++];
    typeof(a) b;
    typeof(a) *p = &a;
    b[0] = 2;
    return n == 6 && sizeof(b) == 10 && sizeof(typeof(a)) == 10 &&
           sizeof(*p) == 10 && b[0] == 2 ? 0 : 6;
}

static void assign(out i32 result) {
    typeof(result) x;
    typeof(missing(result)) *p = (void *)0;
    typeof(x) y = p == (void *)0 ? 20 : 0;
    result = y;
}

global i32 test_entry() {
    typeof(sample) x = read_sample(sample);
    const typeof(x) *p = &x;
    typedef typeof(p) pointer;
    typedef const u16 *pointer;
    if (*p != 17 || compute(9) != 12) return 1;
    u16 a[] = {10, 11, 12};
    reflected!(a) block;
    if (sizeof(block) != sizeof(a)) return 10;
    typeof((a)) b = {21, 22, 23};
    if (sizeof(b) != 6 || b[2] != 23 || tail(copy.data) != 9) return 2;
    typeof(step) *fn = step;
    typeof(fn) fp = fn;
    if (apply(fp, 5) != 6 || next(6) != 7 || identity<typeof(fn)>(fp)(11) != 12) return 3;
    typeof(source) record = (typeof(source)){13, {4, 5}};
    if (record.tag != 13 || select_second(3u64, 9) != 9 || wrap(x).value != 17 ||
        wrap(19u32).value != 19 || select_second(source, record).data[0] != 4) return 4;
    lanes v = {1, 2, 3, 4};
    typeof(v[1]) lane = 7;
    typeof(v + v) twice = v + v;
    if (sizeof(lane) != 2 || twice[3] != 8) return 5;
    i32 i;
    assign(i);
    save!(i++);
    if (i != 21) return 8;
    reflected!(x++) z = x;
    if (z != 17 || x != 17 || sizeof(z) != 2) return 9;
    return arrays(5);
}

global i32 test_main() { return test_entry(); }
