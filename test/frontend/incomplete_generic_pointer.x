// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct opaque;
struct box<T> { T element; };
union slots<T> { T elements[2]; u32 tag; };
struct grouped<T> { struct { T value; } nested; };
struct late;
global struct box<struct late> *late_ptr;
struct late { i32 key; };
global struct grouped<struct opaque> *grouped_ptr;
global struct box<struct opaque> *box_ptr;
global union slots<struct box<struct opaque>> *slots_ptr;
static struct box<struct opaque *> ready = { 0 };

$::static_assert(sizeof(*late_ptr) == sizeof(i32), "later definition completes the instance");
$::static_assert(sizeof(ready) == sizeof(box_ptr), "pointer member has a size");
global i32 test_entry() { return grouped_ptr != 0 || box_ptr != 0 || slots_ptr != 0 || ready.element != 0; }
global i32 test_main() { return test_entry(); }
