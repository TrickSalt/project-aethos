// Guarantee identical ABI & memory layout to a raw 64-bit hardware register (u64)
#[repr(transparent)]
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct BitFrame(u64);

pub mod flags {
    pub const ONLINE: u8      = 1 << 0;
    pub const ECC_OK: u8      = 1 << 1;
    pub const THERMAL_WRN: u8 = 1 << 2;
    pub const IRQ_PENDING: u8 = 1 << 3;
}

impl BitFrame {
    pub const MAGIC: u8 = 0xAE;

    /// Ripple-carry Full-Adder over 16 bits (EGR 124 gate-level proof)
    #[must_use]
    pub const fn alu_add16(a: u16, b: u16) -> (u16, bool) {
        let mut sum: u16 = 0;
        let mut carry = false;
        let mut bit: u8 = 0;

        while bit < 16 {
            let bit_a = ((a >> bit) & 1) != 0;
            let bit_b = ((b >> bit) & 1) != 0;
            let a_xor_b = bit_a ^ bit_b;
            let s = a_xor_b ^ carry;
            carry = (bit_a && bit_b) || (carry && a_xor_b);

            if s {
                sum |= 1u16 << bit;
            }
            bit += 1;
        }
        (sum, carry)
    }

    /// 16-bit Two's Complement negation at the gate level: (!x) + 1
    #[must_use]
    pub const fn twos_complement_negate16(x: i16) -> i16 {
        let inverted = !(x as u16);
        let (negated, _carry) = Self::alu_add16(inverted, 1);
        negated as i16
    }

    #[must_use]
    pub const fn compute_checksum(magic: u8, status_flags: u8, node_id: u16, temp_delta: i16) -> u16 {
        let lane_hi = ((magic as u16) << 8) | (status_flags as u16);
        lane_hi ^ node_id ^ (temp_delta as u16)
    }

    #[must_use]
    pub const fn pack(status_flags: u8, node_id: u16, temp_delta: i16) -> Self {
        let csum = Self::compute_checksum(Self::MAGIC, status_flags, node_id, temp_delta);
        let word = ((Self::MAGIC as u64)        << 56)
            | ((status_flags as u64)            << 48)
            | ((node_id as u64)                 << 32)
            | (((temp_delta as u16) as u64)     << 16)
            | (csum as u64);
        Self(word)
    }

    #[must_use]
    pub const fn raw(self) -> u64 { self.0 }

    #[must_use]
    pub const fn magic(self) -> u8 { ((self.0 >> 56) & 0xFF) as u8 }

    #[must_use]
    pub const fn flags(self) -> u8 { ((self.0 >> 48) & 0xFF) as u8 }

    #[must_use]
    pub const fn node_id(self) -> u16 { ((self.0 >> 32) & 0xFFFF) as u16 }

    #[must_use]
    pub const fn temp_delta(self) -> i16 { ((self.0 >> 16) & 0xFFFF) as i16 }

    #[must_use]
    pub const fn checksum(self) -> u16 { (self.0 & 0xFFFF) as u16 }

    #[must_use]
    pub const fn has_flag(self, mask: u8) -> bool { (self.flags() & mask) != 0 }

    #[must_use]
    pub const fn is_valid(self) -> bool {
        self.magic() == Self::MAGIC
            && self.checksum()
                == Self::compute_checksum(self.magic(), self.flags(), self.node_id(), self.temp_delta())
    }

    #[must_use]
    pub const fn popcount(self) -> u32 { self.0.count_ones() }

    #[must_use]
    pub const fn to_le_bytes(self) -> [u8; 8] { self.0.to_le_bytes() }
}

fn main() {
    let frame = BitFrame::pack(
        flags::ONLINE | flags::ECC_OK | flags::IRQ_PENDING,
        0x04D2,
        -45,
    );
    let bytes = frame.to_le_bytes();

    println!("=== Project Aethos // 01-bitframe (Rust 2024 Newtype) ===");
    println!("Packed 64-bit Frame (Hex): 0x{:016X}", frame.raw());
    println!("Active High Bits (POPCNT): {} / 64", frame.popcount());
    print!("Little-Endian RAM Layout : ");
    for (i, b) in bytes.iter().enumerate() {
        print!("[{}]=0x{:02X} ", i, b);
    }
    println!("\n");

    println!("--- Unpacked Telemetry & Rust Invariant Verification ---");
    println!(
        "Magic Seal  : 0x{:02X} ({})",
        frame.magic(),
        if frame.is_valid() { "VALID" } else { "CORRUPT" }
    );
    println!(
        "Status Flags: 0x{:02X} [ONLINE={}, ECC_OK={}, THERMAL_WRN={}, IRQ={}]",
        frame.flags(),
        frame.has_flag(flags::ONLINE),
        frame.has_flag(flags::ECC_OK),
        frame.has_flag(flags::THERMAL_WRN),
        frame.has_flag(flags::IRQ_PENDING)
    );
    println!("Node ID     : {} (0x{:04X})", frame.node_id(), frame.node_id());
    println!(
        "Temp Delta  : {} tenths C (Raw Two's Complement: 0x{:04X})",
        frame.temp_delta(),
        frame.temp_delta() as u16
    );
    println!(
        "Gate Negate : ~({}) + 1 = {:+} tenths C",
        frame.temp_delta(),
        BitFrame::twos_complement_negate16(frame.temp_delta())
    );
    println!(
        "Checksum    : 0x{:04X} ({})",
        frame.checksum(),
        if frame.is_valid() { "PASS" } else { "FAIL" }
    );
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn verifies_canonical_frame_and_gate_alu() {
        let f = BitFrame::pack(flags::ONLINE | flags::ECC_OK | flags::IRQ_PENDING, 0x04D2, -45);
        assert_eq!(f.raw(), 0xAE0B04D2FFD3550A);
        assert!(f.is_valid());
        assert_eq!(f.popcount(), 32);
        assert_eq!(BitFrame::twos_complement_negate16(f.temp_delta()), 45);
        assert_eq!(f.to_le_bytes(), [0x0A, 0x55, 0xD3, 0xFF, 0xD2, 0x04, 0x0B, 0xAE]);
    }
}
