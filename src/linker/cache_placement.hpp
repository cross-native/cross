// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace cross::linker::cache {

using Address = std::uint64_t;
constexpr std::uint32_t fixed = UINT32_MAX;

struct Geometry {
    Address line;
    std::uint32_t sets;
    std::uint32_t ways;
};

struct Region {
    Address start;
    Address end;
};

struct Unit {
    Address address;
    Address size;
    Address alignment;
    std::uint32_t region;
};

struct Visit {
    // Byte offset in a unit, or an absolute address for a fixed visit.
    Address offset;
    std::uint32_t unit;
};

struct Window {
    std::vector<Visit> visits;
    double weight{1};
};

// The misses with the units at these addresses.
using Score = std::function<std::uint64_t(std::span<const Address>)>;

// One address per unit, in input order. The ends of the regions are exclusive.
std::vector<Address> place(Geometry geometry, std::span<const Region> regions, std::span<const Unit> units,
                           std::span<const Window> windows, const Score& score);

constexpr Address nowhere = UINT64_MAX;

struct KeptUnit {
    // Where an earlier link had the unit, or `nowhere`.
    Address address;
    Address size;
    Address alignment;
    // How often captures visited it. Units without visits give way.
    double visits;
};

// One address per unit. Units stay at their earlier addresses where they
// still fit, shifted by whole periods if the region moved that far. A
// visited unit that no longer fits takes the same place of another period;
// the others fill the gaps. The region uses what it needs from `region.start`
// upwards or, with `down`, from `region.end` downwards. An OPENING of so many
// bytes was there before, and may stay.
std::vector<Address> keep(Region region, bool down, Address period, std::span<const KeptUnit> units, Address opening);

} // namespace cross::linker::cache
