// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <csignal>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C" int test_entry();

int main() {
    const rlimit limit{0, 0};
    setrlimit(RLIMIT_CORE, &limit);
    const auto child = fork();
    if (child < 0) return 1;
    if (child == 0) _exit(test_entry());
    int status{};
    if (waitpid(child, &status, 0) != child) return 2;
    return WIFSIGNALED(status) && WTERMSIG(status) == SIGILL ? 0 : 3;
}
