// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_permutation.hpp"
#include "middle/mir_lane_width.hpp"
#include "middle/mir_loop_shuffle.hpp"
#include "model/model.hpp"
#include "target/aarch64/instructions.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/permutation.hpp"

#include <iostream>

namespace {
using namespace cross;
using namespace cross::mir;

std::optional<Subtarget> select(std::vector<std::string> args) {
    Diagnostics diagnostics(std::cerr);
    CompilerOptions options;
    std::vector<char*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    if (!parse_cc_options(static_cast<int>(args.size()), argv.data(), options, diagnostics) ||
        !configure_models(options, diagnostics)) return {};
    return resolve_subtarget(*target_for_triple(options.target), options, diagnostics);
}

using Quad = std::array<std::uint8_t, 4>;

// Evaluate the recipes independently, with lane labels as data. Exercise
// both input orders and repeated lanes, including all 3+1 splits.
bool dwords(const Subtarget& t) {
    using I = x86_64::Instruction;
    for (unsigned mask = 0; mask < 4096; ++mask) {
        Quad want{};
        for (unsigned i = 0; i < 4; ++i) want[i] = (mask >> (3 * i)) & 7;
        const auto recipe = t.lane_permutation({32, true, want});
        if (!recipe || recipe->steps.size() > 2) return false;
        std::vector<Quad> values{{0, 1, 2, 3}, {4, 5, 6, 7}};
        for (const auto& step : recipe->steps) {
            const auto a = values.at(step.left), b = values.at(step.right);
            const auto imm = step.immediate;
            Quad out{};
            switch (static_cast<I>(step.instruction.value)) {
            case I::Movss: out = {b[0], a[1], a[2], a[3]}; break;
            case I::Movlhps: case I::Vmovlhps: out = {a[0], a[1], b[0], b[1]}; break;
            case I::Movhlps: case I::Vmovhlps: out = {b[2], b[3], a[2], a[3]}; break;
            case I::Unpcklps: case I::Vunpcklps: out = {a[0], b[0], a[1], b[1]}; break;
            case I::Unpckhps: case I::Vunpckhps: out = {a[2], b[2], a[3], b[3]}; break;
            case I::Shufps: case I::Vshufps: case I::Pshufd: case I::Vpermilps:
                for (unsigned i = 0; i < 4; ++i) out[i] = (i < 2 ? a : b)[imm >> (2 * i) & 3];
                break;
            case I::Blendps: case I::Vblendps:
                for (unsigned i = 0; i < 4; ++i) out[i] = (imm >> i & 1 ? b : a)[i];
                break;
            case I::Insertps: case I::Vinsertps: out = a; out[imm >> 4 & 3] = b[imm >> 6]; break;
            case I::Palignr: case I::Vpalignr:
                for (unsigned i = 0; i < 4; ++i) {
                    const auto j = i + imm / 4;
                    out[i] = (j < 4 ? b : a)[j % 4];
                }
                break;
            default: return false;
            }
            values.push_back(out);
        }
        if ((recipe->steps.empty() ? values.front() : values.back()) != want) return false;
    }
    return true;
}

bool wide(const Subtarget& t) {
    using I = x86_64::Instruction;
    const auto first = [&](std::array<std::uint8_t, 8> mask, I op) {
        const auto recipe = t.lane_permutation({32, true, mask});
        return recipe && recipe->steps.size() == 1 &&
               recipe->steps.front().instruction == InstructionCostId{op};
    };
    return first({4, 5, 6, 7, 8, 9, 10, 11}, I::Vperm2f128) &&
           first({0, 6, 5, 2, 3, 1, 7, 4}, I::Vpermd) &&
           first({0, 8, 1, 9, 4, 12, 5, 13}, I::Vunpcklps) &&
           first({6, 7, 4, 5, 2, 3, 0, 1}, I::Vpermq);
}

// Evaluate each combination of quarter and within-quarter controls.
// The same result must be reachable with a loop-invariant index.
bool quarters(const Subtarget& t) {
    using I = x86_64::Instruction;
    for (unsigned mask = 0; mask < 65536; ++mask) {
        std::array<std::uint8_t, 16> want{};
        for (unsigned i = 0; i < want.size(); ++i)
            want[i] = static_cast<std::uint8_t>(4 * ((mask >> (2 * (i / 4))) & 3) +
                                                ((mask >> (8 + 2 * (i % 4))) & 3));
        const LanePermutation q{32, false, want};
        for (bool resident : {false, true}) {
            const auto plan = x86_64::price_permutation(t, q, resident);
            if (!plan || plan->steps.size() > (resident ? 1U : 2U)) return false;
            std::array<std::uint8_t, 16> value{};
            for (unsigned i = 0; i < value.size(); ++i) value[i] = static_cast<std::uint8_t>(i);
            for (const auto& step : plan->steps) {
                const auto input = value;
                if (step.instruction == InstructionCostId{I::Vpermd}) {
                    if (!resident) return false;
                    const auto bytes = permutation_bytes<64>(q, step.left);
                    for (unsigned i = 0; i < value.size(); ++i) value[i] = input[bytes[4 * i] / 4];
                } else if (step.instruction == InstructionCostId{I::Vshufi32x4}) {
                    for (unsigned i = 0; i < value.size(); ++i)
                        value[i] = input[4 * ((step.immediate >> (2 * (i / 4))) & 3) + i % 4];
                } else if (step.instruction == InstructionCostId{I::Vpermilps}) {
                    for (unsigned i = 0; i < value.size(); ++i)
                        value[i] = input[i / 4 * 4 + ((step.immediate >> (2 * (i % 4))) & 3)];
                } else return false;
            }
            if (value != want) return false;
        }
    }
    return true;
}

bool lane_widths() {
    using I = IntrinsicOperation;
    hir::Module m;
    for (auto kind : {BuiltinType::I8, BuiltinType::U16, BuiltinType::I32}) {
        hir::Type scalar;
        scalar.kind = hir::Type::Kind::Builtin;
        scalar.builtin = kind;
        m.types.push_back(scalar);
    }
    ManagedFunction f;
    f.values.resize(3);
    f.values[0].type = m.vector_of({0}, 16);
    f.values[1].type = m.vector_of({1}, 8);
    f.values[2].type = m.vector_of({2}, 4);
    ManagedValue v;
    v.kind = ValueKind::Intrinsic;
    v.type = f.values[1].type;
    const auto valid = [&](I op) {
        v.intrinsic = op;
        return valid_lane_width(f, m, v);
    };
    v.operands = {ValueId{0}};
    if (!valid(I::SignExtendHigh) || !valid(I::UnsignedPairSum) || valid(I::SaturateSigned)) return false;
    if (valid(I::LanePopcount)) return false;
    v.operands = {ValueId{1}};
    if (!valid(I::LanePopcount) || !valid(I::LaneCtz) || valid(I::LaneRotateLeft)) return false;
    v.integer = 15;
    if (!valid(I::LaneRotateRight) || valid(I::LaneClz)) return false;
    v.integer = 16;
    if (valid(I::LaneRotateRight)) return false;
    v.integer = 0;
    v.operands = {ValueId{1}, ValueId{1}};
    if (valid(I::LaneBswap)) return false;
    if (!valid(I::SignedMultiplyHigh) || valid(I::TruncateLanes)) return false;
    v.operands = {ValueId{2}, ValueId{2}};
    if (valid(I::ShiftNarrow) || !valid(I::SaturateSignedToUnsigned)) return false;
    v.integer = 16;
    if (!valid(I::RoundShiftNarrow) || valid(I::TruncateLanes)) return false;
    v.integer = 17;
    if (valid(I::RoundShiftNarrow)) return false;
    v.integer = 0;
    v.type = m.vector_of({1}, 4);
    return !valid(I::SaturateUnsigned);
}

bool folds(const Subtarget& t) {
    hir::Module m;
    hir::Type scalar;
    scalar.kind = hir::Type::Kind::Builtin;
    scalar.builtin = BuiltinType::F32;
    m.types.push_back(scalar);
    const auto vector = m.vector_of({0}, 4);
    ManagedFunction f;
    const auto append = [&](ManagedValue v) {
        const ValueId id{static_cast<std::uint32_t>(f.values.size())};
        v.id = id;
        f.values.push_back(std::move(v));
        return id;
    };
    ManagedValue input;
    input.type = vector;
    const auto a = append(input), b = append(input);
    const auto permute = [&](Quad mask, std::initializer_list<ValueId> args) {
        return permute_lanes(f, t, {32, true, mask}, args, append);
    };
    const auto pair = permute({0, 1, 4, 5}, {a, b});
    const auto swap = permute({2, 3, 0, 1}, {pair});
    if (f.values[swap.value].operands.front() != b ||
        !valid_permutation(f, m, f.values[swap.value]) ||
        permute({0, 1, 6, 7}, {a, a}) != a ||
        permute({3, 2, 1, 0}, {permute({3, 2, 1, 0}, {a})}) != a) return false;
    input.kind = ValueKind::Splat;
    const auto splat = append(input);
    if (permute({7, 6, 6, 4}, {a, splat}) != splat) return false;
    auto bad = f.values[pair.value];
    bad.integer_high = 1;
    if (valid_permutation(f, m, bad)) return false;
    bad.integer_high = 0;
    bad.operands.pop_back();
    if (valid_permutation(f, m, bad)) return false;
    bad.integer = 0;
    bad.operands.front() = {999};
    return !valid_permutation(f, m, bad) && !t.lane_permutation({32, true, Quad{0, 1, 2, 8}});
}

// Follow the lane numbers through both butterflies independently of
// instruction selection. A four-field record can span two whole pairs.
bool transpose(const Subtarget& t, unsigned lanes, unsigned bits, unsigned fields, bool store) {
    mir::detail::Transpose plan;
    if (!plan.plan(t, bits, bits == 32, lanes, fields, store, {})) return false;
    std::vector<LaneMask> values(fields);
    for (unsigned j = 0; j < fields; ++j)
        for (unsigned i = 0; i < lanes; ++i)
            values[j][i] = static_cast<std::uint8_t>(j * lanes + i);
    for (const auto& step : plan.steps) {
        LaneMask next{};
        for (unsigned i = 0; i < lanes; ++i) {
            const unsigned from = step.mask[i];
            if (from >= 2 * lanes) return false;
            next[i] = values.at(from < lanes ? step.a : step.b).at(from % lanes);
        }
        values.push_back(next);
    }
    for (unsigned j = 0; j < fields; ++j)
        for (unsigned i = 0; i < lanes; ++i) {
            const auto k = j * lanes + i;
            const auto expected = store ? k % fields * lanes + k / fields : i * fields + j;
            if (values.at(plan.outputs[j])[i] != expected) return false;
        }
    return true;
}

bool wide_bytes(const Subtarget& t) {
    hir::Module m;
    hir::Type scalar;
    scalar.kind = hir::Type::Kind::Builtin;
    scalar.builtin = BuiltinType::U8;
    m.types.push_back(scalar);
    ManagedFunction f;
    ManagedValue input;
    input.type = m.vector_of({0}, 32);
    f.values.push_back(input);
    LaneMask reverse;
    for (unsigned i = 0; i < reverse.size(); ++i) reverse[i] = static_cast<std::uint8_t>(31 - i);
    const std::array inputs{ValueId{0}};
    const auto id = permute_lanes(f, t, {8, false, reverse}, inputs, [&](ManagedValue v) {
        v.id = {1};
        f.values.push_back(std::move(v));
        return ValueId{1};
    });
    auto& v = f.values.at(id.value);
    if (!valid_permutation(f, m, v) || permutation_mask(v) != reverse) return false;
    v.rare.edit().lanes24 |= std::uint64_t{32} << 56;
    return !valid_permutation(f, m, v);
}

bool neon(const Subtarget& t, unsigned lookup, unsigned load) {
    using I = aarch64::Instruction;
    const auto one = [&](Quad mask, I op) {
        const auto p = t.lane_permutation({32, true, mask});
        return p && p->steps.size() == 1 && p->steps.front().instruction == InstructionCostId{op};
    };
    const std::array<std::uint8_t, 16> bytes{0, 3, 4, 8, 7, 1, 10, 2, 11, 6, 5, 12, 14, 9, 15, 13};
    const auto table = t.lane_permutation({8, false, bytes});
    return one({0, 4, 1, 5}, I::VectorZip1) && one({1, 3, 5, 7}, I::VectorUzp2) &&
        one({0, 4, 2, 6}, I::VectorTrn1) && one({1, 0, 3, 2}, I::VectorRev64) &&
        one({2, 3, 4, 5}, I::VectorExt) && one({0, 7, 2, 3}, I::VectorIns) &&
        one({1, 1, 1, 1}, I::VectorDup) && table && table->issue == lookup + load + 1;
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2 || !lane_widths()) return 1;
    const std::string_view target(argv[1]);
    if (target == "x86_64") {
        const auto avx512 = select({"cc", "-target", "x86_64-unknown-linux-gnu", "-march=x86-64-v4"});
        if (!avx512 || !quarters(*avx512)) return 1;
        for (const auto* arch : {"x86-64", "x86-64-v2", "x86-64-v3"}) {
            const auto t = select({"cc", "-target", "x86_64-unknown-linux-gnu", std::string("-march=") + arch});
            if (!t || !dwords(*t) || !folds(*t) || !transpose(*t, 4, 32, 3, false) ||
                !transpose(*t, 16, 8, 3, false) ||
                !transpose(*t, 8, 16, 2, false) || !transpose(*t, 16, 8, 2, true) ||
                (std::string_view(arch) == "x86-64-v3" && (!wide(*t) || !wide_bytes(*t) ||
                 !transpose(*t, 32, 8, 3, false) ||
                 !transpose(*t, 8, 32, 3, false) || !transpose(*t, 32, 8, 2, true) ||
                 !transpose(*t, 32, 8, 2, false)))) {
                std::cerr << "permutation or fold failed on " << arch << '\n';
                return 1;
            }
        }
        return 0;
    }
    if (target == "aarch64") {
        for (const auto* cpu : {"cortex-a53", "cortex-a57", "cortex-a72", "generic"}) {
            const auto t = select({"cc", "-target", "aarch64-unknown-linux-gnu", std::string("-mtune=") + cpu});
            if (!t) return 1;
            for (auto bits : {8U, 16U, 32U})
                for (auto fields : {2U, 3U, 4U})
                    for (auto store : {false, true})
                        if (!transpose(*t, 128 / bits, bits, fields, store)) return 1;
            const std::string_view tune(cpu);
            const auto price = t->target().cost_model.interleaved_access;
            CompilerOptions options;
            options.machine_combine = options.peephole2 = options.register_allocation = true;
            const bool small = tune == "cortex-a53";
            const bool generic = tune == "generic";
            if (!price || !neon(*t, small || generic ? 1 : 2, small || generic ? 2 : 1) ||
                price(*t, options, {16, 4, false, true}, 2, 4).structure != (small ? 4U : generic ? 3U : 2U) ||
                price(*t, options, {16, 8, false, true}, 3, 8).structure != (small ? 6U : generic ? 5U : 4U) ||
                price(*t, options, {16, 1, true, true}, 4, 1).structure != (small ? 5U : generic ? 7U : 8U)) {
                std::cerr << "permutation or price failed on " << cpu << '\n';
                return 1;
            }
        }
        return 0;
    }
    if (target != "powerpc") return 1;
    const auto t = select({"cc", "-mprofile=gamecube"});
    const std::array<std::uint8_t, 2> pair{1, 2};
    const auto merge = t ? t->lane_permutation({32, true, pair}) : std::nullopt;
    if (merge && merge->steps.size() == 1 && merge->steps[0].immediate == 2 &&
        transpose(*t, 2, 32, 2, false) && transpose(*t, 2, 32, 3, false) &&
        transpose(*t, 2, 32, 4, false) && transpose(*t, 2, 32, 4, true)) return 0;
    std::cerr << "paired-single merge failed\n";
    return 1;
}
