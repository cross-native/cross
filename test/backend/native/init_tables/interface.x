// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 visits;

[[abi("table-compatible"), constructor]]
global void compatible() { visits += 1u32; }

[[abi("table-stricter"), constructor]]
global void stricter() { visits += 2u32; }
