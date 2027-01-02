// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/workers.hpp"
#include "middle/mir_transform.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <limits>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cross::mir {

namespace {

auto storage_origin(const MemoryAddress& address)
    -> std::optional<std::pair<MemoryAddress::Base, std::uint32_t>> {
    if (address.origin) return address.origin;
    if (address.base == MemoryAddress::Base::Value) return std::nullopt;
    return std::pair{address.base, address.id};
}

// Inlining and recursion can expose the same static to both sides of
// a call. A pointer with no known storage origin can also reach one.
bool may_be_inaccessible(const hir::Module& module, const MemoryAddress& address) {
    const auto origin = storage_origin(address);
    return !origin || (origin->first == MemoryAddress::Base::Object &&
                       module.object(hir::ObjectId{origin->second}).function_local_static());
}

std::optional<std::uint64_t> nonnegative_index_max(
    const ManagedFunction& function, const hir::Module& module,
    const TargetInfo& target, ValueId index) {
    const auto bits = module.address_bits;
    if (bits == 0 || bits > 64) return std::nullopt;
    const auto size = hir::natural_size(module, function.values[index.value].type, target);
    if (!size || *size * 8 != bits) return std::nullopt;
    const auto zeros = known_leading_zeros(function, module, index);
    if (zeros == 0) return std::nullopt;
    return (std::uint64_t{1} << (bits - zeros)) - 1;
}

// Where the record object of an access starts from its base: a constant
// offset into the record, or the member whose element the index selects,
// gives it.
std::optional<std::int64_t> record_start(const MemoryAccess& access) {
    const auto& address = access.address;
    if (!access.sharing || (address.index ? access.record_offset.has_value() : !access.record_offset))
        return std::nullopt;
    if (!address.index) return address.offset - static_cast<std::int64_t>(*access.record_offset);
    if (!access.record_end) return std::nullopt;
    return address.offset - address.within - static_cast<std::int64_t>(access.record_begin);
}

// Whether two accesses stay in distinct bytes of one record object.
bool distinct_members(const MemoryAccess& left, const MemoryAccess& right) {
    const auto start = record_start(left);
    if (!start || start != record_start(right)) return false;
    const auto x = *left.record_bytes(), y = *right.record_bytes();
    return x.first + x.second <= y.first || y.first + y.second <= x.first;
}

} // namespace

bool restrict_apart(const MemoryAddress& left, const MemoryAddress& right) {
    return (left.restricted & ~right.based) != 0 || (right.restricted & ~left.based) != 0;
}

bool may_alias(const MemoryAccess& left, const MemoryAccess& right) {
    const auto& x = left.address;
    const auto& y = right.address;
    if (restrict_apart(x, y)) return false;
    const bool x_identified = x.base != MemoryAddress::Base::Value;
    const bool y_identified = y.base != MemoryAddress::Base::Value;
    if (x_identified && y_identified) {
        if (x.base != y.base || x.id != y.id) return false;
    } else if (x_identified || y_identified) {
        const auto& identified = x_identified ? x : y;
        const auto& other = x_identified ? y : x;
        if (identified.base != MemoryAddress::Base::Slot) return !identified.hidden;
        return identified.escaped && !(identified.own && other.incoming);
    } else if (x.id != y.id) {
        return true;
    }
    if (x.index != y.index || x.scale != y.scale) return !distinct_members(left, right);
    const auto x_begin = static_cast<__int128_t>(x.offset);
    const auto y_begin = static_cast<__int128_t>(y.offset);
    return x_begin < y_begin + static_cast<__int128_t>(right.size) &&
           y_begin < x_begin + static_cast<__int128_t>(left.size);
}

namespace {

// Whether the record object that `other`, an access through a pointer,
// accesses may lie where it meets the bytes of `named`, which names a
// defined object.
bool fits_defined(const MemoryAccess& named, const MemoryAccess& other) {
    if (!named.defined || !other.sharing || other.address.base != MemoryAddress::Base::Value) {
        return true;
    }
    const auto offset = named.address.index ? std::nullopt : std::optional(named.address.offset);
    const auto bytes = other.record_bytes();
    return hir::record_meets_defined(*other.sharing, bytes ? std::optional(bytes->first) : std::nullopt,
                                     bytes ? bytes->second : other.size, *named.defined, offset, named.size);
}

// Whether the bytes that two accesses with records may reach in them meet.
bool records_may_meet(const MemoryAccess& left, const MemoryAccess& right) {
    const auto x = left.record_bytes(), y = right.record_bytes();
    return !x || !y || hir::records_may_meet(*left.sharing, x->first, x->second, *right.sharing, y->first, y->second);
}

bool compatible_access_types(const MemoryAccess& store, const MemoryAccess& load) {
    const auto& x = store.address;
    const auto& y = load.address;
    // Within one named object, only the members of one record type tell the
    // accesses apart: a definition may name storage for objects of any type.
    if (x.base != MemoryAddress::Base::Value && y.base != MemoryAddress::Base::Value)
        return !store.sharing || store.sharing != load.sharing || records_may_meet(store, load);
    if (x.base == y.base && x.id == y.id && x.index == y.index && x.scale == y.scale) return true;
    if (store.type_classes != 0 && load.type_classes != 0 &&
        (store.type_classes & load.type_classes) == 0) {
        return false;
    }
    if (store.sharing && load.sharing &&
        (!store.sharing->shares(load.sharing->record) || !records_may_meet(store, load))) {
        return false;
    }
    return fits_defined(store, load) && fits_defined(load, store);
}

} // namespace

bool may_read_written(const MemoryAccess& store, const MemoryAccess& load) {
    return may_alias(store, load) && compatible_access_types(store, load);
}

namespace {

// The classes of the effective types that an lvalue of type `id` may
// access, as MemoryAccess::type_classes holds them.
std::uint16_t type_classes(const hir::Module& module, const TargetInfo& target, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.may_alias) return 0;
    switch (type.kind) {
    case hir::Type::Kind::Pointer: return 1U << 0U;
    case hir::Type::Kind::Vector:
    case hir::Type::Kind::Array:
        return type.element ? type_classes(module, target, *type.element) : 0;
    case hir::Type::Kind::Record: {
        if (!type.record) return 0;
        std::uint16_t classes = 0;
        for (const auto& member : module.record(*type.record).members) {
            const auto held = type_classes(module, target, member.type);
            if (held == 0) return 0;
            classes |= held;
        }
        return classes;
    }
    case hir::Type::Kind::Builtin: break;
    default: return 0;
    }
    const auto size = hir::natural_size(module, id, target).value_or(0);
    switch (type.builtin) {
    case BuiltinType::Bool: return 1U << 1U;
    case BuiltinType::I16:
    case BuiltinType::U16: return 1U << 2U;
    case BuiltinType::I32:
    case BuiltinType::U32: return 1U << 3U;
    case BuiltinType::I64:
    case BuiltinType::U64: return 1U << 4U;
    case BuiltinType::I128:
    case BuiltinType::U128: return 1U << 5U;
    case BuiltinType::Iptr:
    case BuiltinType::Uptr: return size == 8 ? 1U << 4U : size == 4 ? 1U << 3U : 0;
    case BuiltinType::F32: return 1U << 6U;
    case BuiltinType::F64: return 1U << 7U;
    case BuiltinType::F80: return 1U << 8U;
    case BuiltinType::F128: return 1U << 9U;
    case BuiltinType::Fptr: return size == 8 ? 1U << 7U : size == 4 ? 1U << 6U : 0;
    default: return 0;
    }
}

} // namespace

std::uint16_t lvalue_type_classes(const ManagedFunction& function, const hir::Module& module,
                                  const TargetInfo& target, hir::TypeId type,
                                  std::optional<ValueId> address) {
    auto classes = type_classes(module, target, type);
    // An access through a member of a union, as the address forms it, may
    // read what any member stored; one through a `may_alias` type, any type.
    for (auto at = address; at && classes != 0;) {
        const auto& value = function.values[at->value];
        const auto& pointer = module.type(value.type);
        if (pointer.kind == hir::Type::Kind::Pointer && pointer.pointee) {
            const auto& pointee = module.type(*pointer.pointee);
            if (pointee.may_alias) return 0;
            if (pointee.kind == hir::Type::Kind::Record && pointee.record &&
                module.record(*pointee.record).is_union) {
                const auto members = type_classes(module, target, *pointer.pointee);
                classes = members == 0 ? 0 : classes | members;
            }
        }
        at.reset();
        if ((value.kind == ValueKind::IndexedAddress ||
             (value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret)) &&
            !value.operands.empty()) {
            at = value.operands[0];
        }
    }
    return classes;
}

namespace {

void set(std::vector<bool>& bits, std::size_t index) {
    if (index >= bits.size()) bits.resize(index + 1);
    bits[index] = true;
}

// Records the kind of a write to memory that no argument points into.
void write_other_kind(FunctionEffects& effects, const WrittenKind& kind) {
    effects.writes_other = true;
    auto& kinds = effects.other_kinds;
    const WrittenKind any;
    if (kinds.size() == 1 && kinds.front() == any) return;
    // A kind whose writes reach other bytes too covers them all.
    const auto same = std::find_if(kinds.begin(), kinds.end(), [&](const WrittenKind& other) {
        return other.type_classes == kind.type_classes && other.record == kind.record &&
               other.defined == kind.defined;
    });
    if (kind != any && same != kinds.end()) {
        if (!same->bytes || !kind.bytes) {
            same->bytes.reset();
        } else {
            same->bytes = std::pair{std::min(same->bytes->first, kind.bytes->first),
                                    std::max(same->bytes->second, kind.bytes->second)};
        }
        return;
    }
    // Many kinds tell few loads apart.
    if (kind == any || kinds.size() >= 16) {
        kinds.assign(1, any);
    } else {
        kinds.push_back(kind);
    }
}

void add_effect_object(std::optional<std::vector<hir::ObjectId>>& objects,
                       std::optional<hir::ObjectId> object) {
    if (!objects) return;
    if (object && std::ranges::find(*objects, *object) != objects->end()) return;
    constexpr std::size_t maximum_objects = 16;
    if (!object || objects->size() == maximum_objects)
        objects.reset();
    else
        objects->push_back(*object);
}

void merge_effect_objects(std::optional<std::vector<hir::ObjectId>>& into,
                          const std::optional<std::vector<hir::ObjectId>>& from) {
    if (!from) into.reset();
    else for (const auto object : *from) add_effect_object(into, object);
}

void write_other(FunctionEffects& effects, const WrittenKind& kind,
                 std::optional<hir::ObjectId> object = std::nullopt) {
    write_other_kind(effects, kind);
    add_effect_object(effects.other_objects, object);
}

void merge_other_writes(FunctionEffects& into, const FunctionEffects& from) {
    for (const auto& kind : from.other_kinds) write_other_kind(into, kind);
    merge_effect_objects(into.other_objects, from.other_objects);
}

bool defined_storage(const hir::Object& entity) {
    return entity.definition && !entity.provides_storage && !entity.weak &&
           !entity.alias_target && !entity.weakref_target && !entity.fixed_address;
}

// The records that the object holds whose address `object` is, for one
// that a definition names, as MemoryAccess::defined holds them.
std::optional<hir::DefinedRecords> defined_object(const hir::Module& module,
                                                  const TargetInfo& target,
                                                  hir::ObjectId object) {
    const auto& entity = module.object(object);
    if (!defined_storage(entity)) return std::nullopt;
    return module.defined_records(entity.type, target);
}

struct EffectOrigins {
    std::vector<std::optional<std::uint32_t>> argument;
    std::vector<bool> own;
};

// Pointer subtraction lowers to two conversions to iptr and an integer
// subtraction. When both operands have the same storage root its address
// cancels. Any other use of the integer still publishes the address.
class PointerDifferences {
public:
    PointerDifferences(const ManagedFunction& function, const hir::Module& module,
                       const std::vector<std::optional<std::uint32_t>>& roots)
        : function_(function), module_(module), roots_(roots) {}

    bool only_difference(const ManagedValue& cast) {
        const auto root = converted(cast);
        if (!root) return false;
        if (!uses_) uses_.emplace(function_);
        if (uses_->uses(cast.id).empty()) return false;
        return std::ranges::all_of(uses_->uses(cast.id), [&](const ValueUse& use) {
            if (use.kind != UseKind::Operand || !use.user) return false;
            const auto& user = function_.values[use.user->value];
            return user.kind == ValueKind::Binary && user.binary == BinaryOperation::Subtract &&
                   converted(function_.values[user.operands[1 - use.index].value]) == root;
        });
    }

private:
    std::optional<std::uint32_t> converted(const ManagedValue& value) const {
        if (value.kind != ValueKind::Cast || value.cast != CastOperation::Reinterpret ||
            !roots_[value.operands[0].value]) return {};
        const auto& type = module_.type(value.type);
        if (type.kind != hir::Type::Kind::Builtin || type.builtin != BuiltinType::Iptr ||
            module_.type(function_.values[value.operands[0].value].type).kind != hir::Type::Kind::Pointer)
            return {};
        return roots_[value.operands[0].value];
    }

    const ManagedFunction& function_;
    const hir::Module& module_;
    const std::vector<std::optional<std::uint32_t>>& roots_;
    std::optional<UseLists> uses_;
};

bool pointer_arithmetic(const ManagedValue& value, const hir::Module& hir_module) {
    return (value.kind == ValueKind::IndexedAddress ||
            (value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret &&
             hir_module.type(value.type).kind == hir::Type::Kind::Pointer)) &&
           !value.operands.empty();
}

// The object that an address points into, through address arithmetic.
std::optional<hir::ObjectId> object_at(const ManagedFunction& function, const hir::Module& hir_module,
                                       ValueId address) {
    auto root = address.value;
    while (pointer_arithmetic(function.values[root], hir_module))
        root = function.values[root].operands[0].value;
    const auto& base = function.values[root];
    return base.kind == ValueKind::GlobalAddress ? base.object : std::nullopt;
}

// Calls `held` for each use of an object's address other than to access the
// object, to form an address within it, or to compare.
template<class Held>
void each_held_object(const ManagedFunction& function, const hir::Module& hir_module, Held held) {
    const auto hold = [&](ValueId id) {
        if (const auto object = object_at(function, hir_module, id)) held(*object);
    };
    for (const auto& block : function.blocks) {
        if (block.terminator.value) hold(*block.terminator.value);
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            if (value.rare->patch_sink) held(value.rare->patch_sink->object);
            if (value.rare->patch_initial_address && value.rare->patch_initial_address->object)
                held(*value.rare->patch_initial_address->object);
            if (value.object && value.kind != ValueKind::GlobalAddress && value.kind != ValueKind::GlobalLoad &&
                value.kind != ValueKind::GlobalStore) held(*value.object);
            const bool names = value.kind == ValueKind::PointerLoad || value.kind == ValueKind::IndexedLoad ||
                               value.kind == ValueKind::PointerStore || pointer_arithmetic(value, hir_module);
            if (value.kind != ValueKind::Binary || value.binary < BinaryOperation::Equal)
                for (std::size_t index = names; index < value.operands.size(); ++index) hold(value.operands[index]);
            for (const auto& argument : value.call_arguments)
                if (argument.value) hold(*argument.value);
            for (const auto& incoming : value.incoming) hold(incoming.value);
        }
    }
}

EffectOrigins effect_origins(const ManagedFunction& function, const hir::Module& hir_module) {
    const auto count = function.values.size();
    // The argument position or own slot each pointer derives from by
    // address arithmetic, pointer reinterpretation, and merges.
    EffectOrigins result;
    auto& [argument, own] = result;
    argument.resize(count);
    own.resize(count);
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& value : function.values) {
            const auto id = value.id.value;
            if (argument[id] || own[id]) continue;
            if (value.kind == ValueKind::Phi) {
                // A merge whose incoming pointers all derive from one
                // argument, or all from own slots, does too; an incoming
                // pointer formed from the merge itself, as an induction's
                // step is, agrees with it.
                std::optional<std::uint32_t> from;
                bool owned = false;
                bool other = false;
                for (const auto& incoming : value.incoming) {
                    auto root = incoming.value.value;
                    while (root != id && pointer_arithmetic(function.values[root], hir_module)) {
                        root = function.values[root].operands[0].value;
                    }
                    if (root == id) continue;
                    if (argument[root] && (!from || *from == *argument[root]) && !owned) {
                        from = argument[root];
                    } else if (own[root] && !from) {
                        owned = true;
                    } else {
                        other = true;
                    }
                }
                if (!other) {
                    argument[id] = from;
                    own[id] = owned;
                }
                changed = changed || argument[id] || own[id];
                continue;
            }
            // An owned incoming record's address points into the caller's
            // argument as well.
            if (value.kind == ValueKind::Parameter && !value.parameter_memory &&
                !value.parameter_byte_offset &&
                hir_module.type(value.type).kind == hir::Type::Kind::Pointer) {
                argument[id] = value.parameter_index;
            } else if (value.kind == ValueKind::SlotAddress) {
                own[id] = true;
            } else if (pointer_arithmetic(value, hir_module)) {
                argument[id] = argument[value.operands[0].value];
                own[id] = own[value.operands[0].value];
            }
            changed = changed || argument[id] || own[id];
        }
    }
    return result;
}

// Adds to `effects` what the body of `function` does to its caller's memory,
// given what the group knows of its callees.
template<class CalleeEffects>
void summarize_body(const ManagedFunction& function, const hir::Module& hir_module,
                    const TargetInfo& target, const GroupEffects& group,
                    const EffectOrigins& origins, FunctionEffects& effects,
                    const floating::Environment& environment,
                    CalleeEffects callee_effects) {
    const auto& [argument, own] = origins;
    PointerDifferences differences(function, hir_module, argument);
    const auto keep = [&](ValueId id) {
        if (argument[id.value]) set(effects.captures, *argument[id.value]);
    };
    // The bytes of its record's object that a store's access path reaches.
    const auto stored_bytes = [&](const ManagedValue& store)
        -> std::optional<std::pair<std::uint64_t, std::uint64_t>> {
        const auto size = hir::natural_size(
            hir_module, function.values[store.operands.back().value].type, target);
        if (!store.access_record || !size) return std::nullopt;
        if (store.access_offset) return std::pair{*store.access_offset, *store.access_offset + *size};
        if (store.access_end) return std::pair<std::uint64_t, std::uint64_t>{store.access_begin, store.access_end};
        return std::nullopt;
    };
    const auto named = [&](std::optional<hir::ObjectId> object) {
        return object && group.named_objects[object->value] ? object : std::nullopt;
    };
    const auto is_private = [&](std::optional<hir::ObjectId> object) {
        return object && group.private_objects[object->value];
    };
    const auto constant = [&](auto&& self, hir::TypeId id) -> bool {
        const auto& type = hir_module.type(id);
        if (type.is_volatile || type.is_atomic) return false;
        return type.is_const || (type.kind == hir::Type::Kind::Array && type.element && self(self, *type.element));
    };
    const auto read_object = [&](std::optional<hir::ObjectId> object) {
        // Nothing writes a constant.
        if (object && constant(constant, hir_module.object(*object).type)) return;
        if (is_private(object)) add_effect_object(effects.private_reads, object);
        else add_effect_object(effects.read_objects, named(object));
    };
    const auto write_object = [&](std::optional<hir::ObjectId> object, const WrittenKind& kind) {
        if (is_private(object)) add_effect_object(effects.private_writes, object);
        else write_other(effects, kind, named(object));
    };
    const auto read = [&](ValueId address) {
        if (argument[address.value]) {
            set(effects.reads_through, *argument[address.value]);
        } else if (!own[address.value]) {
            read_object(object_at(function, hir_module, address));
        }
    };
    const auto write = [&](ValueId address, WrittenKind kind, bool direct_store = false) {
        if (argument[address.value]) {
            set(effects.writes_through, *argument[address.value]);
            return;
        }
        if (own[address.value]) return;
        const auto object = object_at(function, hir_module, address);
        if (direct_store && object) kind.defined = defined_object(hir_module, target, *object);
        write_object(object, kind);
    };
    // Another thread or a handler may write and read every object here,
    // private ones too.
    const auto synchronize = [&] {
        write_other(effects, {});
        effects.private_reads.reset();
        effects.private_writes.reset();
        effects.memory_barrier = true;
    };
    for (const auto& block : function.blocks) {
        if (block.terminator.value) {
            keep(*block.terminator.value);
            if (block.terminator.in_memory) read(*block.terminator.value);
        }
        if (block.terminator.kind == TerminatorKind::Trap) effects.memory_barrier = true;
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            if (value.is_volatile_access) synchronize();
            effects.memory_barrier |= value.kind == ValueKind::PatchValue ||
                traps_in_place(value, function, hir_module, environment);
            switch (value.kind) {
            case ValueKind::Load:
            case ValueKind::LifetimeStart:
            case ValueKind::LifetimeEnd:
                break;
            case ValueKind::GlobalLoad:
                read_object(value.object);
                break;
            case ValueKind::PointerLoad:
            case ValueKind::IndexedLoad:
                read(value.operands[0]);
                for (std::size_t index = 1; index < value.operands.size(); ++index)
                    keep(value.operands[index]);
                break;
            case ValueKind::PointerStore:
                write(value.operands[0], {value.type_classes, value.access_record,
                                          stored_bytes(value), std::nullopt}, true);
                keep(value.operands[1]);
                break;
            case ValueKind::Store:
                keep(value.operands[0]);
                break;
            case ValueKind::GlobalStore:
                write_object(value.object, {value.type_classes, value.access_record, std::nullopt,
                                            defined_object(hir_module, target, *value.object)});
                keep(value.operands[0]);
                break;
            case ValueKind::Call: {
                const auto* callee = value.callee && value.callee->value < group.functions.size() &&
                                             group.functions[value.callee->value].known
                                         ? &callee_effects(value.callee->value)
                                         : nullptr;
                if (!callee) {
                    synchronize();
                    effects.read_objects.reset();
                } else {
                    effects.reads_inaccessible |= callee->reads_inaccessible;
                    effects.writes_inaccessible |= callee->writes_inaccessible;
                    if (callee->writes_other) merge_other_writes(effects, *callee);
                    merge_effect_objects(effects.read_objects, callee->read_objects);
                    merge_effect_objects(effects.private_reads, callee->private_reads);
                    merge_effect_objects(effects.private_writes, callee->private_writes);
                    effects.memory_barrier |= callee->memory_barrier;
                }
                for (std::size_t index = 0; index < value.call_arguments.size(); ++index) {
                    const auto& passed = value.call_arguments[index];
                    if (!passed.value) continue;
                    if (!callee || index >= callee->writes_through.size() ||
                        callee->writes_through[index]) {
                        write(*passed.value, {});
                    }
                    if (!callee || index >= callee->reads_through.size() ||
                        callee->reads_through[index]) {
                        read(*passed.value);
                    }
                    if (!callee || index >= callee->captures.size() ||
                        callee->captures[index]) {
                        keep(*passed.value);
                    }
                }
                // The operands repeat the argument values after an indirect
                // call's target.
                for (const auto operand : value.operands) {
                    if (std::none_of(value.call_arguments.begin(),
                                     value.call_arguments.end(),
                                     [&](const CallArgument& passed) {
                                         return passed.value == operand;
                                     })) {
                        keep(operand);
                    }
                }
                break;
            }
            case ValueKind::IndexedAddress:
                for (std::size_t index = 1; index < value.operands.size(); ++index)
                    keep(value.operands[index]);
                break;
            case ValueKind::Intrinsic:
                // A machine nop changes no bytes, but each call must issue it.
                if (value.intrinsic == IntrinsicOperation::MachineNop) effects.memory_barrier = true;
                if (value.intrinsic == IntrinsicOperation::Memcpy ||
                    value.intrinsic == IntrinsicOperation::Memmove ||
                    value.intrinsic == IntrinsicOperation::Memset) {
                    write_other(effects, {});
                    effects.read_objects.reset();
                    for (const auto operand : value.operands) write(operand, {});
                }
                for (const auto operand : value.operands) keep(operand);
                break;
            case ValueKind::Cast:
                if ((value.cast != CastOperation::Reinterpret ||
                     hir_module.type(value.type).kind != hir::Type::Kind::Pointer) &&
                    !differences.only_difference(value)) {
                    keep(value.operands[0]);
                }
                break;
            case ValueKind::Phi:
                // A merge that derives from one argument or from own slots
                // passes the pointer on; its uses keep it.
                if (!argument[id.value] && !own[id.value]) {
                    for (const auto& incoming : value.incoming) keep(incoming.value);
                }
                break;
            case ValueKind::Binary:
                // A comparison reads the address without keeping it.
                if (value.binary < BinaryOperation::Equal) {
                    for (const auto operand : value.operands) keep(operand);
                }
                break;
            default:
                // Any other effect, atomics and machine instructions among
                // them, may write anything and keep any pointer it is given.
                if (value.effect_input || value.effect_output) {
                    synchronize();
                    effects.read_objects.reset();
                    for (const auto operand : value.operands) write(operand, {});
                }
                for (const auto operand : value.operands) keep(operand);
                for (const auto& incoming : value.incoming) keep(incoming.value);
                break;
            }
        }
    }
}

} // namespace

bool GroupEffects::only_reads(const ManagedValue& call) const {
    if (!call.callee || call.callee->value >= functions.size() || call.slot) return false;
    const auto& effects = functions[call.callee->value];
    // What the callee does with an argument beyond its parameters is unknown.
    return effects.known && !effects.memory_barrier && !effects.writes_other && !effects.writes_inaccessible &&
           effects.private_writes && effects.private_writes->empty() &&
           std::ranges::find(effects.writes_through, true) == effects.writes_through.end() &&
           call.call_arguments.size() <= effects.writes_through.size() &&
           std::ranges::none_of(call.call_arguments, [](const CallArgument& argument) { return argument.cell.has_value(); });
}

bool GroupEffects::reads_nothing(hir::FunctionId id) const {
    const auto& effects = functions[id.value];
    return !effects.reads_inaccessible && effects.read_objects && effects.read_objects->empty() &&
           effects.private_reads && effects.private_reads->empty() &&
           std::ranges::find(effects.reads_through, true) == effects.reads_through.end();
}

GroupEffects infer_group_effects(const ManagedModule& module,
                                 const hir::Module& hir_module,
                                 const TargetInfo& target,
                                 const CompilerOptions& options) {
    GroupEffects group;
    group.functions.resize(hir_module.functions.size());
    group.named_objects.reserve(hir_module.objects.size());
    for (const auto& object : hir_module.objects)
        group.named_objects.push_back(defined_storage(object) &&
            !interposable(object.linkage, object.visibility, options));
    group.private_objects.reserve(hir_module.objects.size());
    for (const auto& object : hir_module.objects) group.private_objects.push_back(object.managed_only);
    for (const auto& function : module.functions) {
        each_held_object(function, hir_module,
                         [&](hir::ObjectId id) { group.private_objects[id.value] = false; });
        const auto& entity = hir_module.function(function.source);
        auto& effects = group.functions[function.source.value];
        effects.known = can_infer_call_effects(entity, options);
        // An argument beyond the named parameters stays unknown.
        std::size_t arity = entity.parameters.size();
        for (const auto parameter : function.parameters) {
            arity = std::max<std::size_t>(
                arity, function.values[parameter.value].parameter_index + 1U);
        }
        effects.writes_through.assign(arity, false);
        effects.reads_through.assign(arity, false);
        effects.captures.assign(arity, false);
    }
    // A declaration also binds an external or replaceable definition.
    for (const auto& entity : hir_module.functions) {
        const auto contract = entity.effects;
        if (!contract) continue;
        auto& effects = group.functions[entity.id.value];
        effects.known = true;
        effects.reads_inaccessible = contract->reads.inaccessible;
        effects.writes_inaccessible = contract->writes.inaccessible;
        if (contract->reads_any) {
            effects.read_objects.reset();
            effects.private_reads.reset();
        }
        const auto count = entity.parameters.size();
        effects.reads_through.resize(count);
        effects.writes_through.resize(count);
        effects.captures.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            const bool pointer = hir_module.type(entity.parameters[i].type).kind == hir::Type::Kind::Pointer;
            effects.reads_through[i] = pointer && contract->reads.arguments;
            effects.writes_through[i] = pointer && contract->writes.arguments;
            // A returned argument may outlive the call even without a write.
            effects.captures[i] = pointer;
        }
    }
    const auto infer = [&](hir::FunctionId id) {
        return group.functions[id.value].known &&
               !hir_module.function(id).effects;
    };
    // Pointer origins depend only on each body. Reuse them as the call
    // summaries grow.
    const auto count = module.functions.size();
    const auto jobs = hir_module.alias_cache_mutex ? options.jobs : 1;
    std::vector<EffectOrigins> origins(count);
    run_jobs(count, jobs, [&](std::size_t index) {
        const auto& function = module.functions[index];
        if (infer(function.source))
            origins[index] = effect_origins(function, hir_module);
    });
    if (worker_count(count, jobs) < 2) {
        for (bool changed = true; changed;) {
            changed = false;
            for (std::size_t index = 0; index < count; ++index) {
                const auto& function = module.functions[index];
                auto& effects = group.functions[function.source.value];
                if (!infer(function.source)) continue;
                auto next = effects;
                summarize_body(function, hir_module, target, group, origins[index], next,
                    options.floating_environment,
                    [&](std::uint32_t callee) -> const FunctionEffects& {
                        return group.functions[callee];
                    });
                if (next != effects) {
                    effects = std::move(next);
                    changed = true;
                }
            }
        }
        return group;
    }

    // Preserve the serial round's read order. Earlier callees must finish
    // this round before their callers. Self and later calls read last round.
    std::vector<std::size_t> positions(group.functions.size(), count);
    std::vector<std::size_t> depths(count);
    std::vector<std::vector<std::size_t>> layers;
    for (std::size_t index = 0; index < count; ++index) {
        const auto& function = module.functions[index];
        if (!infer(function.source)) continue;
        const auto depth = [&] {
            std::size_t result = 0;
            for (const auto& block : function.blocks)
                for (const auto id : block.values) {
                    const auto& value = function.values[id.value];
                    if (value.kind != ValueKind::Call || !value.callee ||
                        value.callee->value >= positions.size()) continue;
                    const auto position = positions[value.callee->value];
                    if (position < index) result = std::max(result, depths[position] + 1);
                }
            return result;
        }();
        positions[function.source.value] = index;
        depths[index] = depth;
        if (layers.size() <= depth) layers.resize(depth + 1);
        layers[depth].push_back(index);
    }
    auto next = group.functions;
    std::vector<unsigned char> changed(count);
    do {
        for (const auto& layer : layers) {
            run_jobs(layer.size(), jobs, [&](std::size_t offset) {
                const auto index = layer[offset];
                const auto& function = module.functions[index];
                const auto id = function.source.value;
                const auto& previous = group.functions[id];
                next[id] = previous;
                summarize_body(function, hir_module, target, group, origins[index], next[id],
                    options.floating_environment,
                    [&](std::uint32_t callee) -> const FunctionEffects& {
                        return positions[callee] < index ? next[callee] : group.functions[callee];
                    });
                changed[index] = next[id] != previous;
            });
        }
        group.functions.swap(next);
    } while (std::ranges::any_of(changed, [](auto value) { return value != 0; }));
    return group;
}

namespace {

// A pointer argument whose parameter is declared `restrict`.
bool restrict_parameter(const ManagedFunction& function, const hir::Module& module, const ManagedValue& value) {
    if (value.kind != ValueKind::Parameter || value.parameter_address || value.parameter_memory ||
        value.parameter_byte_offset || module.type(value.type).kind != hir::Type::Kind::Pointer) return false;
    const auto& parameters = module.function(function.source).parameters;
    return value.parameter_index < parameters.size() && module.type(parameters[value.parameter_index].type).is_restrict;
}

// Calls `visit` with each operand of a registry form and its field.
template<class Visit>
void each_form_operand(const TargetInfo& target, const ManagedValue& value, Visit visit) {
    const auto& form = instruction_form(target, value.instruction_form);
    std::size_t next = 0;
    for (std::size_t index = 0; index < form.operands.size() && next < value.operands.size(); ++index) {
        const auto& field = form.operands[index];
        if ((field.allow_label && !field.symbolic_label) || value.zero_register_input(index) ||
            (field.allow_register && field.role == InstructionOperandRole::Output)) continue;
        visit(field, value.operands[next++]);
    }
}

} // namespace

AccessAnalysis::AccessAnalysis(const ManagedFunction& function,
                               const hir::Module& module,
                               const TargetInfo& target,
                               const GroupEffects* effects,
                               std::vector<std::uint32_t> storage)
    : function_(function), module_(module), target_(target), effects_(effects),
      addressed_(function.slots.size()), escaped_(function.slots.size()),
      storage_(std::move(storage)) {
    bool names_slot = false, incoming_storage = false;
    for (const auto& slot : function.slots) {
        addressed_[slot.id.value] = slot.address_taken;
        names_slot |= slot.address_taken;
    }
    bool names_private = false, names_restrict = false;
    for (const auto& value : function.values) {
        names_restrict |= restrict_parameter(function, module, value);
        if (value.kind == ValueKind::SlotAddress && value.slot &&
            value.slot->value < addressed_.size()) {
            addressed_[value.slot->value] = true;
            names_slot = true;
        }
        // A call reads or writes the whole argument cell without a
        // SlotAddress operand. Its caller's field accesses are incomplete.
        for (const auto& argument : value.call_arguments) {
            if (!argument.cell) continue;
            addressed_[argument.cell->value] = true;
            names_slot = true;
        }
        incoming_storage |= value.kind == ValueKind::Parameter &&
            (value.parameter_address || value.parameter_memory || value.parameter_byte_offset);
        names_private |= value.kind == ValueKind::GlobalAddress && private_object(*value.object);
    }
    // Without a slot address the only possible local pointer origins
    // are parameters that denote incoming storage.
    if (names_slot || (incoming_storage && !function.slots.empty())) analyze_captures();
    if (names_restrict) analyze_restrict();
    if (!names_private) return;
    // The group's facts are older than this body, where an address may have
    // become the start of a pointer that steps through the object. An access
    // that no longer names its object goes through a pointer as well.
    each_held_object(function, module, [&](hir::ObjectId id) { held_objects_.insert(id.value); });
    for (const auto& value : function.values) {
        if (value.kind != ValueKind::PointerLoad && value.kind != ValueKind::IndexedLoad &&
            value.kind != ValueKind::PointerStore) continue;
        const auto object = object_at(function, module, value.operands[0]);
        if (!object || held_objects_.contains(object->value)) continue;
        const auto through = access(value);
        if (through && through->address.base != MemoryAddress::Base::Object) held_objects_.insert(object->value);
    }
}

// Which `restrict` parameters each value is based on. A pointer that memory,
// a callee or another operation returns may be based on each one that they
// were given.
void AccessAnalysis::analyze_restrict() {
    const auto count = function_.values.size();
    based_.resize(count);
    unsigned bits = 0;
    for (const auto& value : function_.values)
        if (bits < 64 && restrict_parameter(function_, module_, value)) based_[value.id.value] = std::uint64_t{1} << bits++;
    restricted_ = based_;
    std::uint64_t kept = 0;
    for (bool changed = true; changed;) {
        changed = false;
        const auto add = [&](std::uint64_t& to, std::uint64_t from) {
            changed |= (from & ~to) != 0;
            to |= from;
        };
        for (const auto& value : function_.values) {
            auto& based = based_[value.id.value];
            if (load_kind(value.kind)) {
                add(based, kept);
            } else if (store_kind(value.kind)) {
                add(kept, based_[value.operands.back().value]);
            } else if (value.kind == ValueKind::MachineInstruction) {
                each_form_operand(target_, value, [&](const InstructionOperandEntry& field, ValueId operand) {
                    if (!field.allow_memory) add(kept, based_[operand.value]);
                });
                add(based, kept);
            } else {
                for (const auto operand : value.operands) add(based, based_[operand.value]);
                for (const auto& incoming : value.incoming) add(based, based_[incoming.value.value]);
                if (value.kind != ValueKind::Call && value.kind != ValueKind::Atomic && value.kind != ValueKind::PatchValue &&
                    value.kind != ValueKind::Intrinsic) continue;
                for (const auto& argument : value.call_arguments) if (argument.value) add(based, based_[argument.value->value]);
                add(kept, based);
                add(based, kept);
            }
        }
    }
    // A merge is based on a parameter if all that it merges are.
    const auto forwards = [&](const ManagedValue& value) {
        return value.kind == ValueKind::Phi || value.kind == ValueKind::Select || value.kind == ValueKind::IndexedAddress ||
            (value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret);
    };
    for (const auto& value : function_.values)
        if (forwards(value) && module_.type(value.type).kind == hir::Type::Kind::Pointer)
            restricted_[value.id.value] = ~std::uint64_t{0};
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& value : function_.values) {
            auto& surely = restricted_[value.id.value];
            if (!surely || !forwards(value)) continue;
            auto all = surely;
            for (const auto& incoming : value.incoming) all &= restricted_[incoming.value.value];
            if (value.kind == ValueKind::Select)
                for (std::size_t i = 1; i < value.operands.size(); ++i) all &= restricted_[value.operands[i].value];
            else if (value.kind != ValueKind::Phi) all &= restricted_[value.operands[0].value];
            changed |= all != surely;
            surely = all;
        }
    }
}

void AccessAnalysis::analyze_captures() {
    const auto& function = function_;
    const auto& module = module_;
    // A slot whose address only reaches the loads and stores that decompose
    // to it, through address arithmetic, is out of reach of other pointers.
    std::vector<std::optional<std::uint32_t>> pointee(function.values.size());
    // Both walks follow address arithmetic. A select or phi also
    // forwards origins, but does not denote a single slot. Keep the
    // sparse edges of both relations in one list per source.
    struct Edge {
        ValueId user;
        std::size_t previous;
        bool address, origin;
    };
    std::vector<std::size_t> heads(function.values.size());
    std::vector<Edge> edges;
    std::vector<ValueId> addresses, work;
    const auto pointer = [&](ValueId id) {
        return module_.type(function_.values[id.value].type).kind == hir::Type::Kind::Pointer;
    };
    const auto forwards = [&](const ManagedValue& value, std::size_t operand) {
        return (value.kind == ValueKind::IndexedAddress && operand == 0) ||
               (value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret &&
                pointer(value.id) && pointer(value.operands[operand])) ||
               (value.kind == ValueKind::Select && operand != 0 && pointer(value.id));
    };
    for (const auto& value : function.values) {
        if (value.kind == ValueKind::SlotAddress && value.slot) {
            pointee[value.id.value] = value.slot->value;
            addresses.push_back(value.id);
            work.push_back(value.id);
        } else if (value.kind == ValueKind::Parameter &&
                   (value.parameter_address || value.parameter_memory || value.parameter_byte_offset)) {
            work.push_back(value.id);
        }
        const auto link = [&](ValueId source, bool address, bool origin) {
            auto& head = heads[source.value];
            edges.push_back({value.id, head, address, origin});
            head = edges.size();
        };
        if (pointer_arithmetic(value, module)) {
            link(value.operands[0], true, forwards(value, 0));
        } else if (value.kind == ValueKind::Select && pointer(value.id)) {
            for (std::size_t index = 1; index < value.operands.size(); ++index)
                link(value.operands[index], false, true);
        } else if (value.kind == ValueKind::Phi && pointer(value.id)) {
            for (const auto& incoming : value.incoming) link(incoming.value, false, true);
        }
    }
    while (!addresses.empty()) {
        const auto id = addresses.back();
        addresses.pop_back();
        for (auto at = heads[id.value]; at; at = edges[at - 1].previous) {
            const auto& edge = edges[at - 1];
            if (!edge.address || pointee[edge.user.value]) continue;
            pointee[edge.user.value] = pointee[id.value];
            addresses.push_back(edge.user);
        }
    }
    // With the group's effects, comparing an address or passing it to a
    // call that does not keep it reaches the slot without letting it escape.
    std::vector<bool> reached(function.slots.size());
    std::vector<bool> escapes(function.slots.size());
    const auto escape = [&](ValueId id, bool kept) {
        if (const auto slot = pointee[id.value]) {
            reached[*slot] = true;
            if (kept || !effects_) escapes[*slot] = true;
        }
    };
    // A volatile access has no summary, so the slot counts as reached by
    // an unknown pointer.
    const auto summarized = [](const ManagedValue& value) {
        return !value.is_volatile_access &&
               (value.kind == ValueKind::PointerLoad || value.kind == ValueKind::IndexedLoad ||
                value.kind == ValueKind::PointerStore);
    };
    for (const auto& value : function.values) {
        const bool access = summarized(value);
        const bool compared = value.kind == ValueKind::Binary &&
                              value.binary >= BinaryOperation::Equal;
        for (std::size_t index = 0; index < value.operands.size(); ++index) {
            if (!pointee[value.operands[index].value]) continue;
            // Converting to an integer captures the address even if a
            // later call has no pointer parameter for it.
            const bool address = index == 0 && (access || pointer_arithmetic(value, module));
            // A call's operands repeat its argument values, which the
            // arguments below account for.
            const bool argument = value.kind == ValueKind::Call &&
                std::any_of(value.call_arguments.begin(), value.call_arguments.end(),
                            [&](const CallArgument& passed) {
                                return passed.value == value.operands[index];
                            });
            if (!address && !argument) escape(value.operands[index], !compared);
        }
        if (access && !value.operands.empty()) {
            if (const auto slot = pointee[value.operands[0].value]) {
                auto at = decompose(value.operands[0]);
                if (value.kind == ValueKind::IndexedLoad &&
                    !displace(at, value.operands[1],
                              stride(function.values[value.operands[0].value].type)))
                    at.base = MemoryAddress::Base::Value;
                if (at.base != MemoryAddress::Base::Slot) {
                    reached[*slot] = true;
                    escapes[*slot] = true;
                }
            }
        }
        const auto* callee = callee_effects(value);
        for (std::size_t index = 0; index < value.call_arguments.size(); ++index) {
            const auto& argument = value.call_arguments[index];
            if (argument.value) {
                escape(*argument.value, !callee || index >= callee->captures.size() ||
                                            callee->captures[index]);
            }
            if (argument.cell && argument.cell->value < reached.size()) {
                reached[argument.cell->value] = true;
                escapes[argument.cell->value] = true;
            }
        }
        for (const auto& incoming : value.incoming) escape(incoming.value, true);
    }
    for (const auto& block : function.blocks)
        if (block.terminator.value) escape(*block.terminator.value, true);
    for (const auto& slot : function.slots) {
        const bool pinned = slot.is_volatile || slot.physical_location || slot.live_on_return;
        if (!reached[slot.id.value] && !pinned) addressed_[slot.id.value] = false;
        escaped_[slot.id.value] =
            addressed_[slot.id.value] && (escapes[slot.id.value] || pinned);
    }
    for (std::size_t slot = 0; slot < storage_.size(); ++slot) {
        addressed_[storage_[slot]] = addressed_[storage_[slot]] || addressed_[slot];
        escaped_[storage_[slot]] = escaped_[storage_[slot]] || escaped_[slot];
    }
    for (std::size_t slot = 0; slot < storage_.size(); ++slot) {
        addressed_[slot] = addressed_[storage_[slot]];
        escaped_[slot] = escaped_[storage_[slot]];
    }
    slot_of_ = std::move(pointee);

    capture_bit_.resize(function_.slots.size());
    unsigned bits = 0;
    for (const auto& slot : function_.slots) {
        const auto root = storage_.empty() ? slot.id.value : storage_[slot.id.value];
        if (capture_bit_[root] || !escaped_[root] || slot.result || slot.source_parameter ||
            slot.is_volatile || slot.physical_location || slot.live_on_return) continue;
        if (bits < 64) capture_bit_[root] = std::uint64_t{1} << bits++;
    }
    if (!storage_.empty())
        for (std::size_t slot = 0; slot < storage_.size(); ++slot)
            capture_bit_[slot] = capture_bit_[storage_[slot]];

    // Origins flow through pointer-preserving SSA operations. A merged
    // pointer is captured at its capturing user, not at the merge itself.
    std::vector<std::uint64_t> origins(function_.values.size());
    local_derived_.resize(function_.values.size());
    std::vector<bool> queued(function_.values.size());
    for (const auto id : work) {
        const auto& value = function_.values[id.value];
        if (value.slot) origins[id.value] = capture_bit_[value.slot->value];
        local_derived_[id.value] = true;
        queued[id.value] = true;
    }
    while (!work.empty()) {
        const auto id = work.back();
        work.pop_back();
        queued[id.value] = false;
        for (auto at = heads[id.value]; at; at = edges[at - 1].previous) {
            const auto& edge = edges[at - 1];
            if (!edge.origin) continue;
            const auto user = edge.user;
            const auto next = origins[user.value] | origins[id.value];
            if (next == origins[user.value] && local_derived_[user.value]) continue;
            origins[user.value] = next;
            local_derived_[user.value] = true;
            if (!queued[user.value]) {
                queued[user.value] = true;
                work.push_back(user);
            }
        }
    }
    // Even a nonescaping address can reach a merge. Only escaping
    // roots need the dataflow of captures through the CFG.
    if (!bits) return;
    PointerDifferences differences(function, module, slot_of_);
    std::vector<std::uint64_t> captures(function_.values.size());
    for (const auto& value : function_.values) {
        auto& mask = captures[value.id.value];
        const bool access = summarized(value);
        const bool compared = value.kind == ValueKind::Binary &&
                              value.binary >= BinaryOperation::Equal;
        for (std::size_t index = 0; index < value.operands.size(); ++index) {
            const auto operand = value.operands[index];
            if (!origins[operand.value] || forwards(value, index) || (access && index == 0) || compared) continue;
            if (value.kind == ValueKind::Cast && differences.only_difference(value)) continue;
            if (value.kind == ValueKind::Call &&
                std::any_of(value.call_arguments.begin(), value.call_arguments.end(),
                            [&](const CallArgument& argument) { return argument.value == operand; }))
                continue;
            mask |= origins[operand.value];
        }
        const auto* callee = callee_effects(value);
        for (std::size_t index = 0; index < value.call_arguments.size(); ++index) {
            const auto& argument = value.call_arguments[index];
            if (argument.value && (!callee || index >= callee->captures.size() || callee->captures[index]))
                mask |= origins[argument.value->value];
            if (argument.cell) mask |= capture_bit_[argument.cell->value];
        }
        if (value.kind != ValueKind::Phi)
            for (const auto& incoming : value.incoming) mask |= origins[incoming.value.value];
    }

    // Condense cycles once. Every capture in a cycle reaches its header;
    // outside cycles a block's captures reach only later instructions.
    const auto component = strongly_connected_components(function_.blocks.size(),
        [&](std::uint32_t block) -> const auto& {
            return function_.blocks[block].terminator.successors;
        });
    const auto count = component.empty() ? 0U : *std::max_element(component.begin(), component.end()) + 1U;
    // Link each component's blocks without allocating for each
    // singleton in the acyclic part of the CFG.
    std::vector<std::size_t> first(count), next_block(function.blocks.size());
    std::vector<std::uint64_t> generated(count), entering(count);
    std::vector<bool> cyclic(count);
    for (const auto& block : function_.blocks) {
        const auto part = component[block.id.value];
        next_block[block.id.value] = first[part];
        if (first[part]) cyclic[part] = true;
        first[part] = block.id.value + 1;
        for (const auto id : block.values) generated[part] |= captures[id.value];
        if (block.terminator.value) generated[part] |= origins[block.terminator.value->value];
        for (const auto successor : block.terminator.successors)
            if (successor == block.id) cyclic[part] = true;
    }
    // Tarjan numbers components in reverse topological order.
    for (auto part = count; part-- > 0;) {
        const auto out = entering[part] | generated[part];
        for (auto at = first[part]; at; at = next_block[at - 1])
            for (const auto successor : function_.blocks[at - 1].terminator.successors)
                if (component[successor.value] != part) entering[component[successor.value]] |= out;
    }
    // Nonlocal re-entry can bypass the first return of a capture.
    const bool reentry = std::any_of(function_.values.begin(), function_.values.end(),
        [&](const ManagedValue& value) {
            return value.kind == ValueKind::Call && value.callee &&
                   module_.function(*value.callee).returns_twice();
        });
    if (reentry || !function_.labels.empty()) {
        std::fill(entering.begin(), entering.end(), ~std::uint64_t{});
    }
    captured_at_.resize(function_.values.size());
    for (const auto& block : function_.blocks) {
        const auto part = component[block.id.value];
        auto mask = entering[part] | (cyclic[part] ? generated[part] : 0);
        for (const auto id : block.values) {
            mask |= captures[id.value];
            captured_at_[id.value] = mask;
        }
    }
}

bool AccessAnalysis::captured(std::uint32_t slot, std::optional<ValueId> point) const {
    if (!escaped_[slot]) return false;
    if (!point || point->value >= captured_at_.size() || !capture_bit_[slot]) return true;
    return (captured_at_[point->value] & capture_bit_[slot]) != 0;
}

bool AccessAnalysis::may_alias(const MemoryAccess& left, const MemoryAccess& right) const {
    const auto& x = left.address;
    const auto& y = right.address;
    if ((x.base == MemoryAddress::Base::Slot && y.base == MemoryAddress::Base::Value) ||
        (y.base == MemoryAddress::Base::Slot && x.base == MemoryAddress::Base::Value)) {
        const auto& slot = x.base == MemoryAddress::Base::Slot ? x : y;
        const auto& pointer = x.base == MemoryAddress::Base::Value ? left : right;
        if (slot.own && !pointer.address.incoming) {
            // Decomposition can stop at a merge or complex address. Such a
            // pointer may still derive from a local without capturing it.
            if (pointer.address.id < local_derived_.size() && local_derived_[pointer.address.id])
                return true;
            if (!captured(slot.id, pointer.point)) return false;
        }
    }
    return mir::may_alias(left, right);
}

bool AccessAnalysis::may_read_written(const MemoryAccess& store, const MemoryAccess& load) const {
    return may_alias(store, load) && compatible_access_types(store, load);
}

bool AccessAnalysis::disjoint_indexed_elements(
    const MemoryAccess& left, const MemoryAccess& right,
    const DominatorTree& dominators, BlockId at) const {
    const auto& x = left.address;
    const auto& y = right.address;
    const auto scale = x.scale;
    if (x.base != y.base || x.id != y.id || !x.index || !y.index || x.index == y.index ||
        scale == 0 || scale != y.scale || x.offset < 0 || y.offset < 0 ||
        module_.address_bits == 0 || module_.address_bits > 64) return false;
    const auto x_offset = static_cast<std::uint64_t>(x.offset);
    const auto y_offset = static_cast<std::uint64_t>(y.offset);
    if (x_offset / scale != y_offset / scale ||
        left.size > scale - x_offset % scale || right.size > scale - y_offset % scale) {
        return false;
    }

    const auto strip_view = [&](ValueId id) {
        while (true) {
            const auto& value = function_.values[id.value];
            if (value.kind != ValueKind::Cast || value.cast != CastOperation::Reinterpret) return id;
            const auto source = value.operands[0];
            if (hir::natural_size(module_, value.type, target_) !=
                hir::natural_size(module_, function_.values[source.value].type, target_)) return id;
            id = source;
        }
    };
    const auto xi = strip_view(*x.index);
    const auto yi = strip_view(*y.index);
    if (xi == yi) return false;
    bool unequal = false;
    for (auto block = std::optional{at}; block; block = dominators.immediate_dominator(*block)) {
        const auto& preds = function_.blocks[block->value].predecessors;
        if (preds.size() != 1) continue;
        const auto& branch = function_.blocks[preds.front().value].terminator;
        if (branch.kind != TerminatorKind::ConditionalBranch || !branch.value ||
            branch.successors[0] == branch.successors[1]) continue;
        const auto& comparison = function_.values[branch.value->value];
        const bool taken = branch.successors[0] == *block;
        if (comparison.kind != ValueKind::Binary ||
            comparison.binary != (taken ? BinaryOperation::NotEqual : BinaryOperation::Equal)) {
            continue;
        }
        const auto first = strip_view(comparison.operands[0]);
        const auto second = strip_view(comparison.operands[1]);
        if ((first == xi && second == yi) || (first == yi && second == xi)) {
            unequal = true;
            break;
        }
    }
    if (!unequal) return false;

    // Restrict the two extents to one signed address-width window: otherwise
    // distinct indices could become equal after scaling modulo the width.
    const auto limit = (std::uint64_t{1} << (module_.address_bits - 1U)) - 1;
    const auto fits = [&](const MemoryAccess& access) {
        const auto offset = static_cast<std::uint64_t>(access.address.offset);
        if (offset > limit || access.size == 0 || access.size - 1 > limit - offset) return false;
        const auto max_index = (limit - offset - (access.size - 1)) / scale;
        const auto index = *access.address.index;
        if (const auto max = nonnegative_index_max(function_, module_, target_, index);
            max && *max <= max_index) return true;
        const auto bounds = unsigned_bounds_on_entry(function_, module_, dominators, at, index);
        return bounds && bounds->second <= max_index;
    };
    return fits(left) && fits(right);
}

bool AccessAnalysis::may_access_loop_store(const MemoryAccess& store,
                                           const MemoryAccess& other,
                                           bool other_is_store) const {
    if (store.address.origin || other.address.origin) {
        const auto a = storage_origin(store.address);
        const auto b = storage_origin(other.address);
        // A recurrence's offsets can intersect on different iterations.
        if (a && b) return a == b;
    }
    return other_is_store ? may_alias(store, other) : may_read_written(store, other);
}

const FunctionEffects* AccessAnalysis::callee_effects(const ManagedValue& call) const {
    if (!effects_ || call.kind != ValueKind::Call || !call.callee ||
        call.callee->value >= effects_->functions.size()) {
        return nullptr;
    }
    hir::EntityReads::check_function(call.callee->value);
    const auto& effects = effects_->functions[call.callee->value];
    return effects.known ? &effects : nullptr;
}

bool AccessAnalysis::call_may_write(const ManagedValue& call,
                                    const MemoryAccess& access) const {
    return call_accesses(call, access, false);
}

bool AccessAnalysis::may_read_call_written(const ManagedValue& call,
                                           const MemoryAccess& load) const {
    return call_accesses(call, load, true);
}

bool AccessAnalysis::call_accesses(const ManagedValue& call, const MemoryAccess& access,
                                   bool later_load, bool read) const {
    const auto& at = access.address;
    const auto* effects = callee_effects(call);
    const auto through = [&](std::size_t index) {
        if (!effects) return true;
        const auto& positions = read ? effects->reads_through : effects->writes_through;
        if (index < positions.size()) return positions[index];
        const auto& callee = module_.function(*call.callee);
        if (!callee.effects) return true;
        return (read ? callee.effects->reads : callee.effects->writes).arguments &&
               module_.type(call.call_arguments[index].type).kind == hir::Type::Kind::Pointer;
    };
    if (at.base == MemoryAddress::Base::Slot) {
        // The call stores its record result and its out and inout cells.
        const auto root = [&](SlotId slot) { return storage_.empty() ? slot.value : storage_[slot.value]; };
        if (call.slot && root(*call.slot) == at.id) return true;
        for (const auto& argument : call.call_arguments) {
            if (argument.cell && root(*argument.cell) == at.id) return true;
        }
        // Only a call it is passed to reaches a slot whose address does not
        // escape.
        if (!captured(at.id, call.id)) {
            for (std::size_t index = 0; index < call.call_arguments.size(); ++index) {
                const auto& argument = call.call_arguments[index];
                if (!argument.value || !through(index)) continue;
                auto target = sized(decompose(*argument.value), function_.slots[at.id].type);
                if (!target) return true;
                target->point = call.id;
                if (target->address.base != MemoryAddress::Base::Value) {
                    target->address.offset = 0;
                    target->address.index.reset();
                    target->address.scale = 0;
                }
                if (may_alias(access, *target)) return true;
            }
            return false;
        }
    }
    if (!effects) return true;
    if ((read ? effects->reads_inaccessible : effects->writes_inaccessible) &&
        may_be_inaccessible(module_, at)) return true;
    const auto& private_accesses = read ? effects->private_reads : effects->private_writes;
    if (at.base == MemoryAddress::Base::Object && private_object({at.id}))
        return !private_accesses || std::ranges::find(*private_accesses, hir::ObjectId{at.id}) != private_accesses->end();
    // A second subscript or a pointer induction can hide a private base
    // from decomposition in this body without changing the callee's summary.
    if (at.base == MemoryAddress::Base::Value && !held_objects_.empty() &&
        (!private_accesses || std::ranges::any_of(*private_accesses, [&](hir::ObjectId object) {
            return held_objects_.contains(object.value);
        }))) return true;
    // A later load may read only what a write of a kind it may read stored,
    // as may_read_written tells a load from an earlier store; a write to an
    // object may give it any kind.
    const auto bytes = access.record_bytes();
    const auto reads = [&](const WrittenKind& kind) {
        return (kind.type_classes == 0 || access.type_classes == 0 ||
                (kind.type_classes & access.type_classes) != 0) &&
               (!kind.record || !access.sharing ||
                (module_.record_sharing(*kind.record, target_).shares(access.sharing->record) &&
                 (!kind.bytes || !bytes ||
                  hir::records_may_meet(module_.record_sharing(*kind.record, target_),
                                        kind.bytes->first, kind.bytes->second - kind.bytes->first,
                                        *access.sharing, bytes->first, bytes->second)))) &&
               (!kind.defined || !access.sharing || at.base != MemoryAddress::Base::Value ||
                hir::record_meets_defined(*access.sharing, std::nullopt, access.size,
                                          *kind.defined, std::nullopt, 0));
    };
    if (read) {
        if (!effects->read_objects) return true;
    } else if (effects->writes_other) {
        const bool named = at.base == MemoryAddress::Base::Object;
        if (named && effects->other_objects) hir::EntityReads::check_object(at.id);
        if (named && effects->other_objects && effects_->named_objects[at.id]) {
            const auto& objects = *effects->other_objects;
            if (std::ranges::find(objects, hir::ObjectId{at.id}) != objects.end()) return true;
        } else if (!later_load || named ||
                   std::ranges::any_of(effects->other_kinds, reads)) {
            return true;
        }
    }
    for (std::size_t index = 0; index < call.call_arguments.size(); ++index) {
        const auto& argument = call.call_arguments[index];
        if (!argument.value || !through(index)) continue;
        // The call may write anywhere in the object the argument points into.
        if (!slot_of_.empty() && slot_of_[argument.value->value]) {
            const auto slot = slot_of_[argument.value->value];
            const auto whole = sized({MemoryAddress::Base::Slot, *slot, std::nullopt, 0, 0},
                                     function_.slots[*slot].type);
            if (!whole || may_alias(*whole, access)) return true;
            continue;
        }
        const auto target = decompose(*argument.value);
        if (target.base == MemoryAddress::Base::Object) {
            if (at.base == MemoryAddress::Base::Value ||
                (at.base == MemoryAddress::Base::Object && at.id == target.id)) {
                return true;
            }
            continue;
        }
        if (at.base != MemoryAddress::Base::Slot ||
            (captured(at.id, call.id) && !(at.own && target.incoming))) {
            return true;
        }
    }
    return false;
}

bool AccessAnalysis::call_may_read(const ManagedValue& call,
                                   const MemoryAccess& access) const {
    const auto& at = access.address;
    if (const auto* effects = callee_effects(call)) {
        // Before publication a private callee can read this local only
        // through a supplied argument. In particular an output pointer
        // need not expose the old value. Keep the wider answer once any
        // capture reaches the call, including one by the call itself.
        if (module_.function(*call.callee).effects ||
            (at.base == MemoryAddress::Base::Slot && at.own && !effects->memory_barrier &&
             !captured(at.id, call.id)))
            return call_accesses(call, access, false, true);
    }
    return call_may_reach(call, access);
}

bool AccessAnalysis::call_may_reach(const ManagedValue& call,
                                    const MemoryAccess& access) const {
    const auto& at = access.address;
    if (at.base != MemoryAddress::Base::Slot || captured(at.id, call.id)) return true;
    const auto root = [&](SlotId slot) { return storage_.empty() ? slot.value : storage_[slot.value]; };
    if (call.slot && root(*call.slot) == at.id) return true;
    for (const auto& argument : call.call_arguments) {
        if (argument.cell && root(*argument.cell) == at.id) return true;
        if (!argument.value) continue;
        // The call may read anywhere in the object the argument points into.
        auto target = sized(decompose(*argument.value), function_.slots[at.id].type);
        if (!target) return true;
        target->point = call.id;
        if (target->address.base != MemoryAddress::Base::Value) {
            target->address.offset = 0;
            target->address.index.reset();
            target->address.scale = 0;
        }
        if (may_alias(access, *target)) return true;
    }
    return false;
}

bool AccessAnalysis::call_preserves(const ManagedValue& call,
                                    const MemoryAccess& access) const {
    const auto* effects = callee_effects(call);
    if (!effects || effects->memory_barrier || call_may_write(call, access)) {
        return false;
    }
    const auto& at = access.address;
    if (at.base == MemoryAddress::Base::Slot ||
        module_.function(*call.callee).effects)
        return !call_may_read(call, access);
    if (at.base == MemoryAddress::Base::Object && private_object({at.id}))
        return !call_accesses(call, access, false, true);
    if (at.base != MemoryAddress::Base::Object || !effects_->named_objects[at.id] ||
        !effects->read_objects ||
        (effects->reads_inaccessible && may_be_inaccessible(module_, at)) ||
        std::ranges::find(*effects->read_objects, hir::ObjectId{at.id}) !=
            effects->read_objects->end()) {
        return false;
    }
    for (std::size_t index = 0; index < call.call_arguments.size(); ++index) {
        const auto& argument = call.call_arguments[index];
        if (!argument.value ||
            (index < effects->reads_through.size() && !effects->reads_through[index])) {
            continue;
        }
        const auto address = decompose(*argument.value);
        // The callee may read anywhere in the storage the argument names.
        const auto origin = storage_origin(address);
        if (!origin || origin == std::pair{at.base, at.id}) return false;
    }
    return true;
}

std::optional<MemoryAccess> AccessAnalysis::access(
    const ManagedValue& value, const IndexValue& index_value) const {
    if (value.is_volatile_access) return std::nullopt;
    const auto classed = [&](std::optional<MemoryAccess> access) {
        if (access) {
            access->point = value.id;
            access->type_classes = value.type_classes;
            if (value.access_record) {
                access->sharing = &module_.record_sharing(*value.access_record, target_);
                access->record_offset = value.access_offset;
                access->record_begin = value.access_begin;
                access->record_end = value.access_end;
            }
        }
        return access;
    };
    switch (value.kind) {
    case ValueKind::Load:
    case ValueKind::Store: {
        const auto& slot = function_.slots[value.slot->value];
        if (slot.is_volatile || slot.physical_location) return std::nullopt;
        return classed(sized({MemoryAddress::Base::Slot, slot.id.value, std::nullopt,
                              0, 0},
                             slot.type));
    }
    case ValueKind::GlobalLoad:
    case ValueKind::GlobalStore: {
        const auto& object = module_.object(*value.object);
        if (!distinct(object)) return std::nullopt;
        return classed(sized({MemoryAddress::Base::Object, object.id.value,
                              std::nullopt, 0, 0},
                             object.type));
    }
    case ValueKind::PointerLoad:
        return classed(sized(decompose(value.operands[0], index_value), value.type));
    case ValueKind::PointerStore:
        return classed(sized(decompose(value.operands[0], index_value),
                             function_.values[value.operands[1].value].type));
    case ValueKind::IndexedLoad: {
        auto address = decompose(value.operands[0], index_value);
        // A constant index adds to the element that a variable one below it
        // selects.
        const bool indexed = address.index.has_value();
        const auto below = address.offset - address.within;
        if (!displace(address, value.operands[1],
                      stride(function_.values[value.operands[0].value]
                                 .type), index_value)) {
            const auto base = address;
            address = {MemoryAddress::Base::Value, value.operands[0].value,
                       value.operands[1],
                       stride(function_.values[value.operands[0].value]
                                  .type)};
            address.incoming = base.incoming;
            address.origin = base.origin;
            address.restricted = base.restricted;
            address.based = base.based;
        } else if (indexed) {
            address.within = address.offset - below;
        }
        return classed(sized(address, value.type));
    }
    default: return std::nullopt;
    }
}

std::optional<FrameSlotAccess> AccessAnalysis::frame_slot_access(
    const ManagedValue& value) const {
    if (value.kind != ValueKind::PointerLoad &&
        value.kind != ValueKind::PointerStore &&
        value.kind != ValueKind::IndexedLoad)
        return std::nullopt;
    const auto pointer = value.operands.front();
    auto address = decompose(pointer);
    if (address.base != MemoryAddress::Base::Slot) return std::nullopt;
    if (value.kind == ValueKind::IndexedLoad &&
        !displace(address, value.operands[1], stride(function_.values[pointer.value].type)))
        return std::nullopt;
    if (address.index || address.offset < 0 ||
        address.offset > std::numeric_limits<std::int32_t>::max())
        return std::nullopt;
    const auto& slot = function_.slots[address.id];
    if (slot.physical_location || slot.result || slot.rounded_alignment) return std::nullopt;
    const auto type = value.kind == ValueKind::PointerStore
        ? function_.values[value.operands.back().value].type : value.type;
    const auto bytes = hir::natural_size(module_, type, target_).value_or(0);
    const auto size = hir::layout_size(module_, slot.type, target_).value_or(0);
    const auto offset = static_cast<std::uint64_t>(address.offset);
    if (!bytes || offset > size || bytes > size - offset ||
        bytes - 1 > static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max()) - offset)
        return std::nullopt;
    return FrameSlotAccess{slot.id, static_cast<std::int32_t>(offset)};
}

std::vector<bool> AccessAnalysis::indexed_frame_slots() const {
    std::vector<bool> indexed(function_.slots.size());
    for (const auto& value : function_.values) {
        if (value.kind != ValueKind::IndexedAddress && value.kind != ValueKind::IndexedLoad)
            continue;
        if (constant_index(value.operands[1])) continue;
        const auto address = decompose(value.operands.front());
        if (address.base == MemoryAddress::Base::Slot) indexed[address.id] = true;
    }
    return indexed;
}

bool AccessAnalysis::may_touch(SlotId slot, const MemoryAccess& access) const {
    const auto whole = sized({MemoryAddress::Base::Slot, slot.value, std::nullopt, 0, 0},
                             function_.slots[slot.value].type);
    return !whole || may_alias(*whole, access);
}

bool AccessAnalysis::private_object(hir::ObjectId id) const {
    hir::EntityReads::check_object(id.value);
    return effects_ && id.value < effects_->private_objects.size() && effects_->private_objects[id.value];
}

bool AccessAnalysis::distinct(const hir::Object& object) {
    return !object.alias_target && !object.weakref_target &&
           !object.fixed_address;
}

std::optional<MemoryAccess> AccessAnalysis::sized(MemoryAddress address,
                                                  hir::TypeId type) const {
    const auto size = hir::natural_size(module_, type, target_);
    if (!size || *size == 0) return std::nullopt;
    return sized(address, *size);
}

std::optional<AccessAnalysis::FormMemory> AccessAnalysis::form_memory(const ManagedValue& value) const {
    if (value.kind != ValueKind::MachineInstruction || !target_.form_access_bytes || value.is_volatile_access ||
        value.undefines_memory) return std::nullopt;
    const auto bytes = target_.form_access_bytes(instruction_form(target_, value.instruction_form));
    if (!bytes) return std::nullopt;
    FormMemory result;
    if (*bytes) each_form_operand(target_, value, [&](const InstructionOperandEntry& field, ValueId address) {
        if (!field.allow_memory) return;
        result.access = sized(decompose(address), *bytes);
        result.access->point = value.id;
        result.access->type_classes = value.type_classes;
        result.store = field.role != InstructionOperandRole::Input;
    });
    return result;
}

MemoryAccess AccessAnalysis::sized(MemoryAddress address, std::uint64_t size) const {
    MemoryAccess access;
    access.address = address;
    access.size = size;
    if (!storage_.empty() && address.origin &&
        address.origin->first == MemoryAddress::Base::Slot) {
        access.address.origin->second = storage_[address.origin->second];
    }
    if (address.base == MemoryAddress::Base::Slot) {
        const auto& slot = function_.slots[address.id];
        access.address.addressed = addressed_[address.id];
        access.address.escaped = escaped_[address.id];
        access.address.own = !slot.result;
        if (!storage_.empty()) access.address.id = storage_[address.id];
        // Compiler-made slots, such as a variadic frame record, and
        // source slots with [[storage]] may hold objects of other types.
        if ((slot.declared || slot.source_parameter) && !slot.provides_storage)
            access.defined = module_.defined_records(slot.type, target_);
    } else if (address.base == MemoryAddress::Base::Object) {
        access.defined = defined_object(module_, target_, hir::ObjectId{address.id});
        access.address.hidden = private_object({address.id}) && !held_objects_.contains(address.id);
    }
    return access;
}

std::uint64_t AccessAnalysis::stride(hir::TypeId pointer) const {
    const auto& type = module_.type(pointer);
    if (type.kind != hir::Type::Kind::Pointer || !type.pointee) return 1;
    return std::max<std::uint64_t>(
        1, hir::layout_size(module_, *type.pointee, target_).value_or(1));
}

std::optional<std::int64_t> AccessAnalysis::constant_index(ValueId id) const {
    const auto& index = function_.values[id.value];
    // Lowering widens constant subscripts, and analyses run before the fold.
    const bool unsigned_widening = index.kind == ValueKind::Cast && index.cast == CastOperation::ZeroExtend;
    const bool widened = unsigned_widening ||
        (index.kind == ValueKind::Cast && index.cast == CastOperation::SignExtend);
    const auto& value = widened ? function_.values[index.operands[0].value] : index;
    if (value.kind != ValueKind::ConstantInteger) return std::nullopt;
    const auto size = hir::natural_size(module_, value.type, target_);
    if (!size || *size == 0 || *size > 8) return std::nullopt;
    const auto bits = static_cast<unsigned>(*size * 8);
    auto integer = value.integer;
    if (bits < 64) {
        integer &= (std::uint64_t{1} << bits) - 1U;
        if (!unsigned_widening && ((integer >> (bits - 1U)) & 1U)) {
            integer |= ~((std::uint64_t{1} << bits) - 1U);
        }
    }
    return static_cast<std::int64_t>(integer);
}

bool AccessAnalysis::displace(MemoryAddress& address, ValueId index,
                              std::uint64_t scale, const IndexValue& index_value) const {
    const auto constant = index_value ? index_value(index) : constant_index(index);
    if (constant) {
        const auto offset = static_cast<__int128_t>(address.offset) +
                            static_cast<__int128_t>(*constant) *
                                static_cast<__int128_t>(scale);
        if (offset < std::numeric_limits<std::int64_t>::min() ||
            offset > std::numeric_limits<std::int64_t>::max()) {
            return false;
        }
        address.offset = static_cast<std::int64_t>(offset);
        return true;
    }
    if (address.index) return false;
    address.index = index;
    address.scale = scale;
    return true;
}

std::optional<std::pair<MemoryAddress::Base, std::uint32_t>>
AccessAnalysis::pointer_origin(ValueId id) const {
    using Base = MemoryAddress::Base;
    std::optional<std::pair<Base, std::uint32_t>> origin;
    std::unordered_set<std::uint32_t> visited;
    std::vector<ValueId> pending{id};
    while (!pending.empty()) {
        const auto at = pending.back();
        pending.pop_back();
        if (!visited.insert(at.value).second) continue;
        if (visited.size() > 64) return std::nullopt;
        const auto& value = function_.values[at.value];
        if (value.kind == ValueKind::Phi) {
            for (const auto& incoming : value.incoming) pending.push_back(incoming.value);
        } else if (value.kind == ValueKind::IndexedAddress ||
                   (value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret &&
                    module_.type(function_.values[value.operands[0].value].type)
                        .kind == hir::Type::Kind::Pointer)) {
            pending.push_back(value.operands[0]);
        } else {
            std::pair<Base, std::uint32_t> root;
            if (value.kind == ValueKind::GlobalAddress && value.object &&
                distinct(module_.object(*value.object))) {
                root = {Base::Object, value.object->value};
            } else if (value.kind == ValueKind::SlotAddress && value.slot) {
                root = {Base::Slot, value.slot->value};
            } else {
                return std::nullopt;
            }
            if (origin && origin != root) return std::nullopt;
            origin = root;
        }
    }
    return origin;
}

MemoryAddress AccessAnalysis::decompose(ValueId id) const {
    return decompose(id, {});
}

MemoryAddress AccessAnalysis::decompose(ValueId id, const IndexValue& index_value) const {
    std::int64_t offset = 0, within = 0;
    std::optional<ValueId> index;
    std::uint64_t scale = 0;
    const auto at = [&](MemoryAddress::Base base, std::uint32_t root) {
        MemoryAddress address{base, root, index, scale, offset};
        address.within = within;
        return address;
    };
    for (unsigned depth = 0; depth < 64; ++depth) {
        const auto& value = function_.values[id.value];
        if (value.kind == ValueKind::Cast &&
            value.cast == CastOperation::Reinterpret &&
            value.operands.size() == 1 &&
            module_.type(value.type).kind == hir::Type::Kind::Pointer &&
            module_.type(function_.values[value.operands[0].value].type)
                    .kind == hir::Type::Kind::Pointer) {
            id = value.operands[0];
            continue;
        }
        if (value.kind == ValueKind::IndexedAddress &&
            value.operands.size() == 2) {
            MemoryAddress partial{MemoryAddress::Base::Value, 0, index, scale,
                                  offset};
            if (!displace(partial, value.operands[1], stride(value.type), index_value)) {
                break;
            }
            if (partial.index && !index) within = offset;
            offset = partial.offset;
            index = partial.index;
            scale = partial.scale;
            id = value.operands[0];
            continue;
        }
        if (value.kind == ValueKind::GlobalAddress && value.object &&
            distinct(module_.object(*value.object))) {
            return at(MemoryAddress::Base::Object, value.object->value);
        }
        if (value.kind == ValueKind::SlotAddress && value.slot) {
            return at(MemoryAddress::Base::Slot, value.slot->value);
        }
        break;
    }
    auto address = at(MemoryAddress::Base::Value, id.value);
    // The caller computed a pointer argument before this call's slots
    // existed. A record argument the call owns in its incoming area is
    // excluded.
    const auto& root = function_.values[id.value];
    if (root.kind == ValueKind::Phi) address.origin = pointer_origin(id);
    if (!based_.empty() && id.value < based_.size()) {
        address.restricted = restricted_[id.value];
        address.based = based_[id.value];
    }
    address.incoming = root.kind == ValueKind::Parameter &&
                       !root.parameter_address && !root.parameter_memory &&
                       !root.parameter_byte_offset &&
                       module_.type(root.type).kind == hir::Type::Kind::Pointer;
    return address;
}

namespace {

bool pointer_type(const hir::Module& module, hir::TypeId id) {
    return module.type(id).kind == hir::Type::Kind::Pointer;
}

using Address = MemoryAddress;
using Access = MemoryAccess;

std::vector<BlockId> reverse_postorder(const ManagedFunction& function) {
    std::vector<BlockId> order;
    std::vector<bool> visited(function.blocks.size());
    std::vector<std::pair<BlockId, std::size_t>> stack{{function.entry, 0}};
    visited[function.entry.value] = true;
    while (!stack.empty()) {
        auto& [block, next] = stack.back();
        const auto& successors = function.blocks[block.value].terminator.successors;
        if (next < successors.size()) {
            const auto successor = successors[next++];
            if (!visited[successor.value]) {
                visited[successor.value] = true;
                stack.push_back({successor, 0});
            }
            continue;
        }
        order.push_back(block);
        stack.pop_back();
    }
    std::reverse(order.begin(), order.end());
    return order;
}

// A location's contents known equal to an SSA value. A `typed` entry
// outlived a store that may write its bytes only by type class: loads of
// its classes still read the value, but the bytes may differ. A `pathed`
// one outlived such a store by the records they access or the defined
// object it names: loads with its record facts still read the value.
struct Available {
    Access access;
    ValueId value;
    bool typed{};
    bool pathed{};
    friend bool operator==(const Available&, const Available&) = default;
};

bool same_bytes(const Access& left, const Access& right) {
    return left.address == right.address && left.size == right.size;
}

// Whether a load of `access` reads an entry's value: the same bytes, for
// a typed entry only types of its classes, and for a pathed one only
// through its record, at its offset, and in its defined object.
bool serves(const Available& entry, const Access& access) {
    return same_bytes(entry.access, access) &&
           (!entry.typed || (access.type_classes != 0 &&
                             (access.type_classes & ~entry.access.type_classes) == 0)) &&
           (!entry.pathed || ((access.sharing || access.defined) &&
                              access.sharing == entry.access.sharing &&
                              access.record_offset == entry.access.record_offset &&
                              access.record_begin == entry.access.record_begin &&
                              access.record_end == entry.access.record_end &&
                              access.defined == entry.access.defined));
}
using MemoryState = std::vector<Available>;

constexpr std::size_t maximum_available = 64;

// The width of an integer or floating scalar whose bits a scalar of another
// such type may reinterpret.
std::optional<unsigned> reinterpretable_bits(const hir::Module& module,
                                             hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind != hir::Type::Kind::Builtin) return std::nullopt;
    switch (type.builtin) {
    case BuiltinType::I8:
    case BuiltinType::U8: return 8U;
    case BuiltinType::I16:
    case BuiltinType::U16: return 16U;
    case BuiltinType::I32:
    case BuiltinType::U32:
    case BuiltinType::F32: return 32U;
    case BuiltinType::I64:
    case BuiltinType::U64:
    case BuiltinType::F64: return 64U;
    case BuiltinType::Iptr:
    case BuiltinType::Uptr: return module.address_bits;
    default: return std::nullopt;
    }
}

// Whether a value of type `from` can serve a load of type `to` of its bytes.
bool reinterpretable(const hir::Module& module, const Subtarget& subtarget, hir::TypeId from, hir::TypeId to) {
    const auto vector = [&](hir::TypeId id) {
        return module.type(id).kind == hir::Type::Kind::Vector && !module.type(id).scalable;
    };
    if (vector(from) && vector(to)) return vectors_convert(module, subtarget, from, to);
    const auto bits = reinterpretable_bits(module, to);
    return bits && reinterpretable_bits(module, from) == bits;
}

// Type- or path-based disambiguation only preserves reads through the
// original view. An unrestricted entry still describes its physical bytes.
bool covers_bytes(const Available& entry, const Access& access) {
    if (entry.typed || entry.pathed) return false;
    const auto& from = entry.access.address;
    const auto& to = access.address;
    const auto offset = static_cast<__int128_t>(to.offset) - from.offset;
    return from.base == to.base && from.id == to.id && from.index == to.index && from.scale == to.scale &&
        offset >= 0 && offset + access.size <= entry.access.size;
}

std::optional<ValueKind> scalar_constant_kind(const hir::Type& type) {
    if (type.kind == hir::Type::Kind::Pointer) return ValueKind::ConstantInteger;
    if (type.kind != hir::Type::Kind::Builtin || type.builtin == BuiltinType::Label ||
        type.builtin == BuiltinType::Void) return std::nullopt;
    return type.builtin >= BuiltinType::F32 && type.builtin <= BuiltinType::Fptr
        ? ValueKind::ConstantFloating : ValueKind::ConstantInteger;
}

// A load replaced with a cast of a known value or zero bits of its type.
struct View {
    BlockId block;
    ValueId load;
    std::optional<ValueId> source;
    hir::TypeId type;
    SourceLocation location;
};

// A memory operation of a loop and the bytes it accesses.
struct LoopAccess {
    ValueId value;
    BlockId block;
    std::size_t position{};
    Access access;
};

// Moves out of `loop` each ordinary store to one location that runs before
// every exit of the loop and whose bytes no other memory operation of the
// loop may access. Copies of those stores run on each exit edge instead, in a
// block of their own: every path that leaves the loop stored before, and the
// value of the last store remains.
bool sink_stores(ManagedFunction& function, const hir::Module& hir_module,
                 const CompilerOptions& options, const NaturalLoop& loop, const DominatorTree& dominators,
                 const AccessAnalysis& analysis,
                 const std::vector<bool>& labeled) {
    const bool size_goal = options.optimize_for != OptimizationGoal::Speed;
    std::vector<std::uint32_t> members(loop.blocks.begin(), loop.blocks.end());
    std::sort(members.begin(), members.end());
    std::vector<std::pair<BlockId, BlockId>> exits;
    for (const auto member : members) {
        // A labeled block may be entered other than through the header.
        if (labeled[member] ||
            !dominators.dominates(loop.header, BlockId{member})) {
            return false;
        }
        const auto& terminator = function.blocks[member].terminator;
        for (const auto successor : terminator.successors) {
            if (loop.blocks.contains(successor.value)) continue;
            if (terminator.kind == TerminatorKind::IndirectBranch) return false;
            exits.push_back({BlockId{member}, successor});
        }
    }
    if (exits.empty() || (size_goal && exits.size() > 1)) return false;

    std::vector<LoopAccess> accesses;
    std::vector<std::uint32_t> lifetimes;
    for (const auto member : members) {
        const auto& block = function.blocks[member];
        for (std::size_t position = 0; position < block.values.size();
             ++position) {
            const auto id = block.values[position];
            const auto& value = function.values[id.value];
            // A trap in place must observe the stores of earlier passes.
            if (value.kind == ValueKind::PatchValue ||
                traps_in_place(value, function, hir_module, options.floating_environment)) {
                return false;
            }
            if (!value.effect_input && !value.effect_output) continue;
            if ((value.kind == ValueKind::LifetimeStart ||
                 value.kind == ValueKind::LifetimeEnd) && value.slot) {
                lifetimes.push_back(value.slot->value);
                continue;
            }
            // Calls, atomics, volatile accesses, machine instructions, traps,
            // and dynamic-stack operations may access any memory or end the
            // program inside the loop.
            if (const auto form = analysis.form_memory(value); form && !form->access) continue;
            const auto access = load_kind(value.kind) || store_kind(value.kind)
                                    ? analysis.access(value)
                                    : std::nullopt;
            if (!access) return false;
            accesses.push_back({id, block.id, position, *access});
        }
    }

    const auto varies = [&](ValueId id) {
        return std::any_of(members.begin(), members.end(), [&](std::uint32_t member) {
            const auto& values = function.blocks[member].values;
            return std::find(values.begin(), values.end(), id) != values.end();
        });
    };
    std::vector<LoopAccess> sunk;
    for (const auto& store : accesses) {
        const auto& address = store.access.address;
        if (!store_kind(function.values[store.value.value].kind) ||
            (address.base == Address::Base::Value && varies(ValueId{address.id})) ||
            (address.index && varies(*address.index)) ||
            std::any_of(lifetimes.begin(), lifetimes.end(), [&](std::uint32_t slot) {
                return analysis.may_touch(SlotId{slot}, store.access);
            }) ||
            std::any_of(accesses.begin(), accesses.end(),
                        [&](const LoopAccess& other) {
                            // A load runs after the store in the loop's
                            // order, the store's own pass or a later one.
                            return other.value != store.value &&
                                   analysis.may_access_loop_store(
                                       store.access, other.access,
                                       store_kind(function.values[other.value.value].kind));
                        }) ||
            !std::all_of(exits.begin(), exits.end(), [&](const auto& exit) {
                return dominators.dominates(store.block, exit.first);
            })) {
            continue;
        }
        sunk.push_back(store);
    }
    if (sunk.empty()) return false;
    // Each sunk store dominates the exits, so they lie on one dominator chain
    // and the copies keep their order.
    std::sort(sunk.begin(), sunk.end(),
              [&](const LoopAccess& left, const LoopAccess& right) {
                  return left.block == right.block
                             ? left.position < right.position
                             : dominators.dominates(left.block, right.block);
              });

    std::unordered_set<std::uint32_t> removed;
    for (const auto& store : sunk) {
        const auto& address = store.access.address;
        if (address.base == Address::Base::Slot)
            keep_departing_assignment(function, store.block, store.value, SlotId{address.id},
                                      !address.index && !address.offset);
        removed.insert(store.value.value);
    }
    for (const auto& [from, to] : exits) {
        ManagedBlock block;
        block.id = BlockId{static_cast<std::uint32_t>(function.blocks.size())};
        block.location = function.blocks[to.value].location;
        block.predecessors = {from};
        ManagedEffect entry;
        entry.id =
            EffectId{static_cast<std::uint32_t>(function.effects.size())};
        entry.location = block.location;
        entry.kind = EffectKind::Phi;
        entry.incoming = {
            {from, function.blocks[from.value].terminator.effect}};
        block.effect = entry.id;
        function.effects.push_back(std::move(entry));
        auto effect = block.effect;
        for (const auto& store : sunk) {
            auto copy = function.values[store.value.value];
            // Like a promoted store flushed at the exit, this write
            // sees the final counter, not a value from the loop body.
            copy.location.moved = true;
            copy.id =
                ValueId{static_cast<std::uint32_t>(function.values.size())};
            ManagedEffect output;
            output.id =
                EffectId{static_cast<std::uint32_t>(function.effects.size())};
            output.location = copy.location;
            output.kind = EffectKind::Operation;
            output.input = effect;
            output.operation = copy.id;
            copy.effect_input = effect;
            copy.effect_output = output.id;
            effect = output.id;
            block.values.push_back(copy.id);
            function.values.push_back(std::move(copy));
            function.effects.push_back(std::move(output));
        }
        block.terminator.kind = TerminatorKind::Branch;
        block.terminator.location = block.location;
        block.terminator.successors = {to};
        block.terminator.effect = effect;

        auto& successors = function.blocks[from.value].terminator.successors;
        std::replace(successors.begin(), successors.end(), to, block.id);
        auto& target = function.blocks[to.value];
        std::replace(target.predecessors.begin(), target.predecessors.end(),
                     from, block.id);
        for (const auto id : target.values) {
            for (auto& incoming : function.values[id.value].incoming) {
                if (incoming.predecessor == from) {
                    incoming.predecessor = block.id;
                }
            }
        }
        for (auto& incoming : function.effects[target.effect.value].incoming) {
            if (incoming.predecessor == from) incoming = {block.id, effect};
        }
        function.blocks.push_back(std::move(block));
    }
    remove_effectful_values(function, removed);
    return true;
}

} // namespace

bool AccessAnalysis::clobbers_call_inputs(const ManagedValue& op,
                                           const ManagedValue& call) const {
    const auto& reader = module_.function(*call.callee).effects;
    if (op.is_volatile_access) return true;
    if (load_kind(op.kind)) return false;
    if (store_kind(op.kind)) {
        const auto write = access(op);
        return !write || (reader ? call_may_read(call, *write) : !call_preserves(call, *write));
    }
    if (op.kind != ValueKind::Call || !op.callee) return true;
    if (effects_ && effects_->only_reads(op)) return false;
    if (!reader) return true;
    const auto reads = reader->reads;
    const auto& contract = module_.function(*op.callee).effects;
    if (!contract) return true;
    if (contract->writes.inaccessible) {
        if (reads.inaccessible) return true;
        // The reader may receive a pointer into the writer's static.
        for (const auto& arg : call.call_arguments)
            if (arg.value && pointer_type(module_, arg.type) &&
                may_be_inaccessible(module_, decompose(*arg.value))) return true;
    }
    if (op.slot && reads.arguments) return true;
    for (const auto& arg : op.call_arguments) {
        if (arg.cell && reads.arguments) return true;
        if (!contract->writes.arguments || !arg.value || !pointer_type(module_, arg.type))
            continue;
        // Writes may reach the entire containing object, even through
        // an interior pointer. Unknown bases can overlap.
        const auto base = decompose(*arg.value);
        if (base.base == Address::Base::Value) return true;
        const auto type = base.base == Address::Base::Slot
            ? function_.slots[base.id].type : module_.object(hir::ObjectId{base.id}).type;
        const auto whole = sized({base.base, base.id, std::nullopt, 0, 0}, type);
        if (!whole || call_may_read(call, *whole)) return true;
    }
    return false;
}

bool forward_memory_values(ManagedFunction& function,
                           const hir::Module& hir_module,
                           const Subtarget& subtarget,
                           const GroupEffects* effects,
                           const CallRegisterRoom* room,
                           const floating::Environment* environment,
                           const std::function<void(BlockId, ValueId, ValueId)>& forwarded) {
    const AccessAnalysis analysis(function, hir_module, subtarget.target(), effects);
    std::vector<std::optional<Access>> accesses(function.values.size());
    std::unordered_set<std::uint32_t> zero_units;
    bool undefines_memory = false;
    for (const auto& value : function.values) {
        undefines_memory |= value.undefines_memory;
        if (load_kind(value.kind) || store_kind(value.kind)) {
            accesses[value.id.value] = analysis.access(value);
            if (store_kind(value.kind) && zero_splat(function, value.operands.back()))
                zero_units.insert(value.operands.back().value);
        }
    }
    std::vector<bool> labeled(function.blocks.size());
    for (const auto& label : function.labels) labeled[label.block.value] = true;

    // Loads make their location available with their own result, stores
    // with their source, so the transfer is a monotone gen/kill function.
    // A rewrite then replaces a load whose location is already available.
    ValueReplacements replacements;
    // The record arguments of a call are distinct objects, so a record load
    // stays when a call that passes it already passes its replacement.
    std::unordered_map<std::uint32_t, std::vector<ValueId>> passed_to;
    for (const auto& value : function.values) {
        if (value.kind != ValueKind::Call) continue;
        for (const auto operand : value.operands) passed_to[operand.value].push_back(value.id);
    }
    const auto shared_argument = [&](ValueId load, ValueId replacement) {
        const auto kind = hir_module.type(function.values[load.value].type).kind;
        const auto found = passed_to.find(load.value);
        if ((kind != hir::Type::Kind::Record && kind != hir::Type::Kind::Array) ||
            found == passed_to.end()) return false;
        return std::any_of(found->second.begin(), found->second.end(), [&](ValueId call) {
            const auto& operands = function.values[call.value].operands;
            return std::any_of(operands.begin(), operands.end(), [&](ValueId operand) {
                return operand != load && replacements.resolve(operand) == replacement;
            });
        });
    };
    std::unordered_set<std::uint32_t> removed;
    std::vector<View> views;
    // The value whose bits an SSA value, or a view yet to be added, passes on.
    const auto origin = [&](ValueId id) {
        for (;;) {
            id = replacements.resolve(id);
            if (id.value >= function.values.size()) {
                const auto& view = views[id.value - function.values.size()];
                if (!view.source) return id;
                id = *view.source;
                continue;
            }
            const auto& value = function.values[id.value];
            if (value.kind != ValueKind::Cast || value.cast != CastOperation::Reinterpret) return id;
            id = value.operands.front();
        }
    };
    const auto fixed_store = [&](const Available& entry) {
        const auto& access = entry.access;
        return access.address.base != Address::Base::Value && !access.address.index &&
               access.point && store_kind(function.values[access.point->value].kind);
    };
    const auto transfer = [&](const ManagedBlock& block, MemoryState& state,
                              bool rewrite) {
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            if (!value.effect_input && !value.effect_output) continue;
            const auto& access = accesses[id.value];
            if (load_kind(value.kind) && access) {
                const auto found = std::find_if(
                    state.begin(), state.end(), [&](const Available& entry) {
                        return serves(entry, *access) &&
                               function.values[entry.value.value].type == value.type;
                    });
                const auto view = std::find_if(
                    state.begin(), state.end(), [&](const Available& entry) {
                        return serves(entry, *access) &&
                               reinterpretable(hir_module, subtarget,
                                               function.values[entry.value.value].type, value.type);
                    });
                if (rewrite && found != state.end() &&
                    !shared_argument(id, replacements.resolve(found->value))) {
                    const auto reaching = replacements.resolve(found->value);
                    replacements.add(id, reaching);
                    if (forwarded) forwarded(block.id, id, reaching);
                    removed.insert(id.value);
                } else if (rewrite && found == state.end() && view != state.end()) {
                    const ValueId cast{static_cast<std::uint32_t>(
                        function.values.size() + views.size())};
                    views.push_back({block.id, id,
                                     replacements.resolve(view->value),
                                     value.type, value.location});
                    replacements.add(id, cast);
                    removed.insert(id.value);
                } else if (rewrite && !zero_units.empty() && scalar_constant_kind(hir_module.type(value.type)) &&
                           std::ranges::any_of(state, [&](const Available& entry) {
                               return zero_units.contains(entry.value.value) && covers_bytes(entry, *access);
                           })) {
                    const ValueId zero{static_cast<std::uint32_t>(function.values.size() + views.size())};
                    views.push_back({block.id, id, std::nullopt, value.type, value.location});
                    replacements.add(id, zero);
                    removed.insert(id.value);
                }
                // Keep an exact-typed result while there is room. At
                // capacity refresh the store that already serves this
                // view, retaining its type and path restrictions.
                auto held = found;
                if (held == state.end() && state.size() >= maximum_available &&
                    view != state.end() && fixed_store(*view)) held = view;
                if (held != state.end()) {
                    std::rotate(held, held + 1, state.end());
                } else {
                    state.push_back({*access, id});
                }
            } else if (store_kind(value.kind) && access) {
                const auto stored = value.kind == ValueKind::PointerStore
                                        ? value.operands[1]
                                        : value.operands[0];
                // Values from before an instruction that undefines memory
                // can still serve loads, but cannot prove a store redundant.
                // The state does not track which entries crossed one.
                if (rewrite && !undefines_memory &&
                    std::any_of(state.begin(), state.end(), [&](const Available& entry) {
                        return same_bytes(entry.access, *access) && !entry.typed &&
                               !entry.pathed && origin(entry.value) == origin(stored);
                    })) {
                    removed.insert(id.value);
                }
                // A later load of an entry's bytes would read the store.
                std::erase_if(state, [&](const Available& entry) {
                    return analysis.may_read_written(*access, entry.access);
                });
                // The others it may overwrite stay for loads of their
                // classes, or else of their records.
                for (auto& entry : state) {
                    if (!analysis.may_alias(*access, entry.access)) continue;
                    if (access->type_classes != 0 && entry.access.type_classes != 0 &&
                        (access->type_classes & entry.access.type_classes) == 0) {
                        entry.typed = true;
                    } else {
                        entry.pathed = true;
                    }
                }
                state.push_back({*access, stored});
            } else if ((value.kind == ValueKind::LifetimeStart ||
                        value.kind == ValueKind::LifetimeEnd) && value.slot) {
                std::erase_if(state, [&](const Available& entry) {
                    return entry.access.address.base == Address::Base::Slot &&
                           entry.access.address.id == value.slot->value;
                });
            } else if (value.kind == ValueKind::Call) {
                // A record value stays with the call it may be passed to:
                // the call may own the copy that carries it.
                std::erase_if(state, [&](const Available& entry) {
                    const auto kind =
                        hir_module.type(function.values[entry.value.value].type).kind;
                    return kind == hir::Type::Kind::Record ||
                           kind == hir::Type::Kind::Array ||
                           analysis.may_read_call_written(value, entry.access);
                });
                // Those it may write by another kind stay for loads of
                // their classes through their records.
                for (auto& entry : state) {
                    if (!analysis.call_may_write(value, entry.access)) continue;
                    entry.typed = true;
                    entry.pathed = true;
                }
                // A value kept across the call that its preserved registers
                // cannot hold would be spilled and reloaded: reloading the
                // location costs no more. The newest entries stay.
                const auto found = room ? room->room.find(id.value) : decltype(room->room.end()){};
                if (room && found != room->room.end()) {
                    auto left = found->second;
                    std::vector<Available> kept;
                    for (auto entry = state.rbegin(); entry != state.rend(); ++entry) {
                        const auto units = room->weight(entry->value);
                        bool fits = true;
                        for (unsigned bank = 0; bank < left.size(); ++bank) {
                            fits = fits && units[bank] <= left[bank];
                        }
                        if (!fits) continue;
                        for (unsigned bank = 0; bank < left.size(); ++bank) left[bank] -= units[bank];
                        kept.push_back(*entry);
                    }
                    state.assign(kept.rbegin(), kept.rend());
                }
            } else if (const auto form = analysis.form_memory(value)) {
                if (form->store) std::erase_if(state, [&](const Available& entry) {
                    return analysis.may_alias(*form->access, entry.access);
                });
            } else if (!value.undefines_memory) {
                // Atomics, volatile accesses, other machine instructions, and
                // the other effects may change any memory.
                state.clear();
            }
            if (state.size() > maximum_available) {
                // A different scalar view admitted earlier can still
                // occupy a second entry for the same bytes. Give its
                // place to the reaching store so the preheader and the
                // backedge can agree on that store at the loop header.
                const auto& oldest = state.front();
                if (fixed_store(oldest)) {
                    const auto last = state.rend() - 1;
                    const auto view = std::find_if(state.rbegin(), last, [&](const Available& entry) {
                        return serves(oldest, entry.access) && entry.access.point &&
                               load_kind(function.values[entry.access.point->value].kind);
                    });
                    if (view != last) *view = oldest;
                }
                state.erase(state.begin());
            }
        }
    };

    const auto order = reverse_postorder(function);
    std::vector<bool> reachable(function.blocks.size());
    for (const auto block : order) reachable[block.value] = true;
    std::vector<std::optional<MemoryState>> exits(function.blocks.size());
    // A location whose predecessors leave different known values in it holds
    // a phi of those values at a join.
    std::vector<MemoryState> joined(function.blocks.size());
    const auto entry_state = [&](BlockId id) {
        MemoryState state;
        const auto& block = function.blocks[id.value];
        if (id == function.entry || labeled[id.value]) return state;
        bool first = true;
        for (const auto predecessor : block.predecessors) {
            if (!reachable[predecessor.value] || !exits[predecessor.value]) {
                continue;
            }
            const auto& incoming = *exits[predecessor.value];
            if (first) {
                state = incoming;
                first = false;
                continue;
            }
            const auto match = [&](const Available& entry) {
                return std::find_if(incoming.begin(), incoming.end(), [&](const Available& other) {
                    return other.access == entry.access && other.value == entry.value;
                });
            };
            for (auto& entry : state) {
                if (const auto found = match(entry); found != incoming.end()) {
                    entry.typed = entry.typed || found->typed;
                    entry.pathed = entry.pathed || found->pathed;
                }
            }
            std::erase_if(state, [&](const Available& entry) {
                return match(entry) == incoming.end();
            });
        }
        for (const auto& phi : joined[id.value]) {
            std::erase_if(state, [&](const Available& entry) {
                return same_bytes(entry.access, phi.access);
            });
            state.push_back(phi);
        }
        return state;
    };
    const auto solve = [&] {
        for (unsigned sweep = 0; sweep < 16; ++sweep) {
            bool converged = true;
            for (const auto id : order) {
                auto state = entry_state(id);
                transfer(function.blocks[id.value], state, false);
                if (exits[id.value] != state) {
                    exits[id.value] = std::move(state);
                    converged = false;
                }
            }
            if (converged) return true;
        }
        return false;
    };
    if (!solve()) return false;
    // Only locations that some load reads are worth a phi.
    using Bytes = std::pair<Address, std::uint64_t>;
    const auto hash = [](const Bytes& bytes) -> std::size_t {
        const auto& [address, size] = bytes;
        const auto index = address.index ? address.index->value : 0;
        return ((address.id * 31U + index) * 31U + static_cast<std::size_t>(address.offset)) * 31U + size;
    };
    std::unordered_set<Bytes, decltype(hash)> read(0, hash);
    // The loads through an address that a block chooses among its predecessors'.
    struct ChosenRead {
        Access access;
        hir::TypeId type;
    };
    std::vector<std::vector<ChosenRead>> chosen(function.blocks.size());
    if (std::ranges::any_of(order, [&](BlockId id) {
            return function.blocks[id.value].predecessors.size() >= 2 && !labeled[id.value];
        })) {
        std::unordered_map<std::uint32_t, std::vector<ChosenRead>> reads;
        for (const auto& value : function.values) {
            const auto& access = accesses[value.id.value];
            if (!load_kind(value.kind) || !access) continue;
            read.emplace(access->address, access->size);
            if (access->address.base != Address::Base::Value || access->address.index ||
                function.values[access->address.id].kind != ValueKind::Phi) continue;
            auto& list = reads[access->address.id];
            if (std::ranges::none_of(list, [&](const ChosenRead& other) {
                    return same_bytes(other.access, *access) && other.type == value.type;
                })) list.push_back({*access, value.type});
        }
        if (!reads.empty())
            for (const auto id : order)
                for (const auto value : function.blocks[id.value].values)
                    if (const auto found = reads.find(value.value); found != reads.end())
                        std::ranges::move(found->second, std::back_inserter(chosen[id.value]));
    }
    bool inserted = false;
    std::optional<DominatorTree> dominators;
    for (unsigned round = 0; round < 4; ++round) {
        bool added = false;
        for (const auto id : order) {
            const auto& block = function.blocks[id.value];
            if (block.predecessors.size() < 2 || labeled[id.value] ||
                std::any_of(block.predecessors.begin(), block.predecessors.end(),
                            [&](BlockId predecessor) {
                                return !reachable[predecessor.value] ||
                                       !exits[predecessor.value];
                            })) {
                continue;
            }
            const auto candidates = *exits[block.predecessors.front().value];
            for (const auto& candidate : candidates) {
                const auto type = function.values[candidate.value.value].type;
                if (!read.contains({candidate.access.address, candidate.access.size}) ||
                    std::any_of(joined[id.value].begin(), joined[id.value].end(),
                                [&](const Available& phi) {
                                    return same_bytes(phi.access, candidate.access);
                                })) {
                    continue;
                }
                ManagedValue phi;
                phi.kind = ValueKind::Phi;
                phi.type = type;
                phi.location = block.location;
                bool everywhere = true;
                bool differs = false;
                bool typed = false;
                bool pathed = false;
                for (const auto predecessor : block.predecessors) {
                    const auto& state = *exits[predecessor.value];
                    // The phi serves loads of the candidate's classes.
                    const auto found = std::find_if(
                        state.begin(), state.end(), [&](const Available& entry) {
                            return serves(entry, candidate.access) &&
                                   function.values[entry.value.value].type == type;
                        });
                    if (found == state.end()) {
                        everywhere = false;
                        break;
                    }
                    differs = differs || found->value != candidate.value;
                    typed = typed || found->typed;
                    pathed = pathed || found->pathed;
                    phi.incoming.push_back({predecessor, found->value});
                }
                if (!everywhere || !differs) continue;
                phi.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                const auto phi_id = phi.id;
                function.values.push_back(std::move(phi));
                auto& values = function.blocks[id.value].values;
                values.insert(values.begin(), phi_id);
                joined[id.value].push_back({candidate.access, phi_id, typed, pathed});
                added = true;
            }
            // A chosen address holds what each of its choices held.
            for (const auto& [access, type] : chosen[id.value]) {
                if (std::ranges::any_of(joined[id.value], [&](const Available& phi) {
                        return same_bytes(phi.access, access);
                    })) continue;
                ManagedValue phi;
                phi.kind = ValueKind::Phi;
                phi.type = type;
                phi.location = block.location;
                bool typed = false;
                bool pathed = false;
                const auto& choices = function.values[access.address.id].incoming;
                for (const auto& choice : choices) {
                    auto there = access;
                    there.address = analysis.decompose(choice.value);
                    there.address.offset += access.address.offset;
                    const auto& state = *exits[choice.predecessor.value];
                    const auto found = std::ranges::find_if(state, [&](const Available& entry) {
                        return serves(entry, there) && function.values[entry.value.value].type == type;
                    });
                    if (found == state.end()) break;
                    typed = typed || found->typed;
                    pathed = pathed || found->pathed;
                    phi.incoming.push_back({choice.predecessor, found->value});
                }
                if (phi.incoming.size() != choices.size()) continue;
                phi.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                const auto phi_id = phi.id;
                function.values.push_back(std::move(phi));
                auto& values = function.blocks[id.value].values;
                values.insert(values.begin(), phi_id);
                joined[id.value].push_back({access, phi_id, typed, pathed});
                added = true;
            }
            // A location that all predecessors but one leave known, where
            // that one branches only here and closes no cycle, becomes known
            // there too through a load at its end, when a load of this block
            // reads it before anything may write it: that load then runs on
            // that edge only. Only a load of a slot cannot fault; another
            // one needs that nothing before it here can keep it from running,
            // and is left to the loop passes at the head of a loop.
            std::vector<ValueId> served;
            std::vector<ValueId> writers;
            bool certain = environment != nullptr;
            for (const auto value_id : block.values) {
                const auto& value = function.values[value_id.value];
                certain = certain && !traps_in_place(value, function, hir_module, *environment);
                if (!value.effect_input && !value.effect_output) continue;
                const auto& access = accesses[value_id.value];
                if ((value.kind == ValueKind::Load || value.kind == ValueKind::PointerLoad ||
                     value.kind == ValueKind::GlobalLoad) &&
                    access && (access->address.base == Address::Base::Slot || certain) &&
                    !access->address.index && !value.partial_update_read && !value.copy_out_read &&
                    std::none_of(writers.begin(), writers.end(), [&](ValueId writer) {
                        const auto& other = function.values[writer.value];
                        const auto& written = accesses[writer.value];
                        if (store_kind(other.kind) && written) return analysis.may_alias(*written, *access);
                        if (other.kind == ValueKind::Call) return analysis.call_may_write(other, *access);
                        if ((other.kind == ValueKind::LifetimeStart ||
                             other.kind == ValueKind::LifetimeEnd) && other.slot) {
                            return analysis.may_touch(*other.slot, *access);
                        }
                        return true;
                    })) {
                    served.push_back(value_id);
                }
                if (value.undefines_memory) continue;
                if (!load_kind(value.kind) || !access) writers.push_back(value_id);
                certain = certain && (((load_kind(value.kind) || store_kind(value.kind)) && access) ||
                                      value.kind == ValueKind::LifetimeStart || value.kind == ValueKind::LifetimeEnd);
            }
            for (const auto load : served) {
                const auto access = *accesses[load.value];
                const auto type = function.values[load.value].type;
                if (std::any_of(joined[id.value].begin(), joined[id.value].end(),
                                [&](const Available& phi) {
                                    return same_bytes(phi.access, access);
                                })) {
                    continue;
                }
                const auto known = [&](BlockId predecessor) {
                    const auto& state = *exits[predecessor.value];
                    return std::find_if(state.begin(), state.end(), [&](const Available& entry) {
                        return serves(entry, access) &&
                               function.values[entry.value.value].type == type;
                    });
                };
                std::optional<BlockId> missing;
                bool several = false;
                for (const auto predecessor : block.predecessors) {
                    if (known(predecessor) != exits[predecessor.value]->end()) continue;
                    several = several || missing.has_value();
                    missing = predecessor;
                }
                if (!missing || several ||
                    function.blocks[missing->value].terminator.successors.size() != 1) {
                    continue;
                }
                if (!dominators) dominators.emplace(function);
                if (access.address.base == Address::Base::Slot
                        ? dominators->dominates(id, *missing)
                        : std::ranges::any_of(block.predecessors, [&](BlockId from) {
                              return dominators->dominates(id, from);
                          })) continue;
                // The load's address, unless it has none, must reach the end
                // of that predecessor.
                // An address that this block forms is formed again before
                // the load.
                std::optional<ValueId> address;
                if (function.values[load.value].kind == ValueKind::PointerLoad) {
                    address = form_address_again(
                        function, function.values[load.value].operands.front(), *missing,
                        function.blocks[missing->value].values.size(),
                        [&](ValueId value) {
                            return std::find(block.values.begin(), block.values.end(), value) ==
                                   block.values.end();
                        });
                    if (!address) continue;
                }
                auto copy = function.values[load.value];
                copy.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                if (address) copy.operands.front() = *address;
                // The predecessor has not executed the statements
                // leading up to this load in the join block.
                copy.location.moved = true;
                auto& predecessor = function.blocks[missing->value];
                ManagedEffect output;
                output.id = EffectId{static_cast<std::uint32_t>(function.effects.size())};
                output.location = copy.location;
                output.kind = EffectKind::Operation;
                output.input = predecessor.terminator.effect;
                output.operation = copy.id;
                copy.effect_input = predecessor.terminator.effect;
                copy.effect_output = output.id;
                predecessor.values.push_back(copy.id);
                predecessor.terminator.effect = output.id;
                for (auto& incoming : function.effects[block.effect.value].incoming) {
                    if (incoming.predecessor == *missing) incoming.effect = output.id;
                }
                const auto copy_id = copy.id;
                function.values.push_back(std::move(copy));
                function.effects.push_back(std::move(output));
                accesses.resize(function.values.size());
                accesses[copy_id.value] = analysis.access(function.values[copy_id.value]);
                ManagedValue phi;
                phi.kind = ValueKind::Phi;
                phi.type = type;
                phi.location = block.location;
                bool typed = false;
                bool pathed = false;
                for (const auto predecessor_id : block.predecessors) {
                    if (predecessor_id == *missing) {
                        phi.incoming.push_back({predecessor_id, copy_id});
                        continue;
                    }
                    const auto found = known(predecessor_id);
                    typed = typed || found->typed;
                    pathed = pathed || found->pathed;
                    phi.incoming.push_back({predecessor_id, found->value});
                }
                phi.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                const auto phi_id = phi.id;
                function.values.push_back(std::move(phi));
                auto& values = function.blocks[id.value].values;
                values.insert(values.begin(), phi_id);
                joined[id.value].push_back({access, phi_id, typed, pathed});
                added = true;
            }
        }
        if (!added) break;
        inserted = true;
        accesses.resize(function.values.size());
        if (!solve()) return true;
    }
    for (const auto id : order) {
        auto state = entry_state(id);
        transfer(function.blocks[id.value], state, true);
    }
    if (removed.empty()) return inserted;
    for (const auto& view : views) {
        ManagedValue value;
        if (view.source) {
            value = make_cast(function, hir_module, view.type, CastOperation::Reinterpret, *view.source);
        } else {
            value.type = view.type;
            value.kind = *scalar_constant_kind(hir_module.type(view.type));
        }
        value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
        value.location = view.location;
        auto& values = function.blocks[view.block.value].values;
        values.insert(std::find(values.begin(), values.end(), view.load), value.id);
        function.values.push_back(std::move(value));
    }
    replacements.apply(function);
    remove_effectful_values(function, removed);
    return true;
}

bool eliminate_overwritten_stores(ManagedFunction& function,
                                  const hir::Module& hir_module,
                                  const TargetInfo& target, const GroupEffects* effects) {
    const AccessAnalysis analysis(function, hir_module, target, effects);
    std::unordered_set<std::uint32_t> removed;
    std::optional<bool> ordinary;
    const auto local_call = [&](const ManagedValue& call) {
        if (call.callee->value >= effects->functions.size()) return false;
        const auto& summary = effects->functions[call.callee->value];
        if (!summary.known || summary.memory_barrier) return false;
        if (!ordinary) {
            ordinary = function.labels.empty() && !hir_module.function(function.source).naked &&
                std::ranges::none_of(function.values, [&](const ManagedValue& op) {
                    return op.kind == ValueKind::DynamicAlloca ||
                           (op.kind == ValueKind::Call && op.callee &&
                            hir_module.function(*op.callee).returns_twice());
                });
        }
        return *ordinary;
    };
    for (const auto& block : function.blocks) {
        // What later stores of the block write before anything may read it.
        std::vector<Access> written;
        const auto covered = [&](const Access& access) {
            std::vector<std::pair<std::int64_t, std::int64_t>> spans;
            for (const auto& entry : written) {
                if (entry.address.base != access.address.base ||
                    entry.address.id != access.address.id ||
                    entry.address.index != access.address.index ||
                    entry.address.scale != access.address.scale) continue;
                spans.push_back({entry.address.offset,
                                 entry.address.offset + static_cast<std::int64_t>(entry.size)});
            }
            std::sort(spans.begin(), spans.end());
            auto reached = access.address.offset;
            const auto end = access.address.offset + static_cast<std::int64_t>(access.size);
            for (const auto& [from, to] : spans) {
                if (from > reached) break;
                reached = std::max(reached, to);
            }
            return reached >= end;
        };
        for (auto item = block.values.rbegin(); item != block.values.rend(); ++item) {
            const auto& value = function.values[item->value];
            if (!value.effect_input && !value.effect_output) continue;
            const auto access = load_kind(value.kind) || store_kind(value.kind)
                                    ? analysis.access(value) : std::nullopt;
            if (store_kind(value.kind) && access) {
                if (covered(*access)) removed.insert(value.id.value);
                else written.push_back(*access);
            } else if (load_kind(value.kind) && access) {
                std::erase_if(written, [&](const Access& entry) {
                    return analysis.may_alias(entry, *access);
                });
            } else {
                if (value.kind == ValueKind::Call && value.callee && effects) {
                    // Only an explicit contract promises normal return.
                    // An unexposed automatic object cannot be observed on
                    // an abnormal exit either, provided there is no reentry.
                    const bool declared = static_cast<bool>(hir_module.function(*value.callee).effects);
                    if (!declared && (written.empty() || !local_call(value))) {
                        written.clear();
                        continue;
                    }
                    std::erase_if(written, [&](const Access& entry) {
                        if (!declared) {
                            const auto& at = entry.address;
                            if (at.base != Address::Base::Slot || !at.own ||
                                analysis.captured(SlotId{at.id}, value.id)) return true;
                            const auto& slot = function.slots[at.id];
                            if (slot.source_parameter || slot.live_on_return ||
                                slot.physical_location || slot.is_volatile) return true;
                        }
                        return analysis.call_may_read(value, entry);
                    });
                    continue;
                }
                if (const auto form = analysis.form_memory(value)) {
                    if (form->access && !form->store) std::erase_if(written, [&](const Access& entry) {
                        return analysis.may_alias(entry, *form->access);
                    });
                    continue;
                }
                // Other effects may read memory or end its life.
                written.clear();
            }
        }
    }
    if (removed.empty()) return false;
    if (!function.debug_variables.empty())
        for (const auto& block : function.blocks) for (const auto id : block.values) {
            if (!removed.contains(id.value)) continue;
            const auto address = analysis.access(function.values[id.value])->address;
            if (address.base == Address::Base::Slot)
                keep_departing_assignment(function, block.id, id, SlotId{address.id},
                                          !address.index && !address.offset);
        }
    remove_effectful_values(function, removed);
    return true;
}

bool sink_loop_stores(ManagedFunction& function, const hir::Module& hir_module,
                      const TargetInfo& target, const CompilerOptions& options) {
    std::vector<bool> labeled(function.blocks.size());
    for (const auto& label : function.labels) labeled[label.block.value] = true;
    // Each sinking adds blocks, so the analyses are rebuilt before the next
    // loop, innermost first. A store only ever moves outward; the bound is a
    // safeguard.
    bool changed = false;
    for (std::size_t round = 0, rounds = function.blocks.size(); round < rounds;
         ++round) {
        const DominatorTree dominators(function);
        const LoopForest forest(function, dominators);
        const AccessAnalysis analysis(function, hir_module, target);
        labeled.resize(function.blocks.size());
        bool sunk = false;
        for (const auto& loop : forest.loops()) {
            if (sink_stores(function, hir_module, options, loop,
                            dominators, analysis, labeled)) {
                sunk = true;
                break;
            }
        }
        if (!sunk) break;
        changed = true;
    }
    return changed;
}

namespace {

// Disjoint displacements from the same loop-invariant base cannot meet,
// even on different iterations. Bound a nonnegative subscript using its
// leading zero bits. Keep both extents in one signed address-width interval
// so scaling and adding the displacement cannot wrap them onto each other.
bool disjoint_loop_displacements(
    const ManagedFunction& function, const hir::Module& module, const TargetInfo& target,
    const CanonicalLoop& loop, std::span<const std::optional<BlockId>> definitions,
    const MemoryAccess& left, const MemoryAccess& right) {
    const auto& x = left.address;
    const auto& y = right.address;
    if (x.base != y.base || x.id != y.id || (!x.index && !y.index)) return false;
    if (module.address_bits == 0 || module.address_bits > 64) return false;
    if (x.base == Address::Base::Value &&
        (!definitions[x.id] || loop.blocks.contains(definitions[x.id]->value))) {
        return false;
    }

    const auto limit = static_cast<__int128_t>(1) << (module.address_bits - 1U);
    const auto end = [&](const MemoryAccess& access) -> std::optional<__int128_t> {
        const auto& at = access.address;
        const auto begin = static_cast<__int128_t>(at.offset);
        const auto first_end = begin + access.size;
        if (begin < -limit || first_end > limit) return std::nullopt;
        if (!at.index) return first_end;
        const auto index_max = nonnegative_index_max(function, module, target, *at.index);
        if (!index_max || (at.scale != 0 && *index_max > (limit - first_end) / at.scale))
            return std::nullopt;
        return first_end + static_cast<__int128_t>(*index_max) * at.scale;
    };
    const auto x_end = end(left);
    const auto y_end = end(right);
    return x_end && y_end && (*x_end <= y.offset || *y_end <= x.offset);
}

} // namespace

std::unordered_map<std::uint32_t, LoadPlacement> invariant_loop_loads(
    const ManagedFunction& function, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options,
    const CanonicalLoop& loop, const DominatorTree& dominators,
    const AccessAnalysis& analysis,
    std::span<const std::optional<BlockId>> definitions) {
    const auto& target = subtarget.target();
    std::unordered_map<std::uint32_t, LoadPlacement> result;
    std::vector<std::uint32_t> members(loop.blocks.begin(), loop.blocks.end());
    std::sort(members.begin(), members.end());
    std::vector<bool> labeled(function.blocks.size());
    for (const auto& label : function.labels) labeled[label.block.value] = true;
    std::vector<Access> written;
    std::vector<std::uint32_t> lifetimes;
    std::vector<LoopAccess> loads;
    std::vector<ValueId> calls;
    bool unknown = false;
    for (const auto member : members) {
        // A labeled block may be entered other than through the header.
        if (labeled[member] || !dominators.dominates(loop.header, BlockId{member})) {
            return result;
        }
        const auto& block = function.blocks[member];
        for (std::size_t position = 0; position < block.values.size(); ++position) {
            const auto id = block.values[position];
            const auto& value = function.values[id.value];
            if (value.kind == ValueKind::PatchValue) unknown = true;
            if (!value.effect_input && !value.effect_output) continue;
            if ((value.kind == ValueKind::LifetimeStart ||
                 value.kind == ValueKind::LifetimeEnd) && value.slot) {
                lifetimes.push_back(value.slot->value);
                continue;
            }
            const auto access = load_kind(value.kind) || store_kind(value.kind)
                                    ? analysis.access(value)
                                    : std::nullopt;
            // Atomics, volatile accesses, other machine instructions, and
            // the other effects may write any memory a pointer reaches; a
            // call what its callee's effects allow.
            if (value.undefines_memory) continue;
            if (const auto form = analysis.form_memory(value)) {
                if (form->store) written.push_back(*form->access);
                continue;
            }
            if (!access && value.kind == ValueKind::Call) {
                calls.push_back(id);
            } else if (!access) {
                unknown = true;
            } else if (store_kind(value.kind)) {
                written.push_back(*access);
            } else if (const auto& type = hir_module.type(value.type);
                       type.kind == hir::Type::Kind::Pointer ||
                       (type.kind == hir::Type::Kind::Builtin &&
                        type.builtin != BuiltinType::Void) ||
                       (type.kind == hir::Type::Kind::Vector &&
                        vector_home(hir_module, subtarget, value.type) != VectorHome::Divided)) {
                loads.push_back({id, block.id, position, *access});
            }
        }
    }
    for (const auto& load : loads) {
        const auto& access = load.access;
        const auto& address = access.address;
        const auto invariant = [&](ValueId value) {
            return definitions[value.value] && !loop.blocks.contains(definitions[value.value]->value);
        };
        const bool speed = options.optimize_for == OptimizationGoal::Speed;
        const bool fixed_index = speed && address.index && invariant(*address.index) &&
            (address.base != Address::Base::Value || invariant(ValueId{address.id}));
        const bool hidden_slot =
            access.address.base == Address::Base::Slot && !access.address.addressed;
        if ((unknown && !hidden_slot) ||
            std::any_of(lifetimes.begin(), lifetimes.end(), [&](std::uint32_t slot) {
                return analysis.may_touch(SlotId{slot}, access);
            }) ||
            std::any_of(written.begin(), written.end(), [&](const Access& store) {
                if (!analysis.may_read_written(store, access)) return false;
                if (!speed) return true;
                if (disjoint_loop_displacements(function, hir_module, target, loop, definitions,
                                                store, access)) return false;
                const auto point = definitions[store.point->value];
                return !fixed_index || !point ||
                    !analysis.disjoint_indexed_elements(store, access, dominators, *point);
            }) ||
            std::any_of(calls.begin(), calls.end(), [&](ValueId call) {
                return analysis.may_read_call_written(function.values[call.value], access);
            })) {
            continue;
        }
        // An earlier read through this very pointer proves that the
        // element of the local array is in bounds. Do not cross a new
        // lifetime or a join. We only need permission to read it again.
        const auto read_before = [&] {
            if (!fixed_index || address.base != Address::Base::Slot || address.escaped ||
                function.slots[address.id].physical_location || function.slots[address.id].result ||
                function.slots[address.id].rounded_alignment) return false;
            const auto& value = function.values[load.value.value];
            if (value.kind != ValueKind::PointerLoad || value.bit_field_region) return false;
            const auto pointer = value.operands.front();
            if (!invariant(pointer)) return false;
            auto at = loop.preheader;
            for (unsigned depth = 0; depth < 4; ++depth) {
                if (labeled[at.value]) return false;
                const auto& block = function.blocks[at.value];
                for (auto i = block.values.rbegin(); i != block.values.rend(); ++i) {
                    const auto& prior = function.values[i->value];
                    if ((prior.kind == ValueKind::LifetimeStart || prior.kind == ValueKind::LifetimeEnd) &&
                        prior.slot && prior.slot->value == address.id) return false;
                    if (prior.kind == value.kind && prior.type == value.type && prior.operands.front() == pointer &&
                        prior.access_offset == value.access_offset && !prior.bit_field_region &&
                        !prior.is_volatile_access && !prior.rare->patch_sink) return true;
                }
                if (block.predecessors.size() != 1 || definitions[pointer.value] == at) break;
                at = block.predecessors.front();
            }
            return false;
        };
        if (speed && faultless_indexed_load(function, hir_module, target, access)) {
            result.emplace(load.value.value, LoadPlacement::Preheader);
        } else if (const auto placement = loop_load_placement(
                function, hir_module, target, options.floating_environment,
                loop, dominators, analysis, load.block, load.position, access)) {
            result.emplace(load.value.value, *placement);
        } else if (speed && options.ivopts && options.tree_slsr && read_before()) {
            result.emplace(load.value.value, LoadPlacement::Preheader);
        }
    }
    return result;
}

std::uint64_t assumed_alignment(const ManagedFunction& function, const hir::Module& hir_module,
                                const TargetInfo& target, const ManagedValue& value) {
    if (value.memory_alignment != 0) return value.memory_alignment;
    const auto type =
        store_kind(value.kind) ? function.values[value.operands.back().value].type : value.type;
    const auto natural = hir::natural_alignment(hir_module, type, target).value_or(1);
    const auto requested = hir_module.type(type).alignment;
    return requested && requested < natural ? requested : natural;
}

bool faultless_access(const ManagedFunction& function, const hir::Module& hir_module,
                      const TargetInfo& target, const MemoryAccess& access,
                      std::uint64_t alignment) {
    const auto& address = access.address;
    if (address.index || address.offset < 0 || address.base == Address::Base::Value) return false;
    std::optional<hir::TypeId> type;
    unsigned requested = 1;
    if (address.base == Address::Base::Slot) {
        type = function.slots[address.id].type;
        requested = function.slots[address.id].minimum_alignment;
    } else if (const auto& object = hir_module.object(hir::ObjectId{address.id});
               object.definition && !object.weak) {
        type = object.type;
        requested = object.minimum_alignment;
    }
    if (!type) return false;
    const auto size = hir::layout_size(hir_module, *type, target);
    const auto aligned = std::max<std::uint64_t>(
        hir::layout_alignment(hir_module, *type, target).value_or(1), requested);
    const auto offset = static_cast<std::uint64_t>(address.offset);
    return size && offset <= *size && access.size <= *size - offset &&
           aligned % alignment == 0 && offset % alignment == 0;
}

// The bytes from BASE to the end of the ordinary slot or defined object that
// holds it, or zero. A read of them that assumes ALIGNMENT cannot fault, even
// where the source stops before it.
std::uint64_t readable_extent(const ManagedFunction& function, const hir::Module& module,
                              const TargetInfo& target, ValueId base, std::uint64_t alignment) {
    MemoryAccess access;
    access.address = AccessAnalysis(function, module, target).decompose(base);
    const auto& address = access.address;
    if (!faultless_access(function, module, target, access, alignment)) return 0;
    hir::TypeId type;
    if (address.base == MemoryAddress::Base::Slot) {
        const auto& slot = function.slots[address.id];
        if (slot.physical_location || slot.result || slot.is_volatile) return 0;
        type = slot.type;
    } else {
        const auto& object = module.object(hir::ObjectId{address.id});
        if (object.provides_storage) return 0;
        type = object.type;
    }
    // A wider read must not reach a qualified subobject hidden in
    // a record or a different address space.
    const auto storage = type;
    while (true) {
        const auto& t = module.type(type);
        if (t.is_atomic || t.is_volatile || t.kind == hir::Type::Kind::Record) return 0;
        if (t.kind != hir::Type::Kind::Array) break;
        type = *t.element;
    }
    return *hir::layout_size(module, storage, target) - static_cast<std::uint64_t>(address.offset);
}

bool faultless_indexed_load(const ManagedFunction& function, const hir::Module& hir_module,
                            const TargetInfo& target, const MemoryAccess& access,
                            std::uint64_t required_alignment) {
    const auto& address = access.address;
    if (!address.index || address.offset < 0 || address.scale == 0 || !access.point ||
        address.base == Address::Base::Value) return false;
    const auto& load = function.values[access.point->value];
    if (load.kind != ValueKind::PointerLoad && load.kind != ValueKind::IndexedLoad) return false;
    const auto& pointer = hir_module.type(function.values[load.operands[0].value].type);
    if (!pointer.pointee || pointer.address_space != 0) return false;
    const auto alignment = hir::layout_alignment(hir_module, *pointer.pointee, target);
    const auto offset = static_cast<std::uint64_t>(address.offset);
    if (!alignment || offset % *alignment != 0 || address.scale % *alignment != 0 ||
        offset % required_alignment != 0 || address.scale % required_alignment != 0) return false;

    hir::TypeId storage_type;
    unsigned minimum_alignment;
    if (address.base == Address::Base::Slot) {
        const auto& slot = function.slots[address.id];
        if (slot.physical_location || slot.result || slot.rounded_alignment) return false;
        storage_type = slot.type;
        minimum_alignment = slot.minimum_alignment;
    } else {
        const auto& object = hir_module.object(hir::ObjectId{address.id});
        if (!object.definition || object.weak || object.provides_storage) return false;
        storage_type = object.type;
        minimum_alignment = object.minimum_alignment;
    }
    const auto base_alignment = hir::layout_alignment(hir_module, storage_type, target);
    if (!base_alignment) return false;
    const auto aligned = std::max<std::uint64_t>(*base_alignment, minimum_alignment);
    if (aligned < *alignment || aligned % required_alignment != 0) return false;
    const auto max_index = nonnegative_index_max(function, hir_module, target, *address.index);
    const auto size = hir::layout_size(hir_module, storage_type, target);
    if (!max_index || !size || *size == 0 || offset > *size || access.size > *size - offset)
        return false;
    const auto limit = (std::uint64_t{1} << (hir_module.address_bits - 1U)) - 1;
    const auto available = std::min(*size - 1, limit);
    return offset <= available && access.size != 0 && access.size - 1 <= available - offset &&
           *max_index <= (available - offset - (access.size - 1)) / address.scale;
}

std::optional<LoadPlacement> loop_load_placement(
    const ManagedFunction& function, const hir::Module& hir_module,
    const TargetInfo& target, const floating::Environment& environment,
    const CanonicalLoop& loop, const DominatorTree& dominators,
    const AccessAnalysis& analysis, BlockId block, std::size_t position,
    const MemoryAccess& access) {
    const auto& load = function.values[function.blocks[block.value].values[position].value];
    if (faultless_access(function, hir_module, target, access,
                         assumed_alignment(function, hir_module, target, load))) {
        return LoadPlacement::Preheader;
    }
    return first_pass_placement(function, hir_module, environment, loop, dominators, analysis, block, position);
}

std::optional<LoadPlacement> first_pass_placement(
    const ManagedFunction& function, const hir::Module& hir_module,
    const floating::Environment& environment, const CanonicalLoop& loop, const DominatorTree& dominators,
    const AccessAnalysis& analysis, BlockId block, std::size_t position) {
    // An operation that may fault runs in every first pass: every latch and
    // exit lies after it, except the header's exit when the first test
    // passes, and no inner loop lies before it.
    const auto header = loop.header;
    bool entered = false;
    for (const auto member : loop.blocks) {
        const BlockId at{member};
        const auto& successors = function.blocks[member].terminator.successors;
        const bool latch = std::find(successors.begin(), successors.end(), header) !=
                           successors.end();
        const bool exits = std::any_of(successors.begin(), successors.end(), [&](BlockId next) {
            return !loop.blocks.contains(next.value);
        });
        if ((!latch && !exits) || dominators.dominates(block, at)) continue;
        if (latch || at != header) return std::nullopt;
        entered = true;
    }
    // Whether a block heads a loop: an edge into it leaves a block it
    // dominates.
    const auto loop_header = [&](BlockId at) {
        const auto& predecessors = function.blocks[at.value].predecessors;
        return std::any_of(predecessors.begin(), predecessors.end(), [&](BlockId from) {
            return dominators.dominates(at, from);
        });
    };
    // The blocks of the first pass before it, and its own values before it,
    // raise no trap and call nothing that may not return.
    std::vector<BlockId> before;
    std::vector<bool> seen(function.blocks.size());
    std::vector<BlockId> pending{block};
    seen[block.value] = true;
    while (!pending.empty()) {
        const auto at = pending.back();
        pending.pop_back();
        if (at == header) continue;
        for (const auto from : function.blocks[at.value].predecessors) {
            if (!loop.blocks.contains(from.value) || seen[from.value]) continue;
            seen[from.value] = true;
            before.push_back(from);
            pending.push_back(from);
        }
    }
    const auto traps = [&](ValueId id) {
        const auto& value = function.values[id.value];
        if (traps_in_place(value, function, hir_module, environment)) return true;
        if ((!value.effect_input && !value.effect_output) || value.undefines_memory) return false;
        if ((value.kind == ValueKind::LifetimeStart ||
             value.kind == ValueKind::LifetimeEnd) && value.slot) {
            return false;
        }
        return !(load_kind(value.kind) || store_kind(value.kind)) || !analysis.access(value);
    };
    const auto& own = function.blocks[block.value].values;
    if ((block != header && loop_header(block)) ||
        std::any_of(before.begin(), before.end(), [&](BlockId at) {
            const auto& values = function.blocks[at.value].values;
            return (at != header && loop_header(at)) ||
                   std::any_of(values.begin(), values.end(), traps);
        }) ||
        std::any_of(own.begin(), own.begin() + static_cast<std::ptrdiff_t>(position), traps)) {
        return std::nullopt;
    }
    return entered ? LoadPlacement::Entered : LoadPlacement::Preheader;
}

std::optional<ValueId> form_address_again(ManagedFunction& function, ValueId address,
                                          BlockId block, std::size_t position,
                                          const std::function<bool(ValueId)>& reaches) {
    // Operands before the values that read them.
    std::vector<ValueId> formation;
    for (std::vector<std::pair<ValueId, bool>> pending{{address, false}}; !pending.empty();) {
        const auto [at, ready] = pending.back();
        pending.pop_back();
        if (reaches(at) || std::find(formation.begin(), formation.end(), at) != formation.end())
            continue;
        const auto& step = function.values[at.value];
        if (step.rare->patch_sink) return std::nullopt;
        if (ready || step.kind == ValueKind::ConstantInteger ||
            step.kind == ValueKind::SlotAddress || step.kind == ValueKind::GlobalAddress) {
            formation.push_back(at);
            continue;
        }
        if ((step.kind != ValueKind::Cast || step.cast != CastOperation::Reinterpret) &&
            (step.kind != ValueKind::IndexedAddress || step.operands.size() != 2 ||
             function.values[step.operands[1].value].kind != ValueKind::ConstantInteger)) {
            return std::nullopt;
        }
        pending.push_back({at, true});
        for (const auto operand : step.operands) pending.push_back({operand, false});
    }
    ValueReplacements formed;
    for (const auto step : formation) {
        auto again = function.values[step.value];
        formed.rewrite(again);
        // One that the block already forms before the position serves.
        auto& values = function.blocks[block.value].values;
        const auto same = std::find_if(
            values.begin(), values.begin() + static_cast<std::ptrdiff_t>(position),
            [&](ValueId id) {
                const auto& other = function.values[id.value];
                return other.kind == again.kind && other.type == again.type &&
                       other.slot == again.slot && other.cast == again.cast &&
                       other.object == again.object && !other.rare->patch_sink &&
                       other.integer == again.integer &&
                       other.integer_high == again.integer_high &&
                       other.operands == again.operands;
            });
        if (same != values.begin() + static_cast<std::ptrdiff_t>(position)) {
            formed.add(step, *same);
            continue;
        }
        again.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
        formed.add(step, again.id);
        again.location.moved = true;
        values.insert(values.begin() + static_cast<std::ptrdiff_t>(position++), again.id);
        function.values.push_back(std::move(again));
    }
    return formed.resolve(address);
}

namespace {

// Makes what follows effect `from` in `block`'s chain follow `to`.
void reroute_effect(ManagedFunction& function, BlockId block, EffectId from, EffectId to) {
    auto& owner = function.blocks[block.value];
    for (const auto id : owner.values) {
        auto& next = function.values[id.value];
        if (next.effect_input == from) {
            next.effect_input = to;
            function.effects[next.effect_output->value].input = to;
            return;
        }
    }
    owner.terminator.effect = to;
    for (const auto successor : owner.terminator.successors) {
        auto& entry = function.effects[function.blocks[successor.value].effect.value];
        for (auto& incoming : entry.incoming) {
            if (incoming.predecessor == block) incoming.effect = to;
        }
    }
}

} // namespace

void take_from_block(ManagedFunction& function, ValueId id, BlockId block) {
    const auto& value = function.values[id.value];
    if (value.effect_input && value.effect_output)
        reroute_effect(function, block, *value.effect_output, *value.effect_input);
    auto& values = function.blocks[block.value].values;
    values.erase(std::find(values.begin(), values.end(), id));
}

void move_to_block_start(ManagedFunction& function, ValueId id, BlockId from, BlockId to) {
    take_from_block(function, id, from);
    auto& value = function.values[id.value];
    if (value.effect_input && value.effect_output) {
        const auto output = *value.effect_output;
        const auto entry = function.blocks[to.value].effect;
        reroute_effect(function, to, entry, output);
        value.effect_input = entry;
        function.effects[output.value].input = entry;
    }
    auto& into = function.blocks[to.value].values;
    into.insert(std::find_if(into.begin(), into.end(),
                             [&](ValueId other) {
                                 return function.values[other.value].kind != ValueKind::Phi;
                             }),
                id);
}

bool sink_code(ManagedFunction& function, const hir::Module& hir_module,
               const TargetInfo& target, const floating::Environment& environment,
               const GroupEffects* effects) {
    const auto count = function.blocks.size();
    const DominatorTree dominators(function);
    // A cycle without a header that dominates it escapes the loop forest:
    // such a function keeps its code.
    if (!reducible_control_flow(function, dominators)) return false;
    const LoopForest forest(function, dominators);
    const UseLists uses(function);
    const AccessAnalysis analysis(function, hir_module, target, effects);
    std::vector<bool> labeled(count);
    for (const auto& label : function.labels) labeled[label.block.value] = true;
    std::vector<std::optional<BlockId>> block_of(function.values.size());
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) block_of[id.value] = block.id;
    }
    // The dominator tree's depths, and its blocks, children first.
    std::vector<unsigned> depth(count);
    std::vector<BlockId> order;
    for (std::vector<std::pair<BlockId, bool>> pending{{function.entry, false}};
         !pending.empty();) {
        const auto [block, done] = pending.back();
        pending.pop_back();
        if (done) {
            order.push_back(block);
            continue;
        }
        pending.push_back({block, true});
        for (const auto child : dominators.children(block)) {
            depth[child.value] = depth[block.value] + 1;
            pending.push_back({child, false});
        }
    }
    const auto common = [&](BlockId left, BlockId right) {
        while (left != right) {
            auto& deeper = depth[left.value] >= depth[right.value] ? left : right;
            deeper = *dominators.immediate_dominator(deeper);
        }
        return left;
    };
    // Whether `block` lies on a cycle that avoids `from`, which dominates it:
    // in a loop without `from`.
    const auto repeats = [&](BlockId from, BlockId block) {
        const auto loop = forest.innermost_loop(block);
        return loop && !forest.loops()[*loop].blocks.contains(from.value);
    };
    // An empty block that branches back to a block that dominates it: code
    // there would cost a jump in each pass of its loop.
    const auto empty_latch = [&](BlockId id) {
        const auto& block = function.blocks[id.value];
        return block.terminator.kind == TerminatorKind::Branch &&
               block.terminator.successors.size() == 1 &&
               dominators.dominates(block.terminator.successors.front(), id) &&
               std::all_of(block.values.begin(), block.values.end(), [&](ValueId value) {
                   return function.values[value.value].kind == ValueKind::Phi;
               });
    };
    // Whether `block` runs whenever `from`, which dominates it, does: every
    // path from `from` reaches it before it returns, comes back to `from`, or
    // leaves the blocks `from` dominates. Paths that end in a trap or an
    // unreachable block do not count, nor, when one loop holds both blocks,
    // paths that leave it, which they do at most once per entry.
    std::vector<unsigned> visited(count);
    unsigned visit = 0;
    std::unordered_map<std::uint64_t, bool> covered;
    const auto covers = [&](BlockId from, BlockId block) {
        const auto [found, added] =
            covered.try_emplace((std::uint64_t{from.value} << 32U) | block.value, true);
        if (!added) return found->second;
        const auto innermost = forest.innermost_loop(from);
        const auto* loop = innermost ? &forest.loops()[*innermost].blocks : nullptr;
        if (loop && !loop->contains(block.value)) loop = nullptr;
        ++visit;
        for (std::vector<BlockId> pending{from}; found->second && !pending.empty();) {
            const auto& at = function.blocks[pending.back().value];
            pending.pop_back();
            if (at.terminator.kind == TerminatorKind::Return && !loop) found->second = false;
            for (const auto successor : at.terminator.successors) {
                if (successor == block || visited[successor.value] == visit) continue;
                visited[successor.value] = visit;
                if (loop && !loop->contains(successor.value)) continue;
                if (successor == from || !dominators.dominates(from, successor)) {
                    found->second = false;
                } else {
                    pending.push_back(successor);
                }
            }
        }
        return found->second;
    };
    // Whether an effect may write a byte of `access`.
    const auto writes = [&](const ManagedValue& value, const MemoryAccess& access) {
        if (load_kind(value.kind)) return !analysis.access(value).has_value();
        if (store_kind(value.kind)) {
            const auto written = analysis.access(value);
            return !written || analysis.may_alias(*written, access);
        }
        if ((value.kind == ValueKind::LifetimeStart || value.kind == ValueKind::LifetimeEnd) &&
            value.slot) {
            return analysis.may_touch(*value.slot, access);
        }
        if (value.kind == ValueKind::Call) return analysis.call_may_write(value, access);
        if (const auto form = analysis.form_memory(value))
            return form->store && analysis.may_alias(*form->access, access);
        // Atomics, volatile accesses, other machine instructions, and the
        // other effects may write anything.
        return true;
    };
    EffectWalk walk(function);
    const auto unchanged = [&](const ManagedValue& load, const MemoryAccess& access,
                               BlockId block) {
        return walk.unchanged(*load.effect_output, function.blocks[block.value].effect,
            [&](const ManagedValue& op) { return writes(op, access); });
    };
    const auto movable = [&](const ManagedValue& value) {
        const auto kind = hir_module.type(value.type).kind;
        if (kind == hir::Type::Kind::Record || kind == hir::Type::Kind::Array) return false;
        switch (value.kind) {
        case ValueKind::ConstantInteger:
        case ValueKind::ConstantFloating:
        case ValueKind::LabelAddress:
        case ValueKind::FunctionAddress:
        case ValueKind::SlotAddress:
        case ValueKind::GlobalAddress:
        case ValueKind::IndexedAddress:
        case ValueKind::Unary:
        case ValueKind::Binary:
        case ValueKind::Cast:
        case ValueKind::Select:
        case ValueKind::Splat:
        case ValueKind::ExtractElement:
        case ValueKind::InsertElement:
        case ValueKind::Intrinsic:
        case ValueKind::MachineInstruction:
            return !value.effect_input && !value.effect_output &&
                   !traps_in_place(value, function, hir_module, environment);
        default:
            return load_kind(value.kind) && !value.partial_update_read && !value.copy_out_read;
        }
    };
    std::vector<bool> moved(function.values.size());
    std::vector<std::vector<ValueId>> original;
    if (!function.debug_bindings.empty())
        for (const auto& block : function.blocks) original.push_back(block.values);
    bool changed = false;
    for (const auto from : order) {
        if (dominators.children(from).empty()) continue;
        auto& values = function.blocks[from.value].values;
        for (auto index = values.size(); index-- > 0;) {
            const auto id = values[index];
            auto& value = function.values[id.value];
            if (value.kind == ValueKind::Phi) break;
            if (!movable(value)) continue;
            const auto access = load_kind(value.kind) ? analysis.access(value) : std::nullopt;
            if (load_kind(value.kind) && !access) continue;
            // The nearest block that dominates every use; a phi uses its
            // operand at the end of the predecessor.
            std::optional<BlockId> late;
            for (const auto& use : uses.uses(id)) {
                const auto at = use.kind == UseKind::Operand || use.kind == UseKind::CallArgument
                                    ? *block_of[use.user->value]
                                    : use.block;
                if (!dominators.reachable(at)) late = from;
                else late = late ? common(*late, at) : at;
                if (*late == from) break;
            }
            if (!late || *late == from) continue;
            // The deepest block on the way up that runs no more often than
            // `from` and, for a load, reads what `from` read.
            std::optional<BlockId> deepest;
            for (auto at = *late; at != from; at = *dominators.immediate_dominator(at)) {
                if (!repeats(from, at) && !labeled[at.value] && !empty_latch(at) &&
                    (!access || unchanged(value, *access, at))) {
                    deepest = at;
                    break;
                }
            }
            if (!deepest || covers(from, *deepest)) continue;
            // A value that reads at most one operand other than constants
            // keeps no more values live there than here; one that reads more
            // takes the highest block above that runs whenever the deepest
            // does, which keeps its operands live the shortest (GCC's choice).
            auto best = *deepest;
            const auto variable = std::count_if(
                value.operands.begin(), value.operands.end(), [&](ValueId operand) {
                    const auto kind = function.values[operand.value].kind;
                    return kind != ValueKind::ConstantInteger &&
                           kind != ValueKind::ConstantFloating;
                });
            for (auto at = *dominators.immediate_dominator(best); variable > 1 && at != from;
                 at = *dominators.immediate_dominator(at)) {
                if (repeats(from, at)) continue;
                if (!covers(at, *deepest)) break;
                if (!labeled[at.value] && !empty_latch(at)) best = at;
            }
            move_to_block_start(function, id, from, best);
            function.values[id.value].location.moved = true;
            block_of[id.value] = best;
            moved[id.value] = true;
            changed = true;
        }
    }
    // The place of each binding in its block.
    std::vector<std::size_t> positions(function.values.size()), places;
    for (const auto& values : original)
        for (std::size_t index = 0; index < values.size(); ++index) positions[values[index].value] = index + 1;
    for (const auto& binding : function.debug_bindings)
        places.push_back(binding.after.empty() ? 0 : positions[binding.after.front().value]);
    // A binding stays behind the nearest value before it that did not move.
    for (auto& binding : function.debug_bindings) {
        if (binding.after.empty() || !moved[binding.after.front().value]) continue;
        const auto& values = original[binding.block.value];
        auto at = std::ranges::find(values, binding.after.front());
        if (at == values.end()) continue;
        while (at != values.begin() && moved[at->value]) --at;
        binding.after.clear();
        binding.before.clear();
        if (!moved[at->value]) binding.after.push_back(*at);
    }
    // A variable bound to a moved value keeps it where the value now runs
    // first: in a block it dominates, or in its block after the values that
    // stayed there, which follow every moved one. Otherwise the binding
    // follows the value, unless the variable may change on the way.
    std::vector<std::vector<std::size_t>> bindings(function.debug_variables.size());
    for (std::size_t index = 0; index < function.debug_bindings.size(); ++index)
        bindings[function.debug_bindings[index].variable.value].push_back(index);
    const auto before = function.debug_bindings;
    for (std::size_t index = 0; index < before.size(); ++index) {
        const auto& binding = before[index];
        if (!binding.value || !moved[binding.value->value]) continue;
        const auto at = *block_of[binding.value->value];
        if (at == binding.block ? !binding.after.empty() &&
                                      function.values[binding.after.front().value].kind != ValueKind::Phi
                                : dominators.dominates(at, binding.block)) continue;
        const bool follows = dominators.dominates(binding.block, at) && std::ranges::all_of(
            bindings[binding.variable.value], [&](std::size_t other) {
                const auto block = before[other].block;
                if (before[other].value == binding.value) return true;
                if (block == binding.block) return std::pair{places[other], other} < std::pair{places[index], index};
                return at == binding.block || dominators.dominates(block, binding.block) ||
                       (block != at && dominators.dominates(at, block));
            });
        // Sinking the computation leaves an interval where neither
        // value is available. End the old assignment at its original
        // position even when the new one can follow the definition.
        function.debug_bindings[index].value.reset();
        if (follows)
            function.debug_bindings.push_back({binding.variable, binding.value, at, {*binding.value}, {}});
    }
    return changed;
}

ConstantObjects::ConstantObjects(const hir::Module& hir_module,
                                 const data::Module& data_module,
                                 const CompilerOptions& options)
    : byte_order_(data_module.byte_order) {
    const auto qualified = [&](auto&& self, hir::TypeId id) -> bool {
        const auto& type = hir_module.type(id);
        return type.is_volatile || type.is_atomic ||
               (type.kind == hir::Type::Kind::Array && type.element &&
                self(self, *type.element));
    };
    for (const auto& object : data_module.objects) {
        const auto& entity = hir_module.object(object.source);
        // A definition that the link or loader can replace stays opaque: a
        // weak or preemptible one, and an alias.
        const bool preemptible =
            entity.linkage == Linkage::Global &&
            entity.visibility == hir::SymbolVisibility::Default &&
            options.position_independent && !options.pie &&
            options.semantic_interposition;
        if ((!object.read_only && !object.invariant) || !entity.definition || entity.weak ||
            entity.alias_target || entity.weakref_target ||
            entity.fixed_address || entity.is_thread_local || preemptible ||
            qualified(qualified, entity.type)) {
            continue;
        }
        Image image;
        image.bytes.assign(object.size, 0);
        switch (object.initializer) {
        case data::InitializerKind::Zero: break;
        case data::InitializerKind::Integer:
        case data::InitializerKind::Floating: {
            const auto& type = hir_module.type(entity.type);
            const auto bytes = std::min<std::size_t>(
                object.size, type.kind == hir::Type::Kind::Builtin &&
                                     type.builtin == BuiltinType::F80
                                 ? 10U : object.size);
            for (std::size_t index = 0; index < bytes && index < 16; ++index) {
                const auto shift = static_cast<unsigned>(
                    8 * (byte_order_ == ByteOrder::Little ? index
                                                          : bytes - 1U - index));
                image.bytes[index] = static_cast<unsigned char>(
                    (shift < 64 ? object.bits.low >> shift
                                : object.bits.high >> (shift - 64U)) & 0xffU);
            }
            break;
        }
        case data::InitializerKind::Address:
            if (!object.address) continue;
            image.relocations.push_back({0, object.size, *object.address});
            break;
        case data::InitializerKind::Bytes:
        case data::InitializerKind::Aggregate:
            image.bytes = object.bytes;
            image.relocations = object.relocations;
            break;
        default: continue;
        }
        // -fzero-init-in-data keeps all-zero objects patchable in the image.
        if (options.zero_init_in_data && image.relocations.empty() &&
            std::all_of(image.bytes.begin(), image.bytes.end(),
                        [](unsigned char byte) { return byte == 0; })) {
            continue;
        }
        images_.emplace(object.source.value, std::move(image));
    }
}

std::optional<UInt128> ConstantObjects::read(hir::ObjectId object,
                                             std::int64_t offset,
                                             unsigned bytes) const {
    const auto found = images_.find(object.value);
    if (found == images_.end() || offset < 0 || bytes == 0 || bytes > 16) {
        return std::nullopt;
    }
    const auto& image = found->second;
    const auto begin = static_cast<std::uint64_t>(offset);
    if (begin > image.bytes.size() || bytes > image.bytes.size() - begin ||
        std::any_of(image.relocations.begin(), image.relocations.end(),
                    [&](const data::Relocation& relocation) {
                        return relocation.offset < begin + bytes &&
                               begin < relocation.offset + relocation.size;
                    })) {
        return std::nullopt;
    }
    UInt128 result;
    for (unsigned index = 0; index < bytes; ++index) {
        const auto byte = image.bytes[begin + (byte_order_ == ByteOrder::Little
                                                   ? index
                                                   : bytes - 1U - index)];
        const auto shift = 8 * index;
        if (shift < 64) result.low |= std::uint64_t{byte} << shift;
        else result.high |= std::uint64_t{byte} << (shift - 64U);
    }
    return result;
}

std::optional<hir::FunctionId> ConstantObjects::read_function(
    hir::ObjectId object, std::int64_t offset, std::uint64_t bytes) const {
    const auto found = images_.find(object.value);
    if (found == images_.end() || offset < 0) return std::nullopt;
    for (const auto& relocation : found->second.relocations) {
        if (relocation.offset != static_cast<std::uint64_t>(offset) || relocation.size != bytes) continue;
        const auto& address = relocation.address;
        return address.kind == data::AddressKind::Function && !address.addend ? address.function : std::nullopt;
    }
    return std::nullopt;
}

std::optional<UInt128> ConstantObjects::read_scalar(
    const hir::Module& hir_module, hir::TypeId type_id, hir::ObjectId object,
    std::int64_t offset, std::uint64_t size) const {
    const auto& type = hir_module.type(type_id);
    const bool builtin = type.kind == hir::Type::Kind::Builtin;
    if (type.kind != hir::Type::Kind::Pointer &&
        (!builtin || type.builtin == BuiltinType::Void ||
         type.builtin == BuiltinType::Label)) {
        return std::nullopt;
    }
    auto bits = read(object, offset,
                     builtin && type.builtin == BuiltinType::F80
                         ? 10U
                         : static_cast<unsigned>(size));
    if (bits && builtin && type.builtin == BuiltinType::Bool && bits->low > 1) {
        bits.reset();
    }
    return bits;
}

bool fold_constant_object_reads(ManagedFunction& function,
                                const hir::Module& hir_module,
                                const ConstantObjects& objects,
                                const TargetInfo& target,
                                std::span<const std::optional<hir::ObjectId>> arguments,
                                std::unordered_set<std::uint32_t>* folded_blocks) {
    const AccessAnalysis analysis(function, hir_module, target);
    ValueReplacements replacements;
    std::unordered_set<std::uint32_t> removed;
    for (auto& block : function.blocks) {
        std::vector<ValueId> rewritten;
        rewritten.reserve(block.values.size());
        for (const auto id : block.values) {
            const auto& load = function.values[id.value];
            const auto access =
                load_kind(load.kind) ? analysis.access(load) : std::nullopt;
            const auto& type = hir_module.type(load.type);
            const bool floating = type.kind == hir::Type::Kind::Builtin &&
                                  type.builtin >= BuiltinType::F32 &&
                                  type.builtin <= BuiltinType::Fptr;
            std::optional<UInt128> bits;
            std::optional<hir::FunctionId> callee;
            if (access && !access->address.index) {
                const auto& address = access->address;
                std::optional<hir::ObjectId> object;
                if (address.base == Address::Base::Object) {
                    object = hir::ObjectId{address.id};
                } else if (address.base == Address::Base::Value && !arguments.empty()) {
                    const auto& base = function.values[address.id];
                    if (base.kind == ValueKind::Parameter && base.parameter_index < arguments.size())
                        object = arguments[base.parameter_index];
                }
                if (object) {
                    bits = objects.read_scalar(hir_module, load.type, *object, address.offset, access->size);
                    if (type.kind == hir::Type::Kind::Pointer && type.pointee)
                        callee = objects.read_function(*object, address.offset, access->size);
                    if (callee && !hir::callable_as(hir_module, *callee, *type.pointee)) callee.reset();
                }
            }
            if (bits || callee) {
                if (folded_blocks) folded_blocks->insert(block.id.value);
                ManagedValue constant;
                constant.id = ValueId{
                    static_cast<std::uint32_t>(function.values.size())};
                constant.location = load.location;
                constant.inline_site = load.inline_site;
                constant.type = load.type;
                constant.kind = callee ? ValueKind::FunctionAddress
                    : floating ? ValueKind::ConstantFloating : ValueKind::ConstantInteger;
                constant.callee = callee;
                if (bits) {
                    constant.integer = bits->low;
                    constant.integer_high = bits->high;
                }
                rewritten.push_back(constant.id);
                replacements.add(id, constant.id);
                removed.insert(id.value);
                function.values.push_back(std::move(constant));
            }
            rewritten.push_back(id);
        }
        block.values = std::move(rewritten);
    }
    if (removed.empty()) return false;
    replacements.apply(function);
    remove_effectful_values(function, removed);
    return true;
}

std::unordered_set<std::string_view> alias_targets(const hir::Module& hir_module) {
    std::unordered_set<std::string_view> targets;
    for (const auto& function : hir_module.functions) {
        if (function.alias_target) targets.insert(*function.alias_target);
        if (function.weakref_target) targets.insert(*function.weakref_target);
    }
    for (const auto& object : hir_module.objects) {
        if (object.alias_target) targets.insert(*object.alias_target);
        if (object.weakref_target) targets.insert(*object.weakref_target);
    }
    return targets;
}

bool private_direct_entry(const hir::Function& callee, const std::unordered_set<std::string_view>& aliases) {
    return callee.abi_contract == hir::AbiContract::Dynamic && !callee.address_taken &&
           callee.linkage != Linkage::Global && !callee.used && !callee.retain && !callee.weak &&
           !callee.alias_target && !callee.weakref_target && callee.labels.empty() &&
           !callee.section && !callee.fixed_address && !callee.variadic && !aliases.contains(callee.link_symbol);
}

// The addresses common to all incoming calls of a private function. A
// missing argument, a different address, or an external entry loses the fact.
void fold_private_object_reads(ManagedModule& module, const hir::Module& hir_module,
                               const ConstantObjects& objects, const TargetInfo& target) {
    const auto aliases = alias_targets(hir_module);
    using Arguments = std::vector<std::optional<hir::ObjectId>>;
    std::unordered_map<std::uint32_t, Arguments> incoming;
    for (const auto& caller : module.functions) {
        for (const auto& block : caller.blocks) {
            for (const auto id : block.values) {
                const auto& call = caller.values[id.value];
                if (call.kind != ValueKind::Call || !call.callee) continue;
                const auto& callee = hir_module.function(*call.callee);
                if (!private_direct_entry(callee, aliases)) continue;
                const auto [entry, first] = incoming.try_emplace(callee.id.value, callee.parameters.size());
                for (std::size_t i = 0; i < callee.parameters.size(); ++i) {
                    auto& common = entry->second[i];
                    if (!first && !common) continue;
                    std::optional<hir::ObjectId> object;
                    if (callee.parameters[i].mode == ParameterMode::In && i < call.call_arguments.size() &&
                        call.call_arguments[i].value) {
                        const auto& value = caller.values[call.call_arguments[i].value->value];
                        if (value.kind == ValueKind::GlobalAddress) object = value.object;
                    }
                    if (first) common = object;
                    else if (common != object) common.reset();
                }
            }
        }
    }
    for (auto& function : module.functions) {
        const auto args = incoming.find(function.source.value);
        if (args != incoming.end() && std::ranges::any_of(args->second,
                [](const auto& object) { return object.has_value(); }))
            (void)fold_constant_object_reads(function, hir_module, objects, target, args->second);
    }
}

namespace {

// Whether some bytes of an object of this type are volatile.
bool volatile_storage(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.is_volatile) return true;
    if (type.kind == hir::Type::Kind::Array && type.element) {
        return volatile_storage(module, *type.element);
    }
    if (type.kind == hir::Type::Kind::Record && type.record) {
        const auto& members = module.record(*type.record).members;
        return std::any_of(members.begin(), members.end(),
                           [&](const hir::RecordMember& member) {
                               return volatile_storage(module, member.type);
                           });
    }
    return false;
}

bool derives_object_address(const hir::Module& module, const ManagedValue& user,
                            const ValueUse& use) {
    return (user.kind == ValueKind::IndexedAddress && use.index == 0) ||
           (user.kind == ValueKind::Cast && user.cast == CastOperation::Reinterpret &&
            pointer_type(module, user.type));
}

// Collects an object's `address`, the addresses derived from it, and the
// stores through them, when every use is the address of such a store.
bool only_stored_to(const ManagedFunction& function, const hir::Module& module,
                    const UseLists& uses, ValueId address,
                    std::vector<ValueId>& values) {
    std::vector<ValueId> pending{address};
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        values.push_back(id);
        for (const auto& use : uses.uses(id)) {
            if (use.kind != UseKind::Operand || !use.user) return false;
            const auto& user = function.values[use.user->value];
            if (user.kind == ValueKind::PointerStore && use.index == 0 &&
                !user.is_volatile_access) {
                values.push_back(*use.user);
            } else if (derives_object_address(module, user, use)) {
                pending.push_back(*use.user);
            } else {
                return false;
            }
        }
    }
    return true;
}

// Whether something besides the group's bodies and initializers may reach
// the object: another file, a section, or an alias.
bool reached_from_outside(const data::Object& object, const hir::Object& entity,
                          const std::unordered_set<std::string_view>& aliases) {
    return !entity.definition || entity.linkage == Linkage::Global || entity.weak || entity.section ||
           entity.alias_target || entity.weakref_target || entity.fixed_address || object.used ||
           object.retain || aliases.contains(entity.link_symbol);
}

} // namespace

void find_managed_objects(const ManagedModule& module, hir::Module& hir,
                          const data::Module& data) {
    const auto aliases = alias_targets(hir);
    for (const auto& object : data.objects) {
        auto& entity = hir.objects[object.source.value];
        entity.managed_only = !reached_from_outside(object, entity, aliases);
    }
    const auto names = [&](hir::ObjectId id) { hir.objects[id.value].managed_only = false; };
    for (const auto id : module.object_definitions) names({id});
    for (const auto& object : data.objects) {
        if (object.address && object.address->object) names(*object.address->object);
        for (const auto& relocation : object.relocations)
            if (relocation.address.object) names(*relocation.address.object);
    }
}

// Follow pointer values backwards from operations that can write through or
// publish them. A private call connects actuals to formals and returns to
// results. A named pointer cell connects every store to every load.
void find_invariant_objects(const ManagedModule& module, const hir::Module& hir,
                            data::Module& data) {
    using Node = std::size_t;
    constexpr Node exposed = 0;
    const auto aliases = alias_targets(hir);
    if (std::ranges::all_of(data.objects, [&](const data::Object& object) {
            return object.read_only || reached_from_outside(object, hir.object(object.source), aliases);
        })) return;
    const auto address = [](hir::ObjectId id) -> Node { return 1 + id.value; };
    const auto contents = [&](hir::ObjectId id) { return hir.objects.size() + address(id); };
    Node next = 1 + 2 * hir.objects.size();
    struct FunctionNodes {
        const ManagedFunction* body{};
        Node values{}, slots{}, result{};
    };
    std::vector<FunctionNodes> nodes(hir.functions.size());
    for (const auto& function : module.functions) {
        auto& frame = nodes[function.source.value];
        frame.body = &function;
        frame.values = next;
        next += function.values.size();
        frame.slots = next;
        next += function.slots.size();
        frame.result = next++;
    }
    // A node depends on the pointer values that could reach it. Walk these
    // edges from possible writes/escapes and from calls, returns and stores.
    std::vector<std::vector<Node>> sources(next);
    const auto observe = [&](Node node) { sources[exposed].push_back(node); };
    const auto take_address = [&](hir::ObjectId id, Node use) {
        sources[use].push_back(address(id));
    };
    for (const auto& object : data.objects) {
        const auto& entity = hir.object(object.source);
        if (reached_from_outside(object, entity, aliases) || entity.provides_storage ||
            volatile_storage(hir, entity.type)) {
            observe(contents(object.source));
            observe(address(object.source));
        }
        const auto relocation = [&](const data::AddressConstant& value) {
            if (value.object) {
                take_address(*value.object, contents(object.source));
                observe(contents(*value.object));
            }
        };
        if (object.address) relocation(*object.address);
        for (const auto& entry : object.relocations) relocation(entry.address);
    }
    const auto observe_storage = [&](hir::ObjectId id) {
        observe(contents(id));
        observe(address(id));
    };
    for (const auto id : module.object_definitions) observe_storage({id});
    const auto private_body = [&](hir::FunctionId id) {
        const auto& entity = hir.function(id);
        return nodes[id.value].body && private_direct_entry(entity, aliases);
    };
    for (const auto& function : module.functions) {
        const auto& frame = nodes[function.source.value];
        for (const auto& slot : function.slots)
            if (slot.live_on_return || slot.physical_location || slot.is_volatile) observe(frame.slots + slot.id.value);
        // An access through the address of a named cell is still a use of
        // that cell. If its address travels further, expose its contents.
        std::vector<std::optional<Node>> cells(function.values.size());
        for (const auto& value : function.values) {
            auto& cell = cells[value.id.value];
            if (value.kind == ValueKind::GlobalAddress) cell = contents(*value.object);
            else if (value.kind == ValueKind::SlotAddress) cell = frame.slots + value.slot->value;
            else if ((value.kind == ValueKind::IndexedAddress ||
                      (value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret &&
                       pointer_type(hir, value.type))) && !value.operands.empty())
                cell = cells[value.operands.front().value];
        }
        const UseLists uses(function);
        for (const auto& value : function.values) {
            const auto node = frame.values + value.id.value;
            if (value.rare->patch_sink) observe_storage(value.rare->patch_sink->object);
            if (value.rare->patch_initial_address && value.rare->patch_initial_address->object)
                observe_storage(*value.rare->patch_initial_address->object);
            if (value.kind == ValueKind::GlobalStore) observe(address(*value.object));
            if (value.kind == ValueKind::Call) {
                for (const auto& arg : value.call_arguments)
                    if (arg.cell) observe(frame.slots + arg.cell->value);
            }
            if (!pointer_type(hir, value.type)) {
                // A whole-record load can carry an address in its bytes.
                if (value.kind == ValueKind::GlobalLoad) observe(contents(*value.object));
                if (value.kind == ValueKind::Load) observe(frame.slots + value.slot->value);
                continue;
            }
            if (value.kind == ValueKind::GlobalAddress) take_address(*value.object, node);
            if (value.kind == ValueKind::GlobalLoad) sources[node].push_back(contents(*value.object));
            if (value.kind == ValueKind::Load) sources[node].push_back(frame.slots + value.slot->value);
            if (value.kind == ValueKind::Call && value.callee && private_body(*value.callee))
                sources[node].push_back(nodes[value.callee->value].result);
            for (const auto& use : uses.uses(value.id)) {
                const auto cell = cells[value.id.value];
                if (!use.user) {
                    if (cell) observe(*cell);
                    const auto kind = function.blocks[use.block.value].terminator.kind;
                    const bool private_result = kind == TerminatorKind::Return && private_body(function.source);
                    sources[private_result ? frame.result : exposed].push_back(node);
                    continue;
                }
                const auto& user = function.values[use.user->value];
                const bool loads = use.index == 0 &&
                    (user.kind == ValueKind::PointerLoad || user.kind == ValueKind::IndexedLoad);
                const bool derives = derives_object_address(hir, user, use);
                if (cell && loads)
                    sources[pointer_type(hir, user.type) ? frame.values + user.id.value : exposed].push_back(*cell);
                else if (cell && !(derives && cells[user.id.value] == cell) &&
                         !(use.index == 0 && user.kind == ValueKind::PointerStore))
                    observe(*cell);
                if (user.kind == ValueKind::Call && user.callee && private_body(*user.callee)) {
                    // Direct call operands duplicate the argument list.
                    if (use.kind == UseKind::Operand) continue;
                    const auto& callee = nodes[user.callee->value];
                    if (use.index < callee.body->parameters.size()) {
                        sources[callee.values + callee.body->parameters[use.index].value].push_back(node);
                        continue;
                    }
                }
                if (loads) continue;
                Node destination = exposed;
                if (derives || user.kind == ValueKind::Phi ||
                    (user.kind == ValueKind::Select && use.index != 0))
                    destination = frame.values + user.id.value;
                else if (user.kind == ValueKind::PointerStore && use.index == 1 && !user.is_volatile_access)
                    destination = cells[user.operands[0].value].value_or(exposed);
                else if (user.kind == ValueKind::GlobalStore && !user.is_volatile_access)
                    destination = contents(*user.object);
                else if (user.kind == ValueKind::Store && !user.is_volatile_access)
                    destination = frame.slots + user.slot->value;
                sources[destination].push_back(node);
            }
        }
    }
    std::vector<bool> unsafe(next);
    std::vector<Node> pending{exposed};
    while (!pending.empty()) {
        const auto use = pending.back();
        pending.pop_back();
        for (const auto source : sources[use]) {
            if (unsafe[source]) continue;
            unsafe[source] = true;
            pending.push_back(source);
        }
    }
    for (auto& object : data.objects) object.invariant = !unsafe[address(object.source)];
}

bool discard_write_only_objects(ManagedModule& module,
                                hir::Module& hir_module,
                                data::Module& data_module,
                                const CompilerOptions& options) {
    const auto targets = alias_targets(hir_module);
    std::vector<bool> kept(hir_module.objects.size(), true);
    for (const auto& object : data_module.objects) {
        const auto& entity = hir_module.object(object.source);
        kept[object.source.value] =
            object.initializer == data::InitializerKind::Declaration ||
            object.initializer == data::InitializerKind::Uninitialized ||
            reached_from_outside(object, entity, targets) ||
            module.object_definitions.contains(object.source.value) ||
            volatile_storage(hir_module, entity.type);
    }
    // Each function's values that only store to an object: its direct
    // stores, and its addresses with the stores through them.
    std::vector<std::vector<std::pair<std::uint32_t, ValueId>>> stores(
        module.functions.size());
    for (std::size_t index = 0; index < module.functions.size(); ++index) {
        const auto& function = module.functions[index];
        const UseLists uses(function);
        for (const auto& block : function.blocks) {
            for (const auto id : block.values) {
                const auto& value = function.values[id.value];
                if (value.rare->patch_initial_address &&
                    value.rare->patch_initial_address->object) {
                    kept[value.rare->patch_initial_address->object->value] = true;
                }
                if (!value.object) continue;
                const auto object = value.object->value;
                std::vector<ValueId> values;
                if (value.kind == ValueKind::GlobalStore &&
                    !value.is_volatile_access) {
                    values.push_back(id);
                } else if (value.kind != ValueKind::GlobalAddress ||
                           !only_stored_to(function, hir_module, uses, id,
                                           values)) {
                    kept[object] = true;
                    continue;
                }
                for (const auto stored : values) {
                    stores[index].push_back({object, stored});
                }
            }
        }
    }
    // The initializer of an object that stays keeps the objects it names.
    std::vector<hir::ObjectId> pending;
    for (const auto& object : data_module.objects) {
        if (kept[object.source.value]) pending.push_back(object.source);
    }
    const auto keep = [&](const data::AddressConstant& address) {
        if (address.object && !kept[address.object->value]) {
            kept[address.object->value] = true;
            pending.push_back(*address.object);
        }
    };
    while (!pending.empty()) {
        const auto* object = data_module.find(pending.back());
        pending.pop_back();
        if (!object) continue;
        if (object->address) keep(*object->address);
        for (const auto& relocation : object->relocations) {
            keep(relocation.address);
        }
    }
    const auto discarded = [&](const data::Object& object) {
        return !kept[object.source.value];
    };
    if (std::none_of(data_module.objects.begin(), data_module.objects.end(),
                     discarded)) {
        return false;
    }

    for (std::size_t index = 0; index < module.functions.size(); ++index) {
        std::unordered_set<std::uint32_t> removed;
        for (const auto& [object, value] : stores[index]) {
            if (!kept[object]) removed.insert(value.value);
        }
        if (removed.empty()) continue;
        auto& function = module.functions[index];
        remove_effectful_values(function, removed);
        // Nothing else may use the stored values, and blocks that held only
        // stores now only branch.
        if (options.tree_dce) {
            remove_dead_values(function, hir_module,
                               options.floating_environment);
        }
        if (options.tree_cfg_cleanup) {
            (void)eliminate_forwarding_blocks(function);
        }
    }
    for (const auto& object : data_module.objects) {
        if (discarded(object)) {
            hir_module.objects[object.source.value].discarded = true;
        }
    }
    std::erase_if(data_module.objects, discarded);
    data_module.object_indices.clear();
    for (std::size_t index = 0; index < data_module.objects.size(); ++index) {
        data_module.object_indices.emplace(
            data_module.objects[index].source.value, index);
    }
    return true;
}

} // namespace cross::mir
