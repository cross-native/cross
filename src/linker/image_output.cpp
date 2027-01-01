// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/link.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <limits>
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

std::uint32_t crc32(std::span<const std::uint8_t> data) {
    std::uint32_t crc = ~std::uint32_t{};
    for (const auto byte : data) {
        crc ^= byte;
        for (unsigned i = 0; i < 8; ++i)
            crc = (crc >> 1U) ^ (0xedb88320U & (0U - (crc & 1U)));
    }
    return ~crc;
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
        const OutputSection* section{};
        const Fixup* fixup{};
        std::uint64_t order{};
        bool later{};
        const InputSection* input{};
        std::uint64_t section_index{};
        std::uint64_t section_offset{};
        const Export* exported{};

        std::span<const std::uint8_t> data() const {
            if (section->nobits() || !size) return {};
            return std::span<const std::uint8_t>(section->data).subspan(input ? input->offset : 0, size);
        }
    };
    using Rows = std::vector<Row>;
    struct Cursor {
        const Rows* rows{};
        std::size_t index{};
        std::size_t offset{};
        const Row* candidate{};
        std::size_t group_start{};
        std::size_t group_count{};
        std::optional<std::size_t> group_index;
        const ImageWord* word{};
        std::size_t ordinal() const { return group_index.value_or(index); }
        const Row* row() const { return rows ? &(*rows)[index] : candidate; }
    };
    struct Patch {
        const Expr* expression;
        unsigned width;
        bool big_endian;
        Cursor cursor;
        Placement::Item* native{};
        std::size_t count{1};
        std::size_t offset{cursor.offset};
        bool checksum{uses_checksum(*expression)};
    };

    explicit OutputState(Link& output) : link(output) {}

    Link& link;
    std::map<std::string, std::unique_ptr<Link>> scopes;
    std::set<std::string_view> images;
    std::map<std::string, Rows> tables;
    std::set<std::string> building;
    std::set<Placement*> previewed;
    OutputState* outer{};
    Placement* container{};
    bool sizing{};
    std::size_t position{};
    std::uint64_t base() const { return container ? container->output->address : 0; }
    std::map<std::string, std::uint64_t> labels;
    std::map<std::string, std::map<std::size_t, std::uint64_t>> indexed_labels;
    Bytes bytes;
    std::vector<Patch> patches;
    Cursor cursor;
    bool checksumming{};
    std::map<std::string_view, std::uint64_t> fold_state;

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
        auto* saved = link.output_state_;
        const auto* previous = link.image_word_;
        link.output_state_ = this;
        link.image_word_ = cursor.word;
        link.final_ = true;
        const auto value = link.evaluate(expression);
        link.image_word_ = previous;
        link.output_state_ = saved;
        return value;
    }

    std::optional<std::string_view> string(const Expr& expression) {
        if (expression.kind == Expr::Kind::String) return expression.name;
        if (expression.kind == Expr::Kind::Symbol && expression.name == "name") {
            if (const auto* row = cursor.row(); row && !row->fixup) return row->name;
        }
        if (expression.kind == Expr::Kind::Symbol && expression.name == "forwarder") {
            if (const auto* row = cursor.row(); row && row->exported)
                return row->exported->symbol ? std::string_view{} : std::string_view(row->exported->target);
        }
        if (expression.kind == Expr::Kind::Symbol && link.active_format_) {
            if (expression.name == "image.module") return link.module_name_;
            for (const auto& [name, value] : link.active_format_->arguments)
                if (name == expression.name && value->kind == Expr::Kind::String) return value->name;
        }
        if (expression.kind == Expr::Kind::Function && expression.name == "substr") {
            const auto text = string(*expression.operands[0]);
            const auto start = eval(*expression.operands[1]);
            if (!text || !start) return {};
            if (start->value > text->size()) {
                bad(expression, "start of substring is past the end of the string");
                return {};
            }
            return text->substr(start->value);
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

    std::optional<Value> fold(const script::Fold& algorithm, std::span<const std::uint8_t> data) {
        const auto assign = [&](const script::Arguments& assignments) {
            for (const auto& [name, expr] : assignments) {
                const auto value = link.evaluate(*expr);
                if (!value) return false;
                fold_state[name] = value->value;
            }
            return true;
        };
        if (!assign(algorithm.initial)) return {};
        auto& word = fold_state["word"];
        const auto width = algorithm.width;
        while (!data.empty()) {
            word = 0;
            for (unsigned i = 0; i < width; ++i)
                word = (word << 8) | data[algorithm.big_endian ? i : width - i - 1];
            if (!assign(algorithm.step)) return {};
            data = data.subspan(width);
        }
        fold_state.erase("word");
        return link.evaluate(*algorithm.result);
    }

    std::optional<Value> checksum(const Expr& expression) {
        if (!checksumming) return bad(expression, "checksum requires a fixed-width output field");
        const auto& algorithm = *expression.operands[0];
        if (algorithm.kind != Expr::Kind::Symbol)
            return bad(algorithm, "expected a checksum algorithm name");
        const auto lo = link.evaluate(*expression.operands[1]);
        const auto hi = link.evaluate(*expression.operands[2]);
        if (!lo || !hi) return {};
        if (lo->value < base() || lo->value > hi->value || hi->value - base() > bytes.size())
            return bad(expression, "checksum range is outside the output");
        const auto data = std::span<const std::uint8_t>(bytes).subspan(lo->value - base(), hi->value - lo->value);
        if (algorithm.name == "sum16le") {
            std::uint64_t total = 0;
            for (std::size_t i = 0; i < data.size(); ++i) total += std::uint64_t{data[i]} << ((i & 1) * 8);
            while (total >> 16) total = (total & 0xffff) + (total >> 16);
            return Value{total};
        }
        if (algorithm.name == "crc16_modbus") {
            std::uint32_t crc = 0xffff;
            for (const auto byte : data) {
                crc ^= byte;
                for (int bit = 0; bit < 8; ++bit)
                    crc = (crc >> 1) ^ ((crc & 1) ? 0xa001 : 0);
            }
            return Value{crc};
        }
        if (algorithm.name == "crc32") return Value{crc32(data)};
        for (const auto& definition : link.script_.folds) {
            if (definition.name != algorithm.name) continue;
            if (lo->value % definition.width || data.size() % definition.width ||
                (definition.size && data.size() != *definition.size))
                return bad(expression, "invalid range size or alignment for checksum '" + algorithm.name + "'");
            const auto result = fold(definition, data);
            fold_state.clear();
            return result;
        }
        return bad(algorithm, "unknown checksum algorithm '" + algorithm.name + "'");
    }

    std::optional<Value> expression(const Expr& expr) {
        const auto& name = expr.name;
        if (expr.kind == Expr::Kind::Function) {
            if (name == "checksum") return checksum(expr);
            if (name == "locate") {
                const auto& table = *expr.operands[0];
                if (table.kind != Expr::Kind::Symbol) return bad(expr, "locate requires a table name");
                const auto* rows = lookup(table.name, table.location);
                const auto address = link.evaluate(*expr.operands[1]);
                if (!rows || !address) return {};
                for (std::size_t i = 0; i < rows->size(); ++i) {
                    const auto& row = (*rows)[i];
                    if (row.address == address->value ||
                        (row.section && address->value - row.address < row.size)) return Value{i};
                }
                return bad(expr, "address has no corresponding row in table '" + table.name + "'");
            }
            if (name == "sum") {
                const auto& table = *expr.operands[0];
                if (table.kind != Expr::Kind::Symbol) return bad(table, "sum requires a table name");
                const auto* rows = lookup(table.name, table.location);
                if (!rows) return {};
                const auto saved = cursor;
                cursor.rows = rows;
                cursor.group_index.reset();
                std::uint64_t total = 0;
                for (cursor.index = 0; cursor.index < rows->size(); ++cursor.index) {
                    const auto value = link.evaluate(*expr.operands[1]);
                    if (!value) { cursor = saved; return {}; }
                    total += value->value;
                }
                cursor = saved;
                return Value{total};
            }
            if (name == "length") {
                const auto text = string(*expr.operands[0]);
                if (!text) return {};
                return Value{text->size()};
            }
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
        if (expr.kind == Expr::Kind::Dot) {
            if (!container) return bad(expr, "'.' requires a section body");
            return Value{base() + cursor.offset};
        }
        if (expr.kind != Expr::Kind::Symbol) return bad(expr, "expected an integer expression");
        if (const auto it = fold_state.find(name); it != fold_state.end()) return Value{it->second};
        if (name == ".p") return Value{(container ? container->output->load_address : 0) + cursor.offset};
        if (name == ".v" && container) return Value{base() + cursor.offset};
        if (name == "group.count" && cursor.group_count) return Value{cursor.group_count};
        if (const auto* row = cursor.row()) {
            if (name == "address") return Value{row->address};
            if (name == "index") return Value{cursor.ordinal()};
            if (row->exported) {
                if (name == "ordinal") return Value{row->exported->ordinal};
                if (name == "noname") return Value{row->exported->noname};
                if (name == "data") return Value{row->exported->data};
            }
            if (row->fixup) {
                if (name == "indirect") return Value{row->fixup->cell.has_value()};
                if (name == "cell") return Value{row->fixup->cell.value_or(0)};
                if (name == "relocation") return Value{row->fixup->relocation};
                if (name == "partner")
                    return Value{row->section->address + row->fixup->partner.value_or(row->fixup->offset)};
                if (name == "destination" && row->fixup->destination)
                    return Value{row->fixup->destination->address};
                if (name == "width") return Value{row->fixup->width};
                if (name == "kind") return Value{row->fixup->width * 8U};
                if (name == "target") {
                    if (!row->fixup->target) return bad(expr, "fixup target has not been placed");
                    return Value{*row->fixup->target};
                }
            } else {
                if (name == "size") return Value{row->size};
                if (const auto* output = row->section) {
                    const auto flags = row->input ? row->input->flags : output->flags;
                    if (name == "load") return Value{output->load_address + (row->input ? row->input->offset : 0)};
                    if (name == "align") return Value{row->input ? row->input->alignment : output->alignment};
                    if (name == "loaded") return Value{!output->nobits()};
                    if (name == "writable") return Value{(flags & elf::shf_write) != 0};
                    if (name == "executable") return Value{(flags & elf::shf_execinstr) != 0};
                    if (name == "crc32") {
                        if (sizing || row->later) return bad(expr, "section contents are not available during layout");
                        return Value{crc32(row->data())};
                    }
                } else {
                    if (name == "section_index") return Value{row->section_index};
                    if (name == "section_offset") return Value{row->section_offset};
                    if (name == "binding") return Value{row->binding};
                    if (name == "type") return Value{row->type};
                }
            }
        }
        if (const auto label = labels.find(name); label != labels.end()) return Value{label->second};
        if (link.active_format_) {
            if (const auto value = link.format_field(*link.active_format_, expr)) return Value{value->value};
        }
        if (const auto split = name.find('.'); split != std::string::npos) {
            const auto field = std::string_view(name).substr(split + 1);
            if (field == "count" || field == "first" || field == "last") {
                const auto* rows = lookup(name.substr(0, split), expr.location);
                if (!rows) return {};
                if (field == "count") return Value{rows->size()};
                if (field == "first") return Value{rows->empty() ? 0 : rows->front().address};
                return Value{rows->empty() ? 0 : rows->back().address};
            }
        }
        if (name == "abs32") return Value{32};
        if (name == "abs64") return Value{64};
        if (container || link.image_values_.contains(name) || link.find(name)) {
            if (const auto value = link.image_symbol(expr)) return Value{value->value};
            return {};
        }
        return bad(expr, "unknown output value '" + name + "'");
    }

    bool from(const script::SymbolTable& table, std::string_view source, bool scope = false) const {
        if (!table.from_image) return selected(table.from, source);
        return (!scope && link.active_format_ && source == link.active_format_->name) ||
               matches_any(table.from, source);
    }

    // A generated section may need a prior link before file output starts.
    // Build its prerequisites in script order and reuse the link at output.
    bool prepare_scope(std::string_view name) {
        if (!link.layout_scopes_) link.layout_scopes_ = std::make_shared<OutputState>(link);
        auto& state = *link.layout_scopes_;
        if (state.scopes.contains(std::string(name))) return true;
        for (const auto& command : link.script_.commands) {
            if (const auto* image = std::get_if<script::Image>(&command); image && image->end)
                state.images.insert(image->name);
            const auto* scope = std::get_if<script::LinkScope>(&command);
            if (!scope || state.scopes.contains(scope->name)) continue;
            for (const auto& root : scope->roots) {
                if (state.tables.contains(root)) continue;
                const auto* rows = lookup(root, scope->location);
                if (!rows) return false;
                state.tables.emplace(root, *rows);
            }
            if (!state.make_scope(*scope)) return false;
            if (scope->name == name) break;
        }
        return true;
    }

    const auto& visible_scopes() const {
        if (container && link.layout_scopes_) return link.layout_scopes_->scopes;
        return outer ? outer->scopes : scopes;
    }

    bool make_image_table(const script::SymbolTable& table) {
        Rows rows;
        const bool relocations = table.kind == script::SymbolTable::Kind::Relocations;
        if (relocations && container) return fail(table.location, "relocations require final output");
        const bool fixups = relocations || table.kind == script::SymbolTable::Kind::Fixups;
        const auto collect = [&](const auto& self, Link& source, bool scope, bool later) -> bool {
            if (table.kind == script::SymbolTable::Kind::Exports) {
                for (const auto& item : source.exports_) {
                    const auto* symbol = item.symbol;
                    const auto* home = symbol && symbol->section ? symbol->section->output : nullptr;
                    if (home && (!from(table, home->image) || !selected(table.sections, home->name))) continue;
                    auto& row = rows.emplace_back();
                    row.name = item.name;
                    row.exported = &item;
                    if (symbol) row.address = source.symbol_address(symbol->name).value_or(0);
                }
                return true;
            }
            for (const auto& step : source.steps_) {
                if (!scope && step.command) {
                    if (const auto* child = std::get_if<script::LinkScope>(step.command);
                        child && from(table, child->name, true)) {
                        if (container && !prepare_scope(child->name)) return false;
                        const auto& links = visible_scopes();
                        const auto found = links.find(child->name);
                        if (found != links.end() && !self(self, *found->second, true, later)) return false;
                    }
                }
                auto* placement = step.placement;
                if (!placement || !placement->output) continue;
                if (placement == container) {
                    if (sizing) break;
                    later = true;
                    continue;
                }
                auto& output = *placement->output;
                if (output.image.empty() && (!scope || source.script_.images || !placement->emitted)) continue;
                if ((!scope && !from(table, output.image)) || !selected(table.sections, output.name)) continue;
                if (fixups) {
                    if (output.nobits() || !placement->emitted) continue;
                    // Layout needs the field positions before all targets have
                    // addresses. Only the final relocation reports errors.
                    if (sizing && !scope && previewed.insert(placement).second) {
                        if (std::ranges::none_of(output.sections, [](const auto* input) {
                                return !input->relocations.empty();
                            })) continue;
                        source.copy_contents(*placement);
                        source.relocate_contents(*placement, true);
                        if (placement->statement->sort_key && !output.fixups.empty()) {
                            auto* state = source.output_state_;
                            auto* format = source.active_format_;
                            source.output_state_ = nullptr;
                            source.active_format_ = placement->format;
                            const bool sorted = source.sort_entries(*placement);
                            source.active_format_ = format;
                            source.output_state_ = state;
                            if (!sorted) return false;
                        }
                    }
                    for (const auto& fixup : output.fixups) {
                        if (relocations != (fixup.relocation != 0)) continue;
                        auto& row = rows.emplace_back();
                        row.address = output.address + fixup.offset;
                        row.fixup = &fixup;
                        row.section = &output;
                        row.later = later;
                    }
                } else if (table.inputs) {
                    for (const auto* input : output.sections) {
                        auto& row = rows.emplace_back();
                        row.name = input->name;
                        row.address = output.address + input->offset;
                        row.size = input->size;
                        row.section = &output;
                        row.input = input;
                        row.later = later;
                    }
                } else {
                    auto& row = rows.emplace_back();
                    row.name = output.format_name ? *output.format_name : output.image.empty()
                        ? output.name : output.name.substr(output.image.size() + 1);
                    row.address = output.address;
                    row.size = output.size;
                    row.section = &output;
                    row.later = later;
                }
            }
            return true;
        };
        if (!collect(collect, link, false, false)) return false;
        if (fixups) std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
            return a.address < b.address;
        });
        Rows filtered;
        for (auto& row : rows) {
            if (table.where) {
                cursor.candidate = &row;
                cursor.index = filtered.size();
                const auto include = eval(*table.where);
                cursor.candidate = nullptr;
                if (!include) return false;
                if (!include->value) continue;
            }
            if (table.order_key) {
                cursor.candidate = &row;
                cursor.index = filtered.size();
                const auto key = eval(*table.order_key);
                cursor.candidate = nullptr;
                if (!key) return false;
                row.order = key->value;
            }
            if (row.later)
                return fail(table.location, "table '" + table.name + "' includes later section '" +
                                            row.section->name + "'");
            filtered.push_back(std::move(row));
        }
        if (table.order_key) std::ranges::stable_sort(filtered, {}, &Row::order);
        tables.emplace(table.name, std::move(filtered));
        return true;
    }

    const Rows* lookup(const std::string& name, SourceLocation at) {
        if (const auto found = tables.find(name); found != tables.end()) return &found->second;
        const script::SymbolTable* declaration = nullptr;
        if (link.active_format_) {
            for (const auto& table : link.active_format_->definition->tables)
                if (table.name == name) declaration = &table;
        }
        if (!declaration && outer) {
            const auto found = outer->tables.find(name);
            if (found != outer->tables.end()) return &found->second;
        }
        if (!declaration && container) {
            for (const auto& command : link.script_.commands) {
                if (std::get_if<script::OutputSection>(&command) == container->statement) break;
                if (const auto* table = std::get_if<script::SymbolTable>(&command); table && table->name == name)
                    declaration = table;
            }
        }
        if (!declaration) {
            fail(at, "unknown symbol table '" + name + "'");
            return nullptr;
        }
        if (!building.insert(name).second) {
            fail(at, "recursive table '" + name + "'");
            return nullptr;
        }
        const auto saved = cursor;
        cursor = {};
        const bool ok = make_table(*declaration);
        cursor = saved;
        building.erase(name);
        return ok ? &tables.at(name) : nullptr;
    }

    bool make_table(const script::SymbolTable& table) {
        if (tables.contains(table.name)) return fail(table.location, "duplicate symbol table '" + table.name + "'");
        if (table.kind != script::SymbolTable::Kind::Symbols) return make_image_table(table);
        const auto low = table.low ? eval(*table.low) : std::optional<Value>{Value{0}};
        const auto high = table.high ? eval(*table.high) : std::optional<Value>{Value{UINT64_MAX}};
        if (!low || !high) return false;
        if (table.high && low->value > high->value) return fail(table.location, "invalid symbol address range");
        Rows rows;
        const auto add = [&](std::string_view name, std::uint64_t value, std::uint64_t size,
                             unsigned binding, unsigned type, bool undefined, std::string_view section,
                             std::uint64_t flags, std::uint64_t index, std::uint64_t offset) {
            if (name.empty() || (!table.files && type == elf::stt_file) || type == elf::stt_section ||
                table.undefined != undefined || value < low->value || (table.high && value >= high->value) ||
                (table.code && !(flags & elf::shf_execinstr)) ||
                !selected(table.sections, section) || !selected(table.include, name) ||
                matches_any(table.exclude, name)) return;
            Row row{std::string(name), value, size, binding, type};
            row.section_index = index;
            row.section_offset = offset;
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
                    section ? std::string_view(section->name) : std::string_view{}, section ? section->flags : 0,
                    section ? entry.shndx : 0, entry.value);
            })) return false;
        } else {
            std::set<const OutputSection*> later;
            if (container) {
                bool following = false;
                for (const auto& step : link.steps_) {
                    if (step.placement == container) following = true;
                    else if (following && step.placement) later.insert(step.placement->output);
                    if (!step.command) continue;
                    if (const auto* child = std::get_if<script::LinkScope>(step.command);
                        child && from(table, child->name, true) && (!following || !sizing)) {
                        if (!prepare_scope(child->name)) return false;
                        if (following) {
                            for (const auto& output : visible_scopes().at(child->name)->outputs_)
                                later.insert(output.get());
                        }
                    }
                }
            }
            const auto linked = [&](Link& source, bool select_image) {
                const auto sections = source.emitted_sections();
                std::map<const OutputSection*, unsigned> indices;
                std::map<std::string, unsigned> counts;
                for (const auto* section : sections)
                    if (section->size) indices[section] = ++counts[section->image];
                std::uint32_t first_global = 0;
                for (const auto& entry : source.executable_symbols(sections, first_global)) {
                    const auto* section = entry.section > 0 && entry.section <= sections.size() ?
                                          sections[entry.section - 1] : nullptr;
                    if (select_image && !(table.files && entry.type == elf::stt_file) &&
                        !from(table, section ? std::string_view(section->image) :
                                                                        std::string_view{})) continue;
                    if (container && container->output == section) continue;
                    const auto before = rows.size();
                    add(entry.name, entry.value, entry.size, entry.binding, entry.type, entry.section == 0,
                        section ? std::string_view(section->name) : std::string_view{}, section ? section->flags : 0,
                        indices[section], section ? entry.value - section->address : entry.value);
                    if (section && rows.size() != before && later.contains(section)) {
                        fail(table.location, "table '" + table.name + "' includes later section '" + section->name + "'");
                        return;
                    }
                }
            };
            if (link.target_) linked(link, true);
            for (const auto& [name, source] : visible_scopes()) {
                if (from(table, name, true)) linked(*source, false);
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
                options.cache_map.reset();
                options.print_cache_map.reset();
                options.cache_traces.clear();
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
        if (!options.cache_traces.empty()) {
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
        child->depend_on_scripts();
        scopes.emplace(scope.name, std::move(child));
        return true;
    }

    bool grow(std::uint64_t count, std::uint8_t byte, SourceLocation at) {
        if (position > bytes.max_size() || count > bytes.max_size() - position)
            return fail(at, "output size overflows");
        const auto begin = position;
        position += count;
        if (sizing) return true;
        if (container && position > bytes.size()) return fail(at, "section output grew after placement");
        try {
            if (container && count) std::fill_n(bytes.data() + begin, count, byte);
            else if (!container) bytes.resize(position, byte);
        } catch (const std::bad_alloc&) {
            return fail(at, "cannot allocate output contents");
        }
        return true;
    }

    bool append(std::string_view text, SourceLocation at) {
        if (text.empty()) return true;
        const auto offset = position;
        if (!grow(text.size(), 0, at)) return false;
        if (sizing) return true;
        std::copy(text.begin(), text.end(), bytes.begin() + static_cast<std::ptrdiff_t>(offset));
        return true;
    }

    bool contents(const OutputSection& output, SourceLocation at) {
        if (output.nobits() || !output.size) return true;
        if (sizing) return grow(output.size, 0, at);
        return append(std::string_view(reinterpret_cast<const char*>(output.data.data()), output.data.size()), at);
    }

    // RFC 1950 with byte-aligned stored blocks (RFC 1951, 3.2.4).
    bool zlib_store(const Row& row, SourceLocation at) {
        if (row.section->nobits()) return true;
        const auto blocks = row.size ? (row.size - 1) / 65535 + 1 : 1;
        const auto start = position;
        if (!grow(6 + 5 * blocks, 0, at) || !grow(row.size, 0, at)) return false;
        if (sizing) return true;
        auto out = bytes.begin() + static_cast<std::ptrdiff_t>(start);
        *out++ = 0x78;
        *out++ = 0x01;
        std::uint32_t a = 1, b = 0;
        auto data = row.data();
        do {
            const auto length = std::min<std::size_t>(data.size(), 65535);
            *out++ = length == data.size();
            for (const auto value : {length, ~length}) {
                *out++ = static_cast<std::uint8_t>(value);
                *out++ = static_cast<std::uint8_t>(value >> 8);
            }
            for (const auto byte : data.first(length)) {
                *out++ = byte;
                a = (a + byte) % 65521;
                b = (b + a) % 65521;
            }
            data = data.subspan(length);
        } while (!data.empty());
        for (const auto value : {b, a}) {
            *out++ = static_cast<std::uint8_t>(value >> 8);
            *out++ = static_cast<std::uint8_t>(value);
        }
        return true;
    }

    bool append_sections(const script::Emit& emit) {
        const auto& name = link.active_format_ && emit.name == "image" ? link.active_format_->name : emit.name;
        if (container && !link.image_values_.contains(name + ".start_p") && !prepare_scope(name)) return false;
        const auto& links = visible_scopes();
        const auto scope = links.find(name);
        const auto image = scope == links.end() ? std::optional<std::string_view>{name} : std::nullopt;
        if (image && !link.image_values_.contains(name + ".start_p"))
            return fail(emit.location, "unknown image or link '" + emit.name + "'");
        auto& source = scope == links.end() ? link : *scope->second;
        auto sections = source.emitted_sections(image);
        std::erase_if(sections, [&](auto* section) {
            return section->nobits() || !section->alloc() || section->size == 0 ||
                   (container && section == container->output) || !selected(emit.patterns, section->name);
        });
        std::stable_sort(sections.begin(), sections.end(), [](auto* a, auto* b) {
            return a->load_address < b->load_address;
        });
        auto end = sections.empty() ? 0 : sections.front()->load_address;
        for (const auto* section : sections) {
            if (section->load_address < end || section->size > UINT64_MAX - section->load_address)
                return fail(emit.location, "overlapping or overflowing section '" + section->name + "'");
            if (!grow(section->load_address - end, 0, emit.location) ||
                !contents(*section, emit.location)) return false;
            end = section->load_address + section->size;
        }
        return true;
    }

    bool records(const script::Emit& emit) {
        const auto saved = cursor;
        if (emit.name == "group" && saved.group_index) {
            cursor.group_index.reset();
            for (std::size_t i = 0; i < saved.group_count; ++i) {
                cursor.index = saved.group_start + i;
                if (!emit_body(emit.body)) return false;
            }
        } else {
            const auto* rows = lookup(emit.name, emit.location);
            if (!rows) return false;
            if (emit.grouped) {
                cursor.rows = rows;
                // Evaluate each key once before emitting the groups.
                std::vector<std::uint64_t> keys;
                for (cursor.index = 0; cursor.index < rows->size(); ++cursor.index) {
                    const auto key = eval(*emit.args[0]);
                    if (!key) return false;
                    keys.push_back(key->value);
                }
                std::size_t group = 0;
                for (std::size_t i = 0; i < rows->size();) {
                    auto end = i + 1;
                    while (end < rows->size() && keys[i] == keys[end]) ++end;
                    cursor.index = cursor.group_start = i;
                    cursor.group_count = end - i;
                    cursor.group_index = group++;
                    if (!emit_body(emit.body)) return false;
                    i = end;
                }
            } else {
                const auto stride = emit.args.empty() ? std::optional<Value>{Value{1}} : eval(*emit.args[0]);
                if (!stride) return false;
                if (stride->value == 0) return fail(emit.location, "record stride must be positive");
                cursor.rows = rows;
                for (std::size_t i = 0; i < rows->size();) {
                    cursor.index = i;
                    if (!emit_body(emit.body)) return false;
                    if (stride->value >= rows->size() - i) break;
                    i += stride->value;
                }
            }
        }
        cursor = saved;
        return true;
    }

    bool emit_body(std::span<const script::Emit> body) {
        using Kind = script::Emit::Kind;
        for (const auto& emit : body) {
            cursor.offset = position;
            if (emit.kind == Kind::When) {
                const auto enabled = eval(*emit.args.front());
                if (!enabled || (enabled->value && !emit_body(emit.body))) return false;
                continue;
            }
            if (emit.kind == Kind::Integer) {
                if (!sizing) patches.push_back({emit.args.front().get(), emit.width, emit.big_endian, cursor});
                if (!grow(emit.width, 0, emit.location)) return false;
                continue;
            }
            if (emit.kind == Kind::Patch || emit.kind == Kind::Repeat) {
                if (container) return fail(emit.location, "field patches and repeats require file output");
                const auto arg = eval(*emit.args.front());
                if (!arg) return false;
                Patch patch{emit.args.back().get(), emit.width, emit.big_endian, cursor};
                if (emit.kind == Kind::Patch) {
                    if (arg->value > position || position - arg->value < emit.width)
                        return fail(emit.location, "patch is outside the preceding output");
                    patch.offset = arg->value;
                } else {
                    if (arg->value > bytes.max_size() / emit.width)
                        return fail(emit.location, "output size overflows");
                    patch.count = arg->value;
                    if (!grow(patch.count * emit.width, 0, emit.location)) return false;
                }
                if (patch.count) patches.push_back(patch);
                continue;
            }
            if (emit.kind == Kind::Mark) {
                auto address = base() + position;
                if (!emit.args.empty()) {
                    const auto value = eval(*emit.args.front());
                    if (!value) return false;
                    address = value->value;
                }
                const bool inserted = cursor.rows ? indexed_labels[emit.name].emplace(cursor.ordinal(), address).second
                                                  : labels.emplace(emit.name, address).second;
                if (!inserted) return fail(emit.location, "duplicate output label '" + emit.name + "'");
                continue;
            }
            if (emit.kind == Kind::Sections) {
                if (!append_sections(emit)) return false;
                continue;
            }
            if (emit.kind == Kind::Records) {
                if (!records(emit)) return false;
                continue;
            }
            if (emit.kind == Kind::Contents) {
                const auto* row = cursor.row();
                if (!row || !row->section || row->fixup) return fail(emit.location, "contents requires a section row");
                if (!emit.args.empty()) {
                    const auto& algorithm = *emit.args.front();
                    if (algorithm.kind != Expr::Kind::Symbol || algorithm.name != "zlib_store")
                        return fail(algorithm.location, "unknown contents encoding");
                    if (!zlib_store(*row, emit.location)) return false;
                } else if (row->input && !row->section->nobits()) {
                    const auto start = position;
                    if (!grow(row->size, 0, emit.location)) return false;
                    if (!sizing) std::ranges::copy(row->data(), bytes.begin() + static_cast<std::ptrdiff_t>(start));
                } else if (!contents(*row->section, emit.location)) return false;
                continue;
            }
            if (emit.kind == Kind::Note) {
                if (sizing) continue;
                const auto message = string(*emit.args.front());
                if (!message) return false;
                link.diagnostics_.note(emit.location, *message);
                continue;
            }
            if (sizing && emit.kind == Kind::Assert) continue;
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
                    if (size < base() + position) return fail(emit.location, "padding target is behind the output position");
                    size -= base() + position;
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

    bool patch_fields() {
        for (bool checksum : {false, true}) {
            checksumming = checksum;
            // A patch can put a checksum over bytes already written.
            // Clear all such fields before evaluating the first one.
            if (checksum) {
                for (const auto& patch : patches)
                    if (patch.checksum)
                        std::fill_n(bytes.data() + patch.offset, patch.count * patch.width, 0);
            }
            for (const auto& patch : patches) {
                const auto& expr = *patch.expression;
                if (patch.checksum != checksum) continue;
                cursor = patch.cursor;
                const auto value = eval(expr);
                if (!value) return false;
                const auto bits = patch.width * 8U;
                if (patch.native) patch.native->value = value->value;
                else if (bits != 64 && value->value >> bits != 0)
                    return fail(expr.location, "integer does not fit in output field");
                auto offset = patch.offset;
                for (std::size_t repeat = 0; repeat < patch.count; ++repeat) {
                    for (unsigned i = 0; i < patch.width; ++i) {
                        const auto shift = (patch.big_endian ? patch.width - 1 - i : i) * 8U;
                        bytes[offset++] = static_cast<std::uint8_t>(value->value >> shift);
                    }
                }
            }
        }
        checksumming = false;
        cursor = {};
        return true;
    }

    bool render(const std::vector<script::Emit>& body, const std::filesystem::path& path) {
        bytes.clear();
        position = 0;
        patches.clear();
        labels.clear();
        indexed_labels.clear();
        cursor = {};
        return emit_body(body) && patch_fields() && write_bytes(path, bytes, link.diagnostics_);
    }
};

bool Link::size_statement(Placement::Item& item, const script::Emit& emit) {
    if (!sizing_) {
        sizing_ = std::make_shared<OutputState>(*this);
        sizing_->container = current_;
        sizing_->sizing = true;
    }
    sizing_->position = item.offset;
    if (!sizing_->emit_body({&emit, 1})) return false;
    item.value = sizing_->position - item.offset;
    if (item.value > mask(UINT64_MAX) - dot_)
        return sizing_->fail(emit.location, "section output exceeds the address space");
    dot_ += item.value;
    return true;
}

bool Link::generate_section(Placement& placement) {
    OutputState state(*this);
    state.container = &placement;
    auto& output = *placement.output;
    state.bytes.swap(output.data);
    for (auto& item : placement.items) {
        if (!item.item) continue;
        state.position = item.offset;
        if (const auto* data = std::get_if<script::Data>(item.item)) {
            state.cursor.word = &image_words_.at(&item);
            state.cursor.offset = item.offset;
            state.patches.push_back({data->value.get(), data->size, object_.big_endian, state.cursor, &item});
        } else if (const auto* emit = std::get_if<script::Emit>(item.item)) {
            state.cursor.word = &image_words_.at(&item);
            if (!state.emit_body({emit, 1})) return false;
            if (state.position - item.offset != item.value)
                return state.fail(emit->location, "section output changed size after placement");
        }
    }
    if (!state.patch_fields()) return false;
    output.data.swap(state.bytes);
    return true;
}

bool Link::sort_entries(Placement& placement) {
    auto& output = *placement.output;
    const auto& statement = *placement.statement;
    const auto size = evaluate(*statement.entry_size);
    if (!size) return false;
    const auto width = size->value;
    if (!width || output.size % width != 0) {
        diagnostics_.error(statement.location, "sort_entries needs a positive size dividing section '" +
                                               output.name + "'");
        return false;
    }
    struct Entry {
        std::uint64_t offset;
        std::uint64_t key;
    };
    std::vector<Entry> order;
    for (std::uint64_t at = 0; at < output.size; at += width) {
        sort_address_ = output.address + at;
        sort_entry_ = std::span<const std::uint8_t>(output.data).subspan(at, width);
        const auto key = evaluate(*statement.sort_key);
        sort_entry_ = {};
        if (!key) return false;
        order.push_back({at, key->value});
    }
    std::stable_sort(order.begin(), order.end(), [](auto a, auto b) { return a.key < b.key; });
    Bytes sorted(output.size);
    std::vector<std::uint64_t> destination(order.size());
    std::uint64_t next = 0;
    for (const auto& entry : order) {
        destination[entry.offset / width] = next;
        std::copy_n(output.data.data() + entry.offset, width, sorted.data() + next);
        next += width;
    }
    for (auto& fixup : output.fixups) {
        const auto within = fixup.offset % width;
        if (fixup.offset >= output.size || fixup.width > width - within) {
            diagnostics_.error(statement.location, "fixup crosses a sort_entries boundary in '" + output.name + "'");
            return false;
        }
        fixup.offset = destination[fixup.offset / width] + within;
        if (fixup.partner) {
            auto& partner = *fixup.partner;
            if (partner >= output.size) {
                diagnostics_.error(statement.location, "relocation partner outside '" + output.name + "'");
                return false;
            }
            partner = destination[partner / width] + partner % width;
        }
    }
    output.data.swap(sorted);
    return true;
}

std::optional<Link::Value> Link::evaluate_output(const script::Expression& expression) {
    return output_state_->expression(expression);
}

bool Link::run_output_script(bool linked) {
    // Scope-only scripts have no placement pass to put links in order.
    if (!linked) {
        for (const auto& command : script_.commands) steps_.push_back({&command, nullptr});
    }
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
            if (layout_scopes_ && layout_scopes_->scopes.contains(scope->name))
                state.scopes.insert(layout_scopes_->scopes.extract(scope->name));
            else if (!state.make_scope(*scope)) return false;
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
                    if (!state.render(output->body, *path)) return false;
                }
            }
        } else if (const auto* image = std::get_if<script::Image>(&command)) {
            if (image->end) {
                state.images.insert(image->name);
                continue;
            }
            if (const auto paths = requested.find(image->name); paths != requested.end()) {
                for (const auto* path : paths->second) {
                    if (image->definition) {
                        OutputState format(*this);
                        format.outer = &state;
                        active_format_ = image;
                        if (!format.render(image->definition->body, *path)) return false;
                        active_format_ = nullptr;
                    } else if (!write_sectioned_image(*path, *image)) return false;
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
