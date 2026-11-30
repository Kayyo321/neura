#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>

#if defined(__linux__) && defined(__LP64__) && !defined(NEURA_WASM_RUNTIME)
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace neura::nvm {

// A flat virtual span of pointer-sized slots. The anonymous mapping
// supplies zeroed slots without committing the entire handle limit.
class FlatHandles {
public:
    static constexpr std::size_t page_bytes = 4096;

    FlatHandles() = default;
    FlatHandles(const FlatHandles&) = delete;
    FlatHandles& operator=(const FlatHandles&) = delete;
    ~FlatHandles() {
#if defined(__linux__) && defined(__LP64__) && !defined(NEURA_WASM_RUNTIME)
        if (base_ != nullptr) ::munmap(base_, bytes_);
#endif
    }

    void reserve(std::uint64_t max_handles) {
#if defined(__linux__) && defined(__LP64__) && !defined(NEURA_WASM_RUNTIME)
        constexpr auto max_bytes = std::numeric_limits<std::size_t>::max() - (page_bytes - 1);
        if (base_ != nullptr || ::sysconf(_SC_PAGESIZE) != static_cast<long>(page_bytes) ||
            max_handles >= max_bytes / sizeof(void*)) return;
        const auto count = static_cast<std::size_t>(max_handles) + 1;
        const auto bytes = (count * sizeof(void*) + page_bytes - 1) & ~(page_bytes - 1);
        void* mapping = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE,
                               MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (mapping == MAP_FAILED) return;
        if (mapping == nullptr) {
            ::munmap(mapping, bytes);
            return;
        }
        base_ = static_cast<unsigned char*>(mapping);
        bytes_ = bytes;
        count_ = count;
#else
        static_cast<void>(max_handles);
#endif
    }

    void discard_page(std::size_t offset) {
#if defined(__linux__) && defined(__LP64__) && !defined(NEURA_WASM_RUNTIME)
        if (offset > bytes_ || page_bytes > bytes_ - offset) return;
        if (discard_bytes_ != 0 && offset != discard_start_ + discard_bytes_) discard_pending();
        if (discard_bytes_ == 0) discard_start_ = offset;
        discard_bytes_ += page_bytes;
        if (discard_bytes_ >= 1024 * 1024) discard_pending();
#else
        static_cast<void>(offset);
#endif
    }

    void discard_pending() {
#if defined(__linux__) && defined(__LP64__) && !defined(NEURA_WASM_RUNTIME)
        if (discard_bytes_ != 0) {
            ::madvise(base_ + discard_start_, discard_bytes_, MADV_DONTNEED);
            discard_bytes_ = 0;
        }
#endif
    }

    unsigned char* data() { return base_; }
    const unsigned char* data() const { return base_; }
    std::size_t count() const { return count_; }

private:
    unsigned char* base_ = nullptr;
    std::size_t count_ = 0;
#if defined(__linux__) && defined(__LP64__) && !defined(NEURA_WASM_RUNTIME)
    std::size_t bytes_ = 0;
    std::size_t discard_start_ = 0;
    std::size_t discard_bytes_ = 0;
#endif
};

} // namespace neura::nvm
