#include <stdbit.h>   // C23 standard bit-manipulation utilities (stdc_count_ones, etc.)
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// C23 compile-time constants (true typed constants, not preprocessor #define macros)
constexpr uint8_t  FRAME_MAGIC      = 0xAE;
constexpr uint8_t  FLAG_ONLINE      = 1u << 0; // 0b0000'0001 (Bit 0)
constexpr uint8_t  FLAG_ECC_OK      = 1u << 1; // 0b0000'0010 (Bit 1)
constexpr uint8_t  FLAG_THERMAL_WRN = 1u << 2; // 0b0000'0100 (Bit 2)
constexpr uint8_t  FLAG_IRQ_PENDING = 1u << 3; // 0b0000'1000 (Bit 3)

// Compile-time verification that our target architecture uses 8-bit bytes and 64-bit words
static_assert(sizeof(uint64_t) == 8, "Telemetry frame requires an 8-byte (64-bit) word.");

// Ripple-carry Full-Adder simulation over 16 bits (EGR 124 gate-level proof)
// Proves that hardware addition is purely XOR (sum) + AND/OR (carry propagation).
static uint16_t alu_add16(uint16_t a, uint16_t b, bool *carry_out) {
    uint16_t sum = 0;
    bool carry = false;

    for (uint8_t bit = 0; bit < 16; ++bit) {
        bool bit_a = (a >> bit) & 1u;
        bool bit_b = (b >> bit) & 1u;

        // Full-Adder equations:
        // S    = (A ^ B) ^ Cin
        // Cout = (A & B) | (Cin & (A ^ B))
        bool a_xor_b = bit_a ^ bit_b;
        bool s       = a_xor_b ^ carry;
        carry        = (bit_a & bit_b) | (carry & a_xor_b);

        if (s) {
            sum |= (uint16_t)(1u << bit);
        }
    }

    if (carry_out != nullptr) {
        *carry_out = carry;
    }
    return sum;
}

// Compute 16-bit Two's Complement negation at the gate level: (~x) + 1
static int16_t twos_complement_negate16(int16_t x) {
    uint16_t raw = (uint16_t)x;
    uint16_t inverted = ~raw; // Bitwise NOT (1's complement)
    uint16_t negated = alu_add16(inverted, 1u, nullptr);
    return (int16_t)negated;
}

// Compute XOR-folded 16-bit integrity seal over upper three 16-bit lanes
static uint16_t compute_checksum(uint8_t magic, uint8_t flags, uint16_t node_id, int16_t temp_delta) {
    uint16_t lane_hi  = ((uint16_t)magic << 8) | (uint16_t)flags;
    uint16_t lane_mid = node_id;
    uint16_t lane_lo  = (uint16_t)temp_delta;
    return lane_hi ^ lane_mid ^ lane_lo;
}

// Pack fields into a single 64-bit register word using shifts (<<) and bitwise OR (|)
static uint64_t pack_frame(uint8_t magic, uint8_t flags, uint16_t node_id, int16_t temp_delta) {
    uint16_t checksum = compute_checksum(magic, flags, node_id, temp_delta);

    return ((uint64_t)magic               << 56) |
           ((uint64_t)flags               << 48) |
           ((uint64_t)node_id             << 32) |
           ((uint64_t)(uint16_t)temp_delta << 16) |
           ((uint64_t)checksum            <<  0);
}

// Print all 64 bits grouped into nibbles (4-bit hex digits) for visual inspection
static void print_binary64(uint64_t word) {
    for (int bit = 63; bit >= 0; --bit) {
        putchar(((word >> bit) & 1ULL) ? '1' : '0');
        if (bit > 0 && (bit % 4) == 0) {
            putchar('_');
        }
    }
    putchar('\n');
}

int main(void) {
    constexpr uint16_t node_id    = 0x04D2; // 1234 in decimal
    constexpr int16_t  temp_delta = -45;    // -4.5 C in Two's Complement (0xFFD3)
    constexpr uint8_t  flags      = FLAG_ONLINE | FLAG_ECC_OK | FLAG_IRQ_PENDING;

    uint64_t frame = pack_frame(FRAME_MAGIC, flags, node_id, temp_delta);

    printf("=== Project Aethos // 01-bitframe (C23 Reference) ===\n");
    printf("Packed 64-bit Frame (Hex): 0x%016llX\n", (unsigned long long)frame);
    printf("Packed 64-bit Frame (Bin): ");
    print_binary64(frame);

    // Hardware population count via C23 <stdbit.h> (compiles to x86 POPCNT instruction)
    printf("Active High Bits (POPCNT): %u / 64\n", stdc_count_ones(frame));

    // Inspect physical little-endian byte layout in RAM using memcpy (strict-aliasing safe)
    uint8_t ram_bytes[8];
    memcpy(ram_bytes, &frame, sizeof(ram_bytes));
    printf("Little-Endian RAM Layout : ");
    for (size_t i = 0; i < 8; ++i) {
        printf("[%zu]=0x%02X ", i, ram_bytes[i]);
    }
    printf("\n\n");

    // Unpack fields using right-shifts (>>) and bitmasks (&)
    uint8_t  rx_magic   = (uint8_t)((frame >> 56) & 0xFFu);
    uint8_t  rx_flags   = (uint8_t)((frame >> 48) & 0xFFu);
    uint16_t rx_node    = (uint16_t)((frame >> 32) & 0xFFFFu);
    int16_t  rx_temp    = (int16_t)((frame >> 16) & 0xFFFFu);
    uint16_t rx_csum    = (uint16_t)(frame & 0xFFFFu);
    uint16_t calc_csum  = compute_checksum(rx_magic, rx_flags, rx_node, rx_temp);

    printf("--- Unpacked Telemetry & EGR 124 ALU Verification ---\n");
    printf("Magic Seal  : 0x%02X (%s)\n", rx_magic, rx_magic == FRAME_MAGIC ? "VALID" : "CORRUPT");
    printf("Status Flags: 0x%02X [ONLINE=%d, ECC_OK=%d, THERMAL_WRN=%d, IRQ=%d]\n",
           rx_flags,
           (rx_flags & FLAG_ONLINE) != 0,
           (rx_flags & FLAG_ECC_OK) != 0,
           (rx_flags & FLAG_THERMAL_WRN) != 0,
           (rx_flags & FLAG_IRQ_PENDING) != 0);
    printf("Node ID     : %u (0x%04X)\n", rx_node, rx_node);
    printf("Temp Delta  : %d tenths C (Raw Two's Complement: 0x%04X)\n", rx_temp, (uint16_t)rx_temp);
    printf("Gate Negate : ~(%d) + 1 = %+d tenths C (Verified via 16-bit Full-Adder)\n",
           rx_temp, twos_complement_negate16(rx_temp));
    printf("Checksum    : 0x%04X vs Expected 0x%04X (%s)\n",
           rx_csum, calc_csum, rx_csum == calc_csum ? "PASS" : "FAIL");

    return 0;
}
