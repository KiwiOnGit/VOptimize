<p align="center">
  <img src="assets/banner.png" alt="VOptimize Banner" width="100%" />
</p>

<h1 align="center">VOptimize</h1>

<p align="center">
  Native code-level stability, streaming &amp; performance mod (<code>.asi</code>) for <strong>GTA VI</strong> running under <strong>VODKA</strong>.
</p>

---

## Overview

**VOptimize** is a standalone native Windows x64 `.asi` mod loaded directly by VODKA's native mod loader (`vodka/mods/VOptimize.asi`)—no modified `vodka.exe`, no ViceHook dependency, no settings downgrades, no AI/traffic density lowering, and no shadow/lighting skipping.

On startup, `VOptimize.asi` locates the mapped `game_scarlett_master.exe` image in memory (Xbox Series retail build `1.0.2.1` / `930.048.020`), verifies exact machine-code signatures, and installs its hooks.

## Features (`v0.5.0`)

- **Root-Cause Pool Capacity Fix (`+0x5ADA1A2`):** Expands the 3-slot lock-free pool (`0x1499aad38`, `elem_size=0x9660`) to **6 slots** at initialization time so dense city scenes do not overflow into the `+0x8F67E7` `int3` trap.
- **Zero-Overhead VEH Crash Guards (`crash_guards=1`):** Exact byte-verified fallback handlers for 3 recurring retail build `1.0.2.1` crashes:
  - `+0x8F67E7` (`0x80000003` `int3` pool overflow fallback) → clean `void` epilogue (`+0x8F670C`).
  - `+0x51363C4` (`0xc0000005` null read `[rax+0x20]` during startup/streaming races) → empty-table exit (`+0x5136730`).
  - `+0x5247A9B` (`0xc0000005` null vtable read `[rax+0x38]` on freed slots) → next loop entry (`+0x5247AB8`).
- **Critical-Path Thread Priority Boost (`critical_phase_boost=1`):** Temporarily raises OS thread priority (`THREAD_PRIORITY_ABOVE_NORMAL`) around GTA VI's heaviest single-thread render phases (`phase 1: lighting` and `phase 11: scene_water`) and restores it immediately on exit—zero visual tradeoff.
- **Per-Frame Mip/Texture Streaming Job Booster (`streaming_job_boost=1`):** Safely doubles writable per-frame mip streaming job caps (`+0x9C3E1C0`) when not memory-starved (`+0x98D26D0`).
- **Lock-Free Per-Phase Profiler (`profile_log=1`):** Optional per-phase CPU `ms/frame` breakdown logged to `VOptimize.log` every 5 seconds.
- **Live Config Hot-Reload:** Edit `VOptimize.ini` while playing—changes apply every ~2 seconds.

## Installation

1. Download `VOptimize.asi` and `VOptimize.ini` from the [Releases](../../releases) page (or build from source below).
2. Copy both files into your VODKA `mods/` folder (next to `vodka.exe`).
3. Launch GTA VI through VODKA and check `vodka/mods/VOptimize.log` to confirm all hooks verified.

To uninstall, delete `VOptimize.asi` (and `VOptimize.ini` / `VOptimize.log`) from `vodka/mods/`.

## Configuration (`VOptimize.ini`)

```ini
[general]
enabled=1
crash_guards=1          ; Root pool capacity expansion + VEH guards for +0x8F67E7/+0x51363C4/+0x5247A9B
streaming_job_boost=1   ; Doubles per-frame mip/texture streaming job caps when not starved
critical_phase_boost=1  ; Boosts thread priority on critical-path lighting/scene phases
profile_log=0           ; Set to 1 to log per-phase ms/frame telemetry to VOptimize.log
```

## Building from Source (Linux → Windows x64)

Requires `clang++`, `lld-link`, and an `xwin` Windows CRT/SDK sysroot (adjust `XWIN=` in [`build.sh`](build.sh) if needed):

```bash
./build.sh
# Output: build/VOptimize.asi
```

## License

[GNU General Public License v2.0 or later (GPL-2.0-or-later)](LICENSE)
