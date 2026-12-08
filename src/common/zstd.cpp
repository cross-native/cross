// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "common/compression.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>

namespace cross {
namespace {

using Bytes = std::span<const std::uint8_t>;

unsigned bit_width(unsigned value) {
    return static_cast<unsigned>(std::bit_width(value));
}

std::uint64_t little(Bytes bytes) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i) value |= std::uint64_t{bytes[i]} << (8 * i);
    return value;
}

bool take(Bytes& input, std::size_t count, Bytes& bytes) {
    if (count > input.size()) return false;
    bytes = input.first(count);
    input = input.subspan(count);
    return true;
}

bool read(Bytes& input, unsigned count, std::uint64_t& value) {
    Bytes bytes;
    if (!take(input, count, bytes)) return false;
    value = little(bytes);
    return true;
}

unsigned extract(Bytes bytes, std::size_t start, unsigned count) {
    const auto shift = start % 8;
    const auto word = little(bytes.subspan(start / 8, (count + shift + 7) / 8));
    return static_cast<unsigned>((word >> shift) & ((std::uint64_t{1} << count) - 1));
}

class ReverseBits {
public:
    explicit ReverseBits(Bytes bytes) : bytes_(bytes) {
        if (valid()) remaining_ = (bytes.size() - 1) * 8 + bit_width(bytes.back()) - 1;
    }

    bool valid() const { return !bytes_.empty() && bytes_.back() != 0; }
    std::size_t remaining() const { return remaining_; }

    unsigned peek(unsigned count) const {
        const auto used = static_cast<unsigned>(std::min<std::size_t>(count, remaining_));
        return extract(bytes_, remaining_ - used, used) << (count - used);
    }

    unsigned get(unsigned count) {
        if (count > remaining_) {
            failed_ = true;
            return 0;
        }
        const auto value = peek(count);
        remaining_ -= count;
        return value;
    }

    bool finished() const { return !failed_ && remaining_ == 0; }
    bool failed() const { return failed_; }

private:
    Bytes bytes_;
    std::size_t remaining_{};
    bool failed_{};
};

// RFC 8878 section 4.1. Each table cell emits a symbol and describes
// the bit count and base of the next state.
struct FseEntry {
    unsigned symbol, bits, base;
};

struct FseTable {
    std::array<FseEntry, 512> entries{};
    unsigned log{};
    bool ready{};

    void build(std::span<const int> counts, unsigned accuracy) {
        log = accuracy;
        ready = true;
        const auto size = 1u << log;
        const auto step = size / 2 + size / 8 + 3;
        unsigned high = size;
        std::array<unsigned, 256> next{};
        for (unsigned symbol = 0; symbol < counts.size(); ++symbol) {
            const auto count = counts[symbol];
            if (count < 0) entries[--high].symbol = symbol;
            next[symbol] = static_cast<unsigned>(count < 0 ? 1 : count);
        }
        unsigned position = 0;
        for (unsigned symbol = 0; symbol < counts.size(); ++symbol) {
            for (int i = 0; i < counts[symbol]; ++i) {
                entries[position].symbol = symbol;
                do {
                    position = (position + step) & (size - 1);
                } while (position >= high);
            }
        }
        for (auto& entry : std::span(entries).first(size)) {
            const auto state = next[entry.symbol]++;
            entry.bits = log + 1 - bit_width(state);
            entry.base = (state << entry.bits) - size;
        }
    }

    bool read_counts(Bytes& bytes, unsigned symbols, unsigned max_log) {
        std::size_t position = 0;
        const auto get = [&](unsigned count) {
            const auto value = extract(bytes, position, count);
            position += count;
            return value;
        };
        if (bytes.empty()) return false;
        const auto accuracy = get(4) + 5;
        if (accuracy > max_log) return false;
        auto remaining = 1u << accuracy;
        std::array<int, 256> counts{};
        unsigned symbol = 0, present = 0;
        while (remaining) {
            if (symbol == symbols) return false;
            const auto width = bit_width(remaining + 1);
            if (position + width - 1 > bytes.size() * 8) return false;
            auto value = get(width - 1);
            const auto cutoff = (1u << width) - 2 - remaining;
            if (value >= cutoff) {
                if (position == bytes.size() * 8) return false;
                value += get(1) << (width - 1);
                if (value >= (1u << (width - 1))) value -= cutoff;
            }
            counts[symbol++] = static_cast<int>(value) - 1;
            if (value != 1) {
                ++present;
                remaining -= value ? value - 1 : 1;
                continue;
            }
            unsigned zeros;
            do {
                if (position + 2 > bytes.size() * 8) return false;
                zeros = get(2);
                if (zeros >= symbols - symbol) return false;
                symbol += zeros;
            } while (zeros == 3);
        }
        if (present < 2) return false;
        build(std::span(counts).first(symbol), accuracy);
        bytes = bytes.subspan((position + 7) / 8);
        return true;
    }

    bool select(Bytes& bytes, unsigned mode, const FseTable& predefined,
                unsigned symbols, unsigned max_log) {
        switch (mode) {
        case 0:
            *this = predefined;
            return true;
        case 1:
            if (bytes.empty() || bytes.front() >= symbols) return false;
            entries[0] = {bytes.front(), 0, 0};
            log = 0;
            ready = true;
            bytes = bytes.subspan(1);
            return true;
        case 2:
            return read_counts(bytes, symbols, max_log);
        default:
            return ready;
        }
    }
};

struct HuffmanEntry {
    std::uint8_t symbol{}, bits{};
};

class HuffmanTable {
public:
    bool read_tree(Bytes& bytes) {
        if (bytes.empty()) return false;
        const unsigned header = bytes.front();
        bytes = bytes.subspan(1);
        std::array<unsigned, 256> weights{};
        unsigned count = 0;
        Bytes description;
        if (header >= 128) {
            count = header - 127;
            if (!take(bytes, (count + 1) / 2, description)) return false;
            for (unsigned i = 0; i < count; ++i) {
                weights[i] = (description[i / 2] >> ((i & 1) ? 0 : 4)) & 15u;
            }
        } else {
            if (!take(bytes, header, description)) return false;
            FseTable table;
            if (!table.read_counts(description, 12, 6)) return false;
            ReverseBits bits(description);
            if (!bits.valid()) return false;
            std::array<unsigned, 2> state{bits.get(table.log), bits.get(table.log)};
            if (bits.failed()) return false;
            unsigned turn = 0;
            for (;;) {
                if (count >= 254) return false;
                const auto entry = table.entries[state[turn]];
                weights[count++] = entry.symbol;
                if (entry.bits > bits.remaining()) {
                    weights[count++] = table.entries[state[turn ^ 1]].symbol;
                    break;
                }
                state[turn] = entry.base + bits.get(entry.bits);
                turn ^= 1;
            }
        }

        std::array<unsigned, 12> sizes{};
        unsigned total = 0;
        for (const auto weight : std::span(weights).first(count)) {
            if (weight >= sizes.size()) return false;
            if (weight) total += 1u << (weight - 1);
            ++sizes[weight];
        }
        if (!total) return false;
        log_ = bit_width(total);
        if (log_ > 11) return false;
        const auto left = (1u << log_) - total;
        if (!std::has_single_bit(left)) return false;
        const auto last = bit_width(left);
        weights[count++] = last;
        ++sizes[last];
        if (sizes[1] < 2 || sizes[1] % 2) return false;

        unsigned start = 0;
        for (unsigned weight = 1; weight <= log_; ++weight) {
            const auto width = 1u << (weight - 1);
            const auto count_at_weight = sizes[weight];
            sizes[weight] = start;
            start += width * count_at_weight;
        }
        for (unsigned symbol = 0; symbol < count; ++symbol) {
            const auto weight = weights[symbol];
            if (!weight) continue;
            const auto width = 1u << (weight - 1);
            std::fill_n(entries_.begin() + sizes[weight], width, HuffmanEntry{
                static_cast<std::uint8_t>(symbol), static_cast<std::uint8_t>(log_ + 1 - weight)});
            sizes[weight] += width;
        }
        return true;
    }

    bool decode(Bytes bytes, std::span<std::uint8_t> result) const {
        ReverseBits bits(bytes);
        if (!log_ || !bits.valid()) return false;
        for (auto& byte : result) {
            const auto entry = entries_[bits.peek(log_)];
            byte = entry.symbol;
            bits.get(entry.bits);
            if (bits.failed()) return false;
        }
        return bits.finished();
    }

private:
    std::array<HuffmanEntry, 1u << 11> entries_{};
    unsigned log_{};
};

// The format's predefined distributions, in symbol order.
constexpr int literal_counts[]{
    4, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1,
    2, 2, 2, 2, 2, 2, 2, 2, 2, 3, 2, 1, 1, 1, 1, 1,
    -1, -1, -1, -1,
};
constexpr int offset_counts[]{
    1, 1, 1, 1, 1, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1,
};
constexpr int match_counts[]{
    1, 4, 3, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1,
    -1, -1, -1, -1, -1,
};
constexpr unsigned literal_bits[]{
    1, 1, 1, 1, 2, 2, 3, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
};
constexpr unsigned match_bits[]{
    1, 1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
};

template<std::size_t N>
constexpr std::array<unsigned, N> length_bases(unsigned first, const unsigned (&bits)[N]) {
    std::array<unsigned, N> bases{};
    for (std::size_t i = 0; i < N; ++i) {
        bases[i] = first;
        first += 1u << bits[i];
    }
    return bases;
}

constexpr auto literal_bases = length_bases(16, literal_bits);
constexpr auto match_bases = length_bases(35, match_bits);

unsigned length(ReverseBits& bits, unsigned code, unsigned plain, unsigned bias,
                const unsigned* widths, const unsigned* bases) {
    if (code < plain) return code + bias;
    return bases[code - plain] + bits.get(widths[code - plain]);
}

class Frame {
public:
    Frame(std::vector<std::uint8_t>& output, std::size_t limit)
        : output_(output), start_(output.size()), limit_(limit) {}

    bool decode(Bytes& bytes);

private:
    bool decode_literals(Bytes& block);
    bool decode_block(Bytes block, std::size_t space);
    std::uint64_t repeat(std::uint64_t value, unsigned literals);

    std::vector<std::uint8_t>& output_;
    std::size_t start_, limit_, block_max_{};
    std::uint64_t window_{};
    std::array<std::uint64_t, 3> offsets_{1, 4, 8};
    std::vector<std::uint8_t> literals_;
    HuffmanTable huffman_;
    FseTable literal_table_, offset_table_, match_table_;
};

bool Frame::decode_literals(Bytes& block) {
    if (block.empty()) return false;
    const unsigned type = block.front() & 3;
    const unsigned format = (block.front() >> 2) & 3;
    std::uint64_t header;
    Bytes bytes;
    if (type < 2) {
        const auto header_size = (format & 1) ? 2 + (format >> 1) : 1;
        if (!read(block, header_size, header)) return false;
        const auto size = static_cast<std::size_t>(header >> (header_size == 1 ? 3 : 4));
        if (size > block_max_ || !take(block, type == 1 ? 1 : size, bytes)) return false;
        if (type == 1) literals_.assign(size, bytes.front());
        else literals_.assign(bytes.begin(), bytes.end());
        return true;
    }
    const auto width = 10 + 4 * (format > 1 ? format - 1 : 0);
    if (!read(block, 3 + (width - 10) / 4, header)) return false;
    const auto size = static_cast<std::size_t>((header >> 4) & ((1u << width) - 1));
    const auto compressed = static_cast<std::size_t>(header >> (4 + width));
    if (size > block_max_ || !take(block, compressed, bytes)) return false;
    if (type == 2 && !huffman_.read_tree(bytes)) return false;
    literals_.resize(size);
    if (!format) return huffman_.decode(bytes, literals_);

    const auto segment = (size + 3) / 4;
    if (3 * segment > size) return false;
    std::array<std::uint64_t, 3> stream_sizes{};
    for (auto& stream_size : stream_sizes) {
        if (!read(bytes, 2, stream_size)) return false;
    }
    auto result = std::span(literals_);
    for (auto stream_size : stream_sizes) {
        Bytes stream;
        if (!take(bytes, static_cast<std::size_t>(stream_size), stream) ||
            !huffman_.decode(stream, result.first(segment))) return false;
        result = result.subspan(segment);
    }
    return huffman_.decode(bytes, result);
}

std::uint64_t Frame::repeat(std::uint64_t value, unsigned literals) {
    // A zero literal length shifts the repeated-offset codes by one.
    if (value <= 3) {
        const auto index = value - (literals != 0 ? 1 : 0);
        if (index < offsets_.size()) {
            const auto distance = offsets_[static_cast<std::size_t>(index)];
            for (auto i = static_cast<std::size_t>(index); i > 0; --i) offsets_[i] = offsets_[i - 1];
            return offsets_[0] = distance;
        }
        value = offsets_[0] - 1;
    } else {
        value -= 3;
    }
    offsets_[2] = offsets_[1];
    offsets_[1] = offsets_[0];
    return offsets_[0] = value;
}

bool Frame::decode_block(Bytes block, std::size_t space) {
    if (!decode_literals(block) || literals_.size() > space) return false;
    std::uint64_t count, tail;
    if (!read(block, 1, count)) return false;
    if (count >= 128) {
        if (!read(block, count == 255 ? 2 : 1, tail)) return false;
        count = count == 255 ? 0x7f00 + tail : ((count - 128) << 8) + tail;
    }
    auto unused = Bytes(literals_);
    const auto block_end = output_.size() + space;
    if (count) {
        static const auto predefined = [] {
            std::array<FseTable, 3> tables;
            tables[0].build(literal_counts, 6);
            tables[1].build(offset_counts, 5);
            tables[2].build(match_counts, 6);
            return tables;
        }();
        std::uint64_t modes;
        if (count > space / 3 || !read(block, 1, modes) || (modes & 3) ||
            !literal_table_.select(block, static_cast<unsigned>(modes >> 6), predefined[0], 36, 9) ||
            !offset_table_.select(block, static_cast<unsigned>((modes >> 4) & 3), predefined[1], 32, 8) ||
            !match_table_.select(block, static_cast<unsigned>((modes >> 2) & 3), predefined[2], 53, 9)) return false;

        ReverseBits bits(block);
        if (!bits.valid()) return false;
        auto lit_state = bits.get(literal_table_.log);
        auto off_state = bits.get(offset_table_.log);
        auto match_state = bits.get(match_table_.log);
        for (; count; --count) {
            const auto lit = literal_table_.entries[lit_state];
            const auto off = offset_table_.entries[off_state];
            const auto match = match_table_.entries[match_state];
            const auto value = (std::uint64_t{1} << off.symbol) + bits.get(off.symbol);
            const auto copy = length(bits, match.symbol, 32, 3, match_bits, match_bases.data());
            const auto raw = length(bits, lit.symbol, 16, 0, literal_bits, literal_bases.data());
            if (bits.failed() || raw > unused.size() || raw + copy > block_end - output_.size()) return false;
            output_.insert(output_.end(), unused.begin(), unused.begin() + raw);
            unused = unused.subspan(raw);
            const auto offset = repeat(value, raw);
            if (!offset || offset > window_ || offset > output_.size() - start_) return false;
            auto source = output_.size() - static_cast<std::size_t>(offset);
            for (unsigned i = 0; i < copy; ++i) {
                const auto byte = output_[source++];
                output_.push_back(byte);
            }

            if (count > 1) {
                lit_state = lit.base + bits.get(lit.bits);
                match_state = match.base + bits.get(match.bits);
                off_state = off.base + bits.get(off.bits);
            }
        }
        if (!bits.finished()) return false;
    } else if (!block.empty()) {
        return false;
    }
    if (unused.size() > block_end - output_.size()) return false;
    output_.insert(output_.end(), unused.begin(), unused.end());
    return true;
}

// Low 32 bits of XXH64 with seed zero, as stored in a Zstandard frame.
std::uint32_t checksum(Bytes bytes) {
    constexpr std::uint64_t prime1 = 11400714785074694791ull;
    constexpr std::uint64_t prime2 = 14029467366897019727ull;
    constexpr std::uint64_t prime3 = 1609587929392839161ull;
    constexpr std::uint64_t prime4 = 9650029242287828579ull;
    constexpr std::uint64_t prime5 = 2870177450012600261ull;
    const auto mix = [](std::uint64_t value, std::uint64_t lane) {
        return std::rotl(value + lane * prime2, 31) * prime1;
    };
    const auto size = bytes.size();
    std::uint64_t hash = prime5;
    if (size >= 32) {
        std::array<std::uint64_t, 4> lanes{prime1 + prime2, prime2, 0, 0 - prime1};
        do {
            for (auto& lane : lanes) {
                lane = mix(lane, little(bytes.first(8)));
                bytes = bytes.subspan(8);
            }
        } while (bytes.size() >= 32);
        hash = std::rotl(lanes[0], 1) + std::rotl(lanes[1], 7) + std::rotl(lanes[2], 12) + std::rotl(lanes[3], 18);
        for (auto lane : lanes) hash = (hash ^ mix(0, lane)) * prime1 + prime4;
    }
    hash += size;
    while (bytes.size() >= 8) {
        hash ^= mix(0, little(bytes.first(8)));
        hash = std::rotl(hash, 27) * prime1 + prime4;
        bytes = bytes.subspan(8);
    }
    if (bytes.size() >= 4) {
        hash ^= little(bytes.first(4)) * prime1;
        hash = std::rotl(hash, 23) * prime2 + prime3;
        bytes = bytes.subspan(4);
    }
    for (auto byte : bytes) {
        hash ^= byte * prime5;
        hash = std::rotl(hash, 11) * prime1;
    }
    hash ^= hash >> 33;
    hash *= prime2;
    hash ^= hash >> 29;
    hash *= prime3;
    return static_cast<std::uint32_t>(hash ^ (hash >> 32));
}

bool Frame::decode(Bytes& bytes) {
    std::uint64_t descriptor, value;
    if (!read(bytes, 1, descriptor) || (descriptor & 8)) return false;
    const bool single = (descriptor & 32) != 0;
    if (!single) {
        if (!read(bytes, 1, value)) return false;
        const auto base = std::uint64_t{1} << (10 + (value >> 3));
        window_ = base + (base / 8) * (value & 7);
    }
    constexpr unsigned dictionary_sizes[]{0, 1, 2, 4};
    if (!read(bytes, dictionary_sizes[descriptor & 3], value) || value) return false;
    const auto size_code = descriptor >> 6;
    const unsigned size_bytes = size_code ? 1u << size_code : unsigned(single);
    if (!read(bytes, size_bytes, value)) return false;
    if (size_bytes == 2) value += 256;
    if (size_bytes && value > limit_ - start_) return false;
    if (size_bytes) limit_ = start_ + static_cast<std::size_t>(value);
    if (single) window_ = value;
    block_max_ = static_cast<std::size_t>(std::min<std::uint64_t>(window_, 128 * 1024));

    std::uint64_t block_header;
    do {
        if (!read(bytes, 3, block_header)) return false;
        const auto type = (block_header >> 1) & 3;
        const auto size = static_cast<std::size_t>(block_header >> 3);
        auto space = limit_ - output_.size();
        Bytes block;
        if (type == 3 || size > block_max_ ||
            !take(bytes, type == 1 ? 1 : size, block)) return false;
        if (type == 2) {
            if (!decode_block(block, std::min(space, block_max_))) return false;
        } else {
            if (size > space) return false;
            if (type == 1) output_.insert(output_.end(), size, block.front());
            else output_.insert(output_.end(), block.begin(), block.end());
        }
    } while (!(block_header & 1));

    if (size_bytes && output_.size() != limit_) return false;
    if (descriptor & 4) {
        if (!read(bytes, 4, value) || value != checksum(Bytes(output_).subspan(start_))) return false;
    }
    return true;
}

bool frames(Bytes input, std::size_t limit, std::vector<std::uint8_t>& output) {
    output.clear();
    if (input.empty()) return false;
    while (!input.empty()) {
        std::uint64_t magic, skip;
        if (!read(input, 4, magic)) return false;
        if ((magic & 0xfffffff0) == 0x184d2a50) {
            if (!read(input, 4, skip) || skip > input.size()) return false;
            input = input.subspan(static_cast<std::size_t>(skip));
        } else if (magic != 0xfd2fb528 || !Frame(output, limit).decode(input)) {
            return false;
        }
    }
    return true;
}

} // namespace

bool inflate_zstd(Bytes input, std::uint64_t size, std::vector<std::uint8_t>& output) {
    return size <= output.max_size() && frames(input, static_cast<std::size_t>(size), output) &&
           output.size() == size;
}

bool inflate_zstd_frames(Bytes input, std::vector<std::uint8_t>& output) {
    return frames(input, output.max_size(), output);
}

} // namespace cross
