#pragma once

#include "dispatch.hpp"
#include "ir.hpp"
#include "purity.hpp"

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace neura {

// The ways a value can outlive the region of code that may use it.
enum class Escape : std::uint8_t {
    // The initializer of a binding that is not a local.
    StoredOutside,
    Returned,
    OuterBinding,
    Field,
    Element,
    Global,
    // Appended to a list.
    List,
    // Given to `send` or `try_send`.
    Sent,
    // A function value that captured it is retained by the callee.
    CapturedRetained,
    // Retained by the callee.
    Retained,
    // Passed to a function value.
    FunctionValue,
    // Captured by a function value whose body keeps what it captured.
    KeptByClosure,
    // Captured by a task that may outlive the region.
    Task,
};

// The escape walk of a value that may be used only inside one region of
// code: a `using` resource (E0475, scoped_resources.cpp) and the target a
// UniquePointer lends to its callback (E0462, ownership.cpp). It follows
// the locals that may hold the value, or a value retaining it, through the
// region's statements, and reports each way the value may leave: a return,
// a store into a field, a global, an element or a binding outside the
// region, a send, a capture by a function value that is retained or whose
// body keeps it, a task, or a call whose retention summary (purity.hpp) for
// the argument is "retained elsewhere" or unknown. A value that a call's
// summary says the result retains is followed in the same way.
class EscapeWalker {
public:
    // Called at each escape, on the walk that reports. It must throw: the
    // walk does not continue after an escape. `callee` names the callee of
    // Retained and CapturedRetained.
    using Report = std::function<void(Escape, const Span&, const std::string& callee)>;

    EscapeWalker(const IrProgram& program, const PurityAnalysis& purity, Report report);

    // Walks `region` from `first` with `scoped` the bindings that hold the
    // value; they belong to the region, as do the locals it declares. The
    // walk repeats until the set of bindings that hold the value stops
    // growing, so that an alias made late in a loop is seen at its top; only
    // the last walk reports.
    void walk(const std::vector<IrNode>& region, std::size_t first, const std::set<SymbolId>& scoped);

private:
    using Retention = PurityAnalysis::Retention;

    const IrSymbol& symbol(SymbolId id) const { return program_.symbols[id]; }
    bool local(SymbolId id) const;
    static bool can_hold(const IrType& type);
    void escape(Escape kind, const Span& at, const std::string& callee = {}) const;
    void statements(const std::vector<IrNode>& region);
    void statement(const IrNode& node);
    Retention retention(const IrNode& call, std::size_t slot, bool dispatched) const;
    Retention constructed(SymbolId init, std::size_t slot) const;
    bool call(const IrNode& node, std::size_t first_slot, bool dispatched);
    bool expression(const IrNode& node);

    const IrProgram& program_;
    const PurityAnalysis& purity_;
    DispatchTargets dispatch_;
    Report report_to_;
    // Each closure layout's `$invoke`.
    std::map<SymbolId, SymbolId> invokes_;
    // The bindings that may hold the value or a value retaining it, the
    // bindings that belong to the region, and the task scopes entered in it.
    std::set<SymbolId> scoped_;
    std::set<SymbolId> inner_;
    unsigned task_scopes_ = 0;
    bool report_ = true;
};

} // namespace neura
