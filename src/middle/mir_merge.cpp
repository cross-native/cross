// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_merge.hpp"

#include "common/options.hpp"
#include "middle/mir_profile.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_types.hpp"
#include "target/abi_lowering.hpp"
#include "target/subtarget.hpp"

#include <memory>
#include <numeric>
#include <unordered_map>

namespace cross::mir {
namespace {
using K = ValueKind;
using T = hir::Type::Kind;

bool attribute(const hir::Function& f, std::string_view name) {
    return (f.definition && f.definition->attribute(name)) ||
        std::ranges::any_of(f.declarations, [&](const auto* d) { return d->attribute(name); });
}

// Trace observations backwards, including through the contents of a private
// object. All fields and indices of one object share one node. A store through
// an unknown address escapes, even if no typed load of it is visible.
struct Flow {
    using Node = std::uint32_t;
    struct Edge { Node from, next; };
    std::vector<Node> first;
    std::vector<Edge> edges{{}};
    std::vector<Node> work;
    Node reserve(std::size_t n) {
        const auto start = static_cast<Node>(first.size());
        first.resize(start + n);
        return start;
    }
    void flows(Node from, Node to) {
        edges.push_back({from, first[to]});
        first[to] = static_cast<Node>(edges.size() - 1);
    }
    void expose(Node n) { work.push_back(n); }
    std::vector<bool> solve(std::size_t count) {
        std::vector<bool> seen(first.size());
        while (!work.empty()) {
            const auto n = work.back();
            work.pop_back();
            if (seen[n]) continue;
            seen[n] = true;
            for (auto e = first[n]; e; e = edges[e].next) expose(edges[e].from);
        }
        seen.resize(count);
        return seen;
    }
};
} // namespace

std::vector<bool> observable_functions(const ManagedModule& m, const hir::Module& h,
                                      const data::Module& data, const RawModule& raw,
                                      const CompilerOptions& options) {
    if (options.merge_functions == MergeFunctions::Off) return {};
    const auto count = h.functions.size();
    Flow g;
    g.reserve(count);
    const auto globals = g.reserve(h.objects.size());
    std::unordered_set<std::string_view> aliases;
    const auto remember = [&](const auto& e) {
        if (e.alias_target) aliases.insert(*e.alias_target);
        if (e.weakref_target) aliases.insert(*e.weakref_target);
    };
    for (const auto& f : h.functions) remember(f);
    for (const auto& o : h.objects) remember(o);
    // A naked transfer or an existing alias needs the original symbol
    // even when the user has waived address identity.
    for (const auto& f : h.functions)
        if (aliases.contains(f.link_symbol) || raw.function_references.contains(f.id.value))
            g.expose(f.id.value);
    if (options.merge_functions == MergeFunctions::All) return g.solve(count);
    for (const auto& f : h.functions)
        if (f.linkage == Linkage::Global || f.used || f.retain ||
            (!options.whole_program && f.address_taken))
            g.expose(f.id.value);
    if (!options.whole_program) return g.solve(count);

    for (const auto& o : data.objects) {
        const auto& e = h.object(o.source);
        const auto n = globals + o.source.value;
        if (e.linkage == Linkage::Global || e.section || o.used || o.retain || e.weak ||
            e.fixed_address || aliases.contains(e.link_symbol) || raw.object_references.contains(e.id.value))
            g.expose(n);
        const auto link = [&](const data::AddressConstant& address) {
            if (address.function) {
                g.flows(address.function->value, n);
                if (address.addend) g.expose(address.function->value);
            }
            if (address.object) g.flows(globals + address.object->value, n);
        };
        if (o.address) link(*o.address);
        for (const auto& r : o.relocations) link(r.address);
    }

    std::vector<Flow::Node> base(count);
    std::vector<const ManagedFunction*> bodies(count);
    for (const auto& f : m.functions) {
        bodies[f.source.value] = &f;
        base[f.source.value] = g.reserve(f.values.size() + f.slots.size());
    }
    for (const auto& f : m.functions) {
        const auto values = base[f.source.value];
        const auto slots = static_cast<Flow::Node>(values + f.values.size());
        for (const auto& s : f.slots) {
            if (s.live_on_return || s.physical_location || s.is_volatile || s.result)
                g.expose(slots + s.id.value);
            if (s.source_parameter && *s.source_parameter < f.parameters.size())
                g.flows(values + f.parameters[*s.source_parameter].value, slots + s.id.value);
        }
        for (const auto& b : f.blocks)
            if (b.terminator.value && b.terminator.kind != TerminatorKind::ConditionalBranch)
                g.expose(values + b.terminator.value->value);
        for (const auto& v : f.values) {
            const auto n = values + v.id.value;
            if (v.kind == K::FunctionAddress && v.callee) g.flows(v.callee->value, n);
            if (v.rare->patch_initial_address) {
                const auto& a = *v.rare->patch_initial_address;
                if (a.function) g.expose(a.function->value);
                if (a.object) g.expose(globals + a.object->value);
            }
            const auto kind = h.type(v.type).kind;
            const bool carries = kind == T::Pointer || kind == T::Function ||
                                 kind == T::Record || kind == T::Array;
            if (v.kind == K::Call) {
                const auto* callee = v.callee ? bodies[v.callee->value] : nullptr;
                if (callee) {
                    const auto& e = h.function(*v.callee);
                    if (e.weak || e.naked || e.variadic || e.linkage == Linkage::Global ||
                        hir::manual_interface(e)) callee = nullptr;
                }
                for (std::size_t i = 0; i < v.call_arguments.size(); ++i) {
                    const auto& a = v.call_arguments[i];
                    if (a.cell) g.expose(slots + a.cell->value);
                    if (!a.value) continue;
                    const auto arg = values + a.value->value;
                    if (callee && i < callee->parameters.size() && !a.cell)
                        g.flows(arg, base[callee->source.value] + callee->parameters[i].value);
                    else g.expose(arg);
                }
                continue;
            }
            // Storing a field of a known record is a flow into that
            // record, just like an assignment of the record as a whole.
            // Include all its fields and indices. A pointer derived by
            // anything except addressing and representation-preserving
            // casts still escapes via the default case below.
            if (v.kind == K::PointerStore && !v.is_volatile_access && v.operands.size() == 2) {
                const auto* address = &f.values[v.operands[0].value];
                while ((address->kind == K::IndexedAddress ||
                        (address->kind == K::Cast && address->cast == CastOperation::Reinterpret)) &&
                       !address->operands.empty())
                    address = &f.values[address->operands.front().value];
                if (address->kind == K::SlotAddress || address->kind == K::GlobalAddress) {
                    const auto object = address->slot ? slots + address->slot->value : globals + address->object->value;
                    g.flows(values + v.operands[1].value, object);
                    continue;
                }
            }
            if (v.kind == K::Load || v.kind == K::SlotAddress ||
                v.kind == K::GlobalLoad || v.kind == K::GlobalAddress) {
                const auto source = v.slot ? slots + v.slot->value : globals + v.object->value;
                if (carries && !v.is_volatile_access) g.flows(source, n);
                else g.expose(source);
            }
            for (const auto& p : v.incoming) g.flows(values + p.value.value, n);
            for (std::size_t i = 0; i < v.operands.size(); ++i) {
                const auto input = values + v.operands[i].value;
                if (v.is_volatile_access) { g.expose(input); continue; }
                switch (v.kind) {
                case K::Unary:
                    if (v.unary == UnaryOperation::IsZero) continue;
                    break;
                case K::Binary:
                    if (v.binary == BinaryOperation::Equal || v.binary == BinaryOperation::NotEqual) {
                        const auto& other = f.values[v.operands[1 - i].value];
                        if (other.kind == K::ConstantInteger && !other.integer && !other.integer_high &&
                            h.type(other.type).kind == T::Pointer && !h.type(other.type).address_space) continue;
                    }
                    break;
                case K::Store: g.flows(input, slots + v.slot->value); continue;
                case K::GlobalStore: g.flows(input, globals + v.object->value); continue;
                case K::IndexedAddress: case K::PointerLoad: case K::IndexedLoad:
                    if (i) break;
                    [[fallthrough]];
                case K::Select: case K::Cast:
                    if (carries) { g.flows(input, n); continue; }
                    break;
                case K::LifetimeStart: case K::LifetimeEnd: continue;
                default: break;
                }
                g.expose(input);
            }
        }
    }
    return g.solve(count);
}

namespace {
bool eligible(const ManagedFunction& f, const hir::Function& e) {
    if (!e.definition || e.weak || e.mergeable || e.retain || e.naked || e.variadic ||
        e.fixed_address || e.alias_target || e.weakref_target || !e.clobbers.empty() ||
        e.returns_twice() || e.noreturn() || hir::manual_interface(e) ||
        attribute(e, "unique_address") || attribute(e, "interrupt") ||
        attribute(e, "stack_cleanup") || f.target_override ||
        !e.labels.empty() || !f.labels.empty()) return false;
    for (const auto& s : f.slots) if (s.physical_location) return false;
    for (const auto& v : f.values)
        if (v.kind == K::PatchValue || v.kind == K::ReturnAddress || v.kind == K::LabelAddress ||
            v.must_tail || v.rare->patch_sink) return false;
    return true;
}

// Changing a void return must not consume an incoming argument channel,
// return memory, or overwrite any preserved view of the result register.
bool spare_result(const hir::Module& h, const hir::Function& e, const Subtarget& target) {
    if (hir::is_void(h, e.result_type)) return true;
    const auto& t = h.type(e.result_type);
    if (t.kind != T::Pointer && (t.kind != T::Builtin || t.builtin > BuiltinType::Uptr)) return false;
    const auto* abi = find_abi(target.target(), e.abi);
    if (!abi) return false;
    const auto value = hir::abi_value_for(h, e.result_type, target.target(), *abi);
    const auto r = classify_return(*abi, value, target.enabled_features());
    if (!r || r.indirect || r.pieces.empty() || r.stack_size) return false;
    for (const auto& p : r.pieces) {
        if (p.indirect_value_bits || p.location.kind != LocationKind::Register ||
            std::ranges::find(abi->call_clobbers, p.location.reg) == abi->call_clobbers.end()) return false;
        const auto* result = find_register(target.target(), p.location.reg);
        for (const auto& name : abi->call_preserved_views) {
            const auto* view = find_register(target.target(), name);
            if (!view || !result || view->storage == result->storage) return false;
        }
    }
    return true;
}

using Key = std::vector<std::uint64_t>;
struct Hash {
    std::size_t operator()(const Key& key) const {
        std::size_t hash = 0;
        for (const auto x : key) hash = (hash ^ x) * 1099511628211ULL;
        return hash;
    }
};

std::vector<unsigned> uses(const ManagedFunction& f, bool returns) {
    std::vector<unsigned> n(f.values.size());
    for (const auto& b : f.blocks) {
        for (const auto id : b.values) {
            const auto& v = f.values[id.value];
            for (const auto x : v.operands) ++n[x.value];
            for (const auto& x : v.incoming) ++n[x.value.value];
        }
        if (b.terminator.value && (returns || b.terminator.kind != TerminatorKind::Return))
            ++n[b.terminator.value->value];
    }
    return n;
}

Key body_key(const ManagedFunction& f, const hir::Module& h, bool omit_result) {
    const auto& e = h.function(f.source);
    Key key;
    const auto add = [&](auto... x) { (key.push_back(static_cast<std::uint64_t>(x)), ...); };
    const auto optional = [](const auto& id) { return id ? id->value + 1 : 0U; };
    const auto used = uses(f, !omit_result);
    const auto type = [&](hir::TypeId id) {
        const auto& t = h.type(id);
        // Top-level qualifiers and nominal aliases of scalar values do
        // not affect transport. Pointees still determine indexing scales.
        if (t.kind == T::Builtin && !t.byte_order && !t.alignment) {
            // iptr and uptr are integers, including for ABI classification.
            // Preserve signedness and the transport width on this target.
            auto builtin = t.builtin;
            if (builtin == BuiltinType::Iptr)
                builtin = h.address_bits == 32 ? BuiltinType::I32 : BuiltinType::I64;
            if (builtin == BuiltinType::Uptr)
                builtin = h.address_bits == 32 ? BuiltinType::U32 : BuiltinType::U64;
            return (1ULL << 32) + static_cast<unsigned>(builtin);
        }
        return static_cast<unsigned long long>(id.value);
    };
    add(e.abi.value, e.abi_contract, e.minimum_alignment, e.temperature,
        e.no_stack_protector, attribute(e, "noinline"), attribute(e, "always_inline"),
        omit_result ? 0 : type(e.result_type), e.parameters.size());
    const auto parameter = [&](unsigned i) {
        const auto& p = e.parameters[i];
        if (p.mode != ParameterMode::In) return static_cast<unsigned long long>(p.type.value);
        const auto& t = h.type(p.type);
        if (t.kind == T::Pointer && !t.alignment &&
            i < f.parameters.size() && !used[f.parameters[i].value])
            return (2ULL << 32) + t.address_space;
        return type(p.type);
    };
    for (unsigned i = 0; i < e.parameters.size(); ++i) add(parameter(i), e.parameters[i].mode);
    add(f.entry.value, f.blocks.size(), f.slots.size());
    for (const auto& s : f.slots)
        add(type(s.type), s.is_volatile, s.address_taken, s.live_on_return, s.minimum_alignment,
            s.source_parameter.value_or(UINT32_MAX), s.provides_storage, s.distinct, s.result,
            s.rounded_alignment);
    std::vector<unsigned> pos(f.values.size());
    unsigned next = 1;
    for (const auto& b : f.blocks) {
        for (const auto id : b.values) {
            const auto& v = f.values[id.value];
            if (omit_result && !used[id.value] && (v.kind == K::ConstantInteger ||
                v.kind == K::ConstantFloating || v.kind == K::VoidValue)) continue;
            pos[id.value] = next++;
        }
    }
    for (const auto id : f.parameters) if (!pos[id.value]) pos[id.value] = next++;
    const auto number = [&](ValueId id) { return pos[id.value]; };
    add(f.parameters.size());
    for (const auto id : f.parameters) add(number(id));
    for (const auto& b : f.blocks) {
        const auto& term = b.terminator;
        add(b.id.value, b.entered, term.kind, term.value && !(omit_result && term.kind == TerminatorKind::Return)
            ? number(*term.value) : 0, term.in_memory, term.memory_alignment, term.successors.size());
        for (auto s : term.successors) add(s.value);
        for (const auto id : b.values) {
            if (!number(id)) continue;
            // Bind every member so that adding one requires deciding whether
            // it affects equivalence. Source and sample origins name each
            // copy separately. Loop pricing and interleaving are hints.
            const auto& [integer, integer_high, location, operands, call_arguments, incoming,
                access_offset, bit_field_region, lane_access, rare, value_id, value_type,
                parameter_index, parameter_byte_offset, inline_site, effect_input, effect_output,
                slot, callee, call_signature, label, object, memory_alignment, access_record,
                access_begin, access_end, instruction_form, call_probe, type_classes, variadic_state,
                kind, unary, binary, cast, intrinsic, atomic, memory_order, failure_order,
                is_volatile_access, must_tail, bound, undefines_memory, keep_in_loop,
                array_bounds_trap, partial_update_read, copy_out_read, aggregate_initializer_store,
                parameter_address, parameter_stack_address, parameter_memory, parameter_unused,
                parameter_fields] = f.values[id.value];
            (void)location;
            (void)inline_site;
            (void)call_probe;
            (void)keep_in_loop;
            const auto& [fixed_operands, patch_sink, patch_initial_address, patch_id, interleave, lanes16, lanes24]
                = *std::to_address(rare);
            // eligible() excludes naked functions, patches and mandatory tail calls.
            (void)fixed_operands;
            (void)patch_sink;
            (void)patch_initial_address;
            (void)patch_id;
            (void)must_tail;
            (void)interleave;
            const auto layout = kind == K::Parameter && parameter_index < e.parameters.size()
                ? parameter(parameter_index) : type(value_type);
            add(number(value_id), kind, layout, integer, integer_high, parameter_index,
                parameter_byte_offset.value_or(UINT32_MAX), optional(slot), optional(callee),
                optional(call_signature), optional(label), optional(object), memory_alignment,
                instruction_form.value, variadic_state.value, unary, binary, cast,
                optional(access_record), access_begin, access_end, type_classes,
                access_offset.has_value(), access_offset.value_or(0), array_bounds_trap,
                intrinsic, atomic, memory_order, failure_order, is_volatile_access,
                undefines_memory, bound, partial_update_read, copy_out_read, aggregate_initializer_store,
                parameter_address, parameter_stack_address, parameter_memory, parameter_unused,
                parameter_fields, effect_input.has_value(), effect_output.has_value(),
                bit_field_region ? bit_field_region->width : 0,
                bit_field_region ? bit_field_region->offset : 0,
                lane_access.has_value(), lane_access ? lane_access->index.value_or(UINT32_MAX) : 0,
                lanes16, lanes24, operands.size());
            for (const auto x : operands) add(number(x));
            add(incoming.size());
            for (const auto& [predecessor, value] : incoming) add(predecessor.value, number(value));
            add(call_arguments.size());
            for (const auto& [value, cell, arg_type, unnamed, in_memory, alignment, pieces, prepared] : call_arguments)
                add(value ? number(*value) : 0, optional(cell), type(arg_type), unnamed,
                    in_memory, alignment, pieces, prepared);
        }
        add(0);
    }
    return key;
}

// The ABI sees the same scalar bits. MIR still requires the exact
// formal types, both at the call and at each use of its result.
void redirect(ManagedFunction& f, const hir::Module& h, const std::vector<unsigned>& rep,
              const std::vector<bool>& read, const CompilerOptions& options) {
    for (auto& b : f.blocks) {
        std::vector<ValueId> updated;
        auto first = b.values.begin();
        for (auto it = first; it != b.values.end(); ++it) {
            const auto id = *it;
            auto& v = f.values[id.value];
            if (v.kind != K::Call || !v.callee) continue;
            const auto old = v.callee->value;
            if (old == rep[old] || (options.semantic_interposition &&
                h.function(*v.callee).linkage == Linkage::Global)) continue;
            v.callee = hir::FunctionId{rep[old]};
            const auto& target = h.function(*v.callee);
            const auto original = v.type;
            if (!unqualified_representation_compatible(h, original, target.result_type)) v.type = target.result_type;
            const bool convert = read[old] && original != v.type && !hir::is_void(h, original);
            if (!convert && std::ranges::equal(v.call_arguments, target.parameters, {},
                                                &CallArgument::type, &hir::Parameter::type)) continue;
            updated.insert(updated.end(), first, it);
            first = it + 1;
            auto call = std::move(v);
            const auto cast = [&](ValueId dest, ValueId source, hir::TypeId type) {
                ManagedValue value;
                value.id = dest;
                value.type = type;
                value.location = call.location;
                value.inline_site = call.inline_site;
                value.kind = K::Cast;
                value.cast = CastOperation::Reinterpret;
                value.operands = {source};
                return value;
            };
            const auto fresh = [&] { return ValueId{static_cast<std::uint32_t>(f.values.size())}; };
            std::size_t operand = 0;
            for (std::size_t j = 0; j < call.call_arguments.size(); ++j) {
                auto& arg = call.call_arguments[j];
                if (!arg.value) continue;
                const auto expected = target.parameters[j].type;
                if (arg.type != expected) {
                    const auto temp = fresh();
                    f.values.push_back(cast(temp, *arg.value, expected));
                    updated.push_back(temp);
                    arg.type = expected;
                    arg.value = call.operands[operand] = temp;
                }
                operand += std::max(1U, arg.native_piece_count);
            }
            if (convert) {
                call.id = fresh();
                if (call.effect_output) f.effects[call.effect_output->value].operation = call.id;
                updated.push_back(call.id);
                f.values[id.value] = cast(id, call.id, original);
                f.values.push_back(std::move(call));
            } else f.values[id.value] = std::move(call);
            updated.push_back(id);
        }
        if (first != b.values.begin()) {
            updated.insert(updated.end(), first, b.values.end());
            b.values = std::move(updated);
        }
    }
}

void add_counts(ManagedModule& m, const hir::Module& h, const ManagedFunction& to,
                const ManagedFunction& from) {
    if (!m.sample_profile) return;
    auto more = sample_block_counts(m, from, h);
    if (more.empty()) return;
    auto sum = sample_block_counts(m, to, h);
    if (sum.empty()) sum.resize(more.size());
    for (std::size_t i = 0; i < more.size(); ++i) {
        const auto& b = more[i];
        auto& a = sum[i];
        a.executions += std::min(UINT64_MAX - a.executions, b.executions);
        a.partition_hint += std::min(UINT64_MAX - a.partition_hint, b.partition_hint);
        a.observed |= b.observed;
        a.unprofiled |= b.unprofiled;
    }
    m.merged_counts[to.source.value] = std::move(sum);
}
} // namespace

void merge_functions(ManagedModule& m, hir::Module& h, const std::vector<bool>& observed,
                     const Subtarget& target, const CompilerOptions& options) {
    if (options.merge_functions == MergeFunctions::Off || m.functions.size() < 2) return;
    const auto count = h.functions.size();
    std::vector<bool> named(count), read(count), flexible(count);
    std::vector<unsigned> rep(count);
    std::iota(rep.begin(), rep.end(), 0U);
    for (const auto& e : h.functions) {
        const auto id = e.id.value;
        named[id] = e.linkage == Linkage::Global || e.address_taken || e.used || e.retain;
        read[id] = named[id] || !options.whole_program;
    }
    for (const auto& f : m.functions) {
        const auto n = uses(f, true);
        for (const auto& v : f.values) {
            if (!v.callee) continue;
            const auto id = v.callee->value;
            if (v.kind != K::Call) named[id] = true;
            if (v.kind != K::Call || n[v.id.value] || v.must_tail) read[id] = true;
        }
    }
    std::vector<const ManagedFunction*> order;
    for (const auto& f : m.functions) {
        const auto id = f.source.value;
        const auto& e = h.function(f.source);
        if (id >= observed.size() || observed[id] || !eligible(f, e)) continue;
        flexible[id] = hir::is_void(h, e.result_type) || !read[id];
        order.push_back(&f);
    }
    // A defined result can stand for an ignored result, never the reverse.
    std::stable_partition(order.begin(), order.end(), [&](auto f) { return !hir::is_void(h, f->result_type); });
    const auto split = std::stable_partition(order.begin(), order.end(),
        [&](auto f) { return !flexible[f->source.value]; });
    const bool relax = split != order.end();
    bool changed;
    do {
        changed = false;
        for (const bool relaxed : {false, true}) {
            if (relaxed && !relax) break;
            std::unordered_map<std::size_t, std::vector<const ManagedFunction*>> keys;
            for (const auto* body : order) {
                const auto id = body->source.value;
                const auto& e = h.function(body->source);
                if (rep[id] != id || (relaxed && !spare_result(h, e, target))) continue;
                const auto key = body_key(*body, h, relaxed);
                auto& bucket = keys[Hash{}(key)];
                const auto it = std::ranges::find_if(bucket, [&](const auto* previous) {
                    const auto& other = h.function(previous->source);
                    if (options.semantic_interposition && other.linkage == Linkage::Global &&
                        e.linkage != Linkage::Global) return false;
                    return e.section == other.section && e.exception_behavior == other.exception_behavior &&
                        e.no_sanitize == other.no_sanitize && body_key(*previous, h, relaxed) == key;
                });
                if (it == bucket.end()) {
                    bucket.push_back(body);
                    continue;
                }
                if (relaxed && !flexible[id]) continue;
                const auto& leader = **it;
                rep[id] = leader.source.value;
                add_counts(m, h, leader, *body);
                changed = true;
            }
        }
        if (!changed) break;
        for (auto& r : rep) while (r != rep[r]) r = rep[r];
        for (auto& f : m.functions) redirect(f, h, rep, read, options);
    } while (changed);
    std::erase_if(m.functions, [&](const auto& body) {
        const auto id = body.source.value;
        if (id == rep[id]) return false;
        auto& e = h.function(body.source);
        if (named[id]) e.alias_target = h.function({rep[id]}).link_symbol;
        m.merged_functions[rep[id]].push_back(body.source);
        m.definitions.erase(id);
        e.ownership = hir::BodyOwnership::Discarded;
        return true;
    });
    if (!m.merged_functions.empty()) m.unsettled.clear();
}

} // namespace cross::mir
