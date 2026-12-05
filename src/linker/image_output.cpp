// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/link.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <fstream>
#include <limits>
#include <numeric>
#include <tuple>

namespace cross::linker {
namespace {

using Bytes = std::vector<std::uint8_t>;
using Format = script::Image::Format;
using Expr = script::Expression;
using Order = script::SymbolTable::Order;

bool matches_any(const std::vector<std::string>& patterns, std::string_view name) {
    return std::ranges::any_of(patterns, [&](const auto& pattern) { return script::glob_match(pattern, name); });
}

bool selected(const std::vector<std::string>& patterns, std::string_view name) {
    return patterns.empty() || matches_any(patterns, name);
}

bool write_bytes(const std::filesystem::path& path, const Bytes& data, Diagnostics& diagnostics) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!data.empty()) {
        file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
    file.close();
    if (file) return true;
    diagnostics.command_error("cannot write '" + path.string() + "'");
    return false;
}

std::uint64_t cic_6102(std::span<const std::uint8_t> data) {
    constexpr std::uint32_t seed = 0xf8ca4ddc;
    std::uint32_t sum = seed, carry = seed, bits = seed, rotated = seed, mix = seed, total = seed;
    for (std::size_t i = 0; i < data.size(); i += 4) {
        std::uint32_t word = 0;
        for (auto byte : data.subspan(i, 4)) word = (word << 8U) | byte;
        sum += word;
        carry += sum < word;
        bits ^= word;
        const auto rotation = std::rotl(word, static_cast<int>(word & 31U));
        rotated += rotation;
        mix ^= mix > word ? rotation : sum ^ word;
        total += rotated ^ word;
    }
    return (std::uint64_t{sum ^ carry ^ bits} << 32U) | (rotated ^ mix ^ total);
}

bool uses_checksum(const Expr& expression) {
    return (expression.kind == Expr::Kind::Function && expression.name == "checksum") ||
           std::ranges::any_of(expression.operands, [](const auto& child) { return uses_checksum(*child); });
}

} // namespace

struct Link::OutputState {
    struct Row {
        std::string name;
        std::uint64_t address{};
        std::uint64_t size{};
        unsigned binding{};
        unsigned type{};
    };
    using Rows = std::vector<Row>;
    struct Cursor {
        const Rows* rows{};
        std::size_t index{};
        std::size_t offset{};
        const Row* candidate{};
        const Row* row() const { return rows ? &(*rows)[index] : candidate; }
    };
    struct Patch {
        const script::Emit* field;
        Cursor cursor;
    };

    explicit OutputState(Link& link) : link(link) {}

    Link& link;
    std::map<std::string, std::unique_ptr<Link>> scopes;
    std::set<std::string_view> images;
    std::map<std::string, Rows> tables;
    std::map<std::string, std::uint64_t> labels;
    std::map<std::string, std::map<std::size_t, std::uint64_t>> indexed_labels;
    Bytes bytes;
    std::vector<Patch> patches;
    Cursor cursor;
    bool checksumming{};

    bool fail(SourceLocation location, std::string_view message) {
        link.diagnostics_.error(location, message);
        return false;
    }

    std::optional<Value> bad(const Expr& expression, std::string_view message) {
        fail(expression.location, message);
        return {};
    }

    std::optional<Value> eval(const Expr& expression) {
        // Evaluate with the same integer operators as layout expressions.
        link.output_state_ = this;
        link.final_ = true;
        const auto value = link.evaluate(expression);
        link.output_state_ = nullptr;
        return value;
    }

    std::optional<std::string_view> string(const Expr& expression) {
        if (expression.kind == Expr::Kind::String) return expression.name;
        if (expression.kind == Expr::Kind::Symbol && expression.name == "name") {
            if (const auto* row = cursor.row()) return row->name;
        }
        bad(expression, "expected a string or symbol name");
        return {};
    }

    std::optional<std::string_view> record_name(const Expr& at, std::uint64_t limit) {
        if (!cursor.rows) {
            bad(at, "name compression requires a records block");
            return {};
        }
        return std::string_view(cursor.row()->name).substr(0, limit);
    }

    std::optional<std::size_t> prefix(const Expr& at, std::uint64_t block, std::uint64_t limit) {
        const auto name = record_name(at, limit);
        if (!name) return {};
        if (block == 0) {
            bad(at, "record block size must be positive");
            return {};
        }
        if (cursor.index % block == 0) return 0;
        const auto previous = std::string_view((*cursor.rows)[cursor.index - 1].name).substr(0, limit);
        return std::ranges::mismatch(*name, previous).in1 - name->begin();
    }

    std::optional<Value> checksum(const Expr& expression) {
        if (!checksumming) return bad(expression, "checksum requires a fixed-width output field");
        const auto& algorithm = *expression.operands[0];
        if (algorithm.kind != Expr::Kind::Symbol)
            return bad(algorithm, "expected a checksum algorithm name");
        const auto lo = link.evaluate(*expression.operands[1]);
        const auto hi = link.evaluate(*expression.operands[2]);
        if (!lo || !hi) return {};
        if (lo->value > hi->value || hi->value > bytes.size())
            return bad(expression, "checksum range is outside the output");
        const auto data = std::span<const std::uint8_t>(bytes).subspan(lo->value, hi->value - lo->value);
        if (algorithm.name == "sum32") {
            return Value{std::accumulate(data.begin(), data.end(), std::uint32_t{})};
        }
        if (algorithm.name == "crc32") {
            std::uint32_t crc = ~std::uint32_t{};
            for (const auto byte : data) {
                crc ^= byte;
                for (unsigned i = 0; i < 8; ++i)
                    crc = (crc >> 1U) ^ (0xedb88320U & (0U - (crc & 1U)));
            }
            return Value{~crc};
        }
        if (algorithm.name == "n64_6102") {
            if (data.size() != 0x100000 || lo->value % 4 != 0)
                return bad(expression, "n64_6102 needs a word-aligned 1 MiB range");
            return Value{cic_6102(data)};
        }
        return bad(algorithm, "unknown checksum algorithm '" + algorithm.name + "'");
    }

    std::optional<Value> expression(const Expr& expr) {
        const auto& name = expr.name;
        if (expr.kind == Expr::Kind::Function) {
            if (name == "checksum") return checksum(expr);
            if (name == "matches") {
                const auto pattern = string(*expr.operands[0]);
                if (!pattern) return {};
                if (!cursor.row()) return bad(expr, "matches requires a symbol record");
                return Value{script::glob_match(*pattern, cursor.row()->name)};
            }
            if (name == "prefix") {
                const auto block = link.evaluate(*expr.operands[0]);
                const auto limit = link.evaluate(*expr.operands[1]);
                if (!block || !limit) return {};
                if (const auto keep = prefix(expr, block->value, limit->value)) return Value{*keep};
                return {};
            }
            return bad(expr, "unknown output function '" + name + "'");
        }
        if (expr.kind == Expr::Kind::Index) {
            const auto index = link.evaluate(*expr.operands[0]);
            if (!index) return {};
            if (const auto group = indexed_labels.find(name); group != indexed_labels.end()) {
                if (const auto found = group->second.find(index->value); found != group->second.end())
                    return Value{found->second};
            }
            return bad(expr, "unknown indexed output label '" + name + "'");
        }
        if (expr.kind != Expr::Kind::Symbol) return bad(expr, "expected an integer expression");
        if (name == ".p") return Value{cursor.offset};
        if (const auto* row = cursor.row()) {
            if (name == "address") return Value{row->address};
            if (name == "size") return Value{row->size};
            if (name == "binding") return Value{row->binding};
            if (name == "type") return Value{row->type};
            if (name == "index" && cursor.rows) return Value{cursor.index};
        }
        if (const auto label = labels.find(name); label != labels.end()) return Value{label->second};
        if (const auto value = link.image_values_.find(name); value != link.image_values_.end()) return Value{value->second.value};
        if (const auto split = name.find('.'); split != std::string::npos) {
            if (const auto table = tables.find(name.substr(0, split)); table != tables.end()) {
                const auto field = std::string_view(name).substr(split + 1);
                const auto& rows = table->second;
                if (field == "count") return Value{rows.size()};
                if (field == "first") return Value{rows.empty() ? 0 : rows.front().address};
                if (field == "last") return Value{rows.empty() ? 0 : rows.back().address};
            }
        }
        if (const auto* symbol = link.find(name); symbol && symbol->defined()) return link.image_symbol(expr);
        return bad(expr, "unknown output value '" + name + "'");
    }

    bool make_table(const script::SymbolTable& table) {
        if (tables.contains(table.name)) return fail(table.location, "duplicate symbol table '" + table.name + "'");
        const auto low = table.low ? eval(*table.low) : std::optional<Value>{Value{0}};
        const auto high = table.high ? eval(*table.high) : std::optional<Value>{Value{UINT64_MAX}};
        if (!low || !high) return false;
        if (table.high && low->value > high->value) return fail(table.location, "invalid symbol address range");
        Rows rows;
        const auto add = [&](std::string_view name, std::uint64_t value, std::uint64_t size,
                             unsigned binding, unsigned type, bool undefined, std::string_view section,
                             std::uint64_t flags) {
            if (name.empty() || type == elf::stt_file || type == elf::stt_section ||
                table.undefined != undefined || value < low->value || (table.high && value >= high->value) ||
                (table.code && !(flags & elf::shf_execinstr)) ||
                !selected(table.sections, section) || !selected(table.include, name) ||
                matches_any(table.exclude, name)) return;
            Row row{std::string(name), value, size, binding, type};
            if (table.where) {
                cursor.candidate = &row;
                const auto include = eval(*table.where);
                cursor.candidate = nullptr;
                if (!include || !include->value) return;
            }
            rows.push_back(std::move(row));
        };
        if (table.inputs) {
            if (!link.read_input_symbols(table, [&](const FileSymbol& entry, const InputSection* section) {
                add(entry.name, entry.value, entry.size, entry.binding, entry.type, entry.shndx == 0,
                    section ? std::string_view(section->name) : std::string_view{}, section ? section->flags : 0);
            })) return false;
        } else {
            const auto linked = [&](Link& source, bool select_image) {
                const auto sections = source.emitted_sections();
                std::uint32_t first_global = 0;
                for (const auto& entry : source.executable_symbols(sections, first_global)) {
                    const auto* section = entry.section > 0 && entry.section <= sections.size() ?
                                          sections[entry.section - 1] : nullptr;
                    if (select_image && !selected(table.from, section ? std::string_view(section->image) :
                                                                        std::string_view{})) continue;
                    add(entry.name, entry.value, entry.size, entry.binding, entry.type, entry.section == 0,
                        section ? std::string_view(section->name) : std::string_view{}, section ? section->flags : 0);
                }
            };
            if (link.target_) linked(link, true);
            for (const auto& [name, source] : scopes) {
                if (selected(table.from, name)) linked(*source, false);
            }
        }
        if (link.diagnostics_.errors()) return false;
        if (table.sort == Order::Name) {
            std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
                return a.name < b.name;
            });
        } else if (table.sort == Order::Address) {
            std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
                return std::tie(a.address, a.name) < std::tie(b.address, b.name);
            });
        }
        if (table.prefer && table.unique == Order::Input)
            return fail(table.location, "prefer requires unique");
        if (table.unique != Order::Input) {
            std::map<std::string_view, std::size_t> names;
            std::map<std::uint64_t, std::size_t> addresses;
            std::vector<std::uint64_t> rank(rows.size());
            std::vector<bool> keep(rows.size(), true);
            for (std::size_t i = 0; i < rows.size(); ++i) {
                if (table.prefer) {
                    cursor.candidate = &rows[i];
                    const auto value = eval(*table.prefer);
                    cursor.candidate = nullptr;
                    if (!value) return false;
                    rank[i] = value->value;
                }
                const auto update = [&](auto& winners, auto key) {
                    const auto [it, inserted] = winners.try_emplace(key, i);
                    if (inserted) return;
                    if (rank[i] > rank[it->second]) {
                        keep[it->second] = false;
                        it->second = i;
                    } else {
                        keep[i] = false;
                    }
                };
                if (table.unique == Order::Name) update(names, std::string_view(rows[i].name));
                else update(addresses, rows[i].address);
            }
            Rows filtered;
            for (std::size_t i = 0; i < rows.size(); ++i) {
                if (keep[i]) filtered.push_back(std::move(rows[i]));
            }
            rows = std::move(filtered);
        }
        if (table.gaps) {
            if (table.sort != Order::Address || table.unique != Order::Address)
                return fail(table.location, "gaps requires sort(address) and unique(address)");
            const auto fallback = eval(*table.gaps);
            if (!fallback) return false;
            Rows covered;
            for (auto& row : rows) {
                if (!covered.empty()) {
                    const auto& prev = covered.back();
                    if (prev.size != 0 && row.address - prev.address > prev.size)
                        covered.push_back(Row{"", prev.address + prev.size});
                }
                covered.push_back(std::move(row));
            }
            if (!covered.empty()) {
                const auto& last = covered.back();
                const auto length = last.size ? last.size : fallback->value;
                if (length > UINT64_MAX - last.address)
                    return fail(table.location, "terminal symbol address overflows");
                covered.push_back(Row{"", last.address + length});
            }
            rows = std::move(covered);
        }
        tables.emplace(table.name, std::move(rows));
        return true;
    }

    bool make_scope(const script::LinkScope& scope) {
        if (scopes.contains(scope.name)) return fail(scope.location, "duplicate link '" + scope.name + "'");
        auto options = link.options_;
        options.inputs.clear();
        bool has_inputs = false;
        for (const auto& input : link.options_.inputs) {
            if (input.kind == Input::Kind::Format) {
                options.inputs.push_back(input);
            } else if (input.group == scope.name) {
                options.inputs.push_back(input);
                has_inputs = true;
            }
        }
        if (!has_inputs) return fail(scope.location, "link '" + scope.name + "' has no inputs");
        const auto parent = scope.location.file ? scope.location.file->path.parent_path() : std::filesystem::path{};
        options.script = parent / scope.layout;
        options.script_position = options.inputs.size();
        options.output.clear();
        options.image_outputs.clear();
        options.link_maps.clear();
        options.map.reset();
        options.executable_output = false;
        if (options.profile_link) {
            if (scope.name != *options.profile_link) {
                options.sample_profile.reset();
                options.temporal_profile.reset();
                options.section_order.reset();
                options.stable_order = {};
                options.icache_map.reset();
                options.print_icache_map.reset();
                options.icache_traces.clear();
            }
            options.profile_link.reset();
        }
        if (scope.entry) options.entry = scope.entry;
        options.gc_sections |= scope.gc;
        for (const auto& root : scope.roots) {
            const auto found = tables.find(root);
            if (found == tables.end()) return fail(scope.location, "unknown root table '" + root + "'");
            for (const auto& row : found->second) if (!row.name.empty()) options.undefined.push_back(row.name);
        }
        std::vector<std::string> definitions;
        for (const auto& [name, value] : scope.definitions) {
            const auto number = eval(*value);
            if (!number) return false;
            definitions.push_back(name + "=" + std::to_string(number->value));
        }
        auto child = std::make_unique<Link>(options, link.lookup_, link.diagnostics_);
        child->scoped_ = true;
        if (!options.icache_traces.empty()) {
            child->exports_to_scope_ = std::ranges::any_of(link.script_.commands, [&](const auto& command) {
                const auto* consumer = std::get_if<script::LinkScope>(&command);
                return consumer && std::ranges::find(consumer->imports, scope.name) != consumer->imports.end();
            });
        }
        for (const auto& name : scope.imports) {
            const auto found = scopes.find(name);
            if (found != scopes.end()) {
                child->imports_.push_back({name, found->second.get(), {}});
            } else if (images.contains(name)) {
                child->imports_.push_back({name, &link, name});
            } else {
                return fail(scope.location, "unknown prior link or image '" + name + "'");
            }
        }
        if (!child->run(definitions)) return false;
        scopes.emplace(scope.name, std::move(child));
        return true;
    }

    bool grow(std::uint64_t count, std::uint8_t byte, SourceLocation at) {
        if (count > bytes.max_size() - bytes.size()) return fail(at, "output size overflows");
        try {
            bytes.resize(bytes.size() + static_cast<std::size_t>(count), byte);
        } catch (const std::bad_alloc&) {
            return fail(at, "cannot allocate output contents");
        }
        return true;
    }

    bool append(std::string_view text, SourceLocation at) {
        if (text.empty()) return true;
        const auto offset = bytes.size();
        if (!grow(text.size(), 0, at)) return false;
        std::copy(text.begin(), text.end(), bytes.begin() + static_cast<std::ptrdiff_t>(offset));
        return true;
    }

    bool append_sections(const script::Emit& emit) {
        const auto scope = scopes.find(emit.name);
        const auto image = scope == scopes.end() ? std::optional<std::string_view>{emit.name} : std::nullopt;
        if (image && !link.image_values_.contains(emit.name + ".start_p"))
            return fail(emit.location, "unknown image or link '" + emit.name + "'");
        auto& source = scope == scopes.end() ? link : *scope->second;
        auto sections = source.emitted_sections(image);
        std::erase_if(sections, [&](auto* section) {
            return section->nobits() || !section->alloc() || section->size == 0 ||
                   !selected(emit.patterns, section->name);
        });
        std::stable_sort(sections.begin(), sections.end(), [](auto* a, auto* b) {
            return a->load_address < b->load_address;
        });
        auto end = sections.empty() ? 0 : sections.front()->load_address;
        for (const auto* section : sections) {
            if (section->load_address < end || section->size > UINT64_MAX - section->load_address)
                return fail(emit.location, "overlapping or overflowing section '" + section->name + "'");
            if (!grow(section->load_address - end, 0, emit.location) ||
                !append(std::string_view(reinterpret_cast<const char*>(section->data.data()), section->data.size()),
                        emit.location)) return false;
            end = section->load_address + section->size;
        }
        return true;
    }

    bool emit_body(const std::vector<script::Emit>& body) {
        using Kind = script::Emit::Kind;
        for (const auto& emit : body) {
            cursor.offset = bytes.size();
            if (emit.kind == Kind::Integer) {
                patches.push_back({&emit, cursor});
                if (!grow(emit.width, 0, emit.location)) return false;
                continue;
            }
            if (emit.kind == Kind::Mark) {
                const bool inserted = cursor.rows ? indexed_labels[emit.name].emplace(cursor.index, bytes.size()).second
                                                  : labels.emplace(emit.name, bytes.size()).second;
                if (!inserted) return fail(emit.location, "duplicate output label '" + emit.name + "'");
                continue;
            }
            if (emit.kind == Kind::Sections) {
                if (!append_sections(emit)) return false;
                continue;
            }
            if (emit.kind == Kind::Records) {
                const auto table = tables.find(emit.name);
                if (table == tables.end()) return fail(emit.location, "unknown symbol table '" + emit.name + "'");
                const auto stride = emit.args.empty() ? std::optional<Value>{Value{1}} : eval(*emit.args[0]);
                if (!stride) return false;
                if (stride->value == 0) return fail(emit.location, "record stride must be positive");
                cursor.rows = &table->second;
                for (std::size_t i = 0; i < cursor.rows->size();) {
                    cursor.index = i;
                    if (!emit_body(emit.body)) return false;
                    if (stride->value >= cursor.rows->size() - i) break;
                    i += stride->value;
                }
                cursor.rows = nullptr;
                continue;
            }
            if (emit.kind == Kind::Text) {
                const auto value = string(*emit.args[0]);
                if (!value) return false;
                auto text = *value;
                if (emit.args.size() == 2) {
                    const auto limit = eval(*emit.args[1]);
                    if (!limit) return false;
                    text = text.substr(0, limit->value);
                }
                if (!append(text, emit.location)) return false;
                continue;
            }
            const auto value = eval(*emit.args[0]);
            if (!value) return false;
            std::uint64_t extra = 0;
            if (emit.args.size() == 2 && emit.kind != Kind::Assert) {
                const auto argument = eval(*emit.args[1]);
                if (!argument) return false;
                extra = argument->value;
            }
            if (emit.kind == Kind::Assert) {
                const auto message = string(*emit.args[1]);
                if (!message) return false;
                if (!value->value) return fail(emit.location, *message);
            } else if (emit.kind == Kind::Fill || emit.kind == Kind::Pad) {
                auto size = value->value;
                if (emit.kind == Kind::Pad) {
                    if (size < bytes.size()) return fail(emit.location, "padding target is behind the output position");
                    size -= bytes.size();
                }
                if (extra > UINT8_MAX) return fail(emit.location, "fill byte does not fit in 8 bits");
                if (!grow(size, static_cast<std::uint8_t>(extra), emit.location)) return false;
            } else if (emit.kind == Kind::Suffix) {
                const auto keep = prefix(*emit.args[0], value->value, extra);
                const auto name = record_name(*emit.args[0], extra);
                if (!keep || !name || !append(name->substr(*keep), emit.location)) return false;
            } else {
                char digits[32];
                const auto [end, error] = std::to_chars(digits, digits + sizeof digits, value->value,
                                                       emit.kind == Kind::Hex ? 16 : 10);
                const std::string_view text(digits, end);
                if (error != std::errc{} ||
                    (extra > text.size() && !grow(extra - text.size(), '0', emit.location)) ||
                    !append(text, emit.location)) return false;
            }
        }
        return true;
    }

    bool render(const script::Output& output, const std::filesystem::path& path) {
        bytes.clear();
        patches.clear();
        labels.clear();
        indexed_labels.clear();
        cursor = {};
        if (!emit_body(output.body)) return false;
        for (bool checksum : {false, true}) {
            checksumming = checksum;
            for (const auto& patch : patches) {
                const auto& emit = *patch.field;
                if (uses_checksum(*emit.args[0]) != checksum) continue;
                cursor = patch.cursor;
                const auto value = eval(*emit.args[0]);
                if (!value) return false;
                const auto bits = emit.width * 8U;
                if (bits != 64 && value->value >> bits != 0)
                    return fail(emit.location, "integer does not fit in output field");
                for (unsigned i = 0; i < emit.width; ++i) {
                    const auto shift = (emit.big_endian ? emit.width - 1 - i : i) * 8U;
                    bytes[cursor.offset + i] = static_cast<std::uint8_t>(value->value >> shift);
                }
            }
        }
        checksumming = false;
        cursor = {};
        return write_bytes(path, bytes, link.diagnostics_);
    }
};

std::optional<Link::Value> Link::evaluate_output(const script::Expression& expression) {
    return output_state_->expression(expression);
}

bool Link::run_output_script(bool linked) {
    OutputState state(*this);
    std::map<std::string, std::vector<const std::filesystem::path*>> requested;
    std::set<FileIdentity> inputs;
    const auto protect = [&](const std::filesystem::path& path) {
        if (const auto id = file_identity(path)) inputs.insert(*id);
    };
    if (options_.script) protect(*options_.script);
    for (const auto& input : options_.inputs) protect(input.name);
    for (const auto& file : files_) protect(file->path);
    for (const auto& command : script_.commands) {
        if (const auto* scope = std::get_if<script::LinkScope>(&command)) {
            const auto parent = scope->location.file ? scope->location.file->path.parent_path() :
                                                       std::filesystem::path{};
            protect(parent / scope->layout);
        }
    }
    // Existing destinations have an identity, including across hard links.
    // For a new file, resolve aliases in the existing part of its path.
    std::map<FileIdentity, std::string> existing;
    std::map<std::filesystem::path, std::filesystem::path> directories;
    std::map<std::filesystem::path, std::string> destinations;
    const auto reserve = [&](const std::filesystem::path& path, const std::string& name) {
        if (const auto id = file_identity(path)) {
            const auto [it, inserted] = existing.try_emplace(*id, name);
            return inserted || it->second == name;
        }
        std::error_code error;
        auto absolute = std::filesystem::absolute(path, error);
        if (error) absolute = path;
        const auto parent = absolute.parent_path();
        const auto [directory, first] = directories.try_emplace(parent);
        if (first) {
            directory->second = std::filesystem::weakly_canonical(parent, error);
            if (error) directory->second = parent.lexically_normal();
        }
        const auto key = (directory->second / absolute.filename()).lexically_normal();
        const auto [it, inserted] = destinations.try_emplace(key, name);
        return inserted || it->second == name;
    };
    const auto claim = [&](const std::filesystem::path& path, const std::string& name) {
        if (!reserve(path, name)) {
            diagnostics_.command_error("several outputs use '" + path.string() + "'");
            return false;
        }
        if (const auto id = file_identity(path); id && inputs.contains(*id)) {
            diagnostics_.command_error("input file is the same as output '" + path.string() + "'");
            return false;
        }
        return true;
    };
    if (options_.executable_output) reserve(options_.output, {});
    if (options_.map && *options_.map != "-" && !claim(*options_.map, "-Map")) return false;
    for (const auto& [name, path] : options_.image_outputs) {
        if (!claim(path, name)) return false;
        requested[name].push_back(&path);
    }
    std::map<std::string, std::vector<const std::filesystem::path*>> maps;
    for (const auto& [name, path] : options_.link_maps) {
        if (path != "-" && !claim(path, "-Map " + name)) return false;
        maps[name].push_back(&path);
    }
    std::set<std::string> declared;
    std::set<std::string_view> groups;
    for (const auto& command : script_.commands) {
        const std::string* name = nullptr;
        SourceLocation location;
        if (const auto* output = std::get_if<script::Output>(&command)) {
            name = &output->name;
            location = output->location;
        } else if (const auto* image = std::get_if<script::Image>(&command); image && !image->end) {
            name = &image->name;
            location = image->location;
        } else if (const auto* scope = std::get_if<script::LinkScope>(&command)) {
            groups.insert(scope->name);
            name = &scope->name;
            location = scope->location;
        }
        if (name && !declared.insert(*name).second)
            return state.fail(location, "duplicate output '" + *name + "'");
    }
    for (const auto& input : options_.inputs) {
        if (!linked && !groups.empty() && !groups.contains(input.group) && input.kind != Input::Kind::Format) {
            diagnostics_.command_error("input '" + input.name + "' has no link scope");
            return false;
        }
    }
    for (const auto& [name, path] : requested) {
        if (declared.contains(name)) continue;
        diagnostics_.command_error("unknown image '" + name + "' in -o");
        return false;
    }
    for (const auto& [name, paths] : maps) {
        if (groups.contains(name)) continue;
        diagnostics_.command_error("unknown link scope '" + name + "' in -Map");
        return false;
    }
    for (const auto& command : script_.commands) {
        if (const auto* scope = std::get_if<script::LinkScope>(&command)) {
            if (!state.make_scope(*scope)) return false;
            auto& child = *state.scopes.at(scope->name);
            std::set<FileIdentity> scope_inputs;
            for (const auto& file : child.files_) {
                if (const auto id = file_identity(file->path)) scope_inputs.insert(*id);
            }
            const auto safe = [&](const std::filesystem::path& path) {
                if (const auto id = file_identity(path); id && scope_inputs.contains(*id))
                    return state.fail(scope->location, "input file is the same as output '" + path.string() + "'");
                return true;
            };
            if (const auto paths = requested.find(scope->name); paths != requested.end()) {
                for (const auto* path : paths->second) {
                    if (!safe(*path) || !child.write_executable(*path)) return false;
                }
            }
            if (const auto paths = maps.find(scope->name); paths != maps.end()) {
                for (const auto* path : paths->second) {
                    if (*path != "-" && !safe(*path)) return false;
                    child.write_map(*path);
                    if (diagnostics_.errors()) return false;
                }
            }
        } else if (const auto* table = std::get_if<script::SymbolTable>(&command)) {
            if (!state.make_table(*table)) return false;
        } else if (const auto* output = std::get_if<script::Output>(&command)) {
            if (const auto paths = requested.find(output->name); paths != requested.end()) {
                for (const auto* path : paths->second) {
                    if (!state.render(*output, *path)) return false;
                }
            }
        } else if (const auto* image = std::get_if<script::Image>(&command)) {
            if (image->end) {
                state.images.insert(image->name);
                continue;
            }
            if (const auto paths = requested.find(image->name); paths != requested.end()) {
                for (const auto* path : paths->second) {
                    if (!write_sectioned_image(*path, *image)) return false;
                }
            }
        } else if (!linked) {
            if (const auto* assignment = std::get_if<script::Assignment>(&command)) {
                const auto value = state.eval(*assignment->value);
                if (!value) return false;
                image_values_[assignment->symbol] = *value;
            } else if (const auto* check = std::get_if<script::Assert>(&command)) {
                const auto value = state.eval(*check->condition);
                if (!value) return false;
                if (!value->value) return state.fail(check->location, check->message);
            }
        }
    }
    return diagnostics_.errors() == 0;
}

bool Link::write_sectioned_image(const std::filesystem::path& path, const script::Image& image) {
    if (image.format == Format::Elf) return write_executable(path, &image);
    return write_raw_image(path, image.name);
}

} // namespace cross::linker
