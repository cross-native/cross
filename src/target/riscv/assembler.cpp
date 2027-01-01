// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/riscv/assembler.hpp"

#include "assembler/assembler.hpp"
#include "model/model.hpp"
#include "target/riscv/attributes.hpp"
#include "target/riscv/elf.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <set>
#include <unordered_map>

namespace cross::riscv {
namespace {

using namespace assembler;
using Text = std::string_view;
using Args = std::vector<std::string>;

Text trim(Text s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    return a == s.npos ? Text{} : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

std::string lower(Text s) {
    std::string result(s);
    for (auto& c : result) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return result;
}

Args split(Text s) {
    Args args;
    int depth = 0;
    if (trim(s).empty()) return args;
    std::size_t start = 0;
    bool quoted = false;
    for (std::size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || (!quoted && !depth && s[i] == ',')) {
            args.emplace_back(trim(s.substr(start, i - start)));
            start = i + 1;
        } else if (s[i] == '"') quoted = !quoted;
        else if (s[i] == '(' || s[i] == '{') ++depth;
        else if (s[i] == ')' || s[i] == '}') --depth;
    }
    return args;
}

int reg(Text name, bool fp = false) {
    static constexpr Text integer[] = {
        "zero","ra","sp","gp","tp","t0","t1","t2","s0","s1","a0","a1","a2","a3","a4","a5",
        "a6","a7","s2","s3","s4","s5","s6","s7","s8","s9","s10","s11","t3","t4","t5","t6"};
    static constexpr Text floating[] = {
        "ft0","ft1","ft2","ft3","ft4","ft5","ft6","ft7","fs0","fs1","fa0","fa1","fa2","fa3","fa4","fa5",
        "fa6","fa7","fs2","fs3","fs4","fs5","fs6","fs7","fs8","fs9","fs10","fs11","ft8","ft9","ft10","ft11"};
    if (!fp && name == "fp") return 8;
    for (int i = 0; i < 32; ++i) if (name == (fp ? floating : integer)[i]) return i;
    if (name.size() >= 2 && name.front() == (fp ? 'f' : 'x')) {
        int n{};
        const auto end = name.data() + name.size();
        const auto [last, ec] = std::from_chars(name.data() + 1, end, n);
        if (last == end && ec == std::errc{} && n >= 0 && n < 32) return n;
    }
    return -1;
}

std::optional<unsigned> fp_immediate(const std::string& s, char format) {
    if (s == "min") return 1;
    if (s == "inf") return 30;
    if (s == "nan") return 31;
    char* end{};
    const auto value = std::strtod(s.c_str(), &end);
    if (*end || end == s.c_str()) return {};
    const double constants[] = {-1, format == 'h' ? 0x1p-14 : format == 's' ? 0x1p-126 : 0x1p-1022,
        0x1p-16, 0x1p-15, 0x1p-8, 0x1p-7, .0625, .125, .25, .3125, .375, .4375, .5, .625,
        .75, .875, 1, 1.25, 1.5, 1.75, 2, 2.5, 3, 4, 8, 16, 128, 256, 32768, 65536};
    for (unsigned i = 0; i < 30; ++i) if (constants[i] == value) return i;
    return {};
}

FixupKind kind(unsigned type) {
    return {static_cast<std::uint16_t>(FixupKind::target_base + type)};
}

struct State {
    std::set<std::string, std::less<>> features;
    bool pic{};
    bool relax{true};

    bool has(Text name) const { return features.contains(name); }
    void enable(const TargetInfo& target, const std::string& feature) {
        if (!features.insert(feature).second) return;
        for (const auto& f : target.subtargets->features) if (f.name == feature)
            for (const auto prerequisite : f.prerequisites) enable(target, std::string(prerequisite));
    }
};

struct Argument {
    std::int64_t value{};
    int base{};
    Reloc relocation{};
    ExpressionId expression{};
};

struct Encoding {
    std::uint32_t word{};
    unsigned size{};
    Reloc relocation{};
    ExpressionId expression{};
};

class RiscV final : public Target {
    const Subtarget& cpu;
    const bool wide;
    const InstructionTable& table;
    State state;
    std::vector<State> stack;
    std::map<std::pair<unsigned,std::int64_t>, char> mappings;
    Attributes attributes;
    unsigned flags{};
    SourceLocation loc{};
    unsigned anchor{};

    void mapping(Assembler& as, char mode) {
        if (!(as.section(as.current_section()).flags & elf::shf_execinstr)) return;
        auto& last = mappings[{as.current_section().value, as.current_subsection()}];
        if (last == mode) return;
        last = mode;
        auto& s = as.symbol(as.temporary_label());
        s.name = std::string("$") + mode;
        s.temporary = false;
    }

    std::optional<ExpressionId> expression(Assembler& as, Text text) const {
        Cursor c(text, loc, false);
        const auto e = as.parse_expression(c);
        if (!c.at_end()) return {};
        return e;
    }

    std::optional<std::int64_t> number(Assembler& as, Text text) const {
        const auto e = expression(as, text);
        return e ? as.absolute_now(*e) : std::nullopt;
    }

    bool arch(Assembler&, Text);
    bool attribute(Assembler&, const Args&);
    bool raw(Assembler&, Text);
    bool operand(Assembler&, Text, const ModelOperand&, Text, Argument&);
    bool legal(const ModelInstruction&, std::span<const Argument>) const;
    std::optional<Encoding> encode(Assembler&, const ModelInstruction&, const Args&);
    std::optional<Encoding> compressed(Assembler&, Text, const Args&);
    void assemble_line(Assembler&, std::string, Args, bool = true);
    void emit(Assembler&, Encoding);
    void fix(Assembler&, Reloc, ExpressionId);
    void li(Assembler&, const std::string&, std::int64_t);
    void address(Assembler&, const std::string&, const std::string&, Text, Text, const std::string&);

public:
    explicit RiscV(const Subtarget& subtarget)
        : cpu(subtarget), wide(cpu.abi_info().address_bits == 64),
          table(*model_registry().instruction_table("riscv")) {
        state.features.insert(cpu.enabled_features().begin(), cpu.enabled_features().end());
        state.features.insert(wide ? "rv64" : "rv32");
        const auto& abi = cpu.abi_info();
        flags = (state.has("zca") ? 1 : 0) | (abi.elf_abi_tag == "single" ? 2 :
            abi.elf_abi_tag == "double" ? 4 : abi.elf_abi_tag == "embedded" || state.has("e") ? 8 : 0);
        if (state.has("ztso")) flags |= 16;
        attributes.integers[4] = flags & 8 ? 4 : abi.stack_alignment;
        const auto* prefix = model_registry().find_cpu("riscv", wide ? "rv64" : "rv32");
        auto& name = attributes.strings[5];
        name = wide ? "rv64" : "rv32";
        auto add = [&](Text token) {
            if (token.starts_with('!')) token.remove_prefix(1);
            const auto colon = token.find(':');
            auto feature = token.substr(0, colon);
            if (feature == "g" || !(state.has(feature) || (feature == "i" && !state.has("e")))) return;
            if (name.size() != 4) name += '_';
            name += feature;
            if (colon != token.npos) {
                token.remove_prefix(colon + 1);
                name += token.substr(0, token.find(':'));
            }
        };
        for (auto& token : prefix->feature_spelling) add(token);
    }

    ObjectInfo object() const override { return {wide, false, em_riscv, true}; }
    std::uint32_t elf_flags() const override { return flags; }
    FrameFacts frame_facts() const override {
        FrameFacts facts;
        facts.data_alignment = wide ? -8 : -4;
        facts.return_address = 1;
        facts.initial_instructions = {0x0c, 2, 0};
        facts.eh_pointer_encoding = 0x1b;
        return facts;
    }
    std::optional<unsigned> dwarf_register(Text name) const override {
        if (auto n = reg(name); n >= 0) return n;
        if (auto n = reg(name, true); n >= 0) return n + 32;
        return {};
    }
    void instruction(Assembler& as, Statement& s) override {
        loc = s.location;
        assemble_line(as, lower(s.name), split(s.operands.rest()));
    }
    bool directive(Assembler&, Statement&) override;
    void data(Assembler& as) override { mapping(as, 'd'); }
    void finish(Assembler& as) override {
        // Relaxation needs a symbol for each debug address. As with
        // .loc and CFI rows, keep the anchor without naming a code label.
        if (as.options().compiler_output) {
            for (std::uint32_t n = 0; n < as.symbols().size(); ++n) {
                auto& symbol = as.symbol(SymbolId{n});
                if (symbol.temporary && symbol.name.starts_with(".Lcross.debug.")) symbol.name.clear();
            }
        }
        as.switch_section(as.section(".riscv.attributes", attributes_type, 0));
        as.emit_bytes(attributes.encode());
    }
    void code_padding(std::span<std::uint8_t> bytes, std::uint8_t) const override {
        std::ranges::fill(bytes, 0);
        if (bytes.size() & 1) bytes = bytes.subspan(1);
        if (bytes.size() & 2) {
            bytes[0] = 1;
            bytes = bytes.subspan(2);
        }
        for (std::size_t i = 0; i < bytes.size(); i += 4) bytes[i] = 0x13;
    }
    Difference difference(FixupKind k) const override {
        if (k == fixup::uleb) return {SetLeb, SubLeb};
        if (k == fixup::cfa6) return {Set6, Sub6};
        if (k.value > 8 || !std::has_single_bit(k.value)) return {};
        const auto shift = std::countr_zero(k.value);
        return {Add8 + static_cast<unsigned>(shift), Sub8 + static_cast<unsigned>(shift)};
    }
    FixupInfo fixup_info(FixupKind k) const override {
        const auto t = k.value - FixupKind::target_base;
        const bool short_form = t == CBranch || t == CJump;
        const bool pc = short_form || t == Branch || t == Jal;
        const bool marker = t == Relax || t == Align;
        return {marker ? 0U : short_form ? 2U : t == DtpRel64 ? 8U : 4U, pc, true,
                marker ? unsigned(t) : 0U, true};
    }
    void next_relaxation(Fragment& f) const override {
        if (f.relaxed_fixup.kind != kind(Branch)) return;
        f.kind = Fragment::Kind::Relaxable;
        f.relaxed = f.bytes;
        f.relaxed[1] ^= 0x14; // Invert the condition and skip the JAL.
        f.relaxed.insert(f.relaxed.end(), {0x6f, 0, 0, 0});
        f.relaxed_fixup.offset = 4;
        f.relaxed_fixup.kind = kind(Jal);
    }
    bool short_range(FixupKind k, std::int64_t displacement) const override {
        return !(displacement & 1) && fits(displacement, k == kind(CJump) ? 12 : k == kind(CBranch) ? 9 : 13);
    }
    bool apply_fixup(Assembler& as, const Fixup& f, std::int64_t, std::span<std::uint8_t>, bool) const override {
        as.error(f.location, "expected a symbol for RISC-V relocation");
        return false;
    }
    std::optional<RelocationChoice> relocation(Assembler& as, const Fixup& f, const Value&,
            const Symbol&, const Section*) const override {
        if (f.kind.value >= FixupKind::target_base)
            return RelocationChoice{unsigned(f.kind.value - FixupKind::target_base), true};
        if (f.kind == fixup::data4_pc) return RelocationChoice{Pc32, true};
        if (f.kind == fixup::data4) return RelocationChoice{Abs32, true};
        if (f.kind == fixup::data8) return RelocationChoice{Abs64, true};
        as.error(f.location, "unsupported width of RISC-V relocation");
        return {};
    }
};

bool RiscV::arch(Assembler& as, Text text) {
    std::string error;
    auto selection = parse_cpu_selection(cpu.target(), text, error);
    if (!selection) {
        as.error(loc, error.empty() ? "unknown RISC-V architecture" : error);
        return false;
    }
    const auto* base = model_registry().find_cpu("riscv", selection->cpu);
    if (base->address_bits && base->address_bits != (wide ? 64U : 32U)) {
        as.error(loc, "architecture changes the object width");
        return false;
    }
    state.features.clear();
    state.features.insert(wide ? "rv64" : "rv32");
    for (const auto& name : model_registry().resolve_cpu(cpu.target(), *base).features)
        state.enable(cpu.target(), name);
    for (const auto& modifier : selection->modifiers) {
        if (modifier.enable) state.enable(cpu.target(), modifier.feature);
        else state.features.erase(modifier.feature);
    }
    return true;
}

bool RiscV::attribute(Assembler& as, const Args& args) {
    if (args.size() != 2) return false;
    static const std::map<std::string, unsigned> names{
        {"stack_align",4}, {"arch",5}, {"unaligned_access",6}, {"priv_spec",8},
        {"priv_spec_minor",10}, {"priv_spec_revision",12}, {"atomic_abi",14}, {"x3_reg_usage",16}};
    auto name = lower(args[0]);
    if (name.starts_with("tag_riscv_")) name.erase(0,10);
    unsigned tag{};
    if (auto i = names.find(name); i != names.end()) tag = i->second;
    else {
        auto value = number(as, name);
        if (!value || *value < 0 || *value > UINT32_MAX) return false;
        tag = static_cast<unsigned>(*value);
    }
    if (tag & 1) {
        Cursor cursor(args[1], loc, false);
        auto text = cursor.string_literal(as.diagnostics());
        if (!text || !cursor.at_end()) return false;
        if (tag == 5 && !arch(as, *text)) return true;
        attributes.strings[tag] = *text;
    } else {
        auto value = number(as, args[1]);
        if (!value || *value < 0 || *value > UINT32_MAX) return false;
        attributes.integers[tag] = static_cast<unsigned>(*value);
    }
    return true;
}

bool RiscV::directive(Assembler& as, Statement& s) {
    loc = s.location;
    const auto name = s.name;
    auto text = trim(s.operands.rest());
    if (name == ".option") {
        if (text == "push") stack.push_back(state);
        else if (text == "pop") {
            if (stack.empty()) as.error(loc, ".option pop without push");
            else {
                state = std::move(stack.back());
                stack.pop_back();
            }
        } else if (text == "rvc") {
            state.enable(cpu.target(), "c");
            flags |= 1;
        } else if (text == "norvc") {
            for (auto f : {"c","zca","zcb","zcd","zcf","zcmp","zcmt","zcmop"}) state.features.erase(f);
        } else if (text == "relax" || text == "norelax") state.relax = text == "relax";
        else if (text == "pic" || text == "nopic") state.pic = text == "pic";
        else if (text.starts_with("arch")) {
            auto args = split(text);
            if (args.size() < 2 || args[0] != "arch") as.error(loc, "expected .option arch, ISA");
            for (unsigned i = 1; i < args.size(); ++i) {
                const auto& t = args[i];
                if (t.starts_with('+') || t.starts_with('-')) {
                    const auto f = t.substr(1);
                    if (!cpu.feature_id(f)) as.error(loc, "unknown RISC-V extension '" + f + "'");
                    else if (t.front() == '+') state.enable(cpu.target(), f);
                    else {
                        state.features.erase(f);
                        if (f == "c") state.features.erase("zca");
                    }
                } else if (args.size() == 2) arch(as, t);
                else as.error(loc, "expected an extension with '+' or '-'");
            }
        } else as.error(loc, "unknown RISC-V option");
    } else if (name == ".attribute") {
        if (!attribute(as, split(text))) as.error(loc, "invalid RISC-V attribute");
    } else if (name == ".insn") {
        if (!raw(as, text)) as.error(loc, "invalid .insn operands");
    } else if (name == ".variant_cc") {
        as.symbol(as.symbol(text, loc)).other |= 128;
    } else if (name == ".dtprelword" || name == ".dtpreldword") {
        const auto e = expression(as, text);
        if (!e) return true;
        const bool d = name == ".dtpreldword";
        as.add_fixup(kind(d ? DtpRel64 : DtpRel32), *e, loc);
        as.emit_integer(0, d ? 8 : 4);
    } else if ((name == ".align" || name == ".p2align" || name == ".balign") &&
               state.relax && text.find(',') == text.npos &&
               (as.section(as.current_section()).flags & elf::shf_execinstr)) {
        auto n = number(as, text);
        if (!n || *n < 0 || *n > (name == ".balign" ? 65536 : 16)) return false;
        const auto alignment = name == ".balign" ? unsigned(*n) : 1U << *n;
        const unsigned quantum = state.has("zca") ? 2 : 4;
        if (!std::has_single_bit(alignment) || alignment <= quantum) return false;
        auto& section = as.section(as.current_section());
        section.alignment = std::max<std::uint64_t>(section.alignment, alignment);
        const auto size = alignment - quantum;
        std::vector<std::uint8_t> bytes(size);
        code_padding(bytes, 0);
        as.add_fixup(kind(Align), as.constant(size, loc), loc);
        as.emit_bytes(bytes);
    } else return false;
    return true;
}

bool RiscV::operand(Assembler& as, Text name, const ModelOperand& spec, Text text, Argument& arg) {
    const auto& type = spec.type;
    const auto& key = spec.type_name;
    const bool mem = type.kind == OperandKind::Memory;
    if (type.kind == OperandKind::Register) {
        const bool fp = type.register_class == "floating";
        int value = reg(text, fp);
        if (value < 0 || (!fp && state.has("e") && value > 15)) return false;
        if (key == "sreg") {
            if (value == 8 || value == 9) value -= 8;
            else if (value >= 18 && value <= 23) value -= 16;
            else return false;
        }
        arg.value = value;
        return value >= type.minimum && value <= type.maximum;
    }
    if (mem) {
        auto pos = text.rfind('(');
        if (pos == text.npos || !text.ends_with(')')) return false;
        arg.base = reg(trim(text.substr(pos + 1, text.size() - pos - 2)));
        if (arg.base < type.minimum || arg.base > type.maximum || (state.has("e") && arg.base > 15)) return false;
        text = trim(text.substr(0,pos));
        if (text.empty()) text = "0";
    }
    if (key == "rm") {
        constexpr Text modes[] = {"rne","rtz","rdn","rup","rmm","","","dyn"};
        for (int i = 0; i < 8; ++i) if (!text.empty() && text == modes[i]) {
            arg.value = i;
            return true;
        }
        return false;
    }
    if (key == "fence") {
        constexpr Text bits = "wroi";
        for (char c : text) {
            auto i = bits.find(c);
            if (i == bits.npos) return text == "0";
            arg.value |= 1 << i;
        }
        return !text.empty();
    }
    if (key == "csr") {
        static const std::unordered_map<Text,unsigned> names{
#include "target/riscv/csr.def"
        };
        if (auto i = names.find(text); i != names.end()) {
            arg.value = i->second;
            return true;
        }
    }
    if (key == "fli") {
        auto n = fp_immediate(std::string(text), name.back());
        if (!n) return false;
        arg.value = *n;
        return true;
    }
    if (key == "rlist") {
        if (!text.starts_with('{') || !text.ends_with('}')) return false;
        auto list = split(text.substr(1, text.size()-2));
        if (list.empty() || reg(list.front()) != 1 || list.size() > 2) return false;
        arg.value = 4;
        if (list.size() == 2) {
            const auto dash = list[1].find('-');
            if (reg(trim(Text(list[1]).substr(0,dash))) != 8) return false;
            int last = dash == Text::npos ? 8 : reg(trim(Text(list[1]).substr(dash+1)));
            if (last >= 18 && last <= 25) last -= 8;
            else if (last == 27) last = 18;
            else if (last < 8 || last > 9) return false;
            arg.value = last - 3;
        }
        return !state.has("e") || arg.value <= 6;
    }
    if (text.empty()) return false;
    if (text.starts_with('%')) {
        const auto pos = text.find('(');
        if (pos == text.npos || !text.ends_with(')')) return false;
        const bool store = mem && (name.starts_with("s") || name.starts_with("fs"));
        const std::pair<Text, Reloc> ops[] = {
            {"%hi",Hi},{"%lo",store ? LoS : LoI},{"%pcrel_hi",PcHi},{"%pcrel_lo",store ? PcLoS : PcLoI},
            {"%got_pcrel_hi",GotHi},{"%tls_ie_pcrel_hi",TlsGotHi},{"%tls_gd_pcrel_hi",TlsGdHi},
            {"%tprel_hi",TpHi},{"%tprel_lo",store ? TpLoS : TpLoI},{"%tlsdesc_hi",DescHi},
            {"%tlsdesc_load_lo",DescLoad},{"%tlsdesc_add_lo",DescAdd},{"%tlsdesc_call",DescCall}};
        for (auto [op,r] : ops) if (op == text.substr(0,pos)) arg.relocation = r;
        if (!arg.relocation) return false;
        const bool high = arg.relocation == Hi || arg.relocation == PcHi || arg.relocation == GotHi ||
            arg.relocation == TpHi || arg.relocation == TlsGotHi || arg.relocation == TlsGdHi || arg.relocation == DescHi;
        if (high ? key != "u20" : (key != "mem" && key != "s12")) return false;
        text = text.substr(pos+1,text.size()-pos-2);
    }
    auto e = expression(as,text);
    if (!e) return false;
    arg.expression = *e;
    auto value = as.absolute_now(*e);
    if (!value) {
        if (type.kind == OperandKind::Label) arg.relocation = key == "b20" ? Jal :
            key == "b12" ? Branch : key == "b11" ? CJump : CBranch;
        return arg.relocation != None;
    }
    auto n = *value;
    if (arg.relocation == Hi) n = ((std::uint64_t(n) + 2048) >> 12) & 0xfffff;
    else if (arg.relocation == LoI || arg.relocation == LoS) n = ((n & 4095) ^ 2048) - 2048;
    else if (arg.relocation) return false;
    arg.relocation = None;
    if (name == "c.lui" && n >= 0xfffe0 && n <= 0xfffff) n -= 0x100000;
    int scale = type.kind == OperandKind::Label ? 2 : key == "prefetch" ? 32 :
        name == "c.addi16sp" ? 16 : name == "c.addi4spn" ? 4 :
        (key.starts_with("cm") || key.starts_with("sp")) && mem ? key.back() - '0' : 1;
    if (n % scale) return false;
    arg.value = n / scale;
    if (!wide && key == "u6" && arg.value >= 32) return false;
    return mem ? arg.value >= type.offset_minimum && arg.value <= type.offset_maximum :
                 arg.value >= type.minimum && arg.value <= type.maximum;
}

bool RiscV::legal(const ModelInstruction& form, std::span<const Argument> a) const {
    const auto& n = form.mnemonic;
    if ((n == "c.lui" || n == "c.addi4spn" || n == "c.mv" || n == "c.add" ||
         n == "cm.mvsa01" || n.starts_with("amocas.")) && a.size() < 2) return false;
    if ((n.starts_with("c.") && n != "c.nop" && n != "c.ebreak" && n != "c.unimp" &&
         !n.starts_with("c.ntl.") && !n.starts_with("c.mop.")) || n == "cm.jt" || n == "cm.jalt")
        if (a.empty()) return false;
    if (n.starts_with("c.")) {
        if (!state.has("zca")) return false;
        if (n == "c.lui" && a[0].value == 2) return false;
        if ((n == "c.addi4spn" && !a[1].value) || (n == "c.addi16sp" && !a[0].value) ||
            (n == "c.lui" && !a[1].value)) return false;
        if ((n == "c.jr" || n == "c.jalr" || n == "c.lwsp" || n == "c.ldsp" ||
             n == "c.addiw") && !a[0].value) return false;
        if ((n == "c.mv" || n == "c.add") && !a[1].value) return false;
        if (n == "c.mul" && !state.has("zmmul")) return false;
        if ((n == "c.sext.b" || n == "c.sext.h" || n == "c.zext.h") && !state.has("zbb")) return false;
        if (n == "c.zext.w" && !state.has("zba")) return false;
    }
    if (n == "cm.mvsa01" && a[0].value == a[1].value) return false;
    if (n == "cm.jt" && a[0].value >= 32) return false;
    if (n == "cm.jalt" && a[0].value < 32) return false;
    if ((n == "amocas.d" && !wide) || n == "amocas.q")
        if ((a[0].value | a[1].value) & 1) return false;
    if ((n == "amocas.b" || n == "amocas.h") && !state.has("zabha")) return false;
    if (std::ranges::find(form.features, "zfa") != form.features.end()) {
        if (n.ends_with(".h") && !state.has("zfh")) return false;
        if ((n.ends_with(".d") || n == "fmvp.d.x") && !state.has("d")) return false;
    }
    if ((n == "fcvt.d.h" || n == "fcvt.h.d") && !state.has("d")) return false;
    return true;
}

std::optional<Encoding> RiscV::encode(Assembler& as, const ModelInstruction& form, const Args& args) {
    const auto has = [&](Text f) {
        return state.has(f) || (state.has("c") && ((f == "zcf" && state.has("f") && !wide) ||
                                                   (f == "zcd" && state.has("d"))));
    };
    if ((!form.features.empty() && !std::ranges::any_of(form.features, has)) ||
        std::ranges::any_of(form.excludes, has)) return {};
    std::vector<Argument> values(form.operands.size());
    if (args.size() > values.size()) return {};
    Encoding result{std::uint32_t(form.fixed_bits), form.encoding_bytes};
    for (unsigned i = 0; i < values.size(); ++i) {
        auto& a = values[i];
        auto& spec = form.operands[i];
        if (i >= args.size()) {
            if (spec.type_name != "rm") return {};
            a.value = (form.mnemonic == "fcvt.d.s" || form.mnemonic == "fcvt.d.w" ||
                       form.mnemonic == "fcvt.d.wu" || form.mnemonic == "fcvt.d.h" ||
                       form.mnemonic == "fcvt.s.h") ? 0 : 7;
        } else if (spec.type_name == "spimm" && i) {
            auto adjust = number(as, args[i]);
            if (!adjust) return {};
            const auto list = values[0].value;
            const auto size = ((list - 3 + (list == 15)) * (wide ? 8 : 4) + 15) & ~15;
            const auto amount = form.mnemonic == "cm.push" ? -std::uint64_t(*adjust) : std::uint64_t(*adjust);
            if (amount % 16 || amount < std::uint64_t(size) || amount > std::uint64_t(size + 48)) return {};
            a.value = static_cast<std::int64_t>((amount - static_cast<std::uint64_t>(size)) / 16);
        } else if (!operand(as, form.mnemonic, spec, args[i], a)) return {};
        if (a.relocation) {
            result.relocation = a.relocation;
            result.expression = a.expression;
        }
    }
    if (!legal(form,values)) return {};
    for (const auto& field : form.fields) {
        auto bits = std::uint64_t(field.constant);
        for (const auto& term : field.terms) {
            auto& a = values[term.operand];
            auto x = std::uint64_t(term.part == 1 ? a.base : a.value);
            bits += term.negative ? -x : x;
        }
        result.word |= std::uint32_t((bits >> field.low) & ((1ULL << field.width) - 1)) << field.shift;
    }
    return result;
}

std::optional<Encoding> RiscV::compressed(Assembler& as, Text n, const Args& a) {
    if (!state.has("zca") || n.starts_with("c.") || n.starts_with("cm.")) return {};
    const auto candidate = [&](const std::string& name, const Args& args) -> std::optional<Encoding> {
        const auto it = table.forms.find("c." + name);
        if (it == table.forms.end()) return {};
        for (auto id : it->second)
            if (auto result = encode(as, table.entry(id), args)) return result;
        return {};
    };
    if (n == "ebreak" || n.starts_with("ntl.")) return candidate(std::string(n), {});
    const int d = a.empty() ? -1 : reg(a[0]);
    if (a.size() == 2) {
        if (n == "jal" && (!d || (d == 1 && !wide))) return candidate(d ? "jal" : "j", {a[1]});
        if (n == "lui" && d > 0 && d != 2 && !a[1].starts_with('%')) return candidate("lui", a);
        if (a[1].ends_with(')') && !a[1].starts_with('%')) {
            if (auto result = candidate(std::string(n) + "sp", a)) return result;
            return candidate(std::string(n), a);
        }
        if (d == reg(a[1]) && state.has("zcb")) return candidate(std::string(n), {a[0]});
    }
    if (a.size() != 3) return {};
    const auto x = reg(a[1]);
    if (n == "beq" || n == "bne") {
        if (d == 0 || x == 0) return candidate(n == "beq" ? "beqz" : "bnez", {a[d == 0],a[2]});
        return {};
    }
    if (a[2].starts_with('%')) return {};
    if (n == "addi" || n == "addiw" || n == "jalr" || n == "slli" || n == "srli" ||
        n == "srai" || n == "andi" || n == "xori") {
        const auto v = number(as, a[2]);
        if (!v) return {};
        if (n == "jalr") {
            if (*v == 0 && (d == 0 || d == 1) && x > 0)
                return candidate(d == 0 ? "jr" : "jalr", {a[1]});
            return {};
        }
        if (n == "addi") {
            if (!d && !x && !*v) return candidate("nop", {});
            if (d > 0 && !x) return candidate("li", {a[0],a[2]});
            if (d > 0 && x > 0 && !*v) return candidate("mv", {a[0],a[1]});
            if (d == 2 && x == 2 && !fits(*v,6)) return candidate("addi16sp", {a[2]});
            if (x == 2 && d != x) return candidate("addi4spn", {a[0],a[2]});
        }
        if (d > 0 && d == x) {
            if (n == "xori" && *v == -1) return candidate("not", {a[0]});
            if (n == "andi" && *v == 255) return candidate("zext.b", {a[0]});
            if (*v || n == "andi" || n == "addiw") return candidate(std::string(n), {a[0],a[2]});
        }
        return {};
    }
    const auto y = reg(a[2]);
    if (d <= 0 || x < 0 || y < 0) return {};
    if (n == "add" && !x && y) return candidate("mv", {a[0],a[2]});
    if (n == "add.uw" && d == x && !y) return candidate("zext.w", {a[0]});
    if (n == "add" || n == "addw" || n == "or" || n == "and" || n == "xor" || n == "mul" ||
        n == "sub" || n == "subw") {
        if (d == x || (d == y && !n.starts_with("sub")))
            return candidate(std::string(n), {a[0],a[d == x ? 2 : 1]});
    }
    return {};
}

void RiscV::fix(Assembler& as, Reloc r, ExpressionId expr) {
    as.add_fixup(kind(r), expr, loc);
    if (state.relax && (r == Call || r == CallPlt || (r >= PcHi && r <= TpAdd) ||
                        r == DescHi))
        as.add_fixup(kind(Relax), as.constant(0,loc), loc);
}

void RiscV::emit(Assembler& as, Encoding e) {
    mapping(as,'x');
    as.begin_instruction();
    auto& section = as.section(as.current_section());
    section.alignment = std::max<std::uint64_t>(section.alignment, state.has("zca") ? 2 : 4);
    const auto r = e.relocation;
    if (r == CBranch || r == CJump || r == Branch) {
        std::vector<std::uint8_t> small, large;
        auto append = [](auto& bytes, unsigned word, unsigned size) {
            for (unsigned i = 0; i < size; ++i) bytes.push_back(static_cast<std::uint8_t>(word >> (8*i)));
        };
        append(small, e.word, e.size);
        unsigned offset = 0;
        Reloc next = Jal;
        if (r == CJump) append(large, (e.word & 0x8000 ? 0 : 128) | 0x6f, 4);
        if (r == CBranch) {
            append(large, 0x63 | ((8 + ((e.word >> 7) & 7)) << 15) | ((e.word & 0x2000) >> 1), 4);
            next = Branch;
        }
        if (r == Branch) {
            append(large, (e.word ^ 0x1000) | branch_bits(8), 4);
            append(large, 0x6f, 4);
            offset = 4;
        }
        as.emit_relaxable(std::move(small),0,kind(r),std::move(large),offset,kind(next),e.expression,loc);
        return;
    }
    if (r) fix(as,r,e.expression);
    as.emit_integer(e.word,e.size);
}

void RiscV::li(Assembler& as, const std::string& rd, std::int64_t value) {
    if (!wide) value = std::int32_t(value);
    const auto low = ((value & 4095) ^ 2048) - 2048;
    const auto rest = std::uint64_t(value) - static_cast<std::uint64_t>(low);
    if (fits(value,32)) {
        if (rest) assemble_line(as,"lui",{rd,std::to_string((rest >> 12) & 0xfffff)});
        if (low || !rest)
            assemble_line(as,wide && rest ? "addiw" : "addi",{rd,rest ? rd : "zero",std::to_string(low)});
        return;
    }
    const auto shift = std::countr_zero(rest);
    li(as,rd,std::int64_t(rest) >> shift);
    assemble_line(as,"slli",{rd,rd,std::to_string(shift)});
    if (low) assemble_line(as,"addi",{rd,rd,std::to_string(low)});
}

void RiscV::address(Assembler& as, const std::string& rd, const std::string& tmp,
                    Text symbol, Text high, const std::string& operation) {
    const auto label = ".Lrv.pcrel." + std::to_string(++anchor);
    as.define_label(as.symbol(label,loc),loc);
    assemble_line(as,"auipc",{tmp,"%"+std::string(high)+"("+std::string(symbol)+")"});
    const auto low = "%pcrel_lo("+label+")";
    if (operation == "addi") assemble_line(as,operation,{rd,tmp,low});
    else assemble_line(as,operation,{rd,low+"("+tmp+")"});
}

void RiscV::assemble_line(Assembler& as, std::string n, Args a, bool compress) {
    const auto bad = [&] { as.error(loc, "invalid operands or unavailable extension for '" + n + "'"); };
    if (std::ranges::any_of(a, [](const auto& item) { return item.empty(); })) return bad();
    if (n == "li" && a.size() == 2) {
        const auto value = number(as,a[1]);
        if (!value || (!wide && (*value < INT32_MIN || *value > UINT32_MAX))) return bad();
        return li(as,a[0],*value);
    }
    if (a.size() == 2 && (n == "la" || n == "lla" || n == "lga" || n == "la.tls.ie" || n == "la.tls.gd")) {
        const bool got = n == "lga" || (n == "la" && state.pic);
        return address(as,a[0],a[0],a[1],got ? "got_pcrel_hi" : n == "la.tls.ie" ? "tls_ie_pcrel_hi" :
                       n == "la.tls.gd" ? "tls_gd_pcrel_hi" : "pcrel_hi",
                       got || n == "la.tls.ie" ? (wide ? "ld" : "lw") : "addi");
    }
    if (n == "tail" && a.size() == 2) n = "jump";
    if ((n == "call" && (a.size() == 1 || a.size() == 2)) || (n == "tail" && a.size() == 1) ||
        (n == "jump" && a.size() == 2)) {
        int rd = n == "call" ? (a.size() == 2 ? reg(a[0]) : 1) : 0;
        int tmp = n == "jump" ? reg(a[1]) : n == "tail" ? 6 : rd;
        if (tmp <= 0 || rd < 0 || (state.has("e") && tmp > 15)) return bad();
        auto symbol = a[n == "jump" ? 0 : a.size()-1];
        if (symbol.ends_with("@plt")) symbol.resize(symbol.size()-4);
        auto e = expression(as,symbol);
        if (!e) return bad();
        emit(as,{0x17U | unsigned(tmp << 7),4,CallPlt,*e});
        emit(as,{0x67U | unsigned(rd << 7) | unsigned(tmp << 15),4});
        return;
    }
    const bool load = n == "lb" || n == "lbu" || n == "lh" || n == "lhu" || n == "lw" || n == "lwu" || n == "ld";
    if (load && a.size() == 2 && !a[1].ends_with(')')) return address(as,a[0],a[0],a[1],"pcrel_hi",n);
    if (a.size() == 3 && (n == "sb" || n == "sh" || n == "sw" || n == "sd" || n == "flh" || n == "flw" ||
        n == "fld" || n == "fsh" || n == "fsw" || n == "fsd")) return address(as,a[0],a[2],a[1],"pcrel_hi",n);
    if (a.empty()) {
        if (n == "nop") { n = "addi"; a = {"zero","zero","0"}; }
        else if (n == "ret") { n = "jalr"; a = {"zero","ra","0"}; }
        else if (n == "unimp") {
            if (state.has("zca")) n = "c.unimp";
            else { n = "csrrw"; a = {"zero","cycle","zero"}; }
        } else if (n == "fence") a = {"iorw","iorw"};
        else if (n == "scall") n = "ecall";
        else if (n == "sbreak") n = "ebreak";
    }
    if ((n.ends_with(".vma") || n.ends_with(".vvma") || n.ends_with(".gvma")) && a.size() < 2)
        a.resize(2,"zero");
    if (a.size() == 1) {
        if (n == "j" || n == "jal") { a.insert(a.begin(), n == "j" ? "zero" : "ra"); n = "jal"; }
        else if (n == "jr" || n == "jalr") {
            a.insert(a.begin(), n == "jr" ? "zero" : "ra");
            n = "jalr";
        } else if (n.starts_with("rd") && (n.starts_with("rdcycle") || n.starts_with("rdtime") || n.starts_with("rdinstret"))) {
            a = {a[0],n.substr(2),"zero"};
            n = "csrrs";
        } else if (n == "frcsr" || n == "frflags" || n == "frrm") {
            a = {a[0],n == "frcsr" ? "fcsr" : n == "frflags" ? "fflags" : "frm","zero"};
            n = "csrrs";
        }
    }
    if ((n == "fscsr" || n == "fsrm" || n == "fsrmi" || n == "fsflags" || n == "fsflagsi") &&
        (a.size() == 1 || a.size() == 2)) {
        a = {a.size() == 2 ? a[0] : "zero",n == "fscsr" ? "fcsr" : n.starts_with("fsflags") ? "fflags" : "frm",a.back()};
        n = n.ends_with('i') ? "csrrwi" : "csrrw";
    }
    if (a.size() == 2) {
        if (n == "mv" || n == "sext.w" || n == "not" || n == "seqz" || n == "sltz" || n == "zext.b") {
            a.push_back(n == "not" ? "-1" : n == "seqz" ? "1" : n == "sltz" ? "zero" : n == "zext.b" ? "255" : "0");
            n = n == "sext.w" ? "addiw" : n == "not" ? "xori" : n == "seqz" ? "sltiu" :
                n == "sltz" ? "slt" : n == "zext.b" ? "andi" : "addi";
        } else if (n == "neg" || n == "negw" || n == "snez" || n == "sgtz") {
            a.insert(a.begin()+1,"zero");
            n = n == "neg" ? "sub" : n == "negw" ? "subw" : n == "snez" ? "sltu" : "slt";
        } else if (n == "beqz" || n == "bnez" || n == "bltz" || n == "bgez" || n == "blez" || n == "bgtz") {
            a.insert(a.begin() + (n == "blez" || n == "bgtz" ? 0 : 1),"zero");
            n = n == "blez" ? "bge" : n == "bgtz" ? "blt" : n.substr(0,3);
        } else if (n == "jalr") {
            const auto paren = a[1].rfind('(');
            if (paren == Text::npos) a.push_back("0");
            else if (a[1].ends_with(')')) {
                auto offset = a[1].substr(0,paren);
                a = {a[0],a[1].substr(paren+1,a[1].size()-paren-2),offset.empty() ? "0" : offset};
            }
        } else if (n == "csrr") { n = "csrrs"; a.push_back("zero"); }
        else if (n == "csrw" || n == "csrs" || n == "csrc" || n == "csrwi" || n == "csrsi" || n == "csrci") {
            a.insert(a.begin(),"zero"); n.insert(3,"r");
        } else if (n == "fmv.x.s") n = "fmv.x.w";
        else if (n == "fmv.s.x") n = "fmv.w.x";
        else if (n == "c.addi16sp" && reg(a[0]) == 2) a.erase(a.begin());
        else if ((n.starts_with("fmv.") && n.size() == 5) || n.starts_with("fabs.") || n.starts_with("fneg.")) {
            a.push_back(a.back());
            n = std::string(n.starts_with("fmv.") ? "fsgnj." : n.starts_with("fabs.") ? "fsgnjx." : "fsgnjn.") + n.back();
        } else if (n == "zext.w" && wide && state.has("zba")) { n = "add.uw"; a.push_back("zero"); }
        else if ((n == "zext.w" && wide) || (!state.has("zbb") && (n == "sext.b" || n == "sext.h" || n == "zext.h"))) {
            const auto shift = std::to_string((wide ? 64 : 32) - (n.back() == 'b' ? 8 : n.back() == 'h' ? 16 : 32));
            assemble_line(as,"slli",{a[0],a[1],shift});
            return assemble_line(as,n[0] == 'z' ? "srli" : "srai",{a[0],a[0],shift});
        }
    }
    if (a.size() == 3) {
        if (n == "ble" || n == "bgt" || n == "bleu" || n == "bgtu" || n == "sgt" || n == "sgtu") {
            if (n[0] == 'b') std::swap(a[0],a[1]);
            else std::swap(a[1],a[2]);
            n.replace(1,2,n[1] == 'l' ? "ge" : "lt");
        } else if (n.starts_with("fgt") || n.starts_with("fge")) {
            std::swap(a[1],a[2]); n[1] = 'l';
        } else if (n == "c.addi4spn" && reg(a[1]) == 2) a.erase(a.begin()+1);
        else if (n == "fcvtmod.w.d" && a[2] == "rtz") a.pop_back();
    }
    Argument annotation;
    if (n == "add" && a.size() == 4 && a[3].starts_with("%tprel_add(") && a[3].ends_with(')')) {
        auto e = expression(as,Text(a[3]).substr(11,a[3].size()-12));
        if (!e || reg(a[2]) != 4) return bad();
        annotation.expression = *e;
        annotation.relocation = TpAdd;
        a.pop_back();
    }
    if (n.starts_with("amo") || n.starts_with("lr.") || n.starts_with("sc.")) {
        unsigned bits = 0;
        if (n.ends_with(".aqrl")) { bits = 3; n.resize(n.size()-5); }
        else if (n.ends_with(".aq") || n.ends_with(".rl")) { bits = n.ends_with(".aq") ? 2 : 1; n.resize(n.size()-3); }
        a.push_back(std::to_string(bits));
    }
    const auto it = table.forms.find(n);
    if (it == table.forms.end()) return as.error(loc,"unknown RISC-V instruction '" + n + "'");
    for (auto id : it->second) {
        auto result = encode(as,table.entry(id),a);
        if (!result) continue;
        if (annotation.relocation) {
            result->relocation = annotation.relocation;
            result->expression = annotation.expression;
        } else if (compress && result->size == 4) {
            if (auto shorter = compressed(as,n,a)) result = shorter;
        }
        return emit(as,*result);
    }
    bad();
}

bool RiscV::raw(Assembler& as, Text text) {
    const auto space = text.find_first_of(" \t");
    auto form = text.substr(0,space);
    if (form.empty()) return false;
    if (space == text.npos || form.ends_with(',') || (form.front() >= '0' && form.front() <= '9')) {
        auto args = split(text);
        if (args.empty() || args.size() > 2) return false;
        auto word = number(as,args.back());
        if (!word || *word < 0 || *word > UINT32_MAX) return false;
        unsigned size = (*word & 3) == 3 ? 4 : 2;
        if ((size == 2 && *word > 65535) || (args.size() == 2 && number(as,args[0]) != size)) return false;
        emit(as,{std::uint32_t(*word),size});
        return true;
    }
    auto args = split(text.substr(space));
    static const std::map<Text,unsigned> opcodes{
        {"LOAD",3},{"LOAD_FP",7},{"CUSTOM_0",11},{"MISC_MEM",15},{"OP_IMM",19},{"AUIPC",23},
        {"OP_IMM_32",27},{"STORE",35},{"STORE_FP",39},{"CUSTOM_1",43},{"AMO",47},{"OP",51},
        {"LUI",55},{"OP_32",59},{"MADD",67},{"MSUB",71},{"NMSUB",75},{"NMADD",79},{"OP_FP",83},
        {"OP_V",87},{"CUSTOM_2",91},{"BRANCH",99},{"JALR",103},{"JAL",111},{"SYSTEM",115},
        {"CUSTOM_3",123},{"C0",0},{"C1",1},{"C2",2}};
    if (args.empty()) return false;
    if (auto i = opcodes.find(args[0]); i != opcodes.end()) args[0] = std::to_string(i->second);
    if ((form == "i" || form == "s" || form == "cl" || form == "cs") && args.size() == 4) {
        const auto pos = args.back().rfind('(');
        if (pos == Text::npos || !args.back().ends_with(')')) return false;
        const auto offset = pos ? args[3].substr(0,pos) : "0";
        args[3] = args[3].substr(pos+1,args[3].size()-pos-2);
        args.push_back(offset);
    }
    if (form == "r" && args.size() == 7) form = "r4";
    const bool compact = form.starts_with('c');
    Encoding result{0,compact ? 2U : 4U};
    std::size_t next = 0;
    bool valid = true;
    auto field = [&](unsigned bits, unsigned shift, bool is_reg = false, bool small = false) {
        if (next >= args.size()) { valid = false; return; }
        const auto& token = args[next++];
        std::optional<std::int64_t> value;
        if (is_reg) {
            int x = reg(token);
            if (x < 0) x = reg(token,true);
            value = x - (small ? 8 : 0);
        } else value = number(as,token);
        if (!value || *value < 0 || *value >= (1LL << bits)) valid = false;
        else result.word |= std::uint32_t(*value) << shift;
    };
    field(compact ? 2 : 7,0);
    if (form == "r" || form == "r4") {
        field(3,12);
        field(form == "r" ? 7 : 2,25);
        field(5,7,true); field(5,15,true); field(5,20,true);
        if (form == "r4") field(5,27,true);
    } else if (form == "cr" || form == "ca") {
        const bool ca = form == "ca";
        field(ca ? 6 : 4,ca ? 10 : 12);
        if (ca) field(2,5);
        field(ca ? 3 : 5,7,true,ca);
        field(ca ? 3 : 5,2,true,ca);
    } else {
        const bool store = form == "s";
        const bool branch = form == "b" || form == "sb";
        const bool jump = form == "j" || form == "uj";
        const bool u = form == "u";
        if (compact) {
            field(3,13);
            if (form == "ci" || form == "css") field(5,form == "ci" ? 7 : 2,true);
            else if (form == "ciw" || form == "cb") field(3,form == "cb" ? 7 : 2,true,true);
            else if (form == "cl" || form == "cs") { field(3,2,true,true); field(3,7,true,true); }
            else if (form != "cj") return false;
        } else if (u || jump) field(5,7,true);
        else if (branch || store || form == "i") {
            field(3,12);
            field(5,branch ? 15 : store ? 20 : 7,true);
            field(5,branch ? 20 : 15,true);
        } else return false;
        if (!valid || next >= args.size()) return false;
        const auto e = expression(as,args[next++]);
        if (!e) return false;
        auto v = as.absolute_now(*e);
        const auto x = std::uint32_t(v.value_or(0));
        if (branch || jump || form == "cb" || form == "cj") {
            if (!v) {
                result.expression = *e;
                result.relocation = branch ? Branch : jump ? Jal : form == "cb" ? CBranch : CJump;
            } else {
                if ((x & 1) || !fits(*v,branch ? 13 : jump ? 21 : form == "cb" ? 9 : 12)) return false;
                result.word |= branch ? branch_bits(x) : jump ? jump_bits(x) :
                               form == "cb" ? compact_branch_bits(x) : compact_jump_bits(x);
            }
        } else if (!v) return false;
        else if (form == "ci") result.word |= (x & 31) << 2 | (x & 32) << 7;
        else if (form == "css") result.word |= (x & 63) << 7;
        else if (form == "ciw") result.word |= (x & 255) << 5;
        else if (form == "cl" || form == "cs") result.word |= (x & 3) << 5 | (x & 28) << 8;
        else if (u && x <= 0xfffff) result.word |= x << 12;
        else if (u || !fits(*v,12)) return false;
        else if (store) result.word |= (x & 31) << 7 | (x & 0xfe0) << 20;
        else result.word |= x << 20;
    }
    if (!valid || next != args.size()) return false;
    emit(as,result);
    return true;
}

} // namespace

std::optional<std::vector<std::uint8_t>> assemble(const std::vector<const SourceFile*>& sources,
    const Subtarget& cpu, const assembler::Options& options, SourceManager& manager, Diagnostics& diagnostics) {
    RiscV target(cpu);
    return assembler::assemble(sources,target,options,manager,diagnostics);
}

} // namespace cross::riscv
