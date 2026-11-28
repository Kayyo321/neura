#include "ownership.hpp"

#include "pointer_safety.hpp"
#include "util/diagnostic.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace neura {
namespace {

enum class Own : std::uint8_t { Owned, Moved, MaybeMoved };

struct Fact {
    Own state = Own::Owned;
    Span moved{};
    // Set when a closure captured the owner.
    bool captured = false;
};

// The owner places at one point of a body. A place with no fact is owned.
// `live` is false after a statement that never completes.
struct State {
    std::map<SymbolId, Fact> facts;
    bool live = true;
};

Own state_of(const State& in, SymbolId id) {
    const auto found = in.facts.find(id);
    return found == in.facts.end() ? Own::Owned : found->second.state;
}

// The state after either of two paths: a place that moved on one of them,
// or may have, may have moved.
State merge(const State& first, const State& second) {
    if (!first.live) return second;
    if (!second.live) return first;
    State merged;
    const auto add = [&](SymbolId id, const Fact& fact) {
        if (merged.facts.contains(id)) return;
        const auto a = state_of(first, id);
        const auto b = state_of(second, id);
        merged.facts[id] = {a == b ? a : Own::MaybeMoved, fact.moved, fact.captured};
    };
    for (const auto& [id, fact] : first.facts) add(id, fact);
    for (const auto& [id, fact] : second.facts) add(id, fact);
    return merged;
}

bool same(const State& first, const State& second) {
    if (first.live != second.live) return false;
    if (!first.live) return true;
    for (const auto& [id, fact] : first.facts)
        if (state_of(second, id) != fact.state) return false;
    for (const auto& [id, fact] : second.facts)
        if (state_of(first, id) != fact.state) return false;
    return true;
}

// How the value of a node is used by its parent.
enum class Use : std::uint8_t {
    // As a value: an owner moves.
    Value,
    // As the receiver of a method of UniquePointer other than move().
    Borrow,
    // As the receiver of move(): an owner moves, and a place the compiler
    // cannot follow may be taken.
    Take,
    // Compared with `==` or `!=`, or tested for nil.
    Compare,
};

class Checker {
public:
    explicit Checker(const IrProgram& program) : program_(program) {}

    void check() {
        placement();
        for (const auto& body : program_.bodies) {
            if (body.owner >= program_.symbols.size() || trusted_pointer_declaration(program_, body.owner)) continue;
            if (!mentions_owner(body.instructions)) continue;
            State state;
            loops_.clear();
            for (const auto& node : body.instructions) statement(node, state);
        }
    }

private:
    bool owner_type(const IrType& type) const {
        return type.kind == TypeKind::Object && pointer_class(program_, type.symbol) == PointerKind::Unique;
    }

    // E0466: an owner is not an element of an array or a list, a part of a
    // tuple, or an enum payload, where it could be copied with its container.
    // Type arguments are checked where they are instantiated (specialize.cpp).
    bool holds_owner(const IrType& type) const {
        if (owner_type(type)) return true;
        if (type.kind == TypeKind::Callable) return false;
        return std::ranges::any_of(type.arguments, [&](const IrType& part) { return holds_owner(part); });
    }

    bool contains_owner(const IrType& type) const {
        if (type.kind != TypeKind::Array && type.kind != TypeKind::List && type.kind != TypeKind::Tuple) return false;
        return std::ranges::any_of(type.arguments, [&](const IrType& part) { return holds_owner(part); });
    }

    static std::string shown(const IrType& type) {
        const auto part = [&](std::size_t i) { return i < type.arguments.size() ? shown(type.arguments[i]) : "?"; };
        switch (type.kind) {
        case TypeKind::Array:
            return part(0) + "[]";
        case TypeKind::List:
            return part(0) + "[list]";
        case TypeKind::Tuple: {
            std::string text = "[";
            for (std::size_t i = 0; i < type.arguments.size(); ++i) text += (i ? ", " : "") + shown(type.arguments[i]);
            return text + "]";
        }
        default:
            return type.name;
        }
    }

    [[noreturn]] void misplaced(const Span& span, const IrType& type, const std::string& what) const {
        throw Diagnostic(span, "a UniquePointer cannot be " + what)
            .with_code("E0466")
            .label("'" + shown(type) + "' would hold an owner the compiler cannot follow")
            .note("a container, a tuple or an enum value can be copied with what it holds; a UniquePointer is a "
                  "local, a parameter, a result, a field or a global, and nil stands for no owner")
            .help("keep each owner in a field of a class");
    }

    void placement() const {
        for (const auto& item : program_.symbols) {
            if (item.kind == SymbolKind::Variant) {
                for (const auto& payload : item.payload_types)
                    if (holds_owner(payload)) misplaced(item.span, payload, "an enum payload");
                continue;
            }
            if (contains_owner(item.type)) misplaced(item.span, item.type, "an element of an array, a list or a tuple");
        }
        for (const auto& body : program_.bodies) {
            if (body.owner < program_.symbols.size() && trusted_pointer_declaration(program_, body.owner)) continue;
            nodes_placement(body.instructions);
        }
    }

    void nodes_placement(const std::vector<IrNode>& nodes) const {
        for (const auto& node : nodes) {
            if (contains_owner(node.type)) misplaced(node.span, node.type, "an element of an array, a list or a tuple");
            nodes_placement(node.operands);
            nodes_placement(node.body);
            nodes_placement(node.alternative);
        }
    }

    bool mentions_owner(const std::vector<IrNode>& nodes) const {
        for (const auto& node : nodes) {
            if (owner_type(node.type)) return true;
            if (mentions_owner(node.operands) || mentions_owner(node.body) || mentions_owner(node.alternative))
                return true;
        }
        return false;
    }

    bool tracked(SymbolId id) const {
        if (id >= program_.symbols.size()) return false;
        const auto& item = program_.symbols[id];
        return (item.kind == SymbolKind::Local || item.kind == SymbolKind::Parameter) && owner_type(item.type);
    }

    // The method a call runs on a UniquePointer receiver, or nothing.
    const IrSymbol* owner_method(const IrNode& call) const {
        if ((call.op != IrOp::VirtualCall && call.op != IrOp::Call) || call.operands.empty() ||
            !owner_type(call.operands.front().type) || call.symbol >= program_.symbols.size())
            return nullptr;
        const auto& method = program_.symbols[call.symbol];
        if (method.owner >= program_.symbols.size() ||
            pointer_class(program_, method.owner) != PointerKind::Unique)
            return nullptr;
        return &method;
    }

    [[noreturn]] void moved_use(const IrNode& use, const Fact& fact) const {
        const auto& name = program_.symbols[use.symbol].name;
        auto error = Diagnostic(use.span, "use of a moved UniquePointer '" + name + "'").with_code("E0460");
        // A move at or after the use in the source reached it through a
        // loop's back edge.
        const bool earlier_iteration = fact.moved.file == use.span.file && fact.moved.offset >= use.span.offset;
        if (earlier_iteration && fact.moved.offset == use.span.offset) {
            error.label("'" + name + "' moved here in an earlier iteration of the loop");
        } else if (fact.state == Own::MaybeMoved) {
            error.label("'" + name + "' may have moved before this use");
            error.label(fact.moved, earlier_iteration ? "moved here, in an earlier iteration of the loop"
                                                      : "moved here on some paths");
        } else {
            error.label("used here after it moved");
            error.label(fact.moved, earlier_iteration ? "moved here, in an earlier iteration of the loop"
                                    : fact.captured  ? "moved into the closure that captures it here"
                                                     : "moved here");
        }
        error.note("a UniquePointer has one owner at a time; a use as a value, such as an argument, a return or an "
                   "assignment, moves it, and so does move()");
        error.help("use the owner that move() returned, or give '" + name + "' a new owner before this use");
        throw error;
    }

    [[noreturn]] void untracked(const IrNode& place) const {
        auto error = Diagnostic(place.span, "a UniquePointer in a field, a global or a capture cannot be copied out")
            .with_code("E0461")
            .label("the compiler cannot follow this owner");
        error.note("an owner in a field, a global or a closure's capture may be reached through other references, "
                   "so the compiler cannot check that it is used once");
        error.help("take it with move(), as in holder.owner.move(); the owner checks that move when it runs");
        throw error;
    }

    // A value of an owner type that is not a tracked place: a field, a
    // global, or a capture (a field of the closure's receiver).
    bool untracked_place(const IrNode& node) const {
        if (!owner_type(node.type)) return false;
        if (node.op == IrOp::Field) return true;
        if (node.op == IrOp::Load) return !tracked(node.symbol);
        return false;
    }

    void place(const IrNode& node, State& state, Use use) {
        if (!state.live) return;
        const auto found = state.facts.find(node.symbol);
        if (found != state.facts.end() && found->second.state != Own::Owned) moved_use(node, found->second);
        if (use == Use::Value || use == Use::Take) state.facts[node.symbol] = {Own::Moved, node.span, capturing_};
    }

    void give(SymbolId id, State& state) {
        if (tracked(id) && state.live) state.facts.erase(id);
    }

    void statements(const std::vector<IrNode>& nodes, State& state) {
        for (const auto& node : nodes) statement(node, state);
    }

    void statement(const IrNode& node, State& state) { value(node, state, Use::Value); }

    void loop(const IrNode& node, State& state) {
        // The condition is tested before each iteration, the body runs, then
        // the latch (alternative) runs after the body completes or continues.
        // The state at the head is the merge of every way to reach it, found
        // by iterating to a fixed point; a use that is wrong at the fixed
        // point is wrong on the first iteration that reaches it.
        // Each place can only go from owned towards moved, so the iteration
        // ends after at most two rounds per place.
        State head = state;
        for (;;) {
            State entry = head;
            loops_.push_back({});
            for (const auto& condition : node.operands) value(condition, entry, Use::Value);
            State exit = entry;
            State body = entry;
            statements(node.body, body);
            auto frame = std::move(loops_.back());
            loops_.pop_back();
            for (const auto& continued : frame.continues) body = merge(body, continued);
            statements(node.alternative, body);
            const State next = merge(head, body);
            if (same(next, head)) {
                // The loop leaves when its condition is false (for a `true`
                // condition, only through a break) or at a break.
                State left = constant_true(node) ? State{{}, false} : exit;
                for (const auto& broke : frame.breaks) left = merge(left, broke);
                state = left;
                return;
            }
            head = next;
        }
    }

    static bool constant_true(const IrNode& loop) {
        return loop.operands.size() == 1 && loop.operands.front().op == IrOp::Boolean &&
               loop.operands.front().text == "true";
    }

    void value(const IrNode& node, State& state, Use use) {
        switch (node.op) {
        case IrOp::Load:
            for (const auto& operand : node.operands) value(operand, state, Use::Value);
            if (tracked(node.symbol)) {
                place(node, state, use);
            } else if (state.live && untracked_place(node) && use == Use::Value) {
                untracked(node);
            }
            return;
        case IrOp::ReferencePlace:
            // A reference to the binding lets the callee replace or keep the
            // owner, so it counts as a move.
            if (tracked(node.symbol)) place(node, state, Use::Value);
            for (const auto& operand : node.operands) value(operand, state, Use::Value);
            return;
        case IrOp::Field:
            for (const auto& operand : node.operands) value(operand, state, Use::Value);
            if (state.live && untracked_place(node) && use == Use::Value) untracked(node);
            return;
        case IrOp::Initialize:
            for (const auto& operand : node.operands) value(operand, state, Use::Value);
            give(node.symbol, state);
            return;
        case IrOp::Store: {
            if (node.operands.size() != 2) break;
            const auto& destination = node.operands.front();
            for (const auto& operand : destination.operands) value(operand, state, Use::Value);
            value(node.operands.back(), state, Use::Value);
            if (destination.op == IrOp::Load) give(destination.symbol, state);
            return;
        }
        case IrOp::Call:
        case IrOp::VirtualCall: {
            const auto* method = owner_method(node);
            for (std::size_t i = 0; i < node.operands.size(); ++i) {
                auto operand_use = Use::Value;
                if (i == 0 && method) operand_use = method->name == "move" ? Use::Take : Use::Borrow;
                value(node.operands[i], state, operand_use);
            }
            return;
        }
        case IrOp::Binary:
            if (node.text == "==" || node.text == "!=") {
                for (const auto& operand : node.operands) value(operand, state, Use::Compare);
                return;
            }
            break;
        case IrOp::Branch:
        case IrOp::SelectValue: {
            for (const auto& condition : node.operands)
                value(condition, state, owner_type(condition.type) ? Use::Compare : Use::Value);
            State yes = state;
            State no = state;
            const auto arm_use = node.op == IrOp::SelectValue ? use : Use::Value;
            for (const auto& item : node.body) value(item, yes, arm_use);
            for (const auto& item : node.alternative) value(item, no, arm_use);
            state = merge(yes, no);
            return;
        }
        case IrOp::ShortCircuit: {
            for (const auto& operand : node.operands) value(operand, state, Use::Value);
            State right = state;
            for (const auto& item : node.body) value(item, right, Use::Value);
            state = merge(state, right);
            return;
        }
        case IrOp::Block:
        case IrOp::TaskScope:
            for (const auto& operand : node.operands) value(operand, state, Use::Value);
            statements(node.body, state);
            return;
        case IrOp::ScopedValue:
        case IrOp::ComparisonChain:
            for (std::size_t i = 0; i < node.body.size(); ++i)
                value(node.body[i], state, i + 1 == node.body.size() ? use : Use::Value);
            return;
        case IrOp::Loop:
            loop(node, state);
            return;
        case IrOp::Break:
        case IrOp::Continue:
            if (state.live && !loops_.empty()) {
                auto& frame = loops_.back();
                (node.op == IrOp::Break ? frame.breaks : frame.continues).push_back(state);
            }
            state.live = false;
            return;
        case IrOp::Return:
        case IrOp::Fail:
        case IrOp::TrapMessage:
            for (const auto& operand : node.operands) value(operand, state, Use::Value);
            state.live = false;
            return;
        case IrOp::Allocate:
            // Specialization makes a closure an allocation of its function
            // type's layout, whose operands are the captures.
            if (!node.type.name.starts_with("func(")) break;
            [[fallthrough]];
        case IrOp::MakeClosure: {
            // Its operands are what the closure captures; capturing an owner
            // moves it into the closure.
            const bool outer = capturing_;
            capturing_ = true;
            for (const auto& operand : node.operands) value(operand, state, Use::Value);
            capturing_ = outer;
            return;
        }
        case IrOp::Cleanup: {
            // A cleanup runs at its block's exits. `defer` hoisted what it
            // reads into locals of its own when it was registered, and only
            // the cleanup reads them, so it is checked here, without effect.
            State later = state;
            statements(node.body, later);
            State returned = state;
            statements(node.alternative, returned);
            return;
        }
        default:
            break;
        }
        // Any other operation. This is conservative, not default-deny:
        // - one with a body or an alternative, whose control flow this pass
        //   does not know, stops the compilation (the CLI reports the
        //   logic_error as an error), since an owner could be used out of
        //   order there;
        // - one with operands only evaluates them left to right as values,
        //   so an owner among them moves. That can reject a program that is
        //   correct, never accept one that uses a moved owner; it does not
        //   check that the operation is one this pass was written for.
        if (!node.body.empty() || !node.alternative.empty()) {
            throw std::logic_error("ownership check: an operation with a body that it does not handle");
        }
        for (const auto& operand : node.operands) value(operand, state, Use::Value);
    }

    struct LoopFrame {
        std::vector<State> breaks;
        std::vector<State> continues;
    };

    const IrProgram& program_;
    std::vector<LoopFrame> loops_;
    bool capturing_ = false;
};

} // namespace

void check_ownership(const IrProgram& program) { Checker(program).check(); }

} // namespace neura
