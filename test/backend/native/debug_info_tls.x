// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifdef DYNAMIC_TLS
[[thread_local, tls_model("global-dynamic")]] global i32 global_tls = 31;
[[thread_local, tls_model("local-dynamic")]] static i32 local_tls;

global void touch_dynamic(in i32 value) {
    global_tls += value;
    local_tls += value;
}
#else
[[thread_local, tls_model("local-exec")]] global i32 exec_tls = 17;
[[thread_local, tls_model("initial-exec")]] global i32 initial_tls;

global void touch_static(in i32 value) {
    exec_tls += value;
    initial_tls += value;
}
#endif
