#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <vector>

namespace neura::nvm {

// A chunk has one size class while it contains live entries. An entry's
// address identifies its aligned chunk, and the bump cursor accounts for
// issued blocks. The fast path does not need an entry prefix or a count
// update. Chunks with promoted survivors keep their addresses.
class YoungArena {
    static constexpr std::size_t chunk_bytes = 64 * 1024;

    struct Chunk {
        Chunk* next_spare = nullptr;
        std::size_t issued = 0;
        std::size_t released = 0;
        bool active = false;
        alignas(8) unsigned char bytes[chunk_bytes - 64];
    };
    static_assert(sizeof(Chunk) <= chunk_bytes);

    struct FreeChunk {
        void operator()(Chunk* chunk) const {
            chunk->~Chunk();
            ::operator delete(chunk, std::align_val_t{chunk_bytes});
        }
    };

public:
    struct Cursor {
        unsigned char* next = nullptr;
        unsigned char* end = nullptr;
        Chunk* chunk = nullptr;
    };

    static constexpr std::size_t class_count = 36;
    static constexpr std::size_t max_entry_bytes = 2048;

    Cursor* cursors() { return cursors_.data(); }

    static void* try_allocate(Cursor& cursor, std::size_t stride) {
        if (cursor.next == nullptr || static_cast<std::size_t>(cursor.end - cursor.next) < stride)
            return nullptr;
        auto* entry = cursor.next;
        cursor.next += stride;
        return entry;
    }

    void* allocate(std::size_t size_class, std::size_t stride) {
        auto& cursor = cursors_[size_class];
        if (auto* entry = try_allocate(cursor, stride)) return entry;

        auto* previous = cursor.chunk;
        const auto issued = previous == nullptr ? 0 : static_cast<std::size_t>(cursor.next - previous->bytes) / stride;
        Chunk* chunk;
        if (previous != nullptr && previous->released == issued) {
            chunk = previous;
        } else {
            // Acquire a chunk before retiring the old cursor, in case its
            // allocation fails.
            if (spare_ != nullptr) {
                chunk = spare_;
                spare_ = chunk->next_spare;
            } else {
                auto* bytes = ::operator new(chunk_bytes, std::align_val_t{chunk_bytes});
                chunks_.push_back(std::unique_ptr<Chunk, FreeChunk>(new (bytes) Chunk));
                chunk = chunks_.back().get();
            }
            if (previous != nullptr) {
                previous->issued = issued;
                previous->active = false;
            }
        }

        chunk->released = 0;
        chunk->active = true;
        cursor = {chunk->bytes, chunk->bytes + sizeof(chunk->bytes), chunk};
        return try_allocate(cursor, stride);
    }

    void release(void* entry) {
        const auto base = reinterpret_cast<std::uintptr_t>(entry) & ~std::uintptr_t{chunk_bytes - 1};
        auto* chunk = reinterpret_cast<Chunk*>(base);
        if (++chunk->released == chunk->issued && !chunk->active) {
            chunk->next_spare = spare_;
            spare_ = chunk;
        }
    }

private:
    std::array<Cursor, class_count> cursors_{};
    Chunk* spare_ = nullptr;
    std::vector<std::unique_ptr<Chunk, FreeChunk>> chunks_;
};

} // namespace neura::nvm
