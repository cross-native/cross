// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/link.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace cross::linker {
namespace {

constexpr std::uint32_t pt_load = 1;
constexpr std::uint32_t pt_dynamic = 2;
constexpr std::uint32_t pt_tls = 7;
constexpr std::uint32_t pt_gnu_eh_frame = 0x6474e550;
constexpr std::uint32_t pt_gnu_stack = 0x6474e551;
constexpr std::uint32_t pt_gnu_relro = 0x6474e552;
constexpr std::uint32_t pf_x = 1;
constexpr std::uint32_t pf_w = 2;
constexpr std::uint32_t pf_r = 4;

std::uint64_t align_up(std::uint64_t value, std::uint64_t alignment) {
    if (alignment <= 1) return value;
    return (value + alignment - 1) / alignment * alignment;
}

std::string hex(std::uint64_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << value;
    return out.str();
}

// A zero-filled TLS section takes no space in the image; each thread's
// block holds it (GNU ld's IS_TBSS).
bool tbss(const OutputSection& section) {
    return section.nobits() && (section.flags & elf::shf_tls) != 0;
}

// Orphan placement classes: code, read-only data, data, zero-filled data.
// TLS sections follow the data, where they stay together (GNU ld puts them
// after .tdata).
int section_class(std::uint64_t flags, bool nobits) {
    if ((flags & elf::shf_execinstr) != 0) return 0;
    if ((flags & elf::shf_tls) != 0) return 2;
    if ((flags & elf::shf_write) == 0) return 1;
    return nobits ? 3 : 2;
}

// The priority SORT_BY_INIT_PRIORITY orders by: the decimal suffix of
// `.init_array.N` and the like, inverted for `.ctors.N` and `.dtors.N`.
std::optional<std::uint64_t> init_priority(std::string_view name) {
    const auto dot = name.rfind('.');
    if (dot == std::string_view::npos || dot + 1 >= name.size()) return std::nullopt;
    std::uint64_t value = 0;
    for (const char c : name.substr(dot + 1)) {
        if (c < '0' || c > '9' || value > 0x7fffffff) return std::nullopt;
        value = value * 10 + static_cast<std::uint64_t>(c - '0');
    }
    if (dot == 6 && (name.starts_with(".ctors") || name.starts_with(".dtors"))) value = 65535 - value;
    if (value > 0x7fffffff) return std::nullopt;
    return value;
}

// ELF section type names that TYPE = accepts.
std::optional<std::uint32_t> section_type_name(std::string_view name) {
    static constexpr std::array<std::pair<std::string_view, std::uint32_t>, 7> names{{
        {"SHT_PROGBITS", elf::sht_progbits}, {"SHT_STRTAB", elf::sht_strtab}, {"SHT_NOTE", elf::sht_note},
        {"SHT_NOBITS", elf::sht_nobits}, {"SHT_INIT_ARRAY", elf::sht_init_array},
        {"SHT_FINI_ARRAY", elf::sht_fini_array}, {"SHT_PREINIT_ARRAY", elf::sht_preinit_array}}};
    for (const auto& [text, value] : names) {
        if (text == name) return value;
    }
    return std::nullopt;
}

// Whether a symbol name is `end` after leading underscores.
bool end_symbol(std::string_view name) {
    while (name.starts_with('_')) name.remove_prefix(1);
    return name == "end";
}

// GNU ld's assignments to `.` that do not keep an empty output section:
// `. = 0`, `. = . + 0`, and `. = ALIGN(. != 0 ? EXPRESSION : 1)`.
bool trivial_dot_assignment(const script::Assignment& assignment) {
    using Kind = script::Expression::Kind;
    const auto value = [](const script::Expression& expression, std::uint64_t number) {
        return expression.kind == Kind::Number && expression.number == number;
    };
    const auto& source = *assignment.value;
    if (assignment.op == "+=") return value(source, 0);
    if (assignment.op != "=") return false;
    if (value(source, 0)) return true;
    if (source.kind == Kind::Binary && source.op == "+") {
        return source.operands[0]->kind == Kind::Dot && value(*source.operands[1], 0);
    }
    if (source.kind != Kind::Function || source.name != "ALIGN" || source.operands.size() != 1) return false;
    const auto& choice = *source.operands[0];
    if (choice.kind != Kind::Conditional) return false;
    const auto& condition = *choice.operands[0];
    return condition.kind == Kind::Binary && condition.op == "!=" && condition.operands[0]->kind == Kind::Dot &&
           value(*condition.operands[1], 0) && value(*choice.operands[2], 1);
}

// An image holds allocated bytes; empty sections, notes, and the target's
// processor-specific metadata (MIPS .reginfo, .MIPS.abiflags) stay outside
// images, as orphans of the ELF output.
bool image_content(const InputSection& section) {
    return section.alloc() && section.size != 0 && section.type != elf::sht_note &&
           !(section.type >= 0x70000000U && section.type <= 0x7fffffffU);
}

} // namespace

static bool matches_file(const script::InputPattern& pattern, const InputFile& file) {
    for (const auto& excluded : pattern.exclude_files) {
        if (script::glob_match(excluded, file.path)) return false;
    }
    const auto colon = pattern.file.find(':');
    if (colon == std::string::npos) return script::glob_match(pattern.file, file.path);
    // archive:member; an empty archive part matches files outside archives.
    const auto archive = std::string_view(pattern.file).substr(0, colon);
    const auto member = std::string_view(pattern.file).substr(colon + 1);
    if (archive.empty()) return file.member.empty() && script::glob_match(member, file.path);
    if (file.member.empty() || !script::glob_match(archive, file.path)) return false;
    return member.empty() || script::glob_match(member, file.member);
}

static bool match_input(const script::InputPattern& pattern, const InputSection& section) {
    return matches_file(pattern, *section.file) &&
           (section.flags & pattern.required_flags) == pattern.required_flags &&
           (section.flags & pattern.excluded_flags) == 0;
}

static bool match_name(const script::SelectionName& name, const InputSection& section) {
    if (!name.source) return script::glob_match(name.pattern, section.name);
    return std::ranges::any_of(section.source_names, [&](auto source) {
        return script::glob_match(name.pattern, source);
    });
}

static bool required_exact(const script::SelectionName& name) {
    return !name.optional && name.pattern.find_first_of("*?[") == std::string::npos;
}

bool matches(const script::InputPattern& pattern, const InputSection& section) {
    return match_input(pattern, section) &&
           (pattern.sections.empty() || std::ranges::any_of(pattern.sections, [&](const auto& selector) {
               return match_name(selector, section);
           }));
}

OutputSection* Link::output_named(std::string_view name) const {
    for (const auto& output : outputs_) {
        if (output->name == name) return output.get();
    }
    return nullptr;
}

bool Link::place_sections() {
    auto candidates = included_sections();
    std::unordered_set<const InputSection*> assigned;
    // The input sections no earlier description took that a description
    // selects from the groups visible to this layout.
    const auto select = [&](const script::InputPattern& pattern, const std::string& image,
                            std::vector<InputSection*>& sections, std::vector<InputSection*>* eligible = nullptr) {
        std::string group;
        if (script_.images) {
            if (pattern.image_group) group = *pattern.image_group;
            else if (scoped_) group = "*";
            else if (image_groups_.contains(image)) group = image;
            if (pattern.image_group && group != "*" && !image_groups_.contains(group)) {
                diagnostics_.error(pattern.location, "unknown group '" + group + "'");
                return false;
            }
        }
        const bool user = pattern.location.file && pattern.location.file->path != "<default script>";
        std::vector<bool> matched(pattern.sections.size());
        for (auto* section : candidates) {
            if ((script_.images && group != "*" && section->image_group != group) ||
                !match_input(pattern, *section)) continue;
            bool selected = pattern.sections.empty();
            for (std::size_t i = 0; i < pattern.sections.size(); ++i) {
                if (!match_name(pattern.sections[i], *section)) continue;
                selected = true;
                matched[i] = true;
                if (!user) break;
            }
            if (!selected) continue;
            if (eligible) eligible->push_back(section);
            if (!assigned.contains(section)) sections.push_back(section);
        }
        if (user) {
            for (std::size_t i = 0; i < pattern.sections.size(); ++i) {
                const auto& selector = pattern.sections[i];
                if (matched[i] || !required_exact(selector)) continue;
                const std::string kind = selector.source ? "source name" : "input section";
                diagnostics_.warning(selector.location, kind + " '" + selector.pattern + "' matches no input section");
            }
        }
        return true;
    };
    // Each `size` measures what a section of its descriptions would take
    // where it stands.
    std::string image;
    const script::Image* application = nullptr;
    const auto measure = [&](const auto& self, const script::Expression* expression) -> bool {
        if (!expression) return true;
        for (const auto& description : expression->descriptions) {
            std::vector<InputSection*> found, eligible;
            const bool check_gc = options_.gc_sections && std::ranges::any_of(description.sections, required_exact);
            if (!select(description, image, found, check_gc ? &eligible : nullptr)) return false;
            auto& measurement = measured_[expression][image];
            for (auto* section : found) {
                if (std::find(measurement.sections.begin(), measurement.sections.end(), section) ==
                    measurement.sections.end())
                    measurement.sections.push_back(section);
            }
            if (check_gc) {
                for (const auto& name : description.sections) {
                    if (!required_exact(name)) continue;
                    auto& exact = measurement.exact.emplace_back(MeasuredSize::Exact{&name, {}});
                    for (auto* section : eligible)
                        if (match_name(name, *section)) exact.sections.push_back(section);
                }
            }
        }
        return std::all_of(expression->operands.begin(), expression->operands.end(),
                           [&](const auto& operand) { return self(self, operand.get()); });
    };
    for (const auto& command : script_.commands) {
        if (const auto* bound = std::get_if<script::Image>(&command)) {
            image = bound->end ? "" : bound->name;
            application = bound->end ? nullptr : bound;
            if (!measure(measure, bound->address.get()) || !measure(measure, bound->load_address.get()))
                return false;
        } else if (std::holds_alternative<script::ApplyFormat>(command)) {
            for (const auto& [name, value] : application->arguments)
                if (!measure(measure, value.get())) return false;
        } else if (const auto* assignment = std::get_if<script::Assignment>(&command)) {
            if (!measure(measure, assignment->value.get())) return false;
        } else if (const auto* check = std::get_if<script::Assert>(&command)) {
            if (!measure(measure, check->condition.get())) return false;
        } else if (const auto* section = std::get_if<script::OutputSection>(&command)) {
            if (!measure(measure, section->alignment.get()) || !measure(measure, section->end_at.get())) return false;
        }
        const auto* statement = std::get_if<script::OutputSection>(&command);
        if (!statement) {
            steps_.push_back({&command, nullptr});
            continue;
        }
        // ONLY_IF_RO and ONLY_IF_RW: a statement whose unassigned input
        // sections break the constraint is ignored, as if absent.
        if (statement->constraint != script::OutputSection::Constraint::None) {
            bool readonly = true;
            for (const auto& item : statement->items) {
                const auto* pattern = std::get_if<script::InputPattern>(&item);
                if (!pattern) continue;
                for (const auto* section : candidates) {
                    if (!assigned.contains(section) && matches(*pattern, *section) &&
                        (section->flags & elf::shf_write) != 0) {
                        readonly = false;
                    }
                }
            }
            if (readonly != (statement->constraint == script::OutputSection::Constraint::ReadOnly)) {
                steps_.push_back({&command, nullptr});
                continue;
            }
        }
        auto placement = std::make_unique<Placement>();
        placement->statement = statement;
        const bool discard = statement->name == "/DISCARD/";
        if (!discard) {
            auto output = std::make_unique<OutputSection>();
            output->name = statement->name;
            output->image = statement->image;
            output->format_name = statement->format_name;
            placement->output = output.get();
            outputs_.push_back(std::move(output));
        }
        for (const auto& item : statement->items) {
            Placement::Item entry;
            entry.item = &item;
            if (const auto* pattern = std::get_if<script::InputPattern>(&item)) {
                if (!select(*pattern, statement->image, entry.sections)) return false;
                if (options_.relocatable && !discard) {
                    std::erase_if(entry.sections, [](auto* section) { return section->group.has_value(); });
                }
                for (auto* section : entry.sections) {
                    assigned.insert(section);
                    if (pattern->keep) {
                        section->keep = true;
                        placement->keep = true;
                    }
                    if (discard) section->discarded = true;
                }
                using Sort = script::InputPattern::Sort;
                if (pattern->sort == Sort::Name) {
                    std::stable_sort(entry.sections.begin(), entry.sections.end(),
                                     [](const InputSection* a, const InputSection* b) {
                                         return a->name < b->name;
                                     });
                } else if (pattern->sort == Sort::Alignment) {
                    std::stable_sort(entry.sections.begin(), entry.sections.end(),
                                     [](const InputSection* a, const InputSection* b) {
                                         return a->alignment > b->alignment;
                                     });
                } else if (pattern->sort == Sort::InitPriority) {
                    std::stable_sort(entry.sections.begin(), entry.sections.end(),
                                     [](const InputSection* a, const InputSection* b) {
                                         const auto pa = init_priority(a->name);
                                         const auto pb = init_priority(b->name);
                                         if (pa && pb && *pa != *pb) return *pa < *pb;
                                         return a->name < b->name;
                                     });
                }
                if (pattern->sort_files) {
                    std::stable_sort(entry.sections.begin(), entry.sections.end(),
                        [](const InputSection* a, const InputSection* b) {
                            return a->file->name() < b->file->name();
                        });
                }
            }
            if (script_.images) {
                if (const auto* assignment = std::get_if<script::Assignment>(&item)) {
                    if (!measure(measure, assignment->value.get())) return false;
                } else if (const auto* emit = std::get_if<script::Emit>(&item)) {
                    placement->generates = true;
                    const auto measure_body = [&](const auto& self, const script::Emit& field) -> bool {
                        for (const auto& arg : field.args) if (!measure(measure, arg.get())) return false;
                        for (const auto& child : field.body) if (!self(self, child)) return false;
                        return true;
                    };
                    if (!measure_body(measure_body, *emit)) return false;
                } else if (const auto* data = std::get_if<script::Data>(&item)) {
                    placement->generates = true;
                    if (!measure(measure, data->value.get())) return false;
                } else if (const auto* check = std::get_if<script::Assert>(&item)) {
                    if (!measure(measure, check->condition.get())) return false;
                }
            }
            placement->items.push_back(std::move(entry));
        }
        if (statement->by_name) {
            if (statement->format_name || placement->items.size() != 1 ||
                !std::holds_alternative<script::InputPattern>(statement->items.front())) {
                diagnostics_.error(statement->location, "by_name requires one input description and no name");
                return false;
            }
            std::map<std::string, std::vector<InputSection*>> parts;
            for (auto* input : placement->items.front().sections) parts[input->name].push_back(input);
            outputs_.pop_back();
            for (auto& [name, sections] : parts) {
                auto output = std::make_unique<OutputSection>();
                output->image = image;
                output->name = statement->name + "." + name;
                output->format_name = name;
                auto part = std::make_unique<Placement>();
                part->statement = statement;
                part->output = output.get();
                part->keep = placement->keep;
                auto& item = part->items.emplace_back();
                item.item = &statement->items.front();
                item.sections = std::move(sections);
                steps_.push_back({&command, part.get()});
                outputs_.push_back(std::move(output));
                placements_.push_back(std::move(part));
            }
        } else {
            steps_.push_back({&command, placement.get()});
            placements_.push_back(std::move(placement));
        }
    }
    resolve_inserts();
    if (diagnostics_.errors() != 0) return false;
    if (options_.relocatable && options_.gc_sections) collect_garbage();
    std::vector<InputSection*> orphans;
    for (auto* section : candidates) {
        if (section->included() && !assigned.contains(section) && (!script_.images || !image_content(*section)))
            orphans.push_back(section);
    }
    place_orphans(orphans);
    if (!options_.relocatable && !script_.images && input_machine_ != coff_amd64) {
        for (auto& placement : placements_) {
            if (!placement->output) continue;
            const auto& name = placement->output->name;
            if (name.empty() || std::isdigit(static_cast<unsigned char>(name.front())) ||
                !std::ranges::all_of(name, [](unsigned char c) { return c == '_' || std::isalnum(c); })) continue;
            if (!std::ranges::any_of(placement->items, [&](const auto& item) {
                    return std::ranges::any_of(item.sections, [&](const auto* s) { return s->name == name; });
                })) continue;
            const auto boundary = [&](const std::string& prefix) -> Symbol* {
                auto* target = find(prefix + name);
                if (!target || target->defined() || !target->referenced) return nullptr;
                target->kind = Symbol::Kind::Defined;
                target->weak = false;
                target->other = elf::stv_protected;
                target->output = placement->output;
                return target;
            };
            placement->start_symbol = boundary("__start_");
            placement->stop_symbol = boundary("__stop_");
        }
    }
    if (options_.relocatable && !image_groups_.empty()) partition_image_groups();
    propagate_load_regions();
    return diagnostics_.errors() == 0;
}

bool Link::check_unplaced() {
    std::unordered_set<const InputSection*> placed;
    for (const auto& placement : placements_) {
        for (const auto& item : placement->items) {
            for (const auto* section : item.sections) placed.insert(section);
        }
    }
    for (const auto* section : included_sections()) {
        if (image_content(*section) && !placed.contains(section)) {
            diagnostics_.command_error(section->location(0) + ": allocated input section is not placed");
        }
    }
    return diagnostics_.errors() == 0;
}

void Link::resolve_inserts() {
    // GNU ld's INSERT: the statements before each INSERT move after the
    // named output section (before it, with BEFORE), ahead of the next
    // assignment to `.` that precedes the following output section.
    const auto output_statement = [](const Step& step) {
        return step.command && std::holds_alternative<script::OutputSection>(*step.command);
    };
    std::size_t start = 0;
    for (std::size_t index = 0; index < steps_.size(); ++index) {
        const auto* insert = steps_[index].command ? std::get_if<script::Insert>(steps_[index].command) : nullptr;
        if (!insert) continue;
        // The named section, outside the statements that move.
        std::optional<std::size_t> where;
        for (std::size_t other = index + 1; other < steps_.size(); ++other) {
            const auto& step = steps_[other];
            if (step.placement && step.placement->output && step.placement->output->name == insert->section) {
                where = other;
                break;
            }
        }
        if (!where) {
            diagnostics_.error(insert->location, "section '" + insert->section + "' not found for INSERT");
            return;
        }
        bool head = false;
        if (insert->before) {
            std::optional<std::size_t> previous;
            for (std::size_t other = index + 1; other < *where; ++other) {
                if (steps_[other].placement && steps_[other].placement->output) previous = other;
            }
            if (previous) {
                where = previous;
            } else {
                head = true;
            }
        }
        // The insertion point after `where` (or from the start of what
        // remains, ignoring its first assignment to `.`).
        std::size_t position = head ? index + 1 : *where + 1;
        std::optional<std::size_t> assignment;
        bool ignore_first = head;
        for (; position < steps_.size(); ++position) {
            const auto& step = steps_[position];
            if (const auto* value = step.command ? std::get_if<script::Assignment>(step.command) : nullptr;
                value && !step.placement) {
                if (!assignment && value->symbol == ".") {
                    if (!ignore_first) assignment = position;
                    ignore_first = false;
                }
                continue;
            }
            if (output_statement(step)) {
                const auto* output = step.placement ? step.placement->output : nullptr;
                if (assignment && (!output || !step.placement->created || output->alloc())) position = *assignment;
                break;
            }
        }
        std::vector<Step> moved(steps_.begin() + static_cast<std::ptrdiff_t>(start),
                                steps_.begin() + static_cast<std::ptrdiff_t>(index));
        steps_.insert(steps_.begin() + static_cast<std::ptrdiff_t>(position), moved.begin(), moved.end());
        steps_.erase(steps_.begin() + static_cast<std::ptrdiff_t>(start),
                     steps_.begin() + static_cast<std::ptrdiff_t>(index + 1));
        index = start;
        --index;
    }
}

void Link::place_orphans(std::vector<InputSection*>& orphans) {
    // Orphans of one name form one output section, after the last output
    // section of the same class (code, read-only data, data, zero-filled
    // data), or after the last of an earlier class; others go last.
    std::vector<std::pair<std::string, std::vector<InputSection*>>> groups;
    for (auto* section : orphans) {
        const std::string name = section->name == "COMMON" ? ".bss" : section->name;
        auto group = std::find_if(groups.begin(), groups.end(), [&](const auto& entry) {
            return entry.first == name && (!options_.relocatable || (!section->group && !entry.second.front()->group));
        });
        if (group == groups.end()) {
            groups.emplace_back(name, std::vector<InputSection*>{});
            group = std::prev(groups.end());
        }
        group->second.push_back(section);
    }
    const auto placement_class = [](const Placement& placement) -> std::optional<int> {
        if (!placement.output) return std::nullopt;
        for (const auto& item : placement.items) {
            for (const auto* section : item.sections) {
                if (!section->alloc()) return std::nullopt;
                const bool nobits = section->nobits() ||
                                    (placement.statement &&
                                     placement.statement->kind == script::OutputSection::Kind::NoLoad);
                return section_class(section->flags, nobits);
            }
        }
        return std::nullopt;
    };
    for (auto& [name, sections] : groups) {
        Placement::Item item;
        item.sections = sections;
        auto existing = std::find_if(placements_.begin(), placements_.end(), [&](const auto& placement) {
            if (!placement->output || placement->output->name != name) return false;
            if (!options_.relocatable) return true;
            if (sections.front()->group || (!placement->statement &&
                placement->items.front().sections.front()->group)) return false;
            // An allocated common joins an existing .bss, or creates one
            // in orphan order when garbage collection removed its inputs.
            return sections.front()->name == name || std::ranges::any_of(placement->items, [](const auto& part) {
                return std::ranges::any_of(part.sections, [](const auto* input) { return input->included(); });
            });
        });
        if (existing != placements_.end()) {
            (*existing)->items.push_back(std::move(item));
            continue;
        }
        auto output = std::make_unique<OutputSection>();
        output->name = name;
        auto placement = std::make_unique<Placement>();
        placement->output = output.get();
        placement->items.push_back(std::move(item));
        outputs_.push_back(std::move(output));
        auto position = steps_.end();
        const auto* first = sections.front();
        if (!first->alloc()) {
            // After .comment and the orphans already placed there, as in GNU
            // ld, or last.
            for (std::size_t index = 0; index < steps_.size(); ++index) {
                const auto* other = steps_[index].placement;
                if (other && other->output && other->output->name == ".comment") {
                    position = steps_.begin() + static_cast<std::ptrdiff_t>(index + 1);
                    while (position != steps_.end() && position->placement && !position->placement->statement &&
                           position->placement->output && !position->placement->items.empty() &&
                           !position->placement->items.front().sections.empty() &&
                           !position->placement->items.front().sections.front()->alloc()) {
                        ++position;
                    }
                }
            }
        } else {
            const int wanted = section_class(first->flags, first->nobits());
            std::optional<std::size_t> same;
            std::optional<std::size_t> earlier;
            std::optional<std::size_t> first_allocated;
            for (std::size_t index = 0; index < steps_.size(); ++index) {
                if (!steps_[index].placement) continue;
                const auto kind = placement_class(*steps_[index].placement);
                if (!kind) continue;
                if (!first_allocated) first_allocated = index;
                if (*kind == wanted) same = index;
                if (*kind < wanted) earlier = index;
            }
            // An orphan takes the regions of the section it follows.
            const auto follow = [&](std::size_t index) {
                if (const auto* previous = steps_[index].placement->statement) {
                    placement->region = previous->region.empty() && !previous->address
                                            ? previous->load_region
                                            : previous->region;
                    placement->explicit_load_region = previous->load_region;
                }
                position = steps_.begin() + static_cast<std::ptrdiff_t>(index + 1);
            };
            if (same) {
                follow(*same);
            } else if (earlier) {
                follow(*earlier);
            } else if (first_allocated) {
                position = steps_.begin() + static_cast<std::ptrdiff_t>(*first_allocated);
            }
        }
        steps_.insert(position, Step{nullptr, placement.get()});
        placements_.push_back(std::move(placement));
    }
}

void Link::propagate_load_regions() {
    // GNU ld carries an AT> region to a following section of the same
    // region that sets neither its address nor its load address.
    regions_.assign(script_.regions.size() + 1, {});
    const auto same_region = [&](const std::string& a, const std::string& b) {
        return a == b || (region_index(a) == region_index(b) && region_index(a) < regions_.size());
    };
    std::string previous_region;
    std::string previous_load;
    bool first = true;
    for (const auto& step : steps_) {
        const auto* statement = step.placement ? step.placement->statement
                                               : (step.command ? std::get_if<script::OutputSection>(step.command)
                                                               : nullptr);
        if (!step.placement && !statement) continue;
        // The region a statement names, or its AT> region without >REGION
        // or an address.
        std::string region = statement ? statement->region : step.placement->region;
        if (statement && region.empty() && !statement->address) region = statement->load_region;
        std::string load = statement ? statement->load_region : step.placement->explicit_load_region;
        bool fixed = statement && (statement->address || statement->load_address);
        if (step.placement && step.placement->output) {
            for (const auto& [name, start] : options_.section_starts) {
                if (name == step.placement->output->name) fixed = true;
            }
        }
        if (!first && load.empty() && !fixed && same_region(region, previous_region)) load = previous_load;
        if (step.placement) step.placement->load_region = load;
        previous_region = region;
        previous_load = load;
        first = false;
    }
    // Regions that MEMORY does not declare start at zero (GNU ld warns).
    std::vector<std::string> undeclared;
    const auto check = [&](const std::string& name, const SourceLocation& where) {
        if (name.empty() || region_index(name) != regions_.size() ||
            std::find(undeclared.begin(), undeclared.end(), name) != undeclared.end()) {
            return;
        }
        undeclared.push_back(name);
        diagnostics_.warning(where, "memory region '" + name + "' not declared");
    };
    regions_.assign(script_.regions.size() + 1, {});
    for (const auto& placement : placements_) {
        if (!placement->statement) continue;
        check(placement->statement->region, placement->statement->location);
        check(placement->load_region, placement->statement->location);
    }
    for (const auto& name : undeclared) {
        script::Region region;
        region.name = name;
        auto origin = std::make_unique<script::Expression>();
        origin->kind = script::Expression::Kind::Number;
        auto length = std::make_unique<script::Expression>();
        length->kind = script::Expression::Kind::Number;
        length->number = ~std::uint64_t{0};
        region.origin = std::move(origin);
        region.length = std::move(length);
        script_.regions.push_back(std::move(region));
    }
    regions_.assign(script_.regions.size() + 1, {});
}

std::size_t Link::region_index(std::string_view name) const {
    if (name.empty()) return regions_.size() - 1;
    for (std::size_t index = 0; index < script_.regions.size(); ++index) {
        const auto& region = script_.regions[index];
        if (region.name == name ||
            std::find(region.aliases.begin(), region.aliases.end(), name) != region.aliases.end()) {
            return index;
        }
    }
    return regions_.size();
}

std::size_t Link::default_region(const Placement& placement) const {
    // GNU ld's choice for a section without >REGION: the first region whose
    // attributes the section has one of and none of whose refused ones.
    auto attributes = placement.attributes;
    for (std::size_t index = 0; index < script_.regions.size(); ++index) {
        const auto& region = script_.regions[index];
        if ((region.flags & attributes) != 0 && (region.not_flags & attributes) == 0) return index;
    }
    return regions_.size() - 1;
}

void Link::expression_error(const script::Expression& expression, std::string_view message) {
    expression_failed_ = true;
    if (final_) diagnostics_.error(expression.location, message);
}

void Link::collected_reference(const script::Expression& expression, std::string_view kind,
                               std::string_view name) {
    expression_failed_ = true;
    if (final_) {
        const auto where = assignment_location_.file ? assignment_location_ : expression.location;
        const auto hint = script_.images
            ? "keep its input with [[keep]] on the section or extern(...)"
            : "keep its input section with KEEP(...)";
        diagnostics_.error(where, std::string(kind) + " '" + std::string(name) +
            "' was removed by --gc-sections; " + hint);
    }
}

Link::Value Link::location_counter() {
    if (current_ && current_->output) return Value{dot_, Value::Kind::Relative, current_->output};
    from_dot_ = true;
    return Value{dot_, Value::Kind::Absolute, nullptr};
}

std::optional<Link::Value> Link::combine(std::string_view op, const Value& left, const Value& right,
                                         const script::Expression& where) {
    using V = Value::Kind;
    // GNU ld's rules, with a relative value as an offset into its section:
    // values of two sections are both made absolute; a plain number takes
    // the other value's section; arithmetic on values of one section gives
    // a plain number (absolute outside output sections), comparisons give
    // a plain number, and ALIGN, MAX, and MIN keep the section.
    auto a = script_.images ? left.value : raw(left);
    auto b = script_.images ? right.value : raw(right);
    Value section = left.kind == V::Number ? right : left;
    bool same = left.kind == right.kind && left.section == right.section;
    if (!script_.images && !same && left.kind != V::Number && right.kind != V::Number) {
        a = left.value;
        b = right.value;
        section = Value{0, V::Absolute, nullptr};
        same = true;
    }
    const auto in_section = [&](std::uint64_t value) {
        if (!script_.images && section.kind == V::Relative && section.section) value += section.section->address;
        return Value{value, section.kind, section.section};
    };
    const auto arithmetic = [&](std::uint64_t value) {
        if (script_.images) {
            if (op == "+" && (left.kind == V::Relative) != (right.kind == V::Relative))
                return Value{value, V::Relative, left.section ? left.section : right.section};
            if (op == "-" && left.kind == V::Relative && right.kind != V::Relative)
                return Value{value, V::Relative, left.section};
            return Value{value};
        }
        if (same) return Value{value, current_ ? V::Number : V::Absolute, nullptr};
        return in_section(value);
    };
    const auto truth = [](bool value) { return Value{value ? 1U : 0U, V::Number, nullptr}; };
    if (op == "+") return arithmetic(a + b);
    if (op == "-") return arithmetic(a - b);
    if (op == "*") return arithmetic(a * b);
    if (op == "/" || op == "%") {
        if (b == 0) {
            expression_error(where, "division by zero");
            return std::nullopt;
        }
        const auto sa = static_cast<std::int64_t>(a);
        const auto sb = static_cast<std::int64_t>(b);
        if (sa == INT64_MIN && sb == -1) return arithmetic(op == "/" ? a : 0);
        return arithmetic(static_cast<std::uint64_t>(op == "/" ? sa / sb : sa % sb));
    }
    if (op == "<<") return arithmetic(b >= 64 ? 0 : a << b);
    if (op == ">>") return arithmetic(b >= 64 ? 0 : a >> b);
    if (op == "&") return arithmetic(a & b);
    if (op == "|") return arithmetic(a | b);
    if (op == "^") return arithmetic(a ^ b);
    if (op == "<") return truth(a < b);
    if (op == "<=") return truth(a <= b);
    if (op == ">") return truth(a > b);
    if (op == ">=") return truth(a >= b);
    if (op == "==") return truth(a == b);
    if (op == "!=") return truth(a != b);
    if (op == "&&") return truth(a != 0 && b != 0);
    if (op == "||") return truth(a != 0 || b != 0);
    if (op == "ALIGN") {
        if (script_.images) return Value{align_up(a, b), left.kind, left.section};
        return in_section(align_up(a, b));
    }
    if (op == "MAX") return in_section(std::max(a, b));
    if (op == "MIN") return in_section(std::min(a, b));
    expression_error(where, "unsupported operator '" + std::string(op) + "'");
    return std::nullopt;
}

std::optional<Link::Value> Link::format_field(const script::Image& image, const script::Expression& expr) {
    const auto parameters = parameters_.find(&image);
    if (parameters == parameters_.end()) return {};
    if (const auto it = parameters->second.find(expr.name); it != parameters->second.end()) return it->second;
    if (!expr.name.starts_with("image.")) return {};
    if (expr.name == "image.big_endian") return Value{object_.big_endian};
    if (expr.name == "image.shared") return Value{dll_ || options_.shared};
    if (expr.name == "image.strip_all") return Value{options_.strip_all};
    if (expr.name == "image.flags") return Value{target_->output_flags()};
    if (expr.name == "image.bits") return Value{object_.elf64 ? 64U : 32U};
    if (expr.name == "image.machine") return Value{input_machine_.value_or(object_.machine)};
    if (expr.name == "image.entry") {
        if (!image.entry) return Value{entry_address()};
        auto* saved = active_format_;
        auto* state = output_state_;
        active_format_ = nullptr;
        output_state_ = nullptr;
        const auto value = evaluate(*image.entry);
        output_state_ = state;
        active_format_ = saved;
        if (!value) return {};
        return Value{mask(value->value)};
    }
    if (const auto field = image_values_.find(image.name + expr.name.substr(5)); field != image_values_.end())
        return field->second;
    return {};
}

std::optional<Link::Value> Link::image_symbol(const script::Expression& expression) {
    using V = Value::Kind;
    if (active_format_) {
        if (auto value = format_field(*active_format_, expression)) return value;
    }
    if (image_word_) {
        const auto earlier = image_word_->earlier.find(expression.name);
        if (earlier != image_word_->earlier.end()) return earlier->second;
    }
    if (const auto found = image_values_.find(expression.name); found != image_values_.end()) return found->second;
    const auto* target = find(expression.name);
    if (!target || !target->defined() || target->script) {
        expression_error(expression, "name '" + expression.name + "' used before its definition");
        return std::nullopt;
    }
    if (!target->section) return Value{target->value};
    if (target->section->collected) {
        collected_reference(expression, "symbol", expression.name);
        return std::nullopt;
    }
    const auto* input = target->section;
    if (!input->included() || !input->output || (input->merged && !input->merged->output)) {
        expression_error(expression, "section defining '" + expression.name + "' has not been placed");
        return std::nullopt;
    }
    return Value{section_address(*input, target->value), V::Relative, input->output};
}

std::optional<Link::Value> Link::evaluate(const script::Expression& expression) {
    using Kind = script::Expression::Kind;
    using V = Value::Kind;
    if (!sort_entry_.empty() && expression.kind == Kind::Dot) return Value{sort_address_};
    if (output_state_ && (expression.kind == Kind::Symbol || expression.kind == Kind::Dot ||
                          expression.kind == Kind::String || expression.kind == Kind::Index ||
                          (expression.kind == Kind::Function && expression.name != "align" &&
                           expression.name != "DEFINED" && expression.name != "size"))) {
        return evaluate_output(expression);
    }
    switch (expression.kind) {
    case Kind::String:
    case Kind::Index:
        expression_error(expression, "output expression outside an output");
        return std::nullopt;
    case Kind::Number:
        // A number is absolute outside output sections and plain inside.
        return Value{expression.number, current_ ? V::Number : V::Absolute, nullptr};
    case Kind::Dot:
        if (script_.images && !current_) {
            expression_error(expression, "'.' requires a section body");
            return std::nullopt;
        }
        return location_counter();
    case Kind::Symbol: {
        if (script_.images) {
            if (expression.name == ".v") {
                if (current_) return location_counter();
                return image_run_section_ ? Value{dot_, V::Relative, image_run_section_} : Value{dot_};
            }
            if (expression.name == ".p") {
                const bool loaded_section = current_ && current_->statement &&
                    current_->statement->kind != script::OutputSection::Kind::NoLoad;
                return Value{mask(physical_ + (loaded_section ? dot_ - section_base_ : 0))};
            }
            return image_symbol(expression);
        }
        auto* target = find(expression.name);
        if (target && target->section && target->section->collected) {
            collected_reference(expression, "symbol", expression.name);
            return std::nullopt;
        }
        if (target && !target->defined()) {
            const auto pending = pending_provides_.find(expression.name);
            if (pending != pending_provides_.end()) {
                define_assignment(*target, *pending->second);
            }
        }
        if (!target || !target->defined()) {
            expression_error(expression, "undefined symbol '" + expression.name +
                                             "' referenced in expression");
            return std::nullopt;
        }
        // A forward assignment has no value until layout has evaluated it.
        // In particular, its initial zero must not select a conditional arm.
        if (target->script && !target->script_value_known) {
            expression_error(expression, "value of '" + expression.name + "' is not yet known");
            return std::nullopt;
        }
        if (target->script && target->output && !target->absolute) {
            return Value{target->value, V::Relative, target->output};
        }
        if (!target->script && target->section) {
            return Value{section_address(*target->section, target->value), V::Relative, target->section->output};
        }
        // An absolute symbol is a plain number inside an output section.
        return Value{target->value, current_ ? V::Number : V::Absolute, nullptr};
    }
    case Kind::Unary: {
        auto operand = evaluate(*expression.operands[0]);
        if (!operand) return std::nullopt;
        // GNU ld applies the operator to the value (an offset for a relative
        // one) and keeps its section.
        const auto value = script_.images ? operand->value : raw(*operand);
        if (script_.images && expression.op != "+") *operand = Value{value};
        auto result = value;
        if (expression.op == "-") result = ~value + 1;
        if (expression.op == "~") result = ~value;
        if (expression.op == "!") result = value == 0 ? 1U : 0U;
        operand->value += result - value;
        return operand;
    }
    case Kind::Conditional: {
        const auto condition = evaluate(*expression.operands[0]);
        if (!condition) return std::nullopt;
        return evaluate(*expression.operands[raw(*condition) != 0 ? 1 : 2]);
    }
    case Kind::Binary: {
        const auto left = evaluate(*expression.operands[0]);
        if (script_.images && left && ((expression.op == "&&" && left->value == 0) ||
                                      (expression.op == "||" && left->value != 0))) {
            return Value{left->value != 0 ? 1U : 0U};
        }
        const auto right = evaluate(*expression.operands[1]);
        if (!left || !right) return std::nullopt;
        return combine(expression.op, *left, *right, expression);
    }
    case Kind::Function:
        break;
    }
    const auto& name = expression.name;
    const auto argument = [&](std::size_t index) { return evaluate(*expression.operands[index]); };
    const auto section = [&]() -> OutputSection* {
        const auto& section_name = expression.operands[0]->name;
        if (section_name == "NEXT_SECTION") {
            // The next output section statement that exists.
            for (std::size_t index = step_index_ + 1; index < steps_.size(); ++index) {
                const auto* placement = steps_[index].placement;
                if (placement && placement->output && placement->created) return placement->output;
            }
            return nullptr;
        }
        auto* output = output_named(section_name);
        if (!output) {
            expression_error(expression, "undefined section '" + section_name +
                                             "' referenced in expression");
        }
        return output;
    };
    if (script_.images && (name == "read16" || name == "read32" || name == "read64")) {
        const auto at = argument(0);
        if (!at) return {};
        const unsigned width = name == "read16" ? 2 : name == "read32" ? 4 : 8;
        if (sort_entry_.empty() || at->value > sort_entry_.size() || width > sort_entry_.size() - at->value) {
            expression_error(expression, sort_entry_.empty() ? "entry read requires a sort_entries key" :
                                                               "read outside sort_entries entry");
            return {};
        }
        std::uint64_t value = 0;
        for (unsigned i = 0; i < width; ++i)
            value |= std::uint64_t{sort_entry_[at->value + i]} << (8 * (object_.big_endian ? width - 1 - i : i));
        return Value{value};
    }
    if (name == "ALIGN" || name == "NEXT" || name == "BLOCK" || (script_.images && name == "align")) {
        if (expression.operands.size() == 2) {
            const auto value = argument(0);
            const auto alignment = argument(1);
            if (!value || !alignment) return std::nullopt;
            if (script_.images && (alignment->value == 0 || (alignment->value & (alignment->value - 1)) != 0)) {
                expression_error(expression, "alignment must be a nonzero power of two");
                return std::nullopt;
            }
            auto result = combine("ALIGN", *value, *alignment, expression);
            if (result && !output_state_) result->value = mask(result->value);
            return result;
        }
        const auto alignment = argument(0);
        if (!alignment) return std::nullopt;
        if (name == "NEXT") return Value{mask(align_up(dot_, alignment->value)), Value::Kind::Absolute, nullptr};
        auto result = location_counter();
        result.value = mask(align_up(dot_, alignment->value));
        return result;
    }
    if (script_.images && name == "size") {
        // Laid out from an address aligned to the largest of their alignments.
        std::uint64_t size = 0;
        if (const auto found = measured_.find(&expression); found != measured_.end()) {
            const auto& measurement = active_format_ ? found->second.at(active_format_->name)
                                                     : found->second.begin()->second;
            for (const auto& exact : measurement.exact) {
                if (exact.sections.empty() || !std::ranges::all_of(exact.sections, &InputSection::collected)) continue;
                collected_reference(expression, exact.name->source ? "source name" : "input section",
                                    exact.name->pattern);
                return std::nullopt;
            }
            for (const auto* input : measurement.sections) {
                if (input->included()) size = align_up(size, input->alignment) + input->size;
            }
        }
        return Value{size};
    }
    if (name == "ABSOLUTE") {
        const auto value = argument(0);
        if (!value) return std::nullopt;
        from_dot_ = false;
        return Value{value->value, Value::Kind::Absolute, nullptr};
    }
    if (name == "MAX" || name == "MIN") {
        const auto a = argument(0);
        const auto b = argument(1);
        if (!a || !b) return std::nullopt;
        return combine(name, *a, *b, expression);
    }
    if (name == "LOG2CEIL") {
        const auto value = argument(0);
        if (!value) return std::nullopt;
        std::uint64_t result = 0;
        while (result < 64 && (std::uint64_t{1} << result) < raw(*value)) ++result;
        return Value{result, Value::Kind::Number, nullptr};
    }
    if (name == "ADDR" || name == "LOADADDR" || name == "SIZEOF" || name == "ALIGNOF") {
        auto* output = section();
        if (!output) {
            if (expression.operands[0]->name == "NEXT_SECTION") {
                return Value{0, Value::Kind::Number, nullptr};
            }
            return std::nullopt;
        }
        if (name == "ADDR") return Value{output->address, Value::Kind::Relative, output};
        if (name == "LOADADDR") return Value{output->load_address, Value::Kind::Absolute, nullptr};
        if (name == "SIZEOF") return Value{output->size, Value::Kind::Number, nullptr};
        return Value{output->alignment, Value::Kind::Number, nullptr};
    }
    if (name == "SIZEOF_HEADERS") {
        uses_headers_size_ = true;
        return Value{headers_size(), Value::Kind::Number, nullptr};
    }
    if (name == "DEFINED") {
        const auto& symbol_name = expression.operands[0]->name;
        if (script_.images) {
            const bool assigned = image_word_ ? image_word_->earlier.contains(symbol_name) :
                                               image_values_.contains(symbol_name);
            if (assigned) return Value{1};
        }
        const auto* target = find(symbol_name);
        const bool defined = target && target->defined() &&
                             (!target->script || (!script_.images && assigned_.contains(symbol_name)));
        return Value{defined ? 1U : 0U, Value::Kind::Number, nullptr};
    }
    if (name == "ORIGIN" || name == "LENGTH") {
        const auto& region_name = expression.operands[0]->name;
        const auto index = region_index(region_name);
        if (index >= script_.regions.size()) {
            expression_error(expression, "undefined memory region '" + region_name + "'");
            return std::nullopt;
        }
        const auto& region = script_.regions[index];
        const auto value = evaluate(name == "ORIGIN" ? *region.origin : *region.length);
        if (!value) return std::nullopt;
        if (name == "LENGTH") return Value{value->value, Value::Kind::Number, nullptr};
        auto result = location_counter();
        result.value = value->value;
        return result;
    }
    if (name == "CONSTANT") {
        const bool maximum = expression.operands[0]->name == "MAXPAGESIZE";
        return Value{maximum ? page_size_ : std::min<std::uint64_t>(page_size_, 0x1000), Value::Kind::Number,
                     nullptr};
    }
    if (name == "SEGMENT_START") {
        const auto value = argument(1);
        if (!value) return std::nullopt;
        auto result = location_counter();
        result.value = value->value;
        return result;
    }
    if (name == "DATA_SEGMENT_ALIGN" || name == "DATA_SEGMENT_RELRO_END" || name == "DATA_SEGMENT_END") {
        if (current_) {
            expression_error(expression, name + " is only allowed outside output sections");
            return std::nullopt;
        }
        if (name == "DATA_SEGMENT_END") {
            const auto value = argument(0);
            if (!value) return std::nullopt;
            if (segment_phase_ == SegmentPhase::AlignSeen || segment_phase_ == SegmentPhase::RelroSeen) {
                segment_phase_ = SegmentPhase::EndSeen;
                segment_end_ = value->value;
            }
            return value;
        }
        const auto first = argument(0);
        const auto second = argument(1);
        if (!first || !second) return std::nullopt;
        if (name == "DATA_SEGMENT_RELRO_END") {
            if (segment_phase_ != SegmentPhase::AlignSeen) {
                expression_error(expression, "DATA_SEGMENT_RELRO_END without DATA_SEGMENT_ALIGN");
                return std::nullopt;
            }
            segment_phase_ = SegmentPhase::RelroSeen;
            if (relro_enabled_) {
                relro_offset_ = first->value;
                relro_end_ = second->value + relro_offset_;
                if (relro_base_) {
                    relro_end_ = align_up(relro_end_, relro_page_);
                    return Value{mask(relro_end_ - relro_offset_), Value::Kind::Absolute, nullptr};
                }
            }
            return second;
        }
        // GNU ld's choice between the next page at the same offset and the
        // form that saves a common page.
        const auto maximum = first->value;
        const auto common = second->value;
        if (maximum == 0 || (maximum & (maximum - 1)) != 0 || common == 0 || (common & (common - 1)) != 0) {
            expression_error(expression, "DATA_SEGMENT_ALIGN takes powers of two");
            return std::nullopt;
        }
        if (segment_phase_ != SegmentPhase::None) {
            expression_error(expression, "DATA_SEGMENT_ALIGN is used more than once");
            return std::nullopt;
        }
        std::uint64_t result = align_up(dot_, maximum);
        if (relro_base_) {
            result = *relro_base_;
        } else if (segment_adjust_) {
            if (common < maximum) result += (dot_ + common - 1) & (maximum - common);
        } else if (!relro_enabled_) {
            result += dot_ & (maximum - 1);
        }
        segment_phase_ = SegmentPhase::AlignSeen;
        segment_base_ = result;
        segment_common_page_ = common;
        relro_page_ = maximum;
        return Value{mask(result), Value::Kind::Absolute, nullptr};
    }
    expression_error(expression, "unsupported function '" + name + "'");
    return std::nullopt;
}

OutputSection* Link::section_for_dot() const {
    // GNU ld's rule for a symbol assigned from `.` outside output sections:
    // the last allocated section entered, or after an assignment to `.` the
    // next existing one (unless that follows `_end`), each moved back to the
    // nearest allocated section in the output.
    const auto emitted = [&](std::size_t index) {
        const auto* placement = steps_[index].placement;
        return placement && placement->output && placement->emitted;
    };
    const auto statement = [&](std::size_t index) {
        return steps_[index].placement ||
               (steps_[index].command && std::holds_alternative<script::OutputSection>(*steps_[index].command));
    };
    // The nearest emitted allocated section at or before step `index`.
    const auto at_or_before = [&](std::size_t index) -> OutputSection* {
        for (std::size_t other = std::min(index + 1, steps_.size()); other-- > 0;) {
            if (emitted(other) && steps_[other].placement->output->alloc()) return steps_[other].placement->output;
        }
        return nullptr;
    };
    if (!current_section_ || prefer_next_) {
        std::optional<std::size_t> next;
        for (std::size_t index = step_index_ + 1; index < steps_.size(); ++index) {
            if (statement(index) && (after_end_[index] || emitted(index))) {
                next = index;
                break;
            }
        }
        if (!current_section_ || !next || !after_end_[*next]) {
            if (!next) return at_or_before(steps_.size() - 1);
            if (!emitted(*next)) return nullptr;
            return at_or_before(*next);
        }
    }
    std::size_t current = 0;
    while (current < steps_.size() && steps_[current].placement != current_section_) ++current;
    if (auto* section = at_or_before(current)) return section;
    for (std::size_t index = 0; index < steps_.size(); ++index) {
        if (emitted(index) && steps_[index].placement->output->alloc()) return steps_[index].placement->output;
    }
    return nullptr;
}

const OutputSection* Link::nearby_section(const OutputSection& section, std::uint64_t address) const {
    // GNU ld's home for a symbol of an output section that was left out:
    // the neighbor in the same region (else any) most like the section, as
    // GNU ld judges by flags, or the following one when the symbol's address
    // is not below it.
    std::size_t position = steps_.size();
    for (std::size_t index = 0; index < steps_.size(); ++index) {
        if (steps_[index].placement && steps_[index].placement->output == &section) position = index;
    }
    if (position == steps_.size()) return nullptr;
    const auto& removed = *steps_[position].placement;
    // GNU ld's view of the flags: a section of assignments alone has none.
    const bool inputs = std::any_of(removed.items.begin(), removed.items.end(),
                                    [](const Placement::Item& item) { return !item.sections.empty(); });
    // With no input or contents, BFD creates the section when an
    // expression first takes its address. Its neighbours are at that point.
    if (!inputs && std::ranges::all_of(removed.items, [](const auto& item) {
            return item.item && std::holds_alternative<script::InputPattern>(*item.item);
        })) {
        if (const auto where = addressed_sections_.find(section.name); where != addressed_sections_.end()) {
            const auto* command = &script_.commands[where->second];
            const auto at = std::ranges::find(steps_, command, &Step::command);
            if (at != steps_.end()) position = static_cast<std::size_t>(at - steps_.begin());
        }
    }
    const auto flags = inputs ? section.flags : 0;
    const auto loaded = [](const Placement& placement) {
        return (placement.attributes & script::region_loaded) != 0;
    };
    for (const bool match : {true, false}) {
        const Placement* previous = nullptr;
        const Placement* next = nullptr;
        for (std::size_t index = position; index-- > 0;) {
            const auto* other = steps_[index].placement;
            if (other && other->output && other->emitted &&
                (!match || other->region_index == removed.region_index)) {
                previous = other;
                break;
            }
        }
        for (std::size_t index = position + 1; index < steps_.size(); ++index) {
            const auto* other = steps_[index].placement;
            if (other && other->output && other->emitted &&
                (!match || other->region_index == removed.region_index)) {
                next = other;
                break;
            }
        }
        const Placement* best = next;
        if (!previous) {
        } else if (!next) {
            best = previous;
        } else if (((previous->output->flags ^ next->output->flags) & elf::shf_alloc) != 0 ||
                   loaded(*previous) != loaded(*next)) {
            if (((next->output->flags ^ flags) & elf::shf_alloc) != 0 || (loaded(*previous) && !loaded(*next))) {
                best = previous;
            }
        } else if (((previous->output->flags ^ next->output->flags) & elf::shf_write) != 0) {
            if (((next->output->flags ^ flags) & elf::shf_write) != 0) best = previous;
        } else if (((previous->output->flags ^ next->output->flags) & elf::shf_execinstr) != 0) {
            if (((next->output->flags ^ flags) & elf::shf_execinstr) != 0) best = previous;
        } else if (address < next->output->address) {
            best = previous;
        }
        if (best) return best->output;
    }
    return nullptr;
}

std::optional<Link::Value> Link::evaluate_assignment(const script::Assignment& assignment) {
    const auto outer = assignment_location_;
    assignment_location_ = assignment.location;
    auto value = evaluate(*assignment.value);
    assignment_location_ = outer;
    return value;
}

void Link::assign(const script::Assignment& assignment, OutputSection* section, bool final) {
    if (assignment.provide && !assignment.active) return;
    if (!script_.images && assignment.symbol != ".") {
        const auto* target = find(assignment.symbol);
        // An inactive PROVIDE.
        if (!target || !target->script) return;
    }
    from_dot_ = false;
    auto value = evaluate_assignment(assignment);
    if (!value) return;
    if (assignment.op != "=") {
        // SYMBOL op= VALUE is SYMBOL = SYMBOL op VALUE.
        script::Expression name;
        name.kind = assignment.symbol == "." ? script::Expression::Kind::Dot : script::Expression::Kind::Symbol;
        name.name = assignment.symbol;
        name.location = assignment.location;
        const auto current = evaluate(name);
        if (!current) return;
        const auto op = std::string_view(assignment.op).substr(0, assignment.op.size() - 1);
        value = combine(op, *current, *value, *assignment.value);
        if (!value) return;
    }
    // Inside an output section a plain number is an offset from its start.
    if (!script_.images && value->kind == Value::Kind::Number) {
        if (section) {
            value = Value{section_base_ + value->value, Value::Kind::Relative, section};
        } else {
            value->kind = Value::Kind::Absolute;
        }
    }
    if (assignment.symbol == ".") {
        const std::uint64_t target = mask(value->value);
        if (section && target < dot_) {
            if (final || script_.images) {
                diagnostics_.error(assignment.location, "cannot move the location counter backwards (from " +
                                                            hex(dot_) + " to " + hex(target) + ")");
            }
            expression_failed_ = true;
            return;
        }
        if (!section) prefer_next_ = true;
        dot_ = target;
        return;
    }
    if (script_.images) {
        image_values_[assignment.symbol] = *value;
        if (!assignment.defines_symbol || !final) return;
    } else if (end_symbol(assignment.symbol)) found_end_ = true;
    auto& target = symbol(assignment.symbol);
    target.kind = Symbol::Kind::Defined;
    target.script = true;
    target.section = nullptr;
    target.value = mask(value->value);
    target.script_value_known = true;
    target.absolute = false;
    if (value->kind == Value::Kind::Relative) {
        target.output = value->section;
    } else if (!script_.images && !section && from_dot_) {
        // An absolute value from `.` outside output sections, listed in
        // a neighboring section.
        target.output = section_for_dot();
        target.absolute = target.output != nullptr;
    } else {
        target.output = nullptr;
    }
    assigned_.insert(assignment.symbol);
}

std::uint64_t Link::assigned_value(const script::Assignment& assignment) const {
    if (assignment.symbol == ".") return dot_;
    if (script_.images) {
        const auto value = image_values_.find(assignment.symbol);
        return value == image_values_.end() ? 0 : value->second.value;
    }
    const auto* target = find(assignment.symbol);
    return target ? target->value : 0;
}

std::optional<Link::Value> Link::evaluate_outside_section(const script::Expression& expression) {
    const auto saved = current_;
    current_ = nullptr;
    const auto value = evaluate(expression);
    current_ = saved;
    return value;
}

std::optional<std::vector<std::uint8_t>> Link::fill_pattern(const script::Fill& fill) {
    // A bare hexadecimal literal gives its digits as the pattern (GNU ld
    // takes it whole); any other value its low four bytes, big-endian.
    const auto& expression = *fill.value;
    std::vector<std::uint8_t> pattern;
    if (expression.kind == script::Expression::Kind::Number && !expression.digits.empty()) {
        const auto& digits = expression.digits;
        std::size_t remaining = digits.size();
        unsigned value = 0;
        for (const char c : digits) {
            const unsigned digit = c <= '9' ? static_cast<unsigned>(c - '0')
                                            : static_cast<unsigned>((std::tolower(static_cast<unsigned char>(c)) - 'a') + 10);
            value = (value << 4U) + digit;
            --remaining;
            if ((remaining & 1U) == 0) {
                pattern.push_back(static_cast<std::uint8_t>(value));
                value = 0;
            }
        }
        return pattern;
    }
    const auto value = evaluate_outside_section(expression);
    if (!value) return std::nullopt;
    for (const unsigned shift : {24U, 16U, 8U, 0U}) pattern.push_back(static_cast<std::uint8_t>(value->value >> shift));
    return pattern;
}

// Solve start = align_down(ceiling - body_size(start), alignment).
// Inputs have already been selected. Only this body's addresses are provisional.
std::optional<std::uint64_t> Link::end_at_start(Placement& placement, std::uint64_t ceiling,
                                                std::uint64_t alignment) {
    const auto earlier = image_values_;
    std::uint64_t start = 0;
    for (unsigned pass = 0; pass < 64; ++pass) {
        lay_out_body(placement, start, std::nullopt, false);
        image_values_ = earlier;
        for (const auto& item : placement.items) {
            for (auto* input : item.sections) input->output = nullptr;
        }
        if (diagnostics_.errors()) return std::nullopt;
        if (expression_failed_) break;
        const auto size = dot_ - start;
        if (size > ceiling) {
            diagnostics_.error(placement.statement->end_at->location, "section does not fit below end_at address");
            return std::nullopt;
        }
        const auto next = (ceiling - size) & ~(alignment - 1);
        if (next != mask(next)) {
            diagnostics_.error(placement.statement->end_at->location, "end_at start exceeds the address range");
            return std::nullopt;
        }
        if (next == start) return start;
        start = next;
    }
    diagnostics_.error(placement.statement->end_at->location, "end_at placement did not converge");
    return std::nullopt;
}

std::optional<std::uint64_t> Placement::OrderAnchor::start(std::uint64_t minimum, std::uint64_t limit) const {
    const auto base = std::max(address, minimum);
    const auto remainder = (base - address) % alignment;
    const auto adjustment = remainder ? alignment - remainder : 0;
    if (base > limit || adjustment > limit - base) return std::nullopt;
    return base + adjustment;
}

void Link::lay_out_body(Placement& placement, std::uint64_t start, std::optional<std::uint64_t> subalign,
                        bool final) {
    auto* output = placement.output;
    const auto* statement = placement.statement;
    const bool image = statement && !statement->image.empty();
    output->address = start;
    if (image) {
        output->load_address = physical_;
        image_values_[output->name + ".v"] = Value{start, Value::Kind::Relative, output};
    }
    dot_ = start;
    section_base_ = start;
    current_ = &placement;
    sizing_.reset();
    const script::Fill* fill = statement && statement->fill ? &*statement->fill : nullptr;
    const auto pad = [&](std::uint64_t from) {
        if (final && dot_ > from) placement.padding.push_back({from - start, dot_ - from, fill});
    };
    const auto order_pad = [&](std::uint64_t offset, std::uint64_t base = 0) {
        const auto from = dot_;
        if (offset > mask(~std::uint64_t{}) - start - base || base + offset < dot_ - start) {
            if (final) diagnostics_.command_error("stable section order overflows a slot in '" + output->name + "'");
            expression_failed_ = true;
            return;
        }
        dot_ = start + base + offset;
        pad(from);
    };
    for (auto& item : placement.items) {
        if (image && final && item.item && (std::holds_alternative<script::Emit>(*item.item) ||
                                           std::holds_alternative<script::Data>(*item.item))) {
            // Replay fixed fields with the values in scope at this statement.
            auto& word = image_words_[&item];
            const auto capture = [&](const auto& self, const script::Expression& expression) -> void {
                if (expression.kind == script::Expression::Kind::Symbol) {
                    if (const auto found = image_values_.find(expression.name); found != image_values_.end())
                        word.earlier.try_emplace(expression.name, found->second);
                }
                for (const auto& operand : expression.operands) self(self, *operand);
            };
            if (const auto* data = std::get_if<script::Data>(item.item)) capture(capture, *data->value);
            else {
                const auto record = [&](const auto& self, const script::Emit& emit) -> void {
                    for (const auto& arg : emit.args) capture(capture, *arg);
                    for (const auto& child : emit.body) self(self, child);
                };
                record(record, std::get<script::Emit>(*item.item));
            }
        }
        if (!item.item || std::holds_alternative<script::InputPattern>(*item.item)) {
            item.offset = dot_ - start;
            item.order_offset = item.order_end ? placement.order_phase_offset(start) : 0;
            if (item.order_anchor) {
                const auto limit = mask(~std::uint64_t{});
                const auto at = dot_ <= limit && item.order_reserve <= limit - dot_
                              ? item.order_anchor->start(dot_ + item.order_reserve, limit) : std::nullopt;
                if (!at) {
                    if (final) diagnostics_.command_error("stable section order exceeds the address space in '" +
                                                          output->name + "'");
                    expression_failed_ = true;
                    return;
                }
                item.order_offset = *at - start;
                order_pad(item.order_offset);
            }
            bool pad_end = item.order_end.has_value();
            for (auto* section : item.sections) {
                // An input folded into another has no placement or padding of its own.
                if (!section->included() || (section->merged && section->merged != section)) {
                    section->output = output;
                    section->offset = dot_ - start;
                    continue;
                }
                if (item.order_end) {
                    const auto slot = item.order_slots.find(section);
                    if (slot != item.order_slots.end()) {
                        order_pad(slot->second, item.order_offset);
                        if (dot_ % section->alignment != 0) {
                            if (final) diagnostics_.command_error("stable section order misaligns " + section->name);
                            expression_failed_ = true;
                        }
                    } else if (pad_end && section->size == 0) {
                        order_pad(*item.order_end, item.order_offset);
                        pad_end = false;
                    }
                }
                const auto from = dot_;
                dot_ = align_up(dot_, subalign ? *subalign : section->alignment);
                pad(from);
                section->output = output;
                section->offset = dot_ - start;
                dot_ += section->size;
            }
            if (pad_end) order_pad(*item.order_end, item.order_offset);
        } else if (const auto* emit = std::get_if<script::Emit>(item.item)) {
            item.offset = dot_ - start;
            if (!size_statement(item, *emit)) break;
        } else if (const auto* data = std::get_if<script::Data>(item.item)) {
            item.offset = dot_ - start;
            if (!image) {
                // GNU data operands use the absolute section, with `.` at the field.
                if (const auto value = evaluate_outside_section(*data->value)) item.value = value->value;
            }
            dot_ += data->size;
        } else if (const auto* assignment = std::get_if<script::Assignment>(item.item)) {
            const auto from = dot_;
            assign(*assignment, output, final);
            pad(from);
            if (dot_ != from && (!image || final)) placement.advanced = true;
            item.value = assigned_value(*assignment);
        } else if (const auto* check = std::get_if<script::Assert>(item.item)) {
            if (image && !final) continue;
            const auto value = evaluate(*check->condition);
            if (final && value && value->value == 0) diagnostics_.error(check->location, check->message);
        } else if (const auto* pattern = std::get_if<script::Fill>(item.item)) {
            fill = pattern;
        }
    }
    current_ = nullptr;
}

void Link::lay_out_section(Placement& placement, bool final) {
    // GNU ld's sizing of an output section statement.
    auto* output = placement.output;
    const auto* statement = placement.statement;
    const bool image = statement && !statement->image.empty();
    placement.emitted = false;
    if (final) placement.padding.clear();
    const auto outer = dot_;
    std::optional<std::uint64_t> fixed;
    if (image) fixed = dot_;
    if (options_.relocatable && !statement) fixed = 0;
    if (output) {
        for (const auto& [name, start] : options_.section_starts) {
            if (name == output->name) fixed = start;
        }
    }
    if (!fixed && statement && statement->address) {
        if (const auto value = evaluate(*statement->address)) fixed = mask(value->value);
    }
    if (!output || (!placement.created && !image)) return;
    if (fixed) dot_ = *fixed;
    const bool alloc = output->alloc();
    const bool loaded = (placement.attributes & script::region_loaded) != 0;
    bool has_inputs = false;
    for (const auto& item : placement.items) {
        if (!item.sections.empty()) has_inputs = true;
    }
    std::uint64_t statement_alignment = 1;
    if (!image && statement && statement->alignment) {
        if (const auto value = evaluate(*statement->alignment)) statement_alignment = std::max<std::uint64_t>(value->value, 1);
    }
    std::optional<std::uint64_t> ceiling;
    if (image) {
        if (statement && statement->alignment) {
            const auto value = evaluate(*statement->alignment);
            if (!value) return;
            statement_alignment = value->value;
        }
        if (statement_alignment == 0 || (statement_alignment & (statement_alignment - 1)) != 0) {
            diagnostics_.error(statement->location, "alignment must be a nonzero power of two");
            return;
        }
        if (statement->end_at) {
            const auto value = evaluate(*statement->end_at);
            if (!value) return;
            ceiling = value->value;
            placement.end_at = ceiling;
        }
        fixed = mask(align_up(dot_, statement_alignment));
        physical_ = mask(align_up(physical_, statement_alignment));
    }
    std::optional<std::uint64_t> subalign;
    if (statement && statement->subalign) {
        if (const auto value = evaluate(*statement->subalign)) subalign = std::max<std::uint64_t>(value->value, 1);
    }
    // SUBALIGN replaces the alignment of the section and of its inputs.
    std::uint64_t alignment = std::max(output->alignment, statement_alignment);
    if (subalign && has_inputs) alignment = *subalign;
    const std::size_t default_index = regions_.size() - 1;
    std::size_t region = default_index;
    if (statement && !statement->region.empty()) {
        region = region_index(statement->region);
    } else if (!statement && !placement.region.empty()) {
        region = region_index(placement.region);
    } else if (statement && !fixed && !statement->load_region.empty()) {
        // An AT> region without >REGION or an address is also the region.
        region = region_index(statement->load_region);
    }
    // A non-allocated orphan sits at address 0; a non-allocated script
    // section without an address at its region's next address, as in GNU
    // ld (so debugging sections need an address of 0 in scripts).
    const bool unallocated = !alloc && has_inputs;
    std::uint64_t start = 0;
    std::uint64_t section_alignment = alignment;
    if (unallocated && !fixed && !statement) {
        start = 0;
    } else if (!fixed) {
        if (region == default_index && (alloc || loaded)) region = default_region(placement);
        start = regions_[region].current;
        if (const auto& run = regions_[region].tbss_run;
            run && tbss(*output) && start == run->first) {
            start = run->second;
        }
    } else {
        start = *fixed;
        section_alignment = statement_alignment;
    }
    placement.region_index = region;
    const auto unaligned = start;
    start = mask(align_up(start, section_alignment));
    const auto delta = start - unaligned;
    if (final && fixed && delta != 0) {
        diagnostics_.warning(statement ? statement->location : SourceLocation{},
                             "start of section " + output->name + " changed by " + std::to_string(delta));
    }
    output->alignment = alignment;
    if (ceiling) {
        const auto base = end_at_start(placement, *ceiling, statement_alignment);
        if (!base) return;
        start = *base;
    }
    lay_out_body(placement, start, subalign, final);
    const auto size = dot_ - start;
    output->size = size;
    if (placement.start_symbol) placement.start_symbol->value = start;
    if (placement.stop_symbol) placement.stop_symbol->value = mask(start + size);
    if (image) {
        output->load_address = physical_;
        if (statement->kind != script::OutputSection::Kind::NoLoad) physical_ = mask(physical_ + size);
        dot_ = mask(start + size);
        placement.emitted = size != 0 || placement.keep;
        const bool relative = placement.emitted && output->alloc();
        if (relative) image_run_section_ = output;
        image_values_[output->name + ".v"] = relative ? Value{start, Value::Kind::Relative, output} : Value{start};
        image_values_[output->name + ".p"] = Value{output->load_address};
        image_values_[output->name + ".size"] = Value{size};
        return;
    }
    // An empty section that nothing keeps is left out, and without symbol
    // assignments ignored: `.` stays.
    placement.emitted = size != 0 || placement.keep;
    const bool ignored = !placement.emitted && !placement.symbols && !(statement && statement->update_dot);
    if (ignored) dot_ = outer;
    if (unallocated) {
        output->load_address = start;
        if (!ignored) dot_ = start + size;
        return;
    }
    if (final && !ignored && !fixed && region == default_index && alloc && !script_.regions.empty()) {
        const auto message = "no memory region specified for loadable section '" + output->name + "'";
        if (statement) {
            diagnostics_.error(statement->location, message);
        } else {
            diagnostics_.command_error(message);
        }
    }
    // The load address: AT(), the AT> region's next address, after an
    // OVERLAY's previous section, or the virtual address moved as far as
    // the region's last section was.
    auto& state = regions_[region];
    const auto load_index = placement.load_region.empty() ? regions_.size() : region_index(placement.load_region);
    const bool load_region = load_index < regions_.size();
    std::uint64_t load = start;
    if (statement && statement->load_address) {
        if (const auto value = evaluate(*statement->load_address)) load = value->value;
    } else if (load_region) {
        load = regions_[load_index].current;
        if (statement && statement->align_with_input) {
            load += delta;
        } else {
            load = align_up(load, load_index != region ? statement_alignment : section_alignment);
        }
    } else if (state.has_last && alloc) {
        if (start < state.last_address && size != 0 && start + size <= state.last_address) {
            load = start;
        } else {
            if (statement && statement->overlay == script::OutputSection::Overlay::Later) {
                load = state.last_load + state.last_size;
            } else {
                load = start + state.last_load - state.last_address;
            }
            load = align_up(load, section_alignment);
        }
    }
    load = mask(load);
    output->load_address = load;
    const auto position = ignored ? dot_ : start;
    if (((alloc && (size != 0 || (!state.has_last && start != load) ||
                    (state.has_last && position >= state.last_address))) ||
         (statement && statement->overlay == script::OutputSection::Overlay::First)) &&
        !load_region) {
        state.has_last = true;
        state.last_address = start;
        state.last_load = load;
        state.last_size = size;
    }
    if (ignored) return;
    if (alloc) {
        current_section_ = &placement;
        prefer_next_ = false;
    }
    if (tbss(*output)) {
        if (!state.tbss_run || state.current != state.tbss_run->first) state.tbss_run.emplace(start, start);
        state.tbss_run->second = start + size;
        dot_ = state.tbss_run->first;
    } else {
        state.tbss_run.reset();
        dot_ = start + size;
    }
    if (statement && statement->update_dot) {
        if (const auto value = evaluate(*statement->update_dot)) dot_ = mask(value->value);
    }
    if (!alloc && !loaded) return;
    const auto check = [&](std::size_t index, std::uint64_t base, bool addressed) {
        if (!final || index >= script_.regions.size()) return;
        const auto& entry = script_.regions[index];
        const auto origin = evaluate(*entry.origin);
        const auto length = evaluate(*entry.length);
        if (!origin || !length) return;
        const auto current = regions_[index].current;
        const auto end = origin->value + length->value;
        if ((current < origin->value || current - origin->value > length->value) &&
            (current != end || base == 0)) {
            const auto where = statement ? statement->location : SourceLocation{};
            if (addressed) {
                diagnostics_.error(where, "address " + hex(current) + " of section '" + output->name +
                                              "' is not within region '" + entry.name + "'");
            } else {
                diagnostics_.error(where, "section '" + output->name + "' will not fit in region '" +
                                              entry.name + "'");
            }
        }
    };
    state.current = dot_;
    check(region, start, fixed.has_value());
    if (load_region && load_index != region && (loaded || (statement && statement->align_with_input))) {
        regions_[load_index].current = load + size;
        check(load_index, load, false);
    }
}

bool Link::layout_pass(bool final) {
    final_ = final;
    expression_failed_ = false;
    dot_ = 0;
    current_ = nullptr;
    assigned_.clear();
    current_section_ = nullptr;
    prefer_next_ = false;
    found_end_ = false;
    segment_phase_ = SegmentPhase::None;
    relro_end_ = 0;
    relro_input_ = false;
    for (std::size_t index = 0; index < regions_.size(); ++index) {
        regions_[index] = {};
        if (index < script_.regions.size()) {
            if (const auto origin = evaluate(*script_.regions[index].origin)) regions_[index].current = origin->value;
        }
    }
    for (std::size_t index = 0; index < steps_.size(); ++index) {
        step_index_ = index;
        auto& step = steps_[index];
        if (step.placement ||
            (step.command && std::holds_alternative<script::OutputSection>(*step.command))) {
            after_end_[index] = found_end_;
        }
        if (step.placement) {
            lay_out_section(*step.placement, final);
            if (relro_enabled_ && segment_phase_ == SegmentPhase::AlignSeen && step.placement->emitted &&
                !tbss(*step.placement->output)) {
                for (const auto& item : step.placement->items) {
                    if (item.item && std::holds_alternative<script::InputPattern>(*item.item) &&
                        std::ranges::any_of(item.sections, [](const auto* section) { return section->size != 0; }))
                        relro_input_ = true;
                }
            }
            continue;
        }
        if (!step.command) continue;
        if (const auto* assignment = std::get_if<script::Assignment>(step.command)) {
            assign(*assignment, nullptr, final);
            // A top-level assignment to `.` moves the default region.
            if (assignment->symbol == ".") regions_.back().current = dot_;
            step.value = assigned_value(*assignment);
        } else if (const auto* check = std::get_if<script::Assert>(step.command)) {
            const auto value = evaluate(*check->condition);
            if (final && value && value->value == 0) diagnostics_.error(check->location, check->message);
        }
    }
    return !(final && (expression_failed_ || diagnostics_.errors() != 0));
}

void Link::compute_output_attributes() {
    for (auto& placement : placements_) {
        placement->created = placement->statement && addressed_sections_.contains(placement->statement->name);
        placement->symbols = false;
        placement->attributes = 0;
        if (!placement->output) continue;
        auto& output = *placement->output;
        const auto* statement = placement->statement;
        output.sections.clear();
        output.flags = 0;
        output.alignment = 1;
        bool progbits = false;
        bool data = false;
        bool data_attribute = false;
        bool loaded = false;
        std::optional<std::uint32_t> type;
        std::optional<std::uint64_t> entry_size;
        bool mixed = false;
        // Mergeable flags survive when every input has the same ones.
        std::optional<std::uint64_t> merge_flags;
        const auto absorb = [&](const InputSection& section) {
            placement->created = true;
            output.flags |= section.flags;
            output.alignment = std::max(output.alignment, section.alignment);
            if (!section.nobits()) progbits = true;
            if (section.alloc() && !section.nobits()) {
                loaded = true;
                if ((section.flags & elf::shf_execinstr) == 0) data_attribute = true;
            }
            const auto merging = section.flags & (elf::shf_merge | elf::shf_strings);
            if (!type) {
                type = section.type;
                entry_size = section.entry_size;
                merge_flags = merging;
            } else {
                if (*type != section.type) mixed = true;
                if (*entry_size != section.entry_size) entry_size = 0;
                if (*merge_flags != merging) merge_flags = 0;
            }
        };
        for (const auto& item : placement->items) {
            if (item.order_end) placement->created = placement->keep = true;
            if (item.item && !std::holds_alternative<script::InputPattern>(*item.item)) {
                placement->created = true;
                if (std::holds_alternative<script::Data>(*item.item) ||
                    std::holds_alternative<script::Emit>(*item.item)) data = true;
                if (const auto* assignment = std::get_if<script::Assignment>(item.item)) {
                    if (assignment->symbol != ".") {
                        placement->symbols = true;
                    } else if (!trivial_dot_assignment(*assignment)) {
                        placement->keep = true;
                    }
                }
            }
            for (auto* section : item.sections) {
                if (section->included()) output.sections.push_back(section);
                absorb(*section);
            }
        }
        output.flags &= ~(elf::shf_merge | elf::shf_strings);
        if (!options_.relocatable) {
            output.flags &= ~(elf::shf_group | elf::shf_info_link | elf::shf_exclude | std::uint64_t{0x80});
        }
        output.entry_size = entry_size.value_or(0);
        if (output.entry_size != 0) output.flags |= merge_flags.value_or(0);
        using Kind = script::OutputSection::Kind;
        const auto kind = statement ? statement->kind : Kind::Normal;
        if (!type) {
            // Data alone gives read-only contents (GNU ld); assignments to
            // `.` alone give writable zero-filled space.
            output.flags = data ? elf::shf_alloc : elf::shf_alloc | elf::shf_write;
            output.type = data ? elf::sht_progbits : elf::sht_nobits;
            loaded = data;
        } else if (kind == Kind::NoLoad || (!progbits && !data)) {
            output.type = elf::sht_nobits;
        } else if (type && !mixed && *type != elf::sht_nobits) {
            output.type = *type;
        } else {
            output.type = elf::sht_progbits;
        }
        if (data) loaded = true;
        if (kind == Kind::NoLoad) loaded = false;
        if (kind == Kind::NoAlloc) {
            output.flags &= ~elf::shf_alloc;
            loaded = false;
        }
        if (statement && !statement->image.empty()) {
            output.flags |= elf::shf_alloc;
            output.type = kind == Kind::NoLoad ? elf::sht_nobits : elf::sht_progbits;
        }
        if (statement && statement->readonly) output.flags &= ~elf::shf_write;
        if (statement && statement->type) {
            const auto& expression = *statement->type;
            std::optional<std::uint32_t> value;
            if (expression.kind == script::Expression::Kind::Symbol) {
                value = section_type_name(expression.name);
            } else {
                final_ = true;
                if (const auto result = evaluate(expression)) value = static_cast<std::uint32_t>(result->value);
            }
            if (!value) {
                diagnostics_.error(expression.location, "invalid type for output section '" + output.name + "'");
            } else {
                output.type = *value;
            }
        }
        // The attributes MEMORY regions select by (GNU ld's section flags).
        const bool alloc = output.alloc();
        const bool readonly = (output.flags & elf::shf_write) == 0;
        const bool code = (output.flags & elf::shf_execinstr) != 0;
        std::uint8_t attributes = 0;
        if (alloc) attributes |= script::region_allocated;
        if (readonly) attributes |= script::region_readonly;
        if (code) attributes |= script::region_executable;
        if (data_attribute || (alloc && !readonly && !code)) attributes |= script::region_writable;
        if (loaded && alloc) attributes |= script::region_loaded;
        placement->attributes = attributes;
        if (!statement) placement->created = type.has_value();
    }
    // The first TLS output section takes the largest alignment of the TLS
    // sections that follow it, so the TLS segment starts aligned (GNU ld's
    // _bfd_elf_tls_setup).
    OutputSection* first_tls = nullptr;
    for (const auto& placement : placements_) {
        if (!placement->output || !placement->created) continue;
        auto& output = *placement->output;
        if ((output.flags & elf::shf_tls) == 0) {
            if (first_tls) break;
            continue;
        }
        if (!first_tls) first_tls = &output;
        first_tls->alignment = std::max(first_tls->alignment, output.alignment);
    }
    final_ = false;
}

bool Link::layout_images(bool final) {
    final_ = true;
    expression_failed_ = false;
    current_ = nullptr;
    dot_ = physical_ = 0;
    image_run_section_ = nullptr;
    image_values_.clear();
    image_words_.clear();
    parameters_.clear();
    active_format_ = nullptr;
    const script::Image* enclosing = nullptr;
    const auto publish = [&] {
        image_values_[enclosing->name + ".v"] = image_run_section_
            ? Value{dot_, Value::Kind::Relative, image_run_section_} : Value{dot_};
        image_values_[enclosing->name + ".p"] = Value{physical_};
        image_values_[enclosing->name + ".size"] =
            Value{mask(physical_ - image_values_.at(enclosing->name + ".start_p").value)};
    };
    layout_scopes_.reset();
    for (const auto& placement : placements_) {
        placement->emitted = false;
        for (const auto& item : placement->items) {
            for (auto* input : item.sections) input->output = nullptr;
        }
    }
    bool explicit_load = false;
    regions_.assign(1, {});
    for (auto& step : steps_) {
        if (step.placement) {
            const auto run = dot_;
            const auto load = physical_;
            step.placement->format = active_format_;
            lay_out_section(*step.placement, final);
            if (step.placement->output) step.placement->output->explicit_image_load = explicit_load;
            if (!step.placement->statement) {
                dot_ = run;
                physical_ = load;
            } else if (active_format_) publish();
        } else if (step.command) {
            if (const auto* image = std::get_if<script::Image>(step.command)) {
                if (image->end) {
                    active_format_ = nullptr;
                    publish();
                } else {
                    enclosing = image;
                    const auto address = evaluate(*image->address);
                    if (!address) return false;
                    dot_ = mask(address->value);
                    image_run_section_ = nullptr;
                    physical_ = dot_;
                    explicit_load = image->load_address != nullptr;
                    if (image->load_address) {
                        const auto load = evaluate(*image->load_address);
                        if (!load) return false;
                        physical_ = mask(load->value);
                    }
                    image_values_[image->name + ".start_v"] = Value{dot_};
                    image_values_[image->name + ".start_p"] = Value{physical_};
                }
            } else if (std::holds_alternative<script::ApplyFormat>(*step.command)) {
                publish();
                active_format_ = enclosing;
                std::map<std::string, Value> parameters;
                for (const auto& [name, expr] : enclosing->arguments) {
                    if (expr->kind == script::Expression::Kind::String) continue;
                    const auto value = evaluate(*expr);
                    if (!value) return false;
                    parameters.emplace(name, *value);
                }
                parameters_.emplace(enclosing, std::move(parameters));
            } else if (const auto* assignment = std::get_if<script::Assignment>(step.command)) {
                if (assignment->symbol == ".v" || assignment->symbol == ".p") {
                    const auto value = evaluate_assignment(*assignment);
                    if (!value) return false;
                    step.value = mask(value->value);
                    if (assignment->symbol == ".v") {
                        dot_ = step.value;
                        image_run_section_ = nullptr;
                    } else {
                        physical_ = step.value;
                        explicit_load = true;
                    }
                } else {
                    assign(*assignment, nullptr, final);
                    step.value = assigned_value(*assignment);
                }
            } else if (const auto* check = std::get_if<script::Assert>(step.command)) {
                if (!final) continue;
                const auto value = evaluate(*check->condition);
                if (value && value->value == 0) diagnostics_.error(check->location, check->message);
            }
        }
        if (expression_failed_ || diagnostics_.errors() != 0) return false;
    }
    sizing_.reset();
    return true;
}

bool Link::layout(bool final) {
    for (const auto& placement : placements_) placement->advanced = false;
    compute_output_attributes();
    if (diagnostics_.errors() != 0) return false;
    if (script_.images) return layout_images(final);
    after_end_.assign(steps_.size(), false);
    const auto snapshot = [&] {
        std::vector<std::uint64_t> values;
        for (const auto& output : outputs_) {
            values.push_back(output->address);
            values.push_back(output->load_address);
            values.push_back(output->size);
        }
        for (const auto& entry : symbols_) {
            if (entry.script) {
                values.push_back(entry.script_value_known);
                values.push_back(entry.value);
            }
        }
        return values;
    };
    const auto settle = [&] {
        std::vector<std::uint64_t> previous;
        for (int pass = 0; pass < 16; ++pass) {
            layout_pass(false);
            auto current = snapshot();
            if (current == previous) return true;
            previous = std::move(current);
        }
        diagnostics_.command_error("the linker script's addresses do not settle");
        return false;
    };
    segment_adjust_ = false;
    relro_base_.reset();
    relro_enabled_ = options_.relro.value_or(runtime_linkage());
    if (!settle()) return false;
    // GNU disables RELRO when no wildcard between the markers takes any
    // nonempty input. The offset alone must never protect ordinary data.
    if (relro_enabled_ && !relro_input_) {
        relro_enabled_ = false;
        if (!settle()) return false;
    }
    if (segment_phase_ == SegmentPhase::EndSeen && relro_end_) {
        // Pack sections backwards from the protected page boundary, keeping
        // each section aligned. The offset may protect part of the next one.
        const auto base = segment_base_;
        const auto page_end = align_up(relro_end_, relro_page_);
        auto cursor = page_end - relro_offset_;
        for (auto step = steps_.rbegin(); step != steps_.rend(); ++step) {
            const auto* placement = step->placement;
            if (!placement || !placement->emitted) continue;
            const auto* section = placement->output;
            if (!section->alloc() || section->address < base ||
                section->address >= relro_end_ - relro_offset_) continue;
            const auto size = tbss(*section) ? 0 : section->size;
            if (cursor < size) break;
            cursor = (cursor - size) & ~(section->alignment - 1);
        }
        relro_base_ = std::max(base, cursor);
        if (!settle()) return false;
        if (relro_end_ > page_end) {
            // An explicit script address added padding after moving the base.
            relro_base_ = base;
            if (!settle()) return false;
        }
    } else if (segment_phase_ == SegmentPhase::EndSeen) {
        // GNU ld's DATA_SEGMENT_ALIGN choice: save a common page when the
        // data segment's partial first and last pages fit in one.
        const auto common = segment_common_page_;
        const auto first = (~segment_base_ + 1) & (common - 1);
        const auto last = segment_end_ & (common - 1);
        if (first != 0 && last != 0 && (segment_base_ & ~(common - 1)) != (segment_end_ & ~(common - 1)) &&
            first + last <= common) {
            segment_adjust_ = true;
            if (!settle()) return false;
        }
    }
    if (!final) return true;
    if (!layout_pass(true)) return false;
    // A section of assignments alone that never advances `.` stays
    // unallocated, writable, and without contents (GNU ld).
    for (const auto& placement : placements_) {
        auto* output = placement->output;
        if (!output || placement->advanced) continue;
        if (std::ranges::any_of(placement->items, [](const Placement::Item& item) {
                return !item.sections.empty() || (item.item && std::holds_alternative<script::Data>(*item.item));
            })) {
            continue;
        }
        output->flags = elf::shf_write;
        output->type = elf::sht_progbits;
    }
    return true;
}

std::uint64_t Link::headers_size() const {
    if (options_.binary_output) return 0;
    const std::uint64_t header = object_.elf64 ? 64 : 52;
    const std::uint64_t entry = object_.elf64 ? 56 : 32;
    return header + entry * segment_estimate_;
}
bool Link::build_segments() {
    segments_.clear();
    if (script_.images) {
        for (const auto& command : script_.commands) {
            const auto* image = std::get_if<script::Image>(&command);
            if (!image || image->end) continue;
            std::vector<OutputSection*> sections;
            for (const auto& step : steps_) {
                if (!step.placement || !step.placement->emitted) continue;
                auto* output = step.placement->output;
                if (output && output->size && output->image == image->name) sections.push_back(output);
            }
            // File-backed runs start at their lowest VMA. A memory-only
            // image keeps its file layout even when its run addresses descend.
            if (std::ranges::all_of(sections, &OutputSection::nobits)) {
                std::ranges::stable_sort(sections, {}, &OutputSection::load_address);
            } else {
                std::ranges::stable_sort(sections, {}, &OutputSection::address);
            }
            const OutputSection* previous = nullptr;
            for (auto* section : sections) {
                bool start = !previous;
                if (previous && !section->nobits()) {
                    const auto* first = segments_.back().sections.front();
                    start = previous->nobits() || section->load_address < previous->load_address + previous->size ||
                        (!section->explicit_image_load &&
                         section->address - first->address != section->load_address - first->load_address);
                }
                if (start) {
                    auto& segment = segments_.emplace_back();
                    segment.image = image->name;
                    segment.type = pt_load;
                    segment.flags = pf_r;
                }
                auto& segment = segments_.back();
                segment.sections.push_back(section);
                if (section->flags & elf::shf_write) segment.flags |= pf_w;
                if (section->flags & elf::shf_execinstr) segment.flags |= pf_x;
                previous = section;
            }
        }
        return true;
    }
    std::vector<OutputSection*> allocated;
    for (const auto& step : steps_) {
        if (step.placement && step.placement->output && step.placement->emitted &&
            step.placement->output->alloc()) {
            allocated.push_back(step.placement->output);
        }
    }
    for (const auto& [type, section] : target_->extra_segments(allocated)) {
        Segment segment;
        segment.type = type;
        segment.flags = pf_r;
        segment.sections.push_back(section);
        segments_.push_back(std::move(segment));
    }
    const auto loaded = [](const OutputSection* section) { return !section->nobits(); };
    const auto writable = [](const OutputSection* section) {
        return (section->flags & elf::shf_write) != 0;
    };
    if (!script_.phdrs.empty()) {
        const auto first = segments_.size();
        for (const auto& phdr : script_.phdrs) {
            Segment segment;
            segment.type = phdr.type;
            segment.file_header = phdr.file_header;
            segment.program_headers = phdr.program_headers;
            if (phdr.flags) {
                final_ = true;
                if (const auto value = evaluate(*phdr.flags)) segment.flags = static_cast<std::uint32_t>(value->value);
            }
            if (phdr.address) {
                final_ = true;
                if (const auto value = evaluate(*phdr.address)) segment.physical = value->value;
            }
            segments_.push_back(std::move(segment));
        }
        // GNU ld's rule: a section without :PHDR takes the program headers
        // of the previous section that names some (or, before any, of the
        // next one), unless it is NOLOAD.
        std::vector<std::string> current;
        for (const auto& step : steps_) {
            if (step.placement && step.placement->statement &&
                !step.placement->statement->phdrs.empty()) {
                current = step.placement->statement->phdrs;
                break;
            }
        }
        for (const auto& step : steps_) {
            if (!step.placement || !step.placement->output || !step.placement->emitted ||
                !step.placement->output->alloc()) {
                continue;
            }
            const auto* statement = step.placement->statement;
            if (statement && !statement->phdrs.empty()) {
                current = statement->phdrs;
            } else if (statement && statement->kind == script::OutputSection::Kind::NoLoad) {
                continue;
            }
            for (const auto& name : current) {
                if (name == "NONE") continue;
                const auto found = std::find_if(script_.phdrs.begin(), script_.phdrs.end(),
                                                [&](const script::Phdr& phdr) { return phdr.name == name; });
                if (found == script_.phdrs.end()) {
                    diagnostics_.error(statement ? statement->location : SourceLocation{},
                                       "program header '" + name + "' is not defined");
                    return false;
                }
                auto& segment = segments_[first + static_cast<std::size_t>(found - script_.phdrs.begin())];
                segment.sections.push_back(step.placement->output);
            }
        }
        for (std::size_t index = first; index < segments_.size(); ++index) {
            auto& segment = segments_[index];
            if (script_.phdrs[index - first].flags) continue;
            segment.flags = pf_r;
            if (segment.type == pt_gnu_relro) continue;
            for (const auto* section : segment.sections) {
                if (writable(section)) segment.flags |= pf_w;
                if ((section->flags & elf::shf_execinstr) != 0) segment.flags |= pf_x;
            }
        }
    } else {
        for (const auto& step : steps_) {
            const auto* statement = step.placement ? step.placement->statement : nullptr;
            if (statement && !statement->phdrs.empty() && statement->phdrs.front() != "NONE") {
                diagnostics_.error(statement->location, "program header '" + statement->phdrs.front() +
                                                            "' is not defined");
                return false;
            }
        }
        // GNU ld's rule: a section joins the previous segment unless its
        // load and virtual addresses differ by another amount, it overlaps
        // or skips a page, it is loaded after a zero-filled section, or it
        // is writable after read-only sections on another page.
        auto sorted = allocated;
        std::erase_if(sorted, [](const OutputSection* section) { return tbss(*section); });
        std::stable_sort(sorted.begin(), sorted.end(), [](const OutputSection* a, const OutputSection* b) {
            return a->load_address < b->load_address;
        });
        const auto separate_base = !options_.script || script_.has_insert
            ? target_->separate_code_base(position_independent() ? OutputKind::PositionIndependent : OutputKind::Executable)
            : std::nullopt;
        if (separate_base && !sorted.empty() && sorted.front()->address >= *separate_base &&
            sorted.front()->address - *separate_base >= page_size_) {
            Segment header;
            header.type = pt_load;
            header.flags = pf_r;
            header.file_header = header.program_headers = true;
            header.address = header.physical_address = *separate_base;
            segments_.push_back(std::move(header));
        }
        const OutputSection* last = nullptr;
        bool segment_writable = false;
        const auto page = page_size_;
        for (auto* section : sorted) {
            bool start = last == nullptr;
            if (last) {
                const auto last_end = last->load_address + last->size;
                if (last->load_address - last->address != section->load_address - section->address) {
                    start = true;
                } else if (section->load_address < last_end) {
                    start = true;
                } else if (((last_end - 1) & ~(page - 1)) == (section->load_address & ~(page - 1))) {
                    start = false;
                } else if ((separate_base || runtime_linkage()) &&
                           ((last->flags ^ section->flags) & elf::shf_execinstr)) {
                    start = true;
                } else if (align_up(last_end, page) + page <= section->load_address) {
                    start = true;
                } else if (!loaded(last) && loaded(section)) {
                    start = true;
                } else if (!segment_writable && writable(section)) {
                    start = true;
                }
            }
            if (start) {
                Segment segment;
                segment.type = pt_load;
                segments_.push_back(std::move(segment));
                segment_writable = false;
            }
            auto& segment = segments_.back();
            segment.sections.push_back(section);
            segment_writable = segment_writable || writable(section);
            last = section;
        }
        for (auto& segment : segments_) {
            if (segment.type != pt_load) continue;
            segment.flags = pf_r;
            for (const auto* section : segment.sections) {
                if (writable(section)) segment.flags |= pf_w;
                if ((section->flags & elf::shf_execinstr) != 0) segment.flags |= pf_x;
            }
        }
        if (runtime_.interp && runtime_.interp->output) {
            Segment segment;
            segment.type = 3; // PT_INTERP precedes PT_LOAD.
            segment.flags = pf_r;
            segment.sections.push_back(runtime_.interp->output);
            segments_.insert(segments_.begin(), std::move(segment));
        }
        // PT_DYNAMIC for the output section holding .dynamic.
        if (dynamic_ && dynamic_->included() && dynamic_->output &&
            std::find(allocated.begin(), allocated.end(), dynamic_->output) != allocated.end()) {
            Segment segment;
            segment.type = pt_dynamic;
            segment.flags = pf_r | pf_w;
            segment.sections.push_back(dynamic_->output);
            segments_.push_back(std::move(segment));
        }
        // PT_TLS spans the TLS sections, which must be adjacent.
        std::vector<OutputSection*> tls;
        std::size_t first_tls = 0;
        for (std::size_t index = 0; index < allocated.size(); ++index) {
            if ((allocated[index]->flags & elf::shf_tls) == 0) continue;
            if (tls.empty()) first_tls = index;
            tls.push_back(allocated[index]);
            if (index - first_tls + 1 != tls.size()) {
                diagnostics_.command_error("TLS output sections '" + tls.front()->name +
                                           "' and '" + tls.back()->name + "' are not adjacent");
                return false;
            }
        }
        if (!tls.empty()) {
            Segment segment;
            segment.type = pt_tls;
            segment.flags = pf_r;
            segment.sections = tls;
            segments_.push_back(std::move(segment));
        }
        // GNU ld's PT_GNU_STACK once an input has .note.GNU-stack: executable
        // when an input asks for it or has no note and the target's default
        // is an executable stack (MIPS).
        bool notes = false;
        bool executable = false;
        for (const auto& file : files_) {
            if (file->raw || file->just_symbols) continue;
            if (file->stack_note) notes = true;
            if (file->stack_note ? file->executable_stack
                                 : !runtime_linkage() && target_->default_executable_stack()) executable = true;
        }
        // PT_GNU_EH_FRAME for the output section holding .eh_frame_hdr.
        if (frame_header_ && frame_header_->included() && frame_header_->size != 0 && frame_header_->output &&
            std::find(allocated.begin(), allocated.end(), frame_header_->output) != allocated.end()) {
            Segment segment;
            segment.type = pt_gnu_eh_frame;
            segment.flags = pf_r;
            segment.sections.push_back(frame_header_->output);
            segments_.push_back(std::move(segment));
        }
        if (property_ && property_->included() && property_->output && property_->output->alloc()) {
            Segment segment;
            segment.type = 0x6474e553; // PT_GNU_PROPERTY
            segment.flags = pf_r;
            segment.sections.push_back(property_->output);
            segments_.push_back(std::move(segment));
        }
        if (notes || runtime_linkage()) {
            Segment segment;
            segment.type = pt_gnu_stack;
            segment.flags = pf_r | pf_w | (executable ? pf_x : 0);
            segment.alignment = 16;
            segments_.push_back(std::move(segment));
        }
        if (relro_base_) {
            for (const auto& load : segments_) {
                if (load.type != pt_load || load.sections.empty()) continue;
                const auto* first = load.sections.front();
                if (first->address < segment_base_ || first->address >= relro_end_ ||
                    std::ranges::none_of(load.sections, [](const auto* section) {
                        return section->size && !section->nobits();
                    })) continue;
                Segment segment;
                segment.type = pt_gnu_relro;
                segment.flags = pf_r;
                segments_.push_back(std::move(segment));
                break;
            }
        }
        if (options_.pie || runtime_linkage()) {
            const auto first = std::ranges::find(segments_, pt_load, &Segment::type);
            const auto bytes = uses_headers_size_ ? headers_size() : 64 + 56 * (segments_.size() + 1);
            if (first != segments_.end() && (first->file_header ||
                (!first->sections.empty() && (first->sections.front()->address & (page - 1)) >= bytes))) {
                Segment phdr;
                phdr.type = 6; // PT_PHDR precedes PT_LOAD.
                phdr.flags = pf_r;
                segments_.insert(segments_.begin(), std::move(phdr));
            }
        }
    }
    return true;
}

void Link::assign_offsets() {
    const std::uint64_t header = object_.elf64 ? 64 : 52;
    const std::uint64_t entry = object_.elf64 ? 56 : 32;
    const std::uint64_t headers = header + entry * segments_.size();
    const auto page = page_size_;
    std::uint64_t offset = headers;
    std::unordered_set<const OutputSection*> placed;
    bool first_load = true;
    for (auto& segment : segments_) {
        if (segment.type != pt_load) continue;
        segment.alignment = page;
        if (segment.sections.empty()) {
            if (script_.phdrs.empty() && segment.file_header) {
                segment.file_size = segment.memory_size = headers;
                first_load = false;
                continue;
            }
            segment.offset = offset;
            if (segment.physical) segment.physical_address = *segment.physical;
            continue;
        }
        // GNU ld's p_align: the page size, or a larger section alignment.
        for (const auto* section : segment.sections) {
            segment.alignment = std::max(segment.alignment, section->alignment);
        }
        const auto alignment = segment.alignment;
        const auto* first = segment.sections.front();
        if (!segment.image.empty()) {
            const auto* lowest = *std::ranges::min_element(segment.sections, {}, &OutputSection::address);
            segment.address = lowest->address;
            segment.physical_address = lowest->explicit_image_load ? lowest->load_address : lowest->address;
            segment.offset = offset + ((segment.address - offset) & (alignment - 1));
            // NOBITS has no file payload. Keep its section offsets and the
            // following file contents independent of its memory extent.
            const auto file_start = offset + ((first->address - offset) & (alignment - 1));
            for (auto* section : segment.sections) {
                placed.insert(section);
                section->offset = file_start;
                if (!section->nobits()) {
                    const auto displacement = section->load_address - first->load_address;
                    section->offset += displacement;
                    segment.file_size = std::max(segment.file_size, displacement + section->size);
                }
                const auto end = section->address - segment.address + section->size;
                segment.memory_size = std::max(segment.memory_size, end);
            }
            segment.memory_size = std::max(segment.memory_size, segment.file_size);
            offset = file_start + segment.file_size;
            continue;
        }
        // The file and program headers share the first segment when the
        // script left room for them before the first section.
        bool with_headers = segment.file_header || segment.program_headers;
        if (script_.phdrs.empty() && first_load && (first->address & (page - 1)) >= headers) {
            with_headers = true;
        }
        first_load = false;
        const bool contents = std::any_of(segment.sections.begin(), segment.sections.end(),
                                          [](const OutputSection* section) { return !section->nobits(); });
        if (with_headers && (first->address & (page - 1)) >= headers) {
            segment.offset = 0;
            segment.address = first->address & ~(page - 1);
        } else {
            segment.offset = offset + ((first->address - offset) & (alignment - 1));
            segment.address = first->address;
        }
        segment.physical_address = segment.physical.value_or(first->load_address -
                                                             (first->address - segment.address));
        std::uint64_t file_end = segment.offset;
        std::uint64_t memory_end = segment.address;
        bool first_section = true;
        for (auto* section : segment.sections) {
            if (!placed.insert(section).second) continue;
            // A zero-filled section after the first sits where the file
            // stands, as in GNU ld.
            if (section->nobits() && !first_section) {
                section->offset = file_end;
            } else {
                section->offset = segment.offset + (section->address - segment.address);
            }
            first_section = false;
            if (!section->nobits()) file_end = std::max(file_end, section->offset + section->size);
            if (!tbss(*section)) memory_end = std::max(memory_end, section->address + section->size);
        }
        segment.file_size = file_end - segment.offset;
        segment.memory_size = memory_end - segment.address;
        if (!contents) {
            // A segment without file contents gets an offset within the
            // first page and takes no file space (GNU ld).
            segment.offset = (segment.offset + alignment - 1) % alignment + 1;
            segment.file_size = 0;
            continue;
        }
        offset = std::max(offset, file_end);
    }
    for (const auto& step : steps_) {
        if (!step.placement || !step.placement->output || !step.placement->emitted) continue;
        auto* section = step.placement->output;
        if (placed.contains(section)) continue;
        if (section->nobits()) {
            section->offset = offset;
            // A zero-filled TLS section takes the file position of its
            // address in the loadable segment there (GNU ld).
            for (const auto& segment : segments_) {
                if (tbss(*section) && segment.type == pt_load && !segment.sections.empty() &&
                    section->address >= segment.address &&
                    section->address <= segment.address + segment.memory_size) {
                    section->offset = segment.offset + (section->address - segment.address);
                    break;
                }
            }
            continue;
        }
        offset = align_up(offset, section->alignment);
        section->offset = offset;
        offset += section->size;
    }
    for (auto& segment : segments_) {
        if ((options_.pie || runtime_linkage()) && segment.type == 6 && segment.sections.empty()) {
            const auto load = std::ranges::find_if(segments_, [&](const Segment& s) {
                return s.type == pt_load && s.offset == 0 && s.file_size >= headers;
            });
            if (load != segments_.end()) {
                segment.offset = header;
                segment.address = load->address + header;
                segment.physical_address = load->physical_address + header;
                segment.file_size = segment.memory_size = headers - header;
                segment.alignment = object_.elf64 ? 8 : 4;
            }
            continue;
        }
        if (segment.type == pt_gnu_relro) {
            // The protected memory can extend into padding or a prefix of
            // .got.plt. File bytes are limited by the containing PT_LOAD.
            bool mapped = false;
            for (const auto& load : segments_) {
                if (load.type != pt_load || !relro_base_) continue;
                const auto first = std::ranges::find_if(load.sections, [&](const auto* section) {
                    return section->size && section->address >= segment_base_ && section->address < relro_end_;
                });
                if (first == load.sections.end()) continue;
                segment.address = (*first)->address;
                segment.physical_address = (*first)->load_address;
                segment.offset = (*first)->offset;
                segment.memory_size = relro_end_ - segment.address;
                const auto end = load.address + load.file_size;
                segment.file_size = end > segment.address ? std::min(segment.memory_size, end - segment.address) : 0;
                segment.alignment = 1;
                mapped = true;
                break;
            }
            if (!mapped) {
                diagnostics_.warning({}, "unable to allocate any sections to PT_GNU_RELRO segment");
                segment = {};
                segment.alignment = 0;
            }
            continue;
        }
        if (segment.type == 0x6474e553 && script_.phdrs.empty() && property_) {
            segment.offset = property_->output->offset + property_->offset;
            segment.address = address(*property_);
            segment.physical_address = property_->output->load_address + property_->offset;
            segment.file_size = segment.memory_size = property_->size;
            segment.alignment = 8;
            continue;
        }
        if (segment.type == pt_load || segment.sections.empty()) continue;
        const auto* section = segment.sections.front();
        segment.offset = section->offset;
        segment.address = section->address;
        segment.physical_address = section->load_address;
        segment.file_size = 0;
        segment.memory_size = 0;
        segment.alignment = 1;
        // A segment of several sections, such as PT_TLS, spans them.
        for (const auto* member : segment.sections) {
            const auto end = member->address + member->size - segment.address;
            if (!member->nobits()) segment.file_size = std::max(segment.file_size, end);
            segment.memory_size = std::max(segment.memory_size, end);
            segment.alignment = std::max(segment.alignment, member->alignment);
        }
    }
}

} // namespace cross::linker
