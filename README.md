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

## Features (`v0.8.0`)

- **Low-Latency & Zero-Stall Submission Suite (`low_latency=1`):** Sets `LARP_PRESENT_MAX_INFLIGHT=2` (cuts queued present buffer from 3 → 2 frames for lower input delay), `LARP_REFLEX_CPU_SLEEP=never` (removes unnecessary Reflex CPU-bound sleep spikes while keeping FG pacing), and `LARP_OPT_FEED_UNLOCKED=0` (eliminates `~4.5 ms` fed-graphics-heap submission wait stalls, cutting CPU prep time by 37%).
- **Built-In RT Disable Toggle (`disable_rt=1`):** Sets `LARP_RT=off` synchronously inside `DllMain` *before* VODKA initializes the GPU—so turning off ray tracing works directly from `VOptimize.ini` even when launching through the normal VODKA Launcher (which otherwise forces RT on). Set `disable_rt=0` in `VOptimize.ini` anytime to re-enable RT.
- **Automatic Multi-Core Recording Workers (`subrender_workers=7`):** Automatically sets `LARP_SUBRENDER_WORKERS=7` (and `LARP_ADAPTIVE_MIP_LIMITS=1`) before VODKA starts, unlocking 7 parallel recording workers on multi-core PCs instead of Xbox's 5.
- **Tiered Critical-Path Scheduling + High-Res Timer + EcoQoS Off (`thread_boost=1`):** Sets `HIGH_PRIORITY_CLASS`, disables OS execution-speed power throttling (`ProcessPowerThrottling` / EcoQoS off), sets `NtSetTimerResolution` (1.00 ms under Wine / 0.50 ms on Windows), promotes all render-recording workers to `ABOVE_NORMAL` once via `thread_local`, and elevates critical-path `phase 1 (lighting)` & `phase 11 (scene_water)` to `HIGHEST`.
- **Recursive Lock Spin-Backoff (`+0xA7C3EE → +0x6180`, `lock_backoff=1`):** Yields contended recursive-lock spin loops after 64 unchanged spins instead of burning a full CPU core and starving the lock holder.
- **Root-Cause Pool Capacity Expander (`+0x5ADA1A2`):** Expands the 3-slot lock-free pool (`0x1499aad38`, `elem_size=0x9660`) to **6 slots** at initialization time so dense cities do not overflow into the `+0x8F67E7` `int3` trap.
- **Zero-Overhead VEH Crash Guards (`crash_guards=1`):** Exact byte-verified recovery handlers for `+0x8F67E7` (pool overflow `int3` → `+0x8F670C`), `+0x51363C4` (startup/streaming null read `0x20` → `+0x5136730`), and `+0x5247A9B` (null vtable read `0x38` → `+0x5247AB8`).
- **Per-Frame Mip/Texture Streaming Job Booster (`+0x9C3E1C0`, `streaming_job_boost=1`):** Doubles writable per-frame mip streaming job caps (`[128, 512, 1024] → [256, 1024, 1024]`) when not memory-starved (`+0x98D26D0`).
- **Lock-Free Per-Phase Profiler (`profile_log=1`):** Optional per-phase CPU `ms/frame` breakdown logged to `VOptimize.log` every 5 seconds.

## Verified A/B Benchmarks
*(RTX 2060 6 GB / i7-9700F, `1920x1080` DLSS Performance, FSR 2x FG, 120s deterministic `playtest.input`)*

| Build / Mode | Base Avg FPS | Base Median | Base P10 | Displayed (2x FG) | Prep / GPU Wait | Peak VRAM | Exit |
|---|---:|---:|---:|---:|---:|---:|---|
| Before `v0.6.0` (RT ON, `5` workers) | 15.42 | 15.50 | 14.60 | ~31 FPS | 14.4 / 11.7 ms | 5,917 MiB | `rc=124, xids=0, errs=0` |
| `VOptimize v0.6.0` (RT ON, `7` workers) | 17.74 (+15.0%) | 17.80 | 16.20 | ~35.5 FPS | 14.2 / 9.5 ms | 5,917 MiB | `rc=124, xids=0, errs=0` |
| `VOptimize v0.7.0` (`disable_rt=1`) | 21.40 (+38.8%) | 20.85 | 20.40 | ~42.8 FPS | 7.6 / 0.2 ms | 5,704 MiB | `rc=124, xids=0, errs=0` |
| **`VOptimize v0.8.0` (`low_latency=1`)** | **22.64 (+46.8%)** | **21.90** | **20.60** | **~45.3 FPS** | **4.8 / 0.2 ms** | **5,775 MiB** | **`rc=124, xids=0, errs=0`** |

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
subrender_workers=7     ; Parallel render-recording threads (5=stock, 6-8=multi-core PC)
crash_guards=1          ; Root 3->6 pool expansion + VEH guards for +0x8F67E7/+0x51363C4/+0x5247A9B
streaming_job_boost=1   ; Doubles per-frame mip/texture streaming job caps when not starved
thread_boost=1          ; 0.5ms timer + HIGH priority + persistent render-worker priority boost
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
