// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string_view>

namespace cross {

// Byte offset of the first malformed sequence, including overlong encodings,
// surrogate code points and values above U+10FFFF.
inline std::size_t invalid_utf8_offset(std::string_view text) {
    for (std::size_t at = 0; at < text.size();) {
        const auto start = at;
        const auto lead = static_cast<unsigned char>(text[at++]);
        if (lead < 0x80) continue;
        const unsigned remaining = lead >= 0xc2 && lead <= 0xdf ? 1
            : lead >= 0xe0 && lead <= 0xef ? 2 : lead >= 0xf0 && lead <= 0xf4 ? 3 : 0;
        bool valid = remaining != 0 && remaining <= text.size() - at;
        for (unsigned byte = 0; valid && byte < remaining; ++byte) {
            const auto next = static_cast<unsigned char>(text[at++]);
            valid = next >= 0x80 && next <= 0xbf;
            if (byte == 0)
                valid = valid && !(lead == 0xe0 && next < 0xa0) &&
                    !(lead == 0xed && next >= 0xa0) && !(lead == 0xf0 && next < 0x90) &&
                    !(lead == 0xf4 && next >= 0x90);
        }
        if (!valid) return start;
    }
    return std::string_view::npos;
}

} // namespace cross
