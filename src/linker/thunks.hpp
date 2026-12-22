// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "linker/linker.hpp"

#include <unordered_map>

namespace cross::linker {

struct ThunkSection {
    InputSection* after{};
    InputSection* section{};
};

// Keep groups fixed across layouts. New thunks can move a branch out of
// range, but never move a thunk from one group to another.
template<class Stub>
class ThunkGroups {
public:
    void group(std::span<OutputSection* const> outputs, std::uint64_t reach) {
        if (!stubs.empty()) return;
        // GNU ld groups in both directions from the insertion point.
        for (auto* output : outputs) {
            std::vector<InputSection*> code;
            for (auto* section : output->sections) {
                if ((section->flags & elf::shf_execinstr) != 0) code.push_back(section);
            }
            const auto end = [&](std::size_t n) { return code[n]->offset + code[n]->size; };
            for (std::size_t head = 0; head < code.size();) {
                const auto start = code[head]->offset;
                auto last = head;
                while (last + 1 < code.size() && end(last + 1) - start < reach) ++last;
                auto stub = std::make_unique<Stub>();
                stub->after = code[last];
                auto next = last + 1;
                while (next < code.size() && end(next) - end(last) < reach) ++next;
                while (head < next) groups_[code[head++]] = stub.get();
                stubs.push_back(std::move(stub));
            }
        }
    }

    Stub* find(const InputSection* input) const {
        const auto it = groups_.find(input);
        return it == groups_.end() ? nullptr : it->second;
    }

    // Before the first layout estimate the address just after the group.
    bool place(const ContextFactory& context, const Insert& insert, std::uint64_t alignment, auto size) {
        bool changed = false;
        for (auto& stub : stubs) {
            if (stub->veneers.empty()) continue;
            if (!stub->section) {
                auto section = std::make_unique<InputSection>();
                section->file = stub->after->file;
                section->name = stub->after->name + ".stub";
                section->flags = elf::shf_alloc | elf::shf_execinstr;
                section->alignment = alignment;
                stub->section = section.get();
                insert(*stub->after, std::move(section));
            }
            auto& section = *stub->section;
            const auto base = section.output ? context(section)->place(0)
                : (context(*stub->after)->place(stub->after->size) + alignment - 1) & ~(alignment - 1);
            const auto bytes = size(*stub, base);
            if (section.size != bytes) {
                section.size = bytes;
                section.data.assign(bytes, 0);
                changed = true;
            }
        }
        return changed;
    }

    std::vector<std::unique_ptr<Stub>> stubs;

private:
    std::unordered_map<const InputSection*, Stub*> groups_;
};

} // namespace cross::linker
