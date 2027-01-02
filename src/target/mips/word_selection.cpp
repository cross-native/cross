// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/function_plan.hpp"

#include "target/mips/select_operations.hpp"

#include <limits>
#include <ranges>

namespace cross::mips::detail {

enum class DataForm {
    Result, Inputs, InPlace, ToFpr, Load, PcLoad, Store, EncodedResult, EncodedInPlace, Divide, HiloDivide, HiloInput, HiloAccumulate, Fcc,
};

static DataForm data_form(Opcode opcode) {
    static constexpr DataForm forms[] = {
#define X(name, mnemonic, form) DataForm::form,
#include "target/mips/data_opcodes.def"
#undef X
    };
    return forms[static_cast<unsigned>(opcode) - static_cast<unsigned>(Opcode::DataAddu)];
}

// The word of the instruction table's form of `mnemonic` that the
// -march CPU has, from its operands' values in assembler order. A CPU
// whose features select an instruction its table entry does not list,
// such as the rotations of the `rotate` feature, takes the first form.
// Compressed forms never encode standard-mode code.
static std::uint32_t data_encoding(const Subtarget& subtarget, std::string_view mnemonic,
                         std::span<const std::int64_t> values) {
    const auto& table =
        *model_registry().instruction_table(subtarget.target().architecture);
    const ModelInstruction* chosen = nullptr;
    for (const auto index : table.forms.at(mnemonic)) {
        const auto& entry = table.entry(index);
        if (!entry.encoded || entry.compressed || entry.operands.size() != values.size()) continue;
        const auto has = [&](const std::string& feature) {
            return subtarget.has_feature(feature);
        };
        if ((entry.features.empty() ||
             std::any_of(entry.features.begin(), entry.features.end(), has)) &&
            std::none_of(entry.excludes.begin(), entry.excludes.end(), has)) {
            chosen = &entry;
            break;
        }
        if (!chosen) chosen = &entry;
    }
    return encode_entry(*chosen, values);
}

machine::SymbolOperand relocated(machine::SymbolOperand symbol, MipsRelocation kind) {
    symbol.relocation = relocation_id(kind);
    return symbol;
}

machine::TargetRelocationId relocation_id(MipsRelocation kind) {
    return {static_cast<std::uint16_t>(kind)};
}

std::string_view mips_relocation_name(machine::TargetRelocationId id) {
    static constexpr std::string_view names[] = {
        "", "jump26", "hi", "lo", "highest", "higher", "call16", "got",
        "got_page", "got_ofst", "hi(%neg(%gp_rel))", "lo(%neg(%gp_rel))",
        "gp_rel", "got_disp", "gottprel", "tprel_hi", "tprel_lo", "pcrel_hi", "pcrel_lo",
    };
    return names[id.value];
}

namespace {

// Keep the allocated operation as the scheduler's donor and debug identity.
// Each issued data instruction has its own physical operands in the word plan.
class DataWordSelector {
    using R = machine::Register;
    using I = machine::Instruction;
    using O = Opcode;
    using Words = std::vector<I>;

public:
    using FrameAddress = std::pair<R, std::int64_t>;
    using ResolveFrame = std::function<FrameAddress(const I&, const machine::StackSlotOperand&)>;
    using BlockLabel = std::function<std::string(machine::BlockId)>;

    DataWordSelector(const machine::Function& function, const Subtarget& subtarget, const hir::Module& hir,
                     const CompilerOptions& options, machine::PhysicalRegisterId got_base,
                     ResolveFrame resolve, BlockLabel block_label, Diagnostics& diagnostics)
        : function_(function), subtarget_(subtarget), diagnostics_(diagnostics), hir_(hir), options_(options),
          pic_(pic_model(subtarget, options)), got_base_(got_base),
          frame_address_(std::move(resolve)), block_label_(std::move(block_label)) {}

    bool keep_accumulator = false;

    bool select(const I& value, Words& words) {
        words_ = &words;
        value_ = &value;
        const auto op = decode_opcode(value.opcode);
        if (value.frame_effect) {
            const auto& frame = *value.frame_effect;
            if (op == O::FrameAdjust) {
                add_frame_offset(frame.base, frame.base, frame.stack_delta);
            } else if (op == O::FrameCopy) {
                copy(*frame.destination, frame.base);
            } else {
                for (const auto& transfer : frame.transfers)
                    frame_memory(transfer.reg, transfer.reg.mode.bits, op == O::FrameRestore,
                                 false, frame.base, transfer.offset);
            }
            if (!words.empty()) words.back().frame_unwind = value.frame_unwind;
            return true;
        }
        if (value.defs.size() == 1 && formed_value(function_, value.defs.front())) return true;
        if (value.kind == machine::InstructionKind::Copy || op == O::Expect) {
            copy(def(), use());
            return true;
        }
        if (value.kind != machine::InstructionKind::Target) return false;
        if (op == O::Machine) {
            const auto& form = subtarget_.target().instructions.at(
                std::get<machine::ImmediateOperand>(value.operands.front()).value);
            const bool load = form.assembly_mnemonic == "ldc1";
            if ((!load && form.assembly_mnemonic != "sdc1") || !split_fp_access(load)) return false;
            const auto data = physical(std::get<machine::RegisterOperand>(value.operands.at(1)).value);
            const auto base = physical(std::get<machine::RegisterOperand>(value.operands.at(2)).value);
            const auto offset = std::get<machine::ImmediateOperand>(value.operands.at(3)).value;
            access(data, 64, load, false, {base, static_cast<std::int64_t>(offset), {}});
        } else if (op == O::RspExtract) {
            word(O::DataMfc2, {def(), use(), value.operands.front()});
            if (!std::get<machine::ImmediateOperand>(value.operands.back()).value)
                word(O::DataAndi, {def(), def(), 65535});
        } else if (op == O::RspInsert) {
            copy(def(), use());
            word(O::DataMtc2, {use(1), def(), value.operands.front()}).uses.push_back(def());
        } else if (op == O::RspSplat) {
            const bool literal = !value.operands.empty(), formed = !value.uses.empty() && !use().id;
            if (formed && !keep_accumulator) {
                word(literal ? O::DataVnxor : O::DataVxor, {def(), def(), def()});
            } else if (formed || literal) {
                const auto bits = literal ? std::get<machine::ImmediateOperand>(value.operands.front())
                                          : machine::ImmediateOperand{0, 0, machine::i128};
                const machine::LiteralPoolOperand pool{bits, {}, 0, machine::LiteralPoolKind::Vector};
                const auto base = address_reg(scratch_or(0, 1));
                auto address = absolute(base, pool);
                if (!low_constants(subtarget_, options_)) {
                    add(base, address);
                    address = {base, 0, {}};
                }
                memory_word(O::DataLqv, def(), address);
            } else for (int e = 0; e < 16; e += 2)
                word(O::DataMtc2, {use(), def(), e}).uses.push_back(def());
        } else if (op == O::ReadStackPointer || op == O::ReturnAddress) {
            copy(def(), reg(op == O::ReturnAddress ? 31 : 29, def().mode));
        } else if (op == O::FloatCondition || op == O::UnorderedCondition || op == O::OrderedLessCondition) {
            condition(op);
        } else if (op >= O::Movn && op <= O::SelD) {
            static constexpr O selected[] = {
                O::DataMovn, O::DataMovz, O::DataMovt, O::DataMovf,
                O::DataMovnS, O::DataMovzS, O::DataMovtS, O::DataMovfS,
                O::DataMovnD, O::DataMovzD, O::DataMovtD, O::DataMovfD,
                O::DataSeleqz, O::DataSelnez, O::DataSelS, O::DataSelD};
            word(selected[static_cast<unsigned>(op) - static_cast<unsigned>(O::Movn)], {def(), use(), use(1)});
        } else if (op == O::Andi) {
            word(O::DataAndi, {def(), use(), value.operands.front()});
        } else if (op == O::Fconstant) {
            const auto& imm = std::get<machine::ImmediateOperand>(value.operands.front());
            if (imm.value || imm.high)
                diagnostics_.error(value.location, "MIPS constant needs selected materialization words");
            else zero_float(def());
        } else if (op == O::Mtc1High) {
            const auto dst = def();
            const bool high = feature(Feature::Mips32r2);
            auto& w = word(high ? O::DataMthc1 : O::DataMtc1,
                           {use(), high ? dst : reg(dst.id + 1)});
            // MTHC1 keeps the low half in the same FPR. On a paired
            // register file MTC1 writes a different, independent register.
            if (high) w.uses.push_back(use(1));
        } else if (op == O::Mfc1High) {
            const auto src = use();
            const bool high = feature(Feature::Mips32r2);
            word(high ? O::DataMfhc1 : O::DataMfc1,
                 {def(), high ? src : reg(src.id + 1)});
        } else if (bank_transfer(op)) {
            if (op == O::Mtc1 || op == O::Dmtc1)
                word(op == O::Dmtc1 ? O::DataDmtc1 : O::DataMtc1, {use(), def()});
            else word(op == O::Dmfc1 ? O::DataDmfc1 : O::DataMfc1, {def(), use()});
        } else if (op >= O::FloadPoolLo && op <= O::FloadPool) {
            const auto reloc = op == O::FloadPoolGp ? MipsRelocation::GpRel :
                op == O::FloadPoolGot ? MipsRelocation::GotOfst :
                op == O::FloadPoolLo ? MipsRelocation::Lo : MipsRelocation::Unspecified;
            const auto offset = value.operands.size() == 2 ?
                static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(value.operands.back()).value) : 0;
            access(def(), def().mode.bits, true, false,
                   {use(), 0, machine::LiteralPoolOperand{
                       std::get<machine::ImmediateOperand>(value.operands.front()), relocation_id(reloc), offset, machine::LiteralPoolKind::Floating}});
        } else if (op == O::FloadPoolPc) {
            const auto ref = machine::LiteralPoolOperand{
                std::get<machine::ImmediateOperand>(value.operands.front()), {}, 0,
                machine::LiteralPoolKind::Floating};
            access(def(), def().mode.bits, true, false, pcrel_base(address_reg(1), ref));
        } else if (op == O::GlobalAddress || op == O::LabelAddress || (op >= O::GlobalLoadSigned && op <= O::FglobalStore)) {
            global(op);
        } else if (op == O::IndexedAddress || (op >= O::IndexedLoadSigned && op <= O::FindexedLoad)) {
            indexed(op);
        } else if (op == O::PointerOffset || (op >= O::PointerLoadSigned && op <= O::FpointerStore)) {
            pointer(op);
        } else if (op == O::StackAddress || op == O::IncomingAddress || (op >= O::LoadSigned && op <= O::Fstore) ||
                   op == O::IncomingLoad || op == O::IncomingStore || op == O::OutgoingLoad || op == O::OutgoingStore) {
            frame_access(op);
        } else if (op == O::StackImmediate) {
            immediate(def(), std::get<machine::ImmediateOperand>(value.operands.front()).value);
        } else if (op == O::Patch) {
            patch();
        } else if (op == O::Constant) {
            constant();
        } else if (op == O::ThreadPointer) {
            copy(def(), read_thread_pointer(def()));
        } else if (op == O::TlsAddress) {
            const auto at = address_reg(scratch_or(0, 1));
            const auto symbol = std::get<machine::SymbolOperand>(value.operands.front());
            reference(word(O::DataLui, {at}), relocated(symbol, MipsRelocation::TpRelHi));
            word(add_address(), {def(), use(), at});
        } else if (op == O::GlobalHigh || op == O::LoadGotTpRel ||
                   (op >= O::LuiHi && op <= O::LoadGotDisp)) {
            relocation_word(op);
        } else if (op == O::ScaledAdd || op == O::AlignBytes) {
            const bool d = wide(def());
            const auto selected = op == O::ScaledAdd ? (d ? O::DataDlsa : O::DataLsa)
                                                     : (d ? O::DataDalign : O::DataAlign);
            word(selected, {def(), use(), use(1), value.operands.back()});
        } else if (op == O::ReverseByteBits) {
            word(wide(def()) ? O::DataDbitswap : O::DataBitswap, {def(), use()});
        } else if (op == O::AddUpper) {
            if (use().id == 0) word(O::DataLui, {def(), value.operands.back()});
            else word(wide(def()) ? O::DataDaui : O::DataAui, {def(), use(), value.operands.back()});
        } else if (op == O::Dahi || op == O::Dati) {
            word(op == O::Dahi ? O::DataDahi : O::DataDati, {def(), use(), value.operands.back()});
        } else if (op >= O::Add && op <= O::CmpUge) {
            binary(op);
        } else if (split_hilo_start(op)) {
            hilo(op, use(), use(1));
        } else if (split_hilo_read(op)) {
            word(op == O::MoveFromHi ? O::DataMfhi : O::DataMflo, {def()});
        } else if (op == O::Neg) {
            word(wide(use()) ? O::DataDsubu : O::DataSubu, {def(), zero(), use()});
        } else if (op == O::Not) {
            word(O::DataNor, {def(), use(), zero()});
        } else if (op == O::Iszero) {
            word(O::DataSltiu, {def(), use(), 1});
        } else if (op >= O::Fadd && op <= O::Fdiv) {
            static constexpr O forms[][2] = {
                {O::DataAddS, O::DataAddD}, {O::DataSubS, O::DataSubD},
                {O::DataMulS, O::DataMulD}, {O::DataDivS, O::DataDivD}};
            word(forms[static_cast<unsigned>(op) - static_cast<unsigned>(O::Fadd)][wide(use())],
                 {def(), use(), use(1)});
        } else if (op == O::Fneg) {
            word(wide(use()) ? O::DataNegD : O::DataNegS, {def(), use()});
        } else if (op == O::WordAccumulatorInit) {
            word(O::DataMthi, {zero()});
            word(O::DataMtlo, {use()});
        } else if (op == O::UnsignedProductAccumulate) {
            word(O::DataMaddu, {use(), use(1)});
        } else if (op == O::WordProductAccumulate || op == O::WordProductSubtract) {
            word(op == O::WordProductAccumulate ? O::DataMadd : O::DataMsub, {use(), use(1)});
        } else if (op == O::WordAccumulatorResult) {
            word(O::DataMflo, {def()});
        } else if (op == O::MulAcc) {
            word(O::DataMtlo, {use(2)});
            word(wide(def()) ? O::DataDmacc : O::DataMacc, {def(), use(), use(1)});
        } else if (op == O::ByteAdd) {
            word(O::DataBaddu, {def(), use(), use(1)});
        } else if (op == O::Clz || op == O::Clo || op == O::Popcount || op == O::Bswap ||
                   op == O::Extract || op == O::Insert ||
                   op == O::ClearInsert || op == O::SignedExtract) {
            bits(op);
        } else if (op >= O::Sext && op <= O::Fptoui) {
            cast(op);
        } else if (op == O::FtruncateInt) {
            const auto selected = wide(def()) ? (wide(use()) ? O::DataTruncLD : O::DataTruncLS)
                : !feature(Feature::Mips2) ? (wide(use()) ? O::DataCvtWD : O::DataCvtWS)
                : (wide(use()) ? O::DataTruncWD : O::DataTruncWS);
            word(selected, {def(), use()});
        } else if (op == O::CvtWord) {
            word(wide(def()) ? O::DataCvtDW : O::DataCvtSW, {def(), use()});
        } else if (op == O::FabsNative) {
            word(wide(def()) ? O::DataAbsD : O::DataAbsS, {def(), use()});
        } else if (op == O::Fabs || op == O::Fcopysign || op == O::FnegSign) {
            sign_bits(op);
        } else {
            return false;
        }
        return true;
    }

private:
    struct Field {
        machine::Operand operand;
        Field(R r) : operand(machine::RegisterOperand{r}) {}
        Field(std::int64_t n) : operand(machine::ImmediateOperand{
            static_cast<std::uint64_t>(n), 0, machine::i64, true}) {}
        Field(machine::Operand value) : operand(std::move(value)) {}
    };
    R physical(R r) const {
        if (r.kind == machine::RegisterKind::Physical) return r;
        if (const auto unit = machine::storage_register(function_, r.id))
            return R::physical_register(*unit, r.mode);
        diagnostics_.error(value_->location, "MIPS data instruction needs an allocated register");
        return zero();
    }
    R use(unsigned n = 0) const { return physical(value_->uses.at(n)); }
    R def(unsigned n = 0) const { return physical(value_->defs.at(n)); }
    static R reg(unsigned id, machine::IntegerMode mode = machine::i32) {
        return R::physical_register({id}, mode);
    }
    static R zero() { return reg(0); }
    static bool wide(R r) { return r.mode.bits > 32; }
    static bool fp(R r) { return r.id >= fpr_physical_base; }
    bool feature(Feature f) const { return subtarget_.has_feature(f); }
    bool allegrex() const { return feature(Feature::Allegrex); }

    I& word(O op, std::initializer_list<Field> fields) {
        auto& w = words_->emplace_back();
        w.opcode = op;
        w.location = value_->location;
        w.inline_site = value_->inline_site;
        const auto form = data_form(op);
        w.may_load = form == DataForm::Load || form == DataForm::PcLoad;
        w.may_store = form == DataForm::Store;
        // The final scheduler can exchange two ordinary reads. Keep the
        // source operation's ordering requirements through expansion.
        if (w.may_load) {
            w.has_side_effects = value_->has_side_effects || !value_->may_load || value_->may_store;
            w.is_volatile_access = value_->is_volatile_access;
        }
        for (const auto& field : fields) {
            const auto index = w.operands.size();
            w.operands.push_back(field.operand);
            if (const auto* r = std::get_if<machine::RegisterOperand>(&field.operand)) {
                const bool output = form == DataForm::ToFpr ? index == 1 :
                    index == 0 && form != DataForm::Inputs && form != DataForm::HiloDivide &&
                    form != DataForm::HiloInput && form != DataForm::HiloAccumulate && form != DataForm::Store;
                if (output) w.defs.push_back(r->value);
                if (!output || form == DataForm::InPlace || form == DataForm::EncodedInPlace)
                    w.uses.push_back(r->value);
            }
        }
        if (form == DataForm::Inputs || form == DataForm::HiloDivide) {
            const auto mode = w.uses.back().mode;
            w.defs = {reg(hi_storage.value, mode), reg(lo_storage.value, mode)};
        } else if (form == DataForm::HiloInput) {
            const auto id = op == O::DataMthi ? hi_storage : lo_storage;
            w.defs = {reg(id.value, w.uses.front().mode)};
        } else if (form == DataForm::HiloAccumulate) {
            w.defs = {reg(hi_storage.value), reg(lo_storage.value)};
            w.uses.insert(w.uses.end(), w.defs.begin(), w.defs.end());
        } else if (op == O::DataMacc || op == O::DataDmacc) {
            w.uses.push_back(reg(hi_storage.value, w.defs.front().mode));
            w.uses.push_back(reg(lo_storage.value, w.defs.front().mode));
            w.clobbers = {reg(hi_storage.value), reg(lo_storage.value)};
        } else if (op == O::DataMflo || op == O::DataMfhi) {
            w.uses.push_back(reg(op == O::DataMflo ? lo_storage.value : hi_storage.value, w.defs.front().mode));
        } else if (op == O::DataMultGpr ||
                   ((op == O::DataMul || op == O::DataDmul) && !release6(subtarget_))) {
            w.clobbers = {reg(hi_storage.value), reg(lo_storage.value)};
        }
        if (form == DataForm::EncodedResult || form == DataForm::EncodedInPlace ||
            (form == DataForm::HiloAccumulate && feature(Feature::Allegrex))) {
            std::vector<std::int64_t> values;
            for (const auto& field : fields) {
                const auto* r = std::get_if<machine::RegisterOperand>(&field.operand);
                values.push_back(r ? r->value.id : static_cast<std::int64_t>(
                    std::get<machine::ImmediateOperand>(field.operand).value));
            }
            const auto mnemonic = opcode_name(op).substr(std::string_view("mips.insn.").size());
            w.operands.emplace_back(machine::ImmediateOperand{data_encoding(subtarget_, mnemonic, values), 0, machine::i32});
        }
        return w;
    }

    void copy(R dst, R src) {
        if (dst.id == src.id) return;
        if (feature(Feature::Rsp) && fp(dst) != fp(src)) {
            diagnostics_.error(value_->location, "RSP vector arguments and results require the x32-rsp ABI");
            return;
        }
        if (feature(Feature::Rsp) && fp(dst) && fp(src)) {
            if (!keep_accumulator) word(O::DataVor, {dst, src, src});
            else {
                // Unlike every vector ALU copy, transfers preserve ACC_LO.
                const auto temp = reg(scratch_or(0, 1));
                for (int e = 0; e < 16; e += 2) {
                    word(O::DataMfc2, {temp, src, e});
                    word(O::DataMtc2, {temp, dst, e}).uses.push_back(dst);
                }
            }
            return;
        }
        if (fp(dst) && !fp(src)) word(wide(dst) ? O::DataDmtc1 : O::DataMtc1, {src, dst});
        else if (!fp(dst) && fp(src)) word(wide(src) ? O::DataDmfc1 : O::DataMfc1, {dst, src});
        else if (dst.mode == machine::i128) word(O::DataPor, {dst, src, zero()});
        else word(!fp(dst) ? O::DataMove : wide(dst) ? O::DataMovD : O::DataMovS, {dst, src});
    }

    void hilo(O op, R left, R right) {
        const bool d = wide(left);
        if (op == O::MulStart || op == O::MultuStart)
            word(op == O::MulStart ? (d ? O::DataDmult : O::DataMult)
                                   : (d ? O::DataDmultu : O::DataMultu), {left, right});
        else
            word(op == O::DivStart ? (d ? O::DataHiloDdiv : O::DataHiloDiv)
                                   : (d ? O::DataHiloDdivu : O::DataHiloDivu), {zero(), left, right});
    }

    static O shift(O op, bool d, bool immediate, unsigned amount = 0) {
        if (op == O::Shl) return !immediate ? (d ? O::DataDsllv : O::DataSllv)
            : !d ? O::DataSll : amount >= 32 ? O::DataDsll32 : O::DataDsll;
        if (op == O::ShrS) return !immediate ? (d ? O::DataDsrav : O::DataSrav)
            : !d ? O::DataSra : amount >= 32 ? O::DataDsra32 : O::DataDsra;
        return !immediate ? (d ? O::DataDsrlv : O::DataSrlv)
            : !d ? O::DataSrl : amount >= 32 ? O::DataDsrl32 : O::DataDsrl;
    }

    void rotate(O op, const machine::ImmediateOperand* imm) {
        const auto dst = def(), src = use();
        const bool d = wide(src), left = op == O::Rotl;
        if (imm) {
            const auto amount = static_cast<unsigned>((left ? -imm->value : imm->value) % (d ? 64 : 32));
            if (!amount) copy(dst, src);
            else word(!d ? O::DataEncodedRotr : amount >= 32 ? O::DataDrotr32 : O::DataDrotr,
                      {dst, src, amount % 32});
        } else {
            auto count = use(1);
            if (left) {
                const auto negated = reg(staging(0, 3), src.mode);
                word(d ? O::DataDsubu : O::DataSubu, {negated, zero(), count});
                count = negated;
            }
            word(d ? O::DataDrotrv : O::DataEncodedRotrv, {dst, src, count});
        }
    }

    void binary(O op) {
        const auto* imm = std::get_if<machine::ImmediateOperand>(&value_->operands.at(1));
        const auto left = use(), dst = def();
        const bool d = wide(left);
        const auto right = imm ? zero() : use(1);
        if (op >= O::CmpEq && op <= O::CmpUge) {
            using MI = Instruction;
            if (op == O::CmpEq || op == O::CmpNe) {
                const auto number = imm ? std::optional{static_cast<std::int64_t>(imm->value)}
                                        : std::nullopt;
                const bool zero = left.id == 0 || (!imm && right.id == 0);
                if (const auto word_form = octeon_equality(subtarget_, op == O::CmpEq, zero, number)) {
                    if (number)
                        word(*word_form == MI::Seqi ? O::DataSeqi : O::DataSnei, {dst, left, *number});
                    else
                        word(*word_form == MI::Seq ? O::DataSeq : O::DataSne, {dst, left, right});
                    return;
                }
            }
            const auto emit = [&](O part, R dest, const std::vector<R>& uses,
                                  std::optional<std::int64_t> field) {
                const O selected = part == O::XorWord ? O::DataXor : part == O::Xori ? O::DataXori :
                    part == O::Daddiu ? O::DataDaddiu : part == O::Addiu ? O::DataAddiu :
                    part == O::Slt ? O::DataSlt : part == O::Sltu ? O::DataSltu :
                    part == O::Slti ? O::DataSlti : O::DataSltiu;
                if (field) word(selected, {dest, uses.front(), *field});
                else word(selected, {dest, uses.front(), uses.back()});
            };
            if (!comparison_parts(op, imm, dst, left, right, emit))
                diagnostics_.error(value_->location, "unencodable MIPS comparison immediate");
            return;
        }
        if (op == O::Rotl || op == O::Rotr) { rotate(op, imm); return; }
        O selected;
        switch (op) {
        case O::Add: selected = imm ? (d ? O::DataDaddiu : O::DataAddiu)
                                    : (d ? O::DataDaddu : O::DataAddu); break;
        case O::Sub: selected = d ? O::DataDsubu : O::DataSubu; break;
        case O::And: selected = imm ? O::DataAndi : O::DataAnd; break;
        case O::Or: selected = imm ? O::DataOri : O::DataOr; break;
        case O::Xor: selected = imm ? O::DataXori : O::DataXor; break;
        case O::Shl: case O::ShrS: case O::ShrU: {
            const auto amount = imm ? static_cast<unsigned>(imm->value) : 0;
            selected = shift(op, d, imm != nullptr, amount);
            if (imm) { word(selected, {dst, left, d ? amount % 32 : amount}); return; }
            break;
        }
        case O::Mul: case O::Mulhs: case O::Mulhu:
            if (op == O::Mul && !d && selects_three_operand_multiply(subtarget_))
                selected = O::DataMul;
            else if (op == O::Mul && !d && selects_gpr_mult(subtarget_))
                selected = O::DataMultGpr;
            else if (op == O::Mul && d && selects_octeon_dmul(subtarget_))
                selected = O::DataDmul;
            else if (release6(subtarget_))
                selected = op == O::Mul ? O::DataDmul : op == O::Mulhs ? (d ? O::DataDmuh : O::DataMuh)
                                                                      : (d ? O::DataDmuhu : O::DataMuhu);
            else {
                hilo(op == O::Mulhu ? O::MultuStart : O::MulStart, left, right);
                word(op == O::Mul ? O::DataMflo : O::DataMfhi, {dst});
                return;
            }
            break;
        default: {
            const bool sign = op == O::Sdiv || op == O::Srem || op == O::Sdivrem;
            const bool rem = op == O::Srem || op == O::Urem;
            const bool both = op == O::Sdivrem || op == O::Udivrem;
            if (!release6(subtarget_) || both) {
                hilo(sign ? O::DivStart : O::DivuStart, left, right);
                word(rem ? O::DataMfhi : O::DataMflo, {dst});
                if (both) word(O::DataMfhi, {def(1)});
                return;
            }
            selected = rem ? (sign ? (d ? O::DataDmod : O::DataMod) : (d ? O::DataDmodu : O::DataModu))
                           : (sign ? (d ? O::DataDdiv : O::DataDiv) : (d ? O::DataDdivu : O::DataDivu));
            break;
        }
        }
        word(selected, {dst, left, imm ? Field{machine::Operand{*imm}} : Field{right}});
    }

    void bits(O op) {
        const auto dst = def(), src = use();
        const bool d = wide(src);
        if (op == O::Clz || op == O::Clo) {
            const bool ones = op == O::Clo;
            word(d ? (ones ? O::DataDclo : O::DataDclz) : allegrex() ?
                (ones ? O::DataEncodedClo : O::DataEncodedClz) : (ones ? O::DataClo : O::DataClz), {dst, src});
        } else if (op == O::Popcount) {
            word(d ? O::DataDpop : O::DataPop, {dst, src});
        } else if (op == O::Bswap) {
            if (d) { word(O::DataDsbh, {dst, src}); word(O::DataDshd, {dst, dst}); }
            else if (src.mode.bits == 16 || !allegrex()) {
                word(allegrex() ? O::DataEncodedWsbh : O::DataWsbh, {dst, src});
                if (src.mode.bits == 16) word(O::DataAndi, {dst, dst, 65535});
                else word(O::DataRotr, {dst, dst, 16});
            } else word(O::DataEncodedWsbw, {dst, src});
        } else {
            const auto& args = value_->operands;
            const auto pos = std::get<machine::ImmediateOperand>(args[args.size()-2]).value;
            const auto size = std::get<machine::ImmediateOperand>(args.back()).value;
            if (op == O::ClearInsert || op == O::SignedExtract) {
                const auto selected = op == O::ClearInsert
                    ? (pos >= 32 ? O::DataCins32 : O::DataCins)
                    : (pos >= 32 ? O::DataExts32 : O::DataExts);
                word(selected, {dst, src, static_cast<std::int64_t>(pos % 32),
                                        static_cast<std::int64_t>(size - 1)});
                return;
            }
            const bool insert = op == O::Insert;
            const auto input = insert ? use(1) : src;
            const auto work = insert && dst.id == input.id && dst.id != src.id ? reg(staging(0, 3), dst.mode) : dst;
            if (insert) copy(work, src);
            O selected;
            if (wide(dst))
                selected = insert ? (pos >= 32 ? O::DataDinsu : pos+size > 32 ? O::DataDinsm : O::DataDins)
                                  : (pos >= 32 ? O::DataDextu : size > 32 ? O::DataDextm : O::DataDext);
            else selected = insert ? (allegrex() ? O::DataEncodedIns : O::DataIns)
                                   : (allegrex() ? O::DataEncodedExt : O::DataExt);
            word(selected, {work, input, static_cast<std::int64_t>(pos), static_cast<std::int64_t>(size)});
            copy(dst, work);
        }
    }

    void normalize(R dst, R src, unsigned bits, bool sign) {
        if (bits == 32 && feature(Feature::Mips3)) {
            if (sign) word(O::DataSll, {dst, src, 0});
            else {
                word(O::DataDsll32, {dst, src, 0});
                word(O::DataDsrl32, {dst, dst, 0});
            }
        } else if (bits == 16 || bits <= 8) {
            if (!sign) word(O::DataAndi, {dst, src, bits == 16 ? 65535 : 255});
            else if (selects_sign_extension(subtarget_)) {
                const auto op = bits == 16 ? (allegrex() ? O::DataEncodedSeh : O::DataSeh)
                                           : (allegrex() ? O::DataEncodedSeb : O::DataSeb);
                word(op, {dst, src});
            } else {
                const auto amount = bits == 16 ? 16 : 24;
                word(O::DataSll, {dst, src, amount});
                word(O::DataSra, {dst, dst, amount});
            }
        } else {
            copy(dst, src);
        }
    }

    using Reference = std::variant<machine::SymbolOperand, machine::LiteralPoolOperand>;

    struct Address {
        R base;
        std::int64_t offset{};
        std::optional<Reference> reference;
    };

    static Reference with_relocation(Reference ref, MipsRelocation kind) {
        std::visit([&](auto& value) { value.relocation = relocation_id(kind); }, ref);
        return ref;
    }

    static void reference(I& word, const Reference& ref) {
        std::visit([&](const auto& value) { word.operands.emplace_back(value); }, ref);
    }

    machine::SymbolOperand referenced_symbol(const machine::Operand& operand) const {
        if (const auto* symbol = std::get_if<machine::SymbolOperand>(&operand)) return *symbol;
        machine::SymbolOperand label;
        label.name = block_label_(std::get<machine::BlockOperand>(operand).target);
        return label;
    }

    R address_reg(unsigned id) const { return reg(id, {static_cast<std::uint16_t>(hir_.address_bits)}); }
    // The register through which the expansion stages `slot`: a naked
    // function's scratch for it, otherwise the function's staging register
    // `managed`.
    unsigned scratch_or(unsigned slot, unsigned fallback) const {
        const auto scratch = expansion_scratch(function_, *value_, machine::VirtualRegisterClass::Integer, slot);
        return scratch ? scratch->value : fallback;
    }
    unsigned staging(unsigned slot, unsigned managed) const {
        return scratch_or(slot, staging_gpr(function_, managed).value);
    }
    unsigned staging(unsigned slot) const { return staging(slot, slot); }
    R got_base() const { return address_reg(got_base_.value); }
    bool wide_address() const { return hir_.address_bits > 32; }
    O add_address() const { return wide_address() ? O::DataDaddu : O::DataAddu; }
    O add_offset() const { return wide_address() ? O::DataDaddiu : O::DataAddiu; }
    bool large_model() const { return wide_address() && options_.code_model == CodeModel::Large; }

    void immediate(R dst, std::uint64_t bits) {
        immediate_parts(bits, dst.mode.bits, [&](Instruction op, bool reuse, std::int64_t field) {
            if (op == Instruction::Li) {
                const auto value = static_cast<std::uint32_t>(field);
                if (word_instructions(value) == 1) word(O::DataLi, {dst, field});
                else {
                    word(O::DataLui, {dst, value >> 16});
                    word(O::DataOriLow, {dst, dst, value & 0xffffU});
                }
                return;
            }
            const auto source = reuse ? dst : zero();
            const auto selected = op == Instruction::Addiu ? O::DataAddiu : op == Instruction::Ori ? O::DataOri :
                op == Instruction::Dsll ? O::DataDsll : op == Instruction::Dsll32 ? O::DataDsll32 :
                op == Instruction::Dsrl ? O::DataDsrl : op == Instruction::Dsrl32 ? O::DataDsrl32 :
                op == Instruction::Dahi ? O::DataDahi : O::DataDati;
            word(selected, {dst, source, field});
        }, has_upper_immediates(subtarget_));
    }

    void add(R dst, const Address& address, bool suppress_zero = false) {
        if (address.reference) reference(word(add_offset(), {dst, address.base}), *address.reference);
        else if (suppress_zero && address.offset == 0) copy(dst, address.base);
        else word(add_offset(), {dst, address.base, address.offset});
    }

    void add_frame_offset(R dst, R base, std::int64_t offset) {
        if (std::in_range<std::int16_t>(offset)) {
            word(add_offset(), {dst, base, offset});
        } else {
            const auto temp = dst.id == base.id ? address_reg(scratch_or(0, 1)) : dst;
            immediate(temp, static_cast<std::uint64_t>(offset));
            word(add_address(), {dst, base, temp});
        }
    }

    void frame_memory(R data, unsigned bits, bool load, bool sign, R base, std::int64_t offset) {
        const auto last = offset + (fp(data) && bits > 32 && split_fp_access(load) ? 4 : 0);
        if (!std::in_range<std::int16_t>(offset) || !std::in_range<std::int16_t>(last)) {
            // A reload can stand between a comparison into $at and its
            // branch, so it forms the address in its own result.
            const auto temp = address_reg(load && !fp(data) && data.id != base.id ? data.id
                : scratch_or(0, !load && data.id == 1 ? staging_gpr(function_, 0).value : 1));
            add_frame_offset(temp, base, offset);
            base = temp;
            offset = 0;
        }
        access(data, bits, load, sign, {base, offset, {}});
    }

    static O access_opcode(unsigned bits, bool load, bool floating, bool sign) {
        if (floating)
            return load ? (bits <= 32 ? O::DataLwc1 : O::DataLdc1) : (bits <= 32 ? O::DataSwc1 : O::DataSdc1);
        if (bits == 128) return load ? O::DataLq : O::DataSq;
        if (!load) return bits <= 8 ? O::DataSb : bits <= 16 ? O::DataSh : bits <= 32 ? O::DataSw : O::DataSd;
        return bits <= 8 ? (sign ? O::DataLb : O::DataLbu) : bits <= 16 ? (sign ? O::DataLh : O::DataLhu) :
               bits <= 32 ? O::DataLw : O::DataLd;
    }

    void memory_word(O opcode, R data, const Address& address) {
        auto& w = word(opcode, {data, address.base});
        if (address.reference) reference(w, *address.reference);
        else w.operands.emplace_back(machine::ImmediateOperand{
            static_cast<std::uint64_t>(address.offset), 0, machine::i64, true});
    }

    bool split_fp_access(bool load) const {
        if (feature(Feature::Rsp)) return false;
        return !feature(Feature::Mips2) || (feature(Feature::Fp32) &&
            !subtarget_.has_instruction(load ? Instruction::Ldc1 : Instruction::Sdc1));
    }

    void access(R data, unsigned bits, bool load, bool sign, Address address) {
        if (feature(Feature::Rsp) && fp(data)) {
            // LQV stops at the next quadword boundary. LRV at address+16
            // supplies exactly the missing tail, including an empty tail.
            const bool pair = value_->may_be_unaligned || address.offset % 16;
            if (!rsp_vector_reach(address.offset, pair) || (address.reference && pair)) {
                const auto base = address_reg(scratch_or(0, 1));
                add(base, address);
                address = {base, 0, {}};
            }
            memory_word(load ? O::DataLqv : O::DataSqv, data, address);
            if (pair) {
                address.offset += 16;
                memory_word(load ? O::DataLrv : O::DataSrv, data, address);
                if (load) words_->back().uses.push_back(data);
            }
            return;
        }
        const auto opcode = access_opcode(bits, load, fp(data), sign);
        const bool pair = fp(data) && bits > 32 && split_fp_access(load);
        if (!pair) { memory_word(opcode, data, address); return; }
        const bool little = subtarget_.target().data_layout.byte_order == ByteOrder::Little;
        // The first load can use the second load for its delay. Only the last
        // result establishes the deferred load hazard at the packet boundary.
        memory_word(load ? O::DataLwc1Pair : O::DataSwc1, reg(data.id + !little), address);
        if (address.reference)
            std::visit([](auto& value) { value.addend += 4; }, *address.reference);
        else address.offset += 4;
        memory_word(load ? O::DataLwc1 : O::DataSwc1, reg(data.id + little), address);
    }

    // Forms all of the address of `expression` in `result` except its low
    // part, which the returned address adds.
    Address absolute(R result, const Reference& expression) {
        if (low_addresses(subtarget_, options_))
            return {zero(), 0, with_relocation(expression, MipsRelocation::Lo)};
        const auto field = [&](O op, MipsRelocation kind, bool first) {
            auto& w = first ? word(op, {result}) : word(op, {result, result});
            reference(w, with_relocation(expression, kind));
        };
        field(O::DataLui, large_model() ? MipsRelocation::Highest : MipsRelocation::Hi, true);
        if (large_model()) {
            field(O::DataDaddiu, MipsRelocation::Higher, false);
            word(O::DataDsll, {result, result, 16});
            field(O::DataDaddiu, MipsRelocation::Hi, false);
            word(O::DataDsll, {result, result, 16});
        }
        return {result, 0, with_relocation(expression, MipsRelocation::Lo)};
    }

    void materialize_absolute(R result, const Reference& expression) { add(result, absolute(result, expression)); }

    Address external_addend(R base, std::int64_t offset) {
        if (offset >= -32768 && offset <= 32767) return {base, offset, {}};
        const auto scratch = address_reg(1);
        immediate(scratch, static_cast<std::uint64_t>(offset));
        word(add_address(), {base, base, scratch});
        return {base, 0, {}};
    }

    Address got(R result, Reference ref, bool local) {
        auto original = ref;
        std::int64_t addend = 0;
        if (!local) addend = std::exchange(std::get<machine::SymbolOperand>(ref).addend, 0);
        const auto reloc = new_abi(subtarget_) ? (local ? MipsRelocation::GotPage : MipsRelocation::GotDisp) :
                                           MipsRelocation::Got;
        memory_word(wide_address() ? O::DataLd : O::DataLw, result,
                    {got_base(), 0, with_relocation(std::move(ref), reloc)});
        if (!local) return external_addend(result, addend);
        return {result, 0, with_relocation(std::move(original),
                                           new_abi(subtarget_) ? MipsRelocation::GotOfst : MipsRelocation::Lo)};
    }

    R read_thread_pointer(R result) {
        const auto tp = hir_.function(function_.source).naked ? result : address_reg(3);
        const bool emulated = !feature(Feature::Mips32r2) && !feature(Feature::Mips64r2);
        word(emulated ? O::DataEmulatedRdhwr : O::DataRdhwr, {tp, 29});
        return tp;
    }

    Address tls(R result, machine::SymbolOperand symbol, const hir::Object& object, unsigned slot) {
        const auto at = address_reg(scratch_or(slot, 1));
        const bool initial = initial_exec(pic_, options_, object);
        const auto addend = symbol.addend;
        if (initial) {
            symbol.addend = 0;
            memory_word(wide_address() ? O::DataLd : O::DataLw, at,
                        {got_base(), 0, relocated(symbol, MipsRelocation::GotTpRel)});
        } else reference(word(O::DataLui, {at}), relocated(symbol, MipsRelocation::TpRelHi));
        const auto tp = read_thread_pointer(result);
        word(add_address(), {result, tp, at});
        return initial ? external_addend(result, addend) : Address{result, 0, relocated(symbol, MipsRelocation::TpRelLo)};
    }

    Address pcrel_base(R base, Reference ref) {
        reference(word(O::DataAuipc, {base}), with_relocation(ref, MipsRelocation::PcHi));
        // The low relocation is relative to its own word, 4 bytes later.
        std::visit([](auto& symbol) { symbol.addend += 4; }, ref);
        return {base, 0, with_relocation(std::move(ref), MipsRelocation::PcLo)};
    }

    void pcrel_global(O op, R base, machine::SymbolOperand symbol, const hir::Object& object) {
        const auto alignment = std::max<std::uint64_t>(object.minimum_alignment,
            hir::natural_alignment(hir_, object.type, subtarget_.target()).value_or(1));
        const auto aligned = [&](unsigned bytes) {
            return alignment >= bytes && symbol.addend % bytes == 0;
        };
        if (op == O::GlobalAddress) {
            if (wide_address() && aligned(65536)) {
                // ALUIPC clears the lower half of the result. Bias the
                // rounded high relocation to select the target's 64 KiB page.
                symbol.addend += 32767;
                reference(word(O::DataAluipc, {base}), relocated(symbol, MipsRelocation::PcHi));
            } else if (aligned(4)) {
                reference(word(O::DataAddiupc, {base}), symbol);
            } else {
                add(base, pcrel_base(base, symbol));
            }
            return;
        }
        const bool load = op >= O::GlobalLoadSigned && op <= O::GlobalLoadZeroWord;
        const auto data = load ? def() : use();
        const auto bits = data.mode.bits;
        if (op == O::GlobalLoadZeroWord) {
            if (aligned(4)) reference(word(O::DataLwupc, {data}), symbol);
            else memory_word(O::DataLwu, data, pcrel_base(base, symbol));
        } else if (load && !fp(data) && bits == 64 && aligned(8) && feature(Feature::Mips64r6)) {
            reference(word(O::DataLdpc, {data}), symbol);
        } else if (load && !fp(data) && bits == 32 && aligned(4)) {
            reference(word(O::DataLwpc, {data}), symbol);
        } else {
            access(data, bits, load, op == O::GlobalLoadSigned, pcrel_base(base, symbol));
        }
    }

    void global(O op) {
        const auto& expr = value_->operands.front();
        const auto* symbol = std::get_if<machine::SymbolOperand>(&expr);
        const bool address_only = op == O::GlobalAddress || op == O::LabelAddress;
        const bool load = op >= O::GlobalLoadSigned && op <= O::GlobalLoadZeroWord;
        const auto data = address_only || load ? def() : use();
        // A load into a general register stages the address in its result.
        const bool staged = !address_only && !(load && !fp(data));
        const auto result = address_only ? def() : address_reg(staged ? staging(0) : data.id);
        const auto* data_base = symbol ? object_data_base(hir_, options_, *symbol) : nullptr;
        const auto* object = symbol ? thread_local_object(hir_, *symbol) : nullptr;
        const bool low = data_base && data_base->base == "zero";
        Address address{result, 0, {}};
        // A based scalar uses the displacement directly. Address definitions
        // retain the model's data-base priority, including custom models.
        if (data_base && !low && (!object || address_only))
            address = {address_reg(gpr_id(data_base->base)->value), 0, relocated(*symbol, MipsRelocation::GpRel)};
        else if (object) address = tls(result, *symbol, *object, staged ? 1 : 0);
        else if (const auto* nearby = symbol ? pcrel_object(subtarget_, options_, hir_, *symbol) : nullptr) {
            pcrel_global(op, result, *symbol, *nearby);
            return;
        } else if (symbol ? got_symbol(pic_, hir_, *symbol) : pic_ == PicModel::Pic) {
            address = got(result, referenced_symbol(expr), !symbol || local_symbol(hir_, *symbol));
            // The entry load supplies the displacement from the GOT page.
            if (address_only && symbol && symbol->jump_table) return;
        } else {
            address = absolute(result, referenced_symbol(expr));
            // The access adds the low part where addresses combine, as in
            // naked code, outside the large model; a low part cannot always
            // reach both words of a pair.
            const bool combine = (options_.combine_addresses || hir_.function(function_.source).naked ||
                                  low_addresses(subtarget_, options_)) && !large_model();
            if (!address_only && (!combine || (fp(data) && data.mode.bits > 32 && split_fp_access(load)))) {
                add(result, address);
                address = {result, 0, {}};
            }
        }
        // A whole vector of the RSP reaches only what a data base keeps low.
        if (!address_only && feature(Feature::Rsp) && fp(data) && !low) {
            const auto base = address_reg(scratch_or(0, 1));
            add(base, address);
            address = {base, 0, {}};
        }

        if (address_only) add(result, address, true);
        else access(data, data.mode.bits, load, op == O::GlobalLoadSigned, address);
    }

    void indexed(O op) {
        const bool address_only = op == O::IndexedAddress;
        const auto dst = def(), base = use(), index = use(1);
        const bool staged = !address_only && fp(dst);
        const auto address = staged ? address_reg(staging(0)) : dst;
        const auto scale = static_cast<unsigned>(std::get<machine::ImmediateOperand>(value_->operands.back()).value);
        if (!scale) word(O::DataMove, {address, base});
        else if (scale == 1) word(add_address(), {address, base, index});
        else if (release6(subtarget_) && std::has_single_bit(scale) && scale <= 16 &&
                 (!wide_address() || feature(Feature::Mips64r6))) {
            word(wide_address() ? O::DataDlsa : O::DataLsa,
                 {address, index, base, std::countr_zero(scale)});
        }
        else {
            // A naked function's address never shares its base's register
            // (allocation_constraints) and takes the multiplier in a scratch.
            const bool naked = hir_.function(function_.source).naked;
            const auto scaled = naked || (address.id != base.id && base.id != index.id) ? address : address_reg(1);
            if (std::has_single_bit(scale))
                word(wide_address() ? O::DataDsll : O::DataSll, {scaled, index, std::countr_zero(scale)});
            else {
                const auto temp = address_reg(naked ? staging(staged ? 1 : 0) : 1);
                immediate(temp, scale);
                if (release6(subtarget_))
                    word(wide_address() ? O::DataDmulu : O::DataMulu, {scaled, index, temp});
                else {
                    word(wide_address() ? O::DataDmultu : O::DataMultu, {index, temp});
                    word(O::DataMflo, {scaled});
                }
            }
            word(add_address(), {address, base, scaled});
        }
        if (address_only) return;
        Address memory{address, 0, {}};
        if (value_->operands.size() == 4 && std::holds_alternative<machine::SymbolOperand>(value_->operands[2]))
            memory.reference = relocated(std::get<machine::SymbolOperand>(value_->operands[2]), MipsRelocation::Lo);
        access(dst, dst.mode.bits, true, op == O::IndexedLoadSigned, memory);
    }

    void pointer(O op) {
        Address address{use(), 0, {}};
        if (value_->operands.size() > 1) {
            const auto& field = value_->operands.back();
            if (const auto* imm = std::get_if<machine::ImmediateOperand>(&field))
                address.offset = static_cast<std::int64_t>(imm->value);
            else if (const auto* sym = std::get_if<machine::SymbolOperand>(&field)) {
                const auto table = sym->jump_table;
                const bool based = table && *table < function_.jump_tables.size() && pic_ != PicModel::Pic &&
                    !large_model() && jump_table_data_base(options_, function_.jump_tables[*table].entries.size() * 4U);
                auto relocation = based ? MipsRelocation::GpRel : MipsRelocation::Lo;
                if (table && pic_ == PicModel::Pic && new_abi(subtarget_))
                    relocation = MipsRelocation::GotOfst;
                address.reference = sym->relocation.value ? *sym : relocated(*sym, relocation);
            }
        }
        if (op == O::PointerOffset) {
            if (address.offset < -32768 || address.offset > 32767)
                diagnostics_.error(value_->location, "MIPS pointer offset exceeds signed 16-bit range");
            else add(def(), address, true);
            return;
        }
        const bool store = op == O::PointerStore || op == O::FpointerStore;
        const auto data = store ? use(1) : def();
        access(data, data.mode.bits, !store, op == O::PointerLoadSigned, address);
    }

    void patch() {
        if (!value_->patch || value_->patch->field_bits > 64) {
            diagnostics_.error(value_->location, "MIPS patch field must be a scalar no wider than 64 bits");
            return;
        }
        const bool pair = result_definitions(*value_) == 2;
        const auto base = address_reg(pair ? scratch_or(0, 1) : staging(0));
        machine::SymbolOperand field;
        field.name = ".Lcross.patch.value." + std::to_string(value_->patch->identity) + ".end";
        field.addend = -static_cast<std::int64_t>(std::max(1U, (value_->patch->field_bits + 7U) / 8U));
        if (pic_ == PicModel::Pic) add(base, got(base, field, true));
        else materialize_absolute(base, field);
        if (pair) {
            const bool little = subtarget_.target().data_layout.byte_order == ByteOrder::Little;
            for (unsigned i = 0; i < 2; ++i)
                access(def(i), 32, true, false, {base, (i == little) ? 4 : 0, {}});
        } else {
            const auto loaded = reg(staging(1), def().mode);
            access(loaded, loaded.mode.bits, true, false, {base, 0, {}});
            copy(def(), loaded);
        }
    }

    void constant() {
        const auto& imm = std::get<machine::ImmediateOperand>(value_->operands.front());
        // The literal's address is staged in the result.
        const auto dst = def(), temp = address_reg(dst.id);
        if (!prefer_integer_literal(options_, hir_.address_bits, imm)) {
            immediate(dst, imm.value);
            return;
        }
        const machine::LiteralPoolOperand pool{imm, relocation_id(MipsRelocation::Lo)};
        if (options_.code_model == CodeModel::Tiny && feature(Feature::Mips64r6) &&
            !literal_data_base(options_)) {
            reference(word(O::DataLdpc, {dst}), with_relocation(pool, MipsRelocation::Unspecified));
            return;
        }
        Address address{temp, 0, pool};
        if (const auto* base = literal_data_base(options_)) {
            address.base = address_reg(gpr_id(base->base)->value);
            address.reference = with_relocation(pool, MipsRelocation::GpRel);
        } else if (pic_ == PicModel::Pic) {
            address = got(temp, pool, true);
        } else {
            reference(word(O::DataLui, {temp}), with_relocation(pool, MipsRelocation::Hi));
        }
        memory_word(O::DataLd, dst, address);
    }

    void relocation_word(O op) {
        const auto& operand = value_->operands.front();
        const auto* imm = std::get_if<machine::ImmediateOperand>(&operand);
        const Reference expr = imm ? Reference{machine::LiteralPoolOperand{*imm, {}, 0, machine::LiteralPoolKind::Floating}}
                                   : Reference{referenced_symbol(operand)};
        const auto dst = def();
        if (op == O::LuiHi || op == O::GlobalHigh || op == O::LuiHighest) {
            reference(word(O::DataLui, {dst}), with_relocation(expr, op == O::LuiHighest ? MipsRelocation::Highest : MipsRelocation::Hi));
        } else if (op == O::LoadGot || op == O::LoadGotPage || op == O::LoadGotDisp || op == O::LoadGotTpRel) {
            const auto reloc = op == O::LoadGot ? MipsRelocation::Got :
                op == O::LoadGotPage ? MipsRelocation::GotPage :
                op == O::LoadGotTpRel ? MipsRelocation::GotTpRel : MipsRelocation::GotDisp;
            memory_word(wide_address() ? O::DataLd : O::DataLw, dst,
                        {got_base(), 0, with_relocation(expr, reloc)});
        } else {
            const auto reloc = op == O::AddLo ? MipsRelocation::Lo : op == O::AddHi ? MipsRelocation::Hi :
                op == O::AddHigher ? MipsRelocation::Higher : MipsRelocation::GotOfst;
            reference(word(op == O::AddLo ? add_offset() : O::DataDaddiu, {dst, use()}), with_relocation(expr, reloc));
        }
    }

    void frame_access(O op) {
        const bool local = op == O::StackAddress || op == O::LoadSigned || op == O::LoadUnsigned ||
                           op == O::Fload || op == O::Store || op == O::Fstore;
        const auto* slot = local ? &std::get<machine::StackSlotOperand>(value_->operands.front()) : nullptr;
        const auto& args = value_->operands;
        const auto [base, offset] = slot ? frame_address_(*value_, *slot) :
            FrameAddress{std::get<machine::RegisterOperand>(args[args.size() - 2]).value,
                         static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(args.back()).value)};
        if (op == O::StackAddress || op == O::IncomingAddress) {
            add_frame_offset(def(), base, offset);
            return;
        }
        const bool store = op == O::Store || op == O::Fstore || op == O::IncomingStore || op == O::OutgoingStore;
        const auto data = store ? use() : def();
        unsigned bits = data.mode.bits;
        bool sign = op == O::LoadSigned;
        if (local) {
            if (!fp(data)) bits = slot->mode.bits;
        } else {
            const auto& imm = std::get<machine::ImmediateOperand>(store ? args[args.size() - 3] : args.front());
            bits = fp(data) && !store ? data.mode.bits : imm.mode.bits;
            sign = imm.is_signed;
        }
        frame_memory(data, bits, !store, sign, base, offset);
    }

    void zero_float(R dst) {
        if (!wide(dst) || feature(Feature::Mips3)) {
            word(wide(dst) ? O::DataDmtc1 : O::DataMtc1, {zero(), dst});
            return;
        }
        const auto low = reg(dst.id);
        word(O::DataMtc1, {zero(), low});
        if (fpr_words_through_memory(subtarget_)) word(O::DataCvtDW, {dst, low});
        else if (feature(Feature::Mips32r2)) word(O::DataMthc1, {zero(), dst}).uses.push_back(low);
        else word(O::DataMtc1, {zero(), reg(dst.id + 1)});
    }

    void condition(O op) {
        auto left = use();
        const auto pred = decode_opcode(value_->condition_predicate);
        const bool d = wide(left), r6 = release6(subtarget_);
        const auto scratch = expansion_scratch(function_, *value_, machine::VirtualRegisterClass::Floating, 0);
        auto right = reg(scratch ? scratch->value : fpr_physical_base + 2, left.mode);
        if (op == O::FloatCondition && pred == O::Fiszero) zero_float(right);
        else right = use(1);
        if (pred == O::FcmpGt || pred == O::FcmpGe) std::swap(left, right);
        O selected;
        if (op == O::UnorderedCondition)
            selected = r6 ? (d ? O::DataCmpUnD : O::DataCmpUnS) : (d ? O::DataCUnD : O::DataCUnS);
        else if (op == O::OrderedLessCondition)
            selected = r6 ? (d ? O::DataCmpLtD : O::DataCmpLtS) : (d ? O::DataCOltD : O::DataCOltS);
        else if (pred == O::FcmpGt || pred == O::FcmpLt)
            selected = r6 ? (d ? O::DataCmpSltD : O::DataCmpSltS) : (d ? O::DataCLtD : O::DataCLtS);
        else if (pred == O::FcmpGe || pred == O::FcmpLe)
            selected = r6 ? (d ? O::DataCmpSleD : O::DataCmpSleS) : (d ? O::DataCLeD : O::DataCLeS);
        else selected = r6 ? (d ? O::DataCmpEqD : O::DataCmpEqS) : (d ? O::DataCEqD : O::DataCEqS);
        word(selected, {def(), left, right}).may_trap = value_->may_trap;
    }

    void cast(O op) {
        const auto src = use(), dst = def();
        if (op == O::Sext || op == O::Zext || op == O::Trunc) {
            normalize(dst, src, op == O::Trunc ? dst.mode.bits : src.mode.bits,
                      op == O::Sext || (op == O::Trunc && dst.mode.bits == 32));
        } else if (op == O::Freinterpret && value_->input_projection && fp(src) && wide(src) && !wide(dst)) {
            if (fpr_words_through_memory(subtarget_))
                diagnostics_.error(value_->location, "FPXX projection needs a selected transfer cell");
            else if (!value_->input_projection->bit_offset) word(O::DataMfc1, {dst, src});
            else if (feature(Feature::Mips32r2)) word(O::DataMfhc1, {dst, src});
            else word(O::DataMfc1, {dst, reg(src.id + 1)});
        } else if (op == O::Reinterpret || op == O::Freinterpret) {
            if (value_->uses.size() == 2 && fp(dst))
                diagnostics_.error(value_->location, "MIPS floating register pair needs selected word moves");
            else copy(dst, src);
        } else if (op == O::Fextend || op == O::Ftruncate) {
            word(op == O::Fextend ? O::DataCvtDS : O::DataCvtSD, {dst, src});
        } else if (op == O::Sitofp || op == O::Uitofp) {
            if (!fp(src)) {
                auto input = src;
                if (src.mode.bits < 32) {
                    input = reg(staging(0));
                    normalize(input, src, src.mode.bits, op == O::Sitofp);
                }
                word(wide(src) ? O::DataDmtc1 : O::DataMtc1, {input, dst});
            }
            word(wide(dst) ? (wide(src) ? O::DataCvtDL : O::DataCvtDW)
                           : (wide(src) ? O::DataCvtSL : O::DataCvtSW), {dst, fp(src) ? src : dst});
        } else diagnostics_.error(value_->location, "MIPS float-to-integer conversion was not split");
    }

    void sign_bits(O op) {
        const auto src = use(), dst = def();
        const bool d = wide(src) && feature(Feature::Mips3);
        const bool pair = wide(src) && !d;
        const bool high_move = feature(Feature::Mips32r2);
        const bool memory = pair && !high_move && feature(Feature::Mips2);
        machine::StackSlotOperand carrier, high;
        if (memory) {
            if (hir_.function(function_.source).naked) {
                diagnostics_.error(value_->location,
                    "MIPS double sign operation requires a frame on the selected naked target");
                return;
            }
            const auto found = std::ranges::find(function_.stack_slots, "$aggregate.carrier", &machine::StackSlot::name);
            if (found == function_.stack_slots.end()) {
                diagnostics_.error(value_->location, "MIPS aggregate ABI transport has no carrier cell");
                return;
            }
            carrier = {found->id, 0, machine::i64};
            high = {found->id, subtarget_.target().data_layout.byte_order == ByteOrder::Big ? 0 : 4, machine::i32};
        }
        const auto access_slot = [&](R data, const machine::StackSlotOperand& slot, bool load) {
            const auto [base, offset] = frame_address_(*value_, slot);
            frame_memory(data, slot.mode.bits, load, false, base, offset);
        };
        const auto t0 = reg(staging(0), d ? machine::i64 : machine::i32), t1 = reg(staging(1), t0.mode);
        const auto read = [&](R out, R in) {
            if (memory) {
                access_slot(in, carrier, false);
                access_slot(out, high, true);
            } else if (pair && high_move) word(O::DataMfhc1, {out, in});
            else word(d ? O::DataDmfc1 : O::DataMfc1, {out, pair ? reg(in.id + 1) : in});
        };
        if (op == O::Fcopysign) read(t1, use(1));
        read(t0, src);
        if (op == O::FnegSign) {
            word(O::DataLui, {t1, 32768});
            if (d) word(O::DataDsll32, {t1,t1,0});
            word(O::DataXor, {t0,t0,t1});
        } else {
            word(d ? O::DataDsll : O::DataSll, {t0,t0,1});
            word(d ? O::DataDsrl : O::DataSrl, {t0,t0,1});
        }
        if (op == O::Fcopysign) {
            word(d ? O::DataDsrl32 : O::DataSrl, {t1,t1,31});
            word(d ? O::DataDsll32 : O::DataSll, {t1,t1,31});
            word(O::DataOr, {t0,t0,t1});
        }
        if (memory) {
            access_slot(t0, high, false);
            access_slot(dst, carrier, true);
        } else if (pair) {
            copy(dst, src);
            word(high_move ? O::DataMthc1 : O::DataMtc1, {t0, high_move ? dst : reg(dst.id+1)});
        } else word(d ? O::DataDmtc1 : O::DataMtc1, {t0, dst});
    }

    const machine::Function& function_;
    const Subtarget& subtarget_;
    Diagnostics& diagnostics_;
    const hir::Module& hir_;
    const CompilerOptions& options_;
    PicModel pic_;
    machine::PhysicalRegisterId got_base_;
    ResolveFrame frame_address_;
    BlockLabel block_label_;
    const I* value_{};
    Words* words_{};
};

} // namespace

static bool rsp_low_before(const Subtarget& cpu, const machine::Instruction& op, bool live) {
    if (decode_opcode(op.opcode) != Opcode::Machine) return live;
    const auto& form = cpu.target().instructions.at(
        std::get<machine::ImmediateOperand>(op.operands.front()).value);
    if (std::ranges::find(form.implicit_reads, "acc-lo") != form.implicit_reads.end()) return true;
    return live && std::ranges::find(form.implicit_writes, "acc-lo") == form.implicit_writes.end();
}

// Compute liveness after allocation so that phi moves and split ranges
// inserted by the allocator cannot corrupt a running sum.
static std::vector<bool> rsp_accumulator_live_out(const machine::Function& function,
                                                 const Subtarget& cpu) {
    std::vector<bool> in(function.blocks.size()), out(in);
    bool changed;
    do {
        changed = false;
        for (const auto& block : std::views::reverse(function.blocks)) {
            bool live = std::ranges::any_of(block.successors, [&](auto id) { return in[id.value]; });
            out[block.id.value] = live;
            for (const auto& op : std::views::reverse(block.instructions))
                live = rsp_low_before(cpu, op, live);
            changed |= live != in[block.id.value];
            in[block.id.value] = live;
        }
    } while (changed);
    return out;
}

void FunctionPlanner::select_data_words(const machine::Function& function,
                                        const BlockTransfers& layout) {
    const auto frame_address = [&](const machine::Instruction& value, const machine::StackSlotOperand& slot)
        -> DataWordSelector::FrameAddress {
        const auto base = machine::Register::physical_register(*gpr_id(frame_base()),
            {static_cast<std::uint16_t>(hir_.address_bits)});
        return {base, std::int64_t{slot_offset(function, slot.slot, value.location)} + slot.offset};
    };
    const auto label = [&](machine::BlockId block) { return block_label(function, block); };
    DataWordSelector selector(function, subtarget_, hir_, options_, plan_.got_base, frame_address, label, diagnostics_);
    const bool rsp = subtarget_.has_feature(Feature::Rsp);
    const auto live_out = rsp ? rsp_accumulator_live_out(function, subtarget_) : std::vector<bool>{};
    const bool active = plan_.frame_active;
    std::vector<machine::Instruction> words;
    const auto select = [&](const machine::Instruction& insn) {
        if (plan_.data.contains(&insn)) return;
        words.clear();
        if (selector.select(insn, words)) plan_.data.emplace(&insn, std::move(words));
    };
    const auto visit = [&](const machine::Instruction& insn) {
        select(insn);
        if (insn.delay_slot) select(*insn.delay_slot);
    };
    const auto visit_exit = [&](const std::optional<FrameExit>& exit) {
        if (!exit) return;
        for (const auto& restore : exit->restores) visit(restore);
        visit(exit->transfer);
    };
    if (function.frame.program) {
        for (const auto& word : function.frame.program->before_prologue) visit(word);
        for (const auto& word : function.frame.program->prologue) visit(word);
        for (const auto& word : function.frame.program->after_prologue) visit(word);
        for (const auto& word : function.frame.program->epilogue) visit(word);
    }
    for (const auto& exit : layout.shared_epilogues) visit_exit(exit);
    for (const auto id : layout.emitted_blocks) {
        const auto& block = function.blocks[id.value];
        plan_.frame_active = plan_.framed[id.value];
        const auto& plan = layout.block(id);
        std::vector<bool> live;
        if (rsp) {
            live.resize(block.instructions.size() + 1);
            live.back() = live_out[id.value];
            for (auto i = block.instructions.size(); i-- != 0;)
                live[i] = rsp_low_before(subtarget_, block.instructions[i], live[i + 1]);
        }
        for (std::size_t i = 0; i < block.instructions.size(); ++i) {
            selector.keep_accumulator = rsp && live[i];
            if (!plan.programs.contains(i) || block.instructions[i].opcode == Opcode::Patch)
                visit(block.instructions[i]);
        }
        selector.keep_accumulator = rsp && live.back();
        visit_exit(plan.epilogue);
        for (const auto& insn : plan.before_exit) visit(insn);
        if (plan.condition_branch) visit(*plan.condition_branch);
        if (plan.phi_slot) visit(*plan.phi_slot);
        if (plan.edge_jump) visit(plan.edge_jump->transfer);
        if (plan.edge_result) visit(*plan.edge_result);
        for (const auto& [index, program] : plan.programs) {
            selector.keep_accumulator = rsp && live[index];
            for (const auto& insn : program.selected) visit(insn);
        }
        for (const auto& [index, call] : plan.calls)
            for (const auto& insn : call) visit(insn);
        for (const auto& [index, condition] : plan.conditions) {
            visit(condition.compare);
            if (condition.before) visit(*condition.before);
            if (condition.branch) visit(*condition.branch);
            if (condition.after) visit(*condition.after);
        }
    }
    for (const auto& [edge, program] : layout.phi_edges)
        if (program.transfer) visit(*program.transfer);
    plan_.frame_active = active;
}

// For -fcheck-machine-writes: the words that replace an operation may only
// write registers that hold no other value past it.
void FunctionPlanner::audit_expansions(const machine::Function& function, const BlockTransfers& layout) const {
    if (!resolved_bool(options_, "f.check-machine-writes")) return;
    const auto live = native::unit_liveness(function, PhysicalSet{}.size(), phi_instruction, true);
    const auto unit = [&](machine::Register reg) -> std::optional<std::size_t> {
        if (reg.kind == machine::RegisterKind::Physical) return reg.id;
        const auto storage = machine::storage_register(function, reg.id);
        return storage ? std::optional<std::size_t>{storage->value} : std::nullopt;
    };
    // HI and LO have tokens of their own.
    const auto written = [&](machine::Register reg) {
        const auto id = unit(reg);
        return id && *id < PhysicalSet{}.size() ? physical_registers(function, reg) : PhysicalSet{};
    };
    // Without allocation only undefined values name a register, which
    // nothing keeps for them.
    PhysicalSet undefined;
    if (!options_.register_allocation && !hir_.function(function.source).naked)
        for (std::uint32_t id = 0; id < function.virtual_registers.size(); ++id)
            undefined |= written(machine::Register::virtual_register({id}, function.virtual_registers[id]));
    for (const auto id : layout.emitted_blocks) {
        const auto& block = function.blocks[id.value];
        const auto& plan = layout.block(id);
        std::vector<PhysicalSet> after(block.instructions.size());
        native::walk_liveness(block, live.blocks[live.index(id)], unit, phi_instruction,
            [&](std::size_t index, const native::LiveSet&, const native::LiveSet& set) {
                set.each([&](std::size_t reg) { if (reg < after[index].size()) after[index].set(reg); });
                after[index].reset(0).reset(29);
            });
        for (std::size_t index = 0; index < after.size(); ++index) {
            const auto& value = block.instructions[index];
            if (plan.moved.contains(index)) continue;
            const auto program = plan.programs.find(index);
            // One diamond can form several selects.
            const auto count = program == plan.programs.end() ? 1 : program->second.consumed;
            auto held = after[index + count - 1] & ~undefined;
            for (auto i = index; i < index + count; ++i)
                for (const auto def : block.instructions[i].defs) held &= ~written(def);
            const auto check = [&](const machine::Instruction& word) {
                for (const auto* list : {&word.defs, &word.clobbers}) for (const auto reg : *list) {
                    const auto lost = written(reg) & held;
                    if (lost.none()) continue;
                    const auto first = static_cast<std::uint32_t>(lost._Find_first());
                    diagnostics_.error(value.location, "expansion of '" + std::string(opcode_name(value.opcode)) +
                        "' overwrites the live register " + (first == fcc0.value ? std::string("fcc0") :
                            std::string(first < fpr_physical_base ? gpr_name({first}) : fpr_name({first}))));
                }
            };
            if (program != plan.programs.end()) {
                for (const auto& step : program->second.selected) {
                    check(step);
                    if (step.delay_slot) check(*step.delay_slot);
                }
            } else if (const auto data = plan_.data.find(&value); data != plan_.data.end()) {
                std::ranges::for_each(data->second, check);
            }
            index += count - 1;
        }
    }
}

bool FunctionPlanner::issue_data_words(const machine::Function& function, const machine::Instruction& value) {
    const auto found = plan_.data.find(&value);
    if (found == plan_.data.end()) return false;
    for (const auto& word : found->second) {
        const auto op = decode_opcode(word.opcode);
        const auto form = data_form(op);
        const bool raw = form == DataForm::EncodedResult || form == DataForm::EncodedInPlace ||
            (form == DataForm::HiloAccumulate && subtarget_.has_feature(Feature::Allegrex));
        const auto mnemonic = opcode_name(op).substr(std::string_view("mips.insn.").size());
        const bool memory_access = word.may_load || word.may_store;
        const auto* symbol = word.operands.empty() ? nullptr :
            std::get_if<machine::SymbolOperand>(&word.operands.back());
        const auto* pool = word.operands.empty() ? nullptr :
            std::get_if<machine::LiteralPoolOperand>(&word.operands.back());
        const auto fields = word.operands.size() - (symbol || pool || raw ? 1U : 0U);
        const auto reg_text = [&](machine::Register reg) {
            if (reg.id == fcc0.value) return std::string("$fcc0");
            if (subtarget_.has_feature(Feature::Rsp) && reg.id >= fpr_physical_base)
                return reg_name(rsp_names[reg.id - fpr_physical_base]);
            return reg_name(reg.id < fpr_physical_base ? gpr_name({reg.id}) : fpr_name({reg.id}));
        };
        const auto register_at = [&](std::size_t i) {
            return reg_text(std::get<machine::RegisterOperand>(word.operands[i]).value);
        };
        const auto immediate_at = [&](std::size_t i) {
            return static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(word.operands[i]).value);
        };
        std::string field;
        if (symbol || pool) {
            const auto relocation = symbol ? symbol->relocation : pool->relocation;
            if (symbol) {
                field = symbol_expression(*symbol);
            } else {
                field = pool->kind == machine::LiteralPoolKind::Vector ? vector_literal(function, pool->value).label
                      : pool->kind == machine::LiteralPoolKind::Floating ? float_literal(function, pool->value).label
                                       : integer_literal(function, pool->value).label;
                if (pool->addend)
                    field += (pool->addend > 0 ? "+" : "") + std::to_string(pool->addend);
            }
            if (relocation.value) {
                field = "%" + std::string(mips_relocation_name(relocation)) + "(" + field + ")";
            } else if (pool && form != DataForm::PcLoad) {
                field = std::to_string(pool->addend);
            }
            switch (static_cast<MipsRelocation>(relocation.value)) {
                case MipsRelocation::Got: case MipsRelocation::GotPage:
                case MipsRelocation::GotDisp: case MipsRelocation::GotTpRel:
                    plan_.gp_used = true;
                    break;
                default: break;
            }
        }
        if (memory_access && form != DataForm::PcLoad) {
            if (!symbol && !pool) field = std::to_string(immediate_at(2));
            instruction(word, mnemonic, register_at(0) +
                        (subtarget_.has_feature(Feature::Rsp) && (op == Opcode::DataLqv || op == Opcode::DataLrv ||
                         op == Opcode::DataSqv || op == Opcode::DataSrv) ? ",0," : ",") + field + "(" + register_at(1) + ")",
                        op == Opcode::DataLwc1Pair);
            continue;
        }
        std::string text;
        for (const auto& operand : std::span(word.operands).first(fields).subspan(form == DataForm::Fcc ? 1 : 0)) {
            if (!text.empty()) text += ',';
            if (const auto* r = std::get_if<machine::RegisterOperand>(&operand)) {
                text += reg_text(r->value);
            } else {
                const auto& imm = std::get<machine::ImmediateOperand>(operand);
                if (op == Opcode::DataRdhwr || op == Opcode::DataEmulatedRdhwr) text += '$';
                text += imm.is_signed ? std::to_string(static_cast<std::int64_t>(imm.value)) : std::to_string(imm.value);
            }
        }
        if (op == Opcode::DataVor || op == Opcode::DataVxor || op == Opcode::DataVnxor) text += ",0";
        if (symbol || pool) text += "," + field;
        if (op == Opcode::DataRdhwr || op == Opcode::DataEmulatedRdhwr) {
            const bool lacked = unavailable_.erase("rdhwr") != 0;
            if (op == Opcode::DataEmulatedRdhwr) plan_.directives << ".set push\n.set mips32r2\n";
            instruction(word, mnemonic, text);
            if (op == Opcode::DataEmulatedRdhwr) plan_.directives << ".set pop\n";
            if (lacked) unavailable_.insert("rdhwr");
        } else {
            const auto encoding = raw ? std::optional{static_cast<std::uint32_t>(immediate_at(fields))} : std::nullopt;
            instruction(word, mnemonic, text, false, encoding);
        }
    }
    return true;
}

} // namespace cross::mips::detail
