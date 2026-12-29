// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/x86_64/x87_stack.hpp"

#include "backend/native/machine_liveness.hpp"
#include "backend/native/variable_locations.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/manual_endpoint.hpp"

#include <algorithm>
#include <cassert>
#include <limits>
#include <ranges>
#include <unordered_map>

namespace cross::x86_64 {
namespace {
using Op = Opcode;
using Inst = machine::Instruction;
using Kind = machine::InstructionKind;
using Reg = machine::Register;
using Form = machine::TargetOpcodeId;
using Code = std::vector<Inst>;
using Set = native::LiveSet;
using Name = std::size_t;
constexpr Name none = std::numeric_limits<Name>::max();

Reg st(unsigned position) {
    static const auto base = find_register_view("st0")->storage_id;
    return Reg::physical_register({base + position}, {80});
}

bool stack_register(Reg r) {
    return r.kind == machine::RegisterKind::Physical && r.id - st(0).id < 8;
}

unsigned stack_width(const std::vector<Reg>& regs) {
    unsigned n = 0;
    for (const auto r : regs)
        if (stack_register(r)) n = std::max(n, r.id - st(0).id + 1);
    return n;
}

bool push(Form op) {
    return op == Op::X87SlotLoad || op == Op::SimdFldt || op == Op::ScalarIndexedFldt ||
           op == Op::SimdFldl || op == Op::SimdFlds || op == Op::SimdFildq ||
           op == Op::SimdFildl ||
           op == Op::SimdFldz || op == Op::SimdFld1 || op == Op::SimdFld;
}

bool store(Form op) {
    return op == Op::X87SlotStore || op == Op::SimdFstpt || op == Op::ScalarIndexedFstpt ||
           op == Op::SimdFstpl || op == Op::SimdFstps;
}

bool binary(Form op) {
    return op == Op::X87Add || op == Op::X87Sub || op == Op::X87Mul || op == Op::X87Div;
}

bool compare_pop(Form op) {
    return op == Op::SimdFcomip || op == Op::SimdFucomip;
}

bool pop(Form op) {
    return store(op) || binary(op) || compare_pop(op) || op == Op::SimdFstp ||
           op == Op::SimdFaddp || op == Op::SimdFmulp || op == Op::SimdFsubp ||
           op == Op::SimdFsubrp || op == Op::SimdFdivp || op == Op::SimdFdivrp;
}

bool has_stack(const machine::Function& fn) {
    return std::ranges::any_of(fn.virtual_registers, [](auto mode) { return mode.bits == 80; });
}

} // namespace

// Use a smaller pool entry only for an exactly representable normal.
// Loading even an exact subnormal could set the denormal operand flag.
machine::ImmediateOperand x87_literal(machine::ImmediateOperand data) {
    const auto exp = static_cast<int>(data.high & 0x7fff) - 16383;
    const auto sign = (data.high >> 15) & 1;
    if (data.value >> 63) {
        const auto fraction = data.value & 0x7fffffffffffffffULL;
        if (exp >= -126 && exp <= 127 && !(fraction << 24))
            return {(sign << 31) | (static_cast<std::uint64_t>(exp + 127) << 23) |
                    (fraction >> 40), 0, machine::i32};
        if (exp >= -1022 && exp <= 1023 && !(fraction << 53))
            return {(sign << 63) | (static_cast<std::uint64_t>(exp + 1023) << 52) |
                    (fraction >> 11), 0, machine::i64};
    }
    data.mode = machine::i128;
    return data;
}

// At this point PHI copies have been scheduled but are still grouped by
// edge. A call consumes exactly its inputs and replaces them by its outputs.
bool verify_x87_stack(const machine::Function& fn, unsigned inputs, Diagnostics& diagnostics) {
    const auto uses_stack = [](const Inst& op) {
        return stack_width(op.uses) || stack_width(op.defs) || push(op.opcode) || pop(op.opcode);
    };
    if (!inputs && !has_stack(fn) && std::ranges::none_of(fn.blocks, [&](const auto& b) {
            if (std::ranges::any_of(b.instructions, uses_stack)) return true;
            return std::ranges::any_of(b.edge_programs, [&](const auto& edge) {
                return std::ranges::any_of(edge.instructions, uses_stack);
            });
        })) return true;
    std::vector<const machine::Block*> blocks;
    for (const auto& b : fn.blocks) {
        if (blocks.size() <= b.id.value) blocks.resize(b.id.value + 1);
        blocks[b.id.value] = &b;
    }
    std::vector<unsigned> entry(blocks.size(), 9);
    std::vector<machine::BlockId> pending;
    const auto join = [&](machine::BlockId id, unsigned depth) {
        if (entry[id.value] == 9) {
            entry[id.value] = depth;
            pending.push_back(id);
        }
        return entry[id.value] == depth;
    };
    join(fn.entry, inputs);
    const auto fail = [&](const auto& site, unsigned depth, std::string what) {
        diagnostics.error(site.location, "x86-64 Machine IR x87 depth " + std::to_string(depth) +
                          " in '" + fn.symbol + "': " + what);
        return false;
    };
    const auto check = [&](const Code& code, unsigned& depth) {
        std::unordered_map<std::uint64_t, unsigned> labels;
        for (const auto& op : code) {
            const auto form = op.opcode;
            const auto reads = stack_width(op.uses);
            if (depth > 8) return fail(op, depth, "overflow");
            if (op.kind == Kind::Call || op.kind == Kind::Return) {
                if (reads != depth) return fail(op, depth, "expected " + std::to_string(reads) + " at ABI boundary");
                depth = stack_width(op.defs);
                if (depth > 8) return fail(op, depth, "overflow at ABI boundary");
                continue;
            }
            if (form == Op::LateJump || form == Op::LateLabel) {
                const auto id = std::get<machine::ImmediateOperand>(op.operands.front()).value;
                if (labels.try_emplace(id, depth).first->second != depth)
                    return fail(op, depth, "inconsistent local branch");
            }
            for (const auto& operand : op.operands) {
                const auto* r = std::get_if<machine::RegisterOperand>(&operand);
                if (r && stack_register(r->value) && r->value.id - st(0).id >= depth &&
                    form != Op::X87SlotLoad && form != Op::ScalarIndexedFldt)
                    return fail(op, depth, "invalid stack operand in " + std::string(opcode_name(form)));
            }
            if (reads > depth || (pop(form) && !depth) ||
                (binary(form) && depth < 2))
                return fail(op, depth, "underflow in " + std::string(opcode_name(form)));
            if (pop(form)) --depth;
            if (push(form) && ++depth > 8) return fail(op, depth, "overflow");
            if (stack_width(op.defs) > depth)
                return fail(op, depth, "invalid output in " + std::string(opcode_name(form)));
        }
        return true;
    };
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        const auto& block = *blocks[id.value];
        unsigned depth = entry[id.value];
        if (!check(block.instructions, depth)) return false;
        for (const auto& edge : block.edge_programs)
            if (!edge.target && !check(edge.instructions, depth)) return false;
        if (block.successors.empty() && depth) return fail(block, depth, "nonempty exit");
        for (const auto successor : block.successors) {
            auto out = depth;
            for (const auto& edge : block.edge_programs)
                if (edge.target == successor && !check(edge.instructions, out)) return false;
            if (!join(successor, out)) return fail(block, out, "inconsistent successor");
        }
    }
    return true;
}

namespace {

// The ordered bank is independent of GPR and vector allocation. Each
// extended virtual still has a distinct home. Its home names it even
// after selection of addressed operands and parallel edge copies.
enum class Action { Capture, Transfer, Unary, Binary, Compare, Return, Barrier };
struct Step {
    std::size_t index;
    unsigned length;
    Action action;
    Name left{none}, right{none}, result{none};
    bool keep_left{}, keep_right{}, keep_result{};
};

struct Region {
    Code* code{};
    std::vector<Step> steps;
    Set in, out;
};

using Stack = std::vector<Name>;

struct BlockPlan {
    Stack entry;
    Region body;
    std::vector<Region> edges;
};

struct Value {
    bool eligible{};
    unsigned reads{};
};

Name home(const Inst& op) {
    const auto form = op.opcode;
    if (form != Op::X87SlotLoad && form != Op::X87SlotStore &&
        form != Op::SimdFldt && form != Op::SimdFstpt) return none;
    const auto& operand = store(form) ? op.operands.back() : op.operands.front();
    const auto* cell = std::get_if<machine::StackSlotOperand>(&operand);
    return cell && !cell->offset ? cell->slot.value : none;
}

// Recognize complete operations, never fragments of control-word
// changes, denormal fixups, or multiple-word conversions.
Step operation(const Code& code, std::size_t i) {
    const auto form = [&](std::size_t offset) {
        return i + offset < code.size() ? code[i + offset].opcode : Form{};
    };
    const auto a = home(code[i]);
    if (store(form(1))) return {i, 2, Action::Transfer, a, none, home(code[i + 1])};
    if ((form(1) == Op::X87Neg || form(1) == Op::SimdFabs || form(1) == Op::SimdFsqrt) &&
        store(form(2))) return {i, 3, Action::Unary, a, none, home(code[i + 2])};
    if (push(form(1))) {
        const auto b = home(code[i + 1]);
        if (binary(form(2)) && store(form(3)))
            return {i, 4, Action::Binary, a, b, home(code[i + 3])};
        if (compare_pop(form(2)) && form(3) == Op::SimdFstp)
            return {i, 4, Action::Compare, a, b};
    }
    if (a != none && code[i].opcode == Op::SimdFldt && code.back().kind == Kind::Return &&
        stack_width(code.back().uses) == 1 &&
        std::ranges::all_of(std::span(code).subspan(i + 1, code.size() - i - 2), [](const Inst& op) {
            return op.opcode == Op::LayoutFrameExit || op.opcode == Op::LayoutReturn ||
                   op.opcode == Op::LayoutVzeroupper;
        })) return {i, 1, Action::Return, a};
    return {i, 1, Action::Barrier};
}

using Homes = std::vector<std::optional<machine::StackSlotId>>;

Region describe(Code& code, std::vector<Value>& values, const Homes& homes) {
    Region region;
    region.code = &code;
    for (std::size_t i = 0; i < code.size();) {
        const auto& op = code[i];
        // A single ABI result already occupies ST(0). There cannot
        // be any other resident value across the call.
        if (i && code[i - 1].kind == Kind::Call && stack_width(code[i - 1].defs) == 1 &&
            op.opcode == Op::SimdFstpt && home(op) != none) {
            region.steps.push_back({i, 1, Action::Capture, none, none, home(op)});
            ++i;
            continue;
        }
        if (push(op.opcode)) {
            const auto step = operation(code, i);
            if (step.action != Action::Barrier) {
                const auto staging = op.opcode == Op::SimdFildl || op.opcode == Op::SimdFildq;
                for (const auto& part : std::span(code).subspan(i, step.length))
                    for (const auto& operand : part.operands)
                        if (const auto* cell = std::get_if<machine::StackSlotOperand>(&operand);
                            cell && home(part) != cell->slot.value &&
                            !(staging && step.result == cell->slot.value))
                            values[cell->slot.value].eligible = false;
                region.steps.push_back(step);
                for (auto v : {step.left, step.right})
                    if (v != none) ++values[v].reads;
                i += step.length;
                continue;
            }
        }
        // A single signed integer conversion can stage its source
        // in the result slot. Keep the scratch store and promote the
        // result of FILD independently of the staging location.
        if ((op.opcode == Op::SimdMovl || op.opcode == Op::SimdMovq) &&
            i + 2 < code.size() &&
            (code[i + 1].opcode == Op::SimdFildl || code[i + 1].opcode == Op::SimdFildq) &&
            code[i + 2].opcode == Op::SimdFstpt) {
            const auto* cell = std::get_if<machine::StackSlotOperand>(&op.operands.back());
            if (cell && cell->slot.value == home(code[i + 2]) &&
                *cell == std::get<machine::StackSlotOperand>(code[i + 1].operands.front())) {
                ++i;
                continue;
            }
        }
        // Observing even one piece as bits requires the memory image.
        for (const auto& operand : op.operands)
            if (auto* cell = std::get_if<machine::StackSlotOperand>(&operand))
                values[cell->slot.value].eligible = false;
        if (op.opcode != Op::Fphi) {
            const auto require = [&](Reg reg) {
                if (reg.kind == machine::RegisterKind::Virtual && homes[reg.id])
                    values[homes[reg.id]->value].eligible = false;
            };
            for (auto reg : op.uses) require(reg);
            for (auto reg : op.defs) require(reg);
        }
        if (op.kind == Kind::Call || op.patch || op.opcode == Op::LateJump || op.opcode == Op::LateLabel ||
            stack_width(op.uses) || stack_width(op.defs) || stack_width(op.clobbers))
            region.steps.push_back({i, 1, Action::Barrier});
        ++i;
    }
    return region;
}

void backward(const Step& step, Set& live) {
    if (step.result != none) live.erase(step.result);
    if (step.left != none) live.insert(step.left);
    if (step.right != none) live.insert(step.right);
}

bool transfer(Region& region, Set out) {
    region.out = std::move(out);
    auto live = region.out;
    for (const auto& step : region.steps | std::views::reverse) backward(step, live);
    if (live == region.in) return false;
    region.in = std::move(live);
    return true;
}

Stack assigned(const Set& live, const std::vector<Value>& values) {
    Stack result;
    live.each([&](Name v) {
        if (values[v].eligible) result.push_back(v);
    });
    return result;
}

void limit(const Set& live, unsigned count, std::vector<Value>& values) {
    auto active = assigned(live, values);
    while (active.size() > count) {
        const auto drop = std::ranges::min_element(active, {}, [&](Name v) { return values[v].reads; });
        values[*drop].eligible = false;
        active.erase(drop);
    }
}

void price(Region& region, std::vector<Value>& values) {
    auto live = region.out;
    limit(live, 7, values);
    for (auto& step : region.steps | std::views::reverse) {
        step.keep_result = live.contains(step.result);
        step.keep_left = live.contains(step.left) && step.left != step.result;
        step.keep_right = live.contains(step.right) && step.right != step.result;
        backward(step, live);
        limit(live, step.action == Action::Barrier ? 0U : 7U, values);
        // A pair of memory operands needs two free positions. Eviction
        // of a resident input later also frees its position here.
        if (step.action == Action::Binary || step.action == Action::Compare) {
            const auto memory = [&](Name v) { return v == none || !values[v].eligible; };
            if (memory(step.left) && memory(step.right)) limit(live, 6, values);
        }
    }
}

// ST(0) is first. A last use can rename a position without moving it.
// For a pop, the old top replaces the consumed position before TOP moves.
class Stackifier {
public:
    Stackifier(Stack entry, const std::vector<Value>& values)
        : stack_(std::move(entry)), values_(values) {}

    void run(Region& region) {
        Code& code = *region.code;
        Code selected;
        selected.reserve(code.size());
        out_ = &selected;
        std::size_t next = 0;
        for (const auto& step : region.steps) {
            while (next < step.index) selected.push_back(std::move(code[next++]));
            if (step.action == Action::Barrier) {
                assert(stack_.empty());
                continue;
            }
            auto slice = std::span(code).subspan(step.index, step.length);
            base_ = &slice.front();
            apply(step, slice);
            // A removed FSTP also waited for pending unmasked faults.
            if (step.action != Action::Return &&
                ((resident(step.result) && step.keep_result) || step.action == Action::Compare) &&
                std::ranges::any_of(slice, [](const auto& op) { return op.may_trap; }))
                emit(Op::SimdFwait).has_side_effects = true;
            next += step.length;
        }
        while (next < code.size()) selected.push_back(std::move(code[next++]));
        code = std::move(selected);
    }

    const Stack& stack() const { return stack_; }

    void reconcile(Code& code, const Inst& branch, const Stack& target, bool order = true) {
        base_ = &branch;
        out_ = &code;
        for (auto i = size(); i != 0;) {
            --i;
            if (std::ranges::find(target, stack_[i]) == target.end()) {
                discard(i);
                i = size();
            }
        }
        assert(size() == target.size());
        if (!order) return;
        for (unsigned i = size(); i > 1; --i) {
            if (stack_[i - 1] == target[i - 1]) continue;
            exchange(position(target[i - 1]));
            exchange(i - 1);
        }
        assert(stack_ == target);
    }

private:
    unsigned size() const { return static_cast<unsigned>(stack_.size()); }
    bool resident(Name name) const { return name != none && values_[name].eligible; }
    unsigned position(Name name) const {
        const auto found = std::ranges::find(stack_, name);
        assert(found != stack_.end());
        return static_cast<unsigned>(found - stack_.begin());
    }

    Inst& emit(Op op, std::initializer_list<unsigned> operands = {}) {
        auto& inst = out_->emplace_back();
        inst.opcode = op;
        inst.location = base_->location;
        inst.inline_site = base_->inline_site;
        inst.debug_state = base_->debug_state;
        for (const auto i : operands) inst.operands.emplace_back(machine::RegisterOperand{st(i)});
        return inst;
    }

    // Each shift defines the new positions of the surviving values.
    void shift(Inst& inst, bool loading) const {
        std::erase_if(inst.uses, stack_register);
        std::erase_if(inst.defs, stack_register);
        std::erase_if(inst.clobbers, stack_register);
        for (unsigned i = 0; i < size(); ++i) inst.uses.push_back(st(i));
        const unsigned end = loading ? size() + 1 : size() - 1;
        for (unsigned i = 0; i < end; ++i) inst.defs.push_back(st(i));
        if (!loading) inst.clobbers.push_back(st(end));
    }

    void exchange(unsigned k) {
        if (!k) return;
        auto& op = emit(Op::SimdFxch, {k});
        op.uses = op.defs = {st(0), st(k)};
        std::swap(stack_[0], stack_[k]);
    }

    void discard(unsigned k) {
        shift(emit(Op::SimdFstp, {k}), false);
        stack_[k] = stack_[0];
        stack_.erase(stack_.begin());
    }

    void load(const Inst& op, Name name) {
        assert(size() < 8);
        auto& inst = out_->emplace_back(op);
        shift(inst, true);
        stack_.insert(stack_.begin(), name);
    }

    void duplicate(unsigned k) {
        assert(size() < 8);
        shift(emit(Op::SimdFld, {k}), true);
        stack_.insert(stack_.begin(), none);
    }

    void finish(const Step& step, const Inst& store, unsigned k) {
        if (resident(step.result)) {
            if (step.keep_result) stack_[k] = step.result;
            else discard(k);
        } else {
            exchange(k);
            auto& inst = out_->emplace_back(store);
            shift(inst, false);
            stack_.erase(stack_.begin());
        }
    }

    // A single-use exact load at the top can become the memory
    // operand. Never fold an arbitrary floating extension: FLD may
    // quiet a signaling NaN before the operation chooses its payload.
    bool memory_arithmetic(Form op) {
        if (out_->empty() || (op != Op::X87Add && op != Op::X87Mul)) return false;
        auto& load = out_->back();
        const bool add = op == Op::X87Add;
        if (load.opcode == Op::SimdFildl) {
            load.opcode = add ? Op::SimdFiaddl : Op::SimdFimull;
        } else if ((load.opcode == Op::SimdFlds || load.opcode == Op::SimdFldl) &&
                   std::holds_alternative<machine::LiteralPoolOperand>(load.operands.front())) {
            const bool single = load.opcode == Op::SimdFlds;
            load.opcode = add ? (single ? Op::SimdFadds : Op::SimdFaddl)
                              : (single ? Op::SimdFmuls : Op::SimdFmull);
        } else return false;
        std::erase_if(load.uses, stack_register);
        load.uses.push_back(st(0));
        load.defs = {st(0)};
        load.location = base_->location;
        load.inline_site = base_->inline_site;
        load.debug_state = base_->debug_state;
        load.may_trap = base_->may_trap;
        load.has_side_effects = base_->has_side_effects;
        stack_.erase(stack_.begin());
        return true;
    }

    void arithmetic(const Step& step, std::span<Inst> code) {
        constexpr Name left_temp = none - 1, right_temp = none - 2;
        const Name a = resident(step.left) ? step.left : left_temp;
        const Name b = resident(step.right) ? step.right : right_temp;
        if (a == left_temp) load(code[0], a);
        if (b == right_temp) load(code[1], b);
        const auto original = code[2].opcode;
        const bool keep_a = resident(step.left) && step.keep_left;
        const bool keep_b = resident(step.right) && step.keep_right;
        const bool popping = a != b && !keep_a && !keep_b;
        base_ = &code[2];
        if (popping && ((stack_[0] == a && stack_[1] == b) || (stack_[0] == b && stack_[1] == a)) &&
            memory_arithmetic(original)) {
            finish(step, code.back(), 0);
            return;
        }
        if (keep_a && keep_b) {
            duplicate(position(a));
        } else if (keep_b || (!keep_a && stack_[0] != b)) {
            exchange(position(a));
        } else {
            exchange(position(b));
        }
        const bool left_on_top = stack_[0] == a || (keep_a && keep_b);
        const unsigned other = position(left_on_top ? b : a);
        Op op;
        if (original == Op::X87Add) op = popping ? Op::SimdFaddp : Op::SimdFadd;
        else if (original == Op::X87Mul) op = popping ? Op::SimdFmulp : Op::SimdFmul;
        // AT&T reverses the subtraction and division mnemonic when
        // the destination is not ST(0).
        else if (original == Op::X87Sub) op = popping
            ? (left_on_top ? Op::SimdFsubp : Op::SimdFsubrp)
            : (left_on_top ? Op::SimdFsub : Op::SimdFsubr);
        else op = popping ? (left_on_top ? Op::SimdFdivp : Op::SimdFdivrp)
                          : (left_on_top ? Op::SimdFdiv : Op::SimdFdivr);
        auto& inst = popping ? emit(op, {0, other}) :
            op == Op::SimdFmul ? emit(op, {other, 0}) : emit(op, {other});
        inst.may_trap = base_->may_trap;
        inst.has_side_effects = base_->has_side_effects;
        if (popping) {
            shift(inst, false);
            stack_.erase(stack_.begin());
        } else {
            inst.uses = {st(0), st(other)};
            inst.defs = {st(0)};
        }
        finish(step, code.back(), popping ? other - 1 : 0);
    }

    void compare(const Step& step, std::span<Inst> code) {
        const Name a = resident(step.left) ? step.left : none - 1;
        const Name b = resident(step.right) ? step.right : none - 2;
        if (!resident(step.left)) load(code[0], a);
        if (!resident(step.right)) load(code[1], b);
        exchange(position(b));
        const auto other = position(a);
        const bool popping = !resident(step.right) || !step.keep_right;
        const bool quiet = code[2].opcode == Op::SimdFucomip;
        base_ = &code[2];
        auto& inst = emit(popping ? (quiet ? Op::SimdFucomip : Op::SimdFcomip)
                                  : (quiet ? Op::SimdFucomi : Op::SimdFcomi), {other});
        inst.may_trap = base_->may_trap;
        inst.has_side_effects = base_->has_side_effects;
        if (popping) {
            shift(inst, false);
            stack_.erase(stack_.begin());
        } else inst.uses = {st(0), st(other)};
        inst.defs.push_back(Reg::physical_register(flags_storage, machine::i64));
        if (a != b && (!resident(step.left) || !step.keep_left)) discard(position(a));
    }

    void apply(const Step& step, std::span<Inst> code) {
        if (step.action == Action::Binary) return arithmetic(step, code);
        if (step.action == Action::Compare) return compare(step, code);
        if (step.action == Action::Capture) {
            assert(stack_.empty());
            stack_.push_back(none);
            finish(step, code.front(), 0);
            return;
        }
        unsigned k = 0;
        if (resident(step.left)) {
            const auto at = position(step.left);
            if (step.keep_left) duplicate(at);
            else k = at;
        } else load(code.front(), none);
        if (step.action == Action::Return) {
            exchange(k);
            assert(size() == 1);
            stack_.clear();
            return;
        }
        if (step.action == Action::Unary) {
            exchange(k);
            k = 0;
            out_->push_back(code[1]);
        }
        finish(step, code.back(), k);
    }

    Stack stack_;
    const std::vector<Value>& values_;
    const Inst* base_{};
    Code* out_{};
};

} // namespace

void allocate_x87_stack(machine::Function& fn, const Homes& homes) {
    std::vector<Value> values(fn.stack_slots.size());
    for (const auto& slot : fn.stack_slots) {
        if (slot.spill_for && !slot.elided && !slot.frame_color &&
            fn.virtual_registers[slot.spill_for->value].bits == 80)
            values[slot.id.value].eligible = true;
    }
    std::vector<BlockPlan> plans;
    for (auto& block : fn.blocks) {
        if (block.id.value >= plans.size()) plans.resize(block.id.value + 1);
        auto& plan = plans[block.id.value];
        plan.body = describe(block.instructions, values, homes);
        for (const auto successor : block.successors)
            if (std::ranges::find(block.edge_programs, successor, &machine::EdgeProgram::target) ==
                block.edge_programs.end()) block.edge_programs.push_back({successor, {}});
        for (auto& edge : block.edge_programs) {
            if (edge.target) plan.edges.push_back(describe(edge.instructions, values, homes));
            else {
                // Copies hoisted in front of the condition use GPRs or
                // vectors. Never let one observe a promoted home.
                for (const auto& op : edge.instructions)
                    for (const auto& arg : op.operands)
                        if (auto* cell = std::get_if<machine::StackSlotOperand>(&arg))
                            values[cell->slot.value].eligible = false;
            }
        }
    }

    bool changed;
    do {
        changed = false;
        for (const auto& block : fn.blocks | std::views::reverse) {
            auto& plan = plans[block.id.value];
            Set out;
            unsigned i = 0;
            for (const auto& edge : block.edge_programs) {
                if (!edge.target) continue;
                auto& region = plan.edges[i++];
                transfer(region, plans[edge.target->value].body.in);
                out.unite(region.in);
            }
            changed |= transfer(plan.body, std::move(out));
        }
    } while (changed);

    for (auto& value : values) value.eligible &= value.reads != 0;
    for (const auto& block : fn.blocks) {
        auto& plan = plans[block.id.value];
        if (block.id == fn.entry || block.predecessors.empty()) limit(plan.body.in, 0, values);
        price(plan.body, values);
        for (auto& edge : plan.edges) price(edge, values);
    }

    // Bindings name frame homes, not floating stack positions. Withdraw
    // the binding for every value whose writes no longer reach its home.
    std::vector<bool> elided(fn.virtual_registers.size());
    for (const auto& slot : fn.stack_slots)
        if (values[slot.id.value].eligible) elided[slot.spill_for->value] = true;
    native::discard_debug_values(fn, elided);

    for (auto& block : fn.blocks) {
        auto& plan = plans[block.id.value];
        plan.entry = assigned(plan.body.in, values);
        // The accumulator's last use can overwrite it. Prefer it to
        // invariants that survive the first arithmetic instruction.
        for (const auto& step : plan.body.steps) {
            if (step.action == Action::Transfer) continue;
            const auto first = step.action == Action::Compare || step.keep_left ? step.right : step.left;
            const auto it = std::ranges::find(plan.entry, first);
            if (it != plan.entry.end()) std::iter_swap(plan.entry.begin(), it);
            break;
        }
    }
    for (auto& block : fn.blocks) {
        auto& plan = plans[block.id.value];
        Stackifier body(plan.entry, values);
        body.run(plan.body);
        unsigned i = 0;
        for (auto& edge : block.edge_programs) {
            if (!edge.target) continue;
            auto& region = plan.edges[i++];
            Stackifier copies(body.stack(), values);
            Code prefix;
            copies.reconcile(prefix, block.instructions.back(), assigned(region.in, values), false);
            copies.run(region);
            copies.reconcile(edge.instructions, block.instructions.back(),
                             plans[edge.target->value].entry);
            edge.instructions.insert(edge.instructions.begin(),
                                     std::make_move_iterator(prefix.begin()),
                                     std::make_move_iterator(prefix.end()));
        }
        erase_if(block.edge_programs, [](const auto& edge) { return edge.instructions.empty(); });
    }
}

} // namespace cross::x86_64
