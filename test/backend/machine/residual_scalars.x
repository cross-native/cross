// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global f32 residual_uw_to_float(in u64 value) { return (f32)value; }
global f64 residual_uw_to_double(in u64 value) { return (f64)value; }
global u64 residual_float_to_uw(in f32 value) { return (u64)value; }
global u64 residual_double_to_uw(in f64 value) { return (u64)value; }
global f64 residual_minimum(in f64 a, in f64 b) { return $::fmin(a, b); }
global f32 residual_maximum(in f32 a, in f32 b) { return $::fmax(a, b); }
