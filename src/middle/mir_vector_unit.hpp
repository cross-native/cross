// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "target/subtarget.hpp"

#include <memory>

namespace cross::mir {

// For targets with separately addressed vector registers. Values enter
// and leave the unit as the same parts used by scalar vector lowering.
class VectorEmitter {
public:
    virtual ValueId constant(hir::TypeId type, std::uint64_t bits) = 0;
    virtual ValueId cast(hir::TypeId type, ValueId value, CastOperation op = CastOperation::Reinterpret) = 0;
    virtual ValueId lane(ValueId value, unsigned i) = 0;
    virtual ValueId reinterpret_lane(ValueId value, hir::TypeId type, unsigned i) = 0;
    virtual ValueId instruction(ManagedValue value) = 0;
    virtual ValueId piece(const ManagedValue& access, ValueId base, hir::TypeId type, unsigned index,
                          unsigned alignment, std::optional<ValueId> store, bool last) = 0;
    virtual ValueId address(const ManagedValue& access) = 0;
    virtual ValueId binary(BinaryOperation op, hir::TypeId type, ValueId a, ValueId b) = 0;
    virtual ValueId emit(const InstructionEntry& form, hir::TypeId result,
                         std::initializer_list<ValueId> operands, std::optional<EffectId> effect) = 0;
    virtual void bind(ValueId value, unsigned i, ValueId scalar) = 0;
protected:
    ~VectorEmitter() = default;
};

class VectorUnit {
public:
    virtual ~VectorUnit() = default;
    virtual bool native_registers() const { return false; }
    virtual bool lower(ManagedValue value) = 0;
    virtual void flush() = 0;
};

// Also select the packed operations introduced by the vectorizers,
// after source-level vectors and their ABI interfaces have been lowered.
void lower_packed_vectors(ManagedFunction& function, hir::Module& module, const Subtarget& target,
                          const CompilerOptions& options);
class ConstantObjects;
void fold_vector_objects(ManagedModule& module, hir::Module& hir, const Subtarget& target,
                         const ConstantObjects& objects);
void place_vector_constants(ManagedModule& module, hir::Module& hir, const Subtarget& target,
                            const CompilerOptions& options);
bool packed_scalar_product(const Subtarget& target);
bool packed_vector_unit(const Subtarget& target);
bool vector_unit_instruction(const InstructionEntry& form);
std::unique_ptr<VectorUnit> mmi_unit(VectorEmitter& emitter, ManagedFunction& function,
                                     hir::Module& module, const Subtarget& target,
                                     const CompilerOptions& options);
std::unique_ptr<VectorUnit> rsp_unit(VectorEmitter& emitter, ManagedFunction& function,
                                     hir::Module& module, const Subtarget& target, bool packed);
std::unique_ptr<VectorUnit> vector_unit_for(VectorEmitter& emitter, ManagedFunction& function,
                                            hir::Module& module, const Subtarget& target,
                                            const CompilerOptions& options, bool packed);

} // namespace cross::mir
