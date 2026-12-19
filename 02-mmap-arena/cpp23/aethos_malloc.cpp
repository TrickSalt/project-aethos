#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory_resource>
#include <print>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

/*
 * ============================================================================
 * PROJECT AETHOS // 02-mmap-arena (C++23 std::pmr::memory_resource Engine)
 * ============================================================================
 *
 * THEOLOGICAL & MYSTICAL ARCHITECTURE (GENESIS TO REVELATION):
 *
 * 1. RUACH ELOHIM & RAII LIFECYCLE (Genesis 1:2 & Ecclesiastes 12:7):
 *    "And the Spirit of God was hovering (מְרַחֶפֶת / merachefet) over the face
 *    of the waters." In C++23, RAII (Resource Acquisition Is Initialization)
 *    binds the life of the virtual memory arena to the lifetime of a sovereign
 *    object: constructed at birth (mmap), governed in order, and returned
 *    faithfully to the kernel at the end (~MmapArenaResource -> munmap).
 *
 * 2. LOGOS BECOME FLESH (John 1:14 — Καὶ ὁ Λόγος σὰρξ ἐγένετο):
 *    Abstract allocator interface (std::pmr::memory_resource) takes concrete
 *    flesh in silicon—allowing high-level std::pmr::vector nodes to dwell
 *    directly inside our sculpted 64 KiB virtual pages without touching glibc.
 *
 * 3. ALPHA & OMEGA BOUNDARY TAGS (Revelation 22:13 — ἡ ἀρχὴ καὶ τὸ τέλος):
 *    Matching Arche (Header) and Telos (Footer) boundary tags plus our
 *    64-bit Chotam ha-Emet Canary Seal (0xAE0B04D2FFD3550A) enforce O(1)
 *    bidirectional coalescing and tamper detection.
 * ============================================================================
 */

class MmapArenaResource final : public std::pmr::memory_resource {
public:
    static constexpr std::size_t   kArenaBytes    = 64 * 1024;          // 64 KiB (16 MMU pages)
    static constexpr std::size_t   kAlignment     = 16;                 // 16-byte ABI boundary
    static constexpr std::size_t   kFlagAllocated = 1ULL << 0;          // Stolen LSB Bit 0
    static constexpr std::size_t   kSizeMask      = ~(kAlignment - 1);  // ~0x0F
    static constexpr std::uint64_t kCanarySeal    = 0xAE0B04D2FFD3550A; // Chotam ha-Emet
    static constexpr std::uint8_t  kPoisonAlloc   = 0xAA;
    static constexpr std::uint8_t  kPoisonFree    = 0xDD;

    struct BlockHeader {
        std::size_t  size_and_flags;
        BlockHeader* next;
    };

    struct BlockFooter {
        std::size_t size_and_flags;
    };

    static_assert(sizeof(BlockHeader) == 16, "BlockHeader must be 16 bytes.");
    static_assert(sizeof(BlockFooter) == 8,  "BlockFooter must be 8 bytes.");

    MmapArenaResource() {
        const long page_sz = ::sysconf(_SC_PAGESIZE);
        std::println("[kernel] Host MMU page size: {} bytes | Summoning {} bytes via mmap(2)...",
                     page_sz, kArenaBytes);

        void* mem = ::mmap(nullptr, kArenaBytes, PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mem == MAP_FAILED) {
            std::println(stderr, "[FATAL] mmap(2) failed.");
            std::abort();
        }

        base_ = static_cast<std::uint8_t*>(mem);
        head_ = static_cast<BlockHeader*>(mem);
        set_meta(head_, kArenaBytes, false);
        head_->next = nullptr;
    }

    ~MmapArenaResource() override {
        if (base_ != nullptr) {
            ::munmap(base_, kArenaBytes);
            base_ = nullptr;
            head_ = nullptr;
        }
    }

    MmapArenaResource(const MmapArenaResource&) = delete;
    MmapArenaResource& operator=(const MmapArenaResource&) = delete;

    void dump_map(const char* label) const {
        std::println("=== C++23 PMR Arena Memory Map ({}) ===", label);
        std::size_t idx = 0;
        for (const BlockHeader* b = head_; b != nullptr; b = b->next, ++idx) {
            const auto offset = static_cast<std::size_t>(
                reinterpret_cast<const std::uint8_t*>(b) - base_);
            std::println("  Block[{}] @ +0x{:04X} | Size: {:5} B | State: {} | RawMeta: 0x{:04X}",
                         idx, offset, block_size(b),
                         is_allocated(b) ? "ALLOCATED" : "FREE     ",
                         b->size_and_flags);
        }
        std::println("");
    }

protected:
    void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        const std::size_t eff_align = std::max(alignment, kAlignment);
        const std::size_t overhead  = sizeof(std::uint64_t) + sizeof(BlockFooter);
        const std::size_t needed    = sizeof(BlockHeader) + align_up(bytes + overhead, eff_align);

        for (BlockHeader* curr = head_; curr != nullptr; curr = curr->next) {
            const std::size_t curr_sz = block_size(curr);
            if (!is_allocated(curr) && curr_sz >= needed) {
                if (curr_sz >= needed + sizeof(BlockHeader) + kAlignment) {
                    auto* split = reinterpret_cast<BlockHeader*>(
                        reinterpret_cast<std::uint8_t*>(curr) + needed);
                    set_meta(split, curr_sz - needed, false);
                    split->next = curr->next;

                    set_meta(curr, needed, true);
                    curr->next = split;
                } else {
                    set_meta(curr, curr_sz, true);
                }

                auto* payload = reinterpret_cast<std::uint8_t*>(curr) + sizeof(BlockHeader);
                std::memset(payload, kPoisonAlloc, bytes);
                std::memcpy(payload + bytes, &kCanarySeal, sizeof(kCanarySeal));
                return payload;
            }
        }
        throw std::bad_alloc{};
    }

    void do_deallocate(void* p, std::size_t bytes, std::size_t /*alignment*/) override {
        if (p == nullptr) return;

        auto* curr = reinterpret_cast<BlockHeader*>(
            static_cast<std::uint8_t*>(p) - sizeof(BlockHeader));

        std::uint64_t observed = 0;
        std::memcpy(&observed, static_cast<std::uint8_t*>(p) + bytes, sizeof(observed));
        if (observed != kCanarySeal) {
            std::println(stderr, "[ALERT] Boundary transgression at {:p}! Seal broken: 0x{:016X}",
                         p, observed);
        }

        const std::size_t total_sz = block_size(curr);
        std::memset(p, kPoisonFree, total_sz - sizeof(BlockHeader) - sizeof(BlockFooter));
        set_meta(curr, total_sz, false);

        // O(1) Forward Coalescing
        if (curr->next != nullptr && !is_allocated(curr->next)) {
            BlockHeader* nxt = curr->next;
            const std::size_t merged = block_size(curr) + block_size(nxt);
            curr->next = nxt->next;
            set_meta(curr, merged, false);
        }

        // O(1) Backward Coalescing via Boundary Footer
        if (reinterpret_cast<std::uint8_t*>(curr) > base_) {
            const auto* prev_ftr = reinterpret_cast<const BlockFooter*>(
                reinterpret_cast<std::uint8_t*>(curr) - sizeof(BlockFooter));
            if ((prev_ftr->size_and_flags & kFlagAllocated) == 0) {
                const std::size_t prev_sz = prev_ftr->size_and_flags & kSizeMask;
                auto* prev_blk = reinterpret_cast<BlockHeader*>(
                    reinterpret_cast<std::uint8_t*>(curr) - prev_sz);
                prev_blk->next = curr->next;
                set_meta(prev_blk, prev_sz + block_size(curr), false);
            }
        }
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == &other;
    }

private:
    static constexpr std::size_t align_up(std::size_t n, std::size_t align) noexcept {
        return (n + (align - 1)) & ~(align - 1);
    }

    static constexpr std::size_t block_size(const BlockHeader* b) noexcept {
        return b->size_and_flags & kSizeMask;
    }

    static constexpr bool is_allocated(const BlockHeader* b) noexcept {
        return (b->size_and_flags & kFlagAllocated) != 0;
    }

    static void set_meta(BlockHeader* b, std::size_t size, bool alloc) noexcept {
        const std::size_t tagged = (size & kSizeMask) | (alloc ? kFlagAllocated : 0ULL);
        b->size_and_flags = tagged;
        auto* ftr = reinterpret_cast<BlockFooter*>(
            reinterpret_cast<std::uint8_t*>(b) + (size & kSizeMask) - sizeof(BlockFooter));
        ftr->size_and_flags = tagged;
    }

    std::uint8_t* base_{nullptr};
    BlockHeader*  head_{nullptr};
};

int main() {
    std::println("=== Project Aethos // 02-mmap-arena (C++23 std::pmr::memory_resource) ===");
    MmapArenaResource arena;

    {
        // Standard C++ std::pmr::vector allocating directly inside our 64 KiB kernel mmap arena!
        std::pmr::vector<std::uint64_t> telemetry_stream{&arena};
        telemetry_stream.reserve(16); // Allocates 16 * 8 = 128 bytes inside our arena
        for (std::uint64_t i = 1; i <= 16; ++i) {
            telemetry_stream.push_back(0xAE00ULL + i);
        }
        arena.dump_map("While std::pmr::vector<uint64_t> (16 elems) Lives in Arena");
    } // <-- RAII scope exit automatically calls do_deallocate()!

    arena.dump_map("After std::pmr::vector Scope Exit (O(1) Reclaimed)");
    return 0;
}
