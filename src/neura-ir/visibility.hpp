#pragma once

#include "ir.hpp"

#include <map>
#include <string_view>
#include <vector>

namespace neura {

// Whether `path`, a library identity such as "std/net/internal/handoff.nra",
// names a module that a program cannot import (E0702): one with an `Internal`
// component, that is a directory named `internal` or the file internal.nra.
bool internal_library_path(std::string_view path);

// Whether `id` is declared in a file of the standard library, as the file's
// library identity says. The source loader checks that identity against the
// installed library before lowering's output or a .nir input reaches the
// lowered-IR boundary (E0706, E0707).
bool library_declaration(const IrProgram& program, SymbolId id);

// Which declarations of the standard library a program can name from its
// source (program-visible) and which it cannot (library-internal).
//
// A library declaration is program-visible when every declaration on its
// owner chain, itself included, is exported, up to a module of a file a
// program can import, or up to a declaration that an exported alias names,
// when that alias is itself program-visible and is declared in a library
// file (`export let Variant = model.Variant;` makes model.Variant and its
// exported members visible). Only aliases the linked program contains count,
// so a declaration reached only through values is library-internal in a
// program that links no public name for it; an alias in a program file never
// counts. A variant follows its enum; a parameter, local or type parameter
// follows its owner; the `$static` scope of a class is transparent. A
// specialized instance follows the generic declaration it copies, and is
// library-internal as well when one of its type arguments is; the class of a
// function value is library-internal when a parameter or result type is. Program
// declarations, and compiler-made symbols that belong to no file, are never
// library-internal. `#Internal` is not part of this rule: the frontend
// enforces it (E0911).
class LibraryVisibility {
public:
    explicit LibraryVisibility(const IrProgram& program);

    bool internal(SymbolId id) const;
    // Whether `type` names a library-internal class, interface or enum, in
    // itself or in a type argument.
    bool internal(const IrType& type) const;

private:
    enum class State : unsigned char { Unknown, Visiting, Visible, Internal };

    const IrProgram& program_;
    std::vector<bool> aliased_;
    std::map<SymbolId, const IrInstance*> instances_;
    mutable std::vector<State> states_;

    bool compute(SymbolId id) const;
    bool declared_internal(SymbolId id) const;
};

} // namespace neura
