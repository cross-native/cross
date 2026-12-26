// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace cross {

// For sparse lists. The allocation starts with the bounds, followed by
// contiguous elements. Iteration reads the bounds just once.
template<class T>
class CompactVector {
    struct alignas(std::size_t) alignas(T) Header {
        std::size_t size;
        std::size_t capacity;
    };
    Header* block_{};

    void release() noexcept {
        if (!block_) return;
        std::destroy_n(data(), block_->size);
        if constexpr (alignof(Header) > __STDCPP_DEFAULT_NEW_ALIGNMENT__)
            ::operator delete(block_, std::align_val_t{alignof(Header)});
        else
            ::operator delete(block_);
    }

public:
    using value_type = T;
    using iterator = T*;
    using const_iterator = const T*;

    CompactVector() = default;
    CompactVector(CompactVector&& other) noexcept
        : block_(std::exchange(other.block_, nullptr)) {}
    CompactVector(const CompactVector& other) : CompactVector() {
        reserve(other.size());
        if (block_) {
            std::uninitialized_copy_n(other.begin(), other.size(), begin());
            block_->size = other.size();
        }
    }
    CompactVector(std::initializer_list<T> list) : CompactVector() {
        reserve(list.size());
        for (const auto& item : list) push_back(item);
    }
    CompactVector(std::vector<T> list) : CompactVector() {
        reserve(list.size());
        for (auto& item : list) push_back(std::move(item));
    }
    ~CompactVector() { release(); }
    CompactVector& operator=(CompactVector other) noexcept {
        std::swap(block_, other.block_);
        return *this;
    }

    std::size_t size() const { return block_ ? block_->size : 0; }
    std::size_t capacity() const { return block_ ? block_->capacity : 0; }
    bool empty() const { return size() == 0; }
    T* data() { return block_ ? reinterpret_cast<T*>(block_ + 1) : nullptr; }
    const T* data() const { return block_ ? reinterpret_cast<const T*>(block_ + 1) : nullptr; }
    iterator begin() { return data(); }
    const_iterator begin() const { return data(); }
    iterator end() { return data() + size(); }
    const_iterator end() const { return data() + size(); }
    auto rbegin() { return std::make_reverse_iterator(end()); }
    auto rend() { return std::make_reverse_iterator(begin()); }
    auto rbegin() const { return std::make_reverse_iterator(end()); }
    auto rend() const { return std::make_reverse_iterator(begin()); }
    T& operator[](std::size_t i) { return data()[i]; }
    const T& operator[](std::size_t i) const { return data()[i]; }
    T& front() { return *begin(); }
    const T& front() const { return *begin(); }
    T& back() { return end()[-1]; }
    const T& back() const { return end()[-1]; }

    void reserve(std::size_t n) {
        if (n <= capacity()) return;
        if (n > (std::numeric_limits<std::size_t>::max() - sizeof(Header)) / sizeof(T))
            throw std::length_error("vector capacity");
        CompactVector next;
        const auto bytes = sizeof(Header) + n * sizeof(T);
        void* storage;
        if constexpr (alignof(Header) > __STDCPP_DEFAULT_NEW_ALIGNMENT__)
            storage = ::operator new(bytes, std::align_val_t{alignof(Header)});
        else
            storage = ::operator new(bytes);
        next.block_ = ::new (storage) Header{0, n};
        if (block_) {
            std::uninitialized_move_n(begin(), size(), next.begin());
            next.block_->size = size();
        }
        std::swap(block_, next.block_);
    }
    template<class... Args>
    T& emplace_back(Args&&... args) {
        if (size() == capacity()) {
            // An argument may refer to an element of the old allocation.
            T item(std::forward<Args>(args)...);
            if (size() > std::numeric_limits<std::size_t>::max() / 2)
                throw std::length_error("vector capacity");
            reserve(size() ? 2 * size() : 1);
            std::construct_at(end(), std::move(item));
        } else {
            std::construct_at(end(), std::forward<Args>(args)...);
        }
        return data()[block_->size++];
    }
    void push_back(const T& item) { emplace_back(item); }
    void push_back(T&& item) { emplace_back(std::move(item)); }
    void resize(std::size_t n) {
        reserve(n);
        while (size() < n) emplace_back();
        while (size() > n) pop_back();
    }
    void assign(std::size_t n, const T& value) {
        CompactVector result;
        result.reserve(n);
        while (result.size() < n) result.push_back(value);
        *this = std::move(result);
    }
    template<std::input_iterator It>
    void assign(It first, It last) {
        CompactVector result;
        for (; first != last; ++first) result.emplace_back(*first);
        *this = std::move(result);
    }
    void pop_back() { std::destroy_at(data() + --block_->size); }
    void clear() {
        if (!block_) return;
        std::destroy_n(data(), block_->size);
        block_->size = 0;
    }
    iterator erase(iterator first, iterator last) {
        if (first != last) {
            auto* tail = std::move(last, end(), first);
            std::destroy(tail, end());
            block_->size -= static_cast<std::size_t>(last - first);
        }
        return first;
    }
    iterator erase(iterator pos) { return erase(pos, pos + 1); }
    template<class It>
    iterator insert(iterator pos, It first, It last) {
        const auto offset = pos - begin();
        const auto old_size = size();
        for (; first != last; ++first) emplace_back(*first);
        std::rotate(begin() + offset, begin() + old_size, end());
        return begin() + offset;
    }
    friend bool operator==(const CompactVector& a, const CompactVector& b) {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin());
    }
};

template<class T, class Predicate>
void erase_if(CompactVector<T>& list, Predicate predicate) {
    list.erase(std::remove_if(list.begin(), list.end(), predicate), list.end());
}

// Only dense table indices, never source integers or byte offsets.
template<class Id>
class OptionalId {
    static constexpr auto none = std::numeric_limits<std::uint32_t>::max();
    Id id_{none};

public:
    using value_type = Id;
    OptionalId() = default;
    OptionalId(std::nullopt_t) {}
    OptionalId(Id id) : id_(id) {}
    OptionalId(std::optional<Id> id) : id_(id.value_or(Id{none})) {}
    bool has_value() const { return id_.value != none; }
    explicit operator bool() const { return has_value(); }
    operator std::optional<Id>() const {
        return has_value() ? std::optional<Id>(id_) : std::nullopt;
    }
    Id* operator->() { return &id_; }
    const Id* operator->() const { return &id_; }
    Id& operator*() { return id_; }
    const Id& operator*() const { return id_; }
    Id value_or(Id fallback) const { return has_value() ? id_ : fallback; }
    void reset() { id_.value = none; }
    friend bool operator==(OptionalId, OptionalId) = default;
    friend bool operator==(OptionalId a, Id b) { return a && *a == b; }
    friend bool operator==(OptionalId a, std::nullopt_t) { return !a; }
    friend bool operator==(OptionalId a, const std::optional<Id>& b) {
        return b ? a == *b : !a;
    }
};

// Rare records keep value semantics across function and instruction copies.
template<class T>
class BoxedOptional {
    std::unique_ptr<T> ptr_;

public:
    using value_type = T;
    BoxedOptional() = default;
    BoxedOptional(std::nullopt_t) {}
    BoxedOptional(T value) : ptr_(std::make_unique<T>(std::move(value))) {}
    BoxedOptional(std::optional<T> value)
        : ptr_(value ? std::make_unique<T>(std::move(*value)) : nullptr) {}
    BoxedOptional(const BoxedOptional& other)
        : ptr_(other ? std::make_unique<T>(*other) : nullptr) {}
    BoxedOptional(BoxedOptional&&) noexcept = default;
    BoxedOptional& operator=(BoxedOptional other) noexcept {
        ptr_ = std::move(other.ptr_);
        return *this;
    }
    bool has_value() const { return ptr_ != nullptr; }
    explicit operator bool() const { return has_value(); }
    T* operator->() { return ptr_.get(); }
    const T* operator->() const { return ptr_.get(); }
    T& operator*() { return *ptr_; }
    const T& operator*() const { return *ptr_; }
    void reset() { ptr_.reset(); }
    template<class... Args>
    T& emplace(Args&&... args) {
        ptr_ = std::make_unique<T>(std::forward<Args>(args)...);
        return *ptr_;
    }
    friend bool operator==(const BoxedOptional& a, std::nullopt_t) { return !a; }
    friend bool operator==(const BoxedOptional& a, const T& b) { return a && *a == b; }
    friend bool operator==(const BoxedOptional& a, const std::optional<T>& b) {
        return b ? a == *b : !a;
    }
    friend bool operator==(const BoxedOptional& a, const BoxedOptional& b) {
        return a ? b && *a == *b : !b;
    }
};

} // namespace cross
