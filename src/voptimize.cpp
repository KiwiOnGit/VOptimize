// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 KiwiOnGit
//
// VOptimize.asi v2.2.0 — Crash-Shield, Low-Latency, Anti-Stutter, Audio & VRAM Hardening Mod for GTA VI (VODKA)
// Standalone x64 DLL loaded directly by VODKA from vodka/mods/VOptimize.asi (build 1.0.2.1 / 930.048.020)
//
// 100% Zero Settings Downgrades, Zero Density Lowering, Zero Shadow/Lighting Skipping:
//  1. Root-Cause Engine Fixes + 16 Exact Guards + Universal Layer-2 .pdata Crash Shield:
//       - Root Fix A: Pool 0x1499aad38 expanded 3->6 slots AND forced onto permanent non-paged heap ([pool+0x18]==NULL)
//         via +0x16CBE87->+0x16CC0B0 thread-local selector (+0x5ADA1A2), preventing view-split/zeroing under live workers.
//       - Root Fix B: Paged-pool unmap race seal (+0x2216B00 -> +0x2216B20): flushes XMemMapPhysicalPagesScatter (+0xB18DC0)
//         before releasing lock 0x71B63B8 whenever recursion depth == 1, eliminating physical-page reuse-before-unmap races
//         across all 596 paged pools with zero overhead on bulk end-of-frame flushes.
//       - 16 Exact Byte-Verified VEH Crash Guards (+0x52EFDFE, +0x8F67E7, +0x8F68F4/+0x8F68F9, +0x2215C35 watchdog,
//         +0x51EA957, +0x27EFBE, +0x51363C4->+0x51366C5, +0x5247A9B/+0x5247A5D, +0x4DCBC9D, +0x2279DAA, +0x9C7089,
//         +0x47B7DCB, +0x52501B0, +0x76290A, +0x5290A1E, +0x68DF2).
//       - Universal Layer-2 .pdata + RtlVirtualUnwind Fallback Shield (299,257 game functions + leaf functions + NULL
//         call targets + unseen retail int3/ud2/div0 + last-chance tail VEH after VODKA wcdemand for unseen wild/dangling AVs),
//         with per-thread 1->2->3 frame anti-loop escalation, circuit breaker, and zero-alloc VOptimize-crash.log telemetry.
//  2. 6 GB VRAM Crash Prevention:
//       - Keeps LARP_TEXHEAP_KEEP=1 (32 MiB / 10s cap) so emptied texture heaps are never freed under active GPU reads.
//       - Disables RT slab segregation & 2x mip streaming surges when card_budget_mb <= 5120 (6 GB GPUs).
//  3. High-Resolution Timer + EcoQoS Off + Zero-Syscall Render Worker Scheduling (+0x43C3890).
//  4. Recursive Lock Contention Backoff (+0xA7C3EE -> +0x6180).

#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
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

// Root-cause pool capacity + non-paged heap fix for pool 0x1499aad38 (+0x5ADA1A2 -> +0x16CBE00, +0x16CBE87 -> +0x16CC0B0)
constexpr uintptr_t RVA_POOL_INIT_CALL      = 0x5ADA1A2;
constexpr uintptr_t RVA_POOL_INIT_TARGET    = 0x16CBE00;
constexpr uint8_t SIG_POOL_INIT_CALL[5]     = { 0xE8, 0x59, 0x1C, 0xBF, 0xFB };
constexpr uintptr_t RVA_PAGED_AVAIL_CALL    = 0x16CBE87;
constexpr uintptr_t RVA_PAGED_AVAIL_TARGET  = 0x16CC0B0;
constexpr uint8_t SIG_PAGED_AVAIL_CALL[5]   = { 0xE8, 0x24, 0x02, 0x00, 0x00 };

// Root-cause paged-pool physical-page unmap race seal (+0x2216B00 -> +0x2216B20, lock 0x71B63B8, flush +0xB18DC0)
constexpr uintptr_t RVA_UNMAP_QUEUE_CALL    = 0x2216B00;
constexpr uintptr_t RVA_UNMAP_QUEUE_TARGET  = 0x2216B20;
constexpr uintptr_t RVA_UNMAP_FLUSH_TARGET  = 0x0B18DC0;
constexpr uintptr_t RVA_UNMAP_LOCK_DEPTH    = 0x71B63B8 + 0x10;
constexpr uint8_t SIG_UNMAP_QUEUE_CALL[5]   = { 0xE8, 0x1B, 0x00, 0x00, 0x00 };
constexpr uint8_t SIG_UNMAP_FLUSH[6]        = { 0x48, 0x83, 0xEC, 0x28, 0x8B, 0x15 };

// Recursive lock spin-retry backoff (+0xA7C3EE -> call +0x6180)
constexpr uintptr_t RVA_LOCK_WAIT_CALL      = 0x0A7C3EE;
constexpr uintptr_t RVA_LOCK_WAIT_TARGET    = 0x0006180;
constexpr uint8_t SIG_LOCK_WAIT_CALL[5]     = { 0xE8, 0x8D, 0x9D, 0x58, 0xFF };

// === 16 Exact Byte-Verified Crash Guards (retail build 1.0.2.1 / 930.048.020) ===

// 1. Pool overflow int3 (+0x8F67E7 -> epilogue +0x8F670C)
constexpr uintptr_t RVA_G01_POOL_INT3       = 0x08F67E7;
constexpr uintptr_t RVA_G01_POOL_EPILOGUE   = 0x08F670C;
constexpr uint8_t SIG_G01_POOL_EPILOGUE[6]  = { 0x48, 0x83, 0xC4, 0x28, 0x5B, 0x5D };

// 2. Pool -1 uninitialized index deref (+0x8F68F4 / +0x8F68F9 -> epilogue +0x8F6A02)
constexpr uintptr_t RVA_G02_POOL_NEG1_A     = 0x08F68F4;
constexpr uintptr_t RVA_G02_POOL_NEG1_B     = 0x08F68F9;
constexpr uintptr_t RVA_G02_POOL_NEG1_EPIL  = 0x08F6A02;
constexpr uint8_t SIG_G02_POOL_NEG1[12]     = { 0x48, 0x8B, 0x44, 0xC2, 0x10, 0x8B, 0x8C, 0x08, 0x30, 0x01, 0x00, 0x00 };
constexpr uint8_t SIG_G02_EPIL[6]           = { 0x48, 0x83, 0xC4, 0x78, 0x5B, 0x5D };

// 3. 30-second Watchdog intentional null-write kill (+0x2215C35 -> reset rbx=0x1e, resume +0x2215C41)
constexpr uintptr_t RVA_G03_WATCHDOG        = 0x2215C35;
constexpr uintptr_t RVA_G03_WATCHDOG_RESUME = 0x2215C41;
constexpr uint8_t SIG_G03_WATCHDOG[11]      = { 0xC7, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };

// 4. Null base ptr leaf float (+0x51EA957 when rdx==0x13c|0x150 -> xmm0=xmm1, resume +0x51EA95F)
constexpr uintptr_t RVA_G04_LEAF_13C        = 0x51EA957;
constexpr uintptr_t RVA_G04_LEAF_RESUME     = 0x51EA95F;
constexpr uint8_t SIG_G04_LEAF_13C[8]       = { 0xC5, 0xFA, 0x59, 0x02, 0xC5, 0xF2, 0x5F, 0xC0 };

// 5. Null vtable job dispatch (+0x27EFBE when rax==0 -> skip call to +0x27EFC1)
constexpr uintptr_t RVA_G05_VTBL_JOB        = 0x027EFBE;
constexpr uintptr_t RVA_G05_VTBL_JOB_NEXT   = 0x027EFC1;
constexpr uint8_t SIG_G05_VTBL_JOB[6]       = { 0xFF, 0x50, 0x08, 0x4C, 0x89, 0xE9 };

// 6. Null ptr hash lookup (+0x51363C4 when rax==0 -> true epilogue +0x51366C5 restoring xmm6..9 & rsp+0x60)
constexpr uintptr_t RVA_G06_NULL20          = 0x51363C4;
constexpr uintptr_t RVA_G06_NULL20_EPIL     = 0x51366C5;
constexpr uint8_t SIG_G06_NULL20[7]         = { 0x8B, 0x78, 0x20, 0x85, 0xFF, 0x0F, 0x84 };
constexpr uint8_t SIG_G06_NULL20_EPIL[6]    = { 0xC5, 0xF8, 0x28, 0x74, 0x24, 0x20 };

// 7. Null ptr object loop (+0x5247A9B / +0x5247A5D -> next item +0x5247AB8)
constexpr uintptr_t RVA_G07_NULL38          = 0x5247A9B;
constexpr uintptr_t RVA_G07_NULL18          = 0x5247A5D;
constexpr uintptr_t RVA_G07_NULL38_NEXT     = 0x5247AB8;
constexpr uint8_t SIG_G07_NULL38[7]         = { 0x48, 0x8B, 0x40, 0x38, 0x48, 0x39, 0xC8 };
constexpr uint8_t SIG_G07_NULL18[7]         = { 0x48, 0x8B, 0x42, 0x18, 0x48, 0x8D, 0x0D };

// 8. Audio ring-buffer assert (+0x4DCBC9D: int3 -> +0x4DCBC9E jmp +0x4DCBC8A)
constexpr uintptr_t RVA_G08_AUDIO_INT3      = 0x4DCBC9D;
constexpr uintptr_t RVA_G08_AUDIO_RESUME    = 0x4DCBC9E;
constexpr uint8_t SIG_G08_AUDIO_INT3[3]     = { 0xCC, 0xEB, 0xEA };

// 9. Debug assert int3 (+0x2279DAA: int3 -> +0x2279DAB jmp +0x2279D41)
constexpr uintptr_t RVA_G09_DBG_INT3        = 0x2279DAA;
constexpr uintptr_t RVA_G09_DBG_RESUME      = 0x2279DAB;
constexpr uint8_t SIG_G09_DBG_INT3[3]       = { 0xCC, 0xEB, 0x94 };

// 10. Null r15 deref (+0x9C7089 when r15==0 -> epilogue +0x9C71D9)
constexpr uintptr_t RVA_G10_NULL_R15        = 0x09C7089;
constexpr uintptr_t RVA_G10_NULL_R15_EPIL   = 0x09C71D9;
constexpr uint8_t SIG_G10_NULL_R15[7]       = { 0x41, 0x8B, 0xBF, 0x9C, 0x00, 0x00, 0x00 };
constexpr uint8_t SIG_G10_EPIL[7]           = { 0x48, 0x81, 0xC4, 0x30, 0x01, 0x00, 0x00 };

// 11. Null r10 vector store (+0x47B7DCB when r10==0 -> skip stores to +0x47B7DD8 vzeroupper; jmp)
constexpr uintptr_t RVA_G11_NULL_STORE      = 0x47B7DCB;
constexpr uintptr_t RVA_G11_NULL_STORE_NEXT = 0x47B7DD8;
constexpr uint8_t SIG_G11_NULL_STORE[6]     = { 0xC4, 0x81, 0x7C, 0x11, 0x0C, 0x0A };

// 12. Null vtable query (+0x52501B0 when rax==0 -> rax=0, false branch +0x52501C8)
constexpr uintptr_t RVA_G12_VTBL_QRY        = 0x52501B0;
constexpr uintptr_t RVA_G12_VTBL_QRY_FALSE  = 0x52501C8;
constexpr uint8_t SIG_G12_VTBL_QRY[7]       = { 0xFF, 0x50, 0x08, 0x84, 0xC0, 0x74, 0x11 };

// 13. Null rax loop deref (+0x76290A when rax==0 -> next loop item +0x762917)
constexpr uintptr_t RVA_G13_NULL_50         = 0x076290A;
constexpr uintptr_t RVA_G13_NULL_50_NEXT    = 0x0762917;
constexpr uint8_t SIG_G13_NULL_50[8]        = { 0x48, 0x8B, 0x48, 0x50, 0xE8, 0x5D, 0x71, 0xA9 };

// 14. Null rax struct deref (+0x5290A1E when rax==0 -> rcx=0, zero-count branch +0x5290C8E)
constexpr uintptr_t RVA_G14_NULL_98A        = 0x5290A1E;
constexpr uintptr_t RVA_G14_NULL_98A_ZERO   = 0x5290C8E;
constexpr uint8_t SIG_G14_NULL_98A[10]      = { 0x0F, 0xB7, 0x88, 0x98, 0x00, 0x00, 0x00, 0x66, 0x85, 0xC9 };

// 15. Null rcx flag read (+0x68DF2 when rcx==0 -> r8=0, resume +0x68DF9)
constexpr uintptr_t RVA_G15_NULL_98B        = 0x0068DF2;
constexpr uintptr_t RVA_G15_NULL_98B_NEXT   = 0x0068DF9;
constexpr uint8_t SIG_G15_NULL_98B[7]       = { 0x44, 0x8B, 0x81, 0x98, 0x00, 0x00, 0x00 };

// 16. Zeroed pool slot owner deref (+0x52EFDFE when r14==0 -> zero [rsi+0xc] to skip workers, repair ref, epilogue +0x52EFE80)
constexpr uintptr_t RVA_G16_POOL_OWNER      = 0x52EFDFE;
constexpr uintptr_t RVA_G16_POOL_OWNER_EPIL = 0x52EFE80;
constexpr uint8_t SIG_G16_POOL_OWNER[7]     = { 0x41, 0x8B, 0x8E, 0x8C, 0x0F, 0x00, 0x00 };
constexpr uint8_t SIG_G16_POOL_EPIL[14]     = { 0x48, 0x83, 0xC4, 0x28, 0x5B, 0x5F, 0x5E, 0x41, 0x5C, 0x41, 0x5E, 0x41, 0x5F, 0xC3 };

// Verified writable mip/texture streaming globals (larp_game::hooks::MipCounts)
constexpr uintptr_t RVA_MIP_JOB_LIMITS      = 0x9C3E1C0;
constexpr uintptr_t RVA_MEM_STREAM_STARVED  = 0x98D26D0;

constexpr size_t MAX_PHASES = 256;
constexpr size_t NUM_GUARDS = 16;
constexpr size_t LOOP_TRACKER_SLOTS = 32;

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

// Lock-free per-thread recovery loop & storm tracker (zero heap/TLS allocation inside VEH)
struct ThreadShieldState {
    std::atomic<uint32_t> tid{0};
    uint64_t last_rip{0};
    uint64_t last_rip_ms{0};
    uint32_t same_rip_hits{0};
    uint64_t window_ms{0};
    uint32_t window_hits{0};
};

using PoolInitFn = void* (__fastcall*)(void* self, uint32_t count, uint32_t elem_size);
using PagedAvailFn = uint64_t (__fastcall*)();
using QueueUnmapFn = void (__fastcall*)(void* va);
using FlushUnmapFn = void (__fastcall*)();
using LockWaitFn = uint8_t (__fastcall*)(uintptr_t sem, uint32_t count, uint64_t* snap);
using NtSetTimerResolutionFn = LONG (NTAPI*)(ULONG DesiredResolution, BOOLEAN SetResolution, PULONG CurrentResolution);
using RtlVirtualUnwindFn = PEXCEPTION_ROUTINE (NTAPI*)(
    DWORD HandlerType, DWORD64 ImageBase, DWORD64 ControlPc,
    PRUNTIME_FUNCTION FunctionEntry, PCONTEXT ContextRecord,
    PVOID* HandlerData, PDWORD64 EstablisherFrame,
    PKNONVOLATILE_CONTEXT_POINTERS ContextPointers);

PoolInitFn g_orig_pool_init = nullptr;
PagedAvailFn g_orig_paged_avail = nullptr;
QueueUnmapFn g_orig_queue_unmap = nullptr;
FlushUnmapFn g_orig_flush_unmap = nullptr;
LockWaitFn g_orig_lock_wait = nullptr;
RtlVirtualUnwindFn g_rtl_virtual_unwind = nullptr;
thread_local bool tl_force_non_paged_pool = false;

std::atomic<uintptr_t> g_game_base{0};
std::atomic<uintptr_t> g_code_start{0};
std::atomic<uintptr_t> g_code_end{0};
std::atomic<uintptr_t> g_image_end{0};
std::atomic<const RUNTIME_FUNCTION*> g_pdata{nullptr};
std::atomic<uint32_t> g_pdata_count{0};
std::atomic<bool> g_l2_ready{false};

std::atomic<bool> g_guard_ok[NUM_GUARDS];
std::atomic<uint64_t> g_guard_hits[NUM_GUARDS];
std::atomic<uint64_t> g_auto_recovered{0};
std::atomic<uint64_t> g_auto_last_rva{0};
std::atomic<uint64_t> g_auto_last_caller{0};
std::atomic<uint32_t> g_auto_logged{0};
std::atomic<uint64_t> g_unmap_flushes{0};
std::atomic<uint64_t> g_lock_yields{0};
ThreadShieldState g_shield_threads[LOOP_TRACKER_SLOTS];

std::atomic<bool> g_enabled{true};
std::atomic<bool> g_crash_guards{true};
std::atomic<bool> g_universal_shield{true};
std::atomic<bool> g_streaming_boost{true};
std::atomic<bool> g_tight_vram{false};
std::atomic<bool> g_thread_boost{true};
std::atomic<bool> g_lock_backoff{true};
std::atomic<bool> g_profile_log{false};

std::atomic<uint64_t> g_frame_num{0};
std::atomic<uint32_t> g_boosted_workers{0};
std::atomic<uint32_t> g_logical_cores{8};
std::atomic<bool> g_running{true};
PhaseStats g_stats[MAX_PHASES];

bool g_mip_limits_captured = false;
uint32_t g_orig_mip_limits[3] = {0, 0, 0};

HMODULE g_self = nullptr;
PVOID g_veh_handle = nullptr;
std::atomic<PVOID> g_tail_veh_handle{nullptr};
HANDLE g_crash_file = INVALID_HANDLE_VALUE;
char g_mod_dir[MAX_PATH] = {};
char g_ini_path[MAX_PATH] = {};
char g_log_path[MAX_PATH] = {};
char g_crash_path[MAX_PATH] = {};
LARGE_INTEGER g_qpc_freq = {};
CRITICAL_SECTION g_log_cs;

const char* guard_name(size_t idx) {
    static const char* const kNames[NUM_GUARDS] = {
        "pool_int3(+0x8F67E7)",
        "pool_neg1(+0x8F68F4)",
        "watchdog(+0x2215C35)",
        "leaf_13c(+0x51EA957)",
        "vtbl_job(+0x27EFBE)",
        "null20(+0x51363C4)",
        "null38/18(+0x5247A9B)",
        "audio_int3(+0x4DCBC9D)",
        "dbg_int3(+0x2279DAA)",
        "null_r15(+0x9C7089)",
        "null_store(+0x47B7DCB)",
        "vtbl_qry(+0x52501B0)",
        "null_50(+0x76290A)",
        "null_98a(+0x5290A1E)",
        "null_98b(+0x68DF2)",
        "pool_owner(+0x52EFDFE)"
    };
    return (idx < NUM_GUARDS) ? kNames[idx] : "unknown";
}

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
        case 67: return "gbuf_subpass_67";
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

// Zero-allocation hex formatter for direct WriteFile inside VEH on unhandled fatal exceptions
char* append_str(char* p, char* end, const char* s) {
    while (*s && p < end) *p++ = *s++;
    return p;
}

char* append_hex(char* p, char* end, uint64_t v) {
    static const char kHex[] = "0123456789abcdef";
    p = append_str(p, end, "0x");
    char tmp[16];
    int n = 0;
    do {
        tmp[n++] = kHex[v & 0xF];
        v >>= 4;
    } while (v && n < 16);
    while (n > 0 && p < end) *p++ = tmp[--n];
    return p;
}

void write_fatal_breadcrumb(PEXCEPTION_POINTERS ep, uintptr_t base) {
    HANDLE hf = g_crash_file;
    if (hf == INVALID_HANDLE_VALUE || !ep || !ep->ExceptionRecord || !ep->ContextRecord) return;
    const auto* er = ep->ExceptionRecord;
    const auto* ctx = ep->ContextRecord;
    const uintptr_t rip = static_cast<uintptr_t>(ctx->Rip);
    char buf[512];
    char* p = buf;
    char* end = buf + sizeof(buf) - 2;
    p = append_str(p, end, "FATAL code=");
    p = append_hex(p, end, er->ExceptionCode);
    p = append_str(p, end, " rip=");
    p = append_hex(p, end, rip);
    if (base != 0 && rip >= base && rip < base + 0x10000000ULL) {
        p = append_str(p, end, " game+");
        p = append_hex(p, end, rip - base);
    }
    if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
        p = append_str(p, end, er->ExceptionInformation[0] ? " write=" : " read=");
        p = append_hex(p, end, static_cast<uint64_t>(er->ExceptionInformation[1]));
    }
    p = append_str(p, end, " rax="); p = append_hex(p, end, ctx->Rax);
    p = append_str(p, end, " rcx="); p = append_hex(p, end, ctx->Rcx);
    p = append_str(p, end, " rdx="); p = append_hex(p, end, ctx->Rdx);
    p = append_str(p, end, " rsi="); p = append_hex(p, end, ctx->Rsi);
    p = append_str(p, end, " rdi="); p = append_hex(p, end, ctx->Rdi);
    p = append_str(p, end, " rsp="); p = append_hex(p, end, ctx->Rsp);
    *p++ = '\n';
    DWORD written = 0;
    WriteFile(hf, buf, static_cast<DWORD>(p - buf), &written, nullptr);
    FlushFileBuffers(hf);
}

void write_auto_recovered_breadcrumb(PEXCEPTION_POINTERS ep, uintptr_t base, uintptr_t orig_rip, uintptr_t new_rip, const char* tag, int frames) {
    if (g_auto_logged.fetch_add(1, std::memory_order_relaxed) >= 128) return;
    HANDLE hf = g_crash_file;
    if (hf == INVALID_HANDLE_VALUE || !ep || !ep->ExceptionRecord) return;
    const auto* er = ep->ExceptionRecord;
    char buf[512];
    char* p = buf;
    char* end = buf + sizeof(buf) - 2;
    p = append_str(p, end, "AUTO_RECOVERED[");
    p = append_str(p, end, tag);
    p = append_str(p, end, "] code=");
    p = append_hex(p, end, er->ExceptionCode);
    p = append_str(p, end, " game+");
    p = append_hex(p, end, (orig_rip >= base) ? (orig_rip - base) : orig_rip);
    if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
        const ULONG_PTR op = er->ExceptionInformation[0];
        p = append_str(p, end, op == 8 ? " exec=" : (op ? " write=" : " read="));
        p = append_hex(p, end, static_cast<uint64_t>(er->ExceptionInformation[1]));
    }
    p = append_str(p, end, " -> game+");
    p = append_hex(p, end, (new_rip >= base) ? (new_rip - base) : new_rip);
    p = append_str(p, end, " frames=");
    p = append_hex(p, end, static_cast<uint64_t>(frames));
    *p++ = '\n';
    DWORD written = 0;
    WriteFile(hf, buf, static_cast<DWORD>(p - buf), &written, nullptr);
}

void write_default_ini_if_missing() {
    DWORD attr = GetFileAttributesA(g_ini_path);
    if (attr != INVALID_FILE_ATTRIBUTES) return;
    FILE* f = std::fopen(g_ini_path, "w");
    if (!f) return;
    std::fprintf(f,
        "; VOptimize.ini — GTA VI Crash-Shield, Low-Latency, Audio & VRAM Mod (v2.2.0)\n"
        "; Changes hot-reload automatically every ~2 seconds (launch flags apply on startup).\n"
        "\n"
        "[general]\n"
        "enabled=1\n"
        "disable_rt=0            ; 0 = keep RT on (fixes blinding indoor bloom/exposure), 1 = force LARP_RT=off\n"
        "rt_opt=1                ; Enables LARP_RT_SCOPED_BARRIERS=1 + RT transient/slab pooling for faster RT=on\n"
        "audio_opt=1             ; Audio stability: stock 60ms XMA lead / 50ms hold, MMCSS on 12+T CPUs\n"
        "subrender_workers=0     ; 0 = auto-scale leaving CPU headroom (8 on 12+T, 6 on 8T, 5 on <=7T), or explicit 5..8\n"
        "low_latency=1           ; PRESENT_MAX_INFLIGHT=2, REFLEX=boost, CPU_SLEEP=never, FEED_UNLOCKED=0 (keeps Wine allocator retirement ON)\n"
        "anti_stutter=1          ; LAZY_PIPELINES=1, PW=2/4, NV_COMPILER_PRIO=-2, DEFER_LISTS=0, SEND_AS_PREPARED=0, COMPACT=worker\n"
        "vram_tiled_opt=1        ; Saves ~800 MB VRAM via ALIAS_TILED=1, TILES_AFTER_COPIES=1, HAIR_TILED=1, POOL_PACK=1, TEXHEAP_KEEP=1\n"
        "card_budget_mb=0        ; 0 = VODKA default (set 3800 on 6 GB GPUs for physical VRAM headroom w/ FSR FG + RT)\n"
        "pool_cap_mb=0           ; 0 = native 3977 MB host pool (recommended — capping below ~3200 triggers multi-million pager refusal storms)\n"
        "crash_guards=1          ; Root non-paged pool + unmap race seal + 16 exact byte-verified VEH crash guards\n"
        "universal_crash_shield=1 ; Layer-2 .pdata + RtlVirtualUnwind universal fallback for any unseen game crash\n"
        "streaming_job_boost=1   ; Doubles mip streaming caps on >=8 GB GPUs (auto-disabled when card_budget_mb <= 5120)\n"
        "thread_boost=1          ; High-res timer + EcoQoS off + render-worker scheduling (reserves core N-1 on <=10T)\n"
        "lock_backoff=1          ; Yields contended recursive-lock spin loops (+0xA7C3EE) instead of burning CPU\n"
        "profile_log=0           ; Set to 1 to log per-phase ms/frame telemetry to VOptimize.log\n"
    );
    std::fclose(f);
}

void load_ini() {
    g_enabled.store(GetPrivateProfileIntA("general", "enabled", 1, g_ini_path) != 0, std::memory_order_relaxed);
    g_crash_guards.store(GetPrivateProfileIntA("general", "crash_guards", 1, g_ini_path) != 0, std::memory_order_relaxed);
    g_universal_shield.store(GetPrivateProfileIntA("general", "universal_crash_shield", 1, g_ini_path) != 0, std::memory_order_relaxed);
    g_streaming_boost.store(GetPrivateProfileIntA("general", "streaming_job_boost", 1, g_ini_path) != 0, std::memory_order_relaxed);
    g_thread_boost.store(GetPrivateProfileIntA("general", "thread_boost", 1, g_ini_path) != 0, std::memory_order_relaxed);
    g_lock_backoff.store(GetPrivateProfileIntA("general", "lock_backoff", 1, g_ini_path) != 0, std::memory_order_relaxed);
    g_profile_log.store(GetPrivateProfileIntA("general", "profile_log", 0, g_ini_path) != 0, std::memory_order_relaxed);
}

void enable_high_res_timer_and_priority() {
    if (!g_thread_boost.load(std::memory_order_relaxed)) return;
    HANDLE proc = GetCurrentProcess();
    const uint32_t cores = g_logical_cores.load(std::memory_order_relaxed);
    if (cores >= 12) {
        if (SetPriorityClass(proc, HIGH_PRIORITY_CLASS)) {
            log_msg("SCHED: Process priority class elevated to HIGH_PRIORITY_CLASS (cores=%u)", cores);
        }
    } else {
        log_msg("SCHED: Keeping NORMAL_PRIORITY_CLASS on %u-core CPU (prevents audio/PipeWire starvation)", cores);
    }
    SetProcessPriorityBoost(proc, FALSE);
    PROCESS_POWER_THROTTLING_STATE pts{};
    pts.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    pts.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    pts.StateMask = 0;
    if (SetProcessInformation(proc, ProcessPowerThrottling, &pts, sizeof(pts))) {
        log_msg("SCHED: Disabled OS execution-speed power throttling (EcoQoS off)");
    }
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    if (ntdll) {
        auto fn = reinterpret_cast<NtSetTimerResolutionFn>(GetProcAddress(ntdll, "NtSetTimerResolution"));
        if (fn) {
            ULONG cur = 0;
            if (fn(5000, TRUE, &cur) == 0) {
                log_msg("SCHED: High-resolution timer set to %.2f ms (requested 0.50 ms)", static_cast<double>(cur) / 10000.0);
            }
        }
    }
}

uint64_t __fastcall hook_paged_avail_check() {
    if (tl_force_non_paged_pool) return 0;
    return g_orig_paged_avail();
}

void* __fastcall hook_pool_init_0x9660(void* self, uint32_t count, uint32_t elem_size) {
    uint32_t new_count = count;
    const bool force_non_paged = g_crash_guards.load(std::memory_order_relaxed) &&
                                 elem_size == 0x9660 && count > 0 && count <= 64;
    if (force_non_paged) {
        new_count = count * 2;
        tl_force_non_paged_pool = true;
    }

    void* res = g_orig_pool_init(self, new_count, elem_size);

    if (force_non_paged) {
        tl_force_non_paged_pool = false;
        void* paged_meta = self ? *reinterpret_cast<void* const*>(reinterpret_cast<uintptr_t>(self) + 0x18) : nullptr;
        log_msg("ROOT FIX A: Expanded pool 0x1499aad38 %u -> %u slots (elem=0x%X, paged=%d)",
                count, new_count, elem_size, paged_meta ? 1 : 0);
    }
    return res;
}

// Root Fix B: Seal cross-thread physical-page unmap-after-reuse race across all 596 paged pools.
// Called at +0x2216B00 inside +0x2216A60 while recursive lock 0x71B63B8 is held.
// When recursion depth == 1 (pool destructors +0x21B9400/+0x2A52380/+0x591F06B), +0x2216A60 is about to unlock
// 0x71B63B8 while the page's physical frame is already on [0x71B6408] and its VA is still queued in 0x71BFF00[].
// Flushing +0xB18DC0 immediately before unlock eliminates reuse-before-unmap while preserving full 512-page
// scatter batching during end-of-frame +0xB18CE0 flushes (depth == 2).
void __fastcall hook_unmap_page_queue(void* va) {
    g_orig_queue_unmap(va);
    if (g_crash_guards.load(std::memory_order_relaxed) && g_orig_flush_unmap) {
        const uintptr_t base = g_game_base.load(std::memory_order_relaxed);
        if (base != 0) {
            const uint32_t depth = *reinterpret_cast<const volatile uint32_t*>(base + RVA_UNMAP_LOCK_DEPTH);
            if (depth == 1) {
                g_orig_flush_unmap();
                g_unmap_flushes.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
}

// Contended recursive-lock backoff wrapper for +0xA7C3EE -> +0x6180
uint8_t __fastcall hook_lock_wait_backoff(uintptr_t sem, uint32_t count, uint64_t* snap) {
    thread_local uintptr_t tl_last_sem = 0;
    thread_local uint64_t tl_last_val = 0;
    thread_local uint32_t tl_spins = 0;

    uint64_t before = snap ? *snap : 0;
    uint8_t ok = g_orig_lock_wait(sem, count, snap);
    if (ok) {
        tl_spins = 0;
        return ok;
    }
    if (!g_lock_backoff.load(std::memory_order_relaxed)) return 0;

    uint64_t after = snap ? *snap : 0;
    if (sem == tl_last_sem && before == after && after == tl_last_val) {
        tl_spins++;
        if (tl_spins >= 64) {
            g_lock_yields.fetch_add(1, std::memory_order_relaxed);
            if (tl_spins < 256) {
                SwitchToThread();
            } else {
                Sleep(1);
                tl_spins = 128;
            }
        }
    } else {
        tl_last_sem = sem;
        tl_last_val = after;
        tl_spins = 0;
    }
    return 0;
}

// Binary search directly on game_scarlett_master.exe's PE .pdata table (299,257 entries, strictly sorted).
const RUNTIME_FUNCTION* find_runtime_function(uint32_t rva) {
    const RUNTIME_FUNCTION* tbl = g_pdata.load(std::memory_order_acquire);
    const uint32_t n = g_pdata_count.load(std::memory_order_relaxed);
    if (!tbl || n == 0) return nullptr;
    uint32_t lo = 0, hi = n;
    while (lo < hi) {
        uint32_t mid = lo + ((hi - lo) >> 1);
        if (tbl[mid].BeginAddress <= rva) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo == 0) return nullptr;
    const RUNTIME_FUNCTION* rf = &tbl[lo - 1];
    return (rva >= rf->BeginAddress && rva < rf->EndAddress) ? rf : nullptr;
}

bool unwind_one_frame(uintptr_t base, uintptr_t code_start, uintptr_t code_end, CONTEXT* ctx) {
    if (!ctx || !g_rtl_virtual_unwind) return false;
    const uintptr_t rip = static_cast<uintptr_t>(ctx->Rip);
    if (rip < code_start || rip >= code_end) return false;
    const uint32_t rva = static_cast<uint32_t>(rip - base);
    const RUNTIME_FUNCTION* rf = find_runtime_function(rva);
    if (rf) {
        CONTEXT tmp = *ctx;
        PVOID handler_data = nullptr;
        DWORD64 establisher_frame = 0;
        g_rtl_virtual_unwind(
            UNW_FLAG_NHANDLER,
            static_cast<DWORD64>(base),
            tmp.Rip,
            const_cast<PRUNTIME_FUNCTION>(rf),
            &tmp,
            &handler_data,
            &establisher_frame,
            nullptr);
        const uintptr_t new_rip = static_cast<uintptr_t>(tmp.Rip);
        if (new_rip < code_start || new_rip >= code_end) return false;
        if (new_rip == rip) return false;
        if (tmp.Rsp < ctx->Rsp + 8 || (tmp.Rsp - ctx->Rsp) > 0x100000ULL || (tmp.Rsp & 7) != 0) return false;
        *ctx = tmp;
        ctx->Rax = 0;
        std::memset(&ctx->Xmm0, 0, sizeof(ctx->Xmm0));
        return true;
    }
    // Win64 leaf function (absent from .pdata => RSP unmodified, return address at [Rsp]).
    if (ctx->Rsp < 0x10000ULL || (ctx->Rsp & 7) != 0) return false;
    const uintptr_t ret_addr = *reinterpret_cast<const uintptr_t*>(static_cast<uintptr_t>(ctx->Rsp));
    if (ret_addr < code_start || ret_addr >= code_end || ret_addr == rip) return false;
    ctx->Rip = static_cast<DWORD64>(ret_addr);
    ctx->Rsp += 8;
    ctx->Rax = 0;
    std::memset(&ctx->Xmm0, 0, sizeof(ctx->Xmm0));
    return true;
}

ThreadShieldState* get_thread_shield_state(uint32_t tid) {
    for (size_t i = 0; i < LOOP_TRACKER_SLOTS; ++i) {
        uint32_t cur = g_shield_threads[i].tid.load(std::memory_order_relaxed);
        if (cur == tid) return &g_shield_threads[i];
    }
    for (size_t i = 0; i < LOOP_TRACKER_SLOTS; ++i) {
        uint32_t expected = 0;
        if (g_shield_threads[i].tid.compare_exchange_strong(expected, tid, std::memory_order_acq_rel)) {
            return &g_shield_threads[i];
        }
    }
    return &g_shield_threads[tid % LOOP_TRACKER_SLOTS];
}

// Universal Layer-2 recovery for unseen game faults.
// allow_any_nonstack_av=false (Layer 1 First=1 VEH): only NULL/neg-offset/non-canonical AV, NULL exec, int3, ud2, div0.
// allow_any_nonstack_av=true  (Layer 2 First=0 Tail VEH, after VODKA wcdemand): also recovers wild/dangling non-stack AVs.
bool try_universal_recover(PEXCEPTION_POINTERS ep, uintptr_t base, bool allow_any_nonstack_av) {
    if (!g_l2_ready.load(std::memory_order_acquire)) return false;
    if (!g_crash_guards.load(std::memory_order_relaxed) || !g_universal_shield.load(std::memory_order_relaxed)) return false;

    const uintptr_t code_start = g_code_start.load(std::memory_order_relaxed);
    const uintptr_t code_end   = g_code_end.load(std::memory_order_relaxed);
    if (code_start == 0 || code_end <= code_start) return false;

    const auto* er = ep->ExceptionRecord;
    auto* ctx = ep->ContextRecord;
    const DWORD code = er->ExceptionCode;
    const uintptr_t orig_rip = static_cast<uintptr_t>(ctx->Rip);

    // Check per-thread loop & storm breaker first (zero allocations)
    const uint32_t tid = GetCurrentThreadId();
    ThreadShieldState* st = get_thread_shield_state(tid);
    const uint64_t now_ms = GetTickCount64();
    if (now_ms - st->window_ms > 1000) {
        st->window_ms = now_ms;
        st->window_hits = 0;
    }
    if (st->window_hits >= 256) {
        return false; // Circuit breaker: prevent infinite recovery storm / freeze
    }

    int target_frames = 1;
    if (st->last_rip == orig_rip && (now_ms - st->last_rip_ms) < 250) {
        if (st->same_rip_hits >= 16) target_frames = 3;
        else if (st->same_rip_hits >= 3) target_frames = 2;
    }

    auto record_hit = [&](uintptr_t new_rip, const char* tag, int frames) {
        if (st->last_rip == orig_rip && (now_ms - st->last_rip_ms) < 250) {
            st->same_rip_hits++;
        } else {
            st->last_rip = orig_rip;
            st->same_rip_hits = 1;
        }
        st->last_rip_ms = now_ms;
        st->window_hits++;
        g_auto_recovered.fetch_add(1, std::memory_order_relaxed);
        g_auto_last_rva.store((orig_rip >= base) ? (orig_rip - base) : orig_rip, std::memory_order_relaxed);
        g_auto_last_caller.store((new_rip >= base) ? (new_rip - base) : new_rip, std::memory_order_relaxed);
        write_auto_recovered_breadcrumb(ep, base, orig_rip, new_rip, tag, frames);
    };

    // Case 0: NULL / low function-pointer call (e.g. call rax when rax == 0 -> DEP/NX exec AV at rip < 0x10000)
    if (code == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2 &&
        er->ExceptionInformation[0] == 8 && orig_rip < 0x10000ULL) {
        if (ctx->Rsp >= 0x10000ULL && (ctx->Rsp & 7) == 0) {
            const uintptr_t ret_addr = *reinterpret_cast<const uintptr_t*>(static_cast<uintptr_t>(ctx->Rsp));
            if (ret_addr >= code_start && ret_addr < code_end) {
                ctx->Rip = static_cast<DWORD64>(ret_addr);
                ctx->Rsp += 8;
                ctx->Rax = 0;
                std::memset(&ctx->Xmm0, 0, sizeof(ctx->Xmm0));
                record_hit(ret_addr, "null_call", 1);
                return true;
            }
        }
        return false;
    }

    // All remaining cases strictly require RIP inside game_scarlett_master.exe .text
    if (orig_rip < code_start || orig_rip >= code_end) return false;

    const char* tag = nullptr;
    bool allow_int3_step = false;

    if (code == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
        const uint64_t fault_addr = static_cast<uint64_t>(er->ExceptionInformation[1]);
        const bool is_null_like = (fault_addr < 0x100000ULL) || (fault_addr >= 0xFFFFFFFFFF000000ULL);
        if (is_null_like) {
            tag = "null_av";
        } else if (allow_any_nonstack_av) {
            // Never interfere with thread stack guard growth (TEB gs:0x08 StackBase, gs:0x10 StackLimit)
            const uint64_t stack_base  = __readgsqword(0x08);
            const uint64_t stack_limit = __readgsqword(0x10);
            const uint64_t stack_low   = (stack_limit > 0x20000ULL) ? (stack_limit - 0x20000ULL) : 0;
            if (fault_addr >= stack_low && fault_addr <= stack_base) {
                return false;
            }
            tag = "tail_av";
        } else {
            return false;
        }
    } else if (code == EXCEPTION_BREAKPOINT) {
        if (*reinterpret_cast<const uint8_t*>(orig_rip) != 0xCC) return false;
        tag = "int3";
        allow_int3_step = (target_frames == 1);
    } else if (code == EXCEPTION_INT_DIVIDE_BY_ZERO) {
        tag = "div0";
    } else if (code == EXCEPTION_ILLEGAL_INSTRUCTION) {
        // Only recover explicit ud2 (0x0F 0x0B) assert traps; never touch AMD instructions emulated by VODKA.
        if (orig_rip + 1 >= code_end) return false;
        const auto* b = reinterpret_cast<const uint8_t*>(orig_rip);
        if (b[0] != 0x0F || b[1] != 0x0B) return false;
        tag = "ud2";
    } else {
        return false;
    }

    // Inline retail assert int3 (next byte inside same function and not 0xCC padding): step 1 byte cleanly.
    if (allow_int3_step && orig_rip + 1 < code_end) {
        const uint8_t next_byte = *reinterpret_cast<const uint8_t*>(orig_rip + 1);
        const RUNTIME_FUNCTION* rf = find_runtime_function(static_cast<uint32_t>(orig_rip - base));
        if (next_byte != 0xCC && (!rf || (orig_rip + 1 - base) < rf->EndAddress)) {
            ctx->Rip = static_cast<DWORD64>(orig_rip + 1);
            record_hit(orig_rip + 1, "int3_step", 0);
            return true;
        }
    }

    // Cleanly unwind 1..target_frames via PE .pdata + RtlVirtualUnwind
    CONTEXT work = *ctx;
    int unwound = 0;
    for (int f = 0; f < target_frames; ++f) {
        if (!unwind_one_frame(base, code_start, code_end, &work)) break;
        unwound++;
    }
    if (unwound == 0) return false;

    *ctx = work;
    record_hit(static_cast<uintptr_t>(work.Rip), tag, unwound);
    return true;
}

LONG CALLBACK voptimize_veh(PEXCEPTION_POINTERS ep) {
    if (!ep || !ep->ExceptionRecord || !ep->ContextRecord) return EXCEPTION_CONTINUE_SEARCH;
    const uintptr_t base = g_game_base.load(std::memory_order_acquire);
    if (base == 0) return EXCEPTION_CONTINUE_SEARCH;

    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    auto* ctx = ep->ContextRecord;
    const uintptr_t rip = static_cast<uintptr_t>(ctx->Rip);

    if (g_crash_guards.load(std::memory_order_relaxed)) {
        // Guard 1: Pool overflow int3 (+0x8F67E7)
        if (code == EXCEPTION_BREAKPOINT && g_guard_ok[0].load(std::memory_order_relaxed) &&
            rip == base + RVA_G01_POOL_INT3) {
            ctx->Rip = static_cast<DWORD64>(base + RVA_G01_POOL_EPILOGUE);
            g_guard_hits[0].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        // Guard 2: Pool -1 uninitialized index deref (+0x8F68F4 / +0x8F68F9)
        if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_ok[1].load(std::memory_order_relaxed) &&
            (rip == base + RVA_G02_POOL_NEG1_A || rip == base + RVA_G02_POOL_NEG1_B)) {
            ctx->Rip = static_cast<DWORD64>(base + RVA_G02_POOL_NEG1_EPIL);
            g_guard_hits[1].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        // Guard 3: 30-second Watchdog intentional null-write kill (+0x2215C35)
        if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_ok[2].load(std::memory_order_relaxed) &&
            rip == base + RVA_G03_WATCHDOG) {
            ctx->Rbx = 0x1E;
            ctx->Rip = static_cast<DWORD64>(base + RVA_G03_WATCHDOG_RESUME);
            g_guard_hits[2].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        // Guard 4: Null base ptr leaf float (+0x51EA957 when rdx==0x13C|0x150)
        if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_ok[3].load(std::memory_order_relaxed) &&
            rip == base + RVA_G04_LEAF_13C && (ctx->Rdx == 0x13C || ctx->Rdx == 0x150)) {
            ctx->Xmm0 = ctx->Xmm1;
            ctx->Rip = static_cast<DWORD64>(base + RVA_G04_LEAF_RESUME);
            g_guard_hits[3].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        // Guard 5: Null vtable job dispatch (+0x27EFBE when rax==0)
        if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_ok[4].load(std::memory_order_relaxed) &&
            rip == base + RVA_G05_VTBL_JOB && ctx->Rax == 0) {
            ctx->Rip = static_cast<DWORD64>(base + RVA_G05_VTBL_JOB_NEXT);
            g_guard_hits[4].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        // Guard 6: Null ptr hash lookup (+0x51363C4 when rax==0 -> true epilogue +0x51366C5)
        if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_ok[5].load(std::memory_order_relaxed) &&
            rip == base + RVA_G06_NULL20 && ctx->Rax == 0) {
            ctx->Rip = static_cast<DWORD64>(base + RVA_G06_NULL20_EPIL);
            g_guard_hits[5].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        // Guard 7: Null ptr object loop (+0x5247A9B / +0x5247A5D)
        if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_ok[6].load(std::memory_order_relaxed) &&
            ((rip == base + RVA_G07_NULL38 && ctx->Rax == 0) ||
             (rip == base + RVA_G07_NULL18 && ctx->Rdx == 0))) {
            ctx->Rip = static_cast<DWORD64>(base + RVA_G07_NULL38_NEXT);
            g_guard_hits[6].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        // Guard 8: Audio ring-buffer assert (+0x4DCBC9D)
        if (code == EXCEPTION_BREAKPOINT && g_guard_ok[7].load(std::memory_order_relaxed) &&
            rip == base + RVA_G08_AUDIO_INT3) {
            ctx->Rip = static_cast<DWORD64>(base + RVA_G08_AUDIO_RESUME);
            g_guard_hits[7].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        // Guard 9: Debug assert int3 (+0x2279DAA)
        if (code == EXCEPTION_BREAKPOINT && g_guard_ok[8].load(std::memory_order_relaxed) &&
            rip == base + RVA_G09_DBG_INT3) {
            ctx->Rip = static_cast<DWORD64>(base + RVA_G09_DBG_RESUME);
            g_guard_hits[8].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        // Guard 10: Null r15 deref (+0x9C7089 when r15==0)
        if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_ok[9].load(std::memory_order_relaxed) &&
            rip == base + RVA_G10_NULL_R15 && ctx->R15 == 0) {
            ctx->Rip = static_cast<DWORD64>(base + RVA_G10_NULL_R15_EPIL);
            g_guard_hits[9].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        // Guard 11: Null r10 vector store (+0x47B7DCB when r10==0)
        if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_ok[10].load(std::memory_order_relaxed) &&
            rip == base + RVA_G11_NULL_STORE && ctx->R10 == 0) {
            ctx->Rip = static_cast<DWORD64>(base + RVA_G11_NULL_STORE_NEXT);
            g_guard_hits[10].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        // Guard 12: Null vtable query (+0x52501B0 when rax==0)
        if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_ok[11].load(std::memory_order_relaxed) &&
            rip == base + RVA_G12_VTBL_QRY && ctx->Rax == 0) {
            ctx->Rax = 0;
            ctx->Rip = static_cast<DWORD64>(base + RVA_G12_VTBL_QRY_FALSE);
            g_guard_hits[11].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        // Guard 13: Null rax loop deref (+0x76290A when rax==0)
        if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_ok[12].load(std::memory_order_relaxed) &&
            rip == base + RVA_G13_NULL_50 && ctx->Rax == 0) {
            ctx->Rip = static_cast<DWORD64>(base + RVA_G13_NULL_50_NEXT);
            g_guard_hits[12].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        // Guard 14: Null rax struct deref (+0x5290A1E when rax==0)
        if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_ok[13].load(std::memory_order_relaxed) &&
            rip == base + RVA_G14_NULL_98A && ctx->Rax == 0) {
            ctx->Rcx = 0;
            ctx->Rip = static_cast<DWORD64>(base + RVA_G14_NULL_98A_ZERO);
            g_guard_hits[13].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        // Guard 15: Null rcx flag read (+0x68DF2 when rcx==0)
        if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_ok[14].load(std::memory_order_relaxed) &&
            rip == base + RVA_G15_NULL_98B && ctx->Rcx == 0) {
            ctx->R8 = 0;
            ctx->Rip = static_cast<DWORD64>(base + RVA_G15_NULL_98B_NEXT);
            g_guard_hits[14].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        // Guard 16: Zeroed pool slot owner deref (+0x52EFDFE when r14==0)
        if (code == EXCEPTION_ACCESS_VIOLATION && g_guard_ok[15].load(std::memory_order_relaxed) &&
            rip == base + RVA_G16_POOL_OWNER && ctx->R14 == 0) {
            if (ctx->Rsi >= 0x10000ULL) {
                // Zero [rsi+0xc] so caller +0x8F6946 skips spawning 8 worker jobs on dead slot;
                // ensure refcount [rsi+0x964c] >= 1 so +0x8F6703 decrements cleanly to 0 and frees slot.
                *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(ctx->Rsi) + 0xC) = 0;
                auto* ref = reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(ctx->Rsi) + 0x964C);
                if (*ref == 0) *ref = 1;
            }
            ctx->Rip = static_cast<DWORD64>(base + RVA_G16_POOL_OWNER_EPIL);
            g_guard_hits[15].fetch_add(1, std::memory_order_relaxed);
            return EXCEPTION_CONTINUE_EXECUTION;
        }

        // Layer 2 (safe early pass): recover unseen NULL/neg-offset AVs, NULL calls, int3, ud2, div0
        // immediately without interfering with VODKA's wcdemand demand-paging VEH.
        if (try_universal_recover(ep, base, false)) {
            return EXCEPTION_CONTINUE_EXECUTION;
        }
    }

    // If tail VEH is not yet armed, record fatal breadcrumb right here (excluding wcdemand non-NULL AV probes).
    if (!g_tail_veh_handle.load(std::memory_order_acquire)) {
        if (code == EXCEPTION_BREAKPOINT || code == EXCEPTION_INT_DIVIDE_BY_ZERO ||
            code == EXCEPTION_STACK_OVERFLOW || code == 0xC0000374u || code == 0xC0000409u) {
            write_fatal_breadcrumb(ep, base);
        } else if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2) {
            const uint64_t fa = static_cast<uint64_t>(ep->ExceptionRecord->ExceptionInformation[1]);
            const uintptr_t img_end = g_image_end.load(std::memory_order_relaxed);
            if ((fa < 0x100000ULL || fa >= 0xFFFFFFFFFF000000ULL) &&
                rip >= base && rip < (img_end ? img_end : base + 0x10000000ULL)) {
                write_fatal_breadcrumb(ep, base);
            }
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

// Last-chance tail VEH (registered with First=0 AFTER frame >= 10, strictly behind VODKA's wcdemand & AMD VEHs).
// Only sees faults that VODKA's own VEHs declined to handle — i.e., genuine imminent crashes!
LONG CALLBACK voptimize_last_chance_veh(PEXCEPTION_POINTERS ep) {
    if (!ep || !ep->ExceptionRecord || !ep->ContextRecord) return EXCEPTION_CONTINUE_SEARCH;
    const uintptr_t base = g_game_base.load(std::memory_order_acquire);
    if (base == 0) return EXCEPTION_CONTINUE_SEARCH;

    if (try_universal_recover(ep, base, true)) {
        return EXCEPTION_CONTINUE_EXECUTION;
    }

    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    const uintptr_t rip = static_cast<uintptr_t>(ep->ContextRecord->Rip);
    if (code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_BREAKPOINT ||
        code == EXCEPTION_INT_DIVIDE_BY_ZERO || code == EXCEPTION_STACK_OVERFLOW ||
        code == 0xC0000374u || code == 0xC0000409u) {
        const uintptr_t img_end = g_image_end.load(std::memory_order_relaxed);
        if (code != EXCEPTION_ACCESS_VIOLATION || (rip >= base && rip < (img_end ? img_end : base + 0x10000000ULL))) {
            write_fatal_breadcrumb(ep, base);
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void __fastcall hook_render_phase_invoke(PhaseRecord* phase) {
    if (!phase || !phase->fn) return;

    thread_local bool tl_promoted = false;
    if (!tl_promoted && g_thread_boost.load(std::memory_order_relaxed) &&
        g_frame_num.load(std::memory_order_relaxed) >= 120) {
        tl_promoted = true;
        HANDLE th = GetCurrentThread();
        const uint32_t cores = g_logical_cores.load(std::memory_order_relaxed);
        if (cores <= 10 && cores >= 4) {
            DWORD_PTR render_mask = (static_cast<DWORD_PTR>(1) << (cores - 1)) - 1;
            SetThreadAffinityMask(th, render_mask);
            SetThreadPriority(th, THREAD_PRIORITY_BELOW_NORMAL);
        } else if (GetThreadPriority(th) < THREAD_PRIORITY_ABOVE_NORMAL) {
            SetThreadPriority(th, THREAD_PRIORITY_ABOVE_NORMAL);
        }
        g_boosted_workers.fetch_add(1, std::memory_order_relaxed);
    }

    const uint32_t id = phase->id;
    if (id == 62) {
        g_frame_num.fetch_add(1, std::memory_order_relaxed);
    }

    const bool is_critical = (id == 1 || id == 11) &&
                             g_thread_boost.load(std::memory_order_relaxed) &&
                             (g_logical_cores.load(std::memory_order_relaxed) >= 12);
    HANDLE cur_th = nullptr;
    if (is_critical) {
        cur_th = GetCurrentThread();
        SetThreadPriority(cur_th, THREAD_PRIORITY_HIGHEST);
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

    if (is_critical && cur_th) {
        SetThreadPriority(cur_th, THREAD_PRIORITY_ABOVE_NORMAL);
    }
}

bool safe_read(uintptr_t addr, void* out, size_t n) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(addr), out, n, &got) && got == n;
}

template <size_t N>
bool match_sig(uintptr_t addr, const uint8_t (&expected)[N]) {
    uint8_t buf[N] = {};
    return safe_read(addr, buf, N) && std::memcmp(buf, expected, N) == 0;
}

bool is_writable_data(uintptr_t addr) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    DWORD p = mbi.Protect & 0xFF;
    return (p == PAGE_READWRITE || p == PAGE_WRITECOPY || p == PAGE_EXECUTE_READWRITE);
}

void update_streaming_job_limits(uintptr_t base) {
    if (g_tight_vram.load(std::memory_order_relaxed)) return; // Never surge mip intake on <=6 GB GPUs
    if (g_frame_num.load(std::memory_order_relaxed) < 120) return;
    const uintptr_t lim_addr = base + RVA_MIP_JOB_LIMITS;
    const uintptr_t stv_addr = base + RVA_MEM_STREAM_STARVED;
    if (!is_writable_data(lim_addr)) return;

    uint32_t* lim = reinterpret_cast<uint32_t*>(lim_addr);
    if (!g_mip_limits_captured) {
        uint32_t v0 = lim[0], v1 = lim[1], v2 = lim[2];
        if (v0 > 0 || v1 > 0 || v2 > 0) {
            g_orig_mip_limits[0] = v0;
            g_orig_mip_limits[1] = v1;
            g_orig_mip_limits[2] = v2;
            g_mip_limits_captured = true;
            log_msg("STREAM: Native mip job limits at +0x9C3E1C0 = [%u, %u, %u]", v0, v1, v2);
        }
        return;
    }

    uint8_t starved = 0;
    safe_read(stv_addr, &starved, 1);

    const bool boost = g_enabled.load(std::memory_order_relaxed) &&
                       g_streaming_boost.load(std::memory_order_relaxed) &&
                       (starved == 0);
    for (int i = 0; i < 3; ++i) {
        if (g_orig_mip_limits[i] > 0 && g_orig_mip_limits[i] <= 1024) {
            uint32_t target = boost ? std::min<uint32_t>(g_orig_mip_limits[i] * 2, 1024) : g_orig_mip_limits[i];
            if (lim[i] != target) lim[i] = target;
        }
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
                    if (size_of_image >= 0x6000000 && match_sig(base + RVA_RENDER_PHASE_INVOKE, SIG_RENDER_PHASE_INVOKE)) {
                        return base;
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

bool patch_rel32_call(uintptr_t site, const uint8_t expected[5], void* dst, const char* label) {
    uint8_t sig[5] = {};
    if (!safe_read(site, sig, 5) || std::memcmp(sig, expected, 5) != 0) {
        log_msg("WARN: %s signature mismatch at 0x%llX", label, (unsigned long long)site);
        return false;
    }
    void* tramp = alloc_near_trampoline(site, dst);
    if (!tramp) return false;
    int64_t rel = reinterpret_cast<intptr_t>(tramp) - static_cast<intptr_t>(site + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) return false;
    int32_t rel32 = static_cast<int32_t>(rel);
    uint8_t patch[5] = { 0xE8 };
    std::memcpy(patch + 1, &rel32, 4);
    DWORD old_prot = 0;
    if (!VirtualProtect(reinterpret_cast<LPVOID>(site), 5, PAGE_EXECUTE_READWRITE, &old_prot)) return false;
    std::memcpy(reinterpret_cast<void*>(site), patch, 5);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(site), 5);
    VirtualProtect(reinterpret_cast<LPVOID>(site), 5, old_prot, &old_prot);
    log_msg("SUCCESS: Installed %s at 0x%llX", label, (unsigned long long)site);
    return true;
}

void init_pdata_shield(uintptr_t base) {
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    if (ntdll) {
        g_rtl_virtual_unwind = reinterpret_cast<RtlVirtualUnwindFn>(GetProcAddress(ntdll, "RtlVirtualUnwind"));
    }
    if (!g_rtl_virtual_unwind) {
        HMODULE k32 = GetModuleHandleA("kernel32.dll");
        if (k32) g_rtl_virtual_unwind = reinterpret_cast<RtlVirtualUnwindFn>(GetProcAddress(k32, "RtlVirtualUnwind"));
    }

    uint8_t hdr[0x1000];
    if (!safe_read(base, hdr, sizeof(hdr))) {
        log_msg("WARN: Layer-2 shield could not read game PE header");
        return;
    }
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(hdr);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 ||
        static_cast<size_t>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > sizeof(hdr)) {
        log_msg("WARN: Layer-2 shield invalid PE header");
        return;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(hdr + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    const uint32_t size_of_image = nt->OptionalHeader.SizeOfImage;
    g_image_end.store(base + size_of_image, std::memory_order_relaxed);

    uintptr_t text_start = 0, text_end = 0;
    const size_t sec_off = static_cast<size_t>(dos->e_lfanew) + FIELD_OFFSET(IMAGE_NT_HEADERS64, OptionalHeader) + nt->FileHeader.SizeOfOptionalHeader;
    const uint16_t nsec = nt->FileHeader.NumberOfSections;
    if (sec_off + static_cast<size_t>(nsec) * sizeof(IMAGE_SECTION_HEADER) <= sizeof(hdr)) {
        const auto* secs = reinterpret_cast<const IMAGE_SECTION_HEADER*>(hdr + sec_off);
        for (uint16_t i = 0; i < nsec; ++i) {
            if (std::memcmp(secs[i].Name, ".text", 5) == 0) {
                text_start = base + secs[i].VirtualAddress;
                text_end   = text_start + secs[i].Misc.VirtualSize;
                break;
            }
        }
    }
    if (text_start == 0) {
        text_start = base + nt->OptionalHeader.BaseOfCode;
        text_end   = text_start + nt->OptionalHeader.SizeOfCode;
    }
    g_code_start.store(text_start, std::memory_order_relaxed);
    g_code_end.store(text_end, std::memory_order_relaxed);

    const auto& exc_dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    if (exc_dir.VirtualAddress == 0 || exc_dir.Size < sizeof(RUNTIME_FUNCTION) || !g_rtl_virtual_unwind) {
        log_msg("WARN: Layer-2 shield unavailable (pdata_va=0x%X pdata_sz=0x%X unwind=%p)",
                exc_dir.VirtualAddress, exc_dir.Size, reinterpret_cast<void*>(g_rtl_virtual_unwind));
        return;
    }

    const uint32_t count = exc_dir.Size / sizeof(RUNTIME_FUNCTION);
    const auto* tbl = reinterpret_cast<const RUNTIME_FUNCTION*>(base + exc_dir.VirtualAddress);
    // Verify first and last RUNTIME_FUNCTION entries are readable & ordered
    RUNTIME_FUNCTION first_rf{}, last_rf{};
    if (!safe_read(reinterpret_cast<uintptr_t>(&tbl[0]), &first_rf, sizeof(first_rf)) ||
        !safe_read(reinterpret_cast<uintptr_t>(&tbl[count - 1]), &last_rf, sizeof(last_rf)) ||
        first_rf.BeginAddress >= last_rf.BeginAddress) {
        log_msg("WARN: Layer-2 shield .pdata readability/order check failed");
        return;
    }

    g_pdata_count.store(count, std::memory_order_relaxed);
    g_pdata.store(tbl, std::memory_order_release);

    // Self-test binary search on 3 known non-leaf functions and 1 known leaf function
    const auto* rf1 = find_runtime_function(RVA_G16_POOL_OWNER);
    const auto* rf2 = find_runtime_function(RVA_G06_NULL20);
    const auto* rf3 = find_runtime_function(RVA_G02_POOL_NEG1_A);
    const auto* rf_leaf = find_runtime_function(RVA_G04_LEAF_13C);
    const bool pass = (rf1 && rf1->BeginAddress == 0x52EFDE0) &&
                      (rf2 && rf2->BeginAddress == 0x5136380) &&
                      (rf3 && rf3->BeginAddress == 0x08F68C0) &&
                      (rf_leaf == nullptr);
    g_l2_ready.store(pass, std::memory_order_release);
    log_msg("CRASH SHIELD L2: Universal .pdata + RtlVirtualUnwind shield %s (%u functions, .text +0x%llX..+0x%llX, self-test=%s)",
            pass ? "ARMED" : "DISABLED",
            count,
            static_cast<unsigned long long>(text_start - base),
            static_cast<unsigned long long>(text_end - base),
            pass ? "PASS" : "FAIL");
}

void verify_crash_guards(uintptr_t base) {
    uint8_t cc = 0;
    const bool ok[NUM_GUARDS] = {
        safe_read(base + RVA_G01_POOL_INT3, &cc, 1) && cc == 0xCC && match_sig(base + RVA_G01_POOL_EPILOGUE, SIG_G01_POOL_EPILOGUE),
        match_sig(base + RVA_G02_POOL_NEG1_A, SIG_G02_POOL_NEG1) && match_sig(base + RVA_G02_POOL_NEG1_EPIL, SIG_G02_EPIL),
        match_sig(base + RVA_G03_WATCHDOG, SIG_G03_WATCHDOG),
        match_sig(base + RVA_G04_LEAF_13C, SIG_G04_LEAF_13C),
        match_sig(base + RVA_G05_VTBL_JOB, SIG_G05_VTBL_JOB),
        match_sig(base + RVA_G06_NULL20, SIG_G06_NULL20) && match_sig(base + RVA_G06_NULL20_EPIL, SIG_G06_NULL20_EPIL),
        match_sig(base + RVA_G07_NULL38, SIG_G07_NULL38) && match_sig(base + RVA_G07_NULL18, SIG_G07_NULL18),
        match_sig(base + RVA_G08_AUDIO_INT3, SIG_G08_AUDIO_INT3),
        match_sig(base + RVA_G09_DBG_INT3, SIG_G09_DBG_INT3),
        match_sig(base + RVA_G10_NULL_R15, SIG_G10_NULL_R15) && match_sig(base + RVA_G10_NULL_R15_EPIL, SIG_G10_EPIL),
        match_sig(base + RVA_G11_NULL_STORE, SIG_G11_NULL_STORE),
        match_sig(base + RVA_G12_VTBL_QRY, SIG_G12_VTBL_QRY),
        match_sig(base + RVA_G13_NULL_50, SIG_G13_NULL_50),
        match_sig(base + RVA_G14_NULL_98A, SIG_G14_NULL_98A),
        match_sig(base + RVA_G15_NULL_98B, SIG_G15_NULL_98B),
        match_sig(base + RVA_G16_POOL_OWNER, SIG_G16_POOL_OWNER) && match_sig(base + RVA_G16_POOL_OWNER_EPIL, SIG_G16_POOL_EPIL)
    };
    int verified = 0;
    for (size_t i = 0; i < NUM_GUARDS; ++i) {
        g_guard_ok[i].store(ok[i], std::memory_order_release);
        if (ok[i]) verified++;
        else log_msg("WARN: Crash guard #%zu %s signature mismatch", i + 1, guard_name(i));
    }
    log_msg("CRASH SHIELD L1: %d/%zu exact byte-verified crash & watchdog guards armed", verified, NUM_GUARDS);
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
    uint64_t total_rec = 0;
    for (size_t i = 0; i < NUM_GUARDS; ++i) total_rec += g_guard_hits[i].load(std::memory_order_relaxed);
    log_msg("=== PROFILE: frames=%llu workers_boosted=%u lock_yields=%llu guards_recovered=%llu ===",
            (unsigned long long)frames_in_window,
            g_boosted_workers.load(),
            (unsigned long long)g_lock_yields.load(),
            (unsigned long long)total_rec);
    for (size_t i = 0; i < std::min<size_t>(n, 12); ++i) {
        log_msg("  phase %3u (%-18s): %6.3f ms/f | max %6.2f ms | calls=%5llu",
                rows[i].id, phase_name(rows[i].id), rows[i].ms_pf, rows[i].max_ms, (unsigned long long)rows[i].calls);
    }
}

DWORD WINAPI worker_thread(LPVOID) {
    QueryPerformanceFrequency(&g_qpc_freq);
    write_default_ini_if_missing();
    load_ini();

    g_veh_handle = AddVectoredExceptionHandler(1, voptimize_veh);
    log_msg("VOptimize v2.2.0 initialized (guards=16x(%d)+L2(%d) stream_boost=%d tight_vram=%d thread_boost=%d lock_backoff=%d)",
            g_crash_guards.load() ? 1 : 0, g_universal_shield.load() ? 1 : 0,
            g_streaming_boost.load() ? 1 : 0, g_tight_vram.load() ? 1 : 0,
            g_thread_boost.load() ? 1 : 0, g_lock_backoff.load() ? 1 : 0);

    enable_high_res_timer_and_priority();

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
    init_pdata_shield(game_base);

    g_orig_paged_avail = reinterpret_cast<PagedAvailFn>(game_base + RVA_PAGED_AVAIL_TARGET);
    patch_rel32_call(game_base + RVA_PAGED_AVAIL_CALL, SIG_PAGED_AVAIL_CALL,
                     reinterpret_cast<void*>(&hook_paged_avail_check), "non-paged pool selector");

    g_orig_pool_init = reinterpret_cast<PoolInitFn>(game_base + RVA_POOL_INIT_TARGET);
    patch_rel32_call(game_base + RVA_POOL_INIT_CALL, SIG_POOL_INIT_CALL,
                     reinterpret_cast<void*>(&hook_pool_init_0x9660), "root-cause non-paged pool expander");

    if (match_sig(game_base + RVA_UNMAP_FLUSH_TARGET, SIG_UNMAP_FLUSH)) {
        g_orig_queue_unmap = reinterpret_cast<QueueUnmapFn>(game_base + RVA_UNMAP_QUEUE_TARGET);
        g_orig_flush_unmap = reinterpret_cast<FlushUnmapFn>(game_base + RVA_UNMAP_FLUSH_TARGET);
        patch_rel32_call(game_base + RVA_UNMAP_QUEUE_CALL, SIG_UNMAP_QUEUE_CALL,
                         reinterpret_cast<void*>(&hook_unmap_page_queue), "paged-pool unmap race seal");
    } else {
        log_msg("WARN: paged-pool unmap flush signature mismatch at +0x%llX", (unsigned long long)RVA_UNMAP_FLUSH_TARGET);
    }

    g_orig_lock_wait = reinterpret_cast<LockWaitFn>(game_base + RVA_LOCK_WAIT_TARGET);
    patch_rel32_call(game_base + RVA_LOCK_WAIT_CALL, SIG_LOCK_WAIT_CALL,
                     reinterpret_cast<void*>(&hook_lock_wait_backoff), "recursive lock spin-backoff");

    if (install_abs_jmp14(game_base + RVA_RENDER_PHASE_INVOKE, reinterpret_cast<void*>(&hook_render_phase_invoke))) {
        log_msg("SUCCESS: Hooked frame_render_phase_invoke (zero-syscall worker boost)");
    }

    uint64_t last_frames = 0;
    uint64_t last_hits[NUM_GUARDS] = {};
    uint64_t last_auto = 0;
    uint64_t last_flushes = 0;
    bool logged_workers = false;
    int tick = 0;
    while (g_running.load()) {
        Sleep(1000);
        tick++;
        update_streaming_job_limits(game_base);
        // Arm last-chance tail VEH (First=0) once in-world rendering has started (frame >= 10),
        // guaranteeing it sits strictly behind VODKA's wcdemand & AMD-emulation VEHs.
        if (!g_tail_veh_handle.load(std::memory_order_relaxed) && g_l2_ready.load(std::memory_order_relaxed) &&
            g_frame_num.load(std::memory_order_relaxed) >= 10) {
            PVOID h = AddVectoredExceptionHandler(0, voptimize_last_chance_veh);
            g_tail_veh_handle.store(h, std::memory_order_release);
            log_msg("CRASH SHIELD L2: Last-chance tail VEH armed (post-wcdemand, frame=%llu)",
                    (unsigned long long)g_frame_num.load(std::memory_order_relaxed));
        }
        if (!logged_workers && g_frame_num.load(std::memory_order_relaxed) >= 150) {
            logged_workers = true;
            const uint32_t cores = g_logical_cores.load(std::memory_order_relaxed);
            if (cores <= 10 && cores >= 4) {
                log_msg("SCHED: %u render-recording workers pinned to cores 0..%u (BELOW_NORMAL, in-world), reserving core %u for audio",
                        g_boosted_workers.load(), cores - 2, cores - 1);
            } else {
                log_msg("SCHED: %u render-recording worker threads promoted to ABOVE_NORMAL", g_boosted_workers.load());
            }
        }
        if (tick % 2 == 0) load_ini();
        for (size_t i = 0; i < NUM_GUARDS; ++i) {
            uint64_t cur = g_guard_hits[i].load(std::memory_order_relaxed);
            if (cur > last_hits[i]) {
                last_hits[i] = cur;
                log_msg("CRASH SHIELD L1 RECOVERED: %s total=%llu", guard_name(i), (unsigned long long)cur);
            }
        }
        uint64_t cur_auto = g_auto_recovered.load(std::memory_order_relaxed);
        if (cur_auto > last_auto) {
            last_auto = cur_auto;
            log_msg("CRASH SHIELD L2 AUTO-RECOVERED: total=%llu last=game+0x%llX -> game+0x%llX",
                    (unsigned long long)cur_auto,
                    (unsigned long long)g_auto_last_rva.load(std::memory_order_relaxed),
                    (unsigned long long)g_auto_last_caller.load(std::memory_order_relaxed));
        }
        uint64_t cur_flushes = g_unmap_flushes.load(std::memory_order_relaxed);
        if (cur_flushes > last_flushes && (tick % 10 == 0 || last_flushes == 0)) {
            last_flushes = cur_flushes;
            log_msg("ROOT FIX B: Sealed %llu single-depth paged-pool unmap(s) before lock release",
                    (unsigned long long)cur_flushes);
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
    std::snprintf(g_crash_path, sizeof(g_crash_path), "%sVOptimize-crash.log", g_mod_dir);
    FILE* f = std::fopen(g_log_path, "w");
    if (f) std::fclose(f);
    g_crash_file = CreateFileA(
        g_crash_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

void apply_early_env_overrides() {
    if (GetPrivateProfileIntA("general", "enabled", 1, g_ini_path) == 0) return;

    const int card_budget = GetPrivateProfileIntA("general", "card_budget_mb", 0, g_ini_path);
    const bool tight_vram = (card_budget >= 2048 && card_budget <= 5120);
    g_tight_vram.store(tight_vram, std::memory_order_relaxed);

    const int dis_rt = GetPrivateProfileIntA("general", "disable_rt", 0, g_ini_path);
    if (dis_rt != 0) {
        SetEnvironmentVariableA("LARP_RT", "off");
        log_msg("RT: disable_rt=1 -> set LARP_RT=off before VODKA GPU init");
    } else {
        SetEnvironmentVariableA("LARP_RT", nullptr);
        if (GetPrivateProfileIntA("general", "rt_opt", 1, g_ini_path) != 0) {
            SetEnvironmentVariableA("LARP_RT_SCOPED_BARRIERS", "1");
            SetEnvironmentVariableA("LARP_RT_TRANSIENT_POOL", "1");
            // On <=6 GB GPUs, avoid segregating RT slabs into two fragmented pools (saves ~80-120 MiB VRAM).
            SetEnvironmentVariableA("LARP_RT_COMPACT_SEGREGATE", tight_vram ? "0" : "1");
            SetEnvironmentVariableA("LARP_RT_PREBUILD_MEMO", "1");
            SetEnvironmentVariableA("LARP_RT_SLAB_HEAPS", "1");
            log_msg("RT: disable_rt=0, rt_opt=1 -> hardware RT ON + SCOPED_BARRIERS=1, TRANSIENT_POOL=1, COMPACT_SEGREGATE=%d, PREBUILD_MEMO=1, SLAB_HEAPS=1",
                    tight_vram ? 0 : 1);
        }
    }

    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const DWORD cores = si.dwNumberOfProcessors ? si.dwNumberOfProcessors : 8;
    g_logical_cores.store(cores, std::memory_order_relaxed);

    int workers = GetPrivateProfileIntA("general", "subrender_workers", 0, g_ini_path);
    if (workers == 0) {
        workers = (cores >= 12) ? 8 : (cores >= 8 ? 6 : 5);
    }
    if (workers >= 5 && workers <= 8) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%d", workers);
        SetEnvironmentVariableA("LARP_SUBRENDER_WORKERS", buf);
        log_msg("SCHED: cores=%lu -> subrender_workers=%d (LARP_SUBRENDER_WORKERS=%s)",
                static_cast<unsigned long>(cores), workers, buf);
    }

    if (GetPrivateProfileIntA("general", "streaming_job_boost", 1, g_ini_path) != 0) {
        SetEnvironmentVariableA("LARP_ADAPTIVE_MIP_LIMITS", "1");
    }

    if (GetPrivateProfileIntA("general", "low_latency", 1, g_ini_path) != 0) {
        SetEnvironmentVariableA("LARP_PRESENT_MAX_INFLIGHT", "2");
        SetEnvironmentVariableA("LARP_REFLEX", "boost");
        SetEnvironmentVariableA("LARP_REFLEX_CPU_SLEEP", "never");
        SetEnvironmentVariableA("LARP_OPT_FEED_UNLOCKED", "0");
        // Keep LARP_ALLOCATOR_RESETS at VODKA's Wine-aware default (RETIRE_AFTER_WINE=600):
        // forcing 0 disables command-allocator retirement under Wine/vkd3d-proton and leaks
        // +134 MiB/hr (+4.9 GB over 17h) across glibc/nvidiactl arenas until LOW_RAM + swap thrash.
        log_msg("LATENCY: low_latency=1 -> INFLIGHT=2, REFLEX=boost, CPU_SLEEP=never, FEED_UNLOCKED=0 (Wine allocator retirement kept ON)");
    }

    if (GetPrivateProfileIntA("general", "anti_stutter", 1, g_ini_path) != 0) {
        const char* pw = (cores >= 12) ? "4" : "2";
        SetEnvironmentVariableA("LARP_LAZY_PIPELINES", "1");
        SetEnvironmentVariableA("LARP_IN_WORLD_PIPELINE_WORKERS", pw);
        SetEnvironmentVariableA("LARP_NV_COMPILER_PRIO", "-2");
        SetEnvironmentVariableA("LARP_DEFER_LISTS", "0");
        SetEnvironmentVariableA("LARP_SEND_AS_PREPARED", "0");
        SetEnvironmentVariableA("LARP_COMPACT_TEXTURES", "worker");
        log_msg("STUTTER: anti_stutter=1 -> LAZY_PSO=1, PW=%s, NV_PRIO=-2, DEFER=0, SEND_PREP=0, COMPACT=worker", pw);
    }

    if (GetPrivateProfileIntA("general", "audio_opt", 1, g_ini_path) != 0) {
        const char* mmcss = (cores >= 12) ? "1" : "0";
        SetEnvironmentVariableA("LARP_AUDIO_MMCSS", mmcss);
        SetEnvironmentVariableA("LARP_AUDIO_PRIORITY", "1");
        SetEnvironmentVariableA("LARP_AUDIO_ASYNC", "1");
        SetEnvironmentVariableA("LARP_AUDIO_BUFFER_MS", "60");
        SetEnvironmentVariableA("LARP_XMA_HOLD_MS", "50");
        SetEnvironmentVariableA("LARP_XMA_REFILL", "1");
        log_msg("AUDIO: audio_opt=1 -> MMCSS=%s (cores=%lu), PRIORITY=1, ASYNC=1, BUFFER_MS=60, XMA_HOLD_MS=50, XMA_REFILL=1",
                mmcss, static_cast<unsigned long>(cores));
    }

    if (GetPrivateProfileIntA("general", "vram_tiled_opt", 1, g_ini_path) != 0) {
        SetEnvironmentVariableA("LARP_WINE_NO_SPARSE", "0");
        SetEnvironmentVariableA("LARP_TILES_AFTER_COPIES", "1");
        SetEnvironmentVariableA("LARP_ALIAS_TILED", "1");
        SetEnvironmentVariableA("LARP_HAIR_TILED", "1");
        SetEnvironmentVariableA("LARP_POOL_PACK", "1");
        // Keep LARP_TEXHEAP_KEEP=1 (32 MiB / 10s on <=6 GB GPUs): exceeds the 5-9s late-read GPU fault window
        // while keeping kept-heap residency tightly bounded alongside per-heap dedup & async reaping.
        SetEnvironmentVariableA("LARP_TEXHEAP_KEEP", "1");
        SetEnvironmentVariableA("LARP_TEXHEAP_KEEP_MB", tight_vram ? "32" : "128");
        SetEnvironmentVariableA("LARP_TEXHEAP_KEEP_S", tight_vram ? "10" : "120");
        SetEnvironmentVariableA("LARP_ASYNC_CLOSE", "1");
        log_msg("VRAM: vram_tiled_opt=1 -> ALIAS_TILED=1, TILES_AFTER_COPIES=1, HAIR_TILED=1, POOL_PACK=1, TEXHEAP_KEEP=1(%sMB/%ss), ASYNC_CLOSE=1",
                tight_vram ? "32" : "128", tight_vram ? "10" : "120");
    }

    if (card_budget >= 2048 && card_budget <= 24576) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%d", card_budget);
        SetEnvironmentVariableA("LARP_CARD_BUDGET", buf);
        log_msg("VRAM: card_budget_mb=%d -> set LARP_CARD_BUDGET=%s (tight_vram=%d)", card_budget, buf, tight_vram ? 1 : 0);
    }

    const int pool_cap = GetPrivateProfileIntA("general", "pool_cap_mb", 0, g_ini_path);
    if (pool_cap >= 1024 && pool_cap <= 16384) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%d", pool_cap);
        SetEnvironmentVariableA("LARP_POOL_CAP_MB", buf);
        log_msg("VRAM: pool_cap_mb=%d -> set LARP_POOL_CAP_MB=%s", pool_cap, buf);
    }
}

} // namespace

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = mod;
        DisableThreadLibraryCalls(mod);
        InitializeCriticalSection(&g_log_cs);
        init_paths(mod);
        write_default_ini_if_missing();
        apply_early_env_overrides();
        HANDLE th = CreateThread(nullptr, 0, worker_thread, nullptr, 0, nullptr);
        if (th) CloseHandle(th);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_running.store(false);
        PVOID th = g_tail_veh_handle.exchange(nullptr, std::memory_order_acq_rel);
        if (th) RemoveVectoredExceptionHandler(th);
        if (g_veh_handle) RemoveVectoredExceptionHandler(g_veh_handle);
        if (g_crash_file != INVALID_HANDLE_VALUE) {
            CloseHandle(g_crash_file);
            g_crash_file = INVALID_HANDLE_VALUE;
        }
        DeleteCriticalSection(&g_log_cs);
    }
    return TRUE;
}
