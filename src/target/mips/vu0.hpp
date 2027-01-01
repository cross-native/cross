// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir_vector_unit.hpp"

namespace cross::mir {

// Both units can hold the same four words. Share the MMI lowering's
// joins and splits at scalar consumers and ABI boundaries.
struct Quadwords {
    virtual ValueId read(ValueId id) = 0;
    virtual ValueId low_word(ValueId reg) = 0;
    virtual void bind(ValueId id, ValueId reg) = 0;
protected:
    ~Quadwords() = default;
};

std::unique_ptr<VectorUnit> vu0_unit(VectorEmitter& out, ManagedFunction& f, hir::Module& m,
                                    const Subtarget& cpu, const CompilerOptions& options,
                                    Quadwords& gprs);

} // namespace cross::mir
