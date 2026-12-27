// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_permutation.hpp"
#include "model/model.hpp"
#include "target/aarch64/instructions.hpp"
#include "target/x86_64/instructions.hpp"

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

bool neon(const Subtarget& t, unsigned issue) {
    using I = aarch64::Instruction;
    const auto one = [&](Quad mask, I op) {
        const auto p = t.lane_permutation({32, true, mask});
        return p && p->steps.size() == 1 && p->steps.front().instruction == InstructionCostId{op};
    };
    const LaneMask bytes{0, 3, 4, 8, 7, 1, 10, 2, 11, 6, 5, 12, 14, 9, 15, 13};
    const auto table = t.lane_permutation({8, false, bytes});
    return one({0, 4, 1, 5}, I::VectorZip1) && one({1, 3, 5, 7}, I::VectorUzp2) &&
        one({0, 4, 2, 6}, I::VectorTrn1) && one({1, 0, 3, 2}, I::VectorRev64) &&
        one({2, 3, 4, 5}, I::VectorExt) && one({0, 7, 2, 3}, I::VectorIns) &&
        one({1, 1, 1, 1}, I::VectorDup) && table && table->issue == issue + 1;
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    const std::string_view target(argv[1]);
    if (target == "x86_64") {
        for (const auto* arch : {"x86-64", "x86-64-v2", "x86-64-v3"}) {
            const auto t = select({"cc", "-target", "x86_64-unknown-linux-gnu", std::string("-march=") + arch});
            if (!t || !dwords(*t) || !folds(*t) || (std::string_view(arch) == "x86-64-v3" && !wide(*t))) {
                std::cerr << "permutation or fold failed on " << arch << '\n';
                return 1;
            }
        }
        return 0;
    }
    if (target == "aarch64") {
        for (const auto* cpu : {"cortex-a53", "cortex-a57"}) {
            const auto t = select({"cc", "-target", "aarch64-unknown-linux-gnu", std::string("-mtune=") + cpu});
            if (!t || !neon(*t, std::string_view(cpu) == "cortex-a53" ? 2 : 3)) {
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
    if (merge && merge->steps.size() == 1 && merge->steps[0].immediate == 2) return 0;
    std::cerr << "paired-single merge failed\n";
    return 1;
}
