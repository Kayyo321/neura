#pragma once

#include "ir.hpp"

namespace neura {

// docs/lang/Neura0.3.1.md, UniquePointer: the compile-time ownership rules
// for `UniquePointer<T>` over the specialized, linked program, before any
// optimization.
//
// - A local or parameter of a UniquePointer type is an owner place. Every
//   use of it as a value moves it: an argument, a return, an initializer,
//   an assignment, a field store, a capture, and the receiver of `move()`.
//   The receiver of any other method (`with_read`, `with_mut`, `to_string`),
//   `==`, `!=` and a nil test do not move it. A use of a place that has
//   moved, or that has moved on some path into the use (a branch, or an
//   earlier iteration of a loop), is E0460. An initialization or an
//   assignment gives the place an owner again.
// - A UniquePointer read from a field, a global or a closure's capture is a
//   place the compiler cannot follow. A value use of it is E0461; `move()`
//   and the other methods on it are allowed, and the owner object checks
//   them when they run.
//
// The trusted pointer implementation is not checked. Throws E0460 or E0461.
void check_ownership(const IrProgram& program);

} // namespace neura
