#pragma once

// Exceptions that leave a deep stack under AddressSanitizer.
//
// When an exception is thrown, the sanitizer clears the poison of the frames
// it is about to unwind, unless they span more than 64 MiB: then it warns
// that it is ignoring __asan_handle_no_return, and the unwinding itself is
// reported as a stack-buffer-overflow. The compiler's thread is deeper than
// that at its nesting limits (docs/lang/CoreLanguage.md, "Limits"), so a
// diagnostic thrown there clears those frames itself first, as the sanitizer
// does for a shallower stack. A build without AddressSanitizer does nothing.

#include <cstddef>

#if defined(__SANITIZE_ADDRESS__)
#define NEURA_ADDRESS_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define NEURA_ADDRESS_SANITIZER 1
#endif
#endif

#ifdef NEURA_ADDRESS_SANITIZER
#include <sanitizer/asan_interface.h>
#endif

namespace neura::deep_stack {

#ifdef NEURA_ADDRESS_SANITIZER
// The highest address of the compiler thread's stack, which
// tool::run_on_compiler_stack records; null on other threads.
inline thread_local char* top = nullptr;

inline void set_top(char* address) { top = address; }

// Clears the frames between here and the top of the stack when they are more
// than the sanitizer cleans by itself.
inline void prepare_unwind() {
    char here = 0;
    constexpr std::ptrdiff_t cleaned = std::ptrdiff_t{32} << 20;
    if (top != nullptr && top - &here > cleaned) __asan_unpoison_memory_region(&here, static_cast<std::size_t>(top - &here));
}
#else
inline void set_top(char*) {}
inline void prepare_unwind() {}
#endif

} // namespace neura::deep_stack
