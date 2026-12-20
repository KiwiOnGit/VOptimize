// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 KiwiOnGit
//
// VOptimize.asi v0.4.0 — Native Performance, Stability & City Optimization Mod for GTA VI (VODKA)
// Standalone x64 DLL loaded directly by VODKA from vodka/mods/VOptimize.asi (build 1.0.2.1 / 930.048.020)
//
// Verified Engine Features:
//  1. Zero-Overhead VEH Crash Guards for 3 verified retail build 1.0.2.1 crashes:
//       - +0x8F67E7  (0x80000003 int3: lock-free pool exhausted in dense cities -> clean void epilogue +0x8F670C)
//       - +0x51363C4 (0xc0000005 null read 0x20 during startup/streaming race -> empty-table exit +0x5136730)
//       - +0x5247A9B (0xc0000005 null vtable read 0x38 on freed slot -> loop next-entry +0x5247AB8)
//  2. Dynamic City AI & Traffic Governor:
//       - Smoothly scales ambient ped/vehicle density globals when dense city frame times exceed target,
//         restoring 100% density automatically in lighter areas (zero conflict with VODKA's own hooks).
//  3. Critical-Path Thread Priority Boost:
//       - Temporarily boosts OS thread priority for single-thread heavy phases (phase 1 lighting &
//         phase 11 scene_water) with zero visual tradeoff.
//  4. Lock-Free Per-Phase Render Profiler + Optional Temporal Phase Caching + Live VOptimize.ini Hot-Reload.

#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <atomic>
#include <algorithm>

namespace {

// Verified RVAs & byte signatures for retail Xbox Series build 1.0.2.1 (game_scarlett_master.exe)
constexpr uintptr_t RVA_RENDER_PHASE_INVOKE = 0x43C3890;
constexpr uint8_t SIG_RENDER_PHASE_INVOKE[14] = {
    0x8B, 0x51, 0x18,                   // mov edx, [rcx+0x18]
    0x48, 0x8B, 0x41, 0x08,             // mov rax, [rcx+0x08]
    0x48, 0x8B, 0x49, 0x10,             // mov rcx, [rcx+0x10]
    0x48, 0xFF, 0xE0                    // rex.W jmp rax
};

// Crash Guard #1: Pool-exhausted int3 trap in dense city environments
constexpr uintptr_t RVA_CRASH_POOL_INT3     = 0x08F67E7;
constexpr uintptr_t RVA_CRASH_POOL_EPILOGUE = 0x08F670C;
constexpr uint8_t SIG_CRASH_POOL_EPILOGUE[6] = { 0x48, 0x83, 0xC4, 0x28, 0x5B, 0x5D }; // add rsp,0x28; pop rbx; pop rbp

// Crash Guard #2: Null table read [rax+0x20] during startup/streaming race
constexpr uintptr_t RVA_CRASH_NULL20        = 0x51363C4;
constexpr uintptr_t RVA_CRASH_NULL20_EXIT   = 0x5136730;
constexpr uint8_t SIG_CRASH_NULL20[7]       = { 0x8B, 0x78, 0x20, 0x85, 0xFF, 0x0F, 0x84 }; // mov edi,[rax+20]; test edi,edi; je

// Crash Guard #3: Null vtable read [rax+0x38] on freed/uninitialized slot
constexpr uintptr_t RVA_CRASH_NULL38        = 0x5247A9B;
constexpr uintptr_t RVA_CRASH_NULL38_NEXT   = 0x5247AB8;
constexpr uint8_t SIG_CRASH_NULL38[7]       = { 0x48, 0x8B, 0x40, 0x38, 0x48, 0x39, 0xC8 }; // mov rax,[rax+38]; cmp rax,rcx

// Verified writable density globals read by ped_density (0x4ED4F00) & vehicle_density (0x513F300)
constexpr uintptr_t RVA_GLOBAL_PED_DENSITY  = 0x6DD5880;
constexpr uintptr_t RVA_GLOBAL_VEH_DENSITY  = 0xA4A7D14;

constexpr size_t MAX_PHASES = 256;

struct PhaseRecord {
    uint64_t unk0;
    void (*fn)(void* ctx, uint32_t arg); // +0x08
    void* ctx;                           // +0x10
    uint32_t arg;                        // +0x18
    uint32_t id;                         // +0x1C
};

struct PhaseStats {
    std::atomic<uint64_t> calls{0};
    std::atomic<uint64_t> skips{0};
    std::atomic<uint64_t> qpc_ticks{0};
    std::atomic<uint64_t> max_ticks{0};
};

struct Config {
    std::atomic<bool> enabled{true};
    std::atomic<bool> crash_guards{true};
    std::atomic<bool> city_adaptive_ai{true};
    std::atomic<int>  city_target_fps{24};
    std::atomic<bool> profile_log{false};
    std::atomic<bool> critical_phase_boost{true};
    std::atomic<bool> paraboloid_round_robin{false};
    std::atomic<bool> adaptive{false};
    std::atomic<int>  adaptive_target_ms{30};
    std::atomic<int>  interval[MAX_PHASES];
    std::atomic<int>  stagger[MAX_PHASES];

    Config() {
        for (size_t i = 0; i < MAX_PHASES; ++i) {
            interval[i].store(1, std::memory_order_relaxed);
            stagger[i].store(0, std::memory_order_relaxed);
        }
    }
};

Config g_cfg;
PhaseStats g_stats[MAX_PHASES];
std::atomic<uintptr_t> g_game_base{0};
std::atomic<bool> g_guard_pool_ok{false};
std::atomic<bool> g_guard_null20_ok{false};
std::atomic<bool> g_guard_null38_ok{false};
std::atomic<uint64_t> g_recovered_pool{0};
std::atomic<uint64_t> g_recovered_null20{0};
std::atomic<uint64_t> g_recovered_null38{0};

std::atomic<uint64_t> g_frame_num{0};
std::atomic<uint32_t> g_paraboloid_call_idx{0};
std::atomic<int64_t> g_last_frame_qpc{0};
std::atomic<int64_t> g_ema_frame_us{33333};
std::atomic<bool> g_running{true};
std::atomic<bool> g_hooked{false};

// City adaptive AI state
bool g_density_captured = false;
float g_orig_ped_density = 1.0f;
float g_orig_veh_density = 1.0f;
float g_cur_ai_scale = 1.0f;

HMODULE g_self = nullptr;
PVOID g_veh_handle = nullptr;
char g_mod_dir[MAX_PATH] = {};
char g_ini_path[MAX_PATH] = {};
char g_log_path[MAX_PATH] = {};
LARGE_INTEGER g_qpc_freq = {};
CRITICAL_SECTION g_log_cs;

const char* phase_name(uint32_t id) {
    switch (id) {
        case 1:  return "lighting";
        case 2:  return "radar";
        case 6:  return "video";
        case 7:  return "script";
        case 9:  return "trees";
        case 10: return "scene";
        case 11: return "scene_water";
        case 15: return "scene_postfx";
        case 17: return "water_surface";
        case 18: return "reflection_map";
        case 19: return "indirect_lighting";
        case 21: return "paraboloid_shadows";
        case 22: return "cascade_shadows";
        case 23: return "cascade_shadows_0";
        case 24: return "cascade_shadows_1";
        case 25: return "cascade_shadows_2";
        case 26: return "cascade_shadows_3";
        case 29: return "phone";
        case 30: return "hud";
        case 31: return "front_end";
        case 32: return "preamble";
        case 33: return "terrain_vt";
        case 34: return "height_map";
        case 35: return "gbuffer";
        case 38: return "ped_damage";
        case 40: return "rain_update";
        case 41: return "rain_collision_map";
        case 43: return "mirror_reflection";
        case 44: return "trail_map";
        case 45: return "meshlet_flush";
        case 46: return "rt_local_shadows";
        case 47: return "rt_dir_shadows";
        case 48: return "hair_cascade_shadows";
        case 59: return "lens_distortion";
        case 62: return "begin_frame_draws";
        case 64: return "end_frame_draws";
        case 65: return "gbuf_depth_prepass";
        case 66: return "gbuf_first";
        case 67: return "gbuf_subpass_67";
        case 69: return "gbuf_batch_lod";
        case 70: return "gbuf_lod";
        case 73: return "gbuf_cutout";
        case 74: return "gbuf_decals";
        case 76: return "gbuf_trees";
        case 77: return "gbuf_grass";
        case 78: return "rt_bvh_update";
        case 79: return "gbuf_hair";
        case 82: return "gbuf_last";
        default: return "unknown";
    }
}

void log_msg(const char* fmt, ...) {
    EnterCriticalSection(&g_log_cs);
    FILE* f = std::fopen(g_log_path, "a");
    if (f) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        std::fprintf(f, "[%02u:%02u:%02u.%03u] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        va_list ap;
        va_start(ap, fmt);
        std::vfprintf(f, fmt, ap);
        va_end(ap);
        std::fprintf(f, "\n");
        std::fclose(f);
    }
    LeaveCriticalSection(&g_log_cs);
}

// Zero-overhead Vectored Exception Handler for the 3 verified build 1.0.2.1 crash sites
LONG CALLBACK voptimize_veh(PEXCEPTION_POINTERS ep) {
    if (!ep || !ep->ExceptionRecord || !ep->ContextRecord) return EXCEPTION_CONTINUE_SEARCH;
    if (!g_cfg.crash_guards.load(std::memory_order_relaxed)) return EXCEPTION_CONTINUE_SEARCH;

    const uintptr_t base = g_game_base.load(std::memory_order_acquire);
    if (base == 0) return EXCEPTION_CONTINUE_SEARCH;

    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    const uintptr_t rip = static_cast<uintptr_t>(ep->ContextRecord->Rip);

    // Guard #1: +0x8F67E7 (0x80000003 int3 on temporary pool exhaustion in dense cities)
    if (code == EXCEPTION_BREAKPOINT && g_guard_pool_ok.load(std::memory_order_relaxed) &&
        rip == base + RVA_CRASH_POOL_INT3) {
        ep->ContextRecord->Rip = static_cast<DWORD64>(base + RVA_CRASH_POOL_EPILOGUE);
        g_recovered_pool.fetch_add(1, std::memory_order_relaxed);
        return EXCEPTION_CONTINUE_EXECUTION;
    }

    // Guard #2: +0x51363C4 (0xc0000005 null read [rax+0x20] during startup/streaming race)
    if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_null20_ok.load(std::memory_order_relaxed) &&
        rip == base + RVA_CRASH_NULL20 && ep->ContextRecord->Rax == 0) {
        ep->ContextRecord->Rdi = 0;
        ep->ContextRecord->Rip = static_cast<DWORD64>(base + RVA_CRASH_NULL20_EXIT);
        g_recovered_null20.fetch_add(1, std::memory_order_relaxed);
        return EXCEPTION_CONTINUE_EXECUTION;
    }

    // Guard #3: +0x5247A9B (0xc0000005 null vtable read [rax+0x38] on freed slot)
    if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_null38_ok.load(std::memory_order_relaxed) &&
        rip == base + RVA_CRASH_NULL38 && ep->ContextRecord->Rax == 0) {
        ep->ContextRecord->Rip = static_cast<DWORD64>(base + RVA_CRASH_NULL38_NEXT);
        g_recovered_null38.fetch_add(1, std::memory_order_relaxed);
        return EXCEPTION_CONTINUE_EXECUTION;
    }

    return EXCEPTION_CONTINUE_SEARCH;
}

bool is_rt_disabled_env() {
    char buf[32] = {};
    DWORD n = GetEnvironmentVariableA("LARP_RT", buf, sizeof(buf));
    if (n == 0) return false;
    return (_stricmp(buf, "off") == 0 || _stricmp(buf, "0") == 0 || _stricmp(buf, "false") == 0);
}

void write_default_ini_if_missing() {
    DWORD attr = GetFileAttributesA(g_ini_path);
    if (attr != INVALID_FILE_ATTRIBUTES) return;
    FILE* f = std::fopen(g_ini_path, "w");
    if (!f) return;
    std::fprintf(f,
        "; VOptimize.ini — GTA VI Performance, Stability & City Optimization Mod (v0.4.0)\n"
        "; Changes hot-reload automatically every ~2 seconds while playing.\n"
        ";\n"
        "; Presets:\n"
        ";   quality     = zero-artifact mode: all shadows/reflections/lighting 1x + crash guards + city AI governor + thread boost\n"
        ";   balanced    = zero-lighting-artifact mode: same as quality + caches non-lighting secondary passes\n"
        ";   performance = aggressive temporal caching (higher FPS, may cause shadow/light flicker in some scenes)\n"
        ";   custom      = uses exact values in [phase_intervals] below\n"
        "\n"
        "[general]\n"
        "enabled=1\n"
        "preset=quality\n"
        "crash_guards=1\n"
        "city_adaptive_ai=1\n"
        "city_target_fps=24\n"
        "critical_phase_boost=1\n"
        "paraboloid_round_robin=0\n"
        "profile_log=0\n"
        "adaptive=0\n"
        "adaptive_target_ms=30\n"
        "\n"
        "[phase_intervals]\n"
        "; -1 = use preset default | 1 = every frame | N > 1 = every Nth frame | 0 = skip\n"
        "phase_18=-1 ; reflection_map\n"
        "phase_21=-1 ; paraboloid_shadows (local lights)\n"
        "phase_24=-1 ; cascade_shadows_1 (mid sun shadow)\n"
        "phase_25=-1 ; cascade_shadows_2 (far sun shadow)\n"
        "phase_26=-1 ; cascade_shadows_3 (distant sun shadow)\n"
        "phase_43=-1 ; mirror_reflection\n"
        "phase_48=-1 ; hair_cascade_shadows\n"
        "phase_78=-1 ; phase 78 (RT/GI BVH update)\n"
    );
    std::fclose(f);
}

void load_ini() {
    g_cfg.enabled.store(GetPrivateProfileIntA("general", "enabled", 1, g_ini_path) != 0, std::memory_order_relaxed);
    g_cfg.crash_guards.store(GetPrivateProfileIntA("general", "crash_guards", 1, g_ini_path) != 0, std::memory_order_relaxed);
    g_cfg.city_adaptive_ai.store(GetPrivateProfileIntA("general", "city_adaptive_ai", 1, g_ini_path) != 0, std::memory_order_relaxed);
    int tfps = GetPrivateProfileIntA("general", "city_target_fps", 24, g_ini_path);
    g_cfg.city_target_fps.store(std::clamp(tfps, 12, 60), std::memory_order_relaxed);
    g_cfg.profile_log.store(GetPrivateProfileIntA("general", "profile_log", 0, g_ini_path) != 0, std::memory_order_relaxed);
    g_cfg.critical_phase_boost.store(GetPrivateProfileIntA("general", "critical_phase_boost", 1, g_ini_path) != 0, std::memory_order_relaxed);
    g_cfg.paraboloid_round_robin.store(GetPrivateProfileIntA("general", "paraboloid_round_robin", 0, g_ini_path) != 0, std::memory_order_relaxed);
    g_cfg.adaptive.store(GetPrivateProfileIntA("general", "adaptive", 0, g_ini_path) != 0, std::memory_order_relaxed);
    g_cfg.adaptive_target_ms.store(GetPrivateProfileIntA("general", "adaptive_target_ms", 30, g_ini_path), std::memory_order_relaxed);

    char preset[32] = {};
    GetPrivateProfileStringA("general", "preset", "quality", preset, sizeof(preset), g_ini_path);

    int defaults[MAX_PHASES];
    for (size_t i = 0; i < MAX_PHASES; ++i) defaults[i] = 1;

    const bool rt_off = is_rt_disabled_env();

    if (_stricmp(preset, "quality") == 0) {
        // Zero-artifact mode: all shadows, reflections, and lighting run every frame (1x).
    } else if (_stricmp(preset, "balanced") == 0) {
        // Zero-lighting-artifact mode: all shadows/reflections/lighting 1x, only non-lighting secondary passes cached.
        defaults[38] = 2; // ped_damage
        defaults[41] = 2; // rain_collision_map
        defaults[44] = 2; // trail_map
    } else if (_stricmp(preset, "performance") == 0) {
        defaults[18] = 6; // reflection_map
        defaults[21] = 4; // paraboloid_shadows
        defaults[24] = 4; // cascade_shadows_1
        defaults[25] = 8; // cascade_shadows_2
        defaults[26] = 12; // cascade_shadows_3
        defaults[38] = 4; // ped_damage
        defaults[41] = 4; // rain_collision_map
        defaults[43] = 6; // mirror_reflection
        defaults[44] = 4; // trail_map
        defaults[48] = 0; // hair_cascade_shadows
        if (rt_off) defaults[78] = 0;
    }

    int stagger_idx = 0;
    for (size_t id = 0; id < MAX_PHASES; ++id) {
        char key[32];
        std::snprintf(key, sizeof(key), "phase_%zu", id);
        int iv = GetPrivateProfileIntA("phase_intervals", key, -1, g_ini_path);
        if (iv < 0) iv = defaults[id];
        if (iv > 60) iv = 60;
        g_cfg.interval[id].store(iv, std::memory_order_relaxed);
        if (iv > 1) {
            g_cfg.stagger[id].store(stagger_idx % iv, std::memory_order_relaxed);
            stagger_idx++;
        } else {
            g_cfg.stagger[id].store(0, std::memory_order_relaxed);
        }
    }
}

void __fastcall hook_render_phase_invoke(PhaseRecord* phase) {
    if (!phase || !phase->fn) return;

    const uint32_t id = phase->id;
    uint64_t frame = g_frame_num.load(std::memory_order_relaxed);

    // Phase 62 ("begin of the frame's draws") marks each new render frame
    if (id == 62) {
        frame = g_frame_num.fetch_add(1, std::memory_order_relaxed) + 1;
        g_paraboloid_call_idx.store(0, std::memory_order_relaxed);

        // Track smooth EMA frame time (1 QPC call/frame) for city AI governor & profiler
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        int64_t prev = g_last_frame_qpc.exchange(now.QuadPart, std::memory_order_relaxed);
        if (prev > 0 && g_qpc_freq.QuadPart > 0) {
            int64_t dt_us = ((now.QuadPart - prev) * 1000000LL) / g_qpc_freq.QuadPart;
            if (dt_us > 1000 && dt_us < 500000) {
                int64_t ema = g_ema_frame_us.load(std::memory_order_relaxed);
                ema = (ema * 15 + dt_us) / 16;
                g_ema_frame_us.store(ema, std::memory_order_relaxed);
            }
        }
    }

    // Optional temporal caching (disabled by default in quality preset)
    if (id < MAX_PHASES && frame > 150 && g_cfg.enabled.load(std::memory_order_relaxed)) {
        const int iv = g_cfg.interval[id].load(std::memory_order_relaxed);
        if (iv == 0) {
            if (g_cfg.profile_log.load(std::memory_order_relaxed))
                g_stats[id].skips.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (iv > 1) {
            bool should_throttle = true;
            if (g_cfg.adaptive.load(std::memory_order_relaxed)) {
                int64_t target_us = static_cast<int64_t>(g_cfg.adaptive_target_ms.load(std::memory_order_relaxed)) * 1000LL;
                if (g_ema_frame_us.load(std::memory_order_relaxed) < target_us) {
                    should_throttle = false;
                }
            }
            if (should_throttle) {
                bool skip = false;
                if (id == 21 && g_cfg.paraboloid_round_robin.load(std::memory_order_relaxed)) {
                    uint32_t cidx = g_paraboloid_call_idx.fetch_add(1, std::memory_order_relaxed);
                    skip = ((cidx + frame) % static_cast<uint64_t>(iv)) != 0;
                } else {
                    int st = g_cfg.stagger[id].load(std::memory_order_relaxed);
                    skip = static_cast<int>(frame % static_cast<uint64_t>(iv)) != st;
                }
                if (skip) {
                    if (g_cfg.profile_log.load(std::memory_order_relaxed))
                        g_stats[id].skips.fetch_add(1, std::memory_order_relaxed);
                    return;
                }
            }
        }
    }

    // Critical-path thread priority boost for single-thread heavy phases (lighting=1, scene_water=11)
    int saved_prio = THREAD_PRIORITY_ERROR_RETURN;
    HANDLE cur_thread = nullptr;
    if ((id == 1 || id == 11) && g_cfg.enabled.load(std::memory_order_relaxed) &&
        g_cfg.critical_phase_boost.load(std::memory_order_relaxed)) {
        cur_thread = GetCurrentThread();
        saved_prio = GetThreadPriority(cur_thread);
        if (saved_prio != THREAD_PRIORITY_ERROR_RETURN && saved_prio < THREAD_PRIORITY_ABOVE_NORMAL) {
            SetThreadPriority(cur_thread, THREAD_PRIORITY_ABOVE_NORMAL);
        } else {
            saved_prio = THREAD_PRIORITY_ERROR_RETURN;
        }
    }

    const bool do_prof = g_cfg.profile_log.load(std::memory_order_relaxed) && (id < MAX_PHASES);
    LARGE_INTEGER t0{};
    if (do_prof) QueryPerformanceCounter(&t0);

    phase->fn(phase->ctx, phase->arg);

    if (do_prof) {
        LARGE_INTEGER t1{};
        QueryPerformanceCounter(&t1);
        uint64_t dt = static_cast<uint64_t>(t1.QuadPart - t0.QuadPart);
        g_stats[id].calls.fetch_add(1, std::memory_order_relaxed);
        g_stats[id].qpc_ticks.fetch_add(dt, std::memory_order_relaxed);
        uint64_t cur_max = g_stats[id].max_ticks.load(std::memory_order_relaxed);
        while (dt > cur_max && !g_stats[id].max_ticks.compare_exchange_weak(cur_max, dt, std::memory_order_relaxed)) {}
    }

    if (saved_prio != THREAD_PRIORITY_ERROR_RETURN && cur_thread) {
        SetThreadPriority(cur_thread, saved_prio);
    }
}

bool safe_read(uintptr_t addr, void* out, size_t n) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(addr), out, n, &got) && got == n;
}

bool is_writable_data(uintptr_t addr) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    DWORD p = mbi.Protect & 0xFF;
    return (p == PAGE_READWRITE || p == PAGE_WRITECOPY || p == PAGE_EXECUTE_READWRITE);
}

void update_city_adaptive_ai(uintptr_t base) {
    if (g_frame_num.load(std::memory_order_relaxed) < 200) return;

    const uintptr_t ped_addr = base + RVA_GLOBAL_PED_DENSITY;
    const uintptr_t veh_addr = base + RVA_GLOBAL_VEH_DENSITY;
    if (!is_writable_data(ped_addr) || !is_writable_data(veh_addr)) return;

    float* ped_ptr = reinterpret_cast<float*>(ped_addr);
    float* veh_ptr = reinterpret_cast<float*>(veh_addr);

    if (!g_density_captured) {
        float p = *ped_ptr;
        float v = *veh_ptr;
        if (p > 0.05f && p <= 5.0f && v > 0.05f && v <= 5.0f) {
            g_orig_ped_density = p;
            g_orig_veh_density = v;
            g_density_captured = true;
            log_msg("City AI Governor attached (baseline ped=%.2f veh=%.2f)", p, v);
        }
        return;
    }

    float desired_scale = 1.0f;
    if (g_cfg.enabled.load(std::memory_order_relaxed) && g_cfg.city_adaptive_ai.load(std::memory_order_relaxed)) {
        const double ema_ms = static_cast<double>(g_ema_frame_us.load(std::memory_order_relaxed)) / 1000.0;
        const double target_ms = 1000.0 / static_cast<double>(g_cfg.city_target_fps.load(std::memory_order_relaxed));
        if (ema_ms > target_ms * 1.35) {
            desired_scale = 0.35f; // Heavy city load
        } else if (ema_ms > target_ms * 1.10) {
            desired_scale = 0.60f; // Moderate city load
        } else {
            desired_scale = 1.00f; // Smooth — full normal density
        }
    }

    // Smoothly ramp so density never snaps abruptly
    g_cur_ai_scale += (desired_scale - g_cur_ai_scale) * 0.25f;
    *ped_ptr = g_orig_ped_density * g_cur_ai_scale;
    *veh_ptr = g_orig_veh_density * g_cur_ai_scale;
}

uintptr_t find_game_image() {
    uintptr_t own = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    uintptr_t addr = 0x10000;
    MEMORY_BASIC_INFORMATION mbi{};
    while (addr < 0x7FFFFFFF0000ULL && VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi))) {
        uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        uintptr_t next = base + std::max<size_t>(mbi.RegionSize, 0x1000);
        if (mbi.State == MEM_COMMIT && mbi.BaseAddress == mbi.AllocationBase && base != own && mbi.RegionSize >= 0x1000) {
            uint8_t hdr[0x400];
            if (safe_read(base, hdr, sizeof(hdr)) && hdr[0] == 'M' && hdr[1] == 'Z') {
                uint32_t pe_off = *reinterpret_cast<uint32_t*>(hdr + 0x3C);
                if (pe_off + 0x60 < sizeof(hdr) &&
                    hdr[pe_off] == 'P' && hdr[pe_off + 1] == 'E' && hdr[pe_off + 2] == 0 && hdr[pe_off + 3] == 0) {
                    uint32_t size_of_image = *reinterpret_cast<uint32_t*>(hdr + pe_off + 24 + 56);
                    if (size_of_image >= 0x6000000) {
                        uint8_t sig[14];
                        if (safe_read(base + RVA_RENDER_PHASE_INVOKE, sig, sizeof(sig)) &&
                            std::memcmp(sig, SIG_RENDER_PHASE_INVOKE, sizeof(sig)) == 0) {
                            return base;
                        }
                    }
                }
            }
        }
        if (next <= addr) break;
        addr = next;
    }
    return 0;
}

void verify_crash_guards(uintptr_t base) {
    uint8_t b1 = 0, ep[6] = {}, n20[7] = {}, n38[7] = {};
    if (safe_read(base + RVA_CRASH_POOL_INT3, &b1, 1) && b1 == 0xCC &&
        safe_read(base + RVA_CRASH_POOL_EPILOGUE, ep, sizeof(ep)) &&
        std::memcmp(ep, SIG_CRASH_POOL_EPILOGUE, sizeof(ep)) == 0) {
        g_guard_pool_ok.store(true, std::memory_order_release);
    }
    if (safe_read(base + RVA_CRASH_NULL20, n20, sizeof(n20)) &&
        std::memcmp(n20, SIG_CRASH_NULL20, sizeof(n20)) == 0) {
        g_guard_null20_ok.store(true, std::memory_order_release);
    }
    if (safe_read(base + RVA_CRASH_NULL38, n38, sizeof(n38)) &&
        std::memcmp(n38, SIG_CRASH_NULL38, sizeof(n38)) == 0) {
        g_guard_null38_ok.store(true, std::memory_order_release);
    }
    log_msg("Crash guards verified: pool_int3(+0x8F67E7)=%d null20(+0x51363C4)=%d null38(+0x5247A9B)=%d",
            g_guard_pool_ok.load() ? 1 : 0,
            g_guard_null20_ok.load() ? 1 : 0,
            g_guard_null38_ok.load() ? 1 : 0);
}

bool install_abs_jmp14(uintptr_t target, void* detour) {
    uint8_t patch[14];
    patch[0] = 0xFF;
    patch[1] = 0x25;
    patch[2] = 0x00;
    patch[3] = 0x00;
    patch[4] = 0x00;
    patch[5] = 0x00;
    uint64_t dst = reinterpret_cast<uint64_t>(detour);
    std::memcpy(patch + 6, &dst, 8);

    DWORD old_prot = 0;
    if (!VirtualProtect(reinterpret_cast<LPVOID>(target), sizeof(patch), PAGE_EXECUTE_READWRITE, &old_prot)) {
        log_msg("ERROR: VirtualProtect failed at 0x%llX (err=%lu)", (unsigned long long)target, GetLastError());
        return false;
    }
    std::memcpy(reinterpret_cast<void*>(target), patch, sizeof(patch));
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(target), sizeof(patch));
    VirtualProtect(reinterpret_cast<LPVOID>(target), sizeof(patch), old_prot, &old_prot);
    return true;
}

void dump_profile_window(uint64_t frames_in_window) {
    if (frames_in_window == 0 || g_qpc_freq.QuadPart == 0) return;

    struct Row {
        uint32_t id;
        uint64_t calls;
        uint64_t skips;
        double ms_per_frame;
        double max_ms;
    };
    Row rows[MAX_PHASES];
    size_t n = 0;
    double total_cpu_ms = 0.0;

    for (uint32_t id = 0; id < MAX_PHASES; ++id) {
        uint64_t c = g_stats[id].calls.exchange(0, std::memory_order_relaxed);
        uint64_t s = g_stats[id].skips.exchange(0, std::memory_order_relaxed);
        uint64_t t = g_stats[id].qpc_ticks.exchange(0, std::memory_order_relaxed);
        uint64_t m = g_stats[id].max_ticks.exchange(0, std::memory_order_relaxed);
        if (c == 0 && s == 0) continue;
        double ms_total = (static_cast<double>(t) * 1000.0) / static_cast<double>(g_qpc_freq.QuadPart);
        double ms_pf = ms_total / static_cast<double>(frames_in_window);
        double max_ms = (static_cast<double>(m) * 1000.0) / static_cast<double>(g_qpc_freq.QuadPart);
        total_cpu_ms += ms_pf;
        rows[n++] = {id, c, s, ms_pf, max_ms};
    }

    std::sort(rows, rows + n, [](const Row& a, const Row& b) {
        return a.ms_per_frame > b.ms_per_frame;
    });

    double ema_ms = static_cast<double>(g_ema_frame_us.load(std::memory_order_relaxed)) / 1000.0;
    log_msg("=== PROFILE WINDOW: frames=%llu ema=%.2fms (%.1f fps) ai_scale=%.2f guards=[%llu/%llu/%llu] ===",
            (unsigned long long)frames_in_window, ema_ms, ema_ms > 0.1 ? (1000.0 / ema_ms) : 0.0, g_cur_ai_scale,
            (unsigned long long)g_recovered_pool.load(),
            (unsigned long long)g_recovered_null20.load(),
            (unsigned long long)g_recovered_null38.load());
    size_t limit = std::min<size_t>(n, 20);
    for (size_t i = 0; i < limit; ++i) {
        const auto& r = rows[i];
        log_msg("  phase %3u (%-20s): %6.3f ms/f | max %6.2f ms | calls=%5llu skips=%5llu iv=%d",
                r.id, phase_name(r.id), r.ms_per_frame, r.max_ms,
                (unsigned long long)r.calls, (unsigned long long)r.skips,
                g_cfg.interval[r.id].load(std::memory_order_relaxed));
    }
}

DWORD WINAPI worker_thread(LPVOID) {
    QueryPerformanceFrequency(&g_qpc_freq);
    write_default_ini_if_missing();
    load_ini();

    // Install VEH early so startup race crashes (+0x51363C4) are caught immediately once image maps
    g_veh_handle = AddVectoredExceptionHandler(1, voptimize_veh);

    char preset[32] = {};
    GetPrivateProfileStringA("general", "preset", "quality", preset, sizeof(preset), g_ini_path);
    log_msg("VOptimize v0.4.0 initialized (preset=%s guards=%d city_ai=%d target_fps=%d boost=%d)",
            preset,
            g_cfg.crash_guards.load() ? 1 : 0,
            g_cfg.city_adaptive_ai.load() ? 1 : 0,
            g_cfg.city_target_fps.load(),
            g_cfg.critical_phase_boost.load() ? 1 : 0);

    uintptr_t game_base = 0;
    for (int attempt = 0; attempt < 6000 && g_running.load(); ++attempt) {
        game_base = find_game_image();
        if (game_base != 0) break;
        Sleep(20);
    }

    if (game_base == 0) {
        log_msg("ERROR: timed out waiting for game_scarlett_master.exe image.");
        return 0;
    }

    g_game_base.store(game_base, std::memory_order_release);
    log_msg("Found game_scarlett_master.exe at 0x%llX (signature verified at +0x%llX)",
            (unsigned long long)game_base, (unsigned long long)RVA_RENDER_PHASE_INVOKE);
    verify_crash_guards(game_base);

    if (install_abs_jmp14(game_base + RVA_RENDER_PHASE_INVOKE, reinterpret_cast<void*>(&hook_render_phase_invoke))) {
        g_hooked.store(true, std::memory_order_release);
        log_msg("SUCCESS: Hooked frame_render_phase_invoke at 0x%llX",
                (unsigned long long)(game_base + RVA_RENDER_PHASE_INVOKE));
    } else {
        return 0;
    }

    uint64_t last_frames = 0;
    uint64_t last_guard_total = 0;
    int tick = 0;
    while (g_running.load()) {
        Sleep(1000);
        tick++;
        update_city_adaptive_ai(game_base);
        if (tick % 2 == 0) {
            load_ini();
        }
        uint64_t gt = g_recovered_pool.load() + g_recovered_null20.load() + g_recovered_null38.load();
        if (gt > last_guard_total) {
            last_guard_total = gt;
            log_msg("CRASH GUARD RECOVERED: pool_int3=%llu null20=%llu null38=%llu",
                    (unsigned long long)g_recovered_pool.load(),
                    (unsigned long long)g_recovered_null20.load(),
                    (unsigned long long)g_recovered_null38.load());
        }
        if (tick % 5 == 0 && g_cfg.profile_log.load(std::memory_order_relaxed)) {
            uint64_t cur = g_frame_num.load(std::memory_order_relaxed);
            uint64_t delta = cur - last_frames;
            last_frames = cur;
            if (delta >= 10) {
                dump_profile_window(delta);
            }
        }
    }
    return 0;
}

void init_paths(HMODULE mod) {
    GetModuleFileNameA(mod, g_mod_dir, MAX_PATH);
    char* slash = std::strrchr(g_mod_dir, '\\');
    if (slash) *(slash + 1) = '\0';
    std::snprintf(g_ini_path, sizeof(g_ini_path), "%sVOptimize.ini", g_mod_dir);
    std::snprintf(g_log_path, sizeof(g_log_path), "%sVOptimize.log", g_mod_dir);
    FILE* f = std::fopen(g_log_path, "w");
    if (f) std::fclose(f);
}

} // namespace

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = mod;
        DisableThreadLibraryCalls(mod);
        InitializeCriticalSection(&g_log_cs);
        init_paths(mod);
        HANDLE th = CreateThread(nullptr, 0, worker_thread, nullptr, 0, nullptr);
        if (th) CloseHandle(th);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_running.store(false);
        if (g_veh_handle) RemoveVectoredExceptionHandler(g_veh_handle);
    }
    return TRUE;
}
