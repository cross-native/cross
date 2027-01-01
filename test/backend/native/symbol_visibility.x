// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[visibility("hidden"), link_name("cross_hidden_function")]]
global u32 hidden_function() {
    return 31u32;
}

[[visibility("protected"), link_name("cross_protected_function")]]
global u32 protected_function() {
    return 37u32;
}

[[visibility("internal"), link_name("cross_internal_function")]]
global u32 internal_function() {
    return 41u32;
}

[[visibility("hidden"), link_name("cross_hidden_object")]]
global u32 hidden_object = 43u32;

[[visibility("protected"), link_name("cross_protected_object")]]
global u32 protected_object = 47u32;

[[visibility("internal"), link_name("cross_internal_object")]]
global u32 internal_object = 53u32;

i32 imported_function();
i32 imported_object;

global i32 plain_function() { return imported_function() + imported_object; }
global i32 plain_object = 1;

[[visibility("default")]] global i32 public_function() { return 2; }
[[visibility("default")]] global i32 public_object = 3;

[[visibility("default")]] i32 declared_public_function();
[[visibility("protected")]] i32 declared_protected_function();
[[visibility("default")]] i32 declared_public_object;
[[visibility("protected")]] i32 declared_protected_object;

global i32 declared_public_function() { return 4; }
global i32 declared_protected_function() { return 5; }
global i32 declared_public_object = 6;
global i32 declared_protected_object = 7;
