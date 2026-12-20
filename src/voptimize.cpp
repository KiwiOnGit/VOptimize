// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 KiwiOnGit
//
// VOptimize.asi v0.5.0 — Native Code-Level Performance, Streaming & Stability Mod for GTA VI (VODKA)
// Standalone x64 DLL loaded directly by VODKA from vodka/mods/VOptimize.asi (build 1.0.2.1 / 930.048.020)
// Zero settings downgrades, zero density lowering, zero shadow/lighting skipping by default.
//
// Verified Engine Optimizations & Fixes:
//  1. Root-Cause Pool Capacity Expander (+0x5ADA1A2 -> pool_init for 0x1499aad38):
//       - Doubles the 3-slot lock-free pool (elem=0x9660) to 6 slots at init time so dense cities
//         do not overflow into the +0x8F67E7 int3 trap.
//  2. Zero-Overhead VEH Crash Guards (exact byte-verified):
//       - +0x8F67E7  (0x80000003 int3 pool overflow fallback -> clean void epilogue +0x8F670C)
//       - +0x51363C4 (0xc0000005 null read [rax+0x20] startup/streaming race -> empty-table exit +0x5136730)
//       - +0x5247A9B (0xc0000005 null vtable read [rax+0x38] freed slot -> loop next-entry +0x5247AB8)
//  3. Per-Frame Texture/Mip Streaming Job Booster (+0x9C3E1C0, 3x u32 job limits):
//       - Doubles GTA VI's internal per-frame mip streaming job limits when not memory-starved
//         (monitored via g_mem_stream_starved at +0x98D26D0) to accelerate city texture/model loading.
//  4. Critical-Path Thread Priority Boost (+0x43C3890 frame_render_phase_invoke):
//       - Temporarily boosts OS thread priority for single-thread heavy phases (phase 1 lighting &
//         phase 11 scene_water) and restores it immediately on exit.
//  5. Optional Lock-Free Per-Phase Profiler (profile_log=1) & Live VOptimize.ini Hot-Reload.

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

constexpr uintptr_t RVA_RENDER_PHASE_INVOKE = 0x43C3890;
constexpr uint8_t SIG_RENDER_PHASE_INVOKE[14] = {
    0x8B, 0x51, 0x18,
    0x48, 0x8B, 0x41, 0x08,
    0x48, 0x8B, 0x49, 0x10,
    0x48, 0xFF, 0xE0
};

// Root-cause pool capacity fix for +0x8F67E7 (pool 0x1499aad38 init at +0x5ADA1A2)
constexpr uintptr_t RVA_POOL_INIT_CALL      = 0x5ADA1A2;
constexpr uintptr_t RVA_POOL_INIT_TARGET    = 0x16CBE00;
constexpr uint8_t SIG_POOL_INIT_CALL[5]     = { 0xE8, 0x59, 0x1C, 0xBF, 0xFB };

// VEH Crash Guards (verified retail build 1.0.2.1)
constexpr uintptr_t RVA_CRASH_POOL_INT3     = 0x08F67E7;
constexpr uintptr_t RVA_CRASH_POOL_EPILOGUE = 0x08F670C;
constexpr uint8_t SIG_CRASH_POOL_EPILOGUE[6] = { 0x48, 0x83, 0xC4, 0x28, 0x5B, 0x5D };

constexpr uintptr_t RVA_CRASH_NULL20        = 0x51363C4;
constexpr uintptr_t RVA_CRASH_NULL20_EXIT   = 0x5136730;
constexpr uint8_t SIG_CRASH_NULL20[7]       = { 0x8B, 0x78, 0x20, 0x85, 0xFF, 0x0F, 0x84 };

constexpr uintptr_t RVA_CRASH_NULL38        = 0x5247A9B;
constexpr uintptr_t RVA_CRASH_NULL38_NEXT   = 0x5247AB8;
constexpr uint8_t SIG_CRASH_NULL38[7]       = { 0x48, 0x8B, 0x40, 0x38, 0x48, 0x39, 0xC8 };

// Verified writable mip/texture streaming globals (larp_game::hooks::MipCounts)
constexpr uintptr_t RVA_MIP_JOB_LIMITS      = 0x9C3E1C0; // 3x uint32_t per-frame streaming job caps
constexpr uintptr_t RVA_MEM_STREAM_STARVED  = 0x98D26D0; // uint8_t starved flag

constexpr size_t MAX_PHASES = 256;

struct PhaseRecord {
    uint64_t unk0;
    void (*fn)(void* ctx, uint32_t arg);
    void* ctx;
    uint32_t arg;
    uint32_t id;
};

struct PhaseStats {
    std::atomic<uint64_t> calls{0};
    std::atomic<uint64_t> qpc_ticks{0};
    std::atomic<uint64_t> max_ticks{0};
};

using PoolInitFn = void* (__fastcall*)(void* self, uint32_t count, uint32_t elem_size);
PoolInitFn g_orig_pool_init = nullptr;

std::atomic<uintptr_t> g_game_base{0};
std::atomic<bool> g_guard_pool_ok{false};
std::atomic<bool> g_guard_null20_ok{false};
std::atomic<bool> g_guard_null38_ok{false};
std::atomic<uint64_t> g_recovered_pool{0};
std::atomic<uint64_t> g_recovered_null20{0};
std::atomic<uint64_t> g_recovered_null38{0};

std::atomic<bool> g_enabled{true};
std::atomic<bool> g_crash_guards{true};
std::atomic<bool> g_streaming_boost{true};
std::atomic<bool> g_critical_boost{true};
std::atomic<bool> g_profile_log{false};

std::atomic<uint64_t> g_frame_num{0};
std::atomic<bool> g_running{true};
PhaseStats g_stats[MAX_PHASES];

// Streaming job limits state
bool g_mip_limits_captured = false;
uint32_t g_orig_mip_limits[3] = {0, 0, 0};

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
        case 11: return "scene_water";
        case 15: return "scene_postfx";
        case 18: return "reflection_map";
        case 21: return "paraboloid_shadows";
        case 23: return "cascade_shadows_0";
        case 24: return "cascade_shadows_1";
        case 25: return "cascade_shadows_2";
        case 26: return "cascade_shadows_3";
        case 62: return "begin_frame_draws";
        case 64: return "end_frame_draws";
        case 65: return "gbuf_depth_prepass";
        case 69: return "gbuf_batch_lod";
        case 74: return "gbuf_decals";
        case 76: return "gbuf_trees";
        case 78: return "rt_bvh_update";
        default: return "phase";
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

void write_default_ini_if_missing() {
    DWORD attr = GetFileAttributesA(g_ini_path);
    if (attr != INVALID_FILE_ATTRIBUTES) return;
    FILE* f = std::fopen(g_ini_path, "w");
    if (!f) return;
    std::fprintf(f,
        "; VOptimize.ini — GTA VI Code-Level Performance, Streaming & Stability Mod (v0.5.0)\n"
        "; Zero settings downgrades, zero density lowering, zero shadow/lighting skipping.\n"
        "; Changes hot-reload automatically every ~2 seconds.\n"
        "\n"
        "[general]\n"
        "enabled=1\n"
        "crash_guards=1          ; Root pool capacity expansion + VEH guards for +0x8F67E7/+0x51363C4/+0x5247A9B\n"
        "streaming_job_boost=1   ; Doubles per-frame mip/texture streaming job caps when not starved\n"
        "critical_phase_boost=1  ; Boosts thread priority on critical-path lighting/scene phases\n"
        "profile_log=0           ; Set to 1 to log per-phase ms/frame telemetry to VOptimize.log\n"
    );
    std::fclose(f);
}

void load_ini() {
    g_enabled.store(GetPrivateProfileIntA("general", "enabled", 1, g_ini_path) != 0, std::memory_order_relaxed);
    g_crash_guards.store(GetPrivateProfileIntA("general", "crash_guards", 1, g_ini_path) != 0, std::memory_order_relaxed);
    g_streaming_boost.store(GetPrivateProfileIntA("general", "streaming_job_boost", 1, g_ini_path) != 0, std::memory_order_relaxed);
    g_critical_boost.store(GetPrivateProfileIntA("general", "critical_phase_boost", 1, g_ini_path) != 0, std::memory_order_relaxed);
    g_profile_log.store(GetPrivateProfileIntA("general", "profile_log", 0, g_ini_path) != 0, std::memory_order_relaxed);
}

void* __fastcall hook_pool_init_0x9660(void* self, uint32_t count, uint32_t elem_size) {
    uint32_t new_count = count;
    if (g_crash_guards.load(std::memory_order_relaxed) && elem_size == 0x9660 && count > 0 && count <= 64) {
        new_count = count * 2;
        log_msg("ROOT FIX: Expanded pool 0x1499aad38 capacity %u -> %u slots (elem=0x%X)",
                count, new_count, elem_size);
    }
    return g_orig_pool_init(self, new_count, elem_size);
}

LONG CALLBACK voptimize_veh(PEXCEPTION_POINTERS ep) {
    if (!ep || !ep->ExceptionRecord || !ep->ContextRecord) return EXCEPTION_CONTINUE_SEARCH;
    if (!g_crash_guards.load(std::memory_order_relaxed)) return EXCEPTION_CONTINUE_SEARCH;
    const uintptr_t base = g_game_base.load(std::memory_order_acquire);
    if (base == 0) return EXCEPTION_CONTINUE_SEARCH;

    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    const uintptr_t rip = static_cast<uintptr_t>(ep->ContextRecord->Rip);

    if (code == EXCEPTION_BREAKPOINT && g_guard_pool_ok.load(std::memory_order_relaxed) &&
        rip == base + RVA_CRASH_POOL_INT3) {
        ep->ContextRecord->Rip = static_cast<DWORD64>(base + RVA_CRASH_POOL_EPILOGUE);
        g_recovered_pool.fetch_add(1, std::memory_order_relaxed);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_null20_ok.load(std::memory_order_relaxed) &&
        rip == base + RVA_CRASH_NULL20 && ep->ContextRecord->Rax == 0) {
        ep->ContextRecord->Rdi = 0;
        ep->ContextRecord->Rip = static_cast<DWORD64>(base + RVA_CRASH_NULL20_EXIT);
        g_recovered_null20.fetch_add(1, std::memory_order_relaxed);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_null38_ok.load(std::memory_order_relaxed) &&
        rip == base + RVA_CRASH_NULL38 && ep->ContextRecord->Rax == 0) {
        ep->ContextRecord->Rip = static_cast<DWORD64>(base + RVA_CRASH_NULL38_NEXT);
        g_recovered_null38.fetch_add(1, std::memory_order_relaxed);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void __fastcall hook_render_phase_invoke(PhaseRecord* phase) {
    if (!phase || !phase->fn) return;
    const uint32_t id = phase->id;
    if (id == 62) {
        g_frame_num.fetch_add(1, std::memory_order_relaxed);
    }

    int saved_prio = THREAD_PRIORITY_ERROR_RETURN;
    HANDLE cur_thread = nullptr;
    if ((id == 1 || id == 11) && g_enabled.load(std::memory_order_relaxed) &&
        g_critical_boost.load(std::memory_order_relaxed)) {
        cur_thread = GetCurrentThread();
        saved_prio = GetThreadPriority(cur_thread);
        if (saved_prio != THREAD_PRIORITY_ERROR_RETURN && saved_prio < THREAD_PRIORITY_ABOVE_NORMAL) {
            SetThreadPriority(cur_thread, THREAD_PRIORITY_ABOVE_NORMAL);
        } else {
            saved_prio = THREAD_PRIORITY_ERROR_RETURN;
        }
    }

    const bool do_prof = g_profile_log.load(std::memory_order_relaxed) && (id < MAX_PHASES);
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

void update_streaming_job_limits(uintptr_t base) {
    if (g_frame_num.load(std::memory_order_relaxed) < 150) return;
    const uintptr_t lim_addr = base + RVA_MIP_JOB_LIMITS;
    const uintptr_t stv_addr = base + RVA_MEM_STREAM_STARVED;
    if (!is_writable_data(lim_addr)) return;

    uint32_t* lim = reinterpret_cast<uint32_t*>(lim_addr);
    if (!g_mip_limits_captured) {
        if (lim[0] > 0 && lim[0] <= 256 && lim[1] > 0 && lim[1] <= 256 && lim[2] > 0 && lim[2] <= 256) {
            g_orig_mip_limits[0] = lim[0];
            g_orig_mip_limits[1] = lim[1];
            g_orig_mip_limits[2] = lim[2];
            g_mip_limits_captured = true;
            log_msg("Streaming Job Booster attached (native mip job limits: %u / %u / %u)",
                    lim[0], lim[1], lim[2]);
        }
        return;
    }

    uint8_t starved = 0;
    safe_read(stv_addr, &starved, 1);

    const bool boost = g_enabled.load(std::memory_order_relaxed) &&
                       g_streaming_boost.load(std::memory_order_relaxed) &&
                       (starved == 0);
    for (int i = 0; i < 3; ++i) {
        uint32_t target = boost ? std::min<uint32_t>(g_orig_mip_limits[i] * 2, 128) : g_orig_mip_limits[i];
        if (lim[i] != target) lim[i] = target;
    }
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

bool install_abs_jmp14(uintptr_t target, void* detour) {
    uint8_t patch[14] = { 0xFF, 0x25, 0, 0, 0, 0 };
    uint64_t dst = reinterpret_cast<uint64_t>(detour);
    std::memcpy(patch + 6, &dst, 8);
    DWORD old_prot = 0;
    if (!VirtualProtect(reinterpret_cast<LPVOID>(target), sizeof(patch), PAGE_EXECUTE_READWRITE, &old_prot))
        return false;
    std::memcpy(reinterpret_cast<void*>(target), patch, sizeof(patch));
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(target), sizeof(patch));
    VirtualProtect(reinterpret_cast<LPVOID>(target), sizeof(patch), old_prot, &old_prot);
    return true;
}

void* alloc_near_trampoline(uintptr_t near_addr, void* dst) {
    for (int64_t off = 0x10000; off < 0x70000000LL; off += 0x10000) {
        uintptr_t cand = near_addr - static_cast<uintptr_t>(off);
        if (cand < 0x10000) break;
        void* mem = VirtualAlloc(reinterpret_cast<LPVOID>(cand), 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        if (mem) {
            uint8_t stub[14] = { 0xFF, 0x25, 0, 0, 0, 0 };
            uint64_t d = reinterpret_cast<uint64_t>(dst);
            std::memcpy(stub + 6, &d, 8);
            std::memcpy(mem, stub, 14);
            FlushInstructionCache(GetCurrentProcess(), mem, 14);
            return mem;
        }
    }
    return nullptr;
}

void install_pool_expander(uintptr_t base) {
    uint8_t sig[5] = {};
    if (!safe_read(base + RVA_POOL_INIT_CALL, sig, 5) || std::memcmp(sig, SIG_POOL_INIT_CALL, 5) != 0) {
        log_msg("WARN: pool init call signature mismatch at +0x%llX", (unsigned long long)RVA_POOL_INIT_CALL);
        return;
    }
    g_orig_pool_init = reinterpret_cast<PoolInitFn>(base + RVA_POOL_INIT_TARGET);
    void* tramp = alloc_near_trampoline(base + RVA_POOL_INIT_CALL, reinterpret_cast<void*>(&hook_pool_init_0x9660));
    if (!tramp) return;
    int64_t rel = reinterpret_cast<intptr_t>(tramp) - static_cast<intptr_t>(base + RVA_POOL_INIT_CALL + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) return;
    int32_t rel32 = static_cast<int32_t>(rel);
    uint8_t patch[5] = { 0xE8 };
    std::memcpy(patch + 1, &rel32, 4);
    DWORD old_prot = 0;
    if (VirtualProtect(reinterpret_cast<LPVOID>(base + RVA_POOL_INIT_CALL), 5, PAGE_EXECUTE_READWRITE, &old_prot)) {
        std::memcpy(reinterpret_cast<void*>(base + RVA_POOL_INIT_CALL), patch, 5);
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(base + RVA_POOL_INIT_CALL), 5);
        VirtualProtect(reinterpret_cast<LPVOID>(base + RVA_POOL_INIT_CALL), 5, old_prot, &old_prot);
        log_msg("SUCCESS: Installed root-cause pool capacity expander at +0x%llX", (unsigned long long)RVA_POOL_INIT_CALL);
    }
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
            g_guard_pool_ok.load() ? 1 : 0, g_guard_null20_ok.load() ? 1 : 0, g_guard_null38_ok.load() ? 1 : 0);
}

void dump_profile_window(uint64_t frames_in_window) {
    if (frames_in_window == 0 || g_qpc_freq.QuadPart == 0) return;
    struct Row { uint32_t id; uint64_t calls; double ms_pf; double max_ms; };
    Row rows[MAX_PHASES];
    size_t n = 0;
    for (uint32_t id = 0; id < MAX_PHASES; ++id) {
        uint64_t c = g_stats[id].calls.exchange(0, std::memory_order_relaxed);
        uint64_t t = g_stats[id].qpc_ticks.exchange(0, std::memory_order_relaxed);
        uint64_t m = g_stats[id].max_ticks.exchange(0, std::memory_order_relaxed);
        if (c == 0) continue;
        double ms_pf = ((static_cast<double>(t) * 1000.0) / static_cast<double>(g_qpc_freq.QuadPart)) / static_cast<double>(frames_in_window);
        double max_ms = (static_cast<double>(m) * 1000.0) / static_cast<double>(g_qpc_freq.QuadPart);
        rows[n++] = {id, c, ms_pf, max_ms};
    }
    std::sort(rows, rows + n, [](const Row& a, const Row& b) { return a.ms_pf > b.ms_pf; });
    log_msg("=== PROFILE WINDOW: frames=%llu guards=[%llu/%llu/%llu] ===",
            (unsigned long long)frames_in_window,
            (unsigned long long)g_recovered_pool.load(),
            (unsigned long long)g_recovered_null20.load(),
            (unsigned long long)g_recovered_null38.load());
    for (size_t i = 0; i < std::min<size_t>(n, 15); ++i) {
        log_msg("  phase %3u (%-18s): %6.3f ms/f | max %6.2f ms | calls=%5llu",
                rows[i].id, phase_name(rows[i].id), rows[i].ms_pf, rows[i].max_ms, (unsigned long long)rows[i].calls);
    }
}

DWORD WINAPI worker_thread(LPVOID) {
    QueryPerformanceFrequency(&g_qpc_freq);
    write_default_ini_if_missing();
    load_ini();

    g_veh_handle = AddVectoredExceptionHandler(1, voptimize_veh);
    log_msg("VOptimize v0.5.0 initialized (guards=%d stream_boost=%d phase_boost=%d)",
            g_crash_guards.load() ? 1 : 0, g_streaming_boost.load() ? 1 : 0, g_critical_boost.load() ? 1 : 0);

    uintptr_t game_base = 0;
    for (int attempt = 0; attempt < 6000 && g_running.load(); ++attempt) {
        game_base = find_game_image();
        if (game_base != 0) break;
        Sleep(10);
    }
    if (game_base == 0) return 0;

    g_game_base.store(game_base, std::memory_order_release);
    log_msg("Found game_scarlett_master.exe at 0x%llX", (unsigned long long)game_base);
    verify_crash_guards(game_base);
    install_pool_expander(game_base);
    if (install_abs_jmp14(game_base + RVA_RENDER_PHASE_INVOKE, reinterpret_cast<void*>(&hook_render_phase_invoke))) {
        log_msg("SUCCESS: Hooked frame_render_phase_invoke");
    }

    uint64_t last_frames = 0;
    uint64_t last_guard_total = 0;
    int tick = 0;
    while (g_running.load()) {
        Sleep(1000);
        tick++;
        update_streaming_job_limits(game_base);
        if (tick % 2 == 0) load_ini();
        uint64_t gt = g_recovered_pool.load() + g_recovered_null20.load() + g_recovered_null38.load();
        if (gt > last_guard_total) {
            last_guard_total = gt;
            log_msg("CRASH GUARD RECOVERED: pool_int3=%llu null20=%llu null38=%llu",
                    (unsigned long long)g_recovered_pool.load(),
                    (unsigned long long)g_recovered_null20.load(),
                    (unsigned long long)g_recovered_null38.load());
        }
        if (tick % 5 == 0 && g_profile_log.load(std::memory_order_relaxed)) {
            uint64_t cur = g_frame_num.load(std::memory_order_relaxed);
            uint64_t delta = cur - last_frames;
            last_frames = cur;
            if (delta >= 10) dump_profile_window(delta);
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
