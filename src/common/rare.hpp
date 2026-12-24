// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <memory>
#include <utility>

namespace cross {

// Members that few objects of a type use, kept behind one pointer. Reading
// them through `->` finds empty ones where the object has none.
template <class Members>
class Rare {
public:
    Rare() = default;
    Rare(const Rare& other)
        requires std::is_copy_constructible_v<Members>
        : members_(other.members_ ? std::make_unique<Members>(*other.members_) : nullptr) {}
    Rare(Rare&&) noexcept = default;
    Rare& operator=(const Rare& other)
        requires std::is_copy_constructible_v<Members>
    {
        return *this = Rare(other);
    }
    Rare& operator=(Rare&&) noexcept = default;

    const Members* operator->() const {
        static const Members none{};
        return members_ ? members_.get() : &none;
    }
    // Those that the object has, or null.
    Members* get() { return members_.get(); }
    const Members* get() const { return members_.get(); }
    // Those of the object, which has them from now on.
    Members& edit() {
        if (!members_) members_ = std::make_unique<Members>();
        return *members_;
    }

private:
    std::unique_ptr<Members> members_;
};

} // namespace cross
