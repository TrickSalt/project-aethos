#include <array>
#include <bit>      // C++20/23 std::bit_cast, std::popcount, std::endian
#include <cstdint>
#include <cstdio>
#include <print>    // C++23 formatted I/O (std::println)

// Compile-time verification that TrickSalt's Haswell CPU is Little-Endian
static_assert(std::endian::native == std::endian::little,
              "Aethos BitFrame assumes little-endian host byte order.");

enum class StatusFlag : std::uint8_t {
    Online     = 1u << 0,
    EccOk      = 1u << 1,
    ThermalWrn = 1u << 2,
    IrqPending = 1u << 3,
};

constexpr std::uint8_t operator|(StatusFlag lhs, StatusFlag rhs) noexcept {
    return static_cast<std::uint8_t>(lhs) | static_cast<std::uint8_t>(rhs);
}

constexpr std::uint8_t operator|(std::uint8_t lhs, StatusFlag rhs) noexcept {
    return lhs | static_cast<std::uint8_t>(rhs);
}

class BitFrame {
public:
    static constexpr std::uint8_t kMagic = 0xAE;

    // Full-Adder gate simulation evaluated at compile time (consteval/constexpr)
    [[nodiscard]] static constexpr std::uint16_t alu_add16(
        std::uint16_t a, std::uint16_t b, bool* carry_out = nullptr) noexcept {
        std::uint16_t sum = 0;
        bool carry = false;

        for (std::uint8_t bit = 0; bit < 16; ++bit) {
            const bool bit_a   = ((a >> bit) & 1u) != 0;
            const bool bit_b   = ((b >> bit) & 1u) != 0;
            const bool a_xor_b = bit_a ^ bit_b;
            const bool s       = a_xor_b ^ carry;
            carry              = (bit_a && bit_b) || (carry && a_xor_b);

            if (s) {
                sum |= static_cast<std::uint16_t>(1u << bit);
            }
        }
        if (carry_out != nullptr) {
            *carry_out = carry;
        }
        return sum;
    }

    [[nodiscard]] static constexpr std::int16_t twos_complement_negate16(std::int16_t x) noexcept {
        const auto inverted = static_cast<std::uint16_t>(~static_cast<std::uint16_t>(x));
        return static_cast<std::int16_t>(alu_add16(inverted, 1u));
    }

    [[nodiscard]] static constexpr std::uint16_t compute_checksum(
        std::uint8_t magic, std::uint8_t flags, std::uint16_t node_id, std::int16_t temp_delta) noexcept {
        const auto lane_hi = static_cast<std::uint16_t>(
            (static_cast<std::uint16_t>(magic) << 8) | flags);
        return static_cast<std::uint16_t>(lane_hi ^ node_id ^ static_cast<std::uint16_t>(temp_delta));
    }

    [[nodiscard]] static constexpr BitFrame pack(
        std::uint8_t flags, std::uint16_t node_id, std::int16_t temp_delta) noexcept {
        const std::uint16_t csum = compute_checksum(kMagic, flags, node_id, temp_delta);
        const std::uint64_t word =
            (static_cast<std::uint64_t>(kMagic)                           << 56) |
            (static_cast<std::uint64_t>(flags)                            << 48) |
            (static_cast<std::uint64_t>(node_id)                          << 32) |
            (static_cast<std::uint64_t>(static_cast<std::uint16_t>(temp_delta)) << 16) |
            (static_cast<std::uint64_t>(csum)                             <<  0);
        return BitFrame{word};
    }

    [[nodiscard]] constexpr std::uint64_t raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr std::uint8_t  magic() const noexcept { return static_cast<std::uint8_t>((raw_ >> 56) & 0xFFu); }
    [[nodiscard]] constexpr std::uint8_t  flags() const noexcept { return static_cast<std::uint8_t>((raw_ >> 48) & 0xFFu); }
    [[nodiscard]] constexpr std::uint16_t node_id() const noexcept { return static_cast<std::uint16_t>((raw_ >> 32) & 0xFFFFu); }
    [[nodiscard]] constexpr std::int16_t  temp_delta() const noexcept { return static_cast<std::int16_t>((raw_ >> 16) & 0xFFFFu); }
    [[nodiscard]] constexpr std::uint16_t checksum() const noexcept { return static_cast<std::uint16_t>(raw_ & 0xFFFFu); }

    [[nodiscard]] constexpr bool has_flag(StatusFlag f) const noexcept {
        return (flags() & static_cast<std::uint8_t>(f)) != 0;
    }

    [[nodiscard]] constexpr bool is_valid() const noexcept {
        return magic() == kMagic &&
               checksum() == compute_checksum(magic(), flags(), node_id(), temp_delta());
    }

    [[nodiscard]] constexpr int popcount() const noexcept {
        return std::popcount(raw_);
    }

    // Zero-UB, constexpr reinterpretation of the 64-bit register into 8 RAM bytes
    [[nodiscard]] constexpr std::array<std::uint8_t, 8> to_le_bytes() const noexcept {
        return std::bit_cast<std::array<std::uint8_t, 8>>(raw_);
    }

private:
    explicit constexpr BitFrame(std::uint64_t raw) noexcept : raw_{raw} {}
    std::uint64_t raw_;
};

// Prove at COMPILE TIME (inside the compiler's constant evaluator!) that packing,
// unpacking, checksum validation, and gate-level negation produce the exact invariant:
constexpr auto kCompileTimeFrame = BitFrame::pack(
    StatusFlag::Online | StatusFlag::EccOk | StatusFlag::IrqPending,
    0x04D2,
    -45);

static_assert(kCompileTimeFrame.raw() == 0xAE0B04D2FFD3550AULL);
static_assert(kCompileTimeFrame.is_valid());
static_assert(kCompileTimeFrame.popcount() == 32);
static_assert(BitFrame::twos_complement_negate16(kCompileTimeFrame.temp_delta()) == 45);

int main() {
    const auto bytes = kCompileTimeFrame.to_le_bytes();

    std::println("=== Project Aethos // 01-bitframe (C++23 Zero-Cost Abstraction) ===");
    std::println("Packed 64-bit Frame (Hex): 0x{:016X}", kCompileTimeFrame.raw());
    std::println("Active High Bits (POPCNT): {} / 64", kCompileTimeFrame.popcount());
    std::print("Little-Endian RAM Layout : ");
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        std::print("[{}]=0x{:02X} ", i, bytes[i]);
    }
    std::println("\n");

    std::println("--- Unpacked Telemetry & Compile-Time Verified ALU ---");
    std::println("Magic Seal  : 0x{:02X} ({})", kCompileTimeFrame.magic(),
                 kCompileTimeFrame.is_valid() ? "VALID" : "CORRUPT");
    std::println("Status Flags: 0x{:02X} [ONLINE={}, ECC_OK={}, THERMAL_WRN={}, IRQ={}]",
                 kCompileTimeFrame.flags(),
                 kCompileTimeFrame.has_flag(StatusFlag::Online),
                 kCompileTimeFrame.has_flag(StatusFlag::EccOk),
                 kCompileTimeFrame.has_flag(StatusFlag::ThermalWrn),
                 kCompileTimeFrame.has_flag(StatusFlag::IrqPending));
    std::println("Node ID     : {} (0x{:04X})", kCompileTimeFrame.node_id(), kCompileTimeFrame.node_id());
    std::println("Temp Delta  : {} tenths C (Raw Two's Complement: 0x{:04X})",
                 kCompileTimeFrame.temp_delta(),
                 static_cast<std::uint16_t>(kCompileTimeFrame.temp_delta()));
    std::println("Gate Negate : ~({}) + 1 = {:+} tenths C",
                 kCompileTimeFrame.temp_delta(),
                 BitFrame::twos_complement_negate16(kCompileTimeFrame.temp_delta()));
    std::println("Checksum    : 0x{:04X} (PASS)", kCompileTimeFrame.checksum());
    return 0;
}
