// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#define LIFT(v, n) ((v) << (n))
#define WEAVE(v) (LIFT(v, 3) | LIFT(v, 0))
argument_recursion: LIFT(WEAVE(1), 6)
#define PASS(v) v
nested_argument: PASS(PASS(7))
bare_function: PASS(PASS)(4)
#define APPLY(v) PASS(v)
nested_bare: PASS(APPLY)(PASS)(5)
#define MIRROR(v) v v
bare_pair: MIRROR(MIRROR)(2)
#define CYCLE(v) CYCLE(v)
self_reference: PASS(CYCLE(CYCLE(3)))
#define NORTH SOUTH
#define SOUTH NORTH
indirect_reference: PASS(NORTH)
#define ALIAS PASS
replacement_boundary: ALIAS(11)
#define SUFFIX(v) v##_TAIL
#define PREFIX(v) HEAD_##v
#define TOKEN 17
#define TOKEN_TAIL 23
#define HEAD_TOKEN 29
raw_suffix: SUFFIX(TOKEN)
raw_prefix: PREFIX(TOKEN)
#define JOIN(a, b) a##b
#define JOIN3(a, b, c) a##b##c
paste_rescan: JOIN(TO, KEN)
empty_left: JOIN(, TOKEN)
empty_right: JOIN(TOKEN, )
empty_both: JOIN(, )
empty_middle: JOIN3(TO, , KEN)
boundary_tokens: JOIN(a b, c d)
#define SPELL(v) #v
stringify_raw: SPELL(TOKEN)
stringify_spaces: SPELL( a   +   "b\\c" )
#define BOTH(v) #v, v, v##_TAIL
mixed_uses: BOTH(TOKEN)
#define UNUSED(v) 31
unused_argument: UNUSED(CYCLE(9))
literal_parameter: PASS("v TOKEN")
#define PLUS +
separate_tokens: PLUS+
#define V_Q 7
#define V_R 8
#define V_PICK(a) V_##a
#define V_PICK2(a, b) (V_##a + V_##b)
#define V_FWD(...) V_PICK(__VA_ARGS__)
#define V_FWD2(...) V_PICK2(__VA_ARGS__)
#define V_ARGS(...) V_PICK2($::macro::args)
forwarded_paste: V_FWD(Q) V_FWD2(Q, R) V_ARGS(R, Q)
#define V_SPELL(first, ...) #first #__VA_ARGS__
stringify_variadic: V_SPELL(x , y,  z)
#ifdef $::source::layout
#error only ld defines $::source::layout
#endif
#define Q_SPELL(v) #v
#define Q_STR(v) Q_SPELL(v)
#define Q_HOOK(fn) Q_STR(dbg::hook::fn)
qualified_parameter: Q_HOOK(dprintf)
#define Q_JOIN(a, b) a##b
#define Q_PASTE(fn) Q_STR(Q_JOIN(dbg::hook::, fn))
qualified_paste: Q_PASTE(dprintf)
#define q::RATE 7
#define Q_RATE(ns) ns::RATE
#define Q_FIXED(RATE) q::RATE
qualified_rescan: Q_RATE(q) Q_JOIN(q::, RATE) Q_JOIN(q, ::RATE) Q_FIXED(LIMIT)
