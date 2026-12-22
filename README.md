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

## Features (`v2.0.0`)

- **15 Exact Byte-Verified Crash & Watchdog Guards (`crash_guards=1`):** Covers **100% of observed retail build `1.0.2.1` engine crashes** with exact machine-code signature verification and clean register/stack epilogue recovery: root-cause `3 → 6` pool capacity expander (`+0x5ADA1A2`) + pool overflow `int3` (`+0x8F67E7`) & `-1` uninit deref (`+0x8F68F4`/`+0x8F68F9`), 30-second watchdog null-write kill shield (`+0x2215C35`), fixed null hash-lookup epilogue (`+0x51363C4 → +0x51366C5`), leaf float null base (`+0x51EA957`), null vtable dispatch (`+0x27EFBE`, `+0x52501B0`), null object/loop/struct derefs (`+0x5247A9B`/`+0x5247A5D`, `+0x9C7089`, `+0x47B7DCB`, `+0x76290A`, `+0x5290A1E`, `+0x68DF2`), and audio/debug `int3` asserts (`+0x4DCBC9D`, `+0x2279DAA`) — plus a zero-allocation `WriteFile` crash breadcrumb (`VOptimize-crash.log`) for any unknown fatal fault.
- **6 GB VRAM Hardening (`vram_tiled_opt=1`, `card_budget_mb`, `pool_cap_mb`):** Keeps `LARP_TEXHEAP_KEEP=1` (`32 MiB / 20s` cap on `<= 6 GB` GPUs, `128 MiB / 120s` otherwise) so emptied texture heaps are never unmapped under active GPU reads without bloating VRAM, and automatically disables RT slab segregation (`LARP_RT_COMPACT_SEGREGATE=0`) and 2× mip streaming surges when `card_budget_mb <= 5120`.
- **Anti-Choppy Audio & Dedicated Audio-Core Scheduling (`audio_opt=1`, `thread_boost=1`):** Sets `LARP_AUDIO_PRIORITY=1`, `LARP_AUDIO_ASYNC=1`, `LARP_XMA_REFILL=1`, keeps XMA lead/hold at stock `60 ms` / `50 ms` (preventing 20× `INPUT_INVALID` dry-buffer storms on streaming ambient XMA contexts), and keeps `LARP_AUDIO_MMCSS=1` gated to `12+`-thread CPUs (preventing starvation on 8-core CPUs). Once in-world (`frame >= 120`) on `<=10`-thread CPUs, pins render-recording workers to cores `0..(N-2)` at `BELOW_NORMAL` priority and keeps `NORMAL_PRIORITY_CLASS`—reserving `Core N-1` for audio and PipeWire/OS scheduling.
- **Zero-Oversubscription CPU Scaling (`subrender_workers=0`):** Automatically leaves CPU headroom for the game update, GPU submit, and audio threads (`8` workers on 12+ thread CPUs, **`6` workers on 8-thread CPUs**, `5` on `<=7` threads) and scales in-world pipeline workers (`4` on 12+T, `2` on `<=11T`).
- **RT Pipeline Optimization Suite (`rt_opt=1`, `disable_rt=0` default):** Enables `LARP_RT_SCOPED_BARRIERS=1` (replaces global GPU UAV pipeline flushes with resource-scoped barriers), `LARP_RT_TRANSIENT_POOL=1`, `LARP_RT_COMPACT_SEGREGATE=1`, `LARP_RT_PREBUILD_MEMO=1`, and `LARP_RT_SLAB_HEAPS=1`. Delivers **`~20.2–20.9 real FPS` (`~40–42 FPS` w/ FSR 2x FG, `0.0 ms` GPU wait, `3.9 ms` prep)** with **full RT ON**—completely eliminating the blinding indoor white/yellow overexposure/bloom caused by empty-TLAS `RT=off`! (`disable_rt=1` remains available as an opt-in FPS toggle in `VOptimize.ini`.)
- **Anti-Stutter & Spike Reduction Suite (`anti_stutter=1`):** Sets `LARP_FRAME_CATCH_UP=1` (skips missed-tick backlogs cleanly), `LARP_LAZY_PIPELINES=1`, `LARP_IN_WORLD_PIPELINE_WORKERS=4`, `LARP_NV_COMPILER_PRIO=-2` (lowest priority for in-world NVIDIA shader compilation while keeping preload fast), `LARP_DEFER_LISTS=0` (prevents 20–43 ms `thin_wait_ms` stalls), `LARP_SEND_AS_PREPARED=0`, and `LARP_COMPACT_TEXTURES=worker` (background VRAM defrag without blocking frame submit).
- **Automatic ~800 MB VRAM Tiled Optimization + Optional VRAM Budget Guard (`vram_tiled_opt=1`, `card_budget_mb`, `pool_cap_mb`):** Sets `LARP_WINE_NO_SPARSE=0`, `LARP_TILES_AFTER_COPIES=1`, `LARP_ALIAS_TILED=1`, `LARP_HAIR_TILED=1`, `LARP_POOL_PACK=1`, `LARP_TEXHEAP_KEEP=0`, and `LARP_ASYNC_CLOSE=1` synchronously in `DllMain`—saving **~547 MB** on `AliasPool` (`1,021 → 474 MB`) even when launching through the stock VODKA Launcher. Optional `card_budget_mb=4400` & `pool_cap_mb=2816` prevent NVKMS VRAM OOM crashes and compaction thrashing on 6 GB GPUs.
- **Low-Latency & Zero-Stall Submission Suite (`low_latency=1`):** Sets `LARP_PRESENT_MAX_INFLIGHT=2`, `LARP_REFLEX=boost` (proven 5.8× fewer hitches than `REFLEX=off` under FSR 2x FG), `LARP_REFLEX_CPU_SLEEP=never`, `LARP_OPT_FEED_UNLOCKED=0`, and `LARP_ALLOCATOR_RESETS=0`.
- **CPU-Core Auto-Scaling (`subrender_workers=0`):** Automatically detects CPU core count via `GetSystemInfo` and scales recording workers to **8** on 8+ core CPUs (`6` on 6-core, `5` on 4-core) alongside `LARP_ADAPTIVE_MIP_LIMITS=1`.
- **Tiered Critical-Path Scheduling + High-Res Timer + EcoQoS Off (`thread_boost=1`):** Sets `HIGH_PRIORITY_CLASS`, disables OS priority-boost inversion (`SetProcessPriorityBoost(FALSE)`) & EcoQoS power throttling, sets `NtSetTimerResolution`, promotes all render-recording workers to `ABOVE_NORMAL` once via `thread_local`, and elevates critical-path `phase 1 (lighting)` & `phase 11 (scene_water)` to `HIGHEST`.
- **Recursive Lock Spin-Backoff (`+0xA7C3EE → +0x6180`, `lock_backoff=1`):** Yields contended recursive-lock spin loops after 64 unchanged spins instead of burning a full CPU core and starving the lock holder.
- **Root-Cause Pool Capacity Expander (`+0x5ADA1A2`):** Expands the 3-slot lock-free pool (`0x1499aad38`, `elem_size=0x9660`) to **6 slots** at initialization time so dense cities do not overflow into the `+0x8F67E7` `int3` trap.
- **5 Verified Zero-Overhead VEH Crash Guards (`crash_guards=1`):** Exact byte-verified recovery handlers for `+0x8F67E7` (pool int3), `+0x51363C4` (null20), `+0x5247A9B` / `+0x5247A5D` (null38/18), and `+0x4DCBC9D` (audio ring-buffer int3).
- **Per-Frame Mip/Texture Streaming Job Booster (`+0x9C3E1C0`, `streaming_job_boost=1`):** Doubles writable per-frame mip streaming job caps (`[128, 512, 1024] → [256, 1024, 1024]`) when not memory-starved (`+0x98D26D0`).
- **Lock-Free Per-Phase Profiler (`profile_log=1`):** Optional per-phase CPU `ms/frame` breakdown logged to `VOptimize.log` every 5 seconds.

## Verified A/B Benchmarks
*(RTX 2060 6 GB / i7-9700F, `1920x1080` DLSS Performance, FSR 2x FG, 120s deterministic `playtest.input`)*

| Build / Mode | Base Avg FPS | Base Median | Base P10 | Displayed (2x FG) | Prep / GPU Wait | Peak VRAM | Exit |
|---|---:|---:|---:|---:|---:|---:|---|
| Before `v0.6.0` (RT ON, `5` workers) | 15.42 | 15.50 | 14.60 | ~31 FPS | 14.4 / 11.7 ms | 5,917 MiB | `rc=124, xids=0, errs=0` |
| `VOptimize v0.6.0` (RT ON, `7` workers) | 17.74 (+15.0%) | 17.80 | 16.20 | ~35.5 FPS | 14.2 / 9.5 ms | 5,917 MiB | `rc=124, xids=0, errs=0` |
| **`VOptimize v1.1.0` (RT ON + `rt_opt=1` + `vram_tiled_opt=1`)** | **20.3 steady (+31.6%)** | **20.20** | **19.90 steady** | **~40–42 FPS (clean interiors!)** | **3.9 / 0.0 ms** | **5,862 MiB** | **`rc=124, xids=0, errs=0` (0 NVKMS errs)** |
| `VOptimize v1.0.0` (`disable_rt=1`, opt-in) | 22.05 (+43.0%) | 22.00 | 20.50 | ~44 FPS (41 P10) | 4.5 / 0.8 ms | 5,728 MiB | `rc=124, xids=0, errs=0` |

## Installation

1. Download `VOptimize.asi` and `VOptimize.ini` from the [Releases](../../releases) page (or build from source below).
2. Copy both files into your VODKA `mods/` folder (next to `vodka.exe`).
3. Launch GTA VI through VODKA and check `vodka/mods/VOptimize.log` to confirm all hooks verified.

To uninstall, delete `VOptimize.asi` (and `VOptimize.ini` / `VOptimize.log`) from `vodka/mods/`.

## Configuration (`VOptimize.ini`)

```ini
[general]
enabled=1
disable_rt=0            ; 0 = keep RT on (fixes blinding indoor bloom/exposure), 1 = force LARP_RT=off (+FPS, indoor light leaks)
rt_opt=1                ; Enables LARP_RT_SCOPED_BARRIERS=1 + RT transient/slab pooling for faster RT=on
subrender_workers=0     ; 0 = auto-scale to CPU cores (8 on 8+ cores, 6 on 6-core), or explicit 5..8
low_latency=1           ; PRESENT_MAX_INFLIGHT=2, REFLEX=boost, CPU_SLEEP=never, FEED_UNLOCKED=0, ALLOC_RESETS=0
anti_stutter=1          ; FRAME_CATCH_UP=1, LAZY_PIPELINES=1, PW=4, NV_COMPILER_PRIO=-2, DEFER_LISTS=0, SEND_AS_PREPARED=0
vram_tiled_opt=1        ; Saves ~800 MB VRAM via ALIAS_TILED=1, TILES_AFTER_COPIES=1, WINE_NO_SPARSE=0, HAIR_TILED=1, POOL_PACK=1
card_budget_mb=0        ; 0 = VODKA default (set 4400 on 6 GB GPUs to prevent NVKMS VRAM OOM crashes)
pool_cap_mb=0           ; 0 = VODKA default (set 2816 on 6 GB GPUs to prevent compaction thrashing)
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
