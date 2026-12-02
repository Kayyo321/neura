#include "visibility.hpp"

#include "host_binding.hpp"

#include <algorithm>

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
