// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_warnings.hpp"
#include "common/floating_semantics.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/builtin_registry.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/parser.hpp"
#include "frontend/semantic_attributes.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_inference.hpp"
#include "frontend/semantic_initializer.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_validate.hpp"
#include "frontend/semantic_values.hpp"
#include "frontend/syntax.hpp"
#include "frontend/token_tree.hpp"

#include <algorithm>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross {

bool has_attribute(const std::vector<Attribute>& attributes, std::string_view name) {
    return std::any_of(attributes.begin(), attributes.end(),
        [&](const Attribute& attribute) { return attribute.name == name; });
}

namespace {

bool fallthrough_statement(const Statement& statement) {
    return statement.kind == Statement::Kind::Empty && has_attribute(statement.attributes, "fallthrough");
}

// The role of a function whose signature its role fixes: a procedural
// macro, a syntax expander, or a call checker.
bool role_function(const FunctionDecl& function) {
    return function.attribute("macro") || function.attribute("syntax_expander") ||
        function.attribute("checker");
}

// The truth of a written integer or character literal.
std::optional<bool> literal_truth(const Expr& expression, unsigned address_bits) {
    const auto* node = &expression;
    while (node->kind == Expr::Kind::Parenthesized && node->left) node = node->left.get();
    if (node->kind == Expr::Kind::Character) return decode_character_literal(node->text).value_or(0) != 0;
    if (node->kind != Expr::Kind::Integer) return {};
    const auto value = parse_integer_value(*node, address_bits);
    if (!value) return {};
    return value->integer != UInt128{};
}

bool noreturn_call(const Expr& expression, Program& program, const FunctionDecl* function) {
    const auto* call = &expression;
    while (call->kind == Expr::Kind::Parenthesized && call->left) call = call->left.get();
    const auto* name = call->left.get();
    while (name && name->kind == Expr::Kind::Parenthesized) name = name->left.get();
    if (call->kind != Expr::Kind::Call || !name || name->kind != Expr::Kind::Name ||
        (name->name_context && name->name_context->kind == NameLookupContext::Kind::Local))
        return false;
    if (name->text == "$::unreachable" || name->text == "$::trap") return true;
    if (name->text.starts_with("$::_"))
        return program.instruction_flow &&
            program.instruction_flow(name->text, call->arguments.size()).stops;
    const auto* callee = resolve_function(program, function, *name,
        [](const FunctionDecl&) { return true; });
    return callee && function_entity_attribute(program, *callee, "noreturn");
}

} // namespace

void FunctionEnd::constant(const Expr& expr, const EvalValue& value) {
    if (is_integer(value.type)) {
        const auto source = evaluation_integer_type(value.type, program_.address_bits);
        constants_[&expr] = convert_integer(value.integer, source, IntegerType{128, true});
    } else {
        constants_[&expr] = UInt128{value.truthy()};
    }
}

void FunctionEnd::selector_type(const Expr& selector, const TypePtr& type) {
    if (is_integer(type))
        selector_types_[&selector] = evaluation_integer_type(type, program_.address_bits);
}

// Build statement successors backwards from the closing brace. Labels
// remain entries even when the preceding statement cannot fall through.
bool FunctionEnd::reaches_end(const Statement& body, RegisterFlow* registers) {
    using Kind = Statement::Kind;
    using Point = std::size_t;
    constexpr Point end = 0;
    std::vector<std::vector<Point>> edges(1);
    std::vector<Point> exits;
    std::unordered_map<Point, RegisterFlow::Write> stores;
    const auto store = [&](const Expr* expr, Point next) {
        if (!registers || !expr) return next;
        const auto it = registers->writes.find(expr);
        if (it == registers->writes.end()) return next;
        const auto point = edges.size();
        edges.push_back({next});
        stores.emplace(point, it->second);
        return point;
    };
    struct Cases {
        std::vector<Point> targets;
        std::optional<UInt128> selector;
        Point fallback{};
        bool matched{};
        std::optional<IntegerType> domain;
        std::size_t covered{};
    };
    std::vector<std::pair<const Statement*, Point>> labels;
    std::vector<std::pair<const Expr*, Point>> jumps;
    const auto build = [&](const auto& self, const Statement* node, Point next, Point leave,
                           Point again, Cases* cases) -> Point {
        if (!node) return next;
        const auto point = edges.size();
        edges.emplace_back();
        const auto child = [&](const Statement* statement, Point after) {
            return self(self, statement, after, leave, again, cases);
        };
        const auto branch = [&](Point yes, Point no) {
            if (stops(node->condition.get())) return;
            const auto condition = node->condition ? truth(*node->condition) : std::optional(true);
            if (condition != false) edges[point].push_back(yes);
            if (condition != true) edges[point].push_back(no);
        };
        switch (node->kind) {
        case Kind::Compound: case Kind::DeclarationList:
            for (auto it = node->statements.rbegin(); it != node->statements.rend(); ++it)
                next = child(it->get(), next);
            return next;
        case Kind::Return:
            if (registers) exits.push_back(point);
            return point;
        case Kind::Goto: jumps.emplace_back(node->expression.get(), point); return point;
        case Kind::Break: return leave;
        case Kind::Continue: return again;
        case Kind::If: {
            const auto yes = child(node->first.get(), next);
            const auto no = child(node->second.get(), next);
            branch(yes, no);
            return point;
        }
        case Kind::For: case Kind::While: case Kind::DoWhile: {
            const bool counted = node->kind == Kind::For;
            auto repeat = point;
            if (counted && std::any_of(node->increments.begin(), node->increments.end(),
                    [&](const auto& inc) { return stops(inc.get()); })) {
                repeat = edges.size();
                edges.emplace_back();
            }
            if (registers && counted)
                for (auto it = node->increments.rbegin(); it != node->increments.rend(); ++it)
                    repeat = store(it->get(), repeat);
            const auto loop = self(self, counted ? node->second.get() : node->first.get(),
                                   repeat, next, repeat, cases);
            branch(loop, next);
            if (counted) return child(node->first.get(), point);
            return node->kind == Kind::DoWhile ? loop : point;
        }
        case Kind::Switch: {
            Cases owned;
            owned.fallback = next;
            if (node->condition) {
                owned.selector = constant(*node->condition);
                if (const auto it = selector_types_.find(node->condition.get()); it != selector_types_.end())
                    owned.domain = it->second;
            }
            self(self, node->first.get(), next, next, again, &owned);
            if (stops(node->condition.get())) return point;
            edges[point] = std::move(owned.targets);
            const auto bits = owned.domain && owned.domain->is_bool ? 1U :
                owned.domain ? owned.domain->bits : 0U;
            const bool exhaustive = bits && bits < std::numeric_limits<std::size_t>::digits &&
                owned.covered == (std::size_t{1} << bits);
            if (!owned.matched && !exhaustive) edges[point].push_back(owned.fallback);
            return point;
        }
        case Kind::Case: case Kind::Default: case Kind::Label: {
            const auto target = child(node->first.get(), next);
            if (node->kind == Kind::Label) labels.emplace_back(node, target);
            else if (cases && node->kind == Kind::Default) cases->fallback = target;
            else if (cases && node->expression) {
                const auto value = constant(*node->expression);
                if (!cases->selector || !value || cases->selector == value)
                    cases->targets.push_back(target);
                if (cases->selector && cases->selector == value) cases->matched = true;
                if (value && cases->domain) {
                    const IntegerType wide{128, true};
                    const auto narrow = convert_integer(*value, wide, *cases->domain);
                    if (convert_integer(narrow, *cases->domain, wide) == *value) ++cases->covered;
                }
            }
            return target;
        }
        default:
            if (registers && program_.instruction_flow && node->expression) {
                const auto* expr = node->expression.get();
                while (expr && expr->kind == Expr::Kind::Parenthesized) expr = expr->left.get();
                if (expr && expr->kind == Expr::Kind::Call && expr->left && expr->left->text.starts_with("$::_")) {
                    const auto flow = program_.instruction_flow(expr->left->text, expr->arguments.size());
                    if (flow.exits) exits.push_back(point);
                    if (flow.label) jumps.emplace_back(expr->arguments[*flow.label].get(), point);
                    if (flow.exits || flow.label) {
                        if (!flow.stops) edges[point].push_back(next);
                        return point;
                    }
                }
            }
            if (stops(node->expression.get())) return point;
            if (node->declaration && (stops(node->declaration->initializer.get()) ||
                stops(node->declaration->dynamic_array_bound.get()))) return point;
            return store(node->declaration ? node->declaration->initializer.get() : node->expression.get(), next);
        }
    };
    const auto entry = build(build, &body, end, end, end, nullptr);
    for (const auto& [target, point] : jumps) {
        if (!target) continue;
        if (target->kind == Expr::Kind::Name) {
            const auto binding = resolved_label_binding(NameUse(*target));
            const auto direct = std::find_if(labels.begin(), labels.end(), [&](const auto& candidate) {
                const auto& label = *candidate.first;
                return label.label_name == target->text &&
                    label_matches(label, NameKey(target->text, target->location), binding);
            });
            if (direct != labels.end()) {
                edges[point].push_back(direct->second);
                continue;
            }
        }
        // An indirect transfer can reach any eligible address in the
        // function; a constant address names just one such destination.
        const auto address = resolve_label_constant(*target, function_, program_);
        for (const auto& [label, destination] : labels)
            if (address ? address->definition == label : indirect_target(*label))
                edges[point].push_back(destination);
        if (registers && (!address || edges[point].empty())) exits.push_back(point);
    }
    std::vector<Point> pending{entry};
    if (registers)
        for (const auto& [label, destination] : labels)
            if (label->global_label) pending.push_back(destination);
    std::vector<bool> seen(edges.size());
    while (!pending.empty()) {
        const auto point = pending.back();
        pending.pop_back();
        if (point == end && !registers) return true;
        if (seen[point]) continue;
        seen[point] = true;
        pending.insert(pending.end(), edges[point].begin(), edges[point].end());
    }
    const bool reaches = seen[end];
    if (registers) {
        std::vector<std::vector<Point>> predecessors(edges.size());
        for (Point from = 0; from < edges.size(); ++from)
            if (seen[from])
                for (auto to : edges[from]) predecessors[to].push_back(from);
        std::unordered_set<std::string_view> checked;
        for (const auto& [expr, write] : registers->writes) {
            if (!checked.insert(write.reg).second) continue;
            pending = exits;
            std::fill(seen.begin(), seen.end(), false);
            while (!pending.empty()) {
                const auto point = pending.back();
                pending.pop_back();
                if (seen[point]) continue;
                seen[point] = true;
                if (const auto it = stores.find(point); it != stores.end() && it->second.reg == write.reg) {
                    registers->observed.insert(it->second.local);
                    continue;
                }
                const auto& incoming = predecessors[point];
                pending.insert(pending.end(), incoming.begin(), incoming.end());
            }
        }
    }
    return reaches;
}

std::optional<UInt128> FunctionEnd::constant(const Expr& expr) const {
    const auto it = constants_.find(&expr);
    if (it == constants_.end()) return {};
    return it->second;
}

std::optional<bool> FunctionEnd::truth(const Expr& expr) const {
    if (const auto value = constant(expr)) return *value != UInt128{};
    return literal_truth(expr, program_.address_bits);
}

// A call in an evaluated operand also ends execution. Short-circuit
// operators and conditional expressions select which operands run.
bool FunctionEnd::stops(const Expr* expr) {
    if (!expr) return false;
    switch (expr->kind) {
    case Expr::Kind::Call:
        if (noreturn_call(*expr, program_, function_)) return true;
        if (expr->left && expr->left->kind == Expr::Kind::Name && expr->left->text.starts_with("$::"))
            return false;
        return stops(expr->left.get()) || std::any_of(expr->arguments.begin(), expr->arguments.end(),
            [&](const auto& arg) { return stops(arg.get()); });
    case Expr::Kind::Conditional: {
        if (!expr->left || stops(expr->left.get())) return true;
        const auto truth = literal_truth(*expr->left, program_.address_bits);
        return (truth == false || stops(expr->right.get())) && (truth == true || stops(expr->third.get()));
    }
    case Expr::Kind::Assign: case Expr::Kind::Binary:
        if (stops(expr->left.get())) return true;
        if (expr->left && (expr->text == "&&" || expr->text == "||") &&
            literal_truth(*expr->left, program_.address_bits) != (expr->text == "&&")) return false;
        return stops(expr->right.get());
    case Expr::Kind::Unary: case Expr::Kind::Cast: case Expr::Kind::Parenthesized:
    case Expr::Kind::CompoundLiteral:
        return stops(expr->left.get());
    case Expr::Kind::AggregateInitializer:
        return std::any_of(expr->initializer_entries.begin(), expr->initializer_entries.end(),
            [&](const auto& entry) { return stops(entry.value.get()); });
    default: return false;
    }
}

// A computed goto with an unknown value can enter only exported labels
// or labels whose address the group takes. Index those names on demand.
bool FunctionEnd::indirect_target(const Statement& label) {
    if (label.global_label) return true;
    if (!addressed_labels_) {
        addressed_labels_.emplace();
        const auto collect = [&](const Expr* root, const FunctionDecl* owner) {
            visit_source_expressions(root, [&](const Expr& expr) {
                if (expr.kind != Expr::Kind::Name || expr.text.starts_with("$::")) return;
                if (expr.text.find("::") == std::string::npos &&
                    resolved_label_binding(NameUse(expr)).kind != LabelBinding::Kind::Reference &&
                    !(expr.name_context && expr.name_context->label_address)) return;
                if (const auto address = resolve_label_constant(expr, owner, program_))
                    addressed_labels_->insert(address->definition);
            });
        };
        for (const auto& object : program_.objects)
            collect(object->initializer.get(), object_lexical_function(program_, *object));
        for (const auto& function : program_.functions) {
            std::vector<const Statement*> pending{function->body.get()};
            while (!pending.empty()) {
                const auto* node = pending.back();
                pending.pop_back();
                if (!node) continue;
                // A direct goto never takes its label's address.
                if (!(node->kind == Statement::Kind::Goto && node->expression &&
                      node->expression->kind == Expr::Kind::Name &&
                      node->expression->text.find("::") == std::string::npos))
                    collect(node->expression.get(), function.get());
                if (node->declaration) collect(node->declaration->initializer.get(), function.get());
                collect(node->condition.get(), function.get());
                for (const auto& inc : node->increments) collect(inc.get(), function.get());
                for (const auto& child : node->statements) pending.push_back(child.get());
                pending.push_back(node->first.get());
                pending.push_back(node->second.get());
            }
        }
    }
    return addressed_labels_->contains(&label);
}

void SourceWarnings::run() {
    const bool unused_variables = diagnostics_.enabled(Warning::UnusedVariable);
    const bool unused_functions = diagnostics_.enabled(Warning::UnusedFunction);
    namespace_shadow_ = diagnostics_.enabled(Warning::NamespaceShadow);
    track_references_ = unused_variables || unused_functions;
    const bool names_needed = track_references_ || namespace_shadow_ ||
        diagnostics_.enabled(Warning::UnusedButSetVariable) ||
        diagnostics_.enabled(Warning::UnusedParameter);
    for (const auto& function : program_.functions) {
        if (!function->body) continue;
        function_ = function.get();
        library_ = !program_.checker_library_unit.empty() &&
            function->source_unit == program_.checker_library_unit;
        switches(*function->body);
        if (names_needed) names(*function);
    }
    if (track_references_ || namespace_shadow_) file_scope_references();
    if (unused_functions) static_functions();
    if (unused_variables) static_objects();
    report();
}

void SourceWarnings::warn(SourceLocation location, Warning warning, std::string message,
          std::optional<std::pair<SourceLocation, std::string>> note) {
    if (library_ || !diagnostics_.enabled(warning)) return;
    reports_.push_back({location, warning, std::move(message), std::move(note)});
}

// In source order, so that the warnings of a unit read top to bottom.
void SourceWarnings::report() {
    std::stable_sort(reports_.begin(), reports_.end(), [](const Report& left, const Report& right) {
        const auto key = [](const SourceLocation& location) {
            return std::tuple(location.file ? location.file->path.generic_string() : std::string(),
                              location.line, location.column);
        };
        return key(left.location) < key(right.location);
    });
    for (const auto& item : reports_) {
        diagnostics_.warning(item.warning, item.location, item.message);
        if (item.note) diagnostics_.note(item.note->first, item.note->second);
    }
}

// Whether a break in `statement` leaves the loop or switch that owns it.
bool SourceWarnings::breaks(const Statement& statement) {
    if (statement.kind == Statement::Kind::Break) return true;
    if (statement.kind == Statement::Kind::While || statement.kind == Statement::Kind::DoWhile ||
        statement.kind == Statement::Kind::For || statement.kind == Statement::Kind::Switch)
        return false;
    for (const auto& child : statement.statements)
        if (breaks(*child)) return true;
    return (statement.first && breaks(*statement.first)) ||
        (statement.second && breaks(*statement.second));
}

// Whether `statement` holds a default label of the switch that owns it.
bool SourceWarnings::own_default(const Statement& statement) {
    if (statement.kind == Statement::Kind::Default) return true;
    if (statement.kind == Statement::Kind::Switch) return false;
    for (const auto& child : statement.statements)
        if (own_default(*child)) return true;
    return (statement.first && own_default(*statement.first)) ||
        (statement.second && own_default(*statement.second));
}

// How control leaves the last statement before a case label. The
// fallthrough statements it ends in are valid when `mark` is set.
SourceWarnings::Completion SourceWarnings::completion(const Statement& statement, bool mark) {
    switch (statement.kind) {
    case Statement::Kind::Break: case Statement::Kind::Continue:
    case Statement::Kind::Return: case Statement::Kind::Goto:
        return {Exit::Jumps, &statement};
    case Statement::Kind::Empty:
        if (fallthrough_statement(statement)) {
            if (mark) valid_fallthroughs_.insert(&statement);
            return {Exit::Intentional, &statement};
        }
        return {Exit::Falls, &statement};
    case Statement::Kind::Expression:
        if (statement.expression && noreturn_call(*statement.expression, program_, function_))
            return {Exit::Jumps, &statement};
        return {Exit::Falls, &statement};
    case Statement::Kind::Compound:
        if (statement.statements.empty()) return {Exit::Falls, &statement};
        return completion(*statement.statements.back(), mark);
    case Statement::Kind::Label: case Statement::Kind::Case: case Statement::Kind::Default:
        if (!statement.first) return {Exit::Falls, &statement};
        return completion(*statement.first, mark);
    case Statement::Kind::If: {
        if (!statement.first) return {Exit::Falls, &statement};
        if (!statement.second) {
            completion(*statement.first, mark);
            return {Exit::Falls, &statement};
        }
        const auto yes = completion(*statement.first, mark);
        const auto no = completion(*statement.second, mark);
        if (yes.exit == Exit::Falls) return yes;
        if (no.exit == Exit::Falls) return no;
        return {yes.exit == Exit::Intentional || no.exit == Exit::Intentional
                    ? Exit::Intentional : Exit::Jumps, &statement};
    }
    case Statement::Kind::While: case Statement::Kind::DoWhile:
        if (statement.condition && literal_truth(*statement.condition, program_.address_bits) == true &&
            !(statement.first && breaks(*statement.first)))
            return {Exit::Jumps, &statement};
        return {Exit::Falls, &statement};
    case Statement::Kind::For:
        if ((!statement.condition || literal_truth(*statement.condition, program_.address_bits) == true) &&
            !(statement.second && breaks(*statement.second)))
            return {Exit::Jumps, &statement};
        return {Exit::Falls, &statement};
    case Statement::Kind::Switch:
        // Its own fallthrough statements belong to its labels.
        if (statement.first && own_default(*statement.first) && !breaks(*statement.first) &&
            completion(*statement.first, false).exit == Exit::Jumps)
            return {Exit::Jumps, &statement};
        return {Exit::Falls, &statement};
    default:
        return {Exit::Falls, &statement};
    }
}

// Whether a label inside `statement` lets control enter it other than
// from the statement before it.
bool SourceWarnings::entered(const Statement& statement) {
    if (statement.kind == Statement::Kind::Label || statement.kind == Statement::Kind::Case ||
        statement.kind == Statement::Kind::Default) return true;
    for (const auto& child : statement.statements)
        if (entered(*child)) return true;
    return (statement.first && entered(*statement.first)) ||
        (statement.second && entered(*statement.second));
}

// Whether `statement` does anything at run time; a declaration does when
// it initializes an automatic object.
bool SourceWarnings::runs(const Statement& statement) {
    switch (statement.kind) {
    case Statement::Kind::Empty: case Statement::Kind::StaticAssert: return false;
    case Statement::Kind::Declaration: {
        const auto& object = *statement.declaration;
        return !object.storage_static && (object.initializer || object.dynamic_array_bound);
    }
    case Statement::Kind::Compound: case Statement::Kind::DeclarationList:
        return std::any_of(statement.statements.begin(), statement.statements.end(),
                           [](const auto& child) { return runs(*child); });
    default: return true;
    }
}

// Reports the first statement after one that cannot complete normally
// in each run of a block that no label enters.
void SourceWarnings::unreachable(const Statement& block) {
    const Statement* transfer = nullptr;
    bool reported = false;
    for (const auto& child : block.statements) {
        if (transfer && entered(*child)) {
            transfer = nullptr;
            reported = false;
        } else if (transfer) {
            if (!reported && runs(*child)) {
                warn(child->location, Warning::UnreachableCode, "unreachable statement",
                     std::pair(transfer->location, std::string("control does not continue past this statement")));
                reported = true;
            }
            continue;
        }
        if (const auto exit = completion(*child, false); exit.exit == Exit::Jumps) transfer = exit.falls;
    }
}

void SourceWarnings::switches(const Statement& statement) {
    if (statement.kind == Statement::Kind::Compound && diagnostics_.enabled(Warning::UnreachableCode))
        unreachable(statement);
    for (const auto& child : statement.statements) switches(*child);
    if (statement.first) switches(*statement.first);
    if (statement.second) switches(*statement.second);
    if (fallthrough_statement(statement)) fallthroughs_.push_back(&statement);
    if (statement.kind == Statement::Kind::Switch && statement.first &&
        statement.first->kind == Statement::Kind::Compound) {
        const auto& body = statement.first->statements;
        bool labeled = false;
        for (std::size_t index = 0; index < body.size(); ++index) {
            const auto& entry = *body[index];
            const bool label = entry.kind == Statement::Kind::Case ||
                entry.kind == Statement::Kind::Default;
            if (!label) continue;
            if (index > 0) {
                const auto previous = completion(*body[index - 1]);
                if (labeled && previous.exit == Exit::Falls)
                    warn(previous.falls->location, Warning::ImplicitFallthrough,
                         "this statement may fall through",
                         std::pair(entry.location, std::string("here")));
            }
            labeled = true;
        }
    }
    if (&statement == function_->body.get()) {
        for (const auto* fallthrough : fallthroughs_) {
            if (valid_fallthroughs_.contains(fallthrough)) continue;
            const auto attribute = std::find_if(fallthrough->attributes.begin(),
                fallthrough->attributes.end(),
                [](const Attribute& entry) { return entry.name == "fallthrough"; });
            diagnostics_.error(attribute->location,
                "a fallthrough statement must precede a case or default label of its switch");
        }
        fallthroughs_.clear();
        valid_fallthroughs_.clear();
    }
}

void SourceWarnings::declare(Local local, const TypePtr& type) {
    types_.local_types.emplace_back(local.key, type);
    scopes_.back().push_back(locals_.size());
    locals_.push_back(std::move(local));
}

// Marks the innermost local that `use` names, or else records the
// names it may give a function.
void SourceWarnings::use(const Expr& expression, const Expr* write) {
    if (expression.kind != Expr::Kind::Name || expression.text.starts_with("$::") ||
        (expression.name_context && expression.name_context->label_address)) return;
    const auto key = name_key(expression);
    for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope)
        for (auto index = scope->rbegin(); index != scope->rend(); ++index)
            if (locals_[*index].key == key) {
                auto& local = locals_[*index];
                if (write && !local.parameter) {
                    local.assigned = true;
                    if (!local.reg.empty()) registers_.writes[write] = {local.reg, *index};
                } else local.used = true;
                return;
            }
    namespace_shadow(expression, function_);
    if (track_references_) {
        const auto* target = resolve_function(program_, function_, expression,
            [](const FunctionDecl&) { return true; });
        if (target && same_function_entity(*function_, *target)) return;
        reference(expression, function_->source_namespace, function_->imports, function_->source_unit);
    }
}

void SourceWarnings::namespace_shadow(const Expr& expression, const FunctionDecl* caller,
                      std::string_view name_space) {
    if (!namespace_shadow_ || expression.text.starts_with("::") ||
        expression.text.starts_with('$')) return;
    if (expression.name_context &&
        expression.name_context->kind == NameLookupContext::Kind::Local) return;
    const auto selected = value_namespace(program_, caller, expression, name_space);
    if (!selected || !shadows_top_level_name(expression.text, *selected)) return;
    const auto rooted = "::" + expression.text;
    if (value_namespace(program_, caller, NameUse(rooted, expression.location)))
        warn(expression.location, Warning::NamespaceShadow,
             namespace_shadow_message(expression.text, *selected));
}

void SourceWarnings::reference(const Expr& expression, std::string_view name_space,
               const std::vector<std::string>& imports, const std::string& unit) {
    const NameUse name(expression);
    const auto fresh = token_origin(expression.location).fresh;
    for (auto& candidate : namespace_candidates(name, name_space, imports))
        referenced_.insert({unit, std::move(candidate), fresh.get()});
}

// The named storage a store changes. Indirection reads the pointer,
// whereas selecting an array element or a record member uses its storage.
const Expr* SourceWarnings::written_name(const Expr* target, bool update) {
    while (target) {
        if (target->kind == Expr::Kind::Name) return target;
        if (target->kind != Expr::Kind::Parenthesized) {
            if (update || target->kind != Expr::Kind::Binary || !target->left) return nullptr;
            if (target->text == "index") {
                const auto base = infer_generic_actual(*target->left, function_, program_, types_, false);
                if (!base || (base->kind != Type::Kind::Array && base->kind != Type::Kind::Vector))
                    return nullptr;
            } else if (target->text != "member") return nullptr;
        }
        target = target->left.get();
    }
    return nullptr;
}

void SourceWarnings::expressions(const Expr* root, bool discarded) {
    std::unordered_set<const Expr*> writes;
    const bool check = diagnostics_.enabled(Warning::UnusedButSetVariable);
    if (check && discarded) {
        auto* operation = root;
        while (operation && operation->kind == Expr::Kind::Parenthesized)
            operation = operation->left.get();
        if (operation && (operation->kind == Expr::Kind::Assign ||
            (operation->kind == Expr::Kind::Unary && (operation->text == "++" ||
             operation->text == "--" || operation->text == "post++" || operation->text == "post--"))))
            writes.insert(written_name(operation->left.get(), operation->text != "="));
    }
    visit_source_expressions(root, [&](const Expr& expression) {
        if (check && expression.kind == Expr::Kind::Call && expression.left) {
            auto signature = infer_generic_actual(*expression.left, function_, program_, types_);
            if (signature && signature->kind == Type::Kind::Pointer) signature = signature->pointee;
            if (signature && signature->function) {
                const auto& parameters = signature->function->parameters;
                for (std::size_t i = 0; i < parameters.size() && i < expression.arguments.size(); ++i)
                    if (parameters[i].mode == ParameterMode::Out)
                        writes.insert(written_name(expression.arguments[i].get(), false));
            }
        }
        use(expression, writes.contains(&expression) ? root : nullptr);
    });
}

// The bound expressions of an array or vector type, such as a VLA
// parameter's bound naming an earlier parameter.
void SourceWarnings::type_expressions(const TypePtr& type) {
    unsigned depth = 0;
    for (auto* current = type.get(); current && depth < 64; ++depth,
         current = current->element ? current->element.get() : current->pointee.get()) {
        expressions(current->array_bound.get());
        expressions(current->rare->vector_bound.get());
    }
}

void SourceWarnings::close_scope() {
    types_.local_types.resize(types_.local_types.size() - scopes_.back().size());
    scopes_.pop_back();
}

void SourceWarnings::check_locals(const FunctionDecl& function) {
    if (!registers_.writes.empty()) {
        FunctionEnd(program_, function).reaches_end(*function.body, &registers_);
        for (auto index : registers_.observed) locals_[index].used = true;
        registers_ = {};
    }
    for (const auto& local : locals_) {
        if (local.used || local.exempt) continue;
        if (local.parameter)
            warn(local.location, Warning::UnusedParameter, "unused parameter '" + local.name + "'");
        else if (local.assigned)
            warn(local.location, Warning::UnusedButSetVariable,
                 "variable '" + local.name + "' set but not used");
        else
            warn(local.location, Warning::UnusedVariable, "unused variable '" + local.name + "'");
    }
}

void SourceWarnings::statement(const Statement& node) {
    const bool scoped = node.kind == Statement::Kind::Compound || node.kind == Statement::Kind::For;
    if (scoped) scopes_.emplace_back();
    if (node.kind == Statement::Kind::For && node.first) statement(*node.first);
    if (node.declaration) {
        const auto& declaration = *node.declaration;
        declare({name_key(declaration), declaration.location, declaration.name, false,
                 declaration.name.starts_with('$') ||
                     has_attribute(declaration.attributes, "maybe_unused")}, declaration.type);
        if (declaration.location_name && function_->attribute("naked") &&
            diagnostics_.enabled(Warning::UnusedButSetVariable)) {
            locals_.back().reg = program_.register_storage
                ? program_.register_storage(*declaration.location_name) : std::string_view(*declaration.location_name);
            if (declaration.initializer)
                registers_.writes[declaration.initializer.get()] = {locals_.back().reg, locals_.size() - 1};
        }
        expressions(declaration.dynamic_array_bound.get());
        expressions(declaration.initializer.get());
        for (const auto& attribute : declaration.attributes)
            expressions(attribute.expression_argument.get());
        type_expressions(declaration.type);
    }
    expressions(node.expression.get(), node.kind == Statement::Kind::Expression);
    expressions(node.condition.get());
    for (const auto& increment : node.increments) expressions(increment.get(), true);
    for (const auto& child : node.statements) statement(*child);
    if (node.first && node.kind != Statement::Kind::For) statement(*node.first);
    if (node.second) statement(*node.second);
    if (scoped) close_scope();
}

void SourceWarnings::names(const FunctionDecl& function) {
    locals_.clear();
    scopes_.assign(1, {});
    // A role fixes its function's parameters, and a naked function
    // reads its parameters' locations rather than their names.
    const bool fixed = role_function(function) || function.attribute("naked");
    for (const auto& parameter : function.parameters) {
        declare({name_key(parameter), parameter.location, parameter.name, true,
                 fixed || parameter.unnamed || parameter.maybe_unused ||
                     parameter.name.starts_with('$')}, parameter.type);
        type_expressions(parameter.declared_array_type);
    }
    for (const auto& attribute : function.attributes) {
        for (const auto& binding : attribute.variadic_bindings)
            declare({name_key(binding), binding.location, binding.name, false, true}, binding.type);
        expressions(attribute.expression_argument.get());
    }
    statement(*function.body);
    close_scope();
    check_locals(function);
}

// Every name outside function bodies that may refer to a function: in
// object, enumerator, and assertion initializers, $::eval items, and
// attributes.
void SourceWarnings::file_scope_references() {
    for (const auto& object : program_.objects) {
        library_ = !program_.checker_library_unit.empty() &&
            object->source_unit == program_.checker_library_unit;
        const auto name_space = namespace_prefix(object->name);
        visit_source_expressions(object->initializer.get(), [&](const Expr& expression) {
            if (expression.kind != Expr::Kind::Name) return;
            namespace_shadow(expression, nullptr, name_space);
            if (track_references_) reference(expression, name_space, {}, object->source_unit);
        });
    }
    const auto anywhere = [&](const Expr* root) {
        visit_source_expressions(root, [&](const Expr& expression) {
            if (expression.kind != Expr::Kind::Name || !expression.location.file) return;
            const auto unit = expression.location.file->source_unit_at(expression.location.line);
            library_ = !program_.checker_library_unit.empty() && unit == program_.checker_library_unit;
            namespace_shadow(expression, nullptr);
            if (track_references_) reference(expression, {}, {}, unit);
        });
    };
    for (const auto& enumeration : program_.enumerations)
        for (const auto& enumerator : enumeration.enumerators) anywhere(enumerator.initializer.get());
    for (const auto& assertion : program_.static_assertions) anywhere(assertion.condition.get());
    for (const auto& item : program_.eval_items) anywhere(item.expression.get());
    for (const auto& function : program_.functions) {
        for (const auto& assertion : function->deferred_static_assertions)
            anywhere(assertion.condition.get());
        for (const auto& attribute : function->attributes) anywhere(attribute.expression_argument.get());
    }
    // An alias names the link name of the definition it aliases.
    const auto aliases = [&](const std::vector<Attribute>& attributes) {
        for (const auto& attribute : attributes)
            if (attribute.name == "alias" && attribute.arguments.size() == 1)
                if (auto target = decode_string_literal(attribute.arguments.front()))
                    alias_targets_.insert(std::move(*target));
    };
    for (const auto& function : program_.functions) aliases(function->attributes);
    for (const auto& object : program_.objects) aliases(object->attributes);
}

// Whether an alias names the definition with `name` and `attributes`.
bool SourceWarnings::aliased(const std::string& name, const std::vector<Attribute>& attributes) const {
    for (const auto& attribute : attributes)
        if (attribute.name == "link_name" && attribute.arguments.size() == 1)
            return alias_targets_.contains(decode_string_literal(attribute.arguments.front()).value_or(""));
    return alias_targets_.contains(name);
}

void SourceWarnings::static_functions() {
    for (const auto& function : program_.functions) {
        if (function->linkage != Linkage::Static || !function->body || function->inline_hint ||
            !function->generic_parameters.empty() || function->generic_instance ||
            evaluation_only(*function) || role_function(*function) || function->name.starts_with('$') ||
            function->source_unit == program_.checker_library_unit)
            continue;
        if (referenced_.contains({function->source_unit, function->name, function->fresh.get()}) ||
            aliased(function->name, function->attributes))
            continue;
        const auto exempt = [&](const FunctionDecl& declaration) {
            for (const auto name : {"maybe_unused", "used", "retain", "constructor", "destructor",
                                    "operator", "alias"})
                if (declaration.attribute(name)) return true;
            return false;
        };
        if (std::any_of(program_.functions.begin(), program_.functions.end(), [&](const auto& other) {
                return same_function_entity(*function, *other) && exempt(*other);
            })) continue;
        library_ = false;
        warn(function->name_location.valid() ? function->name_location : function->location,
             Warning::UnusedFunction, "'" + function->name + "' defined but not used");
    }
}

// Static objects at file or namespace scope. A const one counts only in
// the input file itself, not in a header it includes, as in GCC.
void SourceWarnings::static_objects() {
    for (const auto& object : program_.objects) {
        if (object->linkage != Linkage::Static || object->literal || object->compound_literal ||
            object->name.starts_with('$') || object->lexical_function ||
            object->source_unit == program_.checker_library_unit)
            continue;
        if (referenced_.contains({object->source_unit, object->name, object->fresh.get()}) ||
            aliased(object->name, object->attributes))
            continue;
        if (std::any_of(program_.objects.begin(), program_.objects.end(), [&](const auto& other) {
                if (other->name != object->name || other->source_unit != object->source_unit) return false;
                for (const auto name : {"maybe_unused", "used", "retain", "alias", "address"})
                    if (has_attribute(other->attributes, name)) return true;
                return false;
            })) continue;
        auto element = object->type;
        while (element && element->kind == Type::Kind::Array) element = element->element;
        if (element && element->is_const && object->location.file) {
            const auto written = object->location.file->logical_location(object->location);
            if (written.file && written.file->path != object->location.file->path) continue;
        }
        library_ = false;
        warn(object->name_location.valid() ? object->name_location : object->location,
             Warning::UnusedVariable, "'" + object->name + "' defined but not used");
    }
}

namespace {

// The [[checker]] function that a check attribute of `function` names: a
// function visible where `function` is declared, or a checker shipped with
// the compiler, which $::format::NAME names.
FunctionDecl* checker_function(Program& program, const FunctionDecl& function,
                               const Attribute& attribute) {
    if (attribute.arguments.size() != 1) return nullptr;
    const auto& spelling = attribute.arguments.front();
    if (spelling.starts_with("$::")) {
        const auto* entry = find_core_expression_builtin(spelling);
        if (!entry || entry->kind != CoreBuiltinKind::Checker || program.checker_library_unit.empty())
            return nullptr;
        const auto name = fresh_identifier_name(*program.checker_library_namespace) + "::" + spelling.substr(3);
        for (auto* candidate : program.functions_named(name))
            if (candidate->source_unit == program.checker_library_unit &&
                candidate->attribute("checker")) return candidate;
        return nullptr;
    }
    return resolve_function(program, &function, NameUse(spelling, attribute.location),
        [](const FunctionDecl& candidate) { return candidate.attribute("checker") != nullptr; });
}

FunctionDecl* call_expander(Program& program, const FunctionDecl& declaration,
                            const Attribute& attribute) {
    if (attribute.arguments.size() != 1) return nullptr;
    return resolve_function(program, &declaration, NameUse(attribute.arguments.front(), attribute.location),
        [](const FunctionDecl& f) {
            return f.body && f.linkage == Linkage::Static && !f.variadic && f.generic_parameters.empty() &&
                f.parameters.size() == 1 && f.parameters[0].mode == ParameterMode::In &&
                f.parameters[0].type->kind == Type::Kind::CallSite && f.return_type->kind == Type::Kind::Tokens;
        });
}

} // namespace

// Each check attribute must name a [[checker]] function. The driver loads
// the shipped checkers only while -Wformat, which controls them, is on.
bool validate_check_attributes(Program& program, Diagnostics& diagnostics) {
    const auto errors = diagnostics.errors();
    for (const auto& function : program.functions)
        for (const auto& attribute : function->attributes) {
            if (attribute.name == "expand") {
                if (!call_expander(program, *function, attribute))
                    diagnostics.error(attribute.location,
                        "expand requires a static nongeneric call expander taking one 'in $::meta::call' "
                        "and returning $::meta::tokens");
                for (const auto* other : program.functions_named(function->name)) {
                    if (!same_function_entity(*function, *other)) continue;
                    const auto* expansion = other->attribute("expand");
                    if (expansion && expansion->arguments != attribute.arguments)
                        diagnostics.error(attribute.location, "declarations disagree on the call expander");
                }
            }
            if (attribute.name == "effects") {
                for (const auto* other : program.functions_named(function->name)) {
                    if (other == function.get() || !same_function_entity(*function, *other)) continue;
                    const auto* effects = other->attribute("effects");
                    if (effects && effects->arguments == attribute.arguments) continue;
                    diagnostics.error(attribute.location, "declarations of '" + function->name +
                        "' disagree on effects");
                    diagnostics.note(other->location, "other declaration is here");
                    break;
                }
            }
            if (attribute.name != "check" || attribute.arguments.size() != 1 ||
                checker_function(program, *function, attribute))
                continue;
            const auto* shipped = find_core_expression_builtin(attribute.arguments.front());
            if (shipped && shipped->kind == CoreBuiltinKind::Checker && program.checker_library_unit.empty())
                continue;
            diagnostics.error(attribute.location, "check requires the name of a [[checker]] function; '" +
                attribute.arguments.front() + "' is not one");
        }
    return diagnostics.errors() == errors;
}

namespace {

// The warning that controls a checker's diagnostics, if it names one.
std::optional<Warning> checker_warning(const FunctionDecl& checker) {
    const auto* attribute = checker.attribute("checker");
    if (!attribute || attribute->arguments.size() != 1) return std::nullopt;
    const auto name = decode_string_literal(attribute->arguments.front());
    return name ? find_warning(*name) : std::nullopt;
}

} // namespace

bool TypedWarnings::cast_warnings(const Diagnostics& diagnostics) {
    return diagnostics.enabled(Warning::PointerToIntCast) || diagnostics.enabled(Warning::IntToPointerCast) ||
        diagnostics.enabled(Warning::CastFunctionType);
}

// Whether a warning or a checker that may run needs the walk.
bool TypedWarnings::wanted(Program& program, const Diagnostics& diagnostics) {
    if (diagnostics.enabled(Warning::SignCompare) || conversions(diagnostics) ||
        cast_warnings(diagnostics) || diagnostics.enabled(Warning::MissingFieldInitializers) ||
        diagnostics.enabled(Warning::ArrayBounds) || diagnostics.enabled(Warning::ReturnType)) return true;
    for (const auto& function : program.functions)
        for (const auto& attribute : function->attributes) {
            if (attribute.name == "expand") return true;
            if (attribute.name != "check") continue;
            const auto* checker = checker_function(program, *function, attribute);
            const auto warning = checker ? checker_warning(*checker) : std::nullopt;
            if (checker && (!warning || diagnostics.enabled(*warning))) return true;
        }
    return false;
}

EvaluationTask<void> TypedWarnings::run_async() {
    if (!function_.body || !function_.generic_parameters.empty()) co_return;
    has_null_proofs_ = !evaluation_only(function_);
    library_ = !program_.checker_library_unit.empty() &&
        function_.source_unit == program_.checker_library_unit;
    for (const auto& parameter : function_.parameters)
        types_.local_types.emplace_back(name_key(parameter), parameter.type);
    for (const auto& attribute : function_.attributes)
        for (const auto& binding : attribute.variadic_bindings)
            types_.local_types.emplace_back(name_key(binding), binding.type);
    const bool nonreturning = function_entity_attribute(program_, function_, "noreturn");
    const auto warning = nonreturning ? Warning::InvalidNoreturn : Warning::ReturnType;
    const bool entry = no_caller(program_, function_);
    if (entry || (!library_ && diagnostics_.enabled(warning) &&
        (nonreturning || (!is_void_type(function_.return_type) && !function_.attribute("naked")))))
        end_.emplace(program_, function_);
    co_await statement_async(*function_.body);
    if (end_ && end_->reaches_end(*function_.body)) {
        if (entry) diagnostics_.error(function_.body->scope_end, "control reaches end of entry function");
        else warn(warning, function_.body->scope_end, nonreturning
            ? "control reaches end of noreturn function" : "control reaches end of non-void function");
    }
}

EvaluationTask<void> TypedWarnings::root_async(const Expr& expression, const TypePtr& destination,
                               std::vector<std::pair<NameKey, TypePtr>> locals) {
    library_ = !program_.checker_library_unit.empty() &&
        function_.source_unit == program_.checker_library_unit;
    types_.local_types = std::move(locals);
    co_await expression_async(expression);
    if (destination) co_await conversion_async(expression, destination);
}

EvaluationTask<void> TypedWarnings::root_casts_async(const Expr& expression, bool has_null_proofs,
                                      std::vector<std::pair<NameKey, TypePtr>> locals) {
    library_ = !program_.checker_library_unit.empty() &&
        function_.source_unit == program_.checker_library_unit;
    has_null_proofs_ = has_null_proofs;
    types_.local_types = std::move(locals);
    std::vector<const Expr*> casts;
    visit_source_expressions(&expression, [&](const Expr& node) {
        if (node.kind == Expr::Kind::Cast) casts.push_back(&node);
    });
    for (const auto* cast : casts) co_await cast_async(*cast);
}

bool TypedWarnings::conversions(const Diagnostics& diagnostics) {
    return diagnostics.enabled(Warning::Conversion) || diagnostics.enabled(Warning::SignConversion) ||
        diagnostics.enabled(Warning::FloatConversion) || diagnostics.enabled(Warning::EnumConversion);
}

TypePtr TypedWarnings::type(const Expr& expression, bool decay) {
    return infer_generic_actual(expression, &function_, program_, types_, decay, &memo_);
}

void TypedWarnings::warn(Warning warning, SourceLocation location, const std::string& message) {
    if (!library_) diagnostics_.warning(warning, location, message);
}

bool TypedWarnings::local(const Expr& name) const {
    const auto key = name_key(name);
    return std::any_of(types_.local_types.begin(), types_.local_types.end(),
        [&](const auto& entry) { return entry.first == key; });
}

// A constant the source writes: literals, enumerators, and layout
// queries combined by operators and casts, never a call, an object, or
// a local.
bool TypedWarnings::written_constant(const Expr& expression) {
    switch (expression.kind) {
    case Expr::Kind::Integer: case Expr::Kind::Character: case Expr::Kind::Floating:
    case Expr::Kind::Sizeof: case Expr::Kind::Alignof: case Expr::Kind::Offsetof:
        return true;
    case Expr::Kind::Parenthesized: case Expr::Kind::Cast:
        return expression.left && written_constant(*expression.left);
    case Expr::Kind::Unary:
        return expression.left && (expression.text == "-" || expression.text == "+" ||
            expression.text == "~" || expression.text == "!") && written_constant(*expression.left);
    case Expr::Kind::Binary:
        return expression.left && expression.right && expression.text != "index" &&
            expression.text != "member" && expression.text != "pointer_member" &&
            written_constant(*expression.left) && written_constant(*expression.right);
    case Expr::Kind::Conditional:
        return expression.left && expression.right && expression.third &&
            written_constant(*expression.left) && written_constant(*expression.right) &&
            written_constant(*expression.third);
    case Expr::Kind::Name:
        return !expression.text.starts_with("$::") && !local(expression) &&
            !resolve_object(program_, &function_, expression) &&
            !resolve_function(program_, &function_, expression,
                [](const FunctionDecl&) { return true; });
    default:
        return false;
    }
}

EvaluationTask<std::optional<EvalValue>> TypedWarnings::constant_async(const Expr& expression,
                                                   const TypePtr& destination) {
    if (!written_constant(expression)) co_return std::nullopt;
    std::ostringstream sink;
    Diagnostics quiet(sink);
    Evaluator evaluator(program_, quiet, &function_, function_.source_namespace);
    evaluator.resource_reporting(Evaluator::ResourceReporting::Speculative);
    if (destination && (is_integer(destination) || is_floating(destination))) {
        evaluator.push_source_types(types_.local_types);
        co_return co_await evaluator.required_scalar_initializer_async(expression, destination);
    }
    co_return co_await evaluator.required_scalar_with_types_async(expression, types_.local_types);
}

std::optional<Arithmetic> TypedWarnings::arithmetic(const TypePtr& type) const {
    return arithmetic_type(type, program_.address_bits);
}

// Whether every value of `source` is a value of `destination`.
bool TypedWarnings::holds(IntegerType destination, IntegerType source) {
    if (source.is_bool) return true;
    if (destination.is_signed == source.is_signed) return destination.bits >= source.bits;
    return destination.is_signed && destination.bits > source.bits;
}

// The warning, if any, for converting a value of type `source` to
// `target` when nothing is known about the value.
std::optional<Warning> TypedWarnings::unsafe_type(const Arithmetic& source, const Arithmetic& target) {
    if (!source.floating && source.integer.is_bool) return std::nullopt;
    if (!source.floating && !target.floating) {
        if (holds(target.integer, source.integer)) return std::nullopt;
        return target.integer.bits < source.integer.bits ? Warning::Conversion : Warning::SignConversion;
    }
    if (!source.floating)
        return source.integer.bits - (source.integer.is_signed ? 1U : 0U) <= target.precision
            ? std::nullopt : std::optional(Warning::Conversion);
    if (target.floating && target.rank >= source.rank) return std::nullopt;
    return Warning::FloatConversion;
}

bool TypedWarnings::constant_fits(const EvalValue& value, const Arithmetic& target) const {
    return cross::constant_fits(value, target, program_);
}

// The warning, if any, for converting `expression` to `target`, as GCC's
// conversion_warning decides: a comparison holds only 0 and 1; `a & k`
// with a constant `k` that fits holds no more than `k`; `|`, `^`, and
// `?:` are as safe as their operands; and arithmetic whose operands all
// fit, such as the sum of two u8 values stored in a u8, is not reported
// (GCC's -Warith-conversion, which Cross does not have).
EvaluationTask<std::optional<Warning>> TypedWarnings::unsafe_async(const Expr& expression, const Arithmetic& target) {
    const auto* node = &expression;
    while (node->kind == Expr::Kind::Parenthesized && node->left) node = node->left.get();
    const auto& operation = node->text;
    if ((node->kind == Expr::Kind::Unary && operation == "!") ||
        (node->kind == Expr::Kind::Binary && (operation == "<" || operation == "<=" || operation == ">" ||
         operation == ">=" || operation == "==" || operation == "!=" || operation == "&&" ||
         operation == "||")))
        co_return std::nullopt;
    if (const auto constant = co_await constant_async(*node)) {
        if (constant_fits(*constant, target)) co_return std::nullopt;
        const auto source = arithmetic(constant->type);
        co_return source ? unsafe_type(*source, target).value_or(Warning::Conversion) : Warning::Conversion;
    }
    if (node->kind == Expr::Kind::Binary && node->left && node->right &&
        (operation == "&" || operation == "|" || operation == "^")) {
        if (operation == "&")
            for (const auto* operand : {node->left.get(), node->right.get()})
                if (const auto constant = co_await constant_async(*operand)) {
                    const auto kind = arithmetic(constant->type);
                    if (kind && !kind->floating && !integer_negative(constant->integer, kind->integer) &&
                        constant_fits(*constant, target)) co_return std::nullopt;
                }
        if (const auto left = co_await unsafe_async(*node->left, target)) co_return left;
        co_return co_await unsafe_async(*node->right, target);
    }
    if (node->kind == Expr::Kind::Conditional && node->right && node->third) {
        if (const auto yes = co_await unsafe_async(*node->right, target)) co_return yes;
        co_return co_await unsafe_async(*node->third, target);
    }
    const auto source = arithmetic(type(*node));
    if (!source) co_return std::nullopt;
    const auto kind = unsafe_type(*source, target);
    if (!kind) co_return std::nullopt;
    std::vector<const Expr*> operands;
    if (node->kind == Expr::Kind::Binary && node->left && node->right &&
        (operation == "+" || operation == "-" || operation == "*" || operation == "/" || operation == "%"))
        operands = {node->left.get(), node->right.get()};
    else if (node->kind == Expr::Kind::Binary && node->left && (operation == "<<" || operation == ">>"))
        operands = {node->left.get()};
    else if (node->kind == Expr::Kind::Unary && node->left &&
             (operation == "-" || operation == "~" || operation == "++" || operation == "--" ||
              operation == "post++" || operation == "post--"))
        operands = {node->left.get()};
    if (operands.empty()) co_return kind;
    for (const auto* operand : operands) {
        if (const auto constant = co_await constant_async(*operand)) {
            if (!constant_fits(*constant, target)) co_return kind;
            continue;
        }
        const auto own = arithmetic(type(*operand));
        if (!own || unsafe_type(*own, target)) co_return kind;
    }
    co_return std::nullopt;
}

// Each brace level has its own designators, base, and positional cursor.
EvaluationTask<void> TypedWarnings::missing_fields_async(const Expr& list, const TypePtr& destination) {
    if (!destination || list.kind != Expr::Kind::AggregateInitializer ||
        (destination->kind != Type::Kind::Record && destination->kind != Type::Kind::Array)) co_return;
    std::size_t cursor{};
    bool positional = true;
    for (const auto& entry : list.initializer_entries) {
        if (entry.base) co_return;
        positional &= entry.designators.empty();
        auto child = initializer_entry_type(program_, destination, entry, cursor);
        if (entry.value && entry.value->kind == Expr::Kind::AggregateInitializer)
            co_await missing_fields_async(*entry.value, child);
    }
    if (!positional || !cursor || destination->kind != Type::Kind::Record) co_return;
    const auto record = program_.record_definition(destination->nominal_key());
    if (!record || record->is_union || record->attribute("exhaustive")) co_return;
    const RecordMemberDecl* first{};
    for (const auto& member : record->members) {
        if (!member.initialized()) continue;
        if (!first) first = &member;
        if (cursor) { --cursor; continue; }
        if (list.initializer_entries.size() == 1 && list.initializer_entries.front().value) {
            const auto* value = unbrace_initializer(*list.initializer_entries.front().value, first->type).value;
            if (value && is_scalar(first->type)) {
                const auto constant = co_await constant_async(*value, first->type);
                if (constant && !constant->truthy()) co_return;
            }
        }
        const auto field = member.name.empty() ? "anonymous embedded member" : "field '" + member.name + "'";
        diagnostics_.warning(Warning::MissingFieldInitializers, list.location,
                             "missing initializer for " + field + " of '" + type_name(destination) + "'");
        diagnostics_.note(member.name_location.valid() ? member.name_location : member.location,
                          field + " declared here");
        co_return;
    }
}

EvaluationTask<void> TypedWarnings::conversion_async(const Expr& value, const TypePtr& destination) {
    if (!library_ && value.kind == Expr::Kind::AggregateInitializer &&
        diagnostics_.enabled(Warning::MissingFieldInitializers))
        co_await missing_fields_async(value, destination);
    if (!conversions(diagnostics_)) co_return;
    if (value.kind == Expr::Kind::AggregateInitializer) {
        const auto* enclosed = unbrace_initializer(value, destination).value;
        if (!enclosed) co_return;
        if (enclosed != &value) {
            co_await conversion_async(*enclosed, destination);
        } else if (program_.evaluation_initializer_types) {
            const auto plan = co_await initializer_entry_types_async(program_, value, destination);
            if (plan.valid)
                for (const auto& [entry, type] : plan.items)
                    co_await conversion_async(*entry, type);
        }
        co_return;
    }
    const auto source_type = type(value);
    if (diagnostics_.enabled(Warning::EnumConversion) && enumeration(destination))
        co_await enumeration_async(value, destination);
    const auto source = arithmetic(source_type);
    const auto target = arithmetic(destination);
    if (!source || !target || (!target->floating && target->integer.is_bool) ||
        (!source->floating && source->integer.is_bool) || !unsafe_type(*source, *target)) co_return;
    const auto from = type_name(callable_parameter_type(source_type, ParameterMode::In));
    const auto to = type_name(callable_parameter_type(destination, ParameterMode::In));
    if (const auto constant = co_await constant_async(value)) {
        constant_conversion(*constant, *source, *target, value.location, from, to);
        co_return;
    }
    const auto kind = co_await unsafe_async(value, *target);
    if (!kind) co_return;
    if (*kind == Warning::SignConversion)
        warn(*kind, value.location, "conversion to '" + to + "' from '" + from +
             "' may change the sign of the result");
    else
        warn(*kind, value.location, "conversion from '" + from + "' to '" + to + "' may change value");
}

void TypedWarnings::constant_conversion(const EvalValue& constant, const Arithmetic& source, const Arithmetic& target,
                         SourceLocation location, const std::string& from, const std::string& to) {
    const auto changed = [&](Warning warning, const std::string& before, const std::string& after) {
        warn(warning, location, "conversion from '" + from + "' to '" + to + "' changes value from '" +
            before + "' to '" + after + "'");
    };
    const auto decimal = [](UInt128 value, IntegerType type) {
        if (!integer_negative(value, type)) return to_decimal(mask_to(value, type.bits));
        return "-" + to_decimal(mask_to(negate(value), type.bits));
    };
    if (!source.floating && !target.floating) {
        const auto value = mask_to(constant.integer, source.integer.bits);
        const auto converted = convert_integer(value, source.integer, target.integer);
        if (convert_integer(converted, target.integer, source.integer) == value &&
            integer_negative(converted, target.integer) == integer_negative(value, source.integer))
            return;
        // Only the sign changes when the magnitude fits the destination.
        const bool sign = integer_negative(value, source.integer) && !target.integer.is_signed &&
            convert_integer(convert_integer(value, source.integer, IntegerType{target.integer.bits, true}),
                            IntegerType{target.integer.bits, true}, source.integer) == value;
        changed(sign ? Warning::SignConversion : Warning::Conversion,
                decimal(value, source.integer), decimal(converted, target.integer));
        return;
    }
    floating::ExceptionSet raised{};
    if (!source.floating) {
        (void)floating::from_integer(mask_to(constant.integer, source.integer.bits), source.integer.bits,
                                     source.integer.is_signed, target.format, &raised);
        if (raised & floating::exception_set(floating::Exception::Inexact))
            warn(Warning::Conversion, location, "conversion from '" + from + "' to '" + to +
                "' changes the value of a constant");
        return;
    }
    if (!constant.floating) return;
    bool exact = true;
    if (target.floating) {
        (void)floating::convert(*constant.floating, target.format, program_.evaluation_layout.nan_encoding,
                                &raised);
        exact = !(raised & (floating::exception_set(floating::Exception::Inexact) |
                            floating::exception_set(floating::Exception::Overflow) |
                            floating::exception_set(floating::Exception::Underflow)));
    } else {
        const auto integer = floating::to_integer(*constant.floating, target.integer.bits,
                                                  target.integer.is_signed, &raised);
        exact = integer && !(raised & floating::exception_set(floating::Exception::Inexact));
    }
    if (!exact)
        warn(Warning::FloatConversion, location, "conversion from '" + from + "' to '" + to +
            "' changes the value of a constant");
}

bool TypedWarnings::enumeration(const TypePtr& type) {
    return type && type->kind == Type::Kind::Builtin && !type->nominal_name.empty();
}

// Whether `expression` has the enumeration type `wanted`, or starts from
// a value of it: `first + index`, `flags | bit`, `flags & ~bit`.
bool TypedWarnings::belongs(const Expr& expression, const TypePtr& wanted) {
    const auto own = named_enumeration(expression, [&](const Expr& node) { return type(node); });
    return own && own->nominal_key() == wanted->nominal_key();
}

// Whether `expression` may stand for a value of `wanted`. Zero may: it
// means none in most enumerations.
EvaluationTask<bool> TypedWarnings::stands_for_async(const Expr& expression, const TypePtr& wanted) {
    if (belongs(expression, wanted)) co_return true;
    if (enumeration(type(expression))) co_return false;
    const auto constant = co_await constant_async(expression);
    co_return constant && !constant->floating && !constant->truthy();
}

// Reports the parts of `value` that make a value of another type an
// enumerator without a cast.
EvaluationTask<void> TypedWarnings::enumeration_async(const Expr& value, const TypePtr& wanted) {
    const auto* node = &value;
    while (node->kind == Expr::Kind::Parenthesized && node->left) node = node->left.get();
    if (node->kind == Expr::Kind::Conditional && node->right && node->third) {
        co_await enumeration_async(*node->right, wanted);
        co_await enumeration_async(*node->third, wanted);
        co_return;
    }
    if (co_await stands_for_async(*node, wanted)) co_return;
    const auto own = type(*node);
    if (!arithmetic(own)) co_return;
    warn(Warning::EnumConversion, node->location, "implicit conversion from " + operand_name(own) + " to " +
        operand_name(wanted));
}

std::string TypedWarnings::operand_name(const TypePtr& type) {
    return "'" + type_name(callable_parameter_type(type, ParameterMode::In)) + "'";
}

// A variable of enumeration type compares with values of its type. An
// enumerator may also name the bound or the value of an integer.
EvaluationTask<void> TypedWarnings::enumeration_comparison_async(const Expr& left, const Expr& right, SourceLocation location) {
    const auto left_type = type(left), right_type = type(right);
    for (const auto& [wanted, own, other] : {std::tuple{left_type, &left, &right}, std::tuple{right_type, &right, &left}}) {
        if (!enumeration(wanted)) continue;
        const auto other_type = type(*other);
        if (!enumeration(other_type) && co_await constant_async(*own)) continue;
        if (!arithmetic(other_type) || co_await stands_for_async(*other, wanted)) continue;
        warn(Warning::EnumConversion, location, "comparison of " + operand_name(wanted) + " with " +
            operand_name(other_type));
        co_return;
    }
}

bool TypedWarnings::non_address_integer(const TypePtr& type) {
    return is_integer(type) && (!type->nominal_key().empty() ||
        (type->builtin != BuiltinType::Uptr && type->builtin != BuiltinType::Iptr));
}

EvaluationTask<bool> TypedWarnings::null_integer_async(const Expr& operand) {
    if (operand.evaluated_integer) co_return operand.evaluated_integer->value == UInt128{};
    if (has_null_proofs_) co_return false;
    // Reuse the source-constant proof where body validation has not
    // retained it on this expression.
    std::ostringstream sink;
    Diagnostics quiet(sink);
    Evaluator evaluator(program_, quiet, &function_, function_.source_namespace);
    evaluator.resource_reporting(Evaluator::ResourceReporting::Speculative);
    const auto value = co_await evaluator.probe_integer_async(operand, types_.local_types);
    co_return value && value->value == UInt128{};
}

bool TypedWarnings::generic_carrier_cast(const FunctionType& from, const FunctionType& to) {
    const auto automatic = [](const FunctionType& signature) {
        return !signature.variadic && signature.result_location.value_or("auto") == "auto" &&
            signature.stack_cleanup.value_or("caller") == "caller" && signature.clobbers.empty() &&
            std::ranges::all_of(signature.parameters, [](const ParameterDecl& parameter) {
                return parameter.location_name.value_or("auto") == "auto";
            });
    };
    return to.parameters.empty() && is_void_type(to.result) && from.abi == to.abi &&
        automatic(from) && automatic(to);
}

EvaluationTask<void> TypedWarnings::cast_async(const Expr& node) {
    if (library_ || !node.left || !node.type || !cast_warnings(diagnostics_)) co_return;
    const auto& to = node.type;
    const auto from = type(*node.left);
    if (!from) co_return;
    const bool from_pointer = from->kind == Type::Kind::Pointer;
    const bool to_pointer = to->kind == Type::Kind::Pointer;
    if (from_pointer && diagnostics_.enabled(Warning::PointerToIntCast) && non_address_integer(to)) {
        warn(Warning::PointerToIntCast, node.location, "cast from pointer to integer '" + type_name(to) +
             "' may depend on the target's pointer width. Use 'uptr' or 'iptr' for addresses");
    } else if (to_pointer && diagnostics_.enabled(Warning::IntToPointerCast) && non_address_integer(from)) {
        if (!(co_await null_integer_async(*node.left)))
            warn(Warning::IntToPointerCast, node.location, "cast from integer '" + type_name(from) +
                 "' to pointer may depend on the target's pointer width. Use 'uptr' or 'iptr' for addresses");
    } else if (from_pointer && to_pointer && diagnostics_.enabled(Warning::CastFunctionType) &&
               from->pointee && to->pointee && from->pointee->function && to->pointee->function &&
               compare_pointee(from->pointee, to->pointee) == PointeeCompatibility::Incompatible &&
               !generic_carrier_cast(*from->pointee->function, *to->pointee->function)) {
        warn(Warning::CastFunctionType, node.location, "cast between incompatible function pointer types '" +
             type_name(from) + "' and '" + type_name(to) + "'");
    }
}

// Whether `expression` is never negative: a constant that is not, a
// narrower unsigned value, or a bitwise AND with one.
EvaluationTask<bool> TypedWarnings::nonnegative_async(const Expr& expression) {
    const auto* node = &expression;
    while (node->kind == Expr::Kind::Parenthesized && node->left) node = node->left.get();
    if (const auto constant = co_await constant_async(*node)) {
        const auto kind = arithmetic(constant->type);
        co_return kind && !kind->floating && !integer_negative(constant->integer, kind->integer);
    }
    const auto own = arithmetic(type(*node));
    if (own && !own->floating && !own->integer.is_signed) co_return true;
    if (node->kind == Expr::Kind::Cast && node->left) {
        const auto inner = arithmetic(type(*node->left));
        if (own && inner && !inner->floating && holds(own->integer, inner->integer))
            co_return co_await nonnegative_async(*node->left);
        co_return false;
    }
    if (node->kind == Expr::Kind::Binary && node->left && node->right) {
        if (node->text == "&")
            co_return (co_await nonnegative_async(*node->left)) || (co_await nonnegative_async(*node->right));
        if (node->text == ">>" || node->text == "%" || node->text == "/")
            co_return (co_await nonnegative_async(*node->left)) &&
                (node->text == ">>" || co_await nonnegative_async(*node->right));
    }
    co_return false;
}

EvaluationTask<void> TypedWarnings::comparison_async(const Expr& node) {
    if (!node.left || !node.right) co_return;
    const auto& operation = node.text;
    if (operation != "<" && operation != "<=" && operation != ">" && operation != ">=" &&
        operation != "==" && operation != "!=") co_return;
    if (diagnostics_.enabled(Warning::EnumConversion))
        co_await enumeration_comparison_async(*node.left, *node.right, node.location);
    if (!diagnostics_.enabled(Warning::SignCompare)) co_return;
    const auto left_type = type(*node.left);
    const auto right_type = type(*node.right);
    const auto left = arithmetic(left_type);
    const auto right = arithmetic(right_type);
    if (!left || !right || left->floating || right->floating) co_return;
    const auto common = common_integer_type(left->integer, right->integer);
    const bool left_signed = left->integer.is_signed && !left->integer.is_bool;
    const bool right_signed = right->integer.is_signed && !right->integer.is_bool;
    if (common.is_signed || left_signed == right_signed) co_return;
    const auto& signed_operand = left_signed ? *node.left : *node.right;
    const auto& unsigned_operand = left_signed ? *node.right : *node.left;
    if (co_await nonnegative_async(signed_operand)) co_return;
    // As in GCC, an equality with an unsigned constant that the signed
    // version of the common type holds compares values.
    if (operation == "==" || operation == "!=")
        if (const auto constant = co_await constant_async(unsigned_operand)) {
            const auto kind = arithmetic(constant->type);
            if (kind && !kind->floating &&
                !bit(mask_to(constant->integer, kind->integer.bits), common.bits - 1)) co_return;
        }
    warn(Warning::SignCompare, node.location, "comparison of integer expressions of different "
        "signedness: '" + type_name(callable_parameter_type(left_type, ParameterMode::In)) + "' and '" +
        type_name(callable_parameter_type(right_type, ParameterMode::In)) + "'");
}

const Expr& TypedWarnings::unparenthesized(const Expr& expression) {
    const auto* node = &expression;
    while (node->kind == Expr::Kind::Parenthesized && node->left) node = node->left.get();
    return *node;
}

// A constant subscript outside its array, and one of the address of an
// object that is no array element, which has only element 0. `&` may
// take the address of the element past the end.
EvaluationTask<void> TypedWarnings::subscript_async(const Expr& node, bool addressed) {
    if (library_ || unselected_ || !node.left || !node.right ||
        !diagnostics_.enabled(Warning::ArrayBounds)) co_return;
    const auto& base = unparenthesized(*node.left);
    TypePtr object;
    if (base.kind == Expr::Kind::Unary && base.text == "&" && base.left) {
        const auto& operand = unparenthesized(*base.left);
        if (operand.kind == Expr::Kind::Name || (operand.kind == Expr::Kind::Binary &&
                (operand.text == "member" || operand.text == "pointer_member")))
            object = type(operand, false);
    }
    const auto array = object ? object : type(base, false);
    if (!array || (!object && (array->kind != Type::Kind::Array || !array->lanes))) co_return;
    const auto index = co_await constant_async(*node.right);
    const auto kind = index ? arithmetic(index->type) : std::nullopt;
    if (kind && !kind->floating) {
        const bool negative = integer_negative(index->integer, kind->integer);
        const auto value = mask_to(negative ? negate(index->integer) : index->integer, kind->integer.bits);
        const auto last = (object ? 1U : array->lanes) - (addressed ? 0U : 1U);
        if (!negative && value.high == 0 && value.low <= last) co_return;
        warn(Warning::ArrayBounds, node.right->location, "subscript " + std::string(negative ? "-" : "") +
            to_decimal(value) + " is outside the " + (object ? "single object of type '" : "bounds of '") +
            type_name(array) + "'");
    } else if (object) {
        warn(Warning::ArrayBounds, node.right->location, "a subscript other than 0 is outside the single "
            "object of type '" + type_name(array) + "'");
    }
}

// Whether a constant condition leaves a branch unselected: `taken` tells
// which truth value selects it.
EvaluationTask<bool> TypedWarnings::unselected_async(const Expr& condition, bool taken) {
    if (!diagnostics_.enabled(Warning::ArrayBounds)) co_return false;
    const auto constant = co_await constant_async(condition);
    co_return constant && !constant->pointer() && constant->truthy() != taken;
}

EvaluationTask<void> TypedWarnings::call_async(const Expr& call) {
    auto signature = call.left && conversions(diagnostics_) ? type(*call.left) : nullptr;
    if (signature && signature->kind == Type::Kind::Pointer) signature = signature->pointee;
    const auto* callable = signature && signature->kind == Type::Kind::Function
        ? signature->function.get() : nullptr;
    if (callable) {
        for (std::size_t index = 0; index < call.arguments.size() && index < callable->parameters.size();
             ++index)
            if (callable->parameters[index].mode == ParameterMode::In)
                co_await conversion_async(*call.arguments[index], callable->parameters[index].type);
    }
    if (!call.left || call.left->kind != Expr::Kind::Name || call.left->text.starts_with("$::") ||
        local(*call.left)) co_return;
    const auto* callee = resolve_function(program_, &function_, *call.left,
        [](const FunctionDecl&) { return true; });
    if (!callee) co_return;
    std::vector<FunctionDecl*> checkers;
    FunctionDecl* expander{};
    for (const auto* declaration : program_.functions_named(callee->name)) {
        if (!same_function_entity(*callee, *declaration)) continue;
        for (const auto& attribute : declaration->attributes) {
            if (attribute.name == "expand" && (!expander || declaration->source_unit == function_.source_unit))
                expander = call_expander(program_, *declaration, attribute);
            if (attribute.name != "check") continue;
            auto* checker = checker_function(program_, *declaration, attribute);
            if (checker && std::find(checkers.begin(), checkers.end(), checker) == checkers.end())
                checkers.push_back(checker);
        }
    }
    std::shared_ptr<CallSiteValue> site;
    for (auto* checker : checkers) {
        const auto warning = checker_warning(*checker);
        if (warning && !diagnostics_.enabled(*warning)) continue;
        if (!site) site = co_await call_site_async(call, *callee);
        co_await run_checker_async(*checker, site, warning);
        if (program_.evaluation_resource_errors != resources_) co_return;
    }
    if (!expander || diagnostics_.errors()) co_return;
    const auto path = checkers_.active.find(&function_);
    if (path != checkers_.active.end() && std::ranges::find(path->second, expander) != path->second.end())
        co_return;
    if (!site) site = co_await call_site_async(call, *callee);
    const auto identity = program_.evaluation_sources->next_expansion();
    for (std::size_t i = 0; i < call.arguments.size(); ++i) {
        auto fresh = std::make_shared<FreshIdentifier>();
        fresh->prefix = "argument";
        fresh->source_unit = function_.source_unit;
        fresh->ordinal = i + 1;
        fresh->expansion = identity;
        site->bindings.push_back(std::move(fresh));
    }
    auto tokens = co_await run_checker_async(*expander, site, std::nullopt);
    if (!tokens || tokens->empty()) co_return;
    co_await expand_async(call, *callee, *expander, *site, *tokens);
}

EvaluationTask<std::shared_ptr<CallSiteValue>> TypedWarnings::call_site_async(const Expr& call, const FunctionDecl& callee) {
    auto site = std::make_shared<CallSiteValue>();
    site->location = call.location;
    for (const auto& argument : call.arguments) {
        site->argument_types.push_back(callable_parameter_type(type(*argument), ParameterMode::In));
        site->argument_locations.push_back(argument->location);
        const auto* literal = argument.get();
        while ((literal->kind == Expr::Kind::Parenthesized || literal->kind == Expr::Kind::Cast) &&
               literal->left)
            literal = literal->left.get();
        std::optional<std::string> text;
        if (literal->kind == Expr::Kind::String)
            text = literal->rare->string_value.empty() ? decode_string_literal(literal->text)
                                                 : std::optional<std::string>(literal->rare->string_value);
        if (text) text->push_back('\0');
        site->argument_strings.push_back(std::move(text));
    }
    for (const auto& parameter : callee.parameters)
        site->parameter_types.push_back(callable_parameter_type(parameter.type, parameter.mode));
    site->variadic = callee.variadic;
    std::string abi;
    if (const auto* attribute = function_entity_attribute(program_, callee, "abi");
        attribute && attribute->arguments.size() == 1)
        abi = decode_string_literal(attribute->arguments.front()).value_or("");
    site->abi = program_.canonical_callable_abi
        ? program_.canonical_callable_abi(abi).value_or(abi) : abi;
    for (std::size_t i = 0; i < call.arguments.size(); ++i) {
        const auto destination = i < site->parameter_types.size() ? site->parameter_types[i]
                                                                 : site->argument_types[i];
        std::shared_ptr<const EvalValue> constant;
        if (destination && (is_integer(destination) || is_floating(destination)))
            if (auto value = co_await constant_async(*call.arguments[i], destination))
                constant = std::make_shared<EvalValue>(std::move(*value));
        site->constants.push_back(std::move(constant));
    }
    co_return site;
}

EvaluationTask<std::shared_ptr<const TokenSequence>> TypedWarnings::run_checker_async(const FunctionDecl& checker, std::shared_ptr<const CallSiteValue> site,
                                       std::optional<Warning> warning) {
    auto definition = checker.translation_context ? std::make_shared<SyntaxContext>(*checker.translation_context)
                                                  : std::make_shared<SyntaxContext>();
    definition->kind = SyntaxContext::Kind::DefinitionSite;
    definition->definition = checker.location;
    definition->invocation = site->location;
    definition->name_space = checker.source_namespace;
    definition->imports = checker.imports;
    auto& evaluators = checkers_.evaluators;
    const auto found = std::find_if(evaluators.begin(), evaluators.end(),
        [&](const auto& entry) { return entry.first == &checker; });
    Evaluator* evaluator{};
    if (found == evaluators.end()) {
        evaluators.emplace_back(&checker, std::make_unique<Evaluator>(program_, diagnostics_, &checker,
            checker.source_namespace, nullptr, nullptr, nullptr, definition, SyntaxParseCallback{},
            definition));
        evaluator = evaluators.back().second.get();
        evaluator->check_call(warning);
    } else {
        evaluator = found->second.get();
        evaluator->resume(definition);
    }
    EvalValue argument{UInt128{}, call_site_type()};
    argument.edit().call_site = site;
    const auto location = site->location;
    const auto errors = diagnostics_.errors();
    auto result = co_await evaluator->call_values_async(checker, {argument}, location);
    if (!result) {
        if (diagnostics_.errors() == errors) evaluator->diagnose(diagnostics_, location);
        diagnostics_.note(checker.location, "while checking this call with the checker '" + checker.name + "'");
    }
    evaluator->suspend();
    co_return result ? result->extra().tokens : nullptr;
}

EvaluationTask<void> TypedWarnings::expand_async(const Expr& call, const FunctionDecl& callee,
                                  const FunctionDecl& expander, const CallSiteValue& site,
                                  const TokenSequence& tokens) {
    // A private inline body provides parameter cells, conversions and
    // sequencing even when the expression drops or repeats a binding.
    auto body = std::make_unique<FunctionDecl>();
    body->name = callee.name + ".expand." + std::to_string(program_.functions.size());
    body->location = call.location;
    // A declaration in another unit may supply the expander. Quoted
    // names see that unit's private definitions, while the caller
    // needs group visibility of the generated name in that case.
    body->source_unit = expander.source_unit;
    body->source_namespace = expander.source_namespace;
    body->imports = expander.imports;
    body->linkage = body->source_unit == function_.source_unit ? Linkage::Static : Linkage::Group;
    body->inline_hint = true;
    body->return_type = callee.return_type;
    body->attributes.push_back({"always_inline", {}, call.location});
    for (std::size_t i = 0; i < site.bindings.size(); ++i) {
        ParameterDecl parameter;
        parameter.location = site.argument_locations[i];
        parameter.name = fresh_identifier_name(*site.bindings[i]);
        parameter.type = i < site.parameter_types.size() ? site.parameter_types[i] : site.argument_types[i];
        if (i < callee.parameters.size()) parameter.mode = callee.parameters[i].mode;
        body->parameters.push_back(std::move(parameter));
    }
    const auto before = diagnostics_.errors();
    std::unique_ptr<Expr> expression;
    if (program_.evaluation_sources && expander.translation_context &&
        expander.translation_context->parse_environment) {
        auto context = *expander.translation_context;
        context.invocation = call.location;
        expression = co_await Parser::parse_call_expression_async(tokens, context, *body,
            *program_.evaluation_sources, diagnostics_);
    }
    if (!expression || diagnostics_.errors() != before) {
        if (diagnostics_.errors() == before)
            diagnostics_.error(call.location, "call expander must produce one expression or no tokens");
        co_return;
    }
    GenericExpansionState scope;
    for (const auto& parameter : body->parameters)
        scope.local_types.emplace_back(name_key(parameter), parameter.type);
    const auto actual = infer_generic_actual(*expression, body.get(), program_, scope);
    if (actual && !same_type(callable_result_type(actual), callable_result_type(body->return_type))) {
        diagnostics_.error(call.location, "call expansion has a different result type");
        co_return;
    }
    body->body = std::make_unique<Statement>();
    body->body->kind = Statement::Kind::Compound;
    body->body->location = call.location;
    body->body->scope_end = call.location;
    auto result = std::make_unique<Statement>();
    result->kind = is_void_type(body->return_type) ? Statement::Kind::Expression : Statement::Kind::Return;
    result->location = call.location;
    result->expression = std::move(expression);
    body->body->statements.push_back(std::move(result));
    auto& path = checkers_.active[body.get()];
    if (const auto parent = checkers_.active.find(&function_); parent != checkers_.active.end())
        path = parent->second;
    path.push_back(&expander);
    call.left->text = body->name;
    call.left->name_context.reset();
    program_.functions.push_back(std::move(body));
    forget();
}

EvaluationTask<void> TypedWarnings::expression_async(const Expr& node) {
    if (node.kind == Expr::Kind::Quote) co_return;
    const bool addressed = addressed_ == &node;
    if (node.kind == Expr::Kind::Unary && node.text == "&" && node.left)
        addressed_ = &unparenthesized(*node.left);
    if (node.left) co_await expression_async(*node.left);
    const bool member = node.kind == Expr::Kind::Binary &&
        (node.text == "member" || node.text == "pointer_member");
    const bool selects = node.kind == Expr::Kind::Conditional ||
        (node.kind == Expr::Kind::Binary && (node.text == "&&" || node.text == "||"));
    const bool unselected = unselected_;
    if (node.right && !member) {
        unselected_ = unselected || (selects && co_await unselected_async(*node.left, node.text != "||"));
        co_await expression_async(*node.right);
    }
    if (node.third) {
        unselected_ = unselected || (selects && co_await unselected_async(*node.left, false));
        co_await expression_async(*node.third);
    }
    unselected_ = unselected;
    for (const auto& argument : node.arguments) co_await expression_async(*argument);
    for (const auto& entry : node.initializer_entries)
        if (entry.value) co_await expression_async(*entry.value);
    if (node.kind == Expr::Kind::Binary && node.text == "index") co_await subscript_async(node, addressed);
    else if (node.kind == Expr::Kind::Binary) co_await comparison_async(node);
    else if (node.kind == Expr::Kind::Cast) co_await cast_async(node);
    else if (node.kind == Expr::Kind::CompoundLiteral && node.left)
        co_await conversion_async(*node.left, node.type);
    else if (node.kind == Expr::Kind::Assign && node.left && node.right && conversions(diagnostics_)) {
        const auto destination = type(*node.left, false);
        if (node.text == "=") {
            co_await conversion_async(*node.right, destination);
        } else {
            // The stored value is the result of the promoted binary operation.
            Expr operation;
            operation.kind = Expr::Kind::Binary;
            operation.text = node.text.substr(0, node.text.size() - 1);
            operation.location = node.location;
            operation.left = clone_expr(*node.left);
            operation.right = clone_expr(*node.right);
            co_await conversion_async(operation, destination);
            forget();
        }
    }
    else if (node.kind == Expr::Kind::Call) co_await call_async(node);
}

EvaluationTask<void> TypedWarnings::statement_async(const Statement& node) {
    if (program_.evaluation_resource_errors != resources_) co_return;
    const auto saved = types_.local_types.size();
    const bool scoped = node.kind == Statement::Kind::Compound || node.kind == Statement::Kind::For;
    if (node.kind == Statement::Kind::For && node.first) co_await statement_async(*node.first);
    if (node.declaration) {
        const auto& declaration = *node.declaration;
        types_.local_types.emplace_back(name_key(declaration), declaration.type);
        forget();
        if (declaration.dynamic_array_bound) co_await expression_async(*declaration.dynamic_array_bound);
        if (declaration.initializer) {
            co_await expression_async(*declaration.initializer);
            co_await conversion_async(*declaration.initializer, declaration.type);
        }
    }
    if (node.expression) co_await expression_async(*node.expression);
    if (node.kind == Statement::Kind::Return && node.expression && function_.return_type)
        co_await conversion_async(*node.expression, function_.return_type);
    if (node.condition) co_await expression_async(*node.condition);
    if (end_) {
        const auto* selector = node.kind == Statement::Kind::Case ? node.expression.get() : node.condition.get();
        if (selector) {
            if (node.kind == Statement::Kind::Switch) end_->selector_type(*selector, type(*selector));
            if (const auto value = co_await constant_async(*selector)) end_->constant(*selector, *value);
        }
    }
    if (node.kind == Statement::Kind::Case && node.expression && !selectors_.empty() &&
        enumeration(selectors_.back()) && !(co_await stands_for_async(*node.expression, selectors_.back())))
        warn(Warning::EnumConversion, node.expression->location, "case value of type " +
            operand_name(type(*node.expression)) + " for " + operand_name(selectors_.back()));
    const bool selects = node.kind == Statement::Kind::Switch && node.condition &&
        diagnostics_.enabled(Warning::EnumConversion);
    if (selects) selectors_.push_back(type(*node.condition));
    for (const auto& increment : node.increments) co_await expression_async(*increment);
    for (const auto& child : node.statements) co_await statement_async(*child);
    const bool unselected = unselected_, branches = node.kind == Statement::Kind::If && node.condition;
    if (node.first && node.kind != Statement::Kind::For) {
        unselected_ = unselected || (branches && co_await unselected_async(*node.condition, true));
        co_await statement_async(*node.first);
    }
    if (node.second) {
        unselected_ = unselected || (branches && co_await unselected_async(*node.condition, false));
        co_await statement_async(*node.second);
    }
    unselected_ = unselected;
    if (selects) selectors_.pop_back();
    if (scoped) types_.local_types.resize(saved);
    forget();
}

} // namespace cross
