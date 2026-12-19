# Project Aethos — Parallel Systems Engineering Foundations

**Author:** Robert Pelletier  
**Languages:** C23 (`ISO/IEC 9899:2024`), C++23 (`ISO/IEC 14882:2023`), Rust (`Edition 2024`)  
**Target Architecture:** `x86_64` (Little-Endian, Linux Kernel / POSIX)

## Overview
**Project Aethos** implements core systems-engineering primitives side by side across modern **C23**, **C++23**, and **Rust 2024**—verifying identical memory layouts, ABI transparency, and zero-cost compile-time abstractions down to `x86_64` machine instructions.

---

## Modules

### `01-bitframe` — 64-Bit Hardware Telemetry Frame & Gate-Level ALU Inspector
Packs and decodes a 64-bit wire/register telemetry word (`0xAE0B04D2FFD3550A`) using bitwise shifts, masks, population count (`POPCNT`), Little-Endian RAM byte inspection, and a 16-bit ripple-carry Full-Adder (`XOR` + `AND`/`OR`) proving Two's Complement hardware negation (`~x + 1`).

| Bit Range | Width | Field | Description |
| :--- | :--- | :--- | :--- |
| `63..56` | 8 bits | `magic` | Sync seal (`0xAE`) |
| `55..48` | 8 bits | `status_flags` | Bitmask (`ONLINE`, `ECC_OK`, `THERMAL_WRN`, `IRQ_PENDING`) |
| `47..32` | 16 bits | `node_id` | Unsigned node identifier (`0x04D2` = `1234`) |
| `31..16` | 16 bits | `temp_delta` | Signed 16-bit Two's Complement offset (`-45` tenths °C = `0xFFD3`) |
| `15..0` | 16 bits | `checksum` | XOR-folded 16-bit integrity check (`0x550A`) |

#### Build & Run
```bash
# C23
gcc -std=c23 -O2 -march=native -Wall -Wextra -Wpedantic -Wconversion 01-bitframe/c23/bitframe.c -o bitframe_c23 && ./bitframe_c23

# C++23
g++ -std=c++23 -O2 -march=native -Wall -Wextra -Wpedantic -Wconversion 01-bitframe/cpp23/bitframe.cpp -o bitframe_cpp23 && ./bitframe_cpp23

# Rust 2024
cargo test --manifest-path 01-bitframe/rust24/Cargo.toml && cargo run --release --manifest-path 01-bitframe/rust24/Cargo.toml
```
