// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/diagnostic.hpp"
#include "common/compact.hpp"
#include "common/options.hpp"
#include "frontend/ast.hpp"
#include "frontend/effects.hpp"
#include "frontend/record_constraints.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace cross::hir {

struct TypeId {
    std::uint32_t value{};
    friend bool operator==(TypeId, TypeId) = default;
};

struct FunctionId {
    std::uint32_t value{};
    friend bool operator==(FunctionId, FunctionId) = default;
};

struct ObjectId {
    std::uint32_t value{};
    friend bool operator==(ObjectId, ObjectId) = default;
};

struct RecordId {
    std::uint32_t value{};
    friend bool operator==(RecordId, RecordId) = default;
};

struct LabelId {
    std::uint32_t value{};
    friend bool operator==(LabelId, LabelId) = default;
};

struct Parameter {
    SourceLocation location;
    std::string name;
    TypeId type;
    ParameterMode mode{ParameterMode::In};
    std::optional<std::string> physical_location;
    ValueBinding binding{};
};

struct FunctionSignature {
    TypeId result_type;
    std::vector<Parameter> parameters;
    AbiId abi;
    bool variadic{};
    std::optional<std::string> result_location;
    std::vector<std::string> clobbers;
    std::optional<std::string> stack_cleanup;
    friend bool operator==(const FunctionSignature& a,
                           const FunctionSignature& b) {
        if (a.result_type != b.result_type || a.abi != b.abi ||
            a.variadic != b.variadic ||
            a.result_location.value_or("auto") !=
                b.result_location.value_or("auto") ||
            a.clobbers != b.clobbers ||
            a.stack_cleanup.value_or("caller") !=
                b.stack_cleanup.value_or("caller") ||
            a.parameters.size() != b.parameters.size())
            return false;
        for (std::size_t index = 0; index < a.parameters.size(); ++index) {
            if (a.parameters[index].type != b.parameters[index].type ||
                a.parameters[index].mode != b.parameters[index].mode ||
                // An omitted endpoint and explicit auto are one interface.
                a.parameters[index].physical_location.value_or("auto") !=
                    b.parameters[index].physical_location.value_or("auto"))
                return false;
        }
        return true;
    }
};

struct Type {
    enum class Kind {
        Builtin,
        Pointer,
        Vector,
        Array,
        Record,
        Function
    } kind{Kind::Builtin};
    BuiltinType builtin{BuiltinType::Void};
    std::optional<TypeId> pointee;
    bool is_const{};
    bool is_volatile{};
    std::string nominal_name;
    std::optional<TypeId> element;
    std::uint32_t lanes{};
    bool scalable{};
    bool is_atomic{};
    std::optional<RecordId> record;
    BoxedOptional<FunctionSignature> function{};
    bool is_restrict{};
    // Accesses through this type may alias any effective type. Values convert
    // like the type without it.
    bool may_alias{};
    std::uint32_t address_space{};
    std::optional<ByteOrder> byte_order{};
    // Alignment requested by a typedef's `aligned`, or zero. It distinguishes
    // object layouts; values convert like the type without it.
    unsigned alignment{};
    std::shared_ptr<const NominalTypeIdentity> nominal_identity{};
    std::shared_ptr<const NominalArguments> nominal_arguments{};
    [[nodiscard]] NominalTypeKey nominal_key() const {
        return {nominal_name, nominal_identity, nominal_arguments};
    }
};

struct RecordMember {
    SourceLocation location;
    std::string name;
    TypeId type;
    std::uint64_t offset{};
    unsigned alignment{1};
    std::optional<unsigned> bit_width;
    // A bit-field is WIDTH bits from `bit_offset` up in the integer that the
    // `unit_bytes` bytes at `offset` hold; `first_bit` counts from the start
    // of the record in memory order.
    unsigned bit_offset{};
    unsigned unit_bytes{};
    std::uint64_t first_bit{};
    const Expr* pending_bit_width{};
    TypePtr pending_source_type{};
    bool packed{};
    bool aligned{};
    std::shared_ptr<const FreshIdentifier> fresh;
    bool embedded{};
    [[nodiscard]] MemberName member_name() const { return {name, fresh}; }
    // Initializers fill every member except an unnamed bit-field.
    [[nodiscard]] bool initialized() const { return !name.empty() || embedded; }
};

// A value whose type and place classify a record in calls.
struct RecordPart {
    TypeId type;
    std::uint64_t offset{};
    unsigned alignment{1};
    // It stands for bits, which no place misaligns.
    bool bits{};
};

// A member of an embedded record found by name from an enclosing record: its
// offset is from that record, its type carries the qualifiers of the embedded
// members on the way, and `path` holds the member indices leading to it.
struct PromotedMember {
    RecordMember member;
    std::vector<std::uint32_t> path;
    bool ambiguous{};
};

struct Record {
    std::optional<ByteOrder> byte_order{};
    RecordId id;
    NominalTypeKey source_key;
    SourceLocation location;
    std::string source_name;
    bool is_union{};
    bool complete{};
    bool packed{};
    bool alignment_complete{};
    unsigned explicit_alignment{1};
    std::uint64_t size{};
    unsigned alignment{1};
    std::vector<RecordMember> members;
    // An array without a bound that ends the structure. Its elements follow
    // the members from its offset on and are not part of the record, although
    // the first ones may lie in its final padding.
    std::optional<RecordMember> flexible;
    // Names promoted from embedded members, shallowest first wins.
    std::vector<PromotedMember> promoted;
    std::vector<const RecordDecl*> declarations;
    const RecordDecl* definition{};
    // Required-layout contexts may outlive the evaluator's active view scope.
    // The ordinary Program table is borrowed; private views carry ownership.
    std::shared_ptr<const RecordDecl> retained_definition;
};

// Byte offsets `start + k * stride` for each k below `count`.
struct OffsetRun {
    std::int64_t start{};
    std::uint64_t stride{};
    std::uint64_t count{1};
    friend bool operator==(const OffsetRun&, const OffsetRun&) = default;
};

// Where an object of `record` holds objects of records, itself included,
// as members and array elements at any depth: the offsets of each, by
// record id in order. A long list merges into one run that covers it.
// `loose` marks a record that holds a may_alias type at some depth.
struct RecordPlacement {
    RecordId record;
    std::uint64_t size{};
    bool loose{};
    std::vector<std::pair<std::uint32_t, std::vector<OffsetRun>>> held;
    [[nodiscard]] const std::vector<OffsetRun>* offsets(RecordId other) const;
};

// The records whose objects may share storage with an object of `record`:
// `record` itself, the records it holds and those that hold it, through
// members and array elements at any depth, and those that a member of a
// union holding it holds or is, other than the member through which it
// holds `record`. `records` holds their ids in order; `placement` is the
// record's, and `unions` the placements of the unions that hold it at any
// depth, in record order.
struct RecordSharing {
    RecordId record;
    std::vector<std::uint32_t> records;
    const RecordPlacement* placement{};
    std::vector<const RecordPlacement*> unions;
    [[nodiscard]] bool shares(RecordId other) const {
        return std::binary_search(records.begin(), records.end(), other.value);
    }
};

// The records that an object a definition names holds: `count` objects of
// `element`'s record from its start, `stride` bytes apart, or none.
struct DefinedRecords {
    const RecordPlacement* element{};
    std::uint64_t count{};
    std::uint64_t stride{};
    friend bool operator==(const DefinedRecords&, const DefinedRecords&) = default;
};

// Whether bytes [left_offset, left_offset + left_size) of an object of
// left.record and [right_offset, right_offset + right_size) of one of
// right.record may be the same bytes, where the two objects may overlap:
// as one object, one within the other at an offset that its placement
// gives, or both within one union. Bytes outside a record may be any.
[[nodiscard]] bool records_may_meet(const RecordSharing& left, std::uint64_t left_offset,
                                    std::uint64_t left_size, const RecordSharing& right,
                                    std::uint64_t right_offset, std::uint64_t right_size);
// Whether an object of record.record may lie within a defined object that
// holds `defined`, at an offset its placement gives, so that bytes
// [record_offset, record_offset + record_size) of it are among bytes
// [offset, offset + size) of the defined object. An unknown offset may
// meet wherever the record may lie.
[[nodiscard]] bool record_meets_defined(const RecordSharing& record,
                                        std::optional<std::uint64_t> record_offset,
                                        std::uint64_t record_size,
                                        const DefinedRecords& defined,
                                        std::optional<std::int64_t> offset, std::uint64_t size);

struct VariadicBinding {
    // A state of a record_address binding's record, at a byte offset.
    struct Field {
        AbiStateId state;
        TypeId type;
        std::uint32_t offset{};
    };

    SourceLocation location;
    std::string name;
    TypeId type;
    AbiStateId state;
    ValueBinding binding{};
    // Nonempty for a record_address state: the binding holds the address of
    // a frame record of record_bytes bytes that holds these states.
    std::vector<Field> fields;
    std::uint32_t record_bytes{};
    std::uint32_t record_alignment{1};
};

// A Discarded definition is one that nothing reachable references: it has no
// body and emits nothing.
enum class BodyOwnership { None, ManagedAst, ManagedMir, Discarded };
enum class AbiContract { Dynamic, Registered };
enum class FunctionTemperature { Normal, Hot, Cold };
enum class SymbolVisibility { Default, Hidden, Protected, Internal };

struct Function {
    const Subtarget* target_override{};
    [[nodiscard]] const Subtarget& processor(const Subtarget& base) const {
        return target_override ? *target_override : base;
    }
    std::optional<MemoryEffects> effects;
    [[nodiscard]] bool read_only() const {
        return effects && effects->writes.empty();
    }
    FunctionId id;
    SourceLocation location;
    std::string source_name;
    std::string linker_source_name{};
    std::string source_unit;
    // Command-line position of the source unit and, for a definition, its
    // ordinal among that unit's definitions; see label_stem.
    std::uint32_t unit_index{};
    std::uint32_t unit_ordinal{};
    // A compiler specialization of this function, emitted right after it.
    std::optional<FunctionId> clone_of;
    std::string link_symbol;
    // The `.N` suffix of `link_symbol`; see number_repeated_local_names.
    std::uint32_t link_ordinal{};
    // Recorded before local numbering and inherited by specializations.
    std::string line_identity{};
    Linkage linkage{Linkage::Group};
    TypeId result_type;
    std::vector<Parameter> parameters;
    std::optional<std::string> result_location;
    AbiId abi;
    AbiContract abi_contract{AbiContract::Registered};
    bool abi_explicit{};
    bool address_taken{};
    std::optional<std::string> section;
    unsigned minimum_alignment{1};
    SymbolVisibility visibility{SymbolVisibility::Default};
    bool explicit_visibility{};
    bool weak{};
    // An instance of a `global` generic: every group that uses it emits a
    // definition, and the linker keeps one.
    bool mergeable{};
    std::optional<std::string> alias_target;
    std::optional<std::string> weakref_target;
    // An address(N) entity has no symbol; references use this address.
    std::optional<std::uint64_t> fixed_address;
    FunctionTemperature temperature{FunctionTemperature::Normal};
    bool used{};
    bool retain{};
    bool no_stack_protector{};
    std::vector<std::string> no_sanitize;
    std::vector<std::string> clobbers;
    // Use the function's resolved registered ABI as the private interface.
    bool dynamic_registered_abi{};
    // A dynamic function's interface as its target's planner chose it for
    // its body: the register of each parameter, where empty names keep
    // those of its base ABI. Absent, the function keeps its base layout.
    std::optional<std::vector<std::string>> dynamic_registers;
    // The registers, among those its base ABI preserves, that a planned
    // dynamic function may change without restoring them.
    std::vector<std::string> dynamic_free;
    // Physical registers to save if allocation finds an actual clobber.
    std::vector<std::string> dynamic_save_if_written;
    // Cost of exposing an allocated register to callers, in save/restore
    // pairs per entry, scaled by branch_certain.
    std::vector<std::pair<std::string, std::uint64_t>> dynamic_save_budget;
    // Kept registers that retain their full width across narrower calls.
    std::vector<std::string> dynamic_keep_full;
    // The register in which a planned dynamic function returns the final
    // cell of each `out` or `inout` parameter, by parameter, where empty
    // names keep its channel. Such an `out` parameter receives nothing and
    // such an `inout` one its initial value in its dynamic register.
    std::vector<std::string> dynamic_outputs;
    // The `in` parameters, by parameter, that a planned dynamic function
    // does not read, which its callers then do not pass.
    std::vector<bool> dynamic_unread;
    // Narrow integer inputs promoted by every caller of a private body.
    std::vector<bool> dynamic_promoted;
    bool variadic{};
    std::vector<VariadicBinding> variadic_bindings;
    bool naked{};
    [[nodiscard]] bool noreturn() const;
    [[nodiscard]] bool returns_twice() const;
    // The definition's [[fp_exceptions]] behavior; none takes the options'.
    std::optional<floating::ExceptionBehavior> exception_behavior;
    BodyOwnership ownership{BodyOwnership::None};
    std::vector<LabelId> labels;
    std::vector<const FunctionDecl*> declarations;
    const FunctionDecl* definition{};
};

struct Label {
    LabelId id;
    FunctionId owner;
    SourceLocation location;
    std::string source_name;
    std::string qualified_name;
    std::string link_symbol;
    std::vector<const GlobalLabelDecl*> declarations;
    const Statement* definition{};
    bool is_global{};
    NameKey lookup_key;
    LabelBinding binding;
    // Code or static data of the group takes the label's address, so a
    // computed goto in its function can reach it.
    bool address_taken{};
    std::string linker_source_name{};
};

struct Object {
    ObjectId id;
    SourceLocation location;
    std::string source_name;
    std::string linker_source_name{};
    std::string source_unit;
    // Command-line position of the source unit.
    std::uint32_t unit_index{};
    std::string link_symbol;
    std::uint32_t link_ordinal{};
    Linkage linkage{Linkage::Group};
    TypeId type;
    std::optional<std::string> section;
    // An entry of a [[constructor]] or [[destructor]] table, in `section`.
    bool table_entry{};
    unsigned minimum_alignment{1};
    SymbolVisibility visibility{SymbolVisibility::Default};
    bool explicit_visibility{};
    bool weak{};
    std::optional<std::string> alias_target;
    std::optional<std::string> weakref_target;
    // An address(N) entity has no symbol; references use this address.
    std::optional<std::uint64_t> fixed_address;
    bool is_thread_local{};
    std::string tls_model;
    // A constant the compiler created for a literal.
    bool literal{};
    // The selected data_base entry (an index in CompilerOptions::data_bases)
    // through whose base register code reaches the object.
    std::optional<std::uint32_t> data_base;
    // Removed after optimization: no emitted code reads it and nothing
    // else names it, so it has no storage.
    bool discarded{};
    bool provides_storage{};
    // Only managed bodies of the group name it: no initializer, raw body,
    // section, symbol of another file, or alias leads to it. An initializer
    // that a later pass creates ends this for the objects that it names.
    bool managed_only{};
    std::vector<const ObjectDecl*> declarations;
    const ObjectDecl* definition{};

    [[nodiscard]] bool function_local_static() const {
        return definition && definition->lexical_function && !literal && !fixed_address;
    }
};

// A native job can check that every entity lookup was among the facts
// included in its key. Other jobs on the same module have their own scope.
struct EntityReads {
    const std::set<std::uint32_t>& functions;
    const std::set<std::uint32_t>& objects;
    bool outside{};
    const std::set<std::uint32_t>* labels{};
    static inline thread_local EntityReads* active{};
    static void check_function(std::uint32_t id) {
        if (active && !active->functions.contains(id)) active->outside = true;
    }
    static void check_object(std::uint32_t id) {
        if (active && !active->objects.contains(id)) active->outside = true;
    }
    static void check_label(std::uint32_t id) {
        if (active && active->labels && !active->labels->contains(id)) active->outside = true;
    }
};

class Module {
public:
    // Index the settled types for workers. A body asking for a new type
    // can be retried in order to give it the same ID as serial lowering.
    struct NewType {};
    class ExistingTypes {
    public:
        explicit ExistingTypes(Module& module);
        ~ExistingTypes() { module_.existing_types_only_ = false; }
        ExistingTypes(const ExistingTypes&) = delete;
        ExistingTypes& operator=(const ExistingTypes&) = delete;

    private:
        Module& module_;
    };
    [[nodiscard]] const Type& type(TypeId id) const { return types.at(id.value); }
    [[nodiscard]] std::optional<TypeId> builtin(BuiltinType kind) const;
    [[nodiscard]] TypeId intern_type(const TypePtr& source);
    [[nodiscard]] TypeId function_type(FunctionSignature signature);
    [[nodiscard]] TypeId pointer_to(TypeId pointee);
    [[nodiscard]] TypeId pointer_to(TypeId pointee, std::uint32_t address_space);
    [[nodiscard]] TypeId without_top_level_const(TypeId type);
    [[nodiscard]] TypeId without_alignment(TypeId type);
    // The type with may_alias removed at every pointer and element level.
    [[nodiscard]] TypeId without_may_alias(TypeId type);
    TypeId with_byte_order(TypeId id, std::optional<ByteOrder> order);
    [[nodiscard]] TypeId unqualified(TypeId type);
    [[nodiscard]] TypeId add_qualifiers(TypeId type, bool is_const,
                                        bool is_volatile, bool may_alias = false);
    [[nodiscard]] TypeId vector_of(TypeId element, std::uint32_t lanes,
                                   bool scalable = false);
    [[nodiscard]] TypeId array_of(TypeId element, std::uint32_t elements);
    [[nodiscard]] std::optional<TypeId> common_pointer_type(TypeId left, TypeId right,
                                                           const AddressSpaceJoin& spaces = {});
    [[nodiscard]] const Record& record(RecordId id) const {
        return records.at(id.value);
    }
    [[nodiscard]] Record& record(RecordId id) { return records.at(id.value); }
    [[nodiscard]] const Record* record(const NominalTypeKey& key) const;
    // A direct member or flexible array, else an unambiguous promoted member.
    [[nodiscard]] const RecordMember* member(RecordId record,
                                             const MemberName& name) const;
    [[nodiscard]] const PromotedMember* promoted_member(RecordId record,
                                                        const MemberName& name) const;
    // Fill a record's promoted names once its members and the records they
    // embed are known.
    void promote_members(RecordId record);
    // The records whose objects may share storage with an object of
    // `record`, computed on first use.
    [[nodiscard]] const RecordSharing& record_sharing(RecordId record,
                                                      const TargetInfo& target) const;
    // Where an object of `record` holds objects of records, computed on
    // first use.
    [[nodiscard]] const RecordPlacement& record_placement(RecordId record,
                                                          const TargetInfo& target) const;
    // The records that an object of `type` holds, for an object that a
    // definition names; none for a type that is or holds a may_alias type.
    [[nodiscard]] std::optional<DefinedRecords> defined_records(TypeId type,
                                                                const TargetInfo& target) const;
    [[nodiscard]] const Function& function(FunctionId id) const {
        EntityReads::check_function(id.value);
        return functions.at(id.value);
    }
    [[nodiscard]] Function& function(FunctionId id) {
        EntityReads::check_function(id.value);
        return functions.at(id.value);
    }
    [[nodiscard]] const Function* function(const FunctionDecl& declaration) const;
    [[nodiscard]] const Object* object(const ObjectDecl& declaration) const;
    [[nodiscard]] const Object& object(ObjectId id) const {
        EntityReads::check_object(id.value);
        return objects.at(id.value);
    }
    [[nodiscard]] const Label& label(LabelId id) const {
        EntityReads::check_label(id.value);
        return labels.at(id.value);
    }
    [[nodiscard]] const Label* label(FunctionId function, NameUse name) const;
    [[nodiscard]] const Label* label(FunctionId function, const Statement& definition) const;
    [[nodiscard]] const Label* label(const LabelAddressConstant& address) const;
    [[nodiscard]] const Label* global_label(std::string_view qualified_name) const;
    // The functions and objects of a source name, in order of their IDs.
    [[nodiscard]] std::span<const std::uint32_t> functions_named(std::string_view name) const;
    [[nodiscard]] std::span<const std::uint32_t> objects_named(std::string_view name) const;
    // Lookups fill the indexes, except in a module that threads share: it has
    // them filled before, and after an entity is added.
    void index_names() const;

    // Canonical pointer-sized language modes for this compilation.  Keeping
    // the selected ABI width on HIR prevents the middle end from silently
    // assuming x86-64 when a 32-bit or capability-oriented target is added.
    unsigned address_bits{64};
    // The compilation ABI's limits on the natural alignment of scalars and
    // of vectors, in bytes; zero keeps the target's.
    unsigned natural_alignment_limit{};
    unsigned vector_alignment_limit{};
    // Group-wide, even when an individual function has no matching samples.
    bool has_sample_profile{};
    // Private layout facts may be reused only in this exact prepared graph.
    std::shared_ptr<const EvaluationLayoutScopeIdentity> evaluation_layout_scope;
    AbiId default_abi;
    // Source spelling is resolved only at the AST-to-HIR interning boundary.
    std::unordered_map<std::string, AbiId> abi_names;
    // A deque, so references to types stay valid while new ones are interned.
    std::deque<Type> types;
    // Interned type IDs by a hash of kind, links and extent. Filled lazily, so
    // types appended to `types` directly are found as well.
    mutable std::unordered_map<std::size_t, std::vector<std::uint32_t>> type_index;
    mutable std::size_t indexed_types{};
    std::vector<Record> records;
    std::vector<Function> functions;
    std::vector<Object> objects;
    std::vector<Label> labels;
    // Named sections that hold a retained function. A section is one input
    // to a linker, so each of its pieces carries the retention flag.
    std::set<std::string> retained_code_sections;
    // The first identity of the patch sites, whose labels several compilation
    // groups in one object number apart.
    std::uint32_t first_patch_identity{};
    struct NameIndex {
        struct Hash {
            using is_transparent = void;
            std::size_t operator()(std::string_view name) const { return std::hash<std::string_view>{}(name); }
        };
        std::unordered_map<std::string, std::vector<std::uint32_t>, Hash, std::equal_to<>> ids;
        std::size_t count{};
    };
    mutable NameIndex function_names, object_names;
    std::unordered_map<const FunctionDecl*, FunctionId> function_ids;
    std::unordered_map<const ObjectDecl*, ObjectId> object_ids;
    std::unordered_map<NominalTypeKey, RecordId, NominalTypeKeyHash> record_ids;
    std::array<std::unordered_map<NominalTypeKey, RecordId, NominalTypeKeyHash>, 2> ordered_record_ids;
    // Set before code generation publishes this module to workers.
    std::shared_ptr<std::recursive_mutex> alias_cache_mutex;
    // record_sharing's state: the records whose members hold each record,
    // built for `holder_count` records, and the results by record. A record
    // added later rebuilds them; results already handed out stay alive.
    mutable std::vector<std::vector<std::uint32_t>> record_holders;
    mutable std::size_t holder_count{};
    mutable std::vector<std::shared_ptr<const RecordSharing>> record_sharings;
    mutable std::vector<std::shared_ptr<const RecordSharing>> earlier_sharings;
    // record_placement's and defined_records' results, by record and type.
    mutable std::vector<std::shared_ptr<const RecordPlacement>> record_placements;
    mutable std::unordered_map<std::uint32_t, std::optional<DefinedRecords>> defined_types;

private:
    void require_type_insertion() const;
    TypeId append_type(Type&& type);
    bool existing_types_only_{};
};

unsigned pointer_bits(const Module& module, std::uint32_t address_space);
// The bits of a value of the type, or 0 for void and a type without a fixed
// size.
[[nodiscard]] unsigned type_bits(const Module& module, TypeId id);
[[nodiscard]] bool is_void(const Module& module, TypeId id);
[[nodiscard]] bool is_floating(const Module& module, TypeId id);
[[nodiscard]] bool is_signed_integer(const Module& module, TypeId id);
// Whether an object of the type is const, also as an array of const elements.
[[nodiscard]] bool is_const_storage(const Module& module, TypeId id);
Module build(Program& program, const CompilerOptions& options,
             const TargetInfo& target, Diagnostics& diagnostics);
ContinuationTask<Module> build_async(Program& program, const CompilerOptions& options,
             const TargetInfo& target, Diagnostics& diagnostics);
// Target layout and entity metadata for required constants before generic
// bodies have been instantiated. Template declarations are deliberately absent.
// An outer array bound inferred from an initializer may still be pending;
// it has no size in this temporary view and is required by final HIR instead.
Module build_constant_context(Program& program, const CompilerOptions& options,
                              const TargetInfo& target, Diagnostics& diagnostics);
struct ConstantContextProofs {
    bool reusable{true};
    // Literal probes still consume the active evaluator's source budget.
    std::vector<std::shared_ptr<const Expr>> literals;
};
ContinuationTask<Module> build_constant_context_async(Program& program, const CompilerOptions& options,
                              const TargetInfo& target, Diagnostics& diagnostics,
                              ConstantContextProofs* proofs = nullptr);
// Early nominal layout without validating objects whose inferred bounds may
// still be materialized by translation-time evaluation.
Module build_record_layout_context(Program& program, const CompilerOptions& options,
                                   const TargetInfo& target, Diagnostics& diagnostics);
ContinuationTask<Module> build_record_layout_context_async(Program& program, const CompilerOptions& options,
                                   const TargetInfo& target, Diagnostics& diagnostics);
// Reuse a settled layout only when all by-value records are complete and have
// the same active definition owners. Private records additionally require the
// exact non-null evaluation layout scope; nominal identity alone is insufficient.
// Callers retain one resolved target/model and a prepared source graph.
bool layout_view_covers(const Module& module, const Program& program, const TypePtr& type);
// Demand-driven view for an early required query. Only the requested type and
// its layout dependencies are completed; unrelated declarations stay lazy.
Module build_required_layout_context(Program& program, const CompilerOptions& options,
                                     const TargetInfo& target, Diagnostics& diagnostics,
                                     const TypePtr& type,
                                     EvaluationLayoutKind kind = EvaluationLayoutKind::Complete);
ContinuationTask<Module> build_required_layout_context_async(Program& program, const CompilerOptions& options,
                                     const TargetInfo& target, Diagnostics& diagnostics,
                                     TypePtr type,
                                     EvaluationLayoutKind kind = EvaluationLayoutKind::Complete);
// Extends `seed`, a view built earlier for this Program and target; the record
// table must not have changed since. In the seed's exact non-null evaluation
// layout scope, a complete record keeps its layout while its definition owner
// is unchanged; its members' owners are not resolved again. A seed from
// another scope is discarded. `proofs` keeps structural checks across views.
ContinuationTask<Module> build_required_layout_context_async(Program& program, const CompilerOptions& options,
                                     const TargetInfo& target, Diagnostics& diagnostics,
                                     TypePtr type, EvaluationLayoutKind kind,
                                     Module seed, RecordSourceProofs& proofs);
// layout_view_covers for such a view: a complete record whose owner matches
// covers its members, which were completed with it in that view.
bool extended_layout_view_covers(const Module& module, const Program& program, const TypePtr& type);
bool validate_source_target_types(Program& program,
                                    const CompilerOptions& options,
                                    const TargetInfo& target,
                                    Diagnostics& diagnostics);
// A manual interface places its result or a parameter itself. Its targets copy
// `out`/`inout` cells to the caller; every other managed function copies them
// out in MIR through the transport pointer.
[[nodiscard]] bool manual_interface(const Function& function);
[[nodiscard]] bool manual_interface(const FunctionSignature& signature);
// No abi attribute supplies a base: every parameter and a non-void result
// have a manual location.
[[nodiscard]] bool fully_custom(const Module& module, const Function& function);
[[nodiscard]] std::optional<FunctionSignature>
call_signature(const Module& module, std::optional<FunctionId> direct,
               std::optional<TypeId> indirect);
// Callable identity, which ignores what qualifies only a parameter's own cell
// (the top-level const of an `in` parameter and any requested alignment) and
// a result's requested alignment.
[[nodiscard]] bool same_interface(const Module& module, const FunctionSignature& left,
                                  const FunctionSignature& right);
// Whether a call through the function type `type` has the function's interface.
[[nodiscard]] bool callable_as(const Module& module, FunctionId function, TypeId type);
[[nodiscard]] bool compatible_label_transfer(const Module& module, FunctionId source, const Label& target,
                                             std::string* reason = nullptr);
// Whether two types are the same for callable identity: may_alias is ignored
// at every level and a top-level typedef alignment request is ignored.
[[nodiscard]] bool same_callable_type(const Module& module, TypeId left, TypeId right);
// An observable entry address uses its stable interface, never a private
// dynamically selected transport: unfixed parts of a manual interface take
// the function's registered ABI.
void stabilize_function_address(Module& module, FunctionId function);
// The register that the registered ABI of a function gives each parameter
// and then its result, none for an endpoint that it places otherwise.
using AbiEndpoints = std::function<std::vector<std::optional<std::string>>(const Function&)>;
// Checks the declarations of each naked function against its interface, on
// a target that places its automatic endpoints where its ABI does.
void check_naked_declarations(const Module& module, const Subtarget& subtarget,
                              const AbiEndpoints& endpoints, Diagnostics& diagnostics);
// A label is a code address, not a callable entry or an ABI adapter request.
// Preserve the owner's canonical body and its explicit endpoint contract, and
// mark the label as a computed-goto target.
bool stabilize_label_address(Module& module, LabelId label,
                             SourceLocation location, Diagnostics& diagnostics);
// The stem of a function's internal assembly labels. It names the function by
// its unit position, so one unit's labels never depend on another unit.
[[nodiscard]] std::string label_stem(const Function& function);
// The assembler-local symbol of a label that is not global.
[[nodiscard]] std::string local_label_symbol(const Module& module, const Label& label,
                                             std::string_view prefix = ".L");
// A mangling's `local` rule may give local definitions of several source
// units, or a local and another definition, one name: in the order of the
// modules that one output joins, each repeat takes the first free `.N`
// suffix, as C compilers number repeated local statics.
void number_repeated_local_names(std::span<Module* const> modules, const CompilerOptions& options);
// Whether `left` is emitted before `right`: by unit and definition, each
// clone right after the function it specializes.
[[nodiscard]] bool emitted_before(const Module& module, FunctionId left, FunctionId right);
[[nodiscard]] std::string type_name(const Module& module, TypeId type);
// Storage of an object of the type: its natural layout with the alignment the
// type requests, which may lower it, and the size rounded up to that alignment.
[[nodiscard]] std::optional<std::uint64_t>
layout_size(const Module& module, TypeId type, const TargetInfo& target);
// The members of a record, with one part for the bit-fields of a unit and
// one for each byte of packed bit-fields, whose type would take in others.
[[nodiscard]] std::vector<RecordPart>
record_parts(const Module& module, const Record& record, const TargetInfo& target);
// Prepared AST types share the same storage contract.
[[nodiscard]] std::optional<std::uint64_t>
layout_size(const Module& module, const TypePtr& type, const TargetInfo& target);
[[nodiscard]] std::optional<std::uint64_t>
layout_alignment(const Module& module, TypeId type,
                 const TargetInfo& target);
// The layout without the type's own request, which values of the type and
// their ABI transport use. Members and elements keep their requests.
[[nodiscard]] std::optional<std::uint64_t>
natural_size(const Module& module, TypeId type, const TargetInfo& target);
[[nodiscard]] std::optional<std::uint64_t>
natural_alignment(const Module& module, TypeId type, const TargetInfo& target);
// The largest alignment requested by the type or its array elements; packing
// never lowers a member below it.
[[nodiscard]] unsigned requested_alignment(const Module& module, TypeId type);
// The offset in record `outer` of its embedded member of record `inner` at
// the shallowest depth that has one, if exactly one is there.
[[nodiscard]] std::optional<std::uint64_t>
embedded_member_offset(const Module& module, RecordId outer, RecordId inner);
// Naturally aligned scalar capability shared by required evaluation and MIR.
// Concrete access alignment/address-space checks remain in target lowering.
[[nodiscard]] const AtomicWidthEntry* lock_free_atomic_width(
    const Module& module, TypeId type, const TargetInfo& target, const Subtarget& subtarget);
[[nodiscard]] bool lock_free_atomic_type(const Module& module, TypeId type,
                                        const TargetInfo& target,
                                        const Subtarget& subtarget);

} // namespace cross::hir
