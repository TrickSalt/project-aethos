use core::ffi::{c_int, c_void};
use core::ptr::{self, NonNull};

/*
 * ============================================================================
 * PROJECT AETHOS // 02-mmap-arena (Rust 2024 Boundary-Tag Arena Allocator)
 * ============================================================================
 *
 * THEOLOGICAL & MYSTICAL ARCHITECTURE (GENESIS TO REVELATION):
 *
 * 1. BERESHIT & UNSAFE BOUNDARY (Genesis 1:1 — בְּרֵאשִׁית / "In the Beginning"):
 *    At the foundation of bare silicon, raw memory has no borrow checker—only
 *    virtual addresses and voltage potentials. Rust's `unsafe` keyword draws a
 *    sacred perimeter (like the boundary around Sinai, Exodus 19:12), isolating
 *    raw kernel mmap(2) pointer arithmetic behind safe, invariant-checked APIs.
 *
 * 2. CHOTAM HA-EMET & BOUNDARY TAGS (חֹתָם הָאֱמֶת / Revelation 22:13):
 *    Matching Arche (Header) and Telos (Footer) metadata + our 64-bit Canary
 *    Seal (0xAE0B04D2FFD3550A) enforce O(1) bidirectional coalescing and detect
 *    any byte written across the boundary.
 *
 * 3. DETERMINISTIC DROP (Ecclesiastes 3:1–2 — "A time to plant, and a time to uproot"):
 *    Implementing `Drop` for `MmapArena` guarantees `munmap(2)` returns all
 *    16 virtual pages (64 KiB) to the Linux kernel when the arena goes out of scope.
 * ============================================================================
 */

const ARENA_BYTES: usize = 64 * 1024;          // 64 KiB (16 x 4096-byte MMU pages)
const ALIGNMENT: usize = 16;                   // 16-byte x86_64 ABI alignment
const FLAG_ALLOCATED: usize = 1 << 0;          // Stolen LSB Bit 0
const SIZE_MASK: usize = !(ALIGNMENT - 1);     // ~0x0F
const CANARY_SEAL: u64 = 0xAE0B_04D2_FFD3_550A; // Chotam ha-Emet overflow seal
const POISON_ALLOC: u8 = 0xAA;
const POISON_FREE: u8 = 0xDD;

const PROT_READ: c_int = 0x1;
const PROT_WRITE: c_int = 0x2;
const MAP_PRIVATE: c_int = 0x02;
const MAP_ANONYMOUS: c_int = 0x20;
const MAP_FAILED: *mut c_void = !0usize as *mut c_void;

unsafe extern "C" {
    fn mmap(
        addr: *mut c_void,
        len: usize,
        prot: c_int,
        flags: c_int,
        fd: c_int,
        offset: isize,
    ) -> *mut c_void;
    fn munmap(addr: *mut c_void, len: usize) -> c_int;
}

#[repr(C, align(16))]
struct BlockHeader {
    size_and_flags: usize,
    next: Option<NonNull<BlockHeader>>,
}

#[repr(C)]
struct BlockFooter {
    size_and_flags: usize,
}

const _: () = assert!(core::mem::size_of::<BlockHeader>() == 16);
const _: () = assert!(core::mem::size_of::<BlockFooter>() == 8);

pub struct MmapArena {
    base: NonNull<u8>,
    capacity: usize,
    head: NonNull<BlockHeader>,
}

impl MmapArena {
    #[must_use]
    pub fn new() -> Self {
        let ptr = unsafe {
            mmap(
                ptr::null_mut(),
                ARENA_BYTES,
                PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS,
                -1,
                0,
            )
        };
        assert!(ptr != MAP_FAILED, "mmap(2) failed to allocate 64 KiB arena");

        let base = NonNull::new(ptr.cast::<u8>()).expect("mmap returned null");
        let head = base.cast::<BlockHeader>();

        unsafe {
            Self::set_meta(head, ARENA_BYTES, false);
            (*head.as_ptr()).next = None;
        }

        Self {
            base,
            capacity: ARENA_BYTES,
            head,
        }
    }

    const fn align_up16(n: usize) -> usize {
        (n + (ALIGNMENT - 1)) & SIZE_MASK
    }

    unsafe fn block_size(b: NonNull<BlockHeader>) -> usize {
        unsafe { (*b.as_ptr()).size_and_flags & SIZE_MASK }
    }

    unsafe fn is_allocated(b: NonNull<BlockHeader>) -> bool {
        unsafe { ((*b.as_ptr()).size_and_flags & FLAG_ALLOCATED) != 0 }
    }

    unsafe fn set_meta(b: NonNull<BlockHeader>, size: usize, allocated: bool) {
        let masked = size & SIZE_MASK;
        let tagged = masked | usize::from(allocated);
        unsafe {
            (*b.as_ptr()).size_and_flags = tagged;
            let ftr_ptr = b
                .as_ptr()
                .cast::<u8>()
                .add(masked - core::mem::size_of::<BlockFooter>())
                .cast::<BlockFooter>();
            (*ftr_ptr).size_and_flags = tagged;
        }
    }

    pub fn alloc(&mut self, requested_bytes: usize) -> Option<NonNull<u8>> {
        if requested_bytes == 0 {
            return None;
        }

        let overhead = core::mem::size_of::<u64>() + core::mem::size_of::<BlockFooter>();
        let needed = core::mem::size_of::<BlockHeader>() + Self::align_up16(requested_bytes + overhead);

        let mut curr_opt = Some(self.head);
        while let Some(curr) = curr_opt {
            unsafe {
                let curr_sz = Self::block_size(curr);
                if !Self::is_allocated(curr) && curr_sz >= needed {
                    if curr_sz >= needed + core::mem::size_of::<BlockHeader>() + ALIGNMENT {
                        let split_ptr = curr.as_ptr().cast::<u8>().add(needed).cast::<BlockHeader>();
                        let split = NonNull::new_unchecked(split_ptr);
                        Self::set_meta(split, curr_sz - needed, false);
                        (*split.as_ptr()).next = (*curr.as_ptr()).next;

                        Self::set_meta(curr, needed, true);
                        (*curr.as_ptr()).next = Some(split);
                    } else {
                        Self::set_meta(curr, curr_sz, true);
                    }

                    let payload = curr
                        .as_ptr()
                        .cast::<u8>()
                        .add(core::mem::size_of::<BlockHeader>());
                    ptr::write_bytes(payload, POISON_ALLOC, requested_bytes);
                    ptr::write_unaligned(payload.add(requested_bytes).cast::<u64>(), CANARY_SEAL);
                    return Some(NonNull::new_unchecked(payload));
                }
                curr_opt = (*curr.as_ptr()).next;
            }
        }
        None
    }

    /// # Safety
    /// `ptr` must have been allocated from this `MmapArena` with `requested_bytes`.
    pub unsafe fn free(&mut self, ptr: NonNull<u8>, requested_bytes: usize) -> bool {
        unsafe {
            let curr_ptr = ptr
                .as_ptr()
                .sub(core::mem::size_of::<BlockHeader>())
                .cast::<BlockHeader>();
            let curr = NonNull::new_unchecked(curr_ptr);

            // 1. Verify Chotam Canary Seal
            let observed = ptr::read_unaligned(ptr.as_ptr().add(requested_bytes).cast::<u64>());
            let seal_intact = observed == CANARY_SEAL;
            if !seal_intact {
                eprintln!(
                    "[ALERT] Boundary transgression at {:p}! Seal broken: 0x{:016X}",
                    ptr.as_ptr(),
                    observed
                );
            }

            // 2. Poison freed payload
            let total_sz = Self::block_size(curr);
            let poison_len =
                total_sz - core::mem::size_of::<BlockHeader>() - core::mem::size_of::<BlockFooter>();
            ptr::write_bytes(ptr.as_ptr(), POISON_FREE, poison_len);
            Self::set_meta(curr, total_sz, false);

            // 3. O(1) Forward Coalescing
            if let Some(nxt) = (*curr.as_ptr()).next {
                if !Self::is_allocated(nxt) {
                    let merged = Self::block_size(curr) + Self::block_size(nxt);
                    (*curr.as_ptr()).next = (*nxt.as_ptr()).next;
                    Self::set_meta(curr, merged, false);
                }
            }

            // 4. O(1) Backward Coalescing via Boundary Footer
            if curr.as_ptr().cast::<u8>() > self.base.as_ptr() {
                let prev_ftr = curr
                    .as_ptr()
                    .cast::<u8>()
                    .sub(core::mem::size_of::<BlockFooter>())
                    .cast::<BlockFooter>();
                if ((*prev_ftr).size_and_flags & FLAG_ALLOCATED) == 0 {
                    let prev_sz = (*prev_ftr).size_and_flags & SIZE_MASK;
                    let prev_ptr = curr.as_ptr().cast::<u8>().sub(prev_sz).cast::<BlockHeader>();
                    let prev_blk = NonNull::new_unchecked(prev_ptr);
                    (*prev_blk.as_ptr()).next = (*curr.as_ptr()).next;
                    Self::set_meta(prev_blk, prev_sz + Self::block_size(curr), false);
                }
            }

            seal_intact
        }
    }

    pub fn dump_map(&self, label: &str) {
        println!("=== Rust 2024 Arena Memory Map ({label}) ===");
        let mut curr_opt = Some(self.head);
        let mut idx = 0usize;
        while let Some(b) = curr_opt {
            unsafe {
                let offset = b.as_ptr().cast::<u8>().offset_from(self.base.as_ptr()) as usize;
                let sz = Self::block_size(b);
                let state = if Self::is_allocated(b) {
                    "ALLOCATED"
                } else {
                    "FREE     "
                };
                println!(
                    "  Block[{idx}] @ +0x{offset:04X} | Size: {sz:5} B | State: {state} | RawMeta: 0x{:04X}",
                    (*b.as_ptr()).size_and_flags
                );
                curr_opt = (*b.as_ptr()).next;
                idx += 1;
            }
        }
        println!();
    }
}

impl Default for MmapArena {
    fn default() -> Self {
        Self::new()
    }
}

impl Drop for MmapArena {
    fn drop(&mut self) {
        unsafe {
            munmap(self.base.as_ptr().cast::<c_void>(), self.capacity);
        }
    }
}

fn main() {
    println!("=== Project Aethos // 02-mmap-arena (Rust 2024 Boundary-Tag Arena) ===");
    let mut arena = MmapArena::new();

    let a = arena.alloc(24).expect("alloc a");
    let b = arena.alloc(100).expect("alloc b");                                          
let c = arena.alloc(512).expect("alloc c");
arena.dump_map("After 3 Allocations");
unsafe {
assert!(arena.free(b, 100));
assert!(arena.free(c, 512));
arena.dump_map("After Freeing B & C (Bidirectional O(1) Merge!)");
assert!(arena.free(a, 24));
arena.dump_map("After Freeing A (Full 64 KiB Reclaimed)");
}
}
#[cfg(test)]
mod tests {
use super::*;
#[test]
fn detects_canary_corruption_and_coalesces() {
let mut arena = MmapArena::new();
let victim = arena.alloc(16).expect("alloc victim");
unsafe {
// Deliberately overwrite 1 byte past the 16-byte allocation
*victim.as_ptr().add(16) = 0xFF;
assert!(!arena.free(victim, 16), "Canary seal must detect overflow!");
assert_eq!(MmapArena::block_size(arena.head), ARENA_BYTES);
}
}
}
