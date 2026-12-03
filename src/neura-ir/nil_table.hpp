#pragma once

#include "ir.hpp"

#include <iosfwd>

namespace neura {

// The per-declaration nil-state table that `neura emit-ir --nil-table`
// prints after the listing (docs/lang/Tooling.md, emit-ir). It is a report
// for the nullability migration and changes nothing the compiler does: it
// reads the program and writes text.
//
// For every reference-typed declaration (parameter, function result, field,
// local, global, static) and for the element of every array or list of
// references held by one, it gives a state:
//   present   no `nil` and no value of unknown origin can reach it
//   unknown   a value the analysis cannot follow can reach it (a host
//             function, a function value, an `any`, an enum payload)
//   nil       `nil` can reach it, or the program compares it with `nil`
// For a state other than present it gives the reason and, when the state
// came through another declaration, the declaration and the edge it came by.
// `Optional<C>` declarations are listed with the state `optional`.
//
// The table is computed by one flow analysis over the bodies of the
// program it is given, in body and operand order, to a fixed point. The
// output depends only on the program: two runs give the same bytes.
void print_nil_table(std::ostream& output, const IrProgram& program);

} // namespace neura
