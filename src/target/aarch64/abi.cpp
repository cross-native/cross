// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/abi.hpp"

#include "model/model.hpp"
#include "target/aarch64/machine.hpp"

namespace cross::aarch64 {

const AbiEntry* abi_model(AbiId id) {
    const auto* abi = model_registry().find_abi(id);
    return abi && abi->architecture == "aarch64" ? abi : nullptr;
}

std::vector<std::uint32_t> result_registers(const SignatureLayout& layout) {
    std::vector<std::uint32_t> registers;
    for (const auto& result : layout.results) {
        if (result.indirect) continue;
        for (const auto& piece : result.pieces)
            if (piece.location.kind == LocationKind::Register)
                if (const auto unit = physical_register(piece.location.reg)) registers.push_back(*unit);
    }
    return registers;
}

} // namespace cross::aarch64
