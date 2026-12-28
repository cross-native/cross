// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_transform.hpp"
#include "middle/mir_lookup.hpp"
#include "middle/mir_loop_builder.hpp"

#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <map>
#include <tuple>
#include <unordered_set>

namespace cross::mir {
namespace {

using Bin = BinaryOperation;

constexpr unsigned byte_bits = 8;

std::uint64_t low_mask(unsigned bits) {
    return std::uint64_t(-1) >> (64 - bits);
}

bool binary(const ManagedValue& value, Bin op) {
    return value.kind == ValueKind::Binary && value.binary == op;
}

unsigned state_width(const hir::Module& hir, hir::TypeId type) {
    const auto& t = hir.type(type);
    if (t.kind != hir::Type::Kind::Builtin) return 0;
    switch (t.builtin) {
    case BuiltinType::U8: case BuiltinType::I8: return 8;
    case BuiltinType::U16: case BuiltinType::I16: return 16;
    case BuiltinType::U32: case BuiltinType::I32: return 32;
    case BuiltinType::U64: case BuiltinType::I64: return 64;
    default: return 0;
    }
}

struct Step {
    ValueId input;
    std::vector<ValueId> expression;
    std::uint64_t feedback{};
    bool reflected{};
};

// A bit is an affine form over GF(2). Keep the two input words in
// separate sets. A product is affine only for equal linear parts or
// when one operand is constant.
struct Bit {
    std::uint64_t state{}, data{};
    bool one{};
    bool unknown{};

    bool constant() const { return !(state | data) && !unknown; }
    friend bool operator==(Bit, Bit) = default;
    friend Bit operator^(Bit a, Bit b) {
        return {a.state ^ b.state, a.data ^ b.data, a.one != b.one, a.unknown || b.unknown};
    }
    friend Bit operator&(Bit a, Bit b) {
        if (a.constant()) return a.one ? b : Bit{};
        if (b.constant()) return b.one ? a : Bit{};
        if (a == b) return a;
        if ((a ^ b).constant()) return {};
        return {.unknown = true};
    }
    friend Bit operator|(Bit a, Bit b) { return a ^ b ^ (a & b); }
};
using Word = std::vector<Bit>;

Word input_word(unsigned bits, bool data) {
    Word result(bits);
    for (unsigned i = 0; i < bits; ++i)
        (data ? result[i].data : result[i].state) = std::uint64_t{1} << i;
    return result;
}

Word literal_word(unsigned bits, std::uint64_t n) {
    Word result(bits);
    for (unsigned i = 0; i < bits; ++i) result[i].one = (n >> i) & 1;
    return result;
}

std::optional<std::uint64_t> number(const Word& word) {
    if (word.empty()) return {};
    std::uint64_t n = 0;
    for (auto i = word.size(); i--;) {
        if (!word[i].constant()) return {};
        n = n * 2 + word[i].one;
    }
    return n;
}

Word choose(Bit test, Word a, const Word& b) {
    if (a.size() != b.size()) return {};
    for (unsigned i = 0; i < a.size(); ++i) a[i] = b[i] ^ (test & (a[i] ^ b[i]));
    return a;
}

Word shifted(const Word& word, bool right, unsigned n, bool sign = false) {
    Word result(word.size());
    for (unsigned i = 0; i < word.size(); ++i) {
        if (right && i + n < word.size()) result[i] = word[i + n];
        else if (right && sign) result[i] = word.back();
        else if (!right && i >= n) result[i] = word[i - n];
    }
    return result;
}

Word combine(Bin op, Word left, const Word& right) {
    if (left.empty() || right.empty()) return {};
    if (op == Bin::ShiftLeft || op == Bin::ShiftRightLogical || op == Bin::ShiftRightArithmetic) {
        const auto amount = number(right);
        if (!amount || *amount >= left.size()) return {};
        return shifted(left, op != Bin::ShiftLeft, static_cast<unsigned>(*amount), op == Bin::ShiftRightArithmetic);
    }
    if (left.size() != right.size()) return {};
    const Bit one{.one = true};
    if (is_comparison(op)) {
        Bit difference{}, less{};
        for (unsigned i = 0; i < left.size(); ++i) {
            auto a = left[i], b = right[i];
            difference = difference | (a ^ b);
            if (op >= Bin::SignedLess && op <= Bin::SignedGreaterEqual && i + 1 == left.size()) {
                a = a ^ one;
                b = b ^ one;
            }
            less = ((one ^ a ^ b) & less) | ((one ^ a) & b);
        }
        switch (op) {
        case Bin::Equal: return {one ^ difference};
        case Bin::NotEqual: return {difference};
        case Bin::SignedLess: case Bin::UnsignedLess: return {less};
        case Bin::SignedGreaterEqual: case Bin::UnsignedGreaterEqual: return {one ^ less};
        case Bin::SignedGreater: case Bin::UnsignedGreater: return {difference ^ less};
        default: return {one ^ difference ^ less};
        }
    }
    Bit carry{.one = op == Bin::Subtract};
    for (unsigned i = 0; i < left.size(); ++i) {
        const auto a = left[i], b = right[i];
        switch (op) {
        case Bin::BitXor: left[i] = a ^ b; break;
        case Bin::BitOr: left[i] = a | b; break;
        case Bin::BitAnd: left[i] = a & b; break;
        case Bin::Add: case Bin::Subtract: {
            const auto y = op == Bin::Subtract ? b ^ one : b;
            left[i] = a ^ y ^ carry;
            carry = (a & y) ^ (carry & (a ^ y));
            break;
        }
        default: return {};
        }
    }
    return left;
}

struct RegisterStep {
    ValueId state, seed, output;
    std::optional<ValueId> data;
    std::uint64_t polynomial{}, count{};
    bool right{};
};

// Follow one trip through the acyclic body, joining the two results of
// each conditional as a bitwise select. Reject any surviving nonlinear
// term, including those introduced by a data-dependent edge.
class Proof {
    using Environment = std::map<std::uint32_t, Word>;
    struct Image { Word state, data; };

    const ManagedFunction& f;
    const hir::Module& hir;
    const NaturalLoop& loop;
    const UseLists& uses;
    BlockId header, latch, entry, test;
    ValueId next{}, next_data{};
    unsigned budget{};

    const ManagedValue& value(ValueId id) const { return f.values[id.value]; }
    unsigned width(ValueId id) const {
        const auto type = value(id).type;
        return type == hir.builtin(BuiltinType::Bool) ? 1 : detail::integer_bits(hir, type);
    }

    Word read(ValueId id, const Environment& env, unsigned depth = 0) const {
        if (const auto it = env.find(id.value); it != env.end()) return it->second;
        const auto& v = value(id);
        const auto bits = width(id);
        if (!bits || depth > 12) return {};
        if (v.kind == ValueKind::ConstantInteger) return literal_word(bits, v.integer);
        if (v.kind == ValueKind::Cast && v.cast <= CastOperation::Reinterpret) {
            auto word = read(v.operands.front(), env, depth + 1);
            if (word.empty()) return {};
            const auto fill = v.cast == CastOperation::SignExtend ? word.back() : Bit{};
            word.resize(bits, fill);
            return word;
        }
        return {};
    }

    Word evaluate(const ManagedValue& v, const Environment& env, BlockId previous) const {
        const auto bits = width(v.id);
        if (!bits) return {};
        const auto operand = [&](unsigned i) { return read(v.operands[i], env); };
        switch (v.kind) {
        case ValueKind::Phi:
            if (auto source = detail::incoming_from(v, previous)) return read(*source, env);
            return {};
        case ValueKind::Unary: {
            auto arg = operand(0);
            if (arg.empty()) return {};
            if (v.unary == UnaryOperation::IsZero)
                return combine(Bin::Equal, arg, Word(arg.size()));
            if (v.unary == UnaryOperation::Negate) return combine(Bin::Subtract, Word(bits), arg);
            return combine(Bin::BitXor, arg, literal_word(bits, UINT64_MAX));
        }
        case ValueKind::Binary: return combine(v.binary, operand(0), operand(1));
        case ValueKind::Select: {
            const auto bit = operand(0);
            if (bit.size() != 1) return {};
            return choose(bit.front(), operand(1), operand(2));
        }
        default: return read(v.id, env);
        }
    }

    Image walk(BlockId previous, BlockId block, Environment& env, unsigned depth) {
        if (depth > loop.blocks.size() || !budget || !loop.blocks.contains(block.value)) return {};
        --budget;
        const auto& body = f.blocks[block.value];
        for (const auto id : body.values) {
            const auto& v = value(id);
            if (block == header && v.kind == ValueKind::Phi) continue;
            env[id.value] = evaluate(v, env, previous);
        }
        if (block == latch) return {read(next, env), read(next_data, env)};
        const auto& term = body.terminator;
        const auto follow = [&](unsigned i) {
            return walk(block, term.successors[i], env, depth + 1);
        };
        if (block == test) return follow(!loop.blocks.contains(term.successors[0].value));
        if (!term.value) return follow(0);
        const auto cond = read(*term.value, env);
        if (cond.size() != 1 || cond.front().unknown) return {};
        const auto bit = cond.front();
        if (bit.constant()) return follow(!bit.one);
        auto other = env;
        auto a = follow(0);
        auto b = walk(block, term.successors[1], other, depth + 1);
        return {choose(bit, std::move(a.state), b.state), choose(bit, std::move(a.data), b.data)};
    }

    ValueId forwarded(ValueId id) const {
        // Slot promotion may still have a copy at each join.
        for (unsigned depth = 0; depth < loop.blocks.size(); ++depth) {
            const auto& v = value(id);
            if (v.kind != ValueKind::Phi || v.incoming.empty() ||
                uses.definition_block(id) == header) break;
            const auto first = v.incoming.front().value;
            if (!std::ranges::all_of(v.incoming, [&](const auto& edge) { return edge.value == first; }))
                break;
            id = first;
        }
        return id;
    }

    // A unit counter, possibly promoted for its comparison. Prove that
    // the exit is reached without crossing a type boundary.
    std::uint64_t trips(ValueId counter) const {
        const auto& phi = value(counter);
        const auto initial = *detail::incoming_from(phi, entry);
        const auto back = *detail::incoming_from(phi, latch);
        const auto start = number(read(initial, {}));
        if (!start || !width(counter)) return 0;
        bool signed_range = hir::is_signed_integer(hir, phi.type);
        const auto strip = [&](ValueId id) {
            while (value(id).kind == ValueKind::Cast && value(id).cast <= CastOperation::Reinterpret &&
                   width(value(id).operands.front()) >= width(counter)) {
                signed_range |= value(id).cast == CastOperation::SignExtend &&
                                width(value(id).operands.front()) == width(counter);
                id = value(id).operands.front();
            }
            return forwarded(id);
        };
        const auto& update = value(strip(back));
        if ((!binary(update, Bin::Add) && !binary(update, Bin::Subtract)) ||
            strip(update.operands[0]) != counter || number(read(update.operands[1], {})) != 1)
            return 0;
        const auto& branch = f.blocks[test.value].terminator;
        auto condition = *branch.value;
        bool inverse = !loop.blocks.contains(branch.successors.front().value);
        while (value(condition).kind == ValueKind::Unary && value(condition).unary == UnaryOperation::IsZero) {
            inverse = !inverse;
            condition = value(condition).operands.front();
        }
        if (binary(value(condition), Bin::NotEqual) &&
            number(read(value(condition).operands[1], {})) == 0 &&
            width(value(condition).operands[0]) == 1)
            condition = value(condition).operands[0];
        const auto& cmp = value(condition);
        if (cmp.kind != ValueKind::Binary || !is_comparison(cmp.binary)) return 0;
        auto op = cmp.binary;
        auto a = cmp.operands[0], b = cmp.operands[1];
        if (number(read(a, {}))) {
            std::swap(a, b);
            op = swapped_comparison(op);
        }
        auto bound = number(read(b, {}));
        if (!bound || width(a) < width(counter)) return 0;
        const auto variable = strip(a);
        const bool post = variable == update.id;
        if (!post && variable != counter) return 0;
        signed_range |= width(a) == width(counter) &&
                        op >= Bin::SignedLess && op <= Bin::SignedGreaterEqual;
        const auto max = low_mask(width(counter)) >> signed_range;
        if (*start > max || *bound > max) return 0;
        const bool down = update.binary == Bin::Subtract;
        if (down) op = swapped_comparison(op);
        const bool inclusive = inverse ? op == Bin::UnsignedGreater || op == Bin::SignedGreater
                                       : op == Bin::UnsignedLessEqual || op == Bin::SignedLessEqual;
        if (inclusive) {
            if (down ? !*bound : *bound == max) return 0;
            if (down) --*bound;
            else ++*bound;
        } else if (!(inverse ? op == Bin::Equal || op == Bin::SignedGreaterEqual || op == Bin::UnsignedGreaterEqual
                             : op == Bin::NotEqual || op == Bin::SignedLess || op == Bin::UnsignedLess))
            return 0;
        if (down ? *start <= *bound : *start >= *bound) return 0;
        const auto distance = down ? *start - *bound : *bound - *start;
        const auto n = distance - post + (test == latch);
        if (n > (down ? *start : max - *start)) return 0;
        return n;
    }

    std::optional<RegisterStep> prove(ValueId state, std::optional<ValueId> input,
                                      std::uint64_t count) {
        const auto bits = width(state);
        if (bits < 8 || (input && width(*input) < 8)) return {};
        const auto back = [&](ValueId id) { return *detail::incoming_from(value(id), latch); };
        next = back(state);
        next_data = input ? back(*input) : next;
        const auto seed = *detail::incoming_from(value(state), entry);
        const auto data = input ? detail::incoming_from(value(*input), entry) : std::nullopt;
        Environment env;
        const auto start = input_word(bits, false);
        env[state.value] = start;
        const auto stream = input ? input_word(width(*input), true) : Word{};
        if (input) env[input->value] = stream;
        budget = 128;
        const auto image = walk(entry, header, env, 1);
        if (image.state.size() != bits) return {};
        for (bool right : {false, true}) {
            if (input && shifted(stream, right, 1) != image.data) continue;
            auto feedback = right ? start.front() : start.back();
            if (input) feedback = feedback ^ (right ? stream.front() : stream.back());
            const auto plain = shifted(start, right, 1);
            std::uint64_t polynomial = 0;
            bool valid = true;
            for (unsigned i = 0; i < bits; ++i) {
                const auto diff = image.state[i] ^ plain[i];
                if (diff == feedback) polynomial |= std::uint64_t{1} << i;
                else if (diff != Bit{}) valid = false;
            }
            if (valid && polynomial)
                return RegisterStep{state, seed, test == latch ? next : state, data, polynomial, count, right};
        }
        return {};
    }

public:
    Proof(const ManagedFunction& function, const hir::Module& module,
          const NaturalLoop& region, const UseLists& lists)
        : f(function), hir(module), loop(region), uses(lists), header(loop.header),
          latch(loop.latches.front()), entry(*loop.preheader) {}

    std::vector<std::pair<ValueId, ValueId>> invariants;
    BlockId exit{};
    unsigned work{};
    unsigned branches{};

    std::optional<RegisterStep> match() {
        for (const auto& label : f.labels)
            if (loop.blocks.contains(label.block.value)) return {};
        std::vector<ValueId> phis;
        std::optional<ValueId> output;
        unsigned exits = 0;
        bool shifts = false;
        for (auto index : loop.blocks) {
            const auto& block = f.blocks[index];
            const auto& term = block.terminator;
            if (term.kind != TerminatorKind::Branch && term.kind != TerminatorKind::ConditionalBranch)
                return {};
            branches += term.kind == TerminatorKind::ConditionalBranch;
            for (auto succ : term.successors) {
                if (loop.blocks.contains(succ.value)) continue;
                if (term.kind != TerminatorKind::ConditionalBranch ||
                    (block.id != header && block.id != latch)) return {};
                test = block.id;
                exit = succ;
                ++exits;
            }
            for (auto id : block.values) {
                const auto& v = value(id);
                if (v.effect_output || (!width(id) && v.kind != ValueKind::Phi)) return {};
                switch (v.kind) {
                case ValueKind::Phi:
                    if (block.id == header) {
                        if (v.incoming.size() != 2 || !detail::incoming_from(v, entry) ||
                            !detail::incoming_from(v, latch)) return {};
                        if (forwarded(*detail::incoming_from(v, latch)) == id) {
                            invariants.emplace_back(id, *detail::incoming_from(v, entry));
                            continue;
                        }
                        phis.push_back(id);
                    }
                    break;
                case ValueKind::ConstantInteger: break;
                case ValueKind::Cast: case ValueKind::Unary: case ValueKind::Binary: case ValueKind::Select:
                    for (auto operand : v.operands)
                        if (!width(operand)) return {};
                    shifts |= binary(v, Bin::ShiftLeft) || binary(v, Bin::ShiftRightArithmetic) ||
                              binary(v, Bin::ShiftRightLogical);
                    work += v.kind != ValueKind::Cast;
                    break;
                default: return {};
                }
                for (const auto& use : uses.uses(id)) {
                    auto owner = use.user ? uses.definition_block(*use.user) : use.block;
                    if (owner && loop.blocks.contains(owner->value)) continue;
                    if (output && *output != id) return {};
                    output = id;
                }
            }
        }
        if (!shifts || !output || exits != 1 || phis.size() > 6 || work > 80) return {};
        if (test != latch && f.blocks[latch.value].terminator.kind != TerminatorKind::Branch) return {};
        for (auto state : phis) {
            const auto back = *detail::incoming_from(value(state), latch);
            if ((test == latch ? back : state) != *output) continue;
            for (auto counter : phis) {
                if (counter == state) continue;
                const auto count = trips(counter);
                if (!count) continue;
                if (auto step = prove(state, {}, count)) return step;
                for (auto input : phis) {
                    if (input == state || input == counter) continue;
                    if (auto step = prove(state, input, count)) return step;
                }
            }
        }
        return {};
    }
};

class Recurrences {
public:
    Recurrences(hir::Module& hir, NativeTables& tables,
                const Subtarget& subtarget, const CompilerOptions& options)
        : hir_(hir), data_(tables.data), subtarget_(subtarget), options_(options),
          tables_(tables.polynomials) {}

    void run(ManagedFunction& function) {
        if (std::ranges::none_of(function.values, [](const ManagedValue& v) {
                return binary(v, Bin::ShiftRightLogical) || binary(v, Bin::ShiftRightArithmetic) ||
                       binary(v, Bin::ShiftLeft);
            }))
            return;
        const UseLists uses(function);
        bool changed = false;
        for (auto& block : function.blocks) {
            std::vector<ValueId> values;
            auto effect = block.effect;
            for (const auto id : block.values) {
                auto& value = function.values[id.value];
                if (value.effect_output) {
                    value.effect_input = effect;
                    function.effects[value.effect_output->value].input = effect;
                    effect = *value.effect_output;
                }
                if (binary(value, Bin::BitXor) ||
                    (value.kind == ValueKind::Cast && value.cast == CastOperation::Truncate)) {
                    const auto original = value;
                    changed |= replace(function, original, block.id, uses, values, effect);
                }
                values.push_back(id);
            }
            if (values.size() != block.values.size()) block.values = std::move(values);
            if (effect == block.terminator.effect) continue;
            block.terminator.effect = effect;
            for (const auto successor : block.terminator.successors)
                for (auto& incoming : function.effects[function.blocks[successor.value].effect.value].incoming)
                    if (incoming.predecessor == block.id) incoming.effect = effect;
        }
        if (changed) {
            remove_dead_values(function, hir_, options_.floating_environment);
            refresh_debug_bindings(function);
        }
    }

    void loops(ManagedFunction& f) {
        if (std::ranges::none_of(f.values, [](const ManagedValue& v) {
                return binary(v, Bin::BitXor);
            })) return;
        const DominatorTree dom(f);
        const LoopForest forest(f, dom);
        if (forest.loops().empty()) return;
        const UseLists uses(f);
        ValueReplacements replacements;
        for (const auto& loop : forest.loops()) {
            if (!loop.preheader || loop.latches.size() != 1 || !loop.children.empty() ||
                loop.blocks.size() > 24 || f.blocks[loop.header.value].predecessors.size() != 2)
                continue;
            Proof proof(f, hir_, loop, uses);
            const auto step = proof.match();
            if (!step) continue;
            const auto bits = state_width(hir_, f.values[step->state.value].type);
            if (!bits) continue;
            const auto& costs = subtarget_.target().cost_model;
            const bool hardware = step->right && costs.polynomial_byte &&
                costs.polynomial_byte(subtarget_, options_, hir_.function(f.source).abi,
                                      bits, step->polynomial).has_value();
            unsigned group = step->count >= 8 ? 8 : 4;
            if (options_.optimize_for != OptimizationGoal::Speed) {
                // Allow for two-byte instructions, including the loop control.
                const auto size = proof.work + 2 * proof.branches;
                if (hardware && step->count % 8 == 0) group = 8;
                else if (step->count % 4 == 0 && size > 12 + bits) group = 4;
                else if (proof.branches >= 3 && size > 10) group = 1;
                else continue;
            } else if (step->count < 4) {
                group = 1;
            }
            for (const auto& [id, initial] : proof.invariants) replacements.add(id, initial);
            const auto result = rewrite(f, loop, proof.exit, *step, bits, group);
            replacements.add(step->output, result);
        }
        if (!replacements.empty()) {
            replacements.apply(f);
            prune_unreachable_blocks(f);
            remove_dead_values(f, hir_, options_.floating_environment);
            refresh_debug_bindings(f);
        }
    }

private:
    ValueId rewrite(ManagedFunction& f, const NaturalLoop& loop, BlockId exit,
                    const RegisterStep& step, unsigned bits, unsigned group) {
        const auto entry = *loop.preheader;
        const auto original = f.values[step.state.value];
        const auto type = original.type;
        const auto word = *hir_.builtin(bits <= 32 ? BuiltinType::U32 : BuiltinType::U64);
        detail::LoopBuilder b{f, hir_, original.location};
        const auto groups = step.count / group;
        const bool repeat = groups > (options_.optimize_for == OptimizationGoal::Speed ? 8U : 1U);
        const auto remainder = step.count % group;
        auto body = b.block();
        const auto tail = repeat && remainder ? b.block() : body;
        auto& pre = f.blocks[entry.value];
        pre.terminator.successors.clear();
        b.branch(entry, {body}, pre.terminator.effect);
        f.blocks[body.value].probes = f.blocks[loop.header.value].probes;
        kill_packed_debug_bindings(f, {loop.header, entry, loop.blocks}, body);
        auto effect = f.blocks[body.value].effect;
        auto state = step.seed;
        auto data = step.data;
        const auto data_bits = data ? detail::integer_bits(hir_, f.values[data->value].type) : 0;
        const auto cast = [&](hir::TypeId to, ValueId x) {
            const auto from = f.values[x.value].type;
            if (from == to) return x;
            const auto a = detail::integer_bits(hir_, from), z = detail::integer_bits(hir_, to);
            return b.cast(body, to, a < z ? CastOperation::ZeroExtend :
                          a == z ? CastOperation::Reinterpret : CastOperation::Truncate, x);
        };
        const auto shift = [&](ValueId x, int by) {
            if (!by) return x;
            const auto t = f.values[x.value].type;
            const auto n = b.constant(body, t, static_cast<unsigned>(by < 0 ? -by : by));
            return b.binary(body, t, by < 0 ? Bin::ShiftRightLogical : Bin::ShiftLeft, x, n);
        };
        const auto advance = [&](unsigned n, bool more) {
            auto combined = state;
            if (data) {
                const auto wide = *hir_.builtin(data_bits <= 32 ? BuiltinType::U32 : BuiltinType::U64);
                auto stream = cast(wide, *data);
                auto index = stream;
                if (!step.right) index = shift(index, int(n) - int(data_bits));
                index = cast(word, index);
                if (step.right && data_bits > n) {
                    const auto mask = b.constant(body, word, low_mask(n));
                    index = b.binary(body, word, Bin::BitAnd, index, mask);
                }
                if (!step.right) index = shift(index, static_cast<int>(bits - n));
                const auto input = cast(word, state);
                const auto mixed = b.binary(body, word, Bin::BitXor, input, index);
                combined = cast(type, mixed);
                if (more) {
                    const auto data_type = f.values[data->value].type;
                    const auto moved = shift(stream, step.right ? -int(n) : int(n));
                    data = cast(data_type, moved);
                }
            }
            std::array<Step, byte_bits> steps;
            for (unsigned j = 0; j < n; ++j)
                steps[j] = {combined, {}, step.polynomial, step.right};
            ManagedValue result;
            result.type = type;
            result.location = original.location;
            result.inline_site = original.inline_site;
            result.id = ValueId{static_cast<std::uint32_t>(f.values.size())};
            f.values.push_back(result);
            auto& values = f.blocks[body.value].values;
            emit_group(f, result, values, effect, bits, std::span(steps).first(n), true);
            values.push_back(result.id);
            state = result.id;
        };
        std::optional<ValueId> again;
        if (repeat) {
            const auto counter_type = *hir_.builtin(groups <= UINT32_MAX ? BuiltinType::U32 : BuiltinType::U64);
            const auto initial = b.constant(entry, counter_type, groups);
            const auto counter = b.phi(body, counter_type, {{entry, initial}});
            const auto carried = b.phi(body, type, {{entry, state}});
            state = carried;
            if (data) data = b.phi(body, f.values[data->value].type, {{entry, *data}});
            const auto stream = data;
            advance(group, true);
            f.values[carried.value].incoming.push_back({body, state});
            if (stream) f.values[stream->value].incoming.push_back({body, *data});
            const auto one = b.constant(body, counter_type, 1);
            const auto left = b.binary(body, counter_type, Bin::Subtract, counter, one);
            f.values[counter.value].incoming.push_back({body, left});
            const auto zero = b.constant(body, counter_type, 0);
            again = b.binary(body, *hir_.builtin(BuiltinType::Bool), Bin::NotEqual, left, zero);
            if (tail != body) {
                b.branch(body, {body, tail}, effect, again);
                body = tail;
                again.reset();
                effect = f.blocks[body.value].effect;
            } else {
                f.blocks[body.value].predecessors.push_back(body);
                f.effects[f.blocks[body.value].effect.value].incoming.push_back({body, effect});
            }
        } else {
            for (unsigned j = 0; j < groups; ++j) advance(group, j + 1 < groups || remainder);
        }
        for (unsigned j = 0; j < remainder; ++j) advance(1, j + 1 < remainder);

        auto& term = f.blocks[body.value].terminator;
        term.kind = again ? TerminatorKind::ConditionalBranch : TerminatorKind::Branch;
        term.effect = effect;
        term.location = original.location;
        term.value = again;
        if (again) term.successors.push_back(body);
        term.successors.push_back(exit);
        auto& out = f.blocks[exit.value];
        const auto inside = [&](BlockId id) { return loop.blocks.contains(id.value); };
        for (auto& pred : out.predecessors)
            if (inside(pred)) pred = body;
        for (auto& edge : f.effects[out.effect.value].incoming)
            if (inside(edge.predecessor)) edge = {body, effect};
        for (auto id : out.values)
            for (auto& edge : f.values[id.value].incoming)
                if (inside(edge.predecessor)) edge.predecessor = body;
        return state;
    }

    using Basis = std::array<std::uint64_t, byte_bits>;

    std::optional<std::uint64_t> constant(const ManagedFunction& f, ValueId id) const {
        const auto& value = f.values[id.value];
        if (value.kind == ValueKind::ConstantInteger && value.integer_high == 0)
            return value.integer;
        return std::nullopt;
    }

    std::optional<Step> match(const ManagedFunction& f, const ManagedValue& value,
                              unsigned bits) const {
        Step step;
        std::vector<ValueId>& expression = step.expression;
        const auto width = [&](ValueId id) { return state_width(hir_, f.values[id.value].type); };
        // The low bits of these casts are unchanged. Follow the promoted
        // computation only while it retains every bit of the narrow word.
        const auto through_casts = [&](ValueId id, bool stop_at_word) {
            while (!stop_at_word || width(id) != bits) {
                const auto& op = f.values[id.value];
                if (op.kind != ValueKind::Cast ||
                    (op.cast != CastOperation::ZeroExtend && op.cast != CastOperation::Truncate &&
                     op.cast != CastOperation::Reinterpret) ||
                    width(id) < bits || width(op.operands[0]) < bits) break;
                expression.push_back(id);
                id = op.operands[0];
            }
            return id;
        };
        const auto core = through_casts(value.id, false);
        const auto& combine = f.values[core.value];
        if (!binary(combine, Bin::BitXor)) return std::nullopt;
        expression.push_back(core);
        auto shift_id = through_casts(combine.operands[0], false);
        auto term_id = through_casts(combine.operands[1], false);
        const auto shift_kind = [&](ValueId id) {
            const auto& v = f.values[id.value];
            return binary(v, Bin::ShiftLeft) || binary(v, Bin::ShiftRightLogical) ||
                   binary(v, Bin::ShiftRightArithmetic);
        };
        if (!shift_kind(shift_id)) std::swap(shift_id, term_id);
        if (!shift_kind(shift_id)) return std::nullopt;
        const auto& shift = f.values[shift_id.value];
        if (width(shift_id) < bits || constant(f, shift.operands[1]) != 1)
            return std::nullopt;
        step.reflected = shift.binary != Bin::ShiftLeft;
        const auto input_view = shift.operands[0];
        const auto input = through_casts(input_view, true);
        if (width(input) != bits) return std::nullopt;
        // A promoted arithmetic right shift agrees with a narrow logical
        // shift only when the narrow word was zero-extended.
        const auto unsigned_view = [&](ValueId view) {
            const auto& promoted = f.values[view.value];
            return promoted.kind == ValueKind::Cast && promoted.cast == CastOperation::ZeroExtend &&
                   promoted.operands[0] == input && width(view) > bits;
        };
        if ((shift.binary == Bin::ShiftRightArithmetic ||
             (step.reflected && input_view != input)) && !unsigned_view(input_view))
            return std::nullopt;
        step.input = input;
        expression.push_back(shift_id);
        expression.push_back(term_id);
        const auto& term = f.values[term_id.value];
        const auto bit_source = [&](ValueId candidate) {
            const auto id = through_casts(candidate, false);
            const auto& bit = f.values[id.value];
            expression.push_back(id);
            if (step.reflected)
                return binary(bit, Bin::BitAnd) &&
                    ((constant(f, bit.operands[1]) == 1 && through_casts(bit.operands[0], true) == input) ||
                     (constant(f, bit.operands[0]) == 1 && through_casts(bit.operands[1], true) == input));
            if ((!binary(bit, Bin::ShiftRightLogical) && !binary(bit, Bin::ShiftRightArithmetic)) ||
                constant(f, bit.operands[1]) != bits - 1U)
                return false;
            const auto from = bit.operands[0];
            return through_casts(from, true) == input &&
                   ((from == input && binary(bit, Bin::ShiftRightLogical)) || unsigned_view(from));
        };
        std::optional<std::uint64_t> feedback;
        if (term.kind == ValueKind::Select && constant(f, term.operands[2]) == 0) {
            feedback = constant(f, term.operands[1]);
            const auto condition = term.operands[0];
            const auto& test = f.values[condition.value];
            if (!feedback || !binary(test, Bin::NotEqual)) return std::nullopt;
            expression.push_back(condition);
            auto bit = test.operands[0];
            auto zero = test.operands[1];
            if (constant(f, bit) == 0) std::swap(bit, zero);
            if (constant(f, zero) != 0 || !bit_source(bit)) return std::nullopt;
        } else {
            if (!binary(term, Bin::BitAnd)) return std::nullopt;
            feedback = constant(f, term.operands[0]);
            auto mask = term.operands[1];
            if (!feedback) {
                feedback = constant(f, term.operands[1]);
                mask = term.operands[0];
            }
            if (!feedback) return std::nullopt;
            mask = through_casts(mask, false);
            const auto& neg = f.values[mask.value];
            expression.push_back(mask);
            if (neg.kind == ValueKind::Unary && neg.unary == UnaryOperation::Negate) {
                if (!bit_source(neg.operands[0])) return std::nullopt;
            } else if (binary(neg, Bin::Subtract) && constant(f, neg.operands[0]) == 0) {
                if (!bit_source(neg.operands[1])) return std::nullopt;
            } else {
                return std::nullopt;
            }
        }
        step.feedback = *feedback & low_mask(bits);
        return step;
    }

    hir::ObjectId table(const ManagedFunction& function, const ManagedValue& value,
                        unsigned width, unsigned index_bits, const Basis& basis) {
        const auto key = std::tuple(width, index_bits, basis);
        const auto entries = 1U << index_bits;
        if (const auto found = tables_.find(key); found != tables_.end()) return found->second;
        std::vector<std::uint64_t> contents(entries);
        for (unsigned i = 0; i < entries; ++i)
            for (unsigned b = 0; b < index_bits; ++b)
                if (i & (1U << b)) contents[i] ^= basis[b];
        const auto& owner = hir_.function(function.source);
        const auto id = detail::integer_table(hir_, data_, owner, value.location,
            ".Lcross.linear." + owner.link_symbol + "." + std::to_string(hir_.objects.size()),
            width, contents);
        tables_.emplace(key, id);
        return id;
    }

    bool replace(ManagedFunction& function, const ManagedValue& result, BlockId block,
                 const UseLists& uses, std::vector<ValueId>& values, EffectId& effect) {
        const auto bits = state_width(hir_, result.type);
        if (!bits || bits > subtarget_.integer_register_bits()) return false;
        // Narrow promoted recurrences typically retain a four-step
        // unrolled body. Fit that body without changing its loop edges.
        const auto index_bits = bits < 32 ? 4U : byte_bits;
        std::array<Step, byte_bits> matched;
        const auto steps = std::span(matched).first(index_bits);
        auto id = result.id;
        std::unordered_set<std::uint32_t> expression;
        for (auto i = index_bits; i-- > 0;) {
            if (uses.definition_block(id) != block) return false;
            auto step = match(function, function.values[id.value], bits);
            if (!step || (i + 1 < index_bits && step->reflected != steps[i + 1].reflected))
                return false;
            for (const auto member : step->expression) expression.insert(member.value);
            steps[i] = std::move(*step);
            id = steps[i].input;
        }
        for (const auto member : expression) {
            if (member == result.id.value) continue;
            if (uses.definition_block(ValueId{member}) != block ||
                std::ranges::any_of(uses.uses(ValueId{member}), [&](const ValueUse& use) {
                    return use.kind != UseKind::Operand || !use.user || !expression.contains(use.user->value);
                })) return false;
        }
        return emit_group(function, result, values, effect, bits, steps, false);
    }

    bool emit_group(ManagedFunction& function, const ManagedValue& result,
                    std::vector<ValueId>& values, EffectId& effect, unsigned bits,
                    std::span<const Step> steps, bool loop) {
        const auto index_bits = static_cast<unsigned>(steps.size());
        const auto entries = 1U << index_bits;
        const auto& first = steps.front();
        // Each matched operation is linear by construction. Evaluate its
        // composition on every input basis vector and verify that the bits
        // outside the table index need only the original shift.
        Basis basis{};
        const auto low_index = first.reflected ? 0 : bits - index_bits;
        const auto index_mask = low_mask(index_bits) << low_index;
        const auto word_mask = low_mask(bits);
        for (unsigned bit = 0; bit < bits; ++bit) {
            const auto input = std::uint64_t{1} << bit;
            const auto shifted = [&](std::uint64_t x, unsigned n) {
                return first.reflected ? x >> n : (x << n) & word_mask;
            };
            auto image = input;
            for (const auto& step : steps) {
                const auto selected = first.reflected ? image & 1 : image >> (bits - 1);
                image = shifted(image, 1) ^ (selected ? step.feedback : 0);
            }
            const auto correction = image ^ shifted(input, index_bits);
            if (input & index_mask) basis[bit - low_index] = correction;
            else if (correction) return false;
        }
        const auto& costs = subtarget_.target().cost_model;
        const auto bytes = bits / 8;
        const auto load = subtarget_.memory_access_instructions(options_, {bytes, bytes, false});
        const auto address = costs.indexed_address ? costs.indexed_address(subtarget_, bytes, bytes) : 1;
        // Charge the table's read-only footprint as well as the address,
        // load, index extraction, and merge.
        const auto original_cost = loop ? UINT32_MAX : 4 * index_bits;
        const auto latency = subtarget_.integer_reload_latency(bits).value_or(load);
        const auto table_cost = index_bits >= 4 && (load || loop)
            ? 5 + address + latency + entries * bytes / 128 : original_cost;
        unsigned terms_cost = bits != index_bits;
        for (const auto coefficient : basis) {
            if (!coefficient) continue;
            terms_cost += std::has_single_bit(coefficient) ? 3U : 5U;
            if (!std::has_single_bit(coefficient))
                terms_cost += subtarget_.integer_constant_materialization_cost(
                    {bits, coefficient, 0, false});
        }
        std::optional<TargetCostModel::PolynomialByteInstruction> instruction;
        if (costs.polynomial_byte && index_bits == byte_bits && first.reflected &&
            std::ranges::all_of(steps, [&](const Step& step) { return step.feedback == first.feedback; }))
            instruction = costs.polynomial_byte(subtarget_, options_, hir_.function(function.source).abi,
                                                bits, first.feedback);
        const auto append = [&](ManagedValue value) {
            const auto next = ValueId{static_cast<std::uint32_t>(function.values.size())};
            value.id = next;
            value.location = result.location;
            value.inline_site = result.inline_site;
            function.values.push_back(std::move(value));
            values.push_back(next);
            return next;
        };
        const auto emit = [&](hir::TypeId type, ValueKind kind, std::vector<ValueId> operands = {},
                              std::uint64_t integer = 0, Bin op = Bin::Add) -> ValueId {
            ManagedValue value{};
            value.type = type;
            value.kind = kind;
            value.binary = op;
            value.integer = integer;
            value.operands = std::move(operands);
            return append(std::move(value));
        };
        if (instruction && (options_.optimize_for != OptimizationGoal::Speed ||
                            instruction->latency + 1 < std::min({table_cost, terms_cost, original_cost}))) {
            // Peel a byte XOR when it is still visible. Otherwise pass the
            // original combined input as the state and a zero byte.
            const auto& input = function.values[first.input.value];
            auto state = first.input;
            std::optional<ValueId> byte;
            if (binary(input, Bin::BitXor)) {
                for (const auto operand : input.operands) {
                    const auto& extension = function.values[operand.value];
                    if (extension.kind == ValueKind::Cast && extension.cast == CastOperation::ZeroExtend &&
                        state_width(hir_, function.values[extension.operands.front().value].type) == 8) {
                        byte = instruction->input_bits == 8 ? extension.operands.front() : operand;
                        state = input.operands[operand == input.operands[0] ? 1 : 0];
                        break;
                    }
                }
            }
            if (!byte) {
                const auto type = instruction->input_bits == 8 ? *hir_.builtin(BuiltinType::U8) : result.type;
                byte = emit(type, ValueKind::ConstantInteger);
            }
            auto& replacement = function.values[result.id.value];
            replacement.kind = ValueKind::MachineInstruction;
            replacement.instruction_form = instruction->form;
            replacement.operands = {state, *byte};
            return true;
        }
        if (std::min(terms_cost, table_cost) >= original_cost) return false;
        // Narrow source shifts were promoted to word arithmetic, then
        // truncated. Keep the truncation explicit on the replacement too.
        const auto work_type = bits < 32 ? *hir_.builtin(BuiltinType::U32) : result.type;
        const auto work_bits = std::max(32U, bits);
        const auto cast = [&](hir::TypeId type, ValueId input, CastOperation op) {
            return append(make_cast(function, hir_, type, op, input));
        };
        const auto input = bits < 32 ? cast(work_type, first.input, CastOperation::ZeroExtend) : first.input;
        const auto literal = [&](std::uint64_t integer) {
            return emit(work_type, ValueKind::ConstantInteger, {}, integer);
        };
        const auto oper = [&](Bin op, ValueId left, ValueId right) {
            return emit(work_type, ValueKind::Binary, {left, right}, 0, op);
        };
        const auto shift = [&](ValueId source, int distance) {
            if (distance == 0) return source;
            const auto count = literal(static_cast<unsigned>(distance < 0 ? -distance : distance));
            return oper(distance < 0 ? Bin::ShiftRightLogical : Bin::ShiftLeft, source, count);
        };
        const auto finish = [&](ValueId result_value) {
            auto& value = function.values[result.id.value];
            value.kind = ValueKind::Cast;
            value.cast = bits < work_bits ? CastOperation::Truncate : CastOperation::Reinterpret;
            value.operands = {result_value};
        };
        if (terms_cost < table_cost) {
            std::vector<ValueId> terms;
            if (bits != index_bits)
                terms.push_back(shift(input, first.reflected ? -int(index_bits) : int(index_bits)));
            for (unsigned bit = 0; bit < index_bits; ++bit) {
                const auto image = basis[bit];
                if (!image) continue;
                const auto position = bit + low_index;
                if (std::has_single_bit(image)) {
                    const auto mask = literal(std::uint64_t{1} << position);
                    const auto selected = oper(Bin::BitAnd, input, mask);
                    terms.push_back(shift(selected, std::countr_zero(image) - static_cast<int>(position)));
                } else {
                    const auto one = literal(1);
                    const auto selected = shift(input, -static_cast<int>(position));
                    const auto bit_value = oper(Bin::BitAnd, selected, one);
                    const auto zero = literal(0);
                    const auto mask = oper(Bin::Subtract, zero, bit_value);
                    const auto coefficient = literal(image);
                    terms.push_back(oper(Bin::BitAnd, mask, coefficient));
                }
            }
            if (terms.empty()) terms.push_back(literal(0));
            // Pairwise reduction leaves the contributions independent until
            // the merge, with logarithmic dependency depth.
            while (terms.size() > 1) {
                std::vector<ValueId> merged;
                for (std::size_t i = 1; i < terms.size(); i += 2)
                    merged.push_back(oper(Bin::BitXor, terms[i - 1], terms[i]));
                if (terms.size() % 2) merged.push_back(terms.back());
                terms = std::move(merged);
            }
            finish(terms.front());
            return true;
        }
        const auto object = table(function, result, bits, index_bits, basis);
        const auto array = hir_.object(object).type;
        const auto element = *hir_.type(array).element;
        const auto array_pointer = hir_.pointer_to(array);
        const auto pointer = hir_.pointer_to(element);
        const auto index_type = *hir_.builtin(BuiltinType::Uptr);
        const auto whole = emit(array_pointer, ValueKind::GlobalAddress);
        function.values[whole.value].object = object;
        const auto base = emit(pointer, ValueKind::Cast, {whole});
        auto index = input;
        if (bits != index_bits) {
            const auto constant = literal(first.reflected ? low_mask(index_bits) : low_index);
            index = oper(first.reflected ? Bin::BitAnd : Bin::ShiftRightLogical, index, constant);
        }
        const auto index_cast = work_bits < hir_.address_bits ? CastOperation::ZeroExtend :
            work_bits == hir_.address_bits ? CastOperation::Reinterpret : CastOperation::Truncate;
        const auto address_index = cast(index_type, index, index_cast);
        const auto loaded = emit(result.type, ValueKind::IndexedLoad, {base, address_index});
        auto& load_value = function.values[loaded.value];
        const auto output = EffectId{static_cast<std::uint32_t>(function.effects.size())};
        load_value.memory_alignment = bytes;
        load_value.effect_input = effect;
        load_value.effect_output = output;
        function.effects.push_back({output, result.location, EffectKind::Operation, effect, loaded, {}});
        effect = output;
        const auto correction = bits < work_bits
            ? cast(work_type, loaded, CastOperation::ZeroExtend) : loaded;
        if (bits == index_bits) finish(correction);
        else {
            const auto shifted = shift(input, first.reflected ? -int(index_bits) : int(index_bits));
            const auto sum = oper(Bin::BitXor, shifted, correction);
            finish(sum);
        }
        return true;
    }

    hir::Module& hir_;
    data::Module& data_;
    const Subtarget& subtarget_;
    const CompilerOptions& options_;
    PolynomialTables& tables_;
};

} // namespace

void lower_crc_loops(ManagedModule& module, hir::Module& hir, NativeTables& tables,
                     const Subtarget& subtarget, const CompilerOptions& options) {
    Recurrences recurrences(hir, tables, subtarget, options);
    for (auto& function : module.functions)
        if (!module.settled(function)) {
            if (function.target_override)
                Recurrences(hir, tables, *function.target_override, options).loops(function);
            else recurrences.loops(function);
        }
}

void lower_linear_recurrences(ManagedModule& module, hir::Module& hir, NativeTables& tables,
                              const Subtarget& subtarget, const CompilerOptions& options) {
    if (!options.optimize_crc || options.optimize_for != OptimizationGoal::Speed) return;
    Recurrences recurrences(hir, tables, subtarget, options);
    for (auto& function : module.functions) {
        if (function.target_override)
            Recurrences(hir, tables, *function.target_override, options).run(function);
        else recurrences.run(function);
    }
}

} // namespace cross::mir
