// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
extern __thread int initialized;
static __thread int empty __attribute__((aligned(64), tls_model("local-dynamic")));

int *dynamic_address(void) { return &initialized; }
int *local_address(void) { return &empty; }
