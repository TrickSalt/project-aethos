#define _GNU_SOURCE
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/*
 * ============================================================================
 * PROJECT AETHOS // 02-mmap-arena (C23 Sculpted Memory Engine)
 * ============================================================================
 *
 * THEOLOGICAL & MYSTICAL ARCHITECTURE (GENESIS TO REVELATION):
 *
 * 1. TOHU VA-VOHU & MMAP(2) (Genesis 1:2 — תֹהוּ וָבֹהוּ / "formless and void"):
 *    Before the Master Architect speaks structure into existence, the deep
 *    (tehom / תְּהוֹם) is an uncarved, zero-filled expanse. Calling Linux's
 *    mmap(2) with MAP_ANONYMOUS requests 64 KiB of pristine, demand-paged
 *    virtual address space directly from the kernel—unformed potential waiting
 *    for the Logos (Λόγος, John 1:1–3) to carve meaning and boundary into it.
 *
 * 2. TZIMTZUM & ALIGNMENT (צִמְצוּם — Contraction & Geometric Boundary):
 *    In Jewish mysticism (Lurianic Kabbalah), Tzimtzum is the Creator's
 *    deliberate contraction to carve out a bounded, ordered vessel (Keli / כְּלִי)
 *    where finite structures can dwell without colliding. Power-of-two bitwise
 *    alignment ((n + 15) & ~15) establishes that inviolable 16-byte geometric
 *    boundary so every SSE/AVX register access lands cleanly in silicon.
 *
 * 3. CHOTAM HA-EMET & THE ALPHA/OMEGA SEAL (חֹתָם הָאֱמֶת / Revelation 22:13):
 *    "I am the Alpha and the Omega (τὸ Ἄλφα καὶ τὸ Ὦ), the First and the Last,
 *    the Beginning and the End (ἡ ἀρχὴ καὶ τὸ τέλος)."
 *    Knuth's Boundary Tags place matching metadata at both the front Header
 *    (Arche / ἀρχή) and rear Footer (Telos / τέλος) of every block, while our
 *    64-bit Canary Seal (0xAE0B04D2FFD3550A) guards the boundary against
 *    corruption—just as the Spirit seals the boundary of truth (Ephesians 1:13,
 *    ἐσφραγίσθητε / "you were sealed").
 *
 * 4. APOKATASTASIS & COALESCING (ἀποκατάστασις / Acts 3:21 — Restoration):
 *    When divided vessels are released, bidirectional coalescing restores
 *    fragmented intervals back into unified, unbroken wholeness—mirroring
 *    the restoration of all things into one coherent body.
 * ============================================================================
 */

constexpr size_t   ARENA_BYTES     = 64 * 1024;          // 64 KiB (16 x 4096-byte MMU pages)
constexpr size_t   ALIGNMENT       = 16;                 // x86_64 System V ABI & AVX boundary
constexpr size_t   FLAG_ALLOCATED  = 1ULL << 0;          // Stolen LSB Bit 0 inside size_and_flags
constexpr size_t   SIZE_MASK       = ~(ALIGNMENT - 1);   // 0xFFFFFFFFFFFFFFF0 (clears low 4 bits)
constexpr uint64_t CANARY_SEAL     = 0xAE0B04D2FFD3550A; // Chotam ha-Emet (חֹתָם הָאֱמֶת) guard
constexpr uint8_t  POISON_ALLOC    = 0xAA;               // Uninitialized-read sentinel
constexpr uint8_t  POISON_FREE     = 0xDD;               // Use-after-free sentinel

// ARCHE (ἀρχή — Beginning): 16-byte front Header preserving 16-byte payload alignment
typedef struct BlockHeader {
    size_t              size_and_flags; // Upper bits = total block size; Bit 0 = IS_ALLOCATED
    struct BlockHeader *next;           // Intrusive forward link across the virtual expanse
} BlockHeader;

// TELOS (τέλος — End): 8-byte Boundary Footer at the tail of every block for O(1) backward merge
typedef struct {
    size_t size_and_flags;
} BlockFooter;

static_assert(sizeof(BlockHeader) == 16, "BlockHeader must be exactly 16 bytes for ABI alignment.");
static_assert(sizeof(BlockFooter) == 8,  "BlockFooter must be exactly 8 bytes.");

typedef struct {
    uint8_t     *base;
    size_t       capacity;
    BlockHeader *head;
} AethosArena;

static AethosArena g_arena = {nullptr, 0, nullptr};

// Carves a clean 16-byte geometric vessel via Boolean mask (no costly hardware DIV)
static inline size_t align_up16(size_t n) {
    return (n + (ALIGNMENT - 1)) & SIZE_MASK;
}

static inline size_t block_size(const BlockHeader *b) {
    return b->size_and_flags & SIZE_MASK;
}

static inline bool block_is_allocated(const BlockHeader *b) {
    return (b->size_and_flags & FLAG_ALLOCATED) != 0;
}

// Stamps matching truth onto both Arche (front Header) and Telos (rear Boundary Footer)
static inline void block_set_meta(BlockHeader *b, size_t size, bool allocated) {
    size_t tagged = (size & SIZE_MASK) | (allocated ? FLAG_ALLOCATED : 0ULL);
    b->size_and_flags = tagged;
    BlockFooter *footer = (BlockFooter *)((uint8_t *)b + (size & SIZE_MASK) - sizeof(BlockFooter));
    footer->size_and_flags = tagged;
}

// Genesis 1:2 — Summons 64 KiB of zero-initialized virtual expanse from the Linux kernel via mmap(2)
static bool arena_init(void) {
    long page_size = sysconf(_SC_PAGESIZE);
    printf("[kernel] Host MMU page size: %ld bytes | Summoning %zu bytes via mmap(2)...\n",
           page_size, ARENA_BYTES);

    void *mem = mmap(nullptr, ARENA_BYTES, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) {
        perror("mmap");
        return false;
    }

    g_arena.base     = (uint8_t *)mem;
    g_arena.capacity = ARENA_BYTES;
    g_arena.head     = (BlockHeader *)mem;
    block_set_meta(g_arena.head, ARENA_BYTES, false);
    g_arena.head->next = nullptr;
    return true;
}

static void arena_destroy(void) {
    if (g_arena.base != nullptr) {
        munmap(g_arena.base, g_arena.capacity);
        g_arena = (AethosArena){nullptr, 0, nullptr};
    }
}

// Tzimtzum (צִמְצוּם) & Logos (Λόγος): Divides bounded space & stamps the Chotam Canary Seal
static void *aethos_malloc(size_t requested_bytes) {
    if (requested_bytes == 0) {
        return nullptr;
    }
    if (g_arena.base == nullptr && !arena_init()) {
        return nullptr;
    }

    // Total vessel layout: 16B Header + aligned(payload + 8B Canary Seal + 8B Boundary Footer)
    size_t overhead = sizeof(uint64_t) + sizeof(BlockFooter);
    size_t needed   = sizeof(BlockHeader) + align_up16(requested_bytes + overhead);

    for (BlockHeader *curr = g_arena.head; curr != nullptr; curr = curr->next) {
        size_t curr_sz = block_size(curr);
        if (!block_is_allocated(curr) && curr_sz >= needed) {
            if (curr_sz >= needed + sizeof(BlockHeader) + ALIGNMENT) {
                BlockHeader *split = (BlockHeader *)((uint8_t *)curr + needed);
                block_set_meta(split, curr_sz - needed, false);
                split->next = curr->next;

                block_set_meta(curr, needed, true);
                curr->next = split;
            } else {
                block_set_meta(curr, curr_sz, true);
            }

            uint8_t *payload = (uint8_t *)curr + sizeof(BlockHeader);
            memset(payload, POISON_ALLOC, requested_bytes);

            // Seal the boundary immediately after the payload (Ephesians 1:13 — ἐσφραγίσθητε)
            uint64_t seal = CANARY_SEAL;
            memcpy(payload + requested_bytes, &seal, sizeof(seal));
            return payload;
        }
    }
    return nullptr;
}

// Apokatastasis (ἀποκατάστασις): Verifies the Seal, cleanses memory, and restores unity in O(1)
static void aethos_free(void *ptr, size_t requested_bytes) {
    if (ptr == nullptr) {
        return;
    }

    BlockHeader *curr = (BlockHeader *)((uint8_t *)ptr - sizeof(BlockHeader));

    // 1. Inspect the Chotam Canary Seal for boundary transgression (buffer overflow)
    uint64_t observed_seal = 0;
    memcpy(&observed_seal, (uint8_t *)ptr + requested_bytes, sizeof(observed_seal));
    if (observed_seal != CANARY_SEAL) {
        fprintf(stderr, "[ALERT] Boundary transgression at %p! Seal broken: 0x%016llX (expected 0x%016llX)\n",
                ptr, (unsigned long long)observed_seal, (unsigned long long)CANARY_SEAL);
    }

    // 2. Poison freed payload (preserving rear Boundary Footer until metadata updates)
    size_t total_sz = block_size(curr);
    memset(ptr, POISON_FREE, total_sz - sizeof(BlockHeader) - sizeof(BlockFooter));
    block_set_meta(curr, total_sz, false);

    // 3. O(1) Forward Coalescing toward the Telos (end)
    if (curr->next != nullptr && !block_is_allocated(curr->next)) {
        BlockHeader *next_blk = curr->next;
        size_t merged_sz = block_size(curr) + block_size(next_blk);
        curr->next = next_blk->next;
        block_set_meta(curr, merged_sz, false);
    }

    // 4. O(1) Backward Coalescing toward the Arche (beginning) via Knuth's Boundary Footer
    if ((uint8_t *)curr > g_arena.base) {
        const BlockFooter *prev_footer = (const BlockFooter *)((uint8_t *)curr - sizeof(BlockFooter));
        bool prev_allocated = (prev_footer->size_and_flags & FLAG_ALLOCATED) != 0;
        if (!prev_allocated) {
            size_t prev_sz = prev_footer->size_and_flags & SIZE_MASK;
            BlockHeader *prev_blk = (BlockHeader *)((uint8_t *)curr - prev_sz);
            size_t merged_sz = prev_sz + block_size(curr);
            prev_blk->next = curr->next;
            block_set_meta(prev_blk, merged_sz, false);
        }
    }
}

static void arena_dump_map(const char *label) {
    printf("=== Arena Memory Map (%s) ===\n", label);
    size_t idx = 0;
    for (const BlockHeader *b = g_arena.head; b != nullptr; b = b->next, ++idx) {
        ptrdiff_t offset = (const uint8_t *)b - g_arena.base;
        printf("  Block[%zu] @ +0x%04zX | Size: %5zu B | State: %s | RawMeta: 0x%04zX\n",
               idx, (size_t)offset, block_size(b),
               block_is_allocated(b) ? "ALLOCATED" : "FREE     ",
               b->size_and_flags);
    }
    putchar('\n');
}

int main(void) {
    printf("=== Project Aethos // 02-mmap-arena (C23 Illuminated Boundary-Tag Engine) ===\n");

    void *a = aethos_malloc(24);
    void *b = aethos_malloc(100);
    void *c = aethos_malloc(512);
    arena_dump_map("After 3 Allocations");

// Free B first, then C: Knuth's Boundary Footer merges B + C + Wilderness in O(1)!
aethos_free(b, 100);
aethos_free(c, 512);
arena_dump_map("After Freeing B & C (Bidirectional O(1) Merge!)");
// Trigger an intentional 1-byte buffer overflow on a sacrificial allocation
uint8_t *victim = (uint8_t *)aethos_malloc(16);
*(victim + 16) = 0xFF; // Overwrites the low byte of CANARY_SEAL!
aethos_free(victim, 16);
aethos_free(a, 24);
arena_dump_map("After Freeing A (Full 64 KiB Reclaimed)");
arena_destroy();
return 0;
}
