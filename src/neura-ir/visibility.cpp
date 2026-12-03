#include "visibility.hpp"

#include "attributes.hpp"
#include "host_binding.hpp"

#include <algorithm>
#include <string>

namespace neura {

bool internal_library_path(std::string_view path) {
    std::size_t start = 0;
    for (;;) {
        const auto end = path.find('/', start);
        if (end == std::string_view::npos) return path.substr(start) == "internal.nra";
        if (path.substr(start, end - start) == "internal") return true;
        start = end + 1;
    }
}

bool library_declaration(const IrProgram& program, SymbolId id) {
    if (id >= program.symbols.size()) return false;
    const auto file = source_file(program, id);
    return file != no_symbol && !program.symbols[file].library_path.empty();
}

LibraryVisibility::LibraryVisibility(const IrProgram& program)
    : program_(program), aliased_(program.symbols.size()), states_(program.symbols.size(), State::Unknown) {
    for (const auto& instance : program.instances) instances_.emplace(instance.instance, &instance);
    // An exported alias makes the declaration it names visible when the alias
    // itself is; an alias can name a declaration that another alias makes
    // visible, so this repeats until nothing changes.
    for (bool changed = true; changed;) {
        changed = false;
        for (SymbolId id = 0; id < program.symbols.size(); ++id) {
            const auto& item = program.symbols[id];
            if (item.kind != SymbolKind::Alias || !library_declaration(program, id)) continue;
            const auto target = item.type.symbol;
            if (target >= program.symbols.size() || aliased_[target] || internal(id)) continue;
            aliased_[target] = true;
            changed = true;
            std::ranges::fill(states_, State::Unknown);
        }
    }
}

bool LibraryVisibility::internal(SymbolId id) const {
    if (id >= program_.symbols.size()) return false;
    if (id >= states_.size()) return compute(id);
    if (states_[id] == State::Visible) return false;
    if (states_[id] == State::Internal) return true;
    // A cycle through instance arguments cannot make a declaration visible.
    if (states_[id] == State::Visiting) return true;
    states_[id] = State::Visiting;
    const bool result = compute(id);
    states_[id] = result ? State::Internal : State::Visible;
    return result;
}

bool LibraryVisibility::internal(const IrType& type) const {
    if ((type.kind == TypeKind::Object || type.kind == TypeKind::Enum) && internal(type.symbol)) return true;
    return std::ranges::any_of(type.arguments, [&](const IrType& part) { return internal(part); });
}

bool LibraryVisibility::compute(SymbolId id) const {
    if (const auto found = instances_.find(id); found != instances_.end()) {
        if (internal(found->second->generic)) return true;
        return std::ranges::any_of(found->second->arguments, [&](const IrType& part) { return internal(part); });
    }
    return declared_internal(id);
}

bool LibraryVisibility::declared_internal(SymbolId id) const {
    const auto file = source_file(program_, id);
    if (file == no_symbol) return false;
    const auto& path = program_.symbols[file].library_path;
    if (path.empty()) return false;
    for (auto scope = id; scope < program_.symbols.size() && scope != file; scope = program_.symbols[scope].owner) {
        if (scope < aliased_.size() && aliased_[scope]) return false;
        const auto& item = program_.symbols[scope];
        if (is_static_scope(item)) continue;
        if (item.kind == SymbolKind::Variant || item.kind == SymbolKind::Parameter ||
            item.kind == SymbolKind::Local || item.kind == SymbolKind::TypeParameter)
            continue;
        if (!item.exported) return true;
    }
    return internal_library_path(path);
}

} // namespace neura

namespace neura {
namespace {

class VisibilityCheck {
public:
    explicit VisibilityCheck(const IrProgram& program) : program_(program), visibility_(program) {}

    std::vector<VerificationIssue> run() {
        for (const auto& body : program_.bodies) {
            if (library_declaration(program_, body.owner)) continue;
            for (const auto& node : body.instructions) visit(node);
        }
        for (const auto& constant : program_.static_constants) {
            if (library_declaration(program_, constant.field)) continue;
            visit(constant.value);
        }
        for (SymbolId id = 0; id < program_.symbols.size(); ++id) {
            if (source_file(program_, id) == no_symbol || library_declaration(program_, id)) continue;
            check_declaration(id);
        }
        return std::move(issues_);
    }

private:
    const IrProgram& program_;
    LibraryVisibility visibility_;
    std::vector<VerificationIssue> issues_;
    // The identity locals of the enclosing scope blocks.
    std::vector<SymbolId> scopes_;

    const IrSymbol& symbol(SymbolId id) const { return program_.symbols[id]; }
    bool valid(SymbolId id) const { return id < program_.symbols.size(); }

    std::string qualified(SymbolId id) const {
        std::string name = symbol(id).name;
        for (auto owner = symbol(id).owner; valid(owner) && symbol(owner).kind != SymbolKind::File;
             owner = symbol(owner).owner)
            if (!is_static_scope(symbol(owner))) name = symbol(owner).name + "." + name;
        return name;
    }

    std::string library_file(SymbolId id) const {
        const auto file = source_file(program_, id);
        return file == no_symbol ? std::string() : symbol(file).library_path;
    }

    void report(const Span& span, SymbolId target, std::string_view what) {
        issues_.push_back({span, std::string(what) + " library-internal '" + qualified(target) + "' of " +
                                     library_file(target) + " outside the standard library"});
    }

    // A non-static field or method of a class or interface.
    bool member(SymbolId id) const {
        const auto& item = symbol(id);
        if (item.kind != SymbolKind::Function && item.kind != SymbolKind::Field) return false;
        if (!valid(item.owner)) return false;
        const auto kind = symbol(item.owner).kind;
        return kind == SymbolKind::Class || kind == SymbolKind::Interface;
    }

    // The library-internal declaration `type` mentions, or no_symbol.
    SymbolId internal_in(const IrType& type) const {
        if ((type.kind == TypeKind::Object || type.kind == TypeKind::Enum) && visibility_.internal(type.symbol))
            return type.symbol;
        for (const auto& argument : type.arguments)
            if (const auto found = internal_in(argument); found != no_symbol) return found;
        return no_symbol;
    }

    // The library-internal enum a value of `type` holds in place, whose
    // default value is one of its variants, or no_symbol.
    SymbolId internal_value_in(const IrType& type) const {
        if (type.kind == TypeKind::Enum && visibility_.internal(type.symbol)) return type.symbol;
        if (type.kind != TypeKind::Tuple && type.kind != TypeKind::Array) return no_symbol;
        for (const auto& argument : type.arguments)
            if (const auto found = internal_value_in(argument); found != no_symbol) return found;
        return no_symbol;
    }

    // ---- what lowering generates ----------------------------------------

    bool in_module(SymbolId id, std::string_view path, std::string_view module) const {
        if (library_file(id) != path) return false;
        for (auto scope = id; valid(scope); scope = symbol(scope).owner)
            if (symbol(scope).kind == SymbolKind::Module) return symbol(scope).name == module;
        return false;
    }

    bool constructor_of(SymbolId id, std::string_view path, std::string_view cls) const {
        return valid(id) && symbol(id).name == "init" && valid(symbol(id).owner) &&
               symbol(symbol(id).owner).name == cls && library_file(id) == path;
    }

    bool generated(const IrNode& node) const {
        const auto target = node.symbol;
        // `spawn` with a handle: new Task<T>(spawn ...).
        if (node.op == IrOp::Allocate && constructor_of(target, "std/concurrent/task.nra", "Task"))
            return node.operands.size() == 1 && node.operands.front().op == IrOp::Spawn;
        // `scope (name)`: new Scope(identity), the identity the scope binds.
        if (node.op == IrOp::Allocate && constructor_of(target, "std/concurrent/scope.nra", "Scope"))
            return node.operands.size() == 1 && node.operands.front().op == IrOp::Load && !scopes_.empty() &&
                   node.operands.front().symbol == scopes_.back();
        // `using`: Std.Io.Internal.CloseOutcome.close_outcome.
        if (in_module(target, "std/io/internal/close-outcome.nra", "CloseOutcome"))
            return (node.op == IrOp::Reference && symbol(target).kind == SymbolKind::Module) ||
                   ((node.op == IrOp::Call || node.op == IrOp::VirtualCall) && symbol(target).name == "close_outcome");
        // HTML factories and stylesheets: Std.Ui.Internal.Build.
        if (in_module(target, "std/ui/internal/build.nra", "Build")) {
            if (node.op == IrOp::Reference && symbol(target).kind == SymbolKind::Module) return true;
            static constexpr std::string_view functions[]{"begin", "put", "finish", "stylesheet", "style_module",
                                                          "begin_items", "add_item"};
            return (node.op == IrOp::Call || node.op == IrOp::VirtualCall) &&
                   std::ranges::find(functions, symbol(target).name) != std::end(functions);
        }
        return false;
    }

    // ---- the rule --------------------------------------------------------

    void check_target(const IrNode& node) {
        const auto target = node.symbol;
        if (!valid(target)) return;
        const auto kind = symbol(target).kind;
        if (kind == SymbolKind::Local || kind == SymbolKind::Parameter) return;
        if (generated(node)) return;
        // A member reached through a value: as source, only its own export.
        const bool through_value = !node.operands.empty() && node.operands.front().type.kind != TypeKind::Module;
        if (member(target) && through_value && node.op != IrOp::Allocate && node.op != IrOp::BaseInitialize) {
            if (library_declaration(program_, target) && !symbol(target).exported)
                report(node.span, target, "a member reached through a value is the unexported");
            return;
        }
        if (visibility_.internal(target)) report(node.span, target, "a program names the");
    }

    void check_value_type(const IrNode& node) {
        switch (node.op) {
        // Made from nothing: no value of a library-internal type.
        case IrOp::Integer: case IrOp::Float: case IrOp::String: case IrOp::Boolean: case IrOp::Nil:
        case IrOp::Convert: case IrOp::ReinterpretFloat:
            if (const auto found = internal_in(node.type); found != no_symbol)
                report(node.span, found, "a literal, nil or conversion makes a value of the");
            break;
        // Named by its type: allocation, variant construction, type test or
        // cast, unpack from any.
        case IrOp::Allocate: case IrOp::EnumConstruct: case IrOp::ClassIs: case IrOp::ClassCast:
        case IrOp::AnyUnpack:
            if (generated(node)) break;
            if (const auto found = internal_in(node.type); found != no_symbol)
                report(node.span, found, "a program names the type");
            break;
        default:
            break;
        }
        // A type argument a program could not write, unless an argument of
        // the same operation holds a value of a type that mentions it, from
        // which it was inferred.
        for (const auto& argument : node.type_arguments) {
            const auto found = internal_in(argument);
            if (found == no_symbol) continue;
            const bool held = std::ranges::any_of(node.operands, [&](const IrNode& operand) {
                return mentions(operand.type, found);
            });
            if (!held && !generated(node)) report(node.span, found, "a type argument names the");
        }
    }

    bool mentions(const IrType& type, SymbolId target) const {
        if ((type.kind == TypeKind::Object || type.kind == TypeKind::Enum) && type.symbol == target) return true;
        return std::ranges::any_of(type.arguments, [&](const IrType& part) { return mentions(part, target); });
    }

    void visit(const IrNode& node) {
        check_target(node);
        check_value_type(node);
        const bool scope = node.op == IrOp::TaskScope && valid(node.symbol);
        if (scope) scopes_.push_back(node.symbol);
        for (const auto& child : node.operands) visit(child);
        for (const auto& child : node.body) visit(child);
        for (const auto& child : node.alternative) visit(child);
        if (scope) scopes_.pop_back();
    }

    void check_declaration(SymbolId id) {
        const auto& item = symbol(id);
        const auto& span = item.span;
        if (item.kind == SymbolKind::Import) return;
        const auto named = [&](SymbolId target) {
            if (valid(target) && visibility_.internal(target)) report(span, target, "a program declaration names the");
        };
        named(item.base);
        if (valid(item.overrides) && library_declaration(program_, item.overrides) &&
            !(member(item.overrides) ? symbol(item.overrides).exported : !visibility_.internal(item.overrides)))
            report(span, item.overrides, "a program declaration overrides the");
        for (const auto& face : item.interfaces)
            if (const auto found = internal_in(face); found != no_symbol)
                report(span, found, "a program declaration implements the");
        for_each_attribute_symbol(item.attributes, [&](SymbolId target) { named(target); });
        // An alias a program declares names only what it could name.
        if (item.kind == SymbolKind::Alias)
            if (const auto found = internal_in(item.type); found != no_symbol)
                report(span, found, "a program alias names the");
        if (item.kind == SymbolKind::Field || item.kind == SymbolKind::Global)
            if (const auto found = internal_value_in(item.type); found != no_symbol)
                report(span, found, "a program field or global holds, by default, a value of the");
    }
};

} // namespace

std::vector<VerificationIssue> verify_library_visibility(const IrProgram& program) {
    return VisibilityCheck(program).run();
}

} // namespace neura
