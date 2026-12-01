// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/input.hpp"

#include <fstream>
#include <iostream>
#include <iterator>
#include <map>

int main(int argc, char** argv) {
    if (argc != 3) return 1;
    std::ifstream stream(argv[1], std::ios::binary);
    std::vector<std::uint8_t> bytes(std::istreambuf_iterator<char>(stream), {});
    cross::Diagnostics diagnostics(std::cerr);
    const auto input = cross::linker::read_object(bytes, argv[1], {}, cross::linker::ElfRead::Relocatable,
                                                 cross::linker::BlockProfiles::Ignore,
                                                 std::stoul(argv[2]), diagnostics);
    if (!input) return 1;
    using Counts = std::map<std::string, unsigned>;
    std::map<std::string, Counts> counts;
    for (const auto& section : input->sections) {
        if (!section || (section->name != ".eh_frame" && section->name != ".pdr")) continue;
        if (section->data.empty()) continue;
        auto& count = counts[section->name][section->image_group];
        for (const auto& address : section->relocations) {
            const auto index = input->symbols.at(address.symbol.value).shndx;
            if (input->sections.at(index)->image_group != section->image_group) {
                std::cerr << section->name << ": record refers to another image group\n";
                return 1;
            }
            ++count;
        }
        if (section->name == ".pdr" && section->size != 32 * section->relocations.size()) return 1;
    }
    const Counts expected{{"", 1}, {"first", 2}, {"second", 1}};
    if (counts[".eh_frame"] != expected) return 1;
    if (input->object.machine == 8 && counts[".pdr"] != expected) return 1;
    return 0;
}
