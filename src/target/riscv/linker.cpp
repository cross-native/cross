// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/riscv/linker.hpp"

#include "linker/linker.hpp"
#include "linker/relaxation.hpp"
#include "linker/thunks.hpp"
#include "target/riscv/attributes.hpp"
#include "target/riscv/elf.hpp"

#include <algorithm>
#include <bit>
#include <map>
#include <tuple>

namespace cross::riscv {
namespace {
using namespace linker;
using Bytes = std::span<std::uint8_t>;
using Rel = assembler::Relocation;

std::uint64_t read(Bytes b, std::uint64_t off, unsigned width = 4) {
    std::uint64_t v{};
    for (unsigned i = 0; i < width; ++i) v |= std::uint64_t(b[off+i]) << (i*8);
    return v;
}

void put(Bytes b, std::uint64_t off, std::uint64_t v, unsigned width = 4) {
    for (unsigned i = 0; i < width; ++i) b[off+i] = static_cast<std::uint8_t>(v >> (i*8));
}

bool moves(const SymbolValue& s) {
    return !s.undefined && !s.absolute && !s.removed && s.output && s.output->alloc();
}

bool got_type(unsigned r) {
    return r == GotHi || r == GotPc32 || r == TlsGotHi || r == TlsGdHi || r == DescHi;
}

std::uint64_t value_of(const RelocationContext& c, const Rel& rel) {
    const auto s = c.symbol(rel.symbol.value);
    const auto addend = static_cast<std::uint64_t>(rel.addend);
    return s.merge ? c.merged(*s.merge, addend) : s.value + addend;
}

class RiscVLinker final : public Target {
    Relaxation relaxation;
    struct Stub : ThunkSection {
        struct Entry { InputSection* source; Rel target; unsigned offset; };
        std::map<std::tuple<InputFile*, unsigned, std::int64_t>, Entry> veneers;
    };
    ThunkGroups<Stub> groups;
    static auto destination(const InputSection& s, const Rel& r) {
        return std::tuple{s.file, r.symbol.value, r.addend};
    }
    static bool reachable(unsigned type, std::int64_t d) {
        return type == Jal ? fits(d,21) : d >= -2147485696LL && d <= 2147481599LL;
    }
    const bool wide;
    const unsigned width;
    std::optional<std::uint32_t> flags;
    InputSection* got{};
    struct Slot {
        InputSection* section;
        unsigned index;
        std::uint64_t offset;
    };
    using Key = std::tuple<const void*, unsigned, unsigned>;
    std::map<Key,Slot> slots;
    Key key(const InputSection& section, const Rel& rel) const {
        const auto* file = section.file;
        const auto* global = file->symbols[rel.symbol.value].global;
        const auto type = rel.type == GotPc32 ? GotHi : rel.type;
        if (global) return {global,0,type};
        return {file,rel.symbol.value,type};
    }
    std::uint64_t target(const RelocationContext& c, const Rel& rel) const {
        if (!got_type(rel.type)) return value_of(c,rel);
        auto slot = slots.find(key(c.section(),rel));
        if (!got || !got->output || slot == slots.end()) {
            c.error(rel.offset,"missing RISC-V GOT entry");
            return 0;
        }
        return got->output->address + got->offset + slot->second.offset + static_cast<std::uint64_t>(rel.addend);
    }
public:
    explicit RiscVLinker(bool elf64) : wide(elf64), width(wide ? 8 : 4) {}
    bool add_object(const InputFile& file, Diagnostics& d) override {
        if (file.raw) return true;
        if (file.object.elf64 != wide || file.object.big_endian) {
            d.command_error(file.name() + ": incompatible RISC-V ELF class or byte order");
            return false;
        }
        if (flags && ((*flags ^ file.flags) & 30)) {
            d.command_error(file.name() + ": incompatible RISC-V float ABI, RVE or TSO flags");
            return false;
        }
        flags = flags.value_or(0) | file.flags;
        return true;
    }
    std::uint32_t output_flags() const override { return flags.value_or(0); }
    std::uint32_t absolute_relocation() const override { return wide ? Abs64 : Abs32; }
    std::uint32_t relative_relocation() const override { return Relative; }
    std::uint64_t page_size() const override { return 4096; }
    bool uses_rela(bool) const override { return true; }
    std::string_view common_section(std::uint32_t) const override { return {}; }
    bool undefined_index(std::uint32_t) const override { return false; }
    void prune(InputSection&,const std::function<bool(std::uint32_t)>&) const override {}
    void merge_sections(std::span<InputSection* const>,Diagnostics&) override;
    void finish_sections(std::optional<std::uint64_t>) override {}
    std::vector<std::pair<std::uint32_t,OutputSection*>> extra_segments(
        std::span<OutputSection* const> sections) const override {
        for (auto* section : sections) if (section->type == attributes_type) return {{attributes_type,section}};
        return {};
    }
    bool sections_end_locals(const OutputFormat&) const override { return false; }
    void finish_output_section(std::string_view,const OutputFormat&,std::uint32_t&,std::uint64_t&,
                               std::uint64_t&) const override {}
    bool default_executable_stack() const override { return false; }
    bool local_label(std::string_view) const override { return false; }
    bool address_reference(std::uint32_t type) const override {
        return type && type != Relax && type != Align && type != Call && type != CallPlt &&
               type != Branch && type != CBranch && type != Jal && type != CJump;
    }
    std::vector<std::int64_t> addends(const InputSection& section) const override {
        std::vector<std::int64_t> result;
        for (auto& r : section.relocations) result.push_back(r.addend);
        return result;
    }
    bool store_addend(std::uint32_t,std::int64_t,Bytes) const override { return false; }
    std::string default_script(OutputKind) const override;
    bool add_thunks(std::span<OutputSection* const> outputs, const ContextFactory& context,
                    const Insert& insert) override {
        groups.group(outputs, 0xf0000);
        for (auto* output : outputs) for (auto* s : output->sections) {
            auto* stub = groups.find(s);
            if (!stub || s->relocations.empty()) continue;
            auto c = context(*s);
            for (auto& r : s->relocations) {
                if (r.type != Jal && r.type != Call && r.type != CallPlt) continue;
                if (!wide && r.type != Jal) continue;
                if (r.offset > s->data.size() || s->data.size()-r.offset < 4) continue;
                // An ordinary jump cannot clobber a temporary. Calls and
                // ABI tail sequences allow the veneer to use t1 and t2.
                const auto rd = (read(s->data,r.offset) >> 7) & 31;
                if (rd != 1 && (r.type == Jal || rd != 6)) continue;
                const auto v = c->symbol(r.symbol.value);
                if (v.undefined || v.removed || reachable(r.type,std::int64_t(v.value + static_cast<std::uint64_t>(r.addend) - c->place(r.offset))))
                    continue;
                const auto offset = unsigned(stub->veneers.size()) * (wide ? 24 : 8);
                stub->veneers.try_emplace(destination(*s,r),Stub::Entry{s,r,offset});
            }
        }
        return groups.place(context,insert,width,[&](Stub& stub, std::uint64_t) {
            return stub.veneers.size() * (wide ? 24 : 8);
        });
    }
    bool relax_sections(std::span<OutputSection* const>, const ContextFactory&, bool) override;
    void relocate(const RelocationContext&,Bytes) const override;
    std::vector<std::unique_ptr<InputSection>> create_sections(std::span<InputSection* const> sections) override {
        std::vector<std::unique_ptr<InputSection>> result;
        for (auto* section : sections) {
            if (!std::ranges::any_of(section->relocations, [](auto& rel) { return got_type(rel.type); })) continue;
            auto item = std::make_unique<InputSection>();
            got = item.get();
            got->file = section->file;
            got->name = ".got";
            got->alignment = width;
            got->flags = elf::shf_write | elf::shf_alloc;
            got->first = true;
            result.push_back(std::move(item));
            break;
        }
        return result;
    }
    std::vector<CreatedSymbol> created_symbols() const override {
        if (got) return {{"_GLOBAL_OFFSET_TABLE_",got}};
        return {};
    }
    void size_sections(std::span<InputSection* const> sections) override {
        if (!got) return;
        slots.clear();
        got->size = width;
        for (auto* section : sections) for (auto& rel : section->relocations) {
            if (!got_type(rel.type)) continue;
            if (slots.try_emplace(key(*section,rel),Slot{section,rel.symbol.value,got->size}).second)
                got->size += width * (rel.type == TlsGdHi ? 2 : 1);
        }
        got->data.resize(got->size);
    }
    std::size_t relative_relocations(std::span<InputSection* const> sections, const ContextFactory& context) const override {
        std::size_t count{};
        for (auto* section : sections) {
            if (!section->alloc() || section->relocations.empty()) continue;
            auto c = context(*section);
            for (const auto& r : section->relocations)
                if (r.type == absolute_relocation() && moves(c->symbol(r.symbol.value))) ++count;
        }
        for (auto& [k,slot] : slots)
            if (std::get<2>(k) == GotHi && moves(context(*slot.section)->symbol(slot.index))) ++count;
        return count;
    }
    void fill_sections(std::span<InputSection* const>, const ContextFactory& context) override {
        for (auto& stub : groups.stubs) {
            if (!stub->section) continue;
            auto& bytes = stub->section->data;
            for (auto& [_,entry] : stub->veneers) {
                auto at = entry.offset;
                const auto delta = value_of(*context(*entry.source),entry.target) - context(*stub->section)->place(at);
                if (wide) {
                    put(bytes,at,0x317);            // auipc t1,0
                    put(bytes,at+4,0x01033383);    // ld t2,16(t1)
                    put(bytes,at+8,0x00730333);    // add t1,t1,t2
                    put(bytes,at+12,0x30067);      // jr t1
                    put(bytes,at+16,delta,8);
                } else {
                    put(bytes,at,((delta+2048)&0xfffff000)|0x317);
                    put(bytes,at+4,(delta<<20)|0x30067);
                }
            }
        }
        for (const auto& [k,slot] : slots) {
            const auto c = context(*slot.section);
            auto symbol = c->symbol(slot.index);
            const auto type = std::get<2>(k);
            auto value = symbol.value;
            auto offset = slot.offset;
            if (type == GotHi) {
                if (c->position_independent() && moves(symbol)) context(*got)->relative(offset,value,"GOT");
                context(*got)->retain(offset,width,absolute_relocation(),symbol,value);
            } else {
                if (!c->tls_base()) { c->error(0,"missing TLS segment"); continue; }
                value -= *c->tls_base();
                if (type == TlsGdHi) {
                    put(got->data,offset,1,width);
                    offset += width;
                    value -= 0x800;
                }
            }
            put(got->data,offset,value,width);
        }
    }
};

void RiscVLinker::merge_sections(std::span<InputSection* const> sections, Diagnostics& d) {
    InputSection* first{};
    Attributes result;
    std::map<std::string,std::string> versions;
    for (auto* section : sections) {
        if (section->name != ".riscv.attributes" || section->data.empty()) continue;
        Attributes input;
        if (!input.decode(section->data)) {
            d.command_error(section->location(0) + ": invalid .riscv.attributes");
            continue;
        }
        if (first) {
            section->discarded = true;
            section->combined = first;
        } else first = section;
        for (auto& [tag,value] : input.integers) {
            auto [at,added] = result.integers.emplace(tag,value);
            auto& out = at->second;
            if (added || out == value) continue;
            if (tag == 6) out |= value;
            else if (tag == 14 && (!out || !value || out == 2 || value == 2)) {
                if (!out || (out == 2 && value)) out = value;
            } else if (tag == 16 && (!out || !value)) out |= value;
            else if (tag == 4 || tag == 14 || tag == 16)
                d.command_error(section->location(0) + ": conflicting RISC-V attribute " + std::to_string(tag));
            else out = std::max(out,value);
        }
        for (auto& [tag,value] : input.strings) {
            if (tag != 5) { result.strings.try_emplace(tag,value); continue; }
            if (!value.starts_with(wide ? "rv64" : "rv32")) {
                d.command_error(section->location(0) + ": wrong RISC-V architecture width");
                continue;
            }
            std::string_view rest(value);
            rest.remove_prefix(4);
            while (!rest.empty()) {
                auto t = rest.substr(0,rest.find('_'));
                rest.remove_prefix(t.size() + (t.size() != rest.size()));
                const auto pos = t.rfind('p');
                auto end = t.size();
                if (pos != t.npos && pos + 1 < end && t[pos+1] >= '0' && t[pos+1] <= '9') {
                    end = pos;
                    while (end && t[end-1] >= '0' && t[end-1] <= '9') --end;
                }
                auto& version = versions[std::string(t.substr(0,end))];
                if (version < t.substr(end)) version = t.substr(end);
            }
        }
    }
    if (!first) return;
    if (!versions.empty()) {
        auto& arch = result.strings[5];
        arch = wide ? "rv64" : "rv32";
        const auto append = [&](const auto& item) {
            if (arch.size() != 4) arch += '_';
            arch += item.first + item.second;
        };
        for (char c : std::string_view("iemafdqlcbkjtpvnh"))
            if (auto i = versions.find(std::string(1,c)); i != versions.end()) append(*i);
        for (auto& item : versions) if (item.first.size() > 1) append(item);
    }
    first->data = result.encode();
    first->size = first->data.size();
}

bool RiscVLinker::relax_sections(std::span<OutputSection* const> outputs,
                                const ContextFactory& context, bool relax) {
    const auto candidate = [=](const InputSection& section) {
        return (section.flags & elf::shf_execinstr) && std::ranges::any_of(section.relocations,
            [=](const auto& r) { return r.type == Align || (relax && r.type == Relax); });
    };
    return relaxation.run(outputs, context, candidate, [&](Relaxation::Section& state, const RelocationContext& c) {
        auto& relocations = state.input.relocations;
        Bytes bytes = state.input.data;
        const auto gp = c.position_independent() ? std::nullopt : c.symbol_address("__global_pointer$");
        auto marked = [&](std::size_t i) {
            return i+1 < relocations.size() && relocations[i+1].type == Relax &&
                   relocations[i+1].offset == relocations[i].offset;
        };
        for (std::size_t i = 0; i < relocations.size(); ++i) {
            auto& r = relocations[i];
            const auto off = r.offset;
            if (r.type == Align) {
                const auto count = std::uint64_t(r.addend);
                if (!count || off > bytes.size() || count > bytes.size() - off) {
                    c.error(off,"invalid R_RISCV_ALIGN padding");
                    continue;
                }
                const auto mask = std::bit_ceil(count+1) - 1;
                const auto keep = (state.next.removed() - c.place(off)) & mask;
                if (keep > count || (keep & 1)) {
                    c.error(off,"insufficient R_RISCV_ALIGN padding");
                    continue;
                }
                for (unsigned k = 0; k + 4 <= keep; k += 4) put(bytes,off+k,0x13);
                if (keep & 2) put(bytes,off+keep-2,1,2);
                state.remove(off+keep,count-keep,c);
                r.type = None;
                continue;
            }
            if (!relax || !marked(i) || off > bytes.size() || bytes.size()-off < 8) continue;
            if (r.type != Call && r.type != CallPlt && r.type != Hi && r.type != TpHi && r.type != PcHi) continue;
            const auto s = c.symbol(r.symbol.value);
            if (s.undefined || s.removed || s.unplaced || s.merge ||
                state.interior_entry(off, r.type == TpHi ? 12 : 8)) continue;
            const auto value = s.value + static_cast<std::uint64_t>(r.addend);
            const auto high = read(bytes,off);
            if (r.type == Call || r.type == CallPlt) {
                const auto delta = std::int64_t(value - c.place(state.previous.at(off)));
                const auto low = read(bytes,off+4);
                const auto rd = (low >> 7) & 31;
                if ((high & 127) != 0x17 || (low & 0x707f) != 0x67 ||
                    ((high >> 7) & 31) != ((low >> 15) & 31) || (delta & 1)) continue;
                if ((state.input.file->flags & 1) && (rd == 0 || (rd == 1 && !wide)) && fits(delta,12)) {
                    put(bytes,off,rd ? 0x2001 : 0xa001,2);
                    state.remove(off+2,6,c);
                    r.type = CJump;
                } else if (fits(delta,21)) {
                    put(bytes,off,0x6f | (rd << 7));
                    state.remove(off+4,4,c);
                    r.type = Jal;
                }
                continue;
            }

            // Only discard a high instruction when its paired consumer
            // overwrites the temporary. An unpaired use must keep the base.
            const bool tp = r.type == TpHi;
            const bool pc = r.type == PcHi;
            const auto base = tp ? c.tls_base() : gp;
            const bool zero = !tp && !pc && !c.position_independent() && fits(std::int64_t(value),12);
            if (!zero && (!base || !fits(std::int64_t(value - *base),12))) continue;
            const auto rd = (high >> 7) & 31;
            if (!rd || rd == 3 || rd == 4 || (high & 127) != (pc ? 0x17 : 0x37)) continue;
            const auto j = i + (tp ? 4 : 2);
            if (!marked(j) || relocations[j].offset != off + (tp ? 8 : 4) ||
                bytes.size()-off < (tp ? 12U : 8U)) continue;
            auto& low = relocations[j];
            if (pc) {
                if (low.type != PcLoI || low.addend ||
                    c.symbol(low.symbol.value).value != c.place(state.previous.at(off))) continue;
            } else if (low.type != (tp ? TpLoI : LoI) || low.symbol.value != r.symbol.value ||
                       low.addend != r.addend) continue;
            auto word = read(bytes,low.offset);
            if (((word >> 15) & 31) != rd || ((word >> 7) & 31) != rd ||
                ((word & 127) != 3 && (word & 0x707f) != 0x13)) continue;
            if (tp) {
                auto& add = relocations[i+2];
                if (add.offset != off+4 || add.type != TpAdd || !marked(i+2) ||
                    add.symbol.value != r.symbol.value || add.addend != r.addend ||
                    read(bytes,off+4) != (0x400033 | (rd<<15) | (rd<<7))) continue;
                add.type = None;
            }
            put(bytes,low.offset,(word & ~(31U<<15)) | ((zero ? 0U : tp ? 4U : 3U) << 15));
            low.type = zero ? LoI : tp ? TpI : GpI;
            low.symbol = r.symbol;
            low.addend = r.addend;
            r.type = None;
            state.remove(off,low.offset-off,c);
        }
    });
}

void RiscVLinker::relocate(const RelocationContext& c, Bytes bytes) const {
    const auto& section = c.section();
    if (!section.rela && !section.relocations.empty()) return c.error(0,"RISC-V needs RELA relocations");
    std::map<std::uint64_t,const Rel*> high;
    for (const auto& r : section.relocations)
        if (r.type == PcHi || got_type(r.type)) high.emplace(c.place(r.offset),&r);
    for (std::size_t i = 0; i < section.relocations.size(); ++i) {
        const auto& r = section.relocations[i];
        const auto t = r.type;
        if (!t || t == Relax || t == TpAdd || t == Align) continue;
        const auto off = r.offset;
        auto error = [&](std::string_view reason) { c.error(off, "RISC-V relocation " + std::to_string(t) + " " + std::string(reason)); };
        const unsigned size = t == Abs64 || t == Call || t == CallPlt || t == DtpRel64 || t == TpRel64 ? 8 :
            t >= Add8 && t <= Sub64 ? 1U << ((t-Add8)%4) : t == Set6 || t == Sub6 || t == Set8 ||
            t == SetLeb || t == SubLeb ? 1 : t == CJump || t == CBranch || t == CLui || t == Set16 ? 2 : 4;
        if (off > bytes.size() || bytes.size() - off < size) { error("outside section"); continue; }
        const auto symbol = c.symbol(r.symbol.value);
        if (symbol.removed && section.alloc() && section.name != ".eh_frame") {
            error("refers to discarded code");
            continue;
        }
        const auto pc = c.place(off);
        auto value = target(c,r);
        if (symbol.removed && c.tombstone() && (t == Abs32 || t == Abs64)) value = *c.tombstone();
        const auto old = read(bytes,off,size);
        if (t == Abs32 || t == Abs64) {
            if (size == 4 && wide && value > UINT32_MAX && !fits(std::int64_t(value),32)) error("overflows 32 bits");
            if (section.alloc() && c.position_independent() && moves(symbol)) {
                if (size == width) c.relative(off,value,"RISC-V absolute address");
                else error("is not position independent");
            }
            c.absolute(off,size,symbol,value);
            put(bytes,off,value,size);
            continue;
        }
        if (t >= Add8 && t <= Sub64) { put(bytes,off,t < Sub8 ? old + value : old - value,size); continue; }
        if (t >= Sub6 && t <= Set32) {
            if (t == Set6 || t == Sub6) value = (old & 192) | ((t == Set6 ? value : old - value) & 63);
            put(bytes,off,value,size);
            continue;
        }
        if (t == SetLeb) {
            if (i+1 == section.relocations.size() || section.relocations[i+1].type != SubLeb ||
                section.relocations[i+1].offset != off) { error("needs a matching SUB_ULEB128"); continue; }
            value -= value_of(c,section.relocations[++i]);
            for (auto j = off;; ++j) {
                if (j == bytes.size()) { error("has an unterminated ULEB128"); break; }
                const bool more = bytes[j] & 128;
                bytes[j] = std::uint8_t((value & 127) | (more ? 128 : 0));
                value >>= 7;
                if (!more) {
                    if (value) error("overflows its ULEB128 field");
                    break;
                }
            }
            continue;
        }
        if (t == DtpRel32 || t == DtpRel64 || t == TpRel32 || t == TpRel64 ||
            t == TpHi || t == TpLoI || t == TpLoS || t == TpI || t == TpS) {
            if (!c.tls_base() && !symbol.removed) { error("needs a TLS segment"); continue; }
            value -= c.tls_base().value_or(0);
            if (t == DtpRel32 || t == DtpRel64) value -= 0x800;
            if (t < Branch) { put(bytes,off,value,size); continue; }
        }
        if (t == GpI || t == GpS) {
            auto gp = c.symbol_address("__global_pointer$");
            if (!gp) { error("needs __global_pointer$"); continue; }
            value -= *gp;
        }
        // A descriptor sequence returns the TP offset in a0. Bind the
        // slot at load time and let the original load deliver it directly.
        if (t >= DescHi && t <= DescCall && r.addend) {
            error("requires a zero TLS descriptor addend");
            continue;
        }
        if (t == PcLoI || t == PcLoS || (t >= DescLoad && t <= DescCall)) {
            auto anchor = high.find(symbol.value);
            if (anchor == high.end()) { error("has no matching PC-relative high part"); continue; }
            if (t == DescAdd || t == DescCall) {
                put(bytes,off,0x13);
                continue;
            }
            value = target(c,*anchor->second) - symbol.value + static_cast<std::uint64_t>(r.addend);
        } else if ((t >= Branch && t <= PcHi) || t == CBranch || t == CJump || t == GotPc32 || t == Pc32 || t == Plt32 || t == DescHi) {
            c.pc_relative(off);
            value -= pc;
            if (symbol.undefined && (t == Call || t == CallPlt)) value = 0;
        }
        if ((t == Call || t == CallPlt || t == Jal) && !reachable(t,std::int64_t(value))) {
            if (auto* stub = groups.find(&section); stub && stub->section) {
                auto entry = stub->veneers.find(destination(section,r));
                if (entry != stub->veneers.end())
                    value = stub->section->output->address + stub->section->offset + entry->second.offset - pc;
            }
        }
        const auto delta = wide ? std::int64_t(value) : std::int64_t(std::int32_t(value));
        const auto x = std::uint32_t(value);
        const auto hi = (x + 0x800) & 0xfffff000;
        const auto lo = x << 20;
        auto word = std::uint32_t(old);
        if ((t == Call || t == CallPlt || t == Hi || t == PcHi || t == TpHi || t == GotHi ||
             t == TlsGotHi || t == TlsGdHi || t == DescHi) && wide &&
            (delta < -2147485696LL || delta > 2147481599LL)) { error("high part out of range"); continue; }
        const auto range = [&](unsigned bits) {
            if ((x & 1) || !fits(delta,bits)) error("branch target out of range or misaligned");
        };
        switch (t) {
        case Call: case CallPlt:
            put(bytes,off+4,((old >> 32) & 0xfffff) | lo);
            [[fallthrough]];
        case Hi: case PcHi: case TpHi: case GotHi: case TlsGotHi: case TlsGdHi: case DescHi:
            word = (word & 0xfff) | hi;
            break;
        case DescLoad:
            word = (word & 0xff07f) | (10 << 7) | lo;
            break;
        case LoI: case PcLoI: case TpLoI: case GpI: case TpI:
            word = (word & 0xfffff) | lo;
            break;
        case LoS: case PcLoS: case TpLoS: case GpS: case TpS:
            word = (word & 0x01fff07f) | ((x & 31) << 7) | ((x & 0xfe0) << 20);
            break;
        case Branch: range(13); word = (word & 0x01fff07f) | branch_bits(x); break;
        case Jal: range(21); word = (word & 0xfff) | jump_bits(x); break;
        case CBranch: range(9); word = (word & 0xe383) | compact_branch_bits(x); break;
        case CJump: range(12); word = (word & 0xe003) | compact_jump_bits(x); break;
        case CLui:
            if (!fits(std::int32_t(hi) >> 12,6)) error("compressed LUI out of range");
            word = (word & 0xef83) | ((hi >> 5) & 0x1000) | ((hi >> 10) & 124);
            break;
        case GotPc32: case Plt32: case Pc32:
            if (!fits(delta,32)) error("overflows PC-relative word");
            word = x;
            break;
        default: error("is unsupported"); continue;
        }
        put(bytes,off,word,std::min(size,4U));
    }
}

std::string RiscVLinker::default_script(OutputKind kind) const {
    if (kind == OutputKind::Relocatable)
        return "SECTIONS { .text 0 : { *(.text) } .rodata 0 : { *(.rodata) } "
               ".data 0 : { *(.data) } .bss 0 : { *(.bss) } "
               ".riscv.attributes 0 : { KEEP(*(.riscv.attributes)) } }";
    std::string script = "ENTRY(_start)\nSECTIONS {\n  . = SEGMENT_START(\"text-segment\", ";
    script += kind == OutputKind::PositionIndependent ? "0" : "0x10000";
    script += R"(
  );
  PROVIDE (__executable_start = .);
  PROVIDE_HIDDEN (__ehdr_start = .);
  . += SIZEOF_HEADERS;
  .interp : { *(.interp) }
  .note.gnu.build-id : { *(.note.gnu.build-id) }
  .hash : { *(.hash) }
  .gnu.hash : { *(.gnu.hash) }
  .dynsym : { *(.dynsym) }
  .dynstr : { *(.dynstr) }
  .gnu.version : { *(.gnu.version) }
  .gnu.version_d : { *(.gnu.version_d) }
  .gnu.version_r : { *(.gnu.version_r) }
  .rela.dyn : { *(.rela.dyn) }
  .rela.plt : { *(.rela.plt) *(.rela.iplt) }
  .init : { KEEP(*(.init)) }
  .plt : { *(.plt .iplt) }
  .text : {
    *(.text.unlikely .text.unlikely.*)
    *(.text.startup .text.startup.*)
    *(.text.hot .text.hot.*)
    *(.text .text.* .gnu.linkonce.t.*)
  }
  .fini : { KEEP(*(.fini)) }
  PROVIDE (__etext = .);
  .rodata : { *(.rodata .rodata.* .gnu.linkonce.r.*) }
  .eh_frame_hdr : { *(.eh_frame_hdr) }
  .eh_frame : { KEEP(*(.eh_frame)) *(.eh_frame.*) }
  . = DATA_SEGMENT_ALIGN (CONSTANT(MAXPAGESIZE), CONSTANT(COMMONPAGESIZE));
  .tdata : { PROVIDE_HIDDEN (__tdata_start = .); *(.tdata .tdata.* .gnu.linkonce.td.*) }
  .tbss : { *(.tbss .tbss.* .gnu.linkonce.tb.*) *(.tcommon) }
  .preinit_array : { KEEP(*(.preinit_array)) }
  .init_array : { KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*))) KEEP(*(.init_array)) }
  .fini_array : { KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*))) KEEP(*(.fini_array)) }
  .data.rel.ro : { *(.data.rel.ro .data.rel.ro.*) }
  .dynamic : { *(.dynamic) }
  .got : { *(.got) }
  .got.plt : { *(.got.plt .igot.plt) }
  .data : { PROVIDE(__data_start = .); *(.data .data.* .gnu.linkonce.d.*) }
  .sdata : { PROVIDE(__global_pointer$ = . + 0x800); *(.srodata .srodata.* .sdata .sdata.*) }
  _edata = .;
  __bss_start = .;
  .sbss : { *(.sbss .sbss.* .scommon) }
  .bss : { *(.bss .bss.* .gnu.linkonce.b.*) *(COMMON) }
  _end = .;
  PROVIDE(end = .);
  . = DATA_SEGMENT_END (.);
  .riscv.attributes 0 : { KEEP(*(.riscv.attributes)) }
  .comment 0 (INFO) : { *(.comment) }
  /DISCARD/ : { *(.note.GNU-stack) *(.gnu.lto_*) }
}
)";
    return script;
}

} // namespace

std::unique_ptr<linker::Target> make_linker_target(const assembler::ObjectInfo& object) {
    return std::make_unique<RiscVLinker>(object.elf64);
}
} // namespace cross::riscv
