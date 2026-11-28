// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Sample { i32 channel; i32 reading; };

[[noinline]] global i32 classify(u32 choice, void (*fill)(struct Sample *)) {
    struct Sample sample;
    fill(&sample);
    if (choice == 1) sample.reading += 7;
    else if (choice == 2) sample.reading -= 4;
    if (sample.reading == 8) sample.reading = 20;
    return sample.reading;
}

static void supply(struct Sample *sample) {
    sample->reading = 12;
}

global i32 test_entry() {
    return classify(0, supply) != 12 || classify(1, supply) != 19 ||
           classify(2, supply) != 20;
}

global i32 test_main() { return test_entry(); }
