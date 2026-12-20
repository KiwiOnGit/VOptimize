<p align="center">
  <img src="assets/banner.png" alt="VOptimize Banner" width="100%" />
</p>

<h1 align="center">VOptimize</h1>

<p align="center">
  Native render-phase profiler &amp; performance optimization mod (<code>.asi</code>) for <strong>GTA VI</strong> running under <strong>VODKA</strong>.
</p>

---

## Overview

**VOptimize** is a standalone native Windows x64 `.asi` mod loaded directly by VODKA's native mod loader (`vodka/mods/VOptimize.asi`)—no modified `vodka.exe`, no ViceHook dependency, and no changes to `game_scarlett_master.exe` on disk.

On startup, `VOptimize.asi` locates the mapped `game_scarlett_master.exe` image in memory, verifies the exact 14-byte machine-code signature of `frame_render_phase_invoke` (`RVA 0x43C3890`, Xbox Series build `1.0.2.1` / `930.048.020`), and installs a clean inline detour.

## Features

- **Critical-Path Thread Priority Boost:** Temporarily raises OS thread priority (`THREAD_PRIORITY_ABOVE_NORMAL`) around GTA VI's heaviest single-thread render phases (`phase 1: lighting` and `phase 11: scene_water`) and restores it immediately afterward—zero visual tradeoff.
- **Lock-Free Per-Phase Render Profiler:** Set `profile_log=1` in `VOptimize.ini` to log real per-phase CPU recording time (`ms/frame`), max spike, call counts, and skips every 5 seconds to `VOptimize.log`.
- **Configurable Temporal Render-Phase Caching & Round-Robin Time-Slicing:**
  - `quality` (default) & `balanced`: **Zero-lighting-artifact modes**—keep all shadows, local lights, reflections, mirrors, and `phase 78` running every frame (`1x`), while applying critical-path priority boost (and caching non-lighting secondary passes in `balanced`).
  - `performance` & `custom`: Opt-in staggered temporal caching for distant sun shadow cascades, reflections, and round-robin `paraboloid_shadows` time-slicing for users who want maximum FPS and are willing to accept occasional shadow reprojection artifacts.
- **Live Config Hot-Reload:** Edit `VOptimize.ini` while the game is running—changes apply automatically every ~2 seconds with no restart.
- **Optional Adaptive Frame-Time Governor:** Only engages temporal throttling when real frame time exceeds `adaptive_target_ms`.

## Installation

1. Download `VOptimize.asi` and `VOptimize.ini` from the [Releases](../../releases) page (or build from source below).
2. Copy both files into your VODKA `mods/` folder (next to `vodka.exe`).
3. Launch GTA VI through VODKA.
4. Check `vodka/mods/VOptimize.log` to confirm:
   ```text
   Found game_scarlett_master.exe at 0x... (signature verified at +0x43C3890)
   SUCCESS: Hooked frame_render_phase_invoke at 0x...
   ```

To uninstall, simply delete `VOptimize.asi` (and `VOptimize.ini` / `VOptimize.log`) from `vodka/mods/`.

## Configuration (`VOptimize.ini`)

```ini
[general]
enabled=1
preset=quality          ; quality | balanced | performance | custom
critical_phase_boost=1
paraboloid_round_robin=0
profile_log=0           ; set to 1 to log per-phase ms/frame breakdown to VOptimize.log
adaptive=0
adaptive_target_ms=30

[phase_intervals]
; -1 = use preset default | 1 = every frame | N > 1 = every Nth frame | 0 = skip
phase_18=-1 ; reflection_map
phase_21=-1 ; paraboloid_shadows (local lights)
phase_24=-1 ; cascade_shadows_1 (mid sun shadow)
phase_25=-1 ; cascade_shadows_2 (far sun shadow)
phase_26=-1 ; cascade_shadows_3 (distant sun shadow)
phase_43=-1 ; mirror_reflection
phase_48=-1 ; hair_cascade_shadows
phase_78=-1 ; phase 78 (RT/GI BVH update)
```

## Building from Source (Linux → Windows x64)

Requires `clang++`, `lld-link`, and an `xwin` Windows CRT/SDK sysroot (adjust `XWIN=` in [`build.sh`](build.sh) if needed):

```bash
./build.sh
# Output: build/VOptimize.asi
```

## License

[GNU General Public License v2.0 or later (GPL-2.0-or-later)](LICENSE)
