# arr3sx_kernel (SM-N770F / Exynos 9810)

Custom Linux `4.9.191` kernel for the Samsung Galaxy Note 10 Lite (**SM-N770F**, Exynos 9810 / `r7`), built with runtime overclocking, dynamic overcurrent protection, three-mode thermal control, and a unified sysfs control interface for [arr3sx_kernel_manager](https://github.com/arr3sx/arr3sx_kernel_manager).

---

## Key Features

- **Big Cluster Overclocking (`CPUCL1`)**
  - Dynamic hotplug frequency scaling with OC enabled:
    - 1 big core active: **2860 MHz**
    - 2 big cores active: **2652 MHz**
    - 3 big cores active: **2496 MHz**
    - 4 big cores active: **2314 MHz**
  - Runtime toggle (`oc_enable`) to switch cleanly between OC and stock (`2704 / 2314 / 1794 / 1794 MHz`) tables without rebooting.
- **Dynamic BUCK2 OCP Guard (`s2mps18.c`)**
  - Automatically steps down big cluster clocks (`2652 -> 2496 -> 2314 -> 1794 MHz`) if `BUCK2` overcurrent is detected, with 10-second auto-recovery and an event counter (`ocp_events`).
- **Three-Mode Thermal Control**
  - `0` (**Stock**): Default Samsung thermal trips (`60 °C` switch-on / `83 °C` throttle / `115 °C` critical).
  - `1` (**Custom**): User-configurable throttle target (`55–110 °C`).
  - `2` (**Full off**): Bypasses software thermal throttling and software critical reboot (hardware protection remains).
- **Mali-G72 GPU Overclocking (`598 MHz`)**
  - Unlocks the factory-calibrated `598 MHz` frequency step from the hardware ECT `dvfs_g3d` table (stock max `572 MHz`).
- **Network & Memory Enhancements**
  - **Built-in WireGuard (`CONFIG_WIREGUARD=y`)** with ARM64 hardware-accelerated `chacha20` and `poly1305`.
  - **TCP BBR** congestion control with **FQ** packet pacing (`CONFIG_TCP_CONG_BBR`, `CONFIG_NET_SCH_FQ`).
  - **LZ4 / LZ4HC / ZSTD** compression algorithms enabled for `zRAM`.
- **Unified Sysfs Control Interface (`/sys/kernel/arr3sx/`)**
  - Single-read telemetry (`status`) and clean write nodes for profiles, overclocking, cluster frequency locks, thermal modes, and OCP guard.
- **KernelSU / BakaSU Support**
  - Integrated manual hooks for root management.

---

## Control Interface (`/sys/kernel/arr3sx/`)

| Node | Mode | Description |
| :--- | :--- | :--- |
| `version` | RO | Kernel name and control ABI version (`arr3sx_kernel 1.0`). |
| `status` | RO | Single-read `key=value` telemetry (clocks, locks, profile, thermal state, OCP state & events). |
| `profile` | RW | `0` Balanced, `1` Performance, `2` Extreme, `3` Battery. |
| `oc_enable` | RW | `0` Stock clocks (`2704 MHz` max), `1` OC clocks (`2860 MHz` max). |
| `freq_lock_big` | RW | Lock big cluster (`CPUCL1`) in kHz, or `0` for dynamic scaling. |
| `freq_lock_lit` | RW | Lock little cluster (`CPUCL0`) in kHz, or `0` for dynamic scaling. |
| `thermal_mode` | RW | `0` Stock, `1` Custom limit, `2` Full software bypass. |
| `thermal_limit_c` | RW | Custom thermal throttle target in °C (`55`–`110`). |
| `thermal_bypass` | RW | Legacy toggle (`0`/`1`) for software thermal throttling bypass. |
| `ocp_guard` | RW | `1` Enable BUCK2 dynamic OCP step-down guard (recommended), `0` Disable. |

---

## Building

### Prerequisites
- Linux x86_64 host
- AArch64 cross-compiler & Clang toolchain (see the `toolchains` branch or set your toolchain paths in `build_kernel.sh`)
- `magiskboot` (for repacking `boot.img`)

### Compile Kernel
```bash
./build_kernel.sh
```
The compiled image is written to `arch/arm64/boot/Image.gz` (and `Image`).

### Pack `boot.img`
```bash
STOCK_BOOT_IMAGE=/path/to/stock/boot.img ./pack_boot.sh out/arr3sx_boot.img
```

### Flash (Rooted Device)
```bash
adb push out/arr3sx_boot.img /data/local/tmp/boot.img
adb shell su -c "dd if=/data/local/tmp/boot.img of=/dev/block/by-name/boot bs=4096 && sync && reboot"
```

---

## Companion App

Manage all kernel features (live telemetry, profiles, cluster locks, custom thermal target, OCP guard) with a Material 3 Expressive UI using:
- **[arr3sx_kernel_manager](https://github.com/arr3sx/arr3sx_kernel_manager)**

---

## Disclaimer

Overclocking and disabling thermal or overcurrent protections can cause instability, overheating, or hardware damage. Keep `ocp_guard` enabled and use **Full off** thermal mode at your own risk.
