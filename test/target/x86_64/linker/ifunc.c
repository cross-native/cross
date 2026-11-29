// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <string.h>

static int implementation(void) { return 23; }
static int (*resolve(void))(void) { return implementation; }
static int choose(void) __attribute__((ifunc("resolve")));
static int (*volatile callback)(void) = choose;

int main(int argc, char **argv) {
    return choose() != 23 || callback() != 23 || strlen(argv[argc - 1]) == 0;
}
