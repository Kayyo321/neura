#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <type_traits>
#include <vector>

namespace neura::nvm {

// The entry header and payload never move. The prefix holds the address of
// the chunk's live count, so a wholly dead chunk can serve another nursery
// without invalidating any promoted entries in other chunks.
class YoungArena {
public:
    struct Cursor {
        unsigned char* next = nullptr;
        unsigned char* end = nullptr;
        std::uint64_t* live = nullptr;
    };

    static constexpr std::size_t max_entry_bytes = 2048;
    static constexpr std::size_t prefix_size = sizeof(std::uint64_t*);

    static constexpr std::size_t block_size(std::size_t bytes) {
        return (prefix_size + bytes + 7) & ~std::size_t{7};
    }

    Cursor* cursor() { return &cursor_; }

    static void* try_allocate(Cursor& cursor, std::size_t bytes) {
        const auto size = block_size(bytes);
        if (cursor.next == nullptr || static_cast<std::size_t>(cursor.end - cursor.next) < size)
            return nullptr;
        auto* block = cursor.next;
        cursor.next += size;
        ++*cursor.live;
        std::memcpy(block, &cursor.live, prefix_size);
        return block + prefix_size;
    }

    void* allocate(std::size_t bytes) {
        if (auto* entry = try_allocate(cursor_, bytes)) return entry;
        Chunk* chunk;
        if (cursor_.live != nullptr && *cursor_.live == 0) {
            chunk = reinterpret_cast<Chunk*>(cursor_.live);
        } else if (spare_ != nullptr) {
            chunk = spare_;
            spare_ = chunk->next_spare;
        } else {
            chunks_.push_back(std::unique_ptr<Chunk>(new Chunk));
            chunk = chunks_.back().get();
        }
        cursor_ = {chunk->bytes, chunk->bytes + chunk_bytes, &chunk->live};
        return try_allocate(cursor_, bytes);
    }

    void release(void* entry) {
        std::uint64_t* live = nullptr;
        std::memcpy(&live, static_cast<unsigned char*>(entry) - prefix_size, prefix_size);
        if (--*live == 0 && live != cursor_.live) {
            auto* chunk = reinterpret_cast<Chunk*>(live);
            chunk->next_spare = spare_;
            spare_ = chunk;
        }
    }

private:
    static constexpr std::size_t chunk_bytes = 64 * 1024;
    struct Chunk {
        std::uint64_t live = 0;
        Chunk* next_spare = nullptr;
        alignas(8) unsigned char bytes[chunk_bytes];
    };
    static_assert(std::is_standard_layout_v<Chunk>);
    Cursor cursor_;
    Chunk* spare_ = nullptr;
    std::vector<std::unique_ptr<Chunk>> chunks_;
};

} // namespace neura::nvm
