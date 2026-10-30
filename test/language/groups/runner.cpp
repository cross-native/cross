// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Each group bumps its own private counter; lib calls app's global.
extern "C" unsigned app_bump();
extern "C" unsigned lib_bump();
extern "C" unsigned plain_value();

int main() {
    app_bump();
    app_bump();
    const unsigned app = app_bump();
    const unsigned lib = lib_bump();
    return app == 3 && lib == 701 && plain_value() == 42 ? 0 : 1;
}
