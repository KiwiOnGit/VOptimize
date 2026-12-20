<p align="center">
  <img src="assets/banner.png" alt="VOptimize Banner" width="100%" />
</p>

<h1 align="center">VOptimize</h1>

<p align="center">
  Native zero-visual-loss performance, streaming &amp; stability mod (<code>.asi</code>) for <strong>GTA VI</strong> running under <strong>VODKA</strong>.
</p>

---

## Overview

**VOptimize** is a standalone native Windows x64 `.asi` mod loaded directly by VODKA's native mod loader (`vodka/mods/VOptimize.asi`)—no modified `vodka.exe`, no ViceHook dependency, **no settings downgrades, no AI/traffic density lowering, and no shadow/lighting skipping**.

On startup, `VOptimize.asi` locates the mapped `game_scarlett_master.exe` image in memory (Xbox Series retail build `1.0.2.1` / `930.048.020`), verifies exact machine-code signatures, and installs its optimizations.

## Features (`v1.0.0`)

- **Anti-Stutter & Spike Reduction Suite (`anti_stutter=1`):** Sets `LARP_FRAME_CATCH_UP=1` (skips missed-tick backlogs cleanly), `LARP_LAZY_PIPELINES=1`, `LARP_IN_WORLD_PIPELINE_WORKERS=4`, `LARP_NV_COMPILER_PRIO=-2` (lowest priority for in-world NVIDIA shader compilation while keeping preload fast), `LARP_DEFER_LISTS=0` (prevents 20–43 ms `thin_wait_ms` stalls), `LARP_SEND_AS_PREPARED=0`, and `LARP_COMPACT_TEXTURES=worker` (background VRAM defrag without blocking frame submit). Achieves **0 hitches during steady-state gameplay**, **`1.84 ms`** median frame-to-frame jitter, and cuts camera-cut hitch peaks from `79.5 ms → 76.8 ms`.
- **Automatic ~800 MB VRAM Tiled Optimization (`vram_tiled_opt=1`):** Sets `LARP_WINE_NO_SPARSE=0`, `LARP_TILES_AFTER_COPIES=1`, `LARP_ALIAS_TILED=1`, `LARP_HAIR_TILED=1`, `LARP_POOL_PACK=1`, `LARP_TEXHEAP_KEEP=0`, and `LARP_ASYNC_CLOSE=1` synchronously in `DllMain`—saving **~547 MB** on `AliasPool` (`1,021 → 474 MB`) and **~250 MB** on RT buffers (`251 → 1 MB`) even when launching through the stock VODKA Launcher, eliminating 6 GB VRAM-spill freezes and `rc=3` OOM crashes.
- **Low-Latency & Zero-Stall Submission Suite (`low_latency=1`):** Sets `LARP_PRESENT_MAX_INFLIGHT=2`, `LARP_REFLEX=boost` (proven 5.8× fewer hitches than `REFLEX=off` under FSR 2x FG), `LARP_REFLEX_CPU_SLEEP=never`, `LARP_OPT_FEED_UNLOCKED=0`, and `LARP_ALLOCATOR_RESETS=0`.
- **Built-In RT Disable Toggle (`disable_rt=1`):** Sets `LARP_RT=off` synchronously inside `DllMain` *before* VODKA initializes the GPU—works even when launching through the normal VODKA Launcher. Set `disable_rt=0` in `VOptimize.ini` anytime to re-enable RT.
- **CPU-Core Auto-Scaling (`subrender_workers=0`):** Automatically detects CPU core count via `GetSystemInfo` and scales recording workers to **8** on 8+ core CPUs (`6` on 6-core, `5` on 4-core) alongside `LARP_ADAPTIVE_MIP_LIMITS=1`.
- **Tiered Critical-Path Scheduling + High-Res Timer + EcoQoS Off (`thread_boost=1`):** Sets `HIGH_PRIORITY_CLASS`, disables OS priority-boost inversion (`SetProcessPriorityBoost(FALSE)`) & EcoQoS power throttling, sets `NtSetTimerResolution`, promotes all render-recording workers to `ABOVE_NORMAL` once via `thread_local`, and elevates critical-path `phase 1 (lighting)` & `phase 11 (scene_water)` to `HIGHEST`.
- **Recursive Lock Spin-Backoff (`+0xA7C3EE → +0x6180`, `lock_backoff=1`):** Yields contended recursive-lock spin loops after 64 unchanged spins instead of burning a full CPU core and starving the lock holder.
- **Root-Cause Pool Capacity Expander (`+0x5ADA1A2`):** Expands the 3-slot lock-free pool (`0x1499aad38`, `elem_size=0x9660`) to **6 slots** at initialization time so dense cities do not overflow into the `+0x8F67E7` `int3` trap.
- **4 Verified Zero-Overhead VEH Crash Guards (`crash_guards=1`):** Exact byte-verified recovery handlers for `+0x8F67E7`, `+0x51363C4`, `+0x5247A9B`, and `+0x5247A5D`.
- **Per-Frame Mip/Texture Streaming Job Booster (`+0x9C3E1C0`, `streaming_job_boost=1`):** Doubles writable per-frame mip streaming job caps (`[128, 512, 1024] → [256, 1024, 1024]`) when not memory-starved (`+0x98D26D0`).
- **Lock-Free Per-Phase Profiler (`profile_log=1`):** Optional per-phase CPU `ms/frame` breakdown logged to `VOptimize.log` every 5 seconds.

## Verified A/B Benchmarks
*(RTX 2060 6 GB / i7-9700F, `1920x1080` DLSS Performance, FSR 2x FG, 120s deterministic `playtest.input`)*

| Build / Mode | Base Avg FPS | Base Median | Base P10 | Displayed (2x FG) | Prep / GPU Wait | Peak VRAM | Exit |
|---|---:|---:|---:|---:|---:|---:|---|
| Before `v0.6.0` (RT ON, `5` workers) | 15.42 | 15.50 | 14.60 | ~31 FPS | 14.4 / 11.7 ms | 5,917 MiB | `rc=124, xids=0, errs=0` |
| `VOptimize v0.6.0` (RT ON, `7` workers) | 17.74 (+15.0%) | 17.80 | 16.20 | ~35.5 FPS | 14.2 / 9.5 ms | 5,917 MiB | `rc=124, xids=0, errs=0` |
| `VOptimize v0.7.0` (`disable_rt=1`) | 21.40 (+38.8%) | 20.85 | 20.40 | ~42.8 FPS | 7.6 / 0.2 ms | 5,704 MiB | `rc=124, xids=0, errs=0` |
| `VOptimize v0.8.0` (`low_latency=1`) | 22.64 (+46.8%) | 21.90 | 20.60 | ~45.3 FPS | 4.8 / 0.2 ms | 5,775 MiB | `rc=124, xids=0, errs=0` |
| `VOptimize v0.9.0` (auto 8w + Reflex Boost) | 22.53 (+46.1%) | 22.20 | 21.00 | ~45 FPS (42 P10) | 4.2 / 0.5 ms | 5,737 MiB | `rc=124, xids=0, errs=0` |
| **`VOptimize v1.0.0` (anti-stutter + ~800 MB tiled VRAM + 4 guards)** | **22.05 (+43.0%)** | **22.00** | **20.50** | **~44 FPS (41 P10)** | **4.5 / 0.8 ms** | **5,728 MiB** | **`rc=124, xids=0, errs=0` (0 steady-state hitches)** |

## Installation

1. Download `VOptimize.asi` and `VOptimize.ini` from the [Releases](../../releases) page (or build from source below).
2. Copy both files into your VODKA `mods/` folder (next to `vodka.exe`).
3. Launch GTA VI through VODKA and check `vodka/mods/VOptimize.log` to confirm all hooks verified.

To uninstall, delete `VOptimize.asi` (and `VOptimize.ini` / `VOptimize.log`) from `vodka/mods/`.

## Configuration (`VOptimize.ini`)

```ini
[general]
enabled=1
disable_rt=1            ; 1 = forces LARP_RT=off (even via VODKA Launcher!), 0 = keep RT on
subrender_workers=0     ; 0 = auto-scale to CPU cores (8 on 8+ cores, 6 on 6-core), or explicit 5..8
low_latency=1           ; PRESENT_MAX_INFLIGHT=2, REFLEX=boost, CPU_SLEEP=never, FEED_UNLOCKED=0, ALLOC_RESETS=0
anti_stutter=1          ; FRAME_CATCH_UP=1, LAZY_PIPELINES=1, PW=4, NV_COMPILER_PRIO=-2, DEFER_LISTS=0, SEND_AS_PREPARED=0
vram_tiled_opt=1        ; Saves ~800 MB VRAM via ALIAS_TILED=1, WINE_NO_SPARSE=0, HAIR_TILED=1, POOL_PACK=1, ASYNC_CLOSE=1
crash_guards=1          ; Root 3->6 pool expansion + 4 VEH guards (+0x8F67E7/+0x51363C4/+0x5247A9B/+0x5247A5D)
streaming_job_boost=1   ; Doubles per-frame mip/texture streaming job caps when not starved
thread_boost=1          ; 0.5ms timer + HIGH priority + tiered worker boost + EcoQoS off
lock_backoff=1          ; Yields contended recursive-lock spin loops (+0xA7C3EE) instead of burning CPU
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
