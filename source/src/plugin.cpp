#include <fstream>
#include <sstream>
#include <intrin.h>
// The core of the mod - a VISE plugin for GTA VI 1.0.2.1.
// Modmee Character Editor. Lucia keeps her own character (wardrobe, shops, missions) and, by default,
// her own look. With a look switched on she wears another adult's head, hair, eyes,
// teeth, skin/body and body shape; her clothes stay hers. F5 opens the editor (creator.inc).
//
// SPDX-License-Identifier: GPL-3.0-or-later
// Built on research and data from Z-ROX (outfit pool layout, item tables, body-control store
// chain, SetFloatParam): credit KLVS and Z-ROX.
//
// Everything is driven by the ini next to this .asi, re-read whenever it changes, so the
// rules can be tuned while the game runs. Log: the log next to this .asi.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <immintrin.h>
#include <psapi.h>
#include <tlhelp32.h>
#pragma comment(lib, "psapi.lib")

#include <vise.hpp>
#include <vise_game.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <charconv>
#include <type_traits>
#include <string_view>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <functional>
#include <thread>
#include <shellapi.h>
#include <shlobj.h>
#include "outfitlib.h"
#include "impex_fmt.h"  // (12-11: here, outside the file's namespace - impex.inc uses it)

#include "zrox_tables.hpp"
#include "zrox_appear.hpp"

#define CORE_VERSION "0.35.2"
// Names of the files next to the .asi.
#define MM_NAME "modmee"
#define MM_BASE L"modmee"
#define MM_SRC L"modmee_src_"  // look and shape read from the person whose look is on

namespace {

// ------------------------------------------------------------------------------------------------
// Natives (VISE native map hashes, signatures from vise-menu natives.hpp)
// ------------------------------------------------------------------------------------------------
namespace nat {
constexpr uint64_t PLAYER_PED_ID = 0x6471F11FF69D8A77ULL;            // () -> Ped
constexpr uint64_t GET_ENTITY_MODEL = 0x6DEF2C9A2589560CULL;         // (Ped) -> u64
constexpr uint64_t REQUEST_MODEL = 0x9DB903CF05D701C5ULL;            // (u64)
constexpr uint64_t HAS_MODEL_LOADED = 0x622A2E49ED7C4747ULL;         // (u64) -> b
constexpr uint64_t SET_MODEL_AS_NO_LONGER_NEEDED = 0xD742B065B5269106ULL;  // (u64)
constexpr uint64_t REQUEST_OUTFIT_COLLECTION = 0xF3C87E2F9F2FF6B1ULL; // () -> u32
constexpr uint64_t COPY_PED_OUTFIT_TO_COLLECTION = 0xB50C7619AE6B8700ULL; // (Ped, u32) -> b
constexpr uint64_t INSERT_OUTFIT_COLLECTION_ITEM = 0x702229C7017811F7ULL; // (u32, u64 pair) -> b
constexpr uint64_t FORCE_APPLY_OUTFIT_FROM_COLL = 0x445E49C55E96BD9EULL;  // (u32, u64 0, Ped, u32 0) -> b
constexpr uint64_t FORCE_APPLY_OUTFIT_AND_OV_FROM_COLL = 0xE8D8030504D180D3ULL; // (u32, u64 0, Ped, u64 0, u64 0, u32 0) -> b
constexpr uint64_t RELEASE_OUTFIT_COLLECTION = 0x8D7FC24751107432ULL;     // (u32)
constexpr uint64_t GET_APPEARANCE_OF_OUTFIT_COLLECTION = 0xAFA09F8BEEEE7FB7ULL; // (u32) -> 2 slots
constexpr uint64_t HAS_OUTFIT_REQUEST_LOADED = 0xFCB8DFE9665755DBULL;     // (u64, u64) -> b
constexpr uint64_t APPLY_INVENTORY_ITEM_TO_PED = 0x33E80177B03DA5B6ULL;   // (Ped, u64, u64, b) -> b
constexpr uint64_t GET_EQUIPPED_OUTFIT_FOR_PED = 0xC876053467457493ULL;   // (Ped) -> u32
constexpr uint64_t GET_PLAYER_CHARACTER_HASH = 0x6BB683FC651CCE47ULL;     // (i32 0) -> u32 joaat of the character played
// Ped spawn / cleanup (hashes and ABIs from VISE vise-menu natives.hpp, MIT)
constexpr uint64_t DOES_ENTITY_EXIST = 0xD1F0E9882BD42914ULL;               // (Entity) -> b
constexpr uint64_t GET_ENTITY_COORDS = 0x6C660BB25792A0F9ULL;               // (Entity, b) -> Vec3
constexpr uint64_t SET_ENTITY_AS_MISSION_ENTITY = 0xF7D1A79123E63D77ULL;    // (Entity, b, b)
constexpr uint64_t FREEZE_ENTITY_POSITION = 0x294E68AB82610485ULL;          // (Entity, b)
constexpr uint64_t SET_ENTITY_VISIBLE_REAL = 0x7CD027BC15860A21ULL;         // (Entity, b, b)
constexpr uint64_t SET_ENTITY_COMPLETELY_DISABLE_COL = 0xB7EC78A51FA7F137ULL; // (Entity, b, b)
constexpr uint64_t SET_ENTITY_INVINCIBLE = 0x3BD903475A3C78C9ULL;           // (Entity, b)
constexpr uint64_t DELETE_PED = 0x066C9A3A33F10EBFULL;                      // (AlignedHandle*) zeroes 16 bytes
constexpr uint64_t CREATE_PED_OUTFIT_VARIANT = 0x84FAC91ED5FE7B56ULL;       // 14 cells -> u64 async task
constexpr uint64_t COPY_APPEARANCE_OF_PED_TO_COLL = 0xC4A66B60B1AB2291ULL;  // (Ped, u32) -> b
}  // namespace nat
constexpr uint32_t PERSCHAR_LUCIA = 0xD058819Fu;  // joaat32("player_lucia"); story mode plays her on a shared model
namespace nat {
}  // namespace nat

// ------------------------------------------------------------------------------------------------
// Game internals (RVAs in game_scarlett_master.exe 1.0.2.1; first bytes checked before any use).
// From Z-ROX's layout (zrox-layout/src/game.rs, trainer bodyshape.rs): credit KLVS and Z-ROX.
// ------------------------------------------------------------------------------------------------
struct Site {
    uint32_t rva;
    std::vector<uint8_t> bytes;
};
const Site S_OUTFIT_LOOKUP{0x02772490, {0x0f, 0xb7, 0xc1, 0x3b, 0x05, 0x3b, 0x10, 0x13, 0x05, 0x73, 0x21, 0xc1, 0xe0, 0x07, 0x48, 0x8d}};
const Site S_LOCK_ENTER{0x00004B40, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xec, 0x28, 0x8b, 0x69, 0x1c, 0x48}};
const Site S_LOCK_LEAVE{0x04D9DAB0, {0x48, 0x8b, 0x01, 0xff, 0x49, 0x10, 0x75, 0x2a, 0x49, 0xb8, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff}};
const Site S_OUTFIT_REQUEST{0x027993D0, {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xec, 0x98, 0x00, 0x00, 0x00, 0x89, 0xce, 0x48, 0x8d}};
const Site S_HANDLE_TO_ENTITY{0x00350170, {0x56, 0x48, 0x83, 0xec, 0x20, 0xe8, 0x56, 0x71, 0x0e, 0x00, 0x48, 0x85, 0xc0, 0x74, 0x1e, 0x48}};
const Site S_ENTITY_FROM_ID{0x04D9FA40, {0x48, 0x83, 0xec, 0x28, 0xe8, 0x17, 0x00, 0x00, 0x00, 0x48, 0x85, 0xc0, 0x74, 0x09, 0x48, 0x8b}};
const Site S_SET_FLOAT_PARAM{0x04F95310, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xec, 0x58}};
// Model requests with one of a ped model's own outfits: this is what keeps a character's wardrobe
// (head, eyes, hair, clothes) known to the game (Z-ROX streaming.rs / layout game.rs).
const Site S_ARCHETYPE_FROM_HASH{0x000BF810, {0x56, 0x57, 0x55, 0x53, 0x48, 0x85, 0xc9, 0x74, 0x4b, 0x44, 0x8b, 0x15, 0xb4, 0x64, 0x61, 0x07}};
const Site S_MODEL_REQUEST{0x007A0F90, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xec, 0x38, 0x40, 0x8a, 0xac, 0x24, 0xb0, 0x00, 0x00, 0x00}};
const Site S_MODEL_REQUEST_RELEASE{0x052D56F0, {0x56, 0x48, 0x83, 0xec, 0x20, 0x0f, 0xb7, 0x01, 0xa9, 0xff, 0x3f, 0x00, 0x00, 0x75, 0x06, 0x48}};
const Site S_MODEL_REQUEST_LOADED{0x051E7FF0, {0x56, 0x48, 0x83, 0xec, 0x20, 0x48, 0x89, 0xce, 0xe8, 0xe3, 0x00, 0x12, 0x00, 0x84, 0xc0, 0x74}};
const Site S_PED_OUTFIT_LIST{0x00FB4C70, {0x56, 0x57, 0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0x3d, 0xc2, 0x49, 0x8f, 0x06, 0x48, 0x85, 0xff, 0x0f, 0x94, 0xc0}};
const Site S_PED_OUTFIT_ID{0x0075E940, {0x56, 0x48, 0x83, 0xec, 0x20, 0x48, 0xb8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0xff, 0x44, 0x89, 0x01, 0x48, 0x89, 0xce, 0x48, 0x89, 0x41}};
const Site S_PED_OUTFIT_LOADED{0x0032AC60, {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xec, 0x38, 0x89, 0xc8, 0xf7, 0xd0, 0xa9, 0xff, 0xff, 0x3f, 0x00, 0x74, 0x3d, 0x44, 0x89, 0xc6, 0x48}};
// Async ped spawn: task pin/unpin and entity -> script handle (VISE vise-menu scarlett_runtime.cpp,
// MIT; attributed there to ACDevkit/Kerosene and ACDevkit/ViceHook).
const Site S_TASK_PIN{0x0381A110, {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x83, 0xec, 0x38, 0x48, 0x89, 0xd7}};
const Site S_TASK_UNPIN{0x0205D410, {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x83, 0xec, 0x28, 0x83, 0x39, 0x00}};
const Site S_ENTITY_TO_GUID{0x002A6520, {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xec, 0x38, 0xc5, 0xf8, 0x57, 0xc0, 0x48, 0x89, 0xd6}};
constexpr uint32_t RVA_PED_POOL = 0x0ABB6918;
constexpr uint64_t PED_TASK_TYPE_HASH = 0x50C400F33D4A0D55ULL;
constexpr uint32_t INVALID_MODEL_ID = 0x3FFFFF;
constexpr uint8_t MODEL_REQUEST_FLAGS_SCRIPT = 6;
constexpr uint16_t MODEL_REQUEST_INDEX_MASK = 0x3FFF;
constexpr uint32_t RVA_OUTFIT_LOCK = 0x07895AB8;
constexpr uint32_t RVA_PLAYER_PED = 0x0AB56E38;  // CPed* of the played character
constexpr uint32_t RVA_TYPE3 = 0x0ABC3B18, RVA_TYPE1 = 0x099A9FE8, RVA_TYPE2 = 0x0A95DF30;
constexpr uint32_t OUTFIT_ITEM_COUNT = 76, OUTFIT_ITEMS = 80, OUTFIT_MAX_ITEMS = 255;
constexpr int32_t OWNER_SCRIPT = 6;
constexpr uint32_t DOF_BODY = 0x2DEEFADD;
constexpr uint32_t IMAGE_SIZE_1021 = 184995840u;

constexpr uint32_t SRC_HEAD_ITEM_DEFAULT = 0xda41b1ae;  // the built-in person's [H] item
uint32_t g_src_head = SRC_HEAD_ITEM_DEFAULT;  // the head item of the look in use (the person's picked in the menu or the panel)
constexpr uint32_t SRC_GLASSES = 0x9342C964;  // her sunglasses (found 12-08 by leaving her pieces off one by one; no other person wears it)
constexpr uint32_t SRC_NOISE_LAYER = 0xBDEE046E;  // draws as coloured noise outside Darner (Z-ROX)

// ------------------------------------------------------------------------------------------------
// Logging
// ------------------------------------------------------------------------------------------------
vise::Host g_host(nullptr);
std::filesystem::path g_dir;
FILE* g_log = nullptr;
double g_now = 0.0;
// game4 12-11 (owner: light flicker; pictures no tick falls on went from ~2 % to 9-22 % from the g4k load): what a tick
// costs, part by part, and how long it waits for the dress gate's lock. Laps: each tk_lap(name) gets the time since the
// last lap of the same tick. Inside the tick only (it holds the gate's lock, so one thread at a time); the editor view
// says it every 5 s (tk_say). Log only - nothing in the game changes with it.
struct TkPart {
    const char* name;
    double sum, max;
};
struct TkProf {
    double freq = 0;
    int64_t t_last = 0, t_start = 0, t_prev_start = 0;
    bool in = false;
    TkPart part[40] = {};
    int n = 0;
    uint32_t ticks = 0, long_ticks = 0, long_gaps = 0;
    double tick_sum = 0, tick_max = 0, gap_sum = 0, gap_max = 0, wait_max = 0, wait_sum = 0, since = -1;
} g_tkp;
inline int64_t tk_qpc()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}
inline double tk_ms(int64_t d)
{
    if (g_tkp.freq <= 0) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        g_tkp.freq = static_cast<double>(f.QuadPart);
    }
    return d * 1000.0 / g_tkp.freq;
}
void tk_lap(const char* name)
{
    if (!g_tkp.in)
        return;
    const int64_t t = tk_qpc();
    const double ms = tk_ms(t - g_tkp.t_last);
    g_tkp.t_last = t;
    int i = 0;
    while (i < g_tkp.n && g_tkp.part[i].name != name)
        ++i;
    if (i == g_tkp.n) {
        if (g_tkp.n >= 40)
            return;
        g_tkp.part[g_tkp.n++] = TkPart{name, 0, 0};
    }
    g_tkp.part[i].sum += ms;
    g_tkp.part[i].max = std::max(g_tkp.part[i].max, ms);
}
void tk_begin(int64_t asked)  // the tick has the gate's lock now; asked = when it asked for it
{
    const int64_t t = tk_qpc();
    if (g_tkp.t_prev_start) {
        const double gap = tk_ms(asked - g_tkp.t_prev_start);
        g_tkp.gap_sum += gap, g_tkp.gap_max = std::max(g_tkp.gap_max, gap);
        g_tkp.long_gaps += gap > 20.0;
    }
    g_tkp.t_prev_start = asked;
    const double w = tk_ms(t - asked);
    g_tkp.wait_sum += w, g_tkp.wait_max = std::max(g_tkp.wait_max, w);
    g_tkp.t_start = g_tkp.t_last = t, g_tkp.in = true;
}
void tk_end()
{
    if (!g_tkp.in)
        return;
    tk_lap("rest of the tick");
    const double ms = tk_ms(tk_qpc() - g_tkp.t_start);
    g_tkp.tick_sum += ms, g_tkp.tick_max = std::max(g_tkp.tick_max, ms);
    g_tkp.long_ticks += ms > 8.0;
    ++g_tkp.ticks;
    g_tkp.in = false;
}
void tk_reset()
{
    const int n = g_tkp.n;
    for (int i = 0; i < n; ++i)
        g_tkp.part[i].sum = g_tkp.part[i].max = 0;
    g_tkp.ticks = g_tkp.long_ticks = g_tkp.long_gaps = 0;
    g_tkp.tick_sum = g_tkp.tick_max = g_tkp.gap_sum = g_tkp.gap_max = g_tkp.wait_max = g_tkp.wait_sum = 0;
}
// nopoll counters (12-11, log only): the mod's writes into the game per kind; on_tick logs them once a minute as
// "writes/min: ..." - the game test compares a build without the rework (the same counters on rv6) with this one
struct WriteCount {
    std::atomic<long> body{0}, size{0}, hair{0}, outfit{0}, dress{0};
} g_wc;

void logf(const char* fmt, ...)
{
    char buf[4096];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (g_log) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        fprintf(g_log, "%02d:%02d:%02d.%03d [%8.2f] %s\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, g_now, buf);
        fflush(g_log);
    }
}

// ------------------------------------------------------------------------------------------------
// Memory
// ------------------------------------------------------------------------------------------------
uintptr_t g_base = 0;

bool safe_read(uintptr_t a, void* out, size_t n)
{
    __try {
        memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
template <class T>
bool rd(uintptr_t a, T& v)
{
    return a > 0x10000 && safe_read(a, &v, sizeof(T));
}
bool site_ok(const Site& s)
{
    uint8_t buf[32] = {};
    return g_base && safe_read(g_base + s.rva, buf, s.bytes.size()) && memcmp(buf, s.bytes.data(), s.bytes.size()) == 0;
}

// The game's image: found by its PE header when the runner keeps one (whatever size the header says: runners map the
// game their own way), else by the outfit look-up's code in executable memory, else the biggest image in the process
// is taken as the game. The mod never stops over it: each part checks its own addresses before it uses them
// (site_ok), and a part whose code is not 1.0.2.1's stays off and says so in the log.
int g_image_how = 0;  // 1 = by its header, 2 = by its code
bool readable(uintptr_t a, size_t n);
bool pool_sites_at(uintptr_t b)
{
    for (const Site* s : {&S_OUTFIT_LOOKUP, &S_LOCK_ENTER, &S_LOCK_LEAVE})
        if (!readable(b + s->rva, s->bytes.size()))
            return false;
    const uintptr_t keep = g_base;
    g_base = b;
    const bool ok = site_ok(S_OUTFIT_LOOKUP) && site_ok(S_LOCK_ENTER) && site_ok(S_LOCK_LEAVE);
    g_base = keep;
    return ok;
}
uintptr_t find_image()
{
    uintptr_t cur = 0x10000;
    MEMORY_BASIC_INFORMATION mbi{};
    while (VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof mbi)) {
        const uintptr_t b = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t next = b + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && mbi.AllocationBase == mbi.BaseAddress && !(mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
            uint16_t mz = 0;
            int32_t lfanew = 0;
            uint32_t pe = 0, size = 0;
            if (rd(b, mz) && mz == 0x5A4D && rd(b + 0x3C, lfanew) && lfanew > 0 && lfanew < 0x1000 && rd(b + lfanew, pe) &&
                pe == 0x4550 && rd(b + lfanew + 24 + 56, size) && size > S_LOCK_LEAVE.rva + 16 && pool_sites_at(b)) {
                g_base = b;
                g_image_how = 1;
                return b;
            }
        }
        if (next <= cur)
            break;
        cur = next;
    }
    // No header with 1.0.2.1's code: look for the outfit look-up's code itself (at most every 2 s; reads only),
    // and after 20 s take the biggest image in the process.
    static double next_code = 0;
    if (g_now < next_code)
        return 0;
    next_code = g_now + 2;
    const auto& pat = S_OUTFIT_LOOKUP.bytes;
    cur = 0x10000;
    while (VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof mbi)) {
        const uintptr_t b = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t next = b + mbi.RegionSize;
        const DWORD pr = mbi.Protect & 0xFF;
        const bool exec = pr == PAGE_EXECUTE_READ || pr == PAGE_EXECUTE_READWRITE || pr == PAGE_EXECUTE_WRITECOPY;
        if (mbi.State == MEM_COMMIT && exec && !(mbi.Protect & PAGE_GUARD) && mbi.RegionSize >= pat.size()) {
            const uint8_t* p = reinterpret_cast<const uint8_t*>(b);
            const size_t n = mbi.RegionSize - pat.size();
            __try {
                for (size_t i = 0; i <= n; ++i) {
                    if (p[i] != pat[0] || p[i + 1] != pat[1] || p[i + 2] != pat[2] || p[i + 3] != pat[3] || memcmp(p + i, pat.data(), pat.size()) != 0)
                        continue;
                    const uintptr_t at = b + i;
                    if (at < S_OUTFIT_LOOKUP.rva)
                        continue;
                    const uintptr_t base = at - S_OUTFIT_LOOKUP.rva;
                    if ((base & 0xFFFF) == 0 && pool_sites_at(base)) {
                        g_base = base;
                        g_image_how = 2;
                        return base;
                    }
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
        if (next <= cur)
            break;
        cur = next;
    }
    // Not 1.0.2.1's code anywhere: the biggest image in the process is the game (the parts check their own code).
    if (g_now < 20)
        return 0;
    uintptr_t best = 0;
    uint32_t best_size = 0;
    cur = 0x10000;
    while (VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof mbi)) {
        const uintptr_t b = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t next = b + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && mbi.AllocationBase == mbi.BaseAddress && !(mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
            uint16_t mz = 0;
            int32_t lfanew = 0;
            uint32_t pe = 0, size = 0;
            if (rd(b, mz) && mz == 0x5A4D && rd(b + 0x3C, lfanew) && lfanew > 0 && lfanew < 0x1000 && rd(b + lfanew, pe) && pe == 0x4550 &&
                rd(b + lfanew + 24 + 56, size) && size > best_size)
                best = b, best_size = size;
        }
        if (next <= cur)
            break;
        cur = next;
    }
    if (best && best_size >= (64u << 20)) {
        g_base = best;
        g_image_how = 3;
        return best;
    }
    return 0;
}

// ------------------------------------------------------------------------------------------------
// Natives helpers
// ------------------------------------------------------------------------------------------------
bool call(uint64_t hash, vise::NativeCall& nc)
{
    return g_host.invoke_native(hash, nc) == VISE_OK;
}
// True while the screen is black or the loading screen is up. Asked once per tick; changes are logged.
std::atomic<uint32_t> g_outfit_epoch{0};  // invalidates callbacks across world loads and explicit resets
bool g_load_now = false;
bool g_load_had_screen = false;  // distinguish a cinematic fade from a world load
double g_load_asked = -1, g_load_since = 0;
uint32_t g_load_over_gen = 0;  // one more each time a loading or black screen ends (sleep, a cut, a save loaded)
bool g_load_screen = false;    // the loading screen itself is up (not only a fade): dressgate.inc leaves the game's outfits then
bool g_load_black = false;     // the screen is black or the loading screen is up (more than a fade beginning)
bool in_load()
{
    if (g_load_asked == g_now)
        return g_load_now;
    g_load_asked = g_now;
    auto ask = [](uint64_t h) {
        vise::NativeCall nc{};
        return call(h, nc) && nc.return_bool();
    };
    const bool scr = ask(0x6F9A64F38E2B40A7ULL);    // GET_IS_LOADING_SCREEN_ACTIVE
    const bool out = ask(0x20D007B80AB8D37FULL);    // IS_SCREEN_FADED_OUT
    const bool fading = ask(0x184772FFFD0C6410ULL); // IS_SCREEN_FADING_OUT
    const bool v = scr || out || fading;
    if (scr && !g_load_screen) ++g_outfit_epoch;
    g_load_screen = scr;
    g_load_black = scr || out;
    if (v) g_load_had_screen = scr || (g_load_now && g_load_had_screen);
    if (v != g_load_now) {
        if (v)
            g_load_since = g_now, logf("load: the game is loading or the screen is black (loading screen %d, faded out %d, fading out %d) - the mod touches nothing", scr, out, fading);
        else
            ++g_load_over_gen, logf("load: over after %.1f s - the mod works again", g_now - g_load_since);
        g_load_now = v;
    }
    return v;
}
// The editor's stand-in as the subject: while it is on, the whole look part works on the mod's own copy instead of the
// played character, as the character in `who`. Natives on a ped the mod made only work in ticks of the script that made
// it, so the mod's tick is skipped in every other script while the subject is on.
void cc_cam_lamp();
struct Subj {
    bool on = false, tick = false;
    // The stand-in is a body of the look's own person (creator.inc: a look of the other sex is on the character, so the
    // copy is made of that person's model, as bodyswap.inc does for the played one). Nothing of the character's own body
    // goes onto it and nothing is read from it as theirs: sliders, size, face, bounce, clothes fit, skin tone.
    bool cross = false;
    uintptr_t ptr = 0, owner = 0;
    vise::NativeHandle h{};
    uint32_t who = 0;       // the character the stand-in is
    uint32_t real_who = 0;  // who the game really plays (kept while the subject is on)
    double seen = 0;        // last tick inside the owner script
    double since = 0;       // when the stand-in became the subject
    // When the stand-in's body may be read as the character's (creator.inc subj_body_ready). A copy comes into the world
    // in its model's own body; the look brings more body controls a moment later, with the game's values in them; and
    // the game puts its own values back at every change of clothes. So: the look is in place on it (look_in, set by
    // the step), and the shape passes over it (do_shape) have written nothing, with the same controls on the body, for a
    // calm second (0.2 s once that was reached) - shaped. held/let: what the last pass held and what it left to the
    // game, so a reader can check the body it reads against them.
    bool look_in = false, shaped = false, settled_once = false;
    double calm_since = 0, pass_at = 0;
    int present = -1;
    std::vector<std::pair<uint32_t, float>> held, preview_defaults;
    std::vector<uint32_t> let;
} g_subj;
vise::NativeHandle real_player_ped();
vise::NativeHandle player_ped()
{
    if (g_subj.on && g_subj.tick)
        return g_subj.h;
    vise::NativeCall nc{};
    if (!call(nat::PLAYER_PED_ID, nc))
        return {};
    return nc.return_handle();
}
vise::NativeHandle real_player_ped()
{
    vise::NativeCall nc{};
    if (!call(nat::PLAYER_PED_ID, nc))
        return {};
    return nc.return_handle();
}
uint64_t entity_model(vise::NativeHandle h)
{
    vise::NativeCall nc{};
    nc.push_handle(h);
    return call(nat::GET_ENTITY_MODEL, nc) ? nc.return_u64() : 0;
}
uint32_t equipped_outfit(vise::NativeHandle h)
{
    vise::NativeCall nc{};
    nc.push_handle(h);
    return call(nat::GET_EQUIPPED_OUTFIT_FOR_PED, nc) ? static_cast<uint32_t>(nc.return_u64()) : 0;
}
void request_model(uint64_t m)
{
    vise::NativeCall nc{};
    nc.push_u64(m);
    call(nat::REQUEST_MODEL, nc);
}
void model_unneeded(uint64_t m)
{
    vise::NativeCall nc{};
    nc.push_u64(m);
    call(nat::SET_MODEL_AS_NO_LONGER_NEEDED, nc);
}
bool model_loaded(uint64_t m)
{
    vise::NativeCall nc{};
    nc.push_u64(m);
    return call(nat::HAS_MODEL_LOADED, nc) && nc.return_bool();
}
uint32_t coll_new()
{
    vise::NativeCall nc{};
    if (!call(nat::REQUEST_OUTFIT_COLLECTION, nc))
        return 0xFFFFFFFF;
    return static_cast<uint32_t>(nc.return_u64());
}
bool coll_valid(uint32_t c)
{
    return (c & 0xFFFF) != 0xFFFF;
}
void coll_release(uint32_t c)
{
    if (!coll_valid(c))
        return;
    vise::NativeCall nc{};
    nc.push_u32(c);
    call(nat::RELEASE_OUTFIT_COLLECTION, nc);
}
bool coll_capture(uint32_t c, vise::NativeHandle ped)
{
    vise::NativeCall nc{};
    nc.push_handle(ped);
    nc.push_u32(c);
    return call(nat::COPY_PED_OUTFIT_TO_COLLECTION, nc) && nc.return_bool();
}
bool coll_insert(uint32_t c, uint32_t h, uint32_t v)
{
    vise::NativeCall nc{};
    nc.push_u32(c);
    nc.push_u64((static_cast<uint64_t>(v) << 32) | h);
    return call(nat::INSERT_OUTFIT_COLLECTION_ITEM, nc) && nc.return_bool();
}
// dressgate.inc: > 0 while one of the mod's own outfits goes on (the gate leaves those as they are)
std::atomic<int> g_gt_own{0};
struct GtOwn {
    GtOwn() { g_gt_own.fetch_add(1); }
    ~GtOwn() { g_gt_own.fetch_sub(1); }
    GtOwn(const GtOwn&) = delete;
    GtOwn& operator=(const GtOwn&) = delete;
};
void tw_before_apply(vise::NativeHandle ped);  // twin.inc (SMOOTH-c, edit_twin): a put-on is asked for this body right now
bool story_collection_ok(vise::NativeHandle ped, uint32_t c);
bool coll_force_apply_plain(uint32_t c, vise::NativeHandle ped)
{
    GtOwn own;
    vise::NativeCall nc{};
    nc.push_u32(c);
    nc.push_u64(0);
    nc.push_handle(ped);
    nc.push_u32(0);
    return call(nat::FORCE_APPLY_OUTFIT_FROM_COLL, nc) && nc.return_bool();
}
// As vise-menu does it: the variant with overlays first, the plain one if that refuses.
int g_apply_mode_cfg = 0;
bool coll_force_apply(uint32_t c, vise::NativeHandle ped)
{
    if (!story_collection_ok(ped, c)) return false;
    tw_before_apply(ped);
    GtOwn own;
    if (g_apply_mode_cfg != 2) {
        vise::NativeCall nc{};
        nc.push_u32(c);
        nc.push_u64(0);
        nc.push_handle(ped);
        nc.push_u64(0);
        nc.push_u64(0);
        nc.push_u32(0);
        if (call(nat::FORCE_APPLY_OUTFIT_AND_OV_FROM_COLL, nc) && nc.return_bool())
            return true;
    }
    return coll_force_apply_plain(c, ped);
}
std::pair<uint64_t, uint64_t> coll_request_id(uint32_t c)
{
    vise::NativeCall nc{};
    nc.push_u32(c);
    if (!call(nat::GET_APPEARANCE_OF_OUTFIT_COLLECTION, nc))
        return {0, 0};
    return {nc.return_u64(0), nc.return_u64(1) & 0xFFFFFFFFull};
}
bool request_loaded(std::pair<uint64_t, uint64_t> id)
{
    vise::NativeCall nc{};
    nc.push_u64(id.first);
    nc.push_u64(id.second);
    return call(nat::HAS_OUTFIT_REQUEST_LOADED, nc) && nc.return_bool();
}
// SMOOTH (owner 12-11 13:55; the close hold in creator.inc): every put-on the mod asks of the game, by body and time
// (the last 16). The hold at the editor's close reads it: was anything put on the played one since, when, how often.
struct ApplyNote {
    vise::NativeHandle h{};
    double at = -1e9;
};
ApplyNote g_apply_notes[16];
unsigned g_apply_note_n = 0;
bool apply_request(vise::NativeHandle ped, std::pair<uint64_t, uint64_t> id)
{
    g_wc.outfit.fetch_add(1, std::memory_order_relaxed);
    g_apply_notes[g_apply_note_n++ & 15] = ApplyNote{ped, g_now};
    tw_before_apply(ped);
    GtOwn own;
    vise::NativeCall nc{};
    nc.push_handle(ped);
    nc.push_u64(id.first);
    nc.push_u64(id.second);
    nc.push_bool(false);
    return call(nat::APPLY_INVENTORY_ITEM_TO_PED, nc) && nc.return_bool();
}

// ------------------------------------------------------------------------------------------------
// Outfit pool reads and the internal request (Z-ROX engine::outfit_items / outfit_request)
// ------------------------------------------------------------------------------------------------
struct Item {
    uint32_t h = 0, v = 0;
    bool operator==(const Item& o) const { return h == o.h && v == o.v; }
};
bool g_pool_ok = false, g_req_ok = false;

std::vector<Item> coll_items(uint32_t c,bool* complete=nullptr)
{
    if(complete)*complete=false;
    std::vector<Item> out;
    if (!g_pool_ok || !coll_valid(c))
        return out;
    auto enter = reinterpret_cast<void (*)(uintptr_t)>(g_base + S_LOCK_ENTER.rva);
    auto leave = reinterpret_cast<void (*)(uintptr_t)>(g_base + S_LOCK_LEAVE.rva);
    auto lookup = reinterpret_cast<uintptr_t (*)(uint32_t)>(g_base + S_OUTFIT_LOOKUP.rva);
    const uintptr_t lock = g_base + RVA_OUTFIT_LOCK;
    enter(lock);
    const uintptr_t e = lookup(c);
    if (e) {
        uint32_t n = 0;
        uintptr_t p = 0;
        if (rd(e + OUTFIT_ITEM_COUNT, n) && rd(e + OUTFIT_ITEMS, p)) {
            if(complete && !n)*complete=true;
            if(p && n && (!complete || n<=OUTFIT_MAX_ITEMS)){
                n = std::min(n, OUTFIT_MAX_ITEMS);
                out.resize(n);
                if (!safe_read(p, out.data(), n * sizeof(Item)))out.clear();
                else if(complete)*complete=true;
            }
        }
    }
    leave(lock);
    return out;
}
bool internal_request(uint32_t c)
{
    if (!g_req_ok)
        return false;
    uint64_t done[4] = {}, failed[4] = {};
    auto f = reinterpret_cast<bool (*)(uint32_t, int32_t, const uint64_t*, const uint64_t*)>(g_base + S_OUTFIT_REQUEST.rva);
    return f(c, OWNER_SCRIPT, done, failed);
}

// ------------------------------------------------------------------------------------------------
// Ped model + own outfit request (Z-ROX engine.rs request_model_wearing): credit KLVS and Z-ROX
// ------------------------------------------------------------------------------------------------
bool g_wear_ok = false;
struct alignas(16) IdOut {
    uint32_t v[4];
};
struct alignas(16) Zero16 {
    uint8_t b[16];
};
uint32_t model_id_of(uint64_t hash)
{
    auto f = reinterpret_cast<uintptr_t (*)(uint64_t, uint32_t*, uint8_t)>(g_base + S_ARCHETYPE_FROM_HASH.rva);
    uint32_t id = INVALID_MODEL_ID;
    const uintptr_t arch = f(hash, &id, 0);
    if (!arch || (id & INVALID_MODEL_ID) == INVALID_MODEL_ID)
        return INVALID_MODEL_ID;
    return id;
}
std::vector<std::pair<uint32_t, bool>> model_outfits(uint64_t hash)
{
    std::vector<std::pair<uint32_t, bool>> out;
    auto f = reinterpret_cast<uintptr_t (*)(uint64_t)>(g_base + S_PED_OUTFIT_LIST.rva);
    const uintptr_t list = f(hash);
    uint32_t n = 0;
    uintptr_t data = 0;
    if (!list || !rd(list + 4, n) || !rd(list + 8, data) || !data || n == 0 || n > 1024)
        return out;
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t h = 0;
        uint8_t pick = 0;
        if (!rd(data + 0x20 * size_t(i), h))
            break;
        rd(data + 0x20 * size_t(i) + 0x18, pick);
        if (h)
            out.emplace_back(h, pick != 0);
    }
    return out;
}
bool model_outfit_id(uint32_t model_id, uint32_t outfit, IdOut& out)
{
    auto f = reinterpret_cast<uintptr_t (*)(IdOut*, uint32_t, uint32_t)>(g_base + S_PED_OUTFIT_ID.rva);
    out = {};
    f(&out, model_id, outfit);
    return out.v[0] != 0;
}
uint16_t request_model_wearing(uint32_t model_id, const IdOut& outfit)
{
    auto f = reinterpret_cast<void (*)(uint16_t*, const uint32_t*, const IdOut*, const uint32_t*, uint8_t, uint8_t, uint8_t, const Zero16*)>(
        g_base + S_MODEL_REQUEST.rva);
    uint16_t word = 0;
    const uint32_t zero = 0;
    const Zero16 extra{};
    IdOut o = outfit;
    o.v[3] = 0;
    f(&word, &model_id, &o, &zero, MODEL_REQUEST_FLAGS_SCRIPT, 1, 1, &extra);
    return word;
}
bool model_outfit_loaded(uint32_t model_id, const IdOut& outfit)
{
    if (!outfit.v[0])
        return false;
    auto f = reinterpret_cast<uint8_t (*)(uint32_t, const IdOut*, uint32_t)>(g_base + S_PED_OUTFIT_LOADED.rva);
    IdOut o = outfit;
    o.v[3] = 0;
    return f(model_id, &o, 0) != 0;
}

// ------------------------------------------------------------------------------------------------
// Body controls (Z-ROX bodyshape.rs store_of / dofs_of / set_float_param): credit KLVS and Z-ROX
// ------------------------------------------------------------------------------------------------
bool g_shape_ok = false;
struct Dof {
    uint32_t id, ty;
    float value;
    bool has;
};
uintptr_t slot_of(uintptr_t obj, size_t t)
{
    for (int k = 0; k < 6; ++k) {
        uint8_t s = 0;
        if (!rd(obj + 0x18 + t * 6 + k, s))
            return 0;
        if (s != 0x1E) {
            uintptr_t v = 0;
            if (rd(obj + 0xA0 + size_t(s) * 8, v) && v)
                return v;
            return 0;
        }
    }
    return 0;
}
uintptr_t store_of(uintptr_t ped)
{
    if (!g_shape_ok || !ped)
        return 0;
    uint32_t eid = 0;
    if (!rd(ped + 0x9C, eid))
        return 0;
    auto from_id = reinterpret_cast<uintptr_t (*)(uint32_t)>(g_base + S_ENTITY_FROM_ID.rva);
    const uintptr_t ent = from_id(eid);
    if (!ent)
        return 0;
    uint8_t t3 = 0, t1 = 0, t2 = 0;
    if (!rd(g_base + RVA_TYPE3, t3) || !rd(g_base + RVA_TYPE1, t1) || !rd(g_base + RVA_TYPE2, t2))
        return 0;
    const uintptr_t x = slot_of(ent, t3);
    uintptr_t obj = 0;
    if (!x || !rd(x + 8, obj) || !obj)
        return 0;
    const uintptr_t a = slot_of(obj, t1);
    uintptr_t c = 0;
    if (!a || !rd(a + 0x18, c) || !c)
        return 0;
    uint8_t i = 0xFF;
    if (!rd(c + 0xC0 + t2, i) || i == 0xFF)
        return 0;
    uintptr_t s = 0;
    if (!rd(c + 0x10 + size_t(i) * 8, s))
        return 0;
    return s;
}
std::vector<Dof> dofs_of(uintptr_t s)
{
    std::vector<Dof> out;
    uintptr_t list = 0, frame = 0;
    uint32_t n = 0;
    if (!s || !rd(s + 0x20, list) || !rd(s + 0x50, n) || n == 0 || n > 50000)
        return out;
    rd(s + 0x68, frame);
    for (uint32_t k = 0; k < n; ++k) {
        uint32_t id = 0, ty = 0;
        uint16_t slot = 0;
        if (!rd(list + k * 12, id) || !rd(list + k * 12 + 4, ty) || !rd(list + k * 12 + 0xA, slot))
            break;
        if (ty != DOF_BODY)
            continue;
        Dof d{id, ty, 0.f, false};
        if (frame)
            d.has = rd(frame + size_t(slot) * 4, d.value) && std::isfinite(d.value);
        out.push_back(d);
    }
    return out;
}
void set_param(uintptr_t s, uint32_t id, float v)
{
    g_wc.body.fetch_add(1, std::memory_order_relaxed);
    auto f = reinterpret_cast<void (*)(uintptr_t, uint32_t, float)>(g_base + S_SET_FLOAT_PARAM.rva);
    f(s, id, v);
}
uintptr_t real_player_ptr()
{
    uintptr_t p = 0;
    rd(g_base + RVA_PLAYER_PED, p);
    return p;
}
uintptr_t player_ptr()
{
    if (g_subj.on && g_subj.ptr)
        return g_subj.ptr;
    return real_player_ptr();
}

// ------------------------------------------------------------------------------------------------
// A hidden copy of the person to read her look from. The script-program task token, task pin/unpin,
// strong-handle resolve and ped-pool walk follow VISE vise-menu scarlett_runtime.cpp (MIT,
// copyright letilav0; attributed there to ACDevkit/Kerosene and ACDevkit/ViceHook).
// ------------------------------------------------------------------------------------------------
bool g_spawn_ok = false;
struct alignas(16) AlignedHandle {
    uint64_t lo = 0, hi = 0;
};
struct RawPool {
    uintptr_t storage;
    uint32_t stride;
    uint32_t capacity;
    uint32_t used;
    uint32_t reserved;
    uintptr_t pages;
    uint64_t free_head;
    uintptr_t slots;
    uint32_t mask;
    uint32_t padding;
};
static_assert(sizeof(RawPool) == 0x38);

bool readable(uintptr_t a, size_t n)
{
    if (a < 0x10000 || !n)
        return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(a), &mbi, sizeof mbi) || mbi.State != MEM_COMMIT ||
        (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    return a + n <= reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
}
bool in_image(uintptr_t a) { return a >= g_base && a < g_base + IMAGE_SIZE_1021; }

uintptr_t tls_block(int slot)
{
    if (slot < 0 || slot >= 128)
        return 0;
    const uintptr_t arr = static_cast<uintptr_t>(__readgsqword(0x58));
    uintptr_t b = 0;
    if (arr < 0x10000 || !rd(arr + size_t(slot) * 8, b) || b < 0x10000)
        return 0;
    return b;
}
uintptr_t call_getter(uintptr_t fn, uintptr_t ctx)
{
    __try {
        return reinterpret_cast<uintptr_t (*)(uintptr_t)>(fn)(ctx);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
// The script program running this tick (its task-type table gives the ped task token).
uintptr_t program_at(int slot)
{
    const uintptr_t b = tls_block(slot);
    uintptr_t ctx = 0, fb = 0, cf = 0, vt = 0, fn4 = 0;
    if (!b || !rd(b + 0x1478, ctx) || ctx < 0x10000)
        return 0;
    if (!rd(ctx + 0x40, fb) || !rd(ctx + 0x48, cf) || fb < 0x10000 || cf < fb)
        return 0;
    if (!rd(ctx, vt) || !in_image(vt) || !rd(vt + 0x20, fn4) || !in_image(fn4))
        return 0;
    const uintptr_t prog = call_getter(fn4, ctx);
    uint32_t count = 0;
    uintptr_t tab = 0;
    if (prog < 0x10000 || !rd(prog + 0x144, count) || count == 0 || count > 64 || !rd(prog + 0x148, tab) || !readable(tab, 24))
        return 0;
    return prog;
}
int g_tls_slot = -1;
uintptr_t current_program(int& slot)
{
    if (g_tls_slot >= 0)
        if (const uintptr_t p = program_at(g_tls_slot)) {
            slot = g_tls_slot;
            return p;
        }
    for (int k = 0; k < 128; ++k)
        if (const uintptr_t p = program_at(k)) {
            g_tls_slot = slot = k;
            return p;
        }
    slot = -1;
    return 0;
}
uintptr_t g_last_prog = 0;
uint32_t task_token(uint64_t type_hash, int& slot)
{
    const uintptr_t prog = current_program(slot);
    g_last_prog = prog;
    uintptr_t tab = 0;
    uint32_t count = 0;
    if (!prog || !rd(prog + 0x148, tab) || !rd(prog + 0x144, count))
        return 0;
    static uintptr_t cached_prog = 0;
    static uint32_t cached_token = 0;
    if (prog == cached_prog && cached_token)
        return cached_token;
    constexpr uint32_t STRIDE = 136;
    for (uint32_t i = 0; i < count && i < 64; ++i) {
        struct {
            uintptr_t mod;
            uint64_t reserved;
            uint32_t base_token, end_token;
        } e{};
        if (!rd(tab + i * 24ull, e) || e.mod < 0x10000 || e.end_token <= e.base_token || e.end_token - e.base_token > 200000)
            continue;
        uintptr_t recs = 0;
        if (!rd(e.mod + 0x30, recs) || recs < 0x10000)
            continue;
        for (uint32_t t = e.base_token; t < e.end_token; ++t) {
            uint64_t h = 0;
            if (!rd(recs + uint64_t(t - e.base_token) * STRIDE + 0x10, h))
                break;
            if (h == type_hash) {
                cached_prog = prog;
                cached_token = t;
                return t;
            }
        }
    }
    return 0;
}
bool task_pin(uint64_t holder[4], uintptr_t task)
{
    memset(holder, 0, 32);
    __try {
        reinterpret_cast<void (*)(void*, void*)>(g_base + S_TASK_PIN.rva)(holder, reinterpret_cast<void*>(task));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        memset(holder, 0, 32);
        return false;
    }
}
void task_unpin(uint64_t holder[4])
{
    __try {
        reinterpret_cast<void (*)(void*, void*)>(g_base + S_TASK_UNPIN.rva)(holder, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
uintptr_t strong_handle_target(int slot, uint32_t handle)
{
    const uintptr_t b = tls_block(slot >= 0 ? slot : g_tls_slot);
    uintptr_t heap = 0, slots = 0;
    uint32_t stride = 0;
    uint64_t tagged = 0;
    if (!b || !handle || !rd(b + 0x1470, heap) || heap < 0x10000 || !rd(heap + 0x1610, slots) || slots < 0x10000 ||
        !rd(heap + 0x161C, stride) || stride < 8 || stride > 0x1000)
        return 0;
    if (!rd(slots + uint64_t((handle >> 4) & 0xFFFFFF) * stride, tagged))
        return 0;
    return static_cast<uintptr_t>(tagged & 0x00FFFFFFFFFFFFFFull);
}

struct SpawnTask {
    uintptr_t prog = 0;  // the game script that spawned the ped (and owns it)
    uint32_t key = 0;    // that script thread's id (two threads can run one program); 0: not readable
    bool active = false;
    uint64_t holder[4] = {};
    uint32_t strong = 0;
    int slot = -1;
    double started = 0;
};
uint32_t cur_script_key(uintptr_t* thr_out);  // below: the running script thread's id
// Returns "" on success or why it could not start.
std::string spawn_ped(uint64_t model, vise::Vec3 pos, float heading_rad, SpawnTask& t)
{
    t = {};
    int slot = -1;
    const uint32_t token = task_token(PED_TASK_TYPE_HASH, slot);
    if (!token) {
        char b[64];
        snprintf(b, sizeof b, "no ped task token yet (tls slot %d)", slot);
        return b;
    }
    vise::NativeCall nc{};
    nc.push_u64(model);
    nc.push_vec3(pos);
    nc.push_f32(heading_rad);
    nc.push_u64(1);  // variant flag
    nc.push_u64(0);  // network object
    nc.push_u64(1);  // script host ped
    nc.push_u64(0);  // unread slot
    nc.push_u64(0);  // outfit: the model's default
    nc.push_u64(static_cast<uint32_t>(-15793149));
    nc.push_u64(1);  // ground height offset
    nc.push_u64(0);  // meta tags
    nc.push_u64(0);  // callback
    nc.push_u64(token);
    if (!call(nat::CREATE_PED_OUTFIT_VARIANT, nc))
        return "spawn call failed";
    const uintptr_t task = static_cast<uintptr_t>(nc.return_u64());
    if (!readable(task, 0x40)) {
        char b[64];
        snprintf(b, sizeof b, "bad task pointer %p", reinterpret_cast<void*>(task));
        return b;
    }
    if (!task_pin(t.holder, task) || !static_cast<uint32_t>(t.holder[0]))
        return "could not pin the spawn task";
    t.strong = static_cast<uint32_t>(t.holder[0]);
    t.slot = slot;
    t.prog = g_last_prog;
    t.key = cur_script_key(nullptr);
    t.active = true;
    t.started = g_now;
    return {};
}
// 0 = still running, 1 = done (out has the ped), -1 = failed / refused / timed out.
int spawn_poll(SpawnTask& t, vise::NativeHandle& out, double timeout)
{
    out = {};
    if (!t.active)
        return -1;
    const uintptr_t at = strong_handle_target(t.slot, t.strong);
    uint64_t q[8] = {};
    if (readable(at, sizeof q) && safe_read(at, q, sizeof q)) {
        const uint32_t status = static_cast<uint32_t>((q[2] >> 16) & 0xFF);
        if (status >= 5) {
            task_unpin(t.holder);
            t.active = false;
            if (status != 5 || q[4] != 0) {
                logf("spawn refused: status %u, error %llx", status, (unsigned long long)q[4]);
                return -1;
            }
            out = {q[5], q[6]};
            return out.valid() ? 1 : -1;
        }
    }
    if (g_now - t.started > timeout) {
        logf("preview: timed out after %.1f s (status %u, result %llx)", timeout, unsigned((q[2] >> 16) & 255), (unsigned long long)q[4]);
        t.active = false;  // never unpin a running task
        return -1;
    }
    return 0;
}

vise::NativeHandle entity_guid(uintptr_t ent)
{
    alignas(16) vise::NativeHandle out{};
    __try {
        reinterpret_cast<void (*)(void*, vise::NativeHandle*, int)>(g_base + S_ENTITY_TO_GUID.rva)(reinterpret_cast<void*>(ent), &out, 2);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return {};
    }
    return out;
}
bool exists(vise::NativeHandle h)
{
    vise::NativeCall nc{};
    nc.push_handle(h);
    return h.valid() && call(nat::DOES_ENTITY_EXIST, nc) && nc.return_bool();
}
// Peds of a model or several models, visited in pool order.
template<class Visit>
void visit_ped_pool(Visit visit)
{
    uintptr_t pp = 0;
    RawPool raw{};
    if (!rd(g_base + RVA_PED_POOL, pp) || pp < 0x10000 || !rd(pp, raw) || raw.storage < 0x10000 || raw.slots < 0x10000 ||
        raw.stride < 0x40 || raw.stride > 0x4000 || !raw.capacity || raw.capacity > 16384 || !raw.mask)
        return;
    std::vector<uint32_t> st(raw.capacity);
    if (!readable(raw.slots, st.size() * 4) || !safe_read(raw.slots, st.data(), st.size() * 4))
        return;
    for (size_t i = 0; i < st.size(); ++i) {
        if ((st[i] & raw.mask) != raw.mask)
            continue;
        const uintptr_t p = raw.storage + i * raw.stride;
        uintptr_t arch = 0;
        uint64_t m = 0;
        if (!rd(p + 0x20, arch) || arch < 0x10000 || !rd(arch + 0x60, m))
            continue;
        visit(raw, i, st[i], p, m);
    }
}
using ModelPeds = std::vector<std::pair<uintptr_t, vise::NativeHandle>>;
void add_model_ped(ModelPeds& out, uintptr_t p, vise::NativeHandle skip)
{
    const auto g = entity_guid(p);
    if (g.valid() && !(g.lo == skip.lo && g.hi == skip.hi) && exists(g))
        out.emplace_back(p, g);
}
ModelPeds peds_of_model(uint64_t model, vise::NativeHandle skip)
{
    ModelPeds out;
    visit_ped_pool([&](const RawPool&, size_t, uint32_t, uintptr_t p, uint64_t m) {
        if (m == model)
            add_model_ped(out, p, skip);
    });
    return out;
}
uintptr_t ped_ptr_of(vise::NativeHandle h, uint64_t model)
{
    for (auto& [p, g] : peds_of_model(model, {}))
        if (g.lo == h.lo && g.hi == h.hi)
            return p;
    return 0;
}
// Any ped by its handle (a walk through the ped pool: not for every tick).
uintptr_t ped_ptr_by_handle(vise::NativeHandle h)
{
    uintptr_t pp = 0;
    RawPool raw{};
    if (!h.valid() || !rd(g_base + RVA_PED_POOL, pp) || pp < 0x10000 || !rd(pp, raw) || raw.storage < 0x10000 || raw.slots < 0x10000 ||
        raw.stride < 0x40 || raw.stride > 0x4000 || !raw.capacity || raw.capacity > 16384 || !raw.mask)
        return 0;
    std::vector<uint32_t> st(raw.capacity);
    if (!readable(raw.slots, st.size() * 4) || !safe_read(raw.slots, st.data(), st.size() * 4))
        return 0;
    for (size_t i = 0; i < st.size(); ++i) {
        if ((st[i] & raw.mask) != raw.mask)
            continue;
        const uintptr_t p = raw.storage + i * raw.stride;
        uintptr_t arch = 0;
        if (!rd(p + 0x20, arch) || arch < 0x10000)
            continue;
        const auto g = entity_guid(p);
        if (g.lo == h.lo && g.hi == h.hi)
            return p;
    }
    return 0;
}
vise::Vec3 coords_of(vise::NativeHandle h)
{
    vise::NativeCall nc{};
    nc.push_handle(h);
    nc.push_bool(true);
    return call(nat::GET_ENTITY_COORDS, nc) ? nc.return_vec3() : vise::Vec3{};
}
void ent_call(uint64_t hash, vise::NativeHandle h, int a, int b = -1)
{
    vise::NativeCall nc{};
    nc.push_handle(h);
    nc.push_bool(a != 0);
    if (b >= 0)
        nc.push_bool(b != 0);
    call(hash, nc);
}
void hide_ped(vise::NativeHandle h)
{
    // no SET_ENTITY_AS_MISSION_ENTITY: a ped made by a script task already belongs to that script,
    // and the call faulted (null read in core 0x01852BB0) and crashed the game on 0.4.0
    ent_call(nat::FREEZE_ENTITY_POSITION, h, 1);
    ent_call(nat::SET_ENTITY_VISIBLE_REAL, h, 0, 0);
    ent_call(nat::SET_ENTITY_COMPLETELY_DISABLE_COL, h, 0, 1);
    ent_call(nat::SET_ENTITY_INVINCIBLE, h, 1);
}
// Natives on our spawned ped only run while VISE ticks inside the script that spawned it: from
// any other script the game has no script handler for it and SET_ENTITY_AS_MISSION_ENTITY /
// DELETE_PED read a null pointer (0.4.0 crash, 2026-12-06).
bool in_owner_script(uintptr_t owner)
{
    int slot = -1;
    return owner && current_program(slot) == owner;
}
// The id the game files a person's hide under. ENTITY::SET_ENTITY_VISIBLE on a person (game code 0x3C259A0) keeps
// hides as a list of requests, one per asking script (0x1A33B30 adds, 0x1171240 takes back), keyed by the running
// script thread's id as 0x4F61E80 reads it: [[game TLS block + 0x1478] + 8] + 0x348, or 0 outside any script. A show
// only takes back the hide filed under its own script's id (log 12-08 22:36: Jason unseen 70 s after F5).
const Site S_SCRIPT_KEY{0x04F61E80, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8D, 0x7C, 0x24, 0x2C, 0x48, 0x89, 0xCE, 0x48}};
int g_script_key_fn = -1;  // the game's own routine is used when it is what this build expects
uint32_t script_key_game()
{
    uint32_t k = 0;
    __try {
        reinterpret_cast<void (*)(uint32_t*)>(g_base + S_SCRIPT_KEY.rva)(&k);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_script_key_fn = 0;
        return 0;
    }
    return k;
}
uint32_t cur_script_key(uintptr_t* thr_out = nullptr)
{
    if (thr_out)
        *thr_out = 0;
    if (g_script_key_fn < 0)
        g_script_key_fn = site_ok(S_SCRIPT_KEY) ? 1 : 0;
    if (g_script_key_fn == 1) {  // the very routine the game files a hide with (its id after the game's own checks)
        const uint32_t k = script_key_game();
        if (g_script_key_fn == 1)
            return k;
    }
    int slot = -1;
    if (!current_program(slot) || slot < 0)  // the game's script block sits in another slot under the emulator (24 on
        return 0;                            // 12-08); the slot the program was found in is the game's own
    const uintptr_t b = tls_block(slot);
    uintptr_t ctx = 0, thr = 0;
    uint32_t id = 0;
    if (!b || !rd(b + 0x1478, ctx) || ctx < 0x10000)
        return 0;
    if (!rd(ctx + 8, thr) || thr < 0x10000 || !rd(thr + 0x348, id))
        return 0;
    if (thr_out)
        *thr_out = thr;
    return id;
}
// How often each game script hosts our tick. A hidden copy can only be touched from the script that made it,
// so it is made from a script that runs often: one that runs rarely kept a swap waiting up to 7 s (log 12-08).
struct ProgStat {
    uintptr_t prog;
    int n;
    float rate;
    bool can;  // it can make a ped (it has the ped task type)
};
std::vector<ProgStat> g_progs;
double g_prog_win = 0;
float g_prog_best = 0, g_prog_cur = 0;
bool g_prog_can = false;
void prog_note()
{
    int slot = -1;
    const uintptr_t p = current_program(slot);
    g_prog_cur = 0;
    g_prog_can = false;
    if (p) {
        auto it = std::find_if(g_progs.begin(), g_progs.end(), [&](const ProgStat& q) { return q.prog == p; });
        if (it == g_progs.end() && g_progs.size() < 128) {
            g_progs.push_back({p, 0, -1.f, false});
            it = g_progs.end() - 1;
        }
        if (it != g_progs.end()) {
            ++it->n;
            int sl = -1;
            it->can = task_token(PED_TASK_TYPE_HASH, sl) != 0;
            g_prog_cur = it->rate;
            g_prog_can = it->can;
        }
    }
    const double w = g_now - g_prog_win;
    if (w >= 3.0) {
        g_prog_best = 0;
        for (auto& q : g_progs) {
            const float r = static_cast<float>(q.n / w);
            q.rate = q.rate < 0 ? r : 0.5f * q.rate + 0.5f * r;
            q.n = 0;
            if (q.can)
                g_prog_best = std::max(g_prog_best, q.rate);
        }
        g_progs.erase(std::remove_if(g_progs.begin(), g_progs.end(), [](const ProgStat& q) { return q.rate < 0.01f; }), g_progs.end());
        g_prog_win = g_now;
    }
}
std::string prog_text()
{
    std::string l;
    auto v = g_progs;
    std::sort(v.begin(), v.end(), [](const ProgStat& a, const ProgStat& b) { return a.rate > b.rate; });
    for (size_t i = 0; i < v.size() && i < 14; ++i) {
        char b[48];
        snprintf(b, sizeof b, "%.1f%s ", v[i].rate, v[i].can ? "*" : "");
        l += b;
    }
    return l;
}
// The script hosting this tick can make a ped and is among those of that kind that run most often.
bool prog_frequent() { return g_prog_can && (g_prog_best <= 0 || g_prog_cur >= 0.6f * g_prog_best); }
void delete_ped(vise::NativeHandle& h)
{
    if (!exists(h)) {
        h = {};
        return;
    }
    AlignedHandle a{h.lo, h.hi};
    vise::NativeCall nc{};
    nc.push_u64(reinterpret_cast<uint64_t>(&a));
    call(nat::DELETE_PED, nc);
    h = {};
}
// The same, checked: true once the ped is gone. The game deletes a ped only for the script it belongs to and does
// nothing for any other caller, so the handle is kept for another try while the ped is still there.
bool delete_ped_checked(vise::NativeHandle& h)
{
    if (!exists(h)) {
        h = {};
        return true;
    }
    const vise::NativeHandle was = h;
    AlignedHandle a{h.lo, h.hi};
    vise::NativeCall nc{};
    nc.push_u64(reinterpret_cast<uint64_t>(&a));
    call(nat::DELETE_PED, nc);
    if (exists(was))
        return false;
    h = {};
    return true;
}
bool coll_capture_appearance(uint32_t c, vise::NativeHandle ped)
{
    vise::NativeCall nc{};
    nc.push_handle(ped);
    nc.push_u32(c);
    return call(nat::COPY_APPEARANCE_OF_PED_TO_COLL, nc) && nc.return_bool();
}

// ------------------------------------------------------------------------------------------------
// Item classes from the Z-ROX tables
// ------------------------------------------------------------------------------------------------
template <size_t N>
bool in(const uint32_t (&a)[N], uint32_t h)
{
    return std::binary_search(a, a + N, h);
}
bool is_wearable(uint32_t h) { return in(zt::WARDROBE, h) || in(zt::CLOTHING, h); }
bool is_body_mesh(uint32_t h) { return in(zt::BODY_UPPER, h) || in(zt::BODY_LOWER, h); }
bool is_known_identity(uint32_t h)
{
    return in(zt::APPEAR, h) || in(zt::HEADS, h) || is_body_mesh(h) || in(zt::BARE_LAYERS, h) || in(zt::PUBIC, h);
}
std::string flags_of(uint32_t h)
{
    std::string f;
    if (in(zt::WARDROBE, h)) f += 'W';
    if (in(zt::CLOTHING, h)) f += 'C';
    if (in(zt::APPEAR, h)) f += 'A';
    if (in(zt::HEADS, h)) f += 'H';
    if (in(zt::BODY_UPPER, h)) f += 'U';
    if (in(zt::BODY_LOWER, h)) f += 'L';
    if (in(zt::BARE_LAYERS, h)) f += 'B';
    if (in(zt::PUBIC, h)) f += 'P';
    if (f.empty()) f = "?";
    return f;
}
std::string dump(const std::vector<Item>& v)
{
    std::string s;
    char b[64];
    for (const auto& i : v) {
        snprintf(b, sizeof b, "%08x:%08x[%s] ", i.h, i.v, flags_of(i.h).c_str());
        s += b;
    }
    return s;
}

// ------------------------------------------------------------------------------------------------
// Config
// ------------------------------------------------------------------------------------------------
struct Config {
#ifdef MODMEE_CHARACTER
    bool additem=true, additem_host=true, additem_host_joaat=true;
    std::string import_kit;
#endif
    bool picked = false;       // a person was picked at least once (the look switch needs one)
    bool picked_seen = false;  // the ini has the key
    bool enabled = false;      // false: Lucia stays herself (the default); true: she wears the chosen person's look
    bool body_meshes = true;   // take the person's plain body parts too (false: keep Lucia's)
    bool shape = true;         // copy the person's body controls
    bool frame = true;  // The person's frame size (height, limb length) instead of Lucia's smaller one
    bool skip_noise = true;    // leave out the person's layer that draws as noise outside Darner
    bool glasses = true;       // The person's sunglasses (off: her look without them)
    bool knee_fix = true;
    bool stand = true;         // a body taller than the character's own stands and walks on straight legs (jiggle.inc, hl_)
    bool keep_unknown = true;  // keep Lucia items that are in no table (eyes/teeth/skin or tagged clothes)
    int apply_mode = 1;        // 1 request + apply (the only one that sticks, 0.4.1), 0 force-apply native
    double period = 1.0;       // seconds between checks
    uint64_t src_model = 0x95460BFDB3907738ull;
    uint32_t src_kit = 0xD7C0CDFF;
    uint64_t player_model = 0; // 0: tell Lucia by the character played, not the model
    uint32_t character = PERSCHAR_LUCIA;
    int capture_shape = 0;     // bump to re-measure the person's body controls
    std::vector<Item> add;
    std::unordered_set<uint32_t> remove, keep, skip;
    // Lucia's stock hair style and hair colours: these are swapped for the person's. Any other look piece the
    // game puts on her (barber, salon, tattoo shop) is her player's choice and stays (custom_looks).
    std::unordered_set<uint32_t> stock{0x02b84ee7, 0xafa8b4c2, 0x18661102};
    bool custom_looks = true;
    // "Become someone": the person whose look is worn (0 = the built-in person, cs_mandy). Written by the menu.
    uint64_t source_model = 0;
    uint32_t source_kit = 0;
    bool source_clothes = false;  // with another person's look, hold their clothes on her too (off: her own wardrobe)
    uint64_t head_model = 0;      // "Head from": the head side of the look comes from this second person (0 = off)
    bool pad = true;              // the editor works with a pad (creator.inc cc_pad_*)
    std::string pad_open = "RB+RIGHT";  // the pad buttons that open and close the editor together ("off": none)
    // the editor's menu language (creator.inc ui_lang_*): a code with a plugins/modmee_language.<code>.tsv
    // next to the plugin, "en" for the built-in English text, "file" for the older plugins/modmee_language.tsv
    std::string language;
    bool language_seen = false;    // the ini has the key (without it the older single file still wins)
    int editor_vk = 0x74;               // the key that opens and closes the editor (editor_key=; F5 unless set)
    std::string editor_key = "F5";      // ... and its name for the help line
    bool dress_gate = true;       // dressgate.inc: the game's own outfits for the played one get the look and the set first
    bool look_unknown = false;    // lookfilter (wear_ui.inc look_off): 1 = a whole look carries every piece of its person, also those no table knows (as before 12-11)
    std::unordered_set<uint32_t> look_keep, look_drop;  // lookfilter: pieces or places (hex) that always / never go on with a look (look_keep=, look_drop=)
    bool look_clothes = true;     // A direct Look pick starts with the person's own body and outfit.
    bool f5_thread_release = true;  // FIX3 GUESS A: service the release on the opening thread
    bool f5_session_yield = true;   // FIX3 GUESS B: retain confirmed animation conflicts by model
    bool close_unfreeze = true;    // only if the same player was free at open
    bool pad_lock = true;         // #15: while the editor is open the game takes no control input from the player (the lock shops use; pad_lock=0: as before)
    int stock_cards = 2;
    bool f5_clean_cards = true;  // shared camera policy for clothed previews and card captures
    bool f5_lamp_tls = true;     // GUESS L1: read the camera thread's title TLS, not the runner's TLS
    bool f5_face_hold = true;    // GUESS F1: bridge brief missing-head reads during same-character editing
    int f5_slider_ms = 85;       // GUESS F2: coalesce rapid edits of an already applied shape, 0 disables
    bool f5_reveal = true;       // GUESS S1: allow the stand-in's first body pass to settle under the loading curtain
    bool f5_tryon_still = true;  // GUESS S2: keep the last game frame instead of switching between two poses
    bool f5_body_calm = true;    // GUESS S3: skip a repeated animation fight on the same character's stand-in
    int f5_card_gap_ms = 180;    // GUESS C2: minimum time between offscreen requests, including across groups (0 disables)
    bool view_cover = true;       // VIEWCOVER: while the card pictures are taken, a still frame of the editor's view covers the game (view_cover=0: as before)
    // SMOOTH-c (twin.inc): a second, unseen copy in the editor shows the look before while the copy changes (0: the one
    // copy alone, as before). twin_settle: seconds with no put-on before the copy is shown again (hair and cloth at
    // rest). twin_cap: seconds at most one cover lasts.
    int edit_twin = 0;  // 0 the one copy alone, 1 the twin copy, 2 no twin: the still view cover holds the view during a put-on
    double twin_settle = 0.5, twin_cap = 3.0;
    double close_hold = 1.5;      // SMOOTH: seconds at most the played one stays hidden after the editor closes, until what the close puts on him is on (close_hold=; 0: shown at once, as before)
    bool body_swap = false;       // bodyswap.inc: body_swap=1: a look of the other sex brings that person's own body (the game's own switch to it); off by default (12-11: Jason once left unhurtable after a swap)
    bool hair_hit = true;         // hairhit.inc: hair collides with the played character's own size; hair_hit=0 leaves the game's collision as it is
    bool face_only = false;       // "Face only from another person": only the donor's head/face slots change; hair, body and clothes stay Lucia's
};
Config g_cfg;
std::atomic<bool> g_knee_fix{true};  // animation jobs read this independently of ini reloads
constexpr uint64_t DEFAULT_SOURCE_MODEL = 0x95460BFDB3907738ull;  // cs_mandy
bool src_default() { return g_cfg.src_model == DEFAULT_SOURCE_MODEL; }
bool face_only_on() { return g_cfg.face_only && g_cfg.enabled; }
bool look_selected_meshes(uint32_t who) { return g_cfg.body_meshes && !(who == PERSCHAR_LUCIA && face_only_on()); }
int wd_sex_of_model(uint64_t m);  // wear_ui.inc: the people list's person of that model - 1 a woman, 2 a man, 0 not known
void wd_sex_sync();               // wear_ui.inc: the wardrobe set for the body the edited character shows now
uint32_t wd_slot(uint32_t h);                                                         // wear.inc: the place a piece of the game's takes on a body (0: not known)
std::vector<uint32_t> wd_places(uint32_t h);                                          // wear.inc: ... all of them (a kit: those of its parts)
bool wd_share_place(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b);  // wear.inc
int wd_kind_of(uint32_t h);     // wear.inc: the wardrobe kind of a worn piece (31: hair styles), by the catalog, its place, its appearance page
bool wd_shop_hair(uint32_t h);  // wear.inc: a hair style the game's barbers and salons sell
int look_off(uint32_t h, bool woman);  // wear_ui.inc (lookfilter): 0 a piece of a look's person goes on with the look; else why it stays off
bool look_places_known();              // wear_ui.inc: the places of the game's pieces are read (before that look_off lets pieces no table knows through)
int skin_mark(uint32_t h);             // wear_ui.inc (#6): 0, or the zone of a freckle, mole or age-spot skin layer (1 face, 2 upper body, 4 legs)
extern int g_cc_marks;                 // creator.inc (#6): the zones whose freckles and moles of a person's look stay off (the Body page)
// #6: the skin marks of a look's person left off this time (logged when the list changes)
void marks_note(const char* who, const std::string& off)
{
    static std::map<std::string, std::string> said;  // per character: the two look machines can both ask in one tick
    auto it = said.find(who);
    if (it != said.end() && it->second == off)
        return;
    said[who] = off;
    if (!off.empty())
        logf("look: freckles and moles are off (Body page) - the person's skin marks left off %s: %s", who, off.c_str());
}
// The look on Lucia is a man's: a look of the other sex brings its person's own clothes (hers are made for her own
// body), as with source_clothes; her own are kept for the way back (g_src_cloth).
bool src_cross()
{
    static uint64_t model = 0;
    static int sex = 0;
    static double at = -1e9;
    if (g_cfg.face_only) return false;
    const uint64_t m = g_cfg.src_model ? g_cfg.src_model : DEFAULT_SOURCE_MODEL;
    if (m != model || (!sex && g_now - at > 1.0))
        model = m, sex = wd_sex_of_model(m), at = g_now;
    return g_cfg.enabled && sex == 2;
}
// A full pick is scoped to a validated source and to the character in
// the editor. The wardrobe remains free to change after the outfit lands.
bool full_pick(uint32_t who, uint64_t source);
bool full_pending(uint32_t who);
void full_target(uint32_t who, uint64_t source);
bool src_clothes() { return !g_cfg.face_only && (g_cfg.source_clothes || src_cross()) && !src_default(); }
bool ol_clothing(uint32_t h);  // other_look.inc: clothing, also pieces that are in no table
// A person's clothing piece that stays off her: her clothes are the game wardrobe's, as with any played character.
bool src_cloth_off(uint32_t h) { return !src_default() && !src_clothes() && ol_clothing(h); }
int g_custom_menu = -1;  // -1: as in the .ini; 0/1: chosen in the menu
std::unordered_set<uint32_t> g_nostick, g_stuck;  // wanted items the game never shows, unwanted ones it keeps
FILETIME g_cfg_time{};
double g_cfg_check = -10;

std::string trim(std::string s)
{
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
        return {};
    const auto b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
uint64_t parse_hex(const std::string& s)
{
    return std::strtoull(s.c_str(), nullptr, 16);
}
template <class F>
void each_token(const std::string& v, F f)
{
    std::string cur;
    for (char ch : v + ",") {
        if (ch == ',' || ch == ' ' || ch == ';') {
            cur = trim(cur);
            if (!cur.empty())
                f(cur);
            cur.clear();
        } else
            cur += ch;
    }
}

// editor_key= in the .ini: the key that opens and closes the editor, as a name (F1 to F24, INSERT, HOME, END, PAUSE,
// SCROLLLOCK) or a virtual-key code (0x7A, or 122). Not taken: the keys the editor reads itself while it is open
// (arrows, Enter, Esc, Delete, Backspace, PgUp/PgDn, Ctrl, Shift), the keys its search box types (letters, digits,
// the number pad's digits, space, minus, apostrophe, full stop), Alt, Tab, Caps Lock, the Windows keys and the mouse
// buttons - with one of those the key would do two things at once, which is what the setting is there to end. F4 is
// not taken either: the trainer menu opens on it. A value with a minus sign in front is no key (-122 is not 122).
bool editor_key_parse(const std::string& v, int& vk, std::string& name)
{
    std::string u;
    for (const char ch : v)
        if (ch != ' ' && ch != '\t' && ch != '_' && ch != '-')
            u += static_cast<char>(toupper(static_cast<unsigned char>(ch)));
        else if (ch == '-' && u.empty())
            return false;
    if (u.empty())
        return false;
    static const struct {
        const char* word;
        int vk;
        const char* name;
    } named[] = {{"INSERT", 0x2D, "Insert"}, {"INS", 0x2D, "Insert"}, {"HOME", 0x24, "Home"}, {"END", 0x23, "End"}, {"PAUSE", 0x13, "Pause"},
                 {"SCROLLLOCK", 0x91, "Scroll Lock"}, {"SCROLL", 0x91, "Scroll Lock"}};
    int k = 0;
    const auto digits = [](const std::string& t, bool hex) {
        if (t.empty() || t.size() > 4)
            return false;
        for (const char ch : t)
            if (!(hex ? isxdigit(static_cast<unsigned char>(ch)) : isdigit(static_cast<unsigned char>(ch))))
                return false;
        return true;
    };
    if (u[0] == 'F' && digits(u.substr(1), false)) {  // F1 to F24
        const int n = atoi(u.c_str() + 1);
        if (n < 1 || n > 24)
            return false;
        k = 0x70 + n - 1;
    } else if (u.rfind("0X", 0) == 0 && digits(u.substr(2), true)) {
        k = static_cast<int>(strtol(u.c_str() + 2, nullptr, 16));
    } else if (digits(u, false)) {
        k = atoi(u.c_str());
    } else {
        for (const auto& n : named)
            if (u == n.word)
                k = n.vk;
    }
    const bool taken = k < 0x07 || k > 0xFE || k == 0x08 || k == 0x09 || k == 0x0D || (k >= 0x10 && k <= 0x12) || k == 0x14 || k == 0x1B || (k >= 0x20 && k <= 0x22) ||
                       (k >= 0x25 && k <= 0x28) || k == 0x2E || (k >= 0x30 && k <= 0x39) || (k >= 0x41 && k <= 0x5C) || (k >= 0x60 && k <= 0x69) ||
                       (k >= 0xA0 && k <= 0xA5) || k == 0xBD || k == 0xBE || k == 0xDE || k == 0x73;  // (0x73: F4, the trainer menu's)
    if (taken)
        return false;
    vk = k;
    char b[24];
    if (k >= 0x70 && k <= 0x87)
        snprintf(b, sizeof b, "F%d", k - 0x70 + 1);
    else
        snprintf(b, sizeof b, "key 0x%02X", k);
    name = b;
    for (const auto& n : named)
        if (k == n.vk)
            name = n.name;
    return true;
}

const char* DEFAULT_INI =
    "# " MM_NAME ".ini - read again whenever it changes (no restart needed)\n"
    "# 0: Lucia stays herself. 1: she wears the look of the person chosen in the menu or in the editor\n"
    "enabled=0\n"
    "# 1: with enabled=1, take only the person's head/face slots; hair, body, size and clothes stay Lucia's\n"
    "face_only=0\n"
    "# take the person's plain body parts (arms, torso, legs) too; 0 keeps Lucia's\n"
    "body_meshes=1\n"
    "# copy the person's body controls (shape, weight, height ...)\n"
    "shape=1\n"
    "# the person's frame size (height, limb length) instead of Lucia's smaller one\n"
    "# 1: match the knee bend of loose clothes to taller legs. 0: leave cloth rotations alone.\n"
    "knee_fix=1\n"
    "frame=1\n"
    "# leave out the person's skin layer bdee046e (draws as noise outside Darner)\n"
    "skip_noise=1\n"
    "# keep Lucia items that are in no table (log shows them as [?])\n"
    "keep_unknown=1\n"
    "# 0 = force-apply (with overlays, plain if refused), 1 = request + apply, 2 = plain force-apply only\n"
    "apply_mode=1\n"
    "period=1.0\n"
    "# bump this number to measure the person's body controls again\n"
    "capture_shape=0\n"
    "# hex lists: add=hash[:variant],...  remove=hash,...  keep=hash,...  skip=hash,... (items of the look to leave out)\n"
    "# 1: haircuts, hair colours, make-up, nails, tattoos ... chosen in the game's shops stay on her;\n"
    "#    the person's own piece of the same kind steps aside. 0: always the person's own look, shop choices are undone\n"
    "custom_looks=1\n"
    "# 1: when the game dresses the played one itself (a shop, the wardrobe, a bed, a cut), the look and the wardrobe set\n"
    "#    go on with its outfit at once; the game's new clothes stay. 0: they are put right a moment later, as before\n"
    "dress_gate=1\n"
    "# Keep the editor camera on your character. Offscreen pictures only. No window captures or still covers.\n"
    "# stock_cards: 0 off, 1 after captured pictures, 2 first and skip capture for pictured pieces\n"
    "stock_cards=2\n"
    "f5_clean_cards=1\n"
    "f5_lamp_tls=1\n"
    "f5_face_hold=1\n"
    "f5_slider_ms=85\n"
    "f5_reveal=1\n"
    "# With edit_twin=1 and view_cover=1, avoid switching copies during a try-on. 0 keeps the live twin.\n"
    "f5_tryon_still=1\n"
    "f5_body_calm=1\n"
    "f5_card_gap_ms=180\n"
    "# Cover outfit changes and legacy camera moves with a still of the editor.\n"
    "view_cover=1\n"
    "# 1: while the editor is open the game takes no controls from you (the pad no longer walks, jumps or opens the\n"
    "#    phone), as in the game's own shops. 0: the game still gets the pad's buttons the editor does not use, as before\n"
    "f5_thread_release=1\n"
    "f5_session_yield=1\n"
    "close_unfreeze=1\n"
    "pad_lock=1\n"
    "# the key that opens and closes the editor: a name (F1 to F24, INSERT, HOME, END, PAUSE, SCROLLLOCK) or a\n"
    "# virtual-key code such as 0x7A. Keys the editor uses itself or that type in its search box are not taken, nor is\n"
    "# F4, the trainer menu's key (F5 then)\n"
    "editor_key=F5\n"
    "# the editor's menu language: en = the built-in English text, or the code of a language pack next to the\n"
    "# plugin (plugins/modmee_language.<code>.tsv). \"file\" is the older plugins/modmee_language.tsv, which is\n"
    "# what the editor picks on its own while this line is left out. Settings > Language writes it.\n"
    "# language=en\n"
    "# Lucia's stock hair style and hair colours (hex): wearing these means \"no choice made\" = the person's hair\n"
    "stock=02b84ee7,afa8b4c2,18661102\n"
    "add=\n"
    "remove=\n"
    "keep=\n"
    "skip=\n";

extern "C" void mm_tc_block(bool block);
void load_cfg(bool force)
{
    const auto path = g_dir / MM_BASE L".ini";
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) {
        if (FILE* f = _wfopen(path.c_str(), L"wb")) {
            fputs(DEFAULT_INI, f);
            fclose(f);
        }
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa))
            return;
    }
    if (!force && CompareFileTime(&fa.ftLastWriteTime, &g_cfg_time) == 0)
        return;
    g_cfg_time = fa.ftLastWriteTime;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f)
        return;
    Config c;
    std::string bad_key;  // an editor_key= that cannot be used
    char line[8192];
    while (fgets(line, sizeof line, f)) {
        std::string l = trim(line);
        if (l.empty() || l[0] == '#' || l[0] == ';' || l[0] == '[')
            continue;
        const auto eq = l.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string k = trim(l.substr(0, eq)), v = trim(l.substr(eq + 1));
        const bool on = v == "1" || v == "true" || v == "on" || v == "yes";
        if (k == "enabled") c.enabled = on;
        else if (k == "picked") c.picked = on, c.picked_seen = true;
        else if (k == "body_meshes") c.body_meshes = on;
        else if (k == "shape") c.shape = on;
        else if (k == "frame") c.frame = on;
        else if (k == "skip_noise") c.skip_noise = on;
        else if (k == "keep_unknown") c.keep_unknown = on;
        else if (k == "glasses") c.glasses = on;
        else if (k == "knee_fix") c.knee_fix = on;
        else if (k == "stand") c.stand = on;
        else if (k == "apply_mode") c.apply_mode = atoi(v.c_str());
        else if (k == "period") c.period = std::max(0.25, atof(v.c_str()));
        else if (k == "capture_shape") c.capture_shape = atoi(v.c_str());
        else if (k == "mandy_model") c.src_model = parse_hex(v);
        else if (k == "mandy_kit") c.src_kit = static_cast<uint32_t>(parse_hex(v));
        else if (k == "player_model") c.player_model = parse_hex(v);
        else if (k == "character") c.character = static_cast<uint32_t>(parse_hex(v));
        else if (k == "add")
            each_token(v, [&](const std::string& t) {
                const auto co = t.find(':');
                Item it{static_cast<uint32_t>(parse_hex(t.substr(0, co))), co == std::string::npos ? 0u : static_cast<uint32_t>(parse_hex(t.substr(co + 1)))};
                if (it.h) c.add.push_back(it);
            });
        else if (k == "remove") each_token(v, [&](const std::string& t) { c.remove.insert(static_cast<uint32_t>(parse_hex(t))); });
        else if (k == "keep") each_token(v, [&](const std::string& t) { c.keep.insert(static_cast<uint32_t>(parse_hex(t))); });
        else if (k == "custom_looks") c.custom_looks = on;
        else if (k == "source_model") c.source_model = parse_hex(v);
        else if (k == "source_kit") c.source_kit = static_cast<uint32_t>(parse_hex(v));
        else if (k == "source_clothes") c.source_clothes = on;
        else if (k == "head_model") c.head_model = parse_hex(v);  // experimental: "Head from"
        else if (k == "face_only") c.face_only = on;
        else if (k == "pad") c.pad = on;
        else if (k == "pad_open") c.pad_open = v;
        else if (k == "language") c.language = v, c.language_seen = true;
        else if (k == "editor_key") {
            bad_key.clear();
            if (!v.empty() && !editor_key_parse(v, c.editor_vk, c.editor_key)) {
                bad_key = v.substr(0, 40);
                c.editor_vk = 0x74, c.editor_key = "F5";  // (an earlier line of the file may have set another)
            }
        }
        else if (k == "dress_gate") c.dress_gate = on;
        else if (k == "close_hold") c.close_hold = std::clamp(atof(v.c_str()), 0.0, 5.0);
        else if (k == "edit_twin") c.edit_twin = v == "2" ? 2 : (on ? 1 : 0);
        else if (k == "twin_settle") c.twin_settle = std::clamp(atof(v.c_str()), 0.1, 3.0);
        else if (k == "twin_cap") c.twin_cap = std::clamp(atof(v.c_str()), 0.5, 15.0);
        else if (k == "look_unknown") c.look_unknown = on;
        else if (k == "look_clothes") c.look_clothes = on;
        else if (k == "look_keep") each_token(v, [&](const std::string& t) { c.look_keep.insert(static_cast<uint32_t>(parse_hex(t))); });
        else if (k == "look_drop") each_token(v, [&](const std::string& t) { c.look_drop.insert(static_cast<uint32_t>(parse_hex(t))); });
        else if (k == "stock_cards") c.stock_cards = v == "2" ? 2 : v == "1" ? 1 : 0;
        else if (k == "f5_clean_cards") c.f5_clean_cards = on;
        else if (k == "f5_lamp_tls") c.f5_lamp_tls = on;
        else if (k == "f5_face_hold") c.f5_face_hold = on;
        else if (k == "f5_slider_ms") c.f5_slider_ms = std::clamp(atoi(v.c_str()), 0, 200);
        else if (k == "f5_reveal") c.f5_reveal = on;
        else if (k == "f5_tryon_still") c.f5_tryon_still = on;
        else if (k == "f5_body_calm") c.f5_body_calm = on;
        else if (k == "f5_card_gap_ms") c.f5_card_gap_ms = std::clamp(atoi(v.c_str()), 0, 1000);
        else if (k == "view_cover") c.view_cover = on;
        else if (k == "f5_thread_release") c.f5_thread_release = on;
        else if (k == "f5_session_yield") c.f5_session_yield = on;
        else if (k == "close_unfreeze") c.close_unfreeze = on;
        else if (k == "pad_lock") c.pad_lock = on;
        else if (k == "body_swap") c.body_swap = on;
        else if (k == "hair_hit") c.hair_hit = on;
        else if (k == "stock") {
            c.stock.clear();
            each_token(v, [&](const std::string& t) { c.stock.insert(static_cast<uint32_t>(parse_hex(t))); });
        }
        else if (k == "skip") each_token(v, [&](const std::string& t) { c.skip.insert(static_cast<uint32_t>(parse_hex(t))); });
    }
    fclose(f);
    if (!c.picked_seen && (c.enabled || c.source_model))
        c.picked = true;  // an install from before the key: its look stays as it is
    if (c.source_model) {
        c.src_model = c.source_model;
        if (c.source_kit)
            c.src_kit = c.source_kit;
    }
    g_knee_fix.store(c.knee_fix);
    // F5CLEAN GUESS S2. In the 16:23:16.800..17.864 try-on the other body's face
    // dropped half a head, rose, then snapped back. Use the existing HWND-only still
    // mode from the start of the visit. Keep explicit single-body / no-cover choices.
    if (c.f5_tryon_still && c.view_cover && c.edit_twin == 1) {
        c.edit_twin = 2;
        logf("F5CLEAN try-on: edit_twin 1 -> 2 (single body)");
    }
    g_cfg = std::move(c);
    mm_tc_block(g_cfg.f5_clean_cards);
    if (g_cfg.f5_clean_cards && g_cfg.edit_twin == 2)
        g_cfg.edit_twin = 0;  // no window still and no swap to a different pose
    g_nostick.clear();
    g_stuck.clear();
    g_apply_mode_cfg = g_cfg.apply_mode;
    if (g_custom_menu >= 0)
        g_cfg.custom_looks = g_custom_menu != 0;  // the menu's choice wins over the file
    logf("config: enabled=%d body_meshes=%d shape=%d skip_noise=%d keep_unknown=%d apply_mode=%d period=%.2f capture_shape=%d add=%zu remove=%zu keep=%zu skip=%zu",
         g_cfg.enabled, g_cfg.body_meshes, g_cfg.shape, g_cfg.skip_noise, g_cfg.keep_unknown, g_cfg.apply_mode, g_cfg.period,
         g_cfg.capture_shape, g_cfg.add.size(), g_cfg.remove.size(), g_cfg.keep.size(), g_cfg.skip.size());
    logf("config: frame=%d glasses=%d stand=%d custom_looks=%d source_clothes=%d dress_gate=%d body_swap=%d hair_hit=%d face_only=%d pad=%d pad_open=%s editor_key=%s",
         g_cfg.frame, g_cfg.glasses, g_cfg.stand, g_cfg.custom_looks, g_cfg.source_clothes, g_cfg.dress_gate, g_cfg.body_swap, g_cfg.hair_hit, g_cfg.face_only,
         g_cfg.pad, g_cfg.pad_open.c_str(), g_cfg.editor_key.c_str());
    if (!bad_key.empty())
        logf("config: editor_key=%s cannot open the editor - F5 stays. Use F1 to F24, INSERT, HOME, END, PAUSE, SCROLLLOCK or a virtual-key code such as 0x7A; not a "
             "key the editor uses itself (arrows, Enter, Esc, Delete ...), one that types in its search box, or F4 (the trainer menu's)",
             bad_key.c_str());
}

// ------------------------------------------------------------------------------------------------
// State
// ------------------------------------------------------------------------------------------------
enum class Stage { Init, WaitModel, BuildSrc, Ready, Broken };
bool g_wear_tried = false;
uint32_t g_src_id = INVALID_MODEL_ID;
IdOut g_src_outfit{};
uint16_t g_wear_word = 0;
double g_wear_at0 = 0;
Stage g_stage = Stage::Init;
double g_next = 0, g_next_shape = 0, g_model_req_at = 0, g_spawn_ask_at = -1, g_settle_at = 0;
uintptr_t g_shape_hold = 0;  // player ped whose body is held at the person's values every frame
int g_build_tries = 0;
uint64_t g_lucia_model = 0, g_last_model = 0;
enum class Build { Find, WaitSpawn, Hide, Settle };
Build g_build = Build::Find;
SpawnTask g_spawn;
uintptr_t g_mped_owner = 0;     // script that owns g_mped (spawned by us)
vise::NativeHandle g_mped{};      // the person being read
bool g_mped_ours = false;          // spawned by us (deleted after reading)
double g_mped_at = 0;
int g_settle_n = 0, g_spawn_fails = 0;
std::vector<Item> g_last_cap;
std::vector<Item> g_src_items;        // The person's kit items
uint32_t g_hold = 0xFFFFFFFF;     // collection kept requested so the person's items stay in memory
std::vector<Item> g_lucia_orig;   // what Lucia wore before the first change (for enabled=0)
std::vector<std::pair<uint32_t, float>> g_lucia_dofs, g_src_dofs;
bool g_applied_once = false, g_was_enabled = false;
bool g_own_back_real = false;  // Lucia's own look went back on the editor's copy: the played Lucia's is still due (issue #14)
int g_fail_streak = 0;
bool g_shape_tried = false;
std::string g_last_want_dump;
// nopoll N3 (12-11): the wants of the last 30 s - a want that comes back (an A/B flip: with / without a piece) does
// not start the three tries again (it did: the count was reset on every change of the want text = re-dressed every
// 1.5 s for as long as the flip went on)
std::vector<std::pair<std::string, double>> g_want_recent;
int g_capture_done = 0;
// shape capture
enum class Cap { None, Wear, Wait, Restore };
Cap g_cap = Cap::None;
double g_cap_at = 0;
std::vector<Item> g_cap_saved;
// request-mode apply in flight
uint32_t g_pending = 0xFFFFFFFF;
bool g_dress_soft = false;  // a creator piece: a refusal is not "the person left memory"
vise::NativeHandle g_pending_ped{};  // the ped the pending look is for (never apply it to anyone else)
std::pair<uint64_t, uint64_t> g_pending_id{};
double g_pending_at = 0;
// The person's model + outfit are requested from whatever game script is running at the time; when that
// script ends (a new game's prologue does this a lot) the game lets her go and then refuses her
// items. Keep checking, ask again when she is gone, and never put a half look on anyone meanwhile.
bool contains(const std::vector<Item>& v, uint32_t h);
#include "story_body.inc"
bool story_ok(uint32_t who, const std::vector<Item>& items);
std::vector<Item> story_restore(uint32_t who, const std::vector<Item>& worn, const std::vector<Item>& app);
std::atomic<uint32_t> g_story_dresses{0};
uint32_t g_story_manual = 0;
void story_request(uint32_t who);
bool orig_due_for(uint32_t who);
std::vector<Item> reset_body(uint32_t who, const std::vector<Item>& worn, bool full);
bool gt_same_clothes(const std::vector<Item>& a, const std::vector<Item>& b);
std::vector<Item> g_pending_reset;
double g_keep_next = 0, g_lost_at = -1, g_refuse_log = -100;
int g_back_gen = 0;
// "Head from" (prototype): the head side of the look (head, hair, brows, lashes, make-up, teeth and the pieces of
// no known kind) comes from a second person, the body side (body parts, skin layers, body hair, nails, body
// tattoos, clothes) from the first. BOTH people are read with person_load, i.e. both go through the adults-only
// check every time; if either is refused there is no look at all (fail closed).
int appear_sub(uint32_t h);
uint64_t g_head_active = 0;
bool g_head_tried = false;
uint32_t g_head_id = INVALID_MODEL_ID;
IdOut g_head_outfit{};
uint16_t g_head_word = 0, g_old_head_word = 0;
double g_head_req_at = 0;
bool head_on() { return g_cfg.head_model && g_cfg.head_model != g_cfg.src_model; }
bool body_side(uint32_t h)
{
    if (is_body_mesh(h) || in(zt::BARE_LAYERS, h) || in(zt::PUBIC, h) || ol_clothing(h))
        return true;
    const int s = appear_sub(h);
    return s == 18 || s == 19 || (s >= 21 && s <= 43);
}
bool head_resident()
{
    if (!head_on())
        return true;
    return g_head_word ? model_outfit_loaded(g_head_id, g_head_outfit) : model_loaded(g_cfg.head_model);
}
// Asks the game for the head person's model with one of their outfits (their pieces are known to the game only
// while that is in memory) and says whether it is there.
bool head_step()
{
    if (!head_on())
        return true;
    if (!g_head_tried) {
        g_head_tried = true;
        g_head_word = 0;
        g_head_id = model_id_of(g_cfg.head_model);
        const auto outfits = model_outfits(g_cfg.head_model);
        if (g_wear_ok && g_head_id != INVALID_MODEL_ID && !outfits.empty() && model_outfit_id(g_head_id, outfits.front().first, g_head_outfit)) {
            g_head_word = request_model_wearing(g_head_id, g_head_outfit);
            if ((g_head_word & MODEL_REQUEST_INDEX_MASK) == 0)
                g_head_word = 0;
        }
        logf("head from: asked for model %016llx (id %06x, %zu outfits, request word %04x)", (unsigned long long)g_cfg.head_model, g_head_id,
             outfits.size(), g_head_word);
    }
    if (!g_head_word && g_now - g_head_req_at > 2.0) {
        request_model(g_cfg.head_model);
        g_head_req_at = g_now;
    }
    return head_resident();
}
bool src_resident()
{
    return (g_wear_word ? model_outfit_loaded(g_src_id, g_src_outfit) : model_loaded(g_cfg.src_model)) && head_resident();
}
void ask_for_src()
{
    if (head_on()) {
        if (g_head_word) {
            const uint16_t w = request_model_wearing(g_head_id, g_head_outfit);
            if (w & MODEL_REQUEST_INDEX_MASK)
                g_head_word = w;
        } else
            request_model(g_cfg.head_model);
    }
    if (g_wear_word) {
        const uint16_t w = request_model_wearing(g_src_id, g_src_outfit);
        if (w & MODEL_REQUEST_INDEX_MASK)
            g_wear_word = w;
    } else
        request_model(g_cfg.src_model);
    if (coll_valid(g_hold))
        internal_request(g_hold);
}
// (12-10) Looked for again ten times a second for the first 3 s (once a second before: at every switch to Lucia the
// game's scripts start over, the request for the person's model goes with them, and Lucia's own look showed for a whole
// second or two although the model was back at once - "back in memory after 1.0s" 21 times of 21 in the log).
bool src_lost_fresh() { return g_lost_at >= 0 && g_now - g_lost_at < 3.0; }
void src_gone(const char* why)
{
    static double asked = -100;
    const bool first = g_lost_at < 0;
    if (first) {
        g_lost_at = g_now;
        logf("the person's look left memory (%s) - asking for it again; no half looks meanwhile", why);
    }
    if (first || g_now - asked >= 0.5) {
        asked = g_now;
        ask_for_src();
    }
    g_keep_next = g_now + (src_lost_fresh() ? 0.1 : 1.0);
}
void keep_src()
{
    if (g_now < g_keep_next)
        return;
    g_keep_next = g_now + 1.0;
    if (!src_resident()) {
        src_gone("the script that asked for it ended");
        return;
    }
    if (g_lost_at >= 0) {
        logf("the person's look is back in memory after %.2fs", g_now - g_lost_at);
        g_lost_at = -1;
        // whatever "did not stick" while she was gone may stick now
        g_nostick.clear();
        g_stuck.clear();
        g_fail_streak = 0;
        g_last_want_dump.clear();
        g_want_recent.clear();
        ++g_back_gen;  // cutscene copies get fresh tries too
    }
}
// Puts the items in; returns how many of the person's items the game refused (0 = all in). bad_h: the refused pieces
// (a put-on with a wardrobe set in it that must go on whole tells wd_extra_refused of each, wear.inc).
void wd_extra_refused(uint32_t h);
int insert_items(uint32_t c, const std::vector<Item>& items, int* refused_all, std::string* ref, std::vector<uint32_t>* bad_h = nullptr)
{
    int refused = 0, all = 0;
    for (const auto& i : items)
        if (!coll_insert(c, i.h, i.v)) {
            ++all;
            if (bad_h)
                bad_h->push_back(i.h);
            if (contains(g_src_items, i.h))
                ++refused;
            if (ref) {
                char b[32];
                snprintf(b, sizeof b, "%08x:%08x ", i.h, i.v);
                *ref += b;
            }
        }
    if (refused_all)
        *refused_all = all;
    return refused;
}

// The built-in person's files keep their names; another person's look gets its own pair, named after the model.
std::filesystem::path src_file(const wchar_t* kind)
{
    if (src_default())
        return g_dir / (std::wstring(MM_SRC) + kind + L".txt");
    wchar_t b[96];
    swprintf(b, 96, MM_SRC L"%ls_%016llx.txt", kind, (unsigned long long)g_cfg.src_model);
    return g_dir / b;
}
std::filesystem::path shape_file() { return src_file(L"shape"); }

void save_shape()
{
    if (FILE* f = _wfopen(shape_file().c_str(), L"wb")) {
        for (auto& [id, v] : g_src_dofs)
            fprintf(f, "%08x %.6f\n", id, v);
        fclose(f);
    }
}
// Lucia's own body controls, read on a start where she did not yet wear the mod's look, and kept in a file:
// after a live reload the values on her are the look's, not hers.
const std::vector<std::pair<uint32_t, float>>* g_shape_base = &g_src_dofs;  // what do_shape holds: the look's, or Lucia's own
bool valid_story_controls(const std::vector<std::pair<uint32_t, float>>& values)
{
    return values.size() >= 20 && std::all_of(values.begin(), values.end(), [](auto const& x) { return std::isfinite(x.second); });
}
std::filesystem::path lucia_shape_file() { return g_dir / L"modmee_lucia_shape.txt"; }
void lucia_shape_save()
{
    if (FILE* f = _wfopen(lucia_shape_file().c_str(), L"wb")) {
        for (auto& [id, v] : g_lucia_dofs)
            fprintf(f, "%08x %.6f\n", id, v);
        fclose(f);
    }
}
bool lucia_shape_load()
{
    std::vector<std::pair<uint32_t, float>> r;
    if (FILE* f = _wfopen(lucia_shape_file().c_str(), L"rb")) {
        unsigned id;
        float v;
        while (fscanf(f, "%x %f", &id, &v) == 2 && r.size() < 2000)
            r.emplace_back(id, v);
        fclose(f);
    }
    if (!valid_story_controls(r))
        return false;
    g_lucia_dofs = std::move(r);
    logf("loaded %zu of Lucia's own body-control values from modmee_lucia_shape.txt", g_lucia_dofs.size());
    return true;
}
void load_shape()
{
    g_src_dofs.clear();
    if (FILE* f = _wfopen(shape_file().c_str(), L"rb")) {
        unsigned id;
        float v;
        while (fscanf(f, "%x %f", &id, &v) == 2)
            g_src_dofs.emplace_back(id, v);
        fclose(f);
    }
    if (!g_src_dofs.empty())
        logf("loaded %zu body-control values of the person from %ls", g_src_dofs.size(), shape_file().c_str());
}

std::vector<Item> capture(vise::NativeHandle ped)
{
    const uint32_t c = coll_new();
    if (!coll_valid(c))
        return {};
    std::vector<Item> v;
    if (coll_capture(c, ped))
        v = coll_items(c);
    coll_release(c);
    return v;
}

// -1 = the person's items were refused (she is not in memory): nothing applied, try again soon.
int g_dress_waited = 0;
double g_dress_at = -100;  // when the mod last dressed her itself
// #7 (kokhao1's log, 0.26.3 - unchanged up to 0.30.1): ONE piece of Rosebud's look (cs_rosebud, 477dca7a in variant 0, in a
// place no table knows) is never taken by the game. Every refusal was read as "the person left memory": 1896 rounds of
// "left memory" / "back in memory after 0.1 s" in 3.5 minutes, the look never went on, and every new pick of her read her
// again from a hidden copy. A refusal of the same few pieces of hers while she IS in memory is not her being gone: after
// that went on for 2 s (5 rounds or more) those pieces are left out of this look for the session, the log says which
// ("look: the game never takes ..."), and the rest of the look goes on. A refusal of most of her pieces, or one while
// she is out of memory, is still waited out as before (never a half look).
extern uint64_t g_src_active;  // (the model the look in use was read from; defined with the look's source below)
std::unordered_map<uint64_t, std::unordered_set<uint32_t>> g_never;  // look model -> pieces of it the game never takes
uint64_t never_model() { return g_src_active ? g_src_active : g_cfg.src_model; }
bool src_never(uint32_t h)
{
    const auto it = g_never.find(never_model());
    return it != g_never.end() && it->second.count(h);
}
// true: the pieces of hers in `bad` are given up on now (g_never) - dress again without them
bool never_learn(const std::vector<Item>& items, const std::vector<uint32_t>& bad)
{
    static std::string last;
    static int rounds = 0;
    static double first = 0, seen = -100;
    std::vector<uint32_t> hers;
    bool head = false;  // (a head is never given up on: without it the look is not on her at all)
    for (uint32_t h : bad)
        if (contains(g_src_items, h) && std::find(hers.begin(), hers.end(), h) == hers.end())
            hers.push_back(h), head |= story_body::essential(story_body::place(h)) || h == g_src_head;
    std::sort(hers.begin(), hers.end());
    std::string key;
    char b[16];
    for (uint32_t h : hers)
        snprintf(b, sizeof b, "%08x ", h), key += b;
    // a few of her pieces (at most 3, at most a quarter of the look), and she is in memory now
    if (hers.empty() || head || hers.size() > 3 || hers.size() * 4 > items.size() || !src_resident()) {
        last.clear(), rounds = 0;
        return false;
    }
    if (key != last || g_now - seen > 3.0)
        last = key, rounds = 0, first = g_now;
    seen = g_now;
    if (++rounds < 5 || g_now - first < 2.0)
        return false;
    auto& s = g_never[never_model()];
    for (uint32_t h : hers)
        s.insert(h);
    logf("look: the game never takes %sof this look (model %016llx) although the person is in memory (%d tries in %.1f s) - left out of it from now on, this session; the rest of the look goes on (#7)",
         key.c_str(), static_cast<unsigned long long>(never_model()), rounds, g_now - first);
    last.clear(), rounds = 0;
    return true;
}
bool dress(vise::NativeHandle ped, const std::vector<Item>& items, const char* why)
{
    g_wc.dress.fetch_add(1, std::memory_order_relaxed);
    g_dress_waited = 0;
    g_dress_at = g_now;
    const uint32_t c = coll_new();
    if (!coll_valid(c)) {
        logf("dress(%s): no free outfit collection", why);
        return false;
    }
    int refused = 0;
    std::string ref;
    std::vector<uint32_t> bad;
    if (insert_items(c, items, &refused, &ref, &bad) > 0) {
        coll_release(c);
        if (!g_dress_soft && never_learn(items, bad)) {  // #7: those pieces are never taken - the look goes on without them
            std::vector<Item> rest;
            for (const auto& i : items)
                if (!src_never(i.h))
                    rest.push_back(i);
            if (rest.size() < items.size())
                return dress(ped, rest, why);
        }
        g_dress_waited = 1;
        if (g_now - g_refuse_log > 10) {
            g_refuse_log = g_now;
            logf("dress(%s): the game refused %d items (%s) - the person is not in memory; waiting, not applying a half look", why, refused, ref.c_str());
        }
        if (g_dress_soft)
            logf("dress(%s): the game refused %d items (%s)", why, refused, ref.c_str());
        else
            src_gone("her items were refused");
        return false;
    }
    const auto got = coll_items(c);
    if (g_cfg.apply_mode == 1 && g_req_ok) {
        if (coll_valid(g_pending))
            coll_release(g_pending);
        internal_request(c);
        g_pending_reset.clear();
        g_pending = c;
        g_pending_ped = ped;
        g_pending_id = coll_request_id(c);
        g_pending_at = g_now;
        logf("dress(%s): %zu items (%d refused: %s), collection holds %zu; requested, waiting to apply", why, items.size(), refused, ref.c_str(), got.size());
        return true;
    }
    const bool ok = coll_force_apply(c, ped);
    coll_release(c);
    logf("dress(%s): %zu items (%d refused: %s), collection held %zu, force-apply=%d", why, items.size(), refused, ref.c_str(), got.size(), ok);
    return ok;
}

bool contains(const std::vector<Item>& v, uint32_t h)
{
    return std::any_of(v.begin(), v.end(), [&](const Item& i) { return i.h == h; });
}

// The Appearance sub-page of an item (zt::APPEAR_SUB, Z-ROX appearance data), -1: not an appearance item.
int appear_sub(uint32_t h)
{
    const auto* e = std::end(zt::APPEAR);
    const auto* it = std::lower_bound(std::begin(zt::APPEAR), e, h);
    return it != e && *it == h ? zt::APPEAR_SUB[it - std::begin(zt::APPEAR)] : -1;
}
// Sub-pages that belong to the face itself and always follow the person: eyebrows, eyelashes, teeth.
bool sub_is_face(int sub) { return sub == 7 || sub == 9 || sub == 44; }
// "Face only": the head and face slots of the person (not hair, skin layers, body, clothes or accessories).
uint32_t face_only_slot(uint32_t h)
{
    const uint32_t sl = wd_slot(h);
    if (sl == story_body::head || sl == story_body::face) return sl;
    if (in(zt::HEADS, h)) return story_body::head;
    return 0;
}
bool face_only_piece(uint32_t h) { return face_only_slot(h) != 0; }
// A look piece the player chose in the game (barber, salon, tattoo shop ...): an appearance item on Lucia
// that is neither her stock hair nor one of the person's own pieces.
bool is_custom_look(uint32_t h, int sub)
{
    return g_cfg.custom_looks && sub >= 0 && !sub_is_face(sub) && !g_cfg.stock.count(h);
}
// Look pieces of Lucia's own that are in no table (her barber's hair styles are): learned when the game takes
// one of the person's pieces off her and puts an unknown one on in the same moment. item -> sub-page. Kept in
// the "own" file so a choice survives a restart.
std::unordered_map<uint32_t, int> g_own;
// The same for pieces of no known kind (jewellery ...): item -> the piece of the person's it took the place of.
std::unordered_map<uint32_t, uint32_t> g_rep;
bool g_own_loaded = false;
std::filesystem::path own_file() { return g_dir / MM_BASE L"_own.txt"; }
void own_load()
{
    if (g_own_loaded)
        return;
    g_own_loaded = true;
    if (FILE* f = _wfopen(own_file().c_str(), L"rb")) {
        unsigned h = 0;
        int sub = 0;
        while (fscanf(f, "%x %d", &h, &sub) == 2) {
            unsigned m = 0;
            if (sub < 0) {
                if (fscanf(f, "%x", &m) == 1 && h && m)
                    g_rep[h] = m;
            } else if (h && sub < 46)
                g_own[h] = sub;
        }
        fclose(f);
        logf("own look pieces: %zu learned ones read", g_own.size() + g_rep.size());
    }
}
void own_save()
{
    if (FILE* f = _wfopen(own_file().c_str(), L"wb")) {
        for (const auto& [h, sub] : g_own)
            fprintf(f, "%08x %d\n", h, sub);
        for (const auto& [h, m] : g_rep)
            fprintf(f, "%08x -1 %08x\n", h, m);
        fclose(f);
    }
}
// The sub-page of a look piece: from the table, a cut of the game's barbers and salons, or learned.
// (Issue #8: the appearance table knows 9 of the 232 cuts the game's salons sell. Any other got no sub-page, so it
// was no choice of hers: the person's hair went on after it, and of two pieces in one place the game shows the later.)
int look_sub(uint32_t h)
{
    const int s = appear_sub(h);
    if (s >= 0)
        return s;
    if (wd_shop_hair(h))
        return 0;  // hair styles
    const auto it = g_own.find(h);
    return it == g_own.end() ? -1 : it->second;
}
// Pieces of a look used before (another person's): never "her own
// choice", they come off. Kept in the "old" file so a save made with that look is cleaned up as well.
std::unordered_set<uint32_t> g_old;
bool g_old_loaded = false;
void old_save()
{
    if (FILE* f = _wfopen((g_dir / MM_BASE L"_old.txt").c_str(), L"wb")) {
        for (uint32_t h : g_old)
            fprintf(f, "%08x\n", h);
        fclose(f);
    }
}
void old_load()
{
    if (g_old_loaded)
        return;
    g_old_loaded = true;
    if (FILE* f = _wfopen((g_dir / MM_BASE L"_old.txt").c_str(), L"rb")) {
        unsigned h = 0;
        while (fscanf(f, "%x", &h) == 1 && g_old.size() < 4000)
            g_old.insert(h);
        fclose(f);
    }
    if (!src_default())  // the built-in person's pieces are an earlier look now
        if (FILE* f = _wfopen((g_dir / MM_SRC L"look.txt").c_str(), L"rb")) {
            unsigned long long m = 0;
            float fr = 0;
            unsigned h = 0, x = 0;
            if (fscanf(f, "%llx %f", &m, &fr) == 2)
                while (fscanf(f, "%x %x", &h, &x) == 2)
                    if (!is_wearable(h))
                        g_old.insert(h);
            fclose(f);
        }
}
bool is_old(uint32_t h) { return g_old.count(h) && !contains(g_src_items, h); }
std::string g_custom_text;  // what the last want_from kept as the player's own choices (for the log)

// What Lucia should wear: her wearables + the person's head/body/skin + the look pieces chosen in the game's shops.
// The wardrobe set of the one in the editor's file laid over a main character's list (creator.inc / wear_ui.inc).
std::vector<Item> wd_on_main(std::vector<Item> w, uint32_t who, bool bare);
bool game_layers(uint32_t who);
bool game_style_due(uint32_t who);
void finish_outfit(uint32_t who);
std::vector<Item> retain_layers(uint32_t who, std::vector<Item> look, const std::vector<Item>& game,
                                const std::vector<Item>* pending = nullptr);
bool wd_main_set_piece(uint32_t h, uint32_t who);  // wear_ui.inc: a piece of the wardrobe set wd_on_main lays over the look
bool wd_main_set_kind(uint32_t h, uint32_t who);   // wear_ui.inc: a worn piece in one of the kinds that set picks or takes off
bool un_manual_on();  // naked.inc: Naked is on for the played one
// A man's look on Lucia (src_cross): what she wore of her own when it went on - her clothes and the look pieces she
// chose in the game - is kept here and in modmee_owncloth.txt, with that man's pieces. When her look is no longer a
// man's (a woman's look, or her own), his pieces still on her come off and her own go back on.
struct SrcCloth {
    bool loaded = false;
    uint64_t model = 0;         // the man whose look went on her
    std::vector<Item> theirs;   // his pieces
    std::vector<Item> mine;     // hers from before
} g_src_cloth;
void src_cloth_save()
{
    const auto file = g_dir / L"modmee_owncloth.txt";
    if (!g_src_cloth.model) {
        DeleteFileW(file.c_str());
        return;
    }
    if (FILE* f = _wfopen(file.c_str(), L"wb")) {
        fprintf(f, "model %016llx\n", (unsigned long long)g_src_cloth.model);
        for (const auto& i : g_src_cloth.theirs)
            fprintf(f, "theirs %08x %08x\n", i.h, i.v);
        for (const auto& i : g_src_cloth.mine)
            fprintf(f, "mine %08x %08x\n", i.h, i.v);
        fclose(f);
    }
}
void src_cloth_load()
{
    if (g_src_cloth.loaded)
        return;
    g_src_cloth.loaded = true;
    if (FILE* f = _wfopen((g_dir / L"modmee_owncloth.txt").c_str(), L"rb")) {
        char line[128];
        while (fgets(line, sizeof line, f)) {
            unsigned a = 0, b = 0;
            unsigned long long m = 0;
            if (sscanf(line, "model %llx", &m) == 1)
                g_src_cloth.model = m;
            else if (sscanf(line, "theirs %x %x", &a, &b) == 2 && g_src_cloth.theirs.size() < 400)
                g_src_cloth.theirs.push_back({a, b});
            else if (sscanf(line, "mine %x %x", &a, &b) == 2 && g_src_cloth.mine.size() < 400) {
                if (!std::binary_search(std::begin(zt::CHILD_ITEMS), std::end(zt::CHILD_ITEMS), a))  // never a child's piece (fail-closed)
                    g_src_cloth.mine.push_back({a, b});
            }
        }
        fclose(f);
    }
}
// A man's look is on her now (its list is g_src_items): his pieces are noted, and what she wears of her own is kept
// once - not while she wears the last such look's pieces.
void src_cloth_note(const std::vector<Item>& lucia)
{
    src_cloth_load();
    const uint64_t m = g_cfg.src_model ? g_cfg.src_model : DEFAULT_SOURCE_MODEL;
    if (g_src_cloth.model == m && g_src_cloth.theirs.size() == g_src_items.size())
        return;
    std::vector<Item> mine;
    bool his_on = false;
    for (const auto& l : lucia) {
        if (contains(g_src_cloth.theirs, l.h) && !contains(g_src_cloth.mine, l.h))
            his_on = true;
        else if (!contains(g_src_items, l.h) && (is_wearable(l.h) || ol_clothing(l.h) || is_custom_look(l.h, look_sub(l.h))))
            mine.push_back(l);
    }
    if (!his_on || g_src_cloth.mine.empty())
        g_src_cloth.mine = std::move(mine);
    g_src_cloth.model = m;
    g_src_cloth.theirs = g_src_items;
    src_cloth_save();
    logf("clothes: a man's look on her - his own clothes go with it; %zu pieces of her own (clothes, choices made in the game) are kept for the way back", g_src_cloth.mine.size());
}
// Her look is not a man's (any more): his pieces still on her come off and her own go back on. True: `list` changed.
// look: the pieces of the look that is on her now (they stay), or null when none is.
bool src_cloth_back(std::vector<Item>& list, const std::vector<Item>* look)
{
    src_cloth_load();
    if (!g_src_cloth.model)
        return false;
    const size_t n0 = list.size();
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&](const Item& i) { return contains(g_src_cloth.theirs, i.h) && !contains(g_src_cloth.mine, i.h) && !(look && contains(*look, i.h)); }),
               list.end());
    const bool had = list.size() != n0;
    if (had)
        for (const auto& i : g_src_cloth.mine)
            if (!contains(list, i.h))
                list.push_back(i);
    return had;
}
std::vector<Item> want_from_plain(const std::vector<Item>& lucia_in)
{
    if (g_cfg.face_only) {
        // Only the donor's head/face slots replace Lucia's own. Everything else she wears
        // (hair, barber choices, body, skin, clothes, accessories) stays exactly as it is.
        std::vector<Item> face;
        std::vector<uint32_t> face_sl;
        for (const auto& m : g_src_items) {
            if (in(zt::CHILD_ITEMS, m.h)) continue;
            const uint32_t sl = face_only_slot(m.h);
            if (!sl) continue;
            if (!contains(face, m.h)) face.push_back(m);
            if (std::find(face_sl.begin(), face_sl.end(), sl) == face_sl.end()) face_sl.push_back(sl);
        }
        if (!face.empty()) {
            std::vector<Item> out;
            for (const auto& l : lucia_in) {
                if (in(zt::CHILD_ITEMS, l.h)) continue;
                const uint32_t sl = face_only_slot(l.h);
                if (sl && std::find(face_sl.begin(), face_sl.end(), sl) != face_sl.end()) continue;
                if (!contains(out, l.h)) out.push_back(l);
            }
            for (const auto& m : face)
                if (!contains(out, m.h)) out.push_back(m);
            g_custom_text = "face only";
            return out;
        }
        static double said = -1e9;
        if (g_now - said > 5.0) {
            said = g_now;
            logf("face only: no head or face piece found in the person's look (%zu pieces) - left as it is", g_src_items.size());
        }
        return lucia_in;
    }
    // a man's look: nothing she wears of her own goes with it (see below); after one: his pieces off, her own back
    if (full_pick(PERSCHAR_LUCIA, g_cfg.src_model)) {
        g_custom_text.clear();
        // Start with the source, never the previous body's unknown pieces.
        // No reverse lookup into Lucia's shop catalog is needed here.
        std::vector<Item> out;
        for (const auto& i : g_src_items) {
            if (in(zt::CHILD_ITEMS, i.h) || src_never(i.h) || g_cfg.skip.count(i.h)) continue;
            if ((g_cfg.skip_noise && i.h == SRC_NOISE_LAYER) || (!g_cfg.glasses && i.h == SRC_GLASSES)) continue;
            if (!full_pending(PERSCHAR_LUCIA) && (g_cc_marks & skin_mark(i.h))) continue;
            if (!g_cfg.body_meshes && is_body_mesh(i.h)) continue;
            if (!contains(out, i.h)) out.push_back(i);
        }
        if (!g_cfg.body_meshes)
            for (const auto& i : lucia_in)
                if (is_body_mesh(i.h) && !contains(out, i.h)) out.push_back(i);
        return out;
    }
    const bool cross = src_cross() && !src_default();
    std::vector<Item> lucia_fixed;
    if (cross)
        src_cloth_note(lucia_in);
    else {
        lucia_fixed = lucia_in;
        if (src_cloth_back(lucia_fixed, &g_src_items)) {
            static double said = -1e9;
            if (g_now - said > 5.0)
                said = g_now, logf("clothes: the man's look is off her - his pieces come off, %zu of her own go back on", g_src_cloth.mine.size());
        }
    }
    const std::vector<Item>& lucia = cross ? lucia_in : lucia_fixed;
    std::vector<Item> w;
    uint64_t custom_subs = 0;  // sub-pages in which the player made a choice: the person's piece steps aside
    for (const auto& l : lucia) {
        const int sub = look_sub(l.h);
        if (!cross && !g_cfg.remove.count(l.h) && !is_old(l.h) && !contains(g_src_items, l.h) && is_custom_look(l.h, sub))
            custom_subs |= 1ull << sub;
    }
    std::unordered_set<uint32_t> aside;  // pieces of the person's that one of her own pieces took the place of
    if (g_cfg.custom_looks && !cross)
        for (const auto& l : lucia) {
            const auto it = g_rep.find(l.h);
            if (it != g_rep.end() && !g_cfg.remove.count(l.h) && !is_old(l.h))
                aside.insert(it->second);
        }
    const bool own_hair = (custom_subs & 1) != 0;  // a hair style of her own: her hair colour and accessories go with it
    std::string text, off, mine;
    std::vector<Item> last;  // her own clothes: asked for after the person's pieces
    for (const auto& l : lucia) {
        const int sub = look_sub(l.h);
        bool keep;
        if (g_cfg.remove.count(l.h) || is_old(l.h)) keep = false;
        else if (g_cfg.keep.count(l.h)) keep = true;
        else if (cross && is_body_mesh(l.h) && !g_cfg.body_meshes) keep = true;
        else if (cross) keep = false;  // a man's look: his pieces and clothes only (re-added from his list below)
        else if (is_wearable(l.h)) keep = !src_clothes() || contains(g_src_items, l.h);  // their clothes too: hers go
        else if (src_cloth_off(l.h)) keep = true;  // clothing she wears: the wardrobe's business
        else if (is_body_mesh(l.h) && !g_cfg.body_meshes) keep = true;
        else if (contains(g_src_items, l.h)) {
            // The person's own piece: re-added from her list below, unless the player chose another of its kind
            keep = false;
        } else if (is_custom_look(l.h, sub) || (own_hair && g_cfg.custom_looks && (sub == 1 || sub == 2))) {
            keep = true;
            char b[64];
            snprintf(b, sizeof b, "%08x (%s) ", l.h, zt::APPEAR_SUB_NAME[sub]);
            text += b;
        } else if (!is_known_identity(l.h) && g_cfg.keep_unknown) keep = true;
        else keep = false;
        if (keep && !contains(w, l.h)) {
            // Her own clothes go on after the person's pieces (below): where both have a piece for the same
            // place, the game keeps the later one. Asked for first, her trousers lost to the person's bare legs.
            if (!src_default() && !src_clothes() && !g_cfg.keep.count(l.h) && (is_wearable(l.h) || src_cloth_off(l.h))) {
                last.push_back(l);
                char b[16];
                snprintf(b, sizeof b, "%08x ", l.h);
                mine += b;
            } else
                w.push_back(l);
        }
    }
    std::string lf;     // lookfilter: the person's pieces that stay off (piece@place)
    std::string marks;  // #6: the person's freckles and moles left off
    for (const auto& m : g_src_items) {
        if ((is_wearable(m.h) && !src_clothes()) || g_cfg.skip.count(m.h) || src_cloth_off(m.h)) {
            if (!g_cfg.skip.count(m.h)) {
                char b[16];
                snprintf(b, sizeof b, "%08x ", m.h);
                off += b;
            }
            continue;
        }
        if (is_body_mesh(m.h) && !g_cfg.body_meshes)
            continue;
        if (src_never(m.h))
            continue;  // #7: a piece of this look the game never takes (logged once, when it was given up on)
        if (!src_default() && !is_wearable(m.h) && !ol_clothing(m.h))  // (the person's clothes, when they come along, are not the filter's business)
            if (const int why = look_off(m.h, !cross)) {
                char b[64];
                snprintf(b, sizeof b, "%08x@%08x%s ", m.h, wd_slot(m.h), why == 2 ? "(facial/chest hair)" : why == 3 ? "(ini)" : "");
                lf += b;
                continue;
            }
        if (g_cc_marks && !src_default() && (g_cc_marks & skin_mark(m.h))) {  // #6: freckles and moles off there (Body page)
            char b[16];
            snprintf(b, sizeof b, "%08x ", m.h);
            marks += b;
            continue;
        }
        if (g_cfg.skip_noise && m.h == SRC_NOISE_LAYER)
            continue;
        if (!g_cfg.glasses && m.h == SRC_GLASSES)
            continue;
        if (aside.count(m.h)) {
            char b[80];
            snprintf(b, sizeof b, "[the person's %08x steps aside for her own piece] ", m.h);
            text += b;
            continue;
        }
        int sub = appear_sub(m.h);
        if (sub < 0 && own_hair && wd_kind_of(m.h) == 31)
            sub = 0;  // the person's hair, told by its place on a body: most people's is on no appearance page (issue #8)
        if (sub >= 0 && (custom_subs >> sub & 1)) {
            char b[80];
            snprintf(b, sizeof b, "[the person's %08x (%s) steps aside] ", m.h, zt::APPEAR_SUB_NAME[sub]);
            text += b;
            continue;
        }
        if (!contains(w, m.h))
            w.push_back(m);
    }
    for (const auto& l : last)
        if (!contains(w, l.h))
            w.push_back(l);
    for (const auto& a : g_cfg.add)
        if (!contains(w, a.h))
            w.push_back(a);
    {
        static std::string said_mine;
        if (mine != said_mine) {
            said_mine = mine;
            logf("clothes: her own clothes, asked for after the person's pieces: %s", mine.empty() ? "none" : mine.c_str());
        }
    }
    {
        static std::string said_off;
        if (off != said_off) {
            said_off = off;
            logf("clothes: her own wardrobe stays; the person's clothing pieces left off: %s", off.empty() ? "none" : off.c_str());
        }
    }
    {
        static std::string said_lf = "-";
        if (lf != said_lf) {
            said_lf = lf;
            if (lf.empty())
                logf("whole look: every piece of the person's head, skin and body is known - all of them go on");
            else
                logf("whole look: pieces of the person left off (no table knows them and they sit in no place of the body's own; piece@place): %s- modmee.ini look_keep=<piece or place> puts one back on, look_unknown=1 all of them",
                     lf.c_str());
        }
    }
    marks_note("on Lucia", marks);
    g_custom_text = text;
    return w;
}
// What Lucia wears with the person's look: the look (want_from_plain) with her wardrobe set laid over it.
std::vector<Item> want_from(const std::vector<Item>& lucia) { return retain_layers(PERSCHAR_LUCIA,wd_on_main(want_from_plain(lucia), PERSCHAR_LUCIA, un_manual_on()),lucia); }

// The game changed her look itself (a shop): one piece of a kind went (the person's, or a learned one) and one
// unknown piece came in the same moment, while she kept the person's head. The new piece is of that kind.
void own_learn(const std::vector<Item>& now)
{
    static std::vector<Item> prev;
    own_load();
    {  // The editor's copy is never dressed by a shop: what changes on it is the editor's doing (12-10, log: a hair piece
       // picked in the wardrobe was "learned" as put on by the game, on the copy). Nothing is learnt there, and nothing
       // from the step between her and her copy either (two bodies: not a change of one).
        static bool on_copy = false;
        if (g_subj.on || on_copy) {
            on_copy = g_subj.on;
            prev = g_subj.on ? std::vector<Item>{} : now;
            return;
        }
    }
    if (src_cross()) {  // a man's look: nothing she shows with it is a choice of her own (12-10: a "Beard colour" was learnt as hers)
        prev.clear();
        return;
    }
    if (g_cfg.custom_looks && !prev.empty() && contains(now, g_src_head) && contains(prev, g_src_head)) {
        std::vector<uint32_t> fresh;
        std::vector<int> gone;            // kinds (sub-pages) that went
        std::vector<uint32_t> gone_item;  // pieces of the look of no known kind that went
        for (const auto& n : now)  // (a piece of her wardrobe set, or one the game shows for it, is the editor's choice: not a shop's)
            if (!contains(prev, n.h) && !is_known_identity(n.h) && !contains(g_src_items, n.h) && !g_own.count(n.h) && !g_rep.count(n.h) &&
                !wd_main_set_piece(n.h, PERSCHAR_LUCIA) && !wd_main_set_kind(n.h, PERSCHAR_LUCIA))
                fresh.push_back(n.h);
        for (const auto& p : prev)
            if (!contains(now, p.h)) {
                const bool theirs = contains(g_src_items, p.h) && !is_wearable(p.h) && !is_body_mesh(p.h) && p.h != g_src_head;
                const int sub = theirs ? appear_sub(p.h) : (g_own.count(p.h) ? g_own[p.h] : -1);
                if (sub >= 0) {
                    if (!sub_is_face(sub) && std::find(gone.begin(), gone.end(), sub) == gone.end())
                        gone.push_back(sub);
                } else {
                    const uint32_t m = theirs ? p.h : (g_rep.count(p.h) ? g_rep[p.h] : 0u);
                    if (m && std::find(gone_item.begin(), gone_item.end(), m) == gone_item.end())
                        gone_item.push_back(m);
                }
            }
        // A salon cut is known from the game's own shop list (wd_shop_hair): its arrival teaches nothing, and what comes
        // on with it (a colour part) is not "a hair style" to keep in the file for good.
        for (const auto& n : now)
            if (!contains(prev, n.h) && wd_shop_hair(n.h)) {
                fresh.clear();
                break;
            }
        if (!fresh.empty() && fresh.size() <= 3 && gone.size() + gone_item.size() == 1) {
            // a hair style can come as two pieces
            for (uint32_t h : fresh) {
                if (!gone.empty()) {
                    if (is_wearable(h))
                        continue;
                    g_own[h] = gone[0];
                    logf("own look pieces: the game swapped a piece for %08x - learned as her own (%s)", h, zt::APPEAR_SUB_NAME[gone[0]]);
                } else {
                    g_rep[h] = gone_item[0];
                    logf("own look pieces: the game put %08x on in place of the person's %08x - learned: that piece of the person's steps aside for it", h, gone_item[0]);
                }
            }
            own_save();
        } else if (!fresh.empty() && gone.size() + gone_item.size() > 0)
            logf("own look pieces: %zu new pieces and %zu of the person's gone at once - not learned", fresh.size(), gone.size() + gone_item.size());
    }
    prev = now;
}

// The player took the person's sunglasses off in the game itself (loadout, wardrobe, a shop): they were on this same
// ped a moment ago, they are gone now while she still has the look's head, and the mod did not dress her in
// between. That is the player's choice: the glasses switch goes off instead of the mod putting them back (0.22.1
// and before put them back every time). When the game puts her whole own look back (her own head too), nothing
// says the glasses were meant: they return with the look, and the log says so.
void ini_set(const char* key, const std::string& value);
void glasses_watch(const std::vector<Item>& now, uintptr_t pptr)
{
    static uintptr_t s_ped = 0;
    static bool s_had = false;
    static double s_at = -100;
    const bool has = contains(now, SRC_GLASSES);
    if (g_cfg.glasses && !has && s_had && s_ped == pptr && g_now - s_at < 5.0 && g_now - g_dress_at > 5.0 && contains(g_src_items, SRC_GLASSES)) {
        if (contains(now, g_src_head)) {
            logf("glasses: the game took the person's sunglasses off her (not the mod) - the switch goes off; F5 puts them back on");
            g_cfg.glasses = false;
            ini_set("glasses", "0");
        } else
            logf("glasses: the game put her whole own look back (not only the sunglasses) - they return with the person's look; the F5 switch takes them off");
    }
    s_ped = pptr;
    s_had = has;
    s_at = g_now;
}

// Pieces of a person's look the game never shows on her (asked for, and not on her after three tries). Kept per look and
// across starts (modmee_noshow.txt), so they are not missed again: before, every new copy in the editor, every other
// look picked and every setting written dressed her three more times for the same pieces (12-10: "clothes are wiggling
// again" - 34 of 324 looks in the log ended that way, all but two for pieces of no known kind).
// Only pieces of no known kind are kept: never a head, a body part or clothing. One that does show is forgotten again.
// Kept apart for her own body and for the editor's copy: 12-10 two pieces of a look showed on her and not on her copy.
std::map<std::pair<uint64_t, int>, std::vector<uint32_t>> g_noshow;  // (the look's model, 0 her body / 1 the editor's copy) -> pieces
bool g_noshow_loaded = false;
bool noshow_ok(uint32_t h) { return h && !is_wearable(h) && !is_known_identity(h); }
void noshow_load()
{
    g_noshow_loaded = true;
    FILE* f = _wfopen((g_dir / L"modmee_noshow.txt").c_str(), L"rb");
    if (!f)
        return;
    char line[96];
    size_t n = 0;
    while (fgets(line, sizeof line, f) && n < 4000) {
        unsigned long long m = 0;
        unsigned h = 0;
        int body = 0;
        if (sscanf(line, "%llx %x %d", &m, &h, &body) < 2 || !m || !noshow_ok(h) || body < 0 || body > 1)
            continue;
        auto& v = g_noshow[{m, body}];
        if (v.size() < 48 && std::find(v.begin(), v.end(), h) == v.end())
            v.push_back(h), ++n;
    }
    fclose(f);
    for (auto it = g_noshow.begin(); it != g_noshow.end();)  // a line that added nothing leaves no empty entry
        it = it->second.empty() ? g_noshow.erase(it) : std::next(it);
}
void noshow_save()
{
    const auto tmp = g_dir / L"modmee_noshow.tmp", file = g_dir / L"modmee_noshow.txt";
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f)
        return;
    fprintf(f, "# Modmee: pieces of a look the game does not show on Lucia (the look's model, the piece, 0 her body / 1 the editor's copy).\n");
    fprintf(f, "# Rebuilt by itself if deleted.\n");
    for (const auto& [k, v] : g_noshow)
        for (uint32_t h : v)
            fprintf(f, "%016llx %08x %d\n", static_cast<unsigned long long>(k.first), h, k.second);
    if (fclose(f) == 0)
        MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING);
}
// Before her look is compared: the pieces known not to show are not missed; one that is on her now is forgotten.
void noshow_seed(uint64_t model, int body, const std::vector<Item>& now)
{
    if (!g_noshow_loaded)
        noshow_load();
    const auto it = g_noshow.find({model, body});
    if (!model || it == g_noshow.end())
        return;
    auto& v = it->second;
    const size_t was = v.size();
    v.erase(std::remove_if(v.begin(), v.end(), [&](uint32_t h) { return contains(now, h); }), v.end());
    for (uint32_t h : v)
        g_nostick.insert(h);
    if (v.size() != was) {
        logf("look: %zu of the pieces that did not show on %s do now - no longer left out", was - v.size(), body ? "her copy" : "her");
        if (v.empty())
            g_noshow.erase(it);
        noshow_save();
    }
}
// Three tries did not put them on her: kept for this look.
void noshow_note(uint64_t model, int body, const std::vector<Item>& missing)
{
    if (!model)
        return;
    if (!g_noshow_loaded)
        noshow_load();
    size_t added = 0;
    for (const auto& m : missing) {
        if (!noshow_ok(m.h))
            continue;
        auto& v = g_noshow[{model, body}];
        if (v.size() < 48 && std::find(v.begin(), v.end(), m.h) == v.end())
            v.push_back(m.h), ++added;
    }
    if (added) {
        logf("look: %zu pieces of this look do not show on %s - kept in modmee_noshow.txt, she is not dressed again for them", added, body ? "her copy" : "her");
        noshow_save();
    }
}

// Converged: every wanted look/extra item is worn and none of the dropped Lucia items is.
// keeper: her look machine's own check. While her own wardrobe stays, clothing is the wardrobe's business - also a piece
// that is in none of the tables (the game's own word for it: ol_clothing, as want_from_plain goes by) - and so is a piece
// of her wardrobe set, which wear_ui.inc puts on and takes off (Jason's look machine leaves those out the same way),
// and whatever else she wears in a kind that set picks (what the game shows for the pick: wd_main_set_kind).
// 12-10: on the editor's copy the look machine dressed her again after every piece picked in the wardrobe.
bool converged(const std::vector<Item>& now, const std::vector<Item>& want, std::vector<Item>* missing = nullptr, std::vector<Item>* extra = nullptr,
               bool keeper = false)
{
    const bool own = !src_clothes() && !full_pending(PERSCHAR_LUCIA);
    const auto cloth = [&](uint32_t h) { return own && is_wearable(h); };                                                     // clothing the tables know
    const auto cloth2 = [&](uint32_t h) { return own && keeper && !src_default() && !is_wearable(h) && ol_clothing(h); };  // the game's own word
    bool ok = true;
    for (const auto& w : want)
        if (!contains(now, w.h) && !cloth(w.h) && !cloth2(w.h) && !g_nostick.count(w.h) && !(keeper && wd_main_set_piece(w.h, PERSCHAR_LUCIA))) {
            ok = false;
            if (missing) missing->push_back(w);
        }
    for (const auto& n : now)  // (a piece the settings take off her, or one of the look used before, still counts: it is dressed off)
        if (!contains(want, n.h) && !cloth(n.h) && !(cloth2(n.h) && !g_cfg.remove.count(n.h) && !is_old(n.h)) && !g_stuck.count(n.h) &&
            !(keeper && wd_main_set_kind(n.h, PERSCHAR_LUCIA))) {
            ok = false;
            if (extra) extra->push_back(n);
        }
    return ok;
}

// Frame size. Every character model carries one size factor (model data + 0x1CC) that the game
// multiplies the whole posed skeleton with: player_lucia 0.942, cs_mandy 1.000 (measured 12-08:
// same rig data, same bone offsets, world bone steps 0.942 of the pose on the player only).
// The person's body on Lucia needs the person's factor. Memory only; put back on unload and when disabled.
constexpr size_t ARCH_FRAME_OFF = 0x1CC;
float g_src_frame = 0, g_lucia_frame = 0;
// The character creator's choices (creator.inc), laid over the base look's size and body controls.
// CC_MIN_SIZE is Lucia's own size: the creator never makes a body smaller than hers. Fixed here, not a setting.
constexpr float CC_MIN_SIZE = 0.942f, CC_MAX_SIZE = 1.25f, CC_MIN_CTL = -0.5f, CC_MAX_CTL = 1.5f;
std::unordered_map<uint32_t, float> g_cc_over;
std::unordered_set<uint32_t> g_cc_retry;
bool g_cc_retry_all = false;
float g_cc_size = 0;     // 0: the base look's size
std::string g_cc_note;    // the creator panel's one line of news
uint32_t g_cc_head = 0;  // creator: another face, always one of zt::HEADS (the game data's adult heads); 0: the base look's
bool g_cc_busy = false;  // measuring: the body hold keeps its hands off
float g_other_size = 0;      // the own size of a story character other than Lucia (1 + the ped's size slot); 0: not read yet
uintptr_t g_other_frame_ped = 0;  // his ped while the creator's size is held on it
float g_other_want = 0;
uint32_t g_who_played = 0;  // the story character played now (0: not known yet); the creator keeps one file per character
bool g_bs_on = false;  // bodyswap.inc: the played one is on the body of their look's person now (the parts that work on the played character hold still)
// A story handoff can change the player ID and the body on different frames.
// Read both before any editor code switches settings or writes to the player.
bool story_model(uint32_t who, uintptr_t p);
uint32_t played_character()
{
    vise::NativeCall nc{};
    nc.push_i32(0);
    return call(nat::GET_PLAYER_CHARACTER_HASH,nc) ? static_cast<uint32_t>(nc.return_u64()) : 0;
}
// A preview and an explicit body swap have their own targeting rules.
bool who_fresh()
{
    if (g_subj.on || g_bs_on)
        return true;
    return played_character() == g_who_played && story_model(g_who_played,real_player_ptr());
}
float cc_frame(float base) { return g_cc_size > 0 ? std::clamp(g_cc_size, CC_MIN_SIZE, CC_MAX_SIZE) : base; }
double g_frame_check_at = 0;
bool wr_float(uintptr_t a, float v)
{
    if (!readable(a, 4))
        return false;
    __try {
        *reinterpret_cast<float*>(a) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
float frame_of(uintptr_t ped, uintptr_t* arch_out = nullptr)
{
    uintptr_t arch = 0;
    float f = 0;
    if (!ped || !rd(ped + 0x20, arch) || arch < 0x10000 || !rd(arch + ARCH_FRAME_OFF, f) || !std::isfinite(f) || f < 0.8f || f > 1.25f)
        return 0;
    if (arch_out)
        *arch_out = arch;
    return f;
}
// Where the size really lives on a live ped (found 12-08): the two spare (w) slots of rows 1 and 2 of the
// entity matrix hold "size - 1" (player_lucia -0.058 = 94.2 %, cs_mandy 0). Setting both to the person's value
// makes the whole body the person's size at once (measured: body length 1.352 -> 1.435 m). The model-data factor
// above is only read; writing it changed nothing on a live ped and the first save load after it hung.
constexpr size_t PED_SIZE_W1 = 0x5C, PED_SIZE_W2 = 0x6C;
uintptr_t g_frame_ped = 0;
float g_lucia_w1 = 0, g_lucia_w2 = 0;
// The same two slots stand in three more matrices the ped owns (found 12-08 by search): the object at
// ped+0x28 keeps two (at +0x160 and +0x1E0), the object at ped+0x38 keeps one (at +0x50). The game copies the
// size from those back onto the ped when it moves her, so writing only the ped's own made her flicker.
int g_frame_rewrites = 0;
// nopoll N1 (12-11): the size this mod holds on a ped, noted by every frame_set call (ped, size - 1, time). The hip
// lift reads this and not the live slot: when the game copies its own size back (above) the live slot shows the
// game's 1.000 until on_tick holds ours again later in the same tick - and cc_tick (-> hl_tick) runs before that hold,
// so the lift was set from 1.000 / 0.942 - 1 = 0.062 for a whole second on a 1.25 body (bent knees, bobbing).
struct HeldSize {
    uintptr_t ped = 0;
    float want = 0;
    double at = -1;
};
HeldSize g_held[8];
void held_note(uintptr_t ped, float want)
{
    HeldSize* slot = &g_held[0];
    for (HeldSize& h : g_held) {
        if (h.ped == ped) {
            slot = &h;
            break;
        }
        if (h.at < slot->at)
            slot = &h;  // the oldest goes
    }
    slot->ped = ped;
    slot->want = want;
    slot->at = g_now;
}
// true and the held "size - 1" when this mod set the ped's size in the last max_age seconds
bool held_size(uintptr_t ped, float& want, double max_age)
{
    for (const HeldSize& h : g_held)
        if (ped && h.ped == ped && h.at >= 0 && g_now - h.at <= max_age) {
            want = h.want;
            return true;
        }
    return false;
}
bool frame_set(uintptr_t ped, float want, float* old1 = nullptr, float* old2 = nullptr)
{
    float pm[16];
    if (!ped || !safe_read(ped + 0x40, pm, sizeof pm))
        return false;
    // the hold is noted only for a body whose own matrix carries a size pair (the ones written below)
    if (std::isfinite(pm[7]) && std::isfinite(pm[11]) && std::fabs(pm[7]) <= 0.3f && std::fabs(pm[11]) <= 0.3f && std::fabs(pm[7] - pm[11]) <= 1e-5f)
        held_note(ped, want);
    uintptr_t oa = 0, ob = 0;
    rd(ped + 0x28, oa);
    rd(ped + 0x38, ob);
    const uintptr_t mats[4] = {ped + 0x40, oa > 0x10000 ? oa + 0x160 : 0, oa > 0x10000 ? oa + 0x1E0 : 0, ob > 0x10000 ? ob + 0x50 : 0};
    bool wrote = false;
    for (int k = 0; k < 4; ++k) {
        float m[16];
        if (!mats[k] || !readable(mats[k], sizeof m) || !safe_read(mats[k], m, sizeof m))
            continue;
        const float w1 = m[7], w2 = m[11];
        if (!std::isfinite(w1) || !std::isfinite(w2) || std::fabs(w1) > 0.3f || std::fabs(w2) > 0.3f || std::fabs(w1 - w2) > 1e-5f)
            continue;  // not a size pair
        if (std::fabs(m[12] - pm[12]) > 1.f || std::fabs(m[13] - pm[13]) > 1.f || std::fabs(m[14] - pm[14]) > 1.f)
            continue;  // not her matrix
        if (std::fabs(w1 - want) < 1e-5f)
            continue;
        if (k == 0) {
            if (old1)
                *old1 = w1;
            if (old2)
                *old2 = w2;
        }
        if (wr_float(mats[k] + 0x1C, want) && wr_float(mats[k] + 0x2C, want))
            wrote = true, g_wc.size.fetch_add(1, std::memory_order_relaxed);
    }
    return wrote;
}
void frame_restore()
{
    if (g_frame_ped && g_frame_ped == player_ptr()) {
        const bool ok = frame_set(g_frame_ped, g_lucia_w1);
        logf("frame: Lucia's own size put back (%.3f) (%d)", 1.f + g_lucia_w1, ok);
    }
    g_frame_ped = 0;
}
std::string pn_frame(uintptr_t ent);
std::string pn_addr(uintptr_t ent);
void frame_apply(uintptr_t ped)
{
    if (g_src_frame <= 0)
        return;
    float o1 = 0, o2 = 0;
    if (!frame_set(ped, cc_frame(g_src_frame) - 1.f, &o1, &o2))
        return;
    if (ped != g_frame_ped) {
        g_frame_ped = ped;
        g_lucia_w1 = o1 != 0 ? o1 : -0.058f;
        g_lucia_w2 = g_lucia_w1;
        g_frame_rewrites = 0;
        logf("frame: player size %.3f -> the person's %.3f", 1.f + o1, g_src_frame);
        g_frame_check_at = g_now + 2.0;
    } else if (++g_frame_rewrites == 1 || g_frame_rewrites == 20 || g_frame_rewrites % 500 == 0) {
        logf("frame: the game set her size back, written again (%d times so far)", g_frame_rewrites);
    }
}

// Asks the game for the person's model and outfit and says whether they are in memory. Only requests, touches no
// ped: also run while the first loading screen is up, so her look is ready the moment the load ends.
bool wait_model_step(bool early = false)
{
        if (early && (!g_wear_ok || model_id_of(g_cfg.src_model) == INVALID_MODEL_ID || model_outfits(g_cfg.src_model).empty()))
            return false;  // the game's model list is not there yet: ask after the load
        if (g_wear_ok && !g_wear_tried) {
            // Ask for the person's model together with her own outfit: the game then loads her wardrobe
            // and keeps it while the request is held (we never drop it).
            g_wear_tried = true;
            g_src_id = model_id_of(g_cfg.src_model);
            const auto outfits = model_outfits(g_cfg.src_model);
            std::string l;
            for (auto& [h, pick] : outfits) {
                char b[24];
                snprintf(b, sizeof b, "%08x%s ", h, pick ? "" : "(no pick)");
                l += b;
            }
            logf("source model id %06x, %zu outfits: %s", g_src_id, outfits.size(), l.c_str());
            uint32_t want = g_cfg.src_kit;
            if (!outfits.empty() && std::none_of(outfits.begin(), outfits.end(), [&](auto& o) { return o.first == want; })) {
                logf("kit %08x is not in her list - using %08x", want, outfits.front().first);
                want = outfits.front().first;
                g_cfg.src_kit = want;
            }
            if (g_src_id != INVALID_MODEL_ID && model_outfit_id(g_src_id, want, g_src_outfit)) {
                g_wear_word = request_model_wearing(g_src_id, g_src_outfit);
                logf("requested the source model wearing %08x (id %08x %08x %08x), request word %04x", want, g_src_outfit.v[0], g_src_outfit.v[1],
                     g_src_outfit.v[2], g_wear_word);
                if ((g_wear_word & MODEL_REQUEST_INDEX_MASK) == 0)
                    g_wear_word = 0;
            } else
                logf("no outfit id for the source model/%08x - plain model request only", want);
        }
        if (!g_wear_word && g_now - g_model_req_at > 2.0) {
            request_model(g_cfg.src_model);
            g_model_req_at = g_now;
        }
        if (!g_wear_word && g_now - g_model_req_at > 2.0) {
            request_model(g_cfg.src_model);
            g_model_req_at = g_now;
        }
        const bool head_there = head_step();
        return (g_wear_word ? model_outfit_loaded(g_src_id, g_src_outfit) : model_loaded(g_cfg.src_model)) && head_there;
}

// The person's pieces as read from her once, kept in the look file: with it the swap needs no hidden copy
// at the next start (reading her took 10 s, in which Lucia stood there with no head). Delete the file to
// have her read again.
void src_head_from(const std::vector<Item>& v)
{
    g_src_head = 0;
    for (const auto& i : v)
        if (std::binary_search(std::begin(zt::HEADS), std::end(zt::HEADS), i.h)) {
            g_src_head = i.h;
            break;
        }
    if (!g_src_head)
        for (const auto& i : v)
            if (wd_slot(i.h) == story_body::head) {
                g_src_head = i.h;
                break;
            }
    if (!g_src_head && contains(v, SRC_HEAD_ITEM_DEFAULT))
        g_src_head = SRC_HEAD_ITEM_DEFAULT;
}
std::filesystem::path look_file() { return src_file(L"look"); }
void look_save()
{
    if (head_on())
        return;  // a mixed look is never written into the body person's file
    if (FILE* f = _wfopen(look_file().c_str(), L"wb")) {
        fprintf(f, "%016llx %.6f\n", (unsigned long long)g_cfg.src_model, g_src_frame);
        for (const auto& i : g_src_items)
            fprintf(f, "%08x %08x\n", i.h, i.v);
        fclose(f);
    }
}
bool look_load()
{
    if (head_on())
        return false;  // both people are read from the people files (adult check on each)
    FILE* f = _wfopen(look_file().c_str(), L"rb");
    if (!f)
        return false;
    unsigned long long m = 0;
    float fr = 0;
    std::vector<Item> v;
    if (fscanf(f, "%llx %f", &m, &fr) == 2 && m == g_cfg.src_model) {
        unsigned h = 0, x = 0;
        while (fscanf(f, "%x %x", &h, &x) == 2 && v.size() < 200)
            v.push_back(Item{h, x});
    }
    fclose(f);
    if (v.size() < 10 || (src_default() && !contains(v, SRC_HEAD_ITEM_DEFAULT)))
        return false;
    g_src_items = v;
    src_head_from(v);
    if (fr > 0.8f && fr < 1.25f)
        g_src_frame = fr;
    return true;
}

// Lucia's own slider choices read from her file: for her copies while another character is played.
const std::unordered_map<uint32_t, float>& lucia_over()
{
    static std::unordered_map<uint32_t, float> m;
    static double next = 0;
    if (g_now >= next) {
        next = g_now + 5.0;
        m.clear();
        if (FILE* f = _wfopen((g_dir / L"modmee_character.txt").c_str(), L"rb")) {
            char line[160];
            while (fgets(line, sizeof line, f)) {
                unsigned id = 0;
                float v = 0;
                if (sscanf(line, "c %x %f", &id, &v) == 2 && std::isfinite(v) && m.size() < 2000)
                    m[id] = std::clamp(v, CC_MIN_CTL, CC_MAX_CTL);
            }
            fclose(f);
        }
    }
    return m;
}
// copy: a copy of Lucia (mirror, short film), not the player.
// nopoll N2: a fight over one body control - set-backs since t, the game's last value, how often that value moved
std::vector<std::pair<uint32_t,float>> g_jason_dofs;
namespace body_preset { const Shape* shape(const Shape* base,uint32_t who); }
struct CtlFight {
    int n = 0;
    double t = 0;
    float gv = 0;
    int moved = 0;
    float ours = 0;      // ctl_put: the value last written (the body still showing it = our value moved, not the game)
    bool wrote = false;
};
extern uint64_t g_src_active;  // (defined with the look's source below)
uint64_t sk_model_of(uintptr_t ent);  // skin.inc: actual body archetype, including under a whole look
// FIX3 GUESS B. Learn on one body at a time (two fresh copies both need
// dressing), share only a confirmed decision. A normal wardrobe reset that
// sticks on readback is not an animation. One model's slider never frees another.
extern uint32_t g_cc_who;
extern int g_gt_pend;  // dressgate.inc, protected by the tick lock
struct F5ModelControls {
    std::unordered_set<uint32_t> left, manual;
    // Only stable resets of saved player sliders qualify. Keep left in force
    // for copies and other writers until a later tick confirms our probe.
    struct Reset {
        float game;
        double due, wrote = -1;
    };
    std::unordered_map<uint32_t, Reset> resets;
    uintptr_t actor = 0;
    uint32_t load = 0, dresses = 0;
    bool streaming = false;
    double changed = -1e9;
    static constexpr double settle = 0.55;
    void observe(uintptr_t ped, bool retry)
    {
        const auto seq = g_subj.on ? dresses : g_story_dresses.load();
        // A second pick can replace the queued outfit. The last callback may
        // precede the actual application by several seconds.
        const bool pending = !g_subj.on && g_gt_pend >= 0;
        if (actor == ped && load == g_load_over_gen && dresses == seq && streaming == pending && !retry)
            return;
        actor = ped;
        load = g_load_over_gen;
        dresses = seq;
        streaming = pending;
        changed = g_now;
        for (auto& [id, r] : resets) {
            r.due = g_now + settle;
            r.wrote = -1;
        }
    }
    bool probe(uint32_t id, float gv, float v, bool& waiting)
    {
        auto it = resets.find(id);
        if (it == resets.end()) return false;
        auto& r = it->second;
        if (r.wrote == g_now) {
            waiting = true;
            return false;
        }
        const bool due = !streaming && r.due >= 0 && g_now >= r.due;
        if (std::fabs(gv - v) <= 1e-4f) {
            if (r.wrote >= 0 || due) {
                left.erase(id);
                resets.erase(it);
            } else if (r.due >= 0) {
                // An animation can pass through our target. Another change
                // before the quiet period ends is motion, not a stable reset.
                r.game = gv;
                waiting = true;
            }
        } else if (std::fabs(gv - r.game) > 1e-4f) {
            resets.erase(it);  // moving game value: normal session yield
        } else if (due) {
            r.due = -1;
            r.wrote = g_now;
            return true;  // one write, even if the game keeps resetting it
        } else if (r.due >= 0) {
            waiting = true;
        } else if (r.wrote >= 0) {
            r.wrote = -1;  // failed readback, leave it alone until another boundary
        }
        return false;
    }
    void edit(uint32_t id, bool active)
    {
        left.erase(id);
        resets.erase(id);
        if (active)
            manual.insert(id);
        else
            manual.erase(id);
    }
    bool skip(CtlFight& f, uint64_t model, uint32_t id, float v, float gv, const char* where, bool saved = false)
    {
        if (manual.count(id)) {
            f = {};
            return false;
        }
        if (!f.wrote || std::fabs(f.ours - v) > 1e-4f || g_now - f.t > 3.0)
            f = {};
        if (f.wrote && f.t == g_now)
            return true;  // the frame hold and the full step saw the same tick
        const double gap = g_now - f.t;
        if (saved && f.wrote && std::fabs(gv - f.gv) > 1e-4f)
            ++f.moved;
        f.gv = gv;
        f.t = g_now, f.wrote = true, f.ours = v;
        // At 24 Hz the third mismatch is ~83 ms after the first. With slower
        // samples stop at the second. Matching readbacks clear the run below.
        if (++f.n < 3 && !(f.n == 2 && gap >= 0.05))
            return false;
        left.insert(id);
        if (saved && !f.moved)
            resets[id] = {gv, g_now - changed <= 3.0 ? g_now + settle : -1};
        logf("%s: the game keeps setting control %08x to %.3f (ours %.3f), %d reads - FIX3 left to the game for model %016llx",
             where, id, gv, v, f.n, static_cast<unsigned long long>(model));
        return true;
    }
};
std::unordered_map<uint64_t, F5ModelControls> g_f5_models;
F5ModelControls* f5_controls(uint64_t model)
{
    return g_cfg.f5_session_yield && model ? &g_f5_models[model] : nullptr;
}
void cc_retry_slider(uint32_t id, bool direct = true)
{
    g_cc_retry.insert(id);
    if (auto* controls = f5_controls(sk_model_of(player_ptr()))) {
        if (direct)
            controls->edit(id, g_cc_over.count(id) != 0);
        else {  // randomized values never override a prior yield
            controls->manual.erase(id);
            controls->resets.erase(id);
        }
    }
}
void do_shape(uintptr_t ped, bool copy = false, uint32_t copy_who = PERSCHAR_LUCIA)
{
    // A copy of Lucia while another character is played gets the look's body with HER sliders, never the played
    // character's base or sliders (Jason's physique went on her copies, and her own slider choices were lost there).
    // Legacy callers shape Lucia even when she is off duty. The wardrobe's
    // stand-in instead belongs to the current player, including Jason.
    if (copy && copy_who != PERSCHAR_LUCIA && copy_who != g_who_played) return;
    const bool foreign = copy && copy_who == PERSCHAR_LUCIA && g_who_played && g_who_played != copy_who;
    const std::vector<std::pair<uint32_t, float>>* const base =
        foreign ? &g_src_dofs : copy ? g_shape_base : body_preset::shape(g_shape_base,g_who_played);
    // Until the readback commits a full pick, the sliders belong to the
    // outgoing actor. Retain them for Undo without writing them to the donor.
    static const std::unordered_map<uint32_t, float> no_edits;
    const auto& over = foreign ? lucia_over() : full_pending(g_who_played) ? no_edits : g_cc_over;
    if (!g_shape_ok || g_cc_busy || (base->empty() && over.empty()))
        return;
    // the base look's values with the character creator's own on top
    static std::vector<std::pair<uint32_t, float>> eff;
    eff = *base;
    if (!over.empty()) {
        std::unordered_set<uint32_t> seen;
        for (auto& [id, v] : eff)
            if (auto it = over.find(id); it != over.end()) {
                v = it->second;
                seen.insert(id);
            }
        for (auto& [id, v] : over)
            if (!seen.count(id))
                eff.emplace_back(id, v);
    }
    // a slider put back on a control the base does not list: back to 0, not left where the slider had it
    static std::unordered_map<uint32_t, std::unordered_set<uint32_t>> touched_by_owner;
    if (!foreign) {
        auto& touched = touched_by_owner[g_who_played];
        for (auto& [id, v] : over)
            touched.insert(id);
        for (uint32_t id : touched)
            if (!over.count(id) && std::none_of(base->begin(), base->end(), [&](auto& p) { return p.first == id; }))
                eff.emplace_back(id, 0.f);
    }
    const uintptr_t s = store_of(ped);
    if (!s)
        return;
    const auto cur = dofs_of(s);
    const uint64_t model = g_cfg.f5_session_yield ? sk_model_of(ped) : 0;
    auto* session = f5_controls(model);
    // The story characters share one ped: what was written for the one played before and is not part of this
    // one's body goes back to 0, if the game left it as we wrote it (Jason's values stayed on Lucia).
    static std::unordered_map<uint32_t, float> wrote;
    static uint32_t wrote_who = 0;
    static uintptr_t wrote_ped = 0;
    if (!copy && (wrote_who != g_who_played || wrote_ped != ped)) {
        if (wrote_ped == ped && wrote_who && g_who_played) {
            int z = 0;
            for (auto& [id, wv] : wrote) {
                if (session && session->left.count(id))
                    continue;
                if (std::any_of(eff.begin(), eff.end(), [&](auto& p) { return p.first == id; }))
                    continue;
                const auto it = std::find_if(cur.begin(), cur.end(), [&](const Dof& d) { return d.id == id; });
                if (it != cur.end() && it->has && std::fabs(it->value - wv) < 1e-4f) {
                    set_param(s, id, 0.f);
                    ++z;
                }
            }
            if (z)
                logf("shape: character %08x is played now - %d body controls left from %08x put back to 0", g_who_played, z, wrote_who);
        }
        wrote.clear();
        wrote_who = g_who_played;
        wrote_ped = ped;
    }
    int n = 0, present = 0;
    std::string what;
    // A control the game sets back again and again is one its animation drives (head, face ...): holding it
    // makes her twitch (seen 12-08 walking in the prologue). More than 45 rewrites in 3 s: let the game have it.
    // nopoll N2 (12-11): a control the user did NOT set (a value of the look, not a slider) that the game keeps
    // moving - more than 8 rewrites and 3 or more different game values in the window - is animated by the game
    // (e.g. 1bd90917): it is let go at once. The 45 rule held such a control for 45 frames (~1.1 s at 40 fps) on
    // every new ped and every new editor copy = visible twitching. A slider the user set keeps the 45 rule.
    // nopoll N2: kept per ped. One shared list was cleared whenever do_shape ran on another ped - and the played body
    // (every frame) and a copy with the look (dress_copies, 4x a second) take turns, so with any copy around the count
    // never reached the let-go and an animated control was fought on both bodies for as long as the copy lived.
    struct PedFights {
        std::unordered_map<uint32_t, CtlFight> fights;
        std::unordered_set<uint32_t> let_go;
        double seen = 0;
        uint64_t model = 0;
    };
    static std::unordered_map<uintptr_t, PedFights> by_ped;
    // a new start of what is held: a loading screen over, another look's source, another character played - every
    // control is asked again on every body (the one shared list used to be emptied by the next ped switch anyway)
    static uint32_t fights_load = 0, fights_who = 0;
    static uint64_t fights_src = 0;
    if (fights_load != g_load_over_gen || fights_src != g_src_active || fights_who != g_who_played) {
        fights_load = g_load_over_gen, fights_src = g_src_active, fights_who = g_who_played;
        by_ped.clear();
    }
    // A cutscene copy can run before the owner on a slot load or undo.
    static uint32_t retry_owner = 0;
    if (g_cc_retry_all) {
        retry_owner = g_who_played;
        g_cc_retry_all = false;
        by_ped.clear();
    }
    const bool active = session && !copy && !over.empty() && !g_bs_on && g_cc_who == g_who_played &&
                        (!g_subj.on || (!g_subj.cross && g_subj.who == g_who_played)) &&
                        ped == player_ptr() && story_model(g_who_played, ped);
    if (active) {
        session->observe(ped, retry_owner == g_who_played);
        retry_owner = 0;
    }
    for (uint32_t id : g_cc_retry)  // a slider just moved: try that control again (on every body)
        for (auto& [bp, pf] : by_ped) {
            pf.fights.erase(id);
            pf.let_go.erase(id);
        }
    g_cc_retry.clear();
    // GUESS FL1: retain animation conflicts on the actual player through a long edit.
    static uintptr_t played_ped = 0;
    // F5's subject also calls do_shape with copy=false. Keep the actual player's
    // entry protected during the periodic sweep even with many stand-ins.
    if (!copy && !(g_subj.on && ped == g_subj.ptr))
        played_ped = ped;
    if (by_ped.size() > 24 || (!by_ped.count(ped) && by_ped.size() > 8))
        for (auto bi = by_ped.begin(); bi != by_ped.end();)  // gone peds (and an address used again later starts fresh)
            bi = bi->first != played_ped && g_now - bi->second.seen > 10.0 ? by_ped.erase(bi) : std::next(bi);
    if (auto bi = by_ped.find(ped); bi != by_ped.end() && ped != played_ped && g_now - bi->second.seen > 10.0)
        by_ped.erase(bi);
    PedFights& pf = by_ped[ped];
    if (pf.model != model)
        pf = PedFights{}, pf.model = model;
    pf.seen = g_now;
    auto& fights = pf.fights;
    auto& let_go = session ? session->left : pf.let_go;
    bool waiting = false;
    for (auto& [id, v] : eff) {
        auto it = std::find_if(cur.begin(), cur.end(), [&](const Dof& d) { return d.id == id; });
        if (it == cur.end())
            continue;
        bool probe = false;
        if (let_go.count(id)) {
            if (active && over.count(id) && it->has) {
                probe = session->probe(id, it->value, v, waiting);
                if (!let_go.count(id))
                    fights.erase(id);  // confirmed on a later read
            }
            if (!probe) {
                if (session)
                    ++present;  // still on the body for the stand-in's settled test
                continue;
            }
        }
        ++present;
        if (!it->has || std::fabs(it->value - v) > 1e-4f) {
            auto& f = fights[id];
            const float gv = it->has ? it->value : 0.f;
            if (session) {
                if (!probe && session->skip(f, model, id, v, gv, "shape", active && over.count(id)))
                    continue;
            } else {
                // F5CLEAN GUESS S3. 16:23:10.571 and 16:26:04.201: 46 rewrites on each
                // fresh stand-in. Respect a fight already lost on the actual played body
                // only for this control and the same two values. A slider retry, change of
                // character, load or new source clears both records above. No writes here.
                if (g_cfg.f5_body_calm && id == 0x03c7fcdd && !copy && g_subj.on && !g_subj.cross &&
                    g_subj.ptr == ped && g_subj.who == g_who_played && g_subj.real_who == g_who_played &&
                    played_ped && played_ped != ped && it->has && !f.n) {
                    const auto player = by_ped.find(played_ped);
                    if (player != by_ped.end() && player->second.let_go.count(id)) {
                        const auto old = player->second.fights.find(id);
                        if (old != player->second.fights.end() && old->second.gv == gv && old->second.ours == v) {
                            let_go.insert(id);
                            logf("F5CLEAN body: inherited settled %08x on the editor copy (game %.3f, look %.3f)", id, gv, v);
                            continue;
                        }
                    }
                }
                if (g_now - f.t > 3.0)
                    f = {0, g_now, gv, 0};
                else if (std::fabs(gv - f.gv) > 1e-4f)
                    ++f.moved, f.gv = gv;
                const bool mine = over.count(id) > 0;  // a slider the user set
                if (++f.n > 45 || (!mine && f.n > 8 && f.moved >= 3)) {
                    f.ours = v;
                    let_go.insert(id);
                    logf("shape: the game keeps setting control %08x to %.3f (the person's %.3f), %d times in %.1f s%s - left to the game on this ped", id, gv, v, f.n, g_now - f.t,
                         !mine && f.n <= 45 ? " with moving values (animated, not a slider the user set)" : "");
                    continue;
                }
            }
            if (n < 12) {
                char b[64];
                snprintf(b, sizeof b, "%08x %s%.3f->%.3f ", id, it->has ? "" : "(unset)", it->has ? it->value : 0.f, v);
                what += b;
            }
            set_param(s, id, v);
            if (!copy)
                wrote[id] = v;
            ++n;
        } else if (session) {
            const auto f = fights.find(id);
            if (f != fights.end() && f->second.t != g_now)
                fights.erase(f);  // don't count an immediate read of our write on the same tick
        }
    }
    // The editor's copy: is its body the character's yet (see Subj)? Anything written, another number of the held values
    // on the body, the look not in place, a gap in the passes, or under half of the held values on it: the calm starts
    // again. (Seen 12-10: a copy read 0.6 s after it came still had the game's values in the controls its look had just
    // brought, and they went into the record of the one standing in the world. A pass 0.03 s after it came had found
    // nothing to write: those controls were not on the body yet.)
    if (!copy && g_subj.on && !g_subj.cross && ped == g_subj.ptr) {
        if (waiting || n > 0 || present != g_subj.present || !g_subj.look_in || g_now - g_subj.pass_at > 0.25 || static_cast<size_t>(present) * 2 < eff.size())
            g_subj.calm_since = g_now;
        g_subj.present = present, g_subj.pass_at = g_now;
        g_subj.held = eff;
        g_subj.let.assign(let_go.begin(), let_go.end());
        const bool calm = g_now - g_subj.calm_since >= (g_subj.settled_once ? 0.2 : 1.0);
        if (calm && !g_subj.settled_once)
            logf("shape: the editor's copy has the character's body %.2f s after it came (%d of %zu held values are on it; the look is in place and nothing was written for a second)",
                 g_now - g_subj.since, present, eff.size());
        g_subj.shaped = calm;
        if (calm)
            g_subj.settled_once = true;
    }
    if (!copy) {  // the truth about the body it is written on, every 10 s: what the editor has against what the body has
        static double chk = 0;
        if (g_now >= chk) {
            chk = g_now + 10.0;
            const auto now2 = dofs_of(s);
            int diff = 0, miss = 0;
            std::string ex;
            for (auto& [id, v] : eff) {
                auto it = std::find_if(now2.begin(), now2.end(), [&](const Dof& d) { return d.id == id; });
                if (it == now2.end()) {
                    ++miss;
                    continue;
                }
                if (std::fabs((it->has ? it->value : 0.f) - v) > 2e-3f) {
                    if (++diff <= 6) {
                        char b[64];
                        snprintf(b, sizeof b, "%08x has %.3f wants %.3f%s; ", id, it->has ? it->value : 0.f, v, let_go.count(id) ? " (left to the game)" : "");
                        ex += b;
                    }
                }
            }
            logf("shape check: body %p (%s) - %zu values from the editor (%zu sliders), %d differ, %d not on this body, %zu left to the game; just wrote %d. %s", reinterpret_cast<void*>(ped),
                 g_subj.on ? "the editor's copy" : "the real one", eff.size(), over.size(), diff, miss, let_go.size(), n, ex.c_str());
        }
    }
    static int last_n = -1;
    static std::unordered_map<std::string, int> said;
    if (n && !said.count(what) && said.size() < 200) {
        ++said[what];
        logf("shape: wrote %d body controls (game value -> the person's): %s", n, what.c_str());
    }
    last_n = n;
}
// nopoll N2c (12-11): one body control on a person of the world or the world copy (their keepers run every 0.25 s).
// Written only where the body differs, and left to the game on that body when the game keeps setting it back: more
// than cap set-backs within win seconds, or - for a control the user did not set - more than 3 set-backs with the game's
// value moving (animated). Before: a person's saved values were written 4x a second with no check and no limit, the
// world copy's up to 40 times per control. 1 written, 0 nothing to do, -1 left to the game.
struct CtlHold {
    std::unordered_map<uint32_t, CtlFight> f;
    std::unordered_map<uint32_t, float> let_go;  // id -> our value when it was let go (a new value of ours: tried again)
};
int ctl_put(CtlHold& H, uintptr_t st, uint32_t id, float v, bool has, float gv, bool user, int cap, double win, const char* who, uintptr_t ped,
            uint64_t body_model = 0)
{
    if (auto* session = f5_controls(body_model)) {
        if (session->left.count(id))
            return -1;
        if (has && std::fabs(gv - v) <= 2e-3f) {
            H.f.erase(id);
            return 0;
        }
        if (session->skip(H.f[id], body_model, id, v, gv, who))
            return -1;
        set_param(st, id, v);
        return 1;
    }
    if (auto lg = H.let_go.find(id); lg != H.let_go.end()) {
        if (std::fabs(lg->second - v) <= 2e-3f)
            return -1;
        H.let_go.erase(lg);  // our value changed since (a slider, a new record): the game's hold on it is asked again
        H.f.erase(id);
    }
    if (has && std::fabs(gv - v) <= 2e-3f)
        return 0;
    CtlFight& f = H.f[id];
    // the body still shows what we wrote last: our own value moved (the editor's slider, a new record), the game did
    // not set it back - written without counting (review 12-11: four slider steps let a control go on the world copy)
    if (!(f.wrote && has && std::fabs(gv - f.ours) <= 2e-3f)) {
        if (f.n == 0 || g_now - f.t > win)
            f.n = 0, f.t = g_now, f.gv = gv, f.moved = 0;
        else if (std::fabs(gv - f.gv) > 1e-4f)
            ++f.moved, f.gv = gv;
        if (++f.n > cap || (!user && f.n > 3 && f.moved >= 2)) {
            H.let_go[id] = v;
            logf("%s: the game keeps setting control %08x to %.3f (ours %.3f) on ped %p, %d times in %.1f s%s - left to the game on this ped", who, id, gv, v,
                 reinterpret_cast<void*>(ped), f.n, g_now - f.t, f.moved >= 2 ? " with moving values" : "");
            return -1;
        }
    }
    f.ours = v, f.wrote = true;
    set_param(st, id, v);
    return 1;
}
void restore_shape(uintptr_t ped)
{
    // Only Lucia owns these two sets of controls. A source change can run
    // before the tick resolves the new player.
    if (g_lucia_dofs.empty() || g_who_played != PERSCHAR_LUCIA || !ped || g_bs_on ||
        (g_subj.on ? (g_subj.cross || g_subj.who != PERSCHAR_LUCIA || ped != g_subj.ptr)
                   : (ped != real_player_ptr() || !who_fresh()))) return;
    const uintptr_t s = store_of(ped);
    if (!s)
        return;
    const auto mine = [](uint32_t id) { return std::any_of(g_lucia_dofs.begin(), g_lucia_dofs.end(), [&](auto& p) { return p.first == id; }); };
    for (auto& [id, v] : g_src_dofs)
        if (!mine(id))
            set_param(s, id, 0.f);  // a control only the look set
    for (auto& [id, v] : g_cc_over)
        if (!mine(id))
            set_param(s, id, 0.f);
    for (auto& [id, v] : g_lucia_dofs)
        set_param(s, id, v);
    logf("shape: put back %zu of Lucia's body controls", g_lucia_dofs.size());
}
std::vector<std::pair<uint32_t, float>> read_body(uintptr_t ped)
{
    std::vector<std::pair<uint32_t, float>> v;
    for (const auto& d : dofs_of(store_of(ped)))
        if (d.has)
            v.emplace_back(d.id, d.value);
    return v;
}
std::string dofs_text(const std::vector<std::pair<uint32_t, float>>& v)
{
    std::string s;
    char b[48];
    for (auto& [id, x] : v)
        if (std::fabs(x) > 1e-4f) {
            snprintf(b, sizeof b, "%08x=%.3f ", id, x);
            s += b;
        }
    return s;
}

// Cutscenes (and some mission beats) show their own copy of Lucia, not the player ped. Find those
// copies in the ped pool and give them the same look. A copy counts as Lucia when it is one of the
// candidate models and wears at least two of Lucia's own identity items (the ones the swap drops),
// or already wears the person's head: the shared story model is also Jason's, so the model alone is not
// enough.
// The game's callback only records the actor. Never call the game, allocate
// or hold the lock across any other work. Cutscenes can dress several copies
// before the next tick. Both consumers need the event for their own actor.
struct OtherDresses {
    struct Entry { uintptr_t actor = 0; uint64_t serial = 0; };
    SRWLOCK lock = SRWLOCK_INIT;
    Entry entries[32]{};
    uint64_t serial = 0;
    uint64_t note(uintptr_t actor) {
        AcquireSRWLockExclusive(&lock);
        Entry* dst = entries;
        for (auto& e : entries) {
            if (e.actor == actor) { dst = &e; break; }
            if (e.serial < dst->serial) dst = &e;
        }
        const auto event = ++serial;
        *dst = {actor, event};
        ReleaseSRWLockExclusive(&lock);
        return event;  // a later callback can already have changed last(actor)
    }
    uint64_t last(uintptr_t actor) {
        uint64_t result = 0;
        AcquireSRWLockShared(&lock);
        for (const auto& e : entries) if (e.actor == actor) { result = e.serial; break; }
        ReleaseSRWLockShared(&lock);
        return result;
    }
} g_other_dresses;
// One decision per actual change. A captured outfit is evidence of what
// the character wore, not an instruction to undo a scripted wardrobe.
struct WorldDress {
    uint64_t serial = 0;
    int revision = -1;
    bool native = false, inspect = true, repaired = false;
    bool update(int gen, bool editing, uint64_t event, bool cut) {
        const bool changed = event && event != serial;
        const bool invalidate = changed || revision != gen || (cut && !native);
        if (editing && revision != gen) native = repaired = false;
        if (cut || (changed && !editing)) native = true;
        if (event) serial = event;
        revision = gen;
        if (invalidate) inspect = true;
        return invalidate;
    }
    bool ask(bool stockPair, bool editing, bool damaged) {
        if (!inspect) return false;
        inspect = false;
        if (!damaged) return !native && (editing || !stockPair);
        if (repaired) return false;
        repaired = true;
        return true;
    }
};
struct CopyState {
    uint32_t pending = 0xFFFFFFFF;
    std::pair<uint64_t, uint64_t> id{};
    double at = 0, next = 0;
    int tries = 0;
    bool logged = false;
    bool has_look = false;  // already wears the look's head: the game's own changes to it are left alone
    double gone_at = 0;     // nopoll N4: not in the scan since then (forgotten after 5 s, not at once: a fresh state = fresh tries)
    uint64_t lo = 0;  // the ped's handle (lo, as PgSeen/Seen): another ped in the same place (within those 5 s) starts fresh
    WorldDress dress;
    uint32_t load = 0;
    uint64_t hi = 0;
};
std::unordered_map<uintptr_t, CopyState> g_copies;
std::unordered_set<uintptr_t> g_wself_peds;  // the unplayed main character in the world: dressed by the editor's record, not here
std::unordered_map<uintptr_t, double> g_editor_peds;  // the editor's copies: never one of Lucia's copies in the world (0 while
                                                       // they stand; after they go, their place is skipped until then)
vise::NativeHandle cc_doll_any();  // creator.inc: the editor's copy from the moment it is made (before it is set up)
std::vector<uint64_t> g_copy_models;
std::vector<Item> g_lucia_ident = {{0x07d27af3, 0x44e21c90}, {0x492eee75, 0x44e21c90}, {0x1058a252, 0x44e21c90},
                                   {0x02b84ee7, 0x44e21c90}, {0xafa8b4c2, 0x44e21c90}};
std::unordered_set<uint64_t> g_models_seen;
// Lucia's own head-side pieces (head, hair base, eyes, teeth ...), from a fresh Lucia in the log of 12-07
// 19:20. The look replaces the first five; the last three are pieces the person's look has as well, so they
// must not be stripped as "the look's". Kept apart from g_lucia_ident, which is used to recognise Lucia.
const std::vector<Item> g_lucia_face = {{0x9b098d4e, 0x44e21c90}, {0x144e6ee3, 0x44e21c90}, {0x2e50b2e8, 0x44e21c90},
                                        {0x5305781b, 0x44e21c90}, {0x776b20b8, 0x44e21c90}, {0xadb206b7, 0x44e21c90},
                                        {0x9a20772d, 0x44e21c90}, {0x72c83830, 0x44e21c90}};

void log_new_models(vise::NativeHandle player)
{
    uintptr_t pp = 0;
    RawPool raw{};
    if (!rd(g_base + RVA_PED_POOL, pp) || pp < 0x10000 || !rd(pp, raw) || raw.storage < 0x10000 || raw.slots < 0x10000 ||
        raw.stride < 0x40 || raw.stride > 0x4000 || !raw.capacity || raw.capacity > 16384 || !raw.mask)
        return;
    std::vector<uint32_t> st(raw.capacity);
    if (!readable(raw.slots, st.size() * 4) || !safe_read(raw.slots, st.data(), st.size() * 4))
        return;
    std::string l;
    for (size_t i = 0; i < st.size(); ++i) {
        if ((st[i] & raw.mask) != raw.mask)
            continue;
        const uintptr_t p = raw.storage + i * raw.stride;
        uintptr_t arch = 0;
        uint64_t m = 0;
        if (!rd(p + 0x20, arch) || arch < 0x10000 || !rd(arch + 0x60, m) || !m)
            continue;
        if (g_models_seen.insert(m).second && g_models_seen.size() < 400) {
            char b[24];
            snprintf(b, sizeof b, "%016llx ", (unsigned long long)m);
            l += b;
        }
    }
    (void)player;
    if (!l.empty())
        logf("new ped models in the world: %s", l.c_str());
}

bool single_spawning=false;
void dress_copies(vise::NativeHandle player)
{
    if(single_spawning)return;
    if (g_src_items.empty() || g_lucia_ident.size() < 2)
        return;
    static double next_scan = 0;
    static std::vector<std::pair<uintptr_t, vise::NativeHandle>> found;
    static int back_seen = 0;
    if (back_seen != g_back_gen) {
        back_seen = g_back_gen;
        for (auto& [cp, ccs] : g_copies)
            ccs.tries = 0;
    }
    if (g_now >= next_scan) {
        next_scan = g_now + 0.25;
        found.clear();
        for (uint64_t m : g_copy_models)
            for (auto& pg : peds_of_model(m, player))
                found.push_back(pg);
        static double next_models = 0;
        if (g_now >= next_models) {
            next_models = g_now + 3.0;
            log_new_models(player);
        }
        // forget copies that are gone (nopoll N4: after 5 s out of the scan - one scan without them started their tries
        // and their 1 s wait over, so a copy that came and went from the list was dressed again at once)
        for (auto it = g_copies.begin(); it != g_copies.end();) {
            const bool still = std::any_of(found.begin(), found.end(), [&](auto& f) { return f.first == it->first; });
            if (still)
                it->second.gone_at = 0;
            else if (it->second.gone_at <= 0)
                it->second.gone_at = g_now;
            if (!still && g_now - it->second.gone_at > 5.0) {
                if (coll_valid(it->second.pending))
                    coll_release(it->second.pending);
                it = g_copies.erase(it);
            } else
                ++it;
        }
    }
    vise::NativeCall movie{};
    const bool other = g_who_played != PERSCHAR_LUCIA;
    const bool cut = other && call(0x5729033625EDA6F2ULL,movie) && movie.return_bool();
    const vise::NativeHandle dany = cc_doll_any();
    for (auto& [p, g] : found) {
        if (g_wself_peds.count(p) || (g_subj.on && p == g_subj.ptr) || (dany.valid() && g.lo == dany.lo && g.hi == dany.hi))
            continue;
        if (auto it = g_editor_peds.find(p); it != g_editor_peds.end()) {
            if (it->second <= 0 || g_now < it->second)
                continue;
            g_editor_peds.erase(it);
        }
        auto& cs = g_copies[p];
        if (cs.lo != g.lo || cs.hi != g.hi || cs.load != g_load_over_gen) {  // a new ped in this place (a cutscene swaps them): nothing of the old one's
            if (coll_valid(cs.pending))
                coll_release(cs.pending);
            cs = CopyState{};
            cs.lo = g.lo;
            cs.hi = g.hi;
            cs.load = g_load_over_gen;
        }
        if (!other) cs.dress = {};
        if (other && cs.dress.update(g_back_gen,false,g_other_dresses.last(p),cut)) {
            if (coll_valid(cs.pending)) coll_release(cs.pending);
            cs.pending = 0xFFFFFFFF;
        }
        if (cut) continue;
        if (cs.dress.native && !coll_valid(cs.pending)) {
            if (!cs.dress.inspect) continue;
            const auto current = capture(g);
            if (current.empty() || !cs.dress.ask(false,false,story_body::stripped(PERSCHAR_LUCIA,current))) continue;
            cs.next = 0;
        }
        if (coll_valid(cs.pending)) {
            if (request_loaded(cs.id)) {
                const bool ok = (!cs.dress.native || story_body::stripped(PERSCHAR_LUCIA,capture(g))) &&
                    (!other || cs.dress.serial == g_other_dresses.last(p)) && apply_request(g, cs.id);
                logf("copy %p: look applied=%d after %.1fs", reinterpret_cast<void*>(p), ok, g_now - cs.at);
                coll_release(cs.pending);
                cs.pending = 0xFFFFFFFF;
            } else if (g_now - cs.at > 15) {
                coll_release(cs.pending);
                cs.pending = 0xFFFFFFFF;
            }
            continue;
        }
        if (cs.has_look && g_cfg.frame && g_src_frame > 0 && !face_only_on())
            frame_set(p, (g_who_played == PERSCHAR_LUCIA ? cc_frame(g_src_frame) : g_src_frame) - 1.f);
        if (cs.has_look && g_cfg.shape)
            do_shape(p, true);  // every frame: the game resets the head shape when a shop swaps a piece
        if (g_now < cs.next)
            continue;
        cs.next = g_now + 1.0;
        const auto items = capture(g);
        if (items.empty())
            continue;
        int ident = 0;
        bool has_src_head = false;
        for (const auto& i : items) {
            if (contains(g_lucia_ident, i.h))
                ++ident;
            if (i.h == g_src_head)
                has_src_head = true;
        }
        if (ident < 2 && !has_src_head) {
            cs.has_look = false;  // (review 12-11: no size/shape hold on one that is not Lucia)
            continue;  // not Lucia (Jason or someone else on the shared model)
        }
        if (!cs.logged) {
            cs.logged = true;
            logf("Lucia copy found: ped %p model %016llx, %zu items, %d of Lucia's own", reinterpret_cast<void*>(p),
                 (unsigned long long)entity_model(g), items.size(), ident);
            logf("frame of copy  : %s", pn_frame(p).c_str());
        }
        cs.has_look = has_src_head;
        if (has_src_head) {
            // A copy that already is the person (shop mirror, barber chair, cutscene after the first
            // apply): whatever the game changes on it now is a shop preview or the game's own
            // outfit. Re-applying the look here made the head and glasses flicker.
            if (g_cfg.shape)
                do_shape(p, true);
            cs.tries = 0;
            continue;
        }
        // nopoll N4: while the editor is open the played body stands in the world and the editor's copy is the player
        // ped - the played body is not one of Lucia's copies then (HANDOVER-game3: it was re-dressed 6x in 4 s at one
        // opening, "look applied=1" 28x with the editor open against 2x closed). Only the dressing is skipped: with the
        // look's head on her her size and body stay held above (has_look); her pieces are the editor's business (the
        // close puts the copy's list on her in one write).
        if (g_subj.on && p == real_player_ptr()) {
            static uintptr_t said = 0;
            if (said != p) {
                said = p;
                logf("copy %p: the played body while the editor is open - not dressed as a copy", reinterpret_cast<void*>(p));
            }
            continue;
        }
        const auto want = want_from(items);
        if (converged(items, want)) {
            if (g_cfg.shape)
                do_shape(p, true);
            cs.tries = 0;
            continue;
        }
        if (++cs.tries > 6) {
            if (cs.tries == 7)
                logf("copy %p: the look does not stick - leaving it", reinterpret_cast<void*>(p));
            continue;
        }
        const uint32_t c = coll_new();
        if (!coll_valid(c))
            continue;
        if (insert_items(c, want, nullptr, nullptr) > 0) {
            coll_release(c);
            --cs.tries;  // not a failed try: the person is out of memory
            src_gone("her items were refused (cutscene copy)");
            continue;
        }
        internal_request(c);
        cs.pending = c;
        cs.id = coll_request_id(c);
        cs.at = g_now;
        if (g_cfg.shape)
            do_shape(p, true);
    }
}


// ------------------------------------------------------------------------------------------------
// The trainer menu's extension entry (vise-menu.asi) and the ini writer: used by both builds.
// ------------------------------------------------------------------------------------------------
extern "C" {
typedef uint64_t lk_handle_t;
typedef void(VISE_CALL* lk_action_fn)(void* user);
typedef void(VISE_CALL* lk_toggle_fn)(void* user, int32_t enabled);
struct lk_ext_v1 {
    uint32_t size;
    uint16_t abi_major, abi_minor;
    vise_status_t(VISE_CALL* register_submenu)(const char* page_id, const char* title, const char* description, lk_handle_t* out);
    vise_status_t(VISE_CALL* unregister_submenu)(lk_handle_t h);
    vise_status_t(VISE_CALL* register_action)(const char* page_id, const char* label, const char* description, lk_action_fn fn, void* user, lk_handle_t* out);
    vise_status_t(VISE_CALL* register_toggle)(const char* page_id, const char* label, const char* description, int32_t initial, lk_toggle_fn fn, void* user, lk_handle_t* out);
    vise_status_t(VISE_CALL* unregister_item)(lk_handle_t h);
    vise_status_t(VISE_CALL* set_toggle_state)(lk_handle_t h, int32_t enabled);
};
}
// Two copies of vise-menu.asi can be loaded (mods\ and mods\plugins\) and only one of them draws:
// every entry goes into each copy. A handle given out here stands for one handle per copy.
struct LkFan {
    std::mutex mx;
    std::vector<const lk_ext_v1*> exts;
    std::vector<std::vector<lk_handle_t>> h;  // handle n (1-based) -> one per copy (0 = refused there)
} g_lkfan;
template <class F>
vise_status_t lk_fan_add(lk_handle_t* out, F f)
{
    std::lock_guard<std::mutex> lk(g_lkfan.mx);
    std::vector<lk_handle_t> hs;
    bool any = false;
    for (const lk_ext_v1* e : g_lkfan.exts) {
        lk_handle_t x = 0;
        if (f(e, &x) == VISE_OK)
            any = true;
        else
            x = 0;
        hs.push_back(x);
    }
    if (!any)
        return static_cast<vise_status_t>(1);
    g_lkfan.h.push_back(std::move(hs));
    if (out)
        *out = g_lkfan.h.size();
    return VISE_OK;
}
vise_status_t VISE_CALL lk_fan_sub(const char* id, const char* t, const char* d, lk_handle_t* out)
{
    return lk_fan_add(out, [&](const lk_ext_v1* e, lk_handle_t* x) { return e->register_submenu(id, t, d, x); });
}
vise_status_t VISE_CALL lk_fan_act(const char* id, const char* l, const char* d, lk_action_fn fn, void* u, lk_handle_t* out)
{
    return lk_fan_add(out, [&](const lk_ext_v1* e, lk_handle_t* x) { return e->register_action ? e->register_action(id, l, d, fn, u, x) : static_cast<vise_status_t>(1); });
}
vise_status_t VISE_CALL lk_fan_tog(const char* id, const char* l, const char* d, int32_t init, lk_toggle_fn fn, void* u, lk_handle_t* out)
{
    return lk_fan_add(out, [&](const lk_ext_v1* e, lk_handle_t* x) { return e->register_toggle(id, l, d, init, fn, u, x); });
}
template <class F>
vise_status_t lk_fan_each(lk_handle_t h, F f)
{
    std::lock_guard<std::mutex> lk(g_lkfan.mx);
    if (h == 0 || h > g_lkfan.h.size())
        return static_cast<vise_status_t>(1);
    const auto& hs = g_lkfan.h[h - 1];
    for (size_t i = 0; i < hs.size() && i < g_lkfan.exts.size(); ++i)
        if (hs[i])
            f(g_lkfan.exts[i], hs[i]);
    return VISE_OK;
}
vise_status_t VISE_CALL lk_fan_unsub(lk_handle_t h)
{
    return lk_fan_each(h, [](const lk_ext_v1* e, lk_handle_t x) { e->unregister_submenu(x); });
}
vise_status_t VISE_CALL lk_fan_unitem(lk_handle_t h)
{
    return lk_fan_each(h, [](const lk_ext_v1* e, lk_handle_t x) { if (e->unregister_item) e->unregister_item(x); });
}
vise_status_t VISE_CALL lk_fan_set(lk_handle_t h, int32_t on)
{
    return lk_fan_each(h, [on](const lk_ext_v1* e, lk_handle_t x) { e->set_toggle_state(x, on); });
}
const lk_ext_v1 g_lkfan_ext = {sizeof(lk_ext_v1), 1, 0, &lk_fan_sub, &lk_fan_unsub, &lk_fan_act, &lk_fan_tog, &lk_fan_unitem, &lk_fan_set};
const lk_ext_v1* lk_find()
{
    std::lock_guard<std::mutex> lk(g_lkfan.mx);
    if (!g_lkfan.exts.empty())
        return &g_lkfan_ext;
    HMODULE mods[1024];
    DWORD need = 0;
    if (!EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &need))
        return nullptr;
    typedef const lk_ext_v1*(VISE_CALL * get_fn)(void);
    const size_t n = std::min<size_t>(need / sizeof(HMODULE), std::size(mods));
    for (size_t i = 0; i < n; ++i) {
        wchar_t path[MAX_PATH] = {};
        if (!GetModuleFileNameW(mods[i], path, MAX_PATH))
            continue;
        const wchar_t* base = wcsrchr(path, L'\\');
        if (_wcsicmp(base ? base + 1 : path, L"vise-menu.asi") != 0)
            continue;
        auto get = reinterpret_cast<get_fn>(GetProcAddress(mods[i], "vise_menu_get_ext_v1"));
        const lk_ext_v1* e = get ? get() : nullptr;
        if (e && e->size >= sizeof(lk_ext_v1) && e->abi_major == 1 && e->register_submenu && e->unregister_submenu && e->register_toggle && e->set_toggle_state &&
            std::find(g_lkfan.exts.begin(), g_lkfan.exts.end(), e) == g_lkfan.exts.end()) {
            g_lkfan.exts.push_back(e);
            logf("menu: Become/look entries go into the trainer menu at %ls", path);
        }
    }
    return g_lkfan.exts.empty() ? nullptr : &g_lkfan_ext;
}
// Sets key=value in the ini, keeping every other line; the mod reads the file again within a second.
void ini_set(const char* key, const std::string& value)
{
    const auto path = g_dir / MM_BASE L".ini";
    std::vector<std::string> lines;
    if (FILE* f = _wfopen(path.c_str(), L"rb")) {
        char line[8192];
        while (fgets(line, sizeof line, f))
            lines.emplace_back(line);
        fclose(f);
    }
    const std::string want = std::string(key) + "=" + value;
    bool done = false;
    for (auto& l : lines) {
        const std::string t = trim(l);
        const auto eq = t.find('=');
        if (t.empty() || t[0] == '#' || t[0] == ';' || eq == std::string::npos || trim(t.substr(0, eq)) != key)
            continue;
        const bool crlf = l.size() >= 2 && l[l.size() - 2] == '\r';
        l = want + (crlf ? "\r\n" : "\n");
        done = true;
    }
    if (!done) {
        if (!lines.empty() && !lines.back().empty() && lines.back().back() != '\n')
            lines.back() += "\n";
        lines.push_back(want + "\n");
    }
    const auto tmp = g_dir / MM_BASE L".ini.tmp";
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f) {
        logf("menu: could not write %s to the ini", want.c_str());
        return;
    }
    for (const auto& l : lines)
        fputs(l.c_str(), f);
    fclose(f);
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
        logf("menu: could not replace the ini (error %lu)", GetLastError());
    else
        logf("menu: %s written to " MM_NAME ".ini", want.c_str());
    g_cfg_check = -10;  // read it now
}
void lk_write(const char* key, bool on) { ini_set(key, on ? "1" : "0"); }

// ------------------------------------------------------------------------------------------------
// "Become someone": another person's look on Lucia. One machine for every person; only
// the model the look is read from changes (ini: source_model / source_kit, written by the menu).
// ADULTS ONLY, fail closed, in both builds: the look is taken only from a person whose head is on the game
// data's list of adult heads, who wears nothing from a child's wardrobe, and whose body length is at least the
// adult minimum. Anything unreadable is a no. Fixed in code on purpose: not an ini setting.
// ------------------------------------------------------------------------------------------------
// Body length floor: the game gives its adult people sizes in steps (measured: 1.310 1.352 1.393 1.435 1.476 1.514);
// the old floor 1.34 refused the smallest step of the same adult models. 1.29 is under every size seen on an adult.
constexpr float SRC_MIN_STATURE = 1.29f;
float src_stature(uintptr_t p);  // from the model's size factor
#include "people_adult.inc"
// A named person whose OWN head part carries the game's adult age letter (y young adult, m middle-aged, o older) in
// its name: the head belongs to that one model. People with a kid / infant head or a child's name are on CHILD_MODELS.
bool model_adult(uint64_t m) { return m && std::binary_search(std::begin(ADULT_MODELS), std::end(ADULT_MODELS), m); }
bool model_child(uint64_t m) { return m && std::binary_search(std::begin(CHILD_MODELS), std::end(CHILD_MODELS), m); }
bool complete_look_legs(uint64_t model, std::vector<Item>& items)
{
    if (!g_cfg.body_meshes || !model_adult(model) || model_child(model) ||
        !story_body::complete_lower(model,items)) return false;
    logf("whole look: model %016llx missing lower body, paired %08x with torso %08x",
         (unsigned long long)model,items.back().h,story_body::inspect(items).u.h);
    return true;
}
bool src_adult(const std::vector<Item>& worn, uintptr_t p, uint64_t model, std::string& why, float st_known = -1.f)
{
    if (worn.empty()) {
        why = "what they wear could not be read";
        return false;
    }
    if (model_child(model)) {
        why = "the game's data names this person a child";
        return false;
    }
    bool head = model_adult(model), child = false;
    for (const auto& it : worn) {
        head = head || std::binary_search(std::begin(zt::HEADS), std::end(zt::HEADS), it.h);
        child = child || std::binary_search(std::begin(zt::CHILD_ITEMS), std::end(zt::CHILD_ITEMS), it.h);
    }
    if (child) {
        why = "wears something from a child's wardrobe";
        return false;
    }
    if (!head) {
        why = "no adult head: neither a head on the game's list of adult heads nor a person with an adult head of their own";
        return false;
    }
    const float st = st_known >= 0 ? st_known : (p ? src_stature(p) : 0.f);
    if (!(st >= SRC_MIN_STATURE)) {
        char b[96];
        snprintf(b, sizeof b, "body length %.3f is under the adult minimum %.2f (or not readable)", st, SRC_MIN_STATURE);
        why = b;
        return false;
    }
    return true;
}

// A person as read once (pieces, body length, size, body controls), kept in modmee_person_<model>.txt: the next
// pick of that person needs no hidden copy. Written only after the adults-only check passed, and checked again
// with the same check every time it is read (a file is never trusted).
struct PersonRead {
    uint64_t model = 0;
    float stature = 0, frame = 0;
    std::vector<Item> items;
    std::vector<std::pair<uint32_t, float>> dofs;
    bool sure = false;  // the body controls were read with the person fully there (an empty list is then their real one)
};
std::filesystem::path person_file(uint64_t model)
{
    wchar_t b[64];
    swprintf(b, 64, L"modmee_person_%016llx.txt", (unsigned long long)model);
    return g_dir / L"modmee_people" / b;
}
void person_save(const PersonRead& r)
{
    if (!r.model || r.items.size() < 3)
        return;
    std::error_code ec;
    std::filesystem::create_directories(g_dir / L"modmee_people", ec);
    if (FILE* f = _wfopen(person_file(r.model).c_str(), L"wb")) {
        fprintf(f, "person %016llx %.6f %.6f\n", (unsigned long long)r.model, r.stature, r.frame);
        for (const auto& i : r.items)
            fprintf(f, "item %08x %08x\n", i.h, i.v);
        for (const auto& [id, v] : r.dofs)
            fprintf(f, "dof %08x %.6f\n", id, v);
        if (r.sure || !r.dofs.empty())
            fprintf(f, "sure 1\n");
        fclose(f);
    }
}
// People the adult check refused when everyone was read: the list does not offer them any more. (A pick of anyone
// still goes through the adult check every time; this only keeps the list free of people who cannot be taken.)
std::unordered_set<uint64_t> g_not_offered;
bool g_not_offered_read = false;
void not_offered_load()
{
    g_not_offered_read = true;
    g_not_offered.clear();
    if (FILE* f = _wfopen((g_dir / L"modmee_people" / L"not_offered.txt").c_str(), L"rb")) {
        char line[64];
        while (fgets(line, sizeof line, f))
            if (const uint64_t m = _strtoui64(line, nullptr, 16))
                g_not_offered.insert(m);
        fclose(f);
    }
}
bool not_offered(uint64_t model)
{
    if (!g_not_offered_read)
        not_offered_load();
    return g_not_offered.count(model) != 0;
}
void not_offered_add(uint64_t model)
{
    if (not_offered(model))
        return;
    g_not_offered.insert(model);
    std::error_code ec;
    std::filesystem::create_directories(g_dir / L"modmee_people", ec);
    if (FILE* f = _wfopen((g_dir / L"modmee_people" / L"not_offered.txt").c_str(), L"ab")) {
        fprintf(f, "%016llx\n", (unsigned long long)model);
        fclose(f);
    }
}
bool person_known(uint64_t model)
{
    std::error_code ec;
    return std::filesystem::exists(person_file(model), ec);
}
bool person_load(uint64_t model, PersonRead& r, std::string* why_out = nullptr)
{
    r = PersonRead{};
    FILE* f = _wfopen(person_file(model).c_str(), L"rb");
    if (!f)
        return false;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        unsigned a = 0, b = 0;
        unsigned long long m = 0;
        float x = 0, y = 0;
        if (sscanf(line, "person %llx %f %f", &m, &x, &y) == 3)
            r.model = m, r.stature = x, r.frame = y;
        else if (sscanf(line, "item %x %x", &a, &b) == 2 && r.items.size() < 400)
            r.items.push_back({a, b});
        else if (sscanf(line, "dof %x %f", &a, &x) == 2 && r.dofs.size() < 2000)
            r.dofs.emplace_back(a, x);
        else if (!strncmp(line, "sure 1", 6))
            r.sure = true;
    }
    fclose(f);
    if (!r.dofs.empty())
        r.sure = true;
    std::string why;
    if (r.model != model || r.items.size() < 3 || !src_adult(r.items, 0, model, why, r.stature)) {
        if (why_out)
            *why_out = why;
        r = PersonRead{};
        return false;
    }
    if (!(r.frame > 0.8f && r.frame < 1.25f))
        r.frame = 0;
    return true;
}

uint64_t g_src_active = 0;       // the model the look in use was read from
bool g_src_force = false;        // read the look again although the model is the same (another person of it)
double g_src_since = 0;
void live_begin(bool jason, bool editor);
void live_cancel();
uint16_t g_old_word = 0;         // the look used before stays in memory until the new one is on her
uint32_t g_old_hold = 0xFFFFFFFF;
void old_release()
{
    if (g_old_word && g_base && site_ok(S_MODEL_REQUEST_RELEASE)) {
        auto f = reinterpret_cast<void (*)(uint16_t*)>(g_base + S_MODEL_REQUEST_RELEASE.rva);
        f(&g_old_word);
    }
    g_old_word = 0;
    if (g_old_head_word && g_base && site_ok(S_MODEL_REQUEST_RELEASE)) {
        auto f = reinterpret_cast<void (*)(uint16_t*)>(g_base + S_MODEL_REQUEST_RELEASE.rva);
        f(&g_old_head_word);
    }
    g_old_head_word = 0;
    if (coll_valid(g_old_hold))
        coll_release(g_old_hold);
    g_old_hold = 0xFFFFFFFF;
}
void become_back(const char* why)
{
    logf("become: back to the built-in person (%s)", why);
    g_cc_note = std::string("Back to the first look: ") + why + ".";
    ini_set("source_model", "0");
}
// A person's look could not be put on (refused, did not load, could not be read): Lucia's own look.
void become_fail(const char* why)
{
    logf("become: back to Lucia (%s)", why);
    g_cc_note = std::string("Back to Lucia: ") + why + ".";
    ini_set("source_model", "0");
    ini_set("enabled", "0");
}
// The look's model changed (menu or ini): forget what was read and read the new one. Lucia keeps wearing the
// old look, and the game keeps it in memory, until the new one is in place.
void source_reset()
{
    old_load();
    old_release();
    g_old_word = g_wear_word;
    g_wear_word = 0;
    g_old_head_word = g_head_word;
    g_head_word = 0;
    g_head_tried = false;
    g_head_id = INVALID_MODEL_ID;
    g_head_req_at = 0;
    g_head_active = g_cfg.head_model;
    g_old_hold = g_hold;
    g_hold = 0xFFFFFFFF;
    if (coll_valid(g_pending))
        coll_release(g_pending);
    g_pending = 0xFFFFFFFF;
    bool added = false;
    for (const auto& i : g_src_items)
        if (!is_wearable(i.h))
            added = g_old.insert(i.h).second || added;
    if (added)
        old_save();
    if (const uintptr_t pp = player_ptr(); pp && !g_lucia_dofs.empty() && !g_src_dofs.empty() && !(g_subj.on && g_subj.cross))  // (never onto the body of a look's own person)
        restore_shape(pp);
    logf("become: the look now comes from model %016llx (was %016llx)%s", (unsigned long long)g_cfg.src_model, (unsigned long long)g_src_active,
         src_default() ? " - the built-in person" : "");
    g_src_active = g_cfg.src_model;
    g_src_force = false;
    g_src_since = g_now;
    g_src_items.clear();
    g_src_frame = 0;
    g_src_head = 0;
    g_wear_tried = false;
    g_src_id = INVALID_MODEL_ID;
    g_wear_at0 = g_now;
    g_model_req_at = 0;
    g_build = Build::Find;
    g_spawn_ask_at = -1;
    g_build_tries = 0;
    g_spawn_fails = 0;
    g_settle_n = 0;
    g_last_cap.clear();
    g_mped = {};
    g_mped_ours = false;
    g_nostick.clear();
    g_stuck.clear();
    g_fail_streak = 0;
    g_last_want_dump.clear();
    g_want_recent.clear();
    g_lost_at = -1;
    g_shape_tried = false;
    g_shape_hold = 0;
    load_shape();
    g_stage = Stage::WaitModel;
    g_next = g_now;
}

// The person nearest to the player, within 4 m.
std::vector<uintptr_t> g_near_skip;  // the editor's pick: never the stand-in, and not the ones already refused
uint64_t g_near_skip_model = 0;  // ... and never the other main character
bool nearest_person(vise::NativeHandle player, uintptr_t& p_out, vise::NativeHandle& g_out, uint64_t& m_out, float& d_out, float reach = 4.0f)
{
    uintptr_t pp = 0;
    RawPool raw{};
    if (!rd(g_base + RVA_PED_POOL, pp) || pp < 0x10000 || !rd(pp, raw) || raw.storage < 0x10000 || raw.slots < 0x10000 ||
        raw.stride < 0x40 || raw.stride > 0x4000 || !raw.capacity || raw.capacity > 16384 || !raw.mask)
        return false;
    std::vector<uint32_t> st(raw.capacity);
    if (!readable(raw.slots, st.size() * 4) || !safe_read(raw.slots, st.data(), st.size() * 4))
        return false;
    const auto me = coords_of(player);
    float best = reach;
    bool any = false;
    for (size_t i = 0; i < st.size(); ++i) {
        if ((st[i] & raw.mask) != raw.mask)
            continue;
        const uintptr_t p = raw.storage + i * raw.stride;
        uintptr_t arch = 0;
        uint64_t m = 0;
        if (!rd(p + 0x20, arch) || arch < 0x10000 || !rd(arch + 0x60, m) || !m)
            continue;
        if (std::find(g_copy_models.begin(), g_copy_models.end(), m) != g_copy_models.end())
            continue;  // Lucia, or a copy of her
        if ((g_near_skip_model && m == g_near_skip_model) || std::find(g_near_skip.begin(), g_near_skip.end(), p) != g_near_skip.end())
            continue;
        const auto g = entity_guid(p);
        if (!g.valid() || (g.lo == player.lo && g.hi == player.hi) || !exists(g))
            continue;
        const auto c = coords_of(g);
        if (c.x == 0 && c.y == 0 && c.z == 0)
            continue;
        const float d = std::sqrt((c.x - me.x) * (c.x - me.x) + (c.y - me.y) * (c.y - me.y) + (c.z - me.z) * (c.z - me.z));
        if (d < best) {
            best = d;
            p_out = p, g_out = g, m_out = m, d_out = d;
            any = true;
        }
    }
    return any;
}

// The menu: one page with the actions, then pages with the people from the people file (one model name a
// line, optionally "name = Label"). The menu's callbacks run on its own thread: they only note the choice.
struct BecomeMenu {
    const lk_ext_v1* ext = nullptr;
    std::vector<lk_handle_t> pages;
    lk_handle_t clothes_row = 0;
    int clothes_shown = -1;
    double next_try = 0;
    bool said = false, built = false;
    bool other = false;  // built for a character who is not Lucia: one page that says so
} g_bc;
std::vector<std::pair<std::string, std::string>> g_people;  // model name, label
std::vector<std::string> g_bc_ids, g_bc_titles;
uint64_t g_bc_head_next = 0;  // the head person that goes with the next pick (a saved character); 0: a pick takes the mixed head off
std::atomic<int> g_bc_want{-1};     // >= 0: g_people index, -2: the nearest person, -3: back to the built-in person
std::atomic<int> g_bc_clothes{-1};
void VISE_CALL bc_on_action(void* user) { g_bc_want.store(static_cast<int>(reinterpret_cast<intptr_t>(user))); }
void VISE_CALL bc_on_clothes(void*, int32_t on) { g_bc_clothes.store(on ? 1 : 0); }
void people_load()
{
    g_people.clear();
    if (FILE* f = _wfopen((g_dir / MM_BASE L"_people.txt").c_str(), L"rb")) {
        char line[512];
        while (fgets(line, sizeof line, f) && g_people.size() < 4096) {
            std::string l = trim(line);
            if (l.empty() || l[0] == '#' || l[0] == ';')
                continue;
            const auto eq = l.find('=');
            std::string name = trim(l.substr(0, eq)), label = eq == std::string::npos ? std::string() : trim(l.substr(eq + 1));
            if (label.empty()) {  // cs_boobie_ike -> Boobie Ike
                label = name.rfind("cs_", 0) == 0 ? name.substr(3) : name;
                bool up = true;
                for (char& ch : label) {
                    if (ch == '_') {
                        ch = ' ';
                        up = true;
                    } else if (up) {
                        ch = static_cast<char>(toupper(static_cast<unsigned char>(ch)));
                        up = false;
                    }
                }
            }
            if (!name.empty())
                g_people.emplace_back(name, label);
        }
        fclose(f);
    }
    std::sort(g_people.begin(), g_people.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
}
void become_menu_shutdown();
bool bc_other() { return g_who_played && g_who_played != PERSCHAR_LUCIA; }
void become_menu()
{
    if (g_bc.built && g_bc.other != bc_other()) {  // the character played changed: the page is built again for them
        become_menu_shutdown();
        logf("become: the character played changed - the menu page is built again");
    }
    if (g_bc.built || g_now < g_bc.next_try)
        return;
    g_bc.next_try = g_now + 3.0;
    const lk_ext_v1* e = lk_find();
    if (!e || !e->register_action) {
        if (!g_bc.said)
            g_bc.said = true, logf("become: no trainer menu (vise-menu.asi) with action rows - set source_model in the ini instead");
        return;
    }
    if (bc_other()) {  // another person's look only goes onto Lucia: say so instead of rows that cannot work
        lk_handle_t h = 0, row = 0;
        // (the texts name the key that opens the editor: editor_key= in the .ini, F5 unless set; kept for as long as the menu may read them)
        static std::string t_sub, t_row, t_tip;
        t_sub = "For this character: in the editor (" + g_cfg.editor_key + ").";
        t_row = "Use the editor (" + g_cfg.editor_key + ")";
        t_tip = "For this character another person's look is chosen in the editor (" + g_cfg.editor_key + "), on the page 'A person's whole look'.";
        if (e->register_submenu("modmee_become_00", "Modmee: Become someone", t_sub.c_str(), &h) != VISE_OK)
            return;
        g_bc.ext = e;
        g_bc.pages.push_back(h);
        e->register_action("modmee_become_00", t_row.c_str(), t_tip.c_str(),
                           &bc_on_action, reinterpret_cast<void*>(static_cast<intptr_t>(-1)), &row);
        g_bc.built = g_bc.other = true;
        logf("become: this character is not Lucia - the menu page says so and has no people rows");
        return;
    }
    people_load();
    constexpr size_t PER_PAGE = 40;
    const size_t npages = 1 + (g_people.size() + PER_PAGE - 1) / PER_PAGE;
    g_bc_ids.clear();
    g_bc_titles.clear();
    for (size_t i = 0; i < npages; ++i) {
        char id[40];
        snprintf(id, sizeof id, "modmee_become_%02zu", i);
        g_bc_ids.emplace_back(id);
        if (i == 0)
            g_bc_titles.emplace_back("Modmee: Become someone");
        else {
            const size_t a = (i - 1) * PER_PAGE, b = std::min(g_people.size(), a + PER_PAGE) - 1;
            g_bc_titles.push_back("Modmee: People " + g_people[a].second.substr(0, 3) + " - " + g_people[b].second.substr(0, 3));
        }
    }
    lk_handle_t h = 0;
    if (e->register_submenu(g_bc_ids[0].c_str(), g_bc_titles[0].c_str(), "Give Lucia another person's look. Adults only.", &h) != VISE_OK)
        return;
    g_bc.ext = e;
    g_bc.pages.push_back(h);
    lk_handle_t row = 0;
    e->register_action(g_bc_ids[0].c_str(), "Lucia", "Lucia's own look: the mod's look is switched off.", &bc_on_action, reinterpret_cast<void*>(static_cast<intptr_t>(-4)), &row);
    e->register_action(g_bc_ids[0].c_str(), "Become the nearest person", "Stand within 4 m of someone. Their look goes onto Lucia. Adults only.", &bc_on_action,
                       reinterpret_cast<void*>(static_cast<intptr_t>(-2)), &row);
    e->register_toggle(g_bc_ids[0].c_str(), "Wear their clothes too", "Off: Lucia keeps her own clothes, and the wardrobe and shops work as always. On: the person's clothes are held on her and the wardrobe cannot change them.",
                       g_cfg.source_clothes ? 1 : 0, &bc_on_clothes, nullptr, &g_bc.clothes_row);
    g_bc.clothes_shown = g_cfg.source_clothes ? 1 : 0;
    size_t rows = 4;
    for (size_t i = 1; i < npages; ++i) {
        if (e->register_submenu(g_bc_ids[i].c_str(), g_bc_titles[i].c_str(), "People of the story. Pick one to give Lucia their look. Adults only.", &h) != VISE_OK)
            break;
        g_bc.pages.push_back(h);
        for (size_t k = (i - 1) * PER_PAGE; k < std::min(g_people.size(), i * PER_PAGE); ++k)
            if (e->register_action(g_bc_ids[i].c_str(), g_people[k].second.c_str(), g_people[k].first.c_str(), &bc_on_action,
                                   reinterpret_cast<void*>(static_cast<intptr_t>(k)), &row) == VISE_OK)
                ++rows;
    }
    g_bc.built = true;
    logf("become: %zu pages and %zu rows are in the trainer menu (F4 -> Extensions & Custom Menus -> Modmee: Become someone); %zu people listed",
         g_bc.pages.size(), rows, g_people.size());
}
void become_menu_shutdown()
{
    if (g_bc.ext)
        for (lk_handle_t h : g_bc.pages)
            g_bc.ext->unregister_submenu(h);
    g_bc = BecomeMenu{};
}
// Game thread, outside loads: the menu's choices.
void become_tick()
{
    become_menu();
    if (const int c = g_bc_clothes.exchange(-1); c >= 0)
        ini_set("source_clothes", c ? "1" : "0");
    if (g_bc.ext && g_bc.clothes_row && g_bc.clothes_shown != (g_cfg.source_clothes ? 1 : 0) && g_bc_clothes.load() < 0) {
        g_bc.clothes_shown = g_cfg.source_clothes ? 1 : 0;
        g_bc.ext->set_toggle_state(g_bc.clothes_row, g_bc.clothes_shown);
    }
    const int w = g_bc_want.exchange(-1);
    if (w == -1)
        return;
    live_cancel();
    if (w == -2) { live_begin(false, false); return; }
    if (bc_other()) {  // a click that was on its way while the character changed
        logf("become: ignored - not playing Lucia");
        return;
    }
    char hex[24];
    {  // a new body person: the old mixed head never stays on by itself
        const uint64_t hn = w == -4 || w == -2 ? 0 : g_bc_head_next;
        g_bc_head_next = 0;
        if (g_cfg.head_model != hn) {
            snprintf(hex, sizeof hex, "%016llx", (unsigned long long)hn);
            ini_set("head_model", hn ? hex : "0");
        }
    }
    if (w == -4) {  // Lucia herself: the look is switched off (ini: enabled=0), the game puts her own look back
        logf("become: Lucia's own look (chosen in the menu)");
        if (g_cfg.enabled)
            ini_set("enabled", "0");
        return;
    }
    if (!g_cfg.picked || !g_cfg.picked_seen)
        ini_set("picked", "1");
    if (!g_cfg.enabled)
        ini_set("enabled", "1");  // anyone else: the look is on again
    if (w == -3) {
        become_back("chosen in the menu");
        return;
    }
    if (w >= 0 && static_cast<size_t>(w) < g_people.size()) {
        const uint64_t m = vise::game::model_hash64(g_people[w].first.c_str());
        if (!m || model_id_of(m) == INVALID_MODEL_ID) {
            logf("become: '%s' is not a person model this game knows", g_people[w].first.c_str());
            return;
        }
        full_target(PERSCHAR_LUCIA, m);
        logf("become: '%s' (%s), model %016llx", g_people[w].second.c_str(), g_people[w].first.c_str(), (unsigned long long)m);
        g_src_force = true;
        ini_set("source_kit", "0");
        snprintf(hex, sizeof hex, "%016llx", (unsigned long long)m);
        ini_set("source_model", m == DEFAULT_SOURCE_MODEL ? "0" : hex);
    }
}

// Menu choices and the per-tick work of the look part.
// No skeleton reader in this build: body length from the model's size factor (Lucia 0.942 = 1.352 m, a full-size adult 1.000 = 1.435 m).
float src_stature(uintptr_t p)
{
    const float f = frame_of(p);
    return f > 0 ? f * 1.435f : 0.f;
}
std::string pn_frame(uintptr_t) { return "-"; }
std::string pn_addr(uintptr_t) { return "-"; }
void extra_shutdown() {}
void probe_shutdown() {}
#include "naked.inc"

// One page in the trainer menu (vise-menu.asi, F4 -> Extensions & Custom Menus): a person's look or Lucia's own, and shop looks.
// The rows write the same keys the ini has, so the menu and the file never disagree. The menu's callbacks run on
// its own thread: they only note the choice, the game thread (choice_tick) writes the file.
struct LookMenu {
    const lk_ext_v1* ext = nullptr;
    lk_handle_t page = 0, row[2] = {}, naked = 0;
    int shown[2] = {-1, -1}, naked_shown = -1;
    double next_try = 0;
    bool said = false;
} g_lk;
std::atomic<int> g_lk_want[2] = {-1, -1};  // set by the menu's thread: 0/1 = write this, -1 = nothing
const char* const LK_KEY[2] = {"enabled", "custom_looks"};
std::atomic<int> g_lk_naked{-1};
void VISE_CALL lk_on_naked(void*, int32_t on) { g_lk_naked.store(on ? 1 : 0); }

void VISE_CALL lk_on_toggle(void* user, int32_t on)
{
    const intptr_t i = reinterpret_cast<intptr_t>(user);
    if (i >= 0 && i < 2)
        g_lk_want[i].store(on ? 1 : 0);
}
void choice_tick()
{
    if (!g_lk.page && g_now >= g_lk.next_try) {
        g_lk.next_try = g_now + 3.0;
        const lk_ext_v1* e = lk_find();
        if (!e) {
            if (!g_lk.said)
                g_lk.said = true, logf("menu: no trainer menu (vise-menu.asi) with an extension entry - the ini still works; tried again every few seconds");
        } else if (e->register_submenu("modmee_look", "Modmee: Look", "Lucia's own look, or a person's.", &g_lk.page) == VISE_OK) {
            g_lk.ext = e;
            static std::string t_look, t_naked;  // (they name the key that opens the editor: editor_key= in the .ini, F5 unless set)
            t_look = "On: Lucia wears the look of the person you picked (in the editor on " + g_cfg.editor_key + ", or Become someone). Off (the default): her own look.";
            t_naked = "Your character's clothes off until you switch this off. Also in the editor (" + g_cfg.editor_key + "), page Clothes and motion.";
            e->register_toggle("modmee_look", "A person's look", t_look.c_str(), g_cfg.enabled ? 1 : 0, &lk_on_toggle,
                               reinterpret_cast<void*>(static_cast<intptr_t>(0)), &g_lk.row[0]);
            e->register_toggle("modmee_look", "Keep shop haircuts and tattoos", "Lucia's look can keep shop edits. To clear a hairstyle pick, use Hair > Follow game hairstyle.",
                               g_cfg.custom_looks ? 1 : 0, &lk_on_toggle, reinterpret_cast<void*>(static_cast<intptr_t>(1)), &g_lk.row[1]);
            e->register_toggle("modmee_look", "Naked (to adjust the body)", t_naked.c_str(), 0,
                               &lk_on_naked, nullptr, &g_lk.naked);
            g_lk.naked_shown = 0;
            g_lk.shown[0] = g_cfg.enabled, g_lk.shown[1] = g_cfg.custom_looks;
            logf("menu: 'Modmee: Look' is in the trainer menu (F4 -> Extensions & Custom Menus)");
        } else
            g_lk.page = 0;
    }
    if (static bool once = false; !once && g_cfg.picked && !g_cfg.picked_seen)
        once = true, ini_set("picked", "1");  // an install from before the key
    for (int i = 0; i < 2; ++i) {
        const int w = g_lk_want[i].exchange(-1);
        if (i == 0 && w == 1 && !g_cfg.picked) {  // nobody was ever picked: there is no look to switch on
            logf("menu: the look switch stays off - pick a person first (in the editor, or the menu Become someone)");
            g_lk.shown[0] = -1;  // the row is put back to off below
            continue;
        }
        if (w >= 0)
            lk_write(LK_KEY[i], w != 0);
    }
    if (const int w = g_lk_naked.exchange(-1); w >= 0)
        un_manual_set(w != 0);
    nk_tick();
    if (g_lk.ext && g_lk.naked && g_lk.naked_shown != (un_manual_on() ? 1 : 0) && g_lk_naked.load() < 0) {
        g_lk.naked_shown = un_manual_on() ? 1 : 0;
        g_lk.ext->set_toggle_state(g_lk.naked, g_lk.naked_shown);
    }
    if (g_lk.ext && g_lk.page) {  // the ini edited by hand: the rows follow
        const int now[2] = {g_cfg.enabled ? 1 : 0, g_cfg.custom_looks ? 1 : 0};
        for (int i = 0; i < 2; ++i)
            if (g_lk.row[i] && now[i] != g_lk.shown[i] && g_lk_want[i].load() < 0)
                g_lk.ext->set_toggle_state(g_lk.row[i], now[i]), g_lk.shown[i] = now[i];
    }
}
void menu_shutdown()
{
    nk_shutdown();
    if (g_lk.ext && g_lk.page)
        g_lk.ext->unregister_submenu(g_lk.page);
    g_lk = LookMenu{};
}

// ---- freeze and crash tracer ----------------------------------------------------------------------
#include "posehook.inc"
#include "facemesh.inc"
#include "sculpt.inc"
#include "jiggle.inc"
#include "fit.inc"
#include "clothmesh.inc"
#include "other_look.inc"
#include "haircol.inc"
#include "creator.inc"
#include "local_observations.inc"
#include "exact_pick.inc"
#include "skin.inc"
#include "haircol_game.inc"
#include "dressgate.inc"
#include "hairhit.inc"
#include "bodyswap.inc"
#include "rig_actor.inc"
#include "rigcheck.inc"
#include "orig.inc"  // back to the original Lucia or Jason (issue #14)
#include "garment.inc"
#include "story_repair.inc"
#include "body_presets.inc"
#include "bed_body.inc"
#include "cat_reset.inc"  // ui2: a category's Default card (reads orig.inc's lists)
#include "thumbs.inc"  // ui2 build B
#include "twin.inc"  // SMOOTH-c: the editor's twin copy (edit_twin): when the card pictures and portraits are taken (thumbcap.cpp takes them)
#include "impex.inc"  // 12-11: share characters - export / import of saved characters and people of the world
#include "vn.inc"
#ifdef MODMEE_CHARACTER
#include "characters/trial_stream.inc"
#include "characters/trial_add.inc"
#include "characters/validation.inc"
#include "characters/single.inc"
#endif
// The actor and model may already say Lucia while all four equipped parts
// are still Jason's. Only a verified native body can define slider defaults.
// Never promote an edited look or the F5 mirror into a character's base.
using StoryControls = std::vector<std::pair<uint32_t, float>>;
StoryControls read_story_defaults(uint32_t who, uintptr_t actor)
{
    const auto& f = g_story_fix;
    if (!actor || !orig_slot(who) || g_subj.on || g_bs_on || g_pe.on ||
        g_cc_who != who || g_who_played != who || !who_fresh() || actor != real_player_ptr() ||
        f.who != who || f.ptr != actor || f.load != g_load_over_gen || f.blocked ||
        f.verify || f.returning || f.put.st || (f.armed && !f.observed.empty()) || g_story_manual ||
        orig_due_for(who) || coll_valid(g_pending)) return {};
    const auto me = real_player_ped();
    if (!me.valid() || !exists(me) || *bs_unsafe(me, false) || bs_is_body(me) ||
        bs_q(bsn::IS_ENTITY_VISIBLE, me) != 1 || story_alpha(me) <= 0) return {};
    const auto seq = g_story_dresses.load();
    auto worn = capture(me);
    if (!story_body::own(who, story_body::inspect(worn))) return {};
    for (const auto& i : story_appearance(me))
        if (!contains(worn, i.h)) worn.push_back(i);
    if (!story_body::own(who, story_body::inspect(worn))) return {};
    auto values = read_body(actor);
    if (!valid_story_controls(values) ||
        !who_fresh() || real_player_ptr() != actor || !bs_same(me, real_player_ped()) ||
        g_story_dresses.load() != seq || f.load != g_load_over_gen) return {};
    logf("shape: verified %zu native controls for %08x on %p", values.size(), who, reinterpret_cast<void*>(actor));
    return values;
}

bool lucia_defaults(uintptr_t actor)
{
    if (!g_lucia_dofs.empty()) return true;
    static const bool from_disk = lucia_shape_load();
    if (!from_disk) g_lucia_dofs = read_story_defaults(PERSCHAR_LUCIA, actor);
    return !g_lucia_dofs.empty();
}

// A preview has an explicit owner. Only resolve the real player here.
// Do not bind a new set of controls until the live model confirms the ID.
// The preview and real player can wear different looks until F5 closes.
story_body::WornLook g_played_look, g_preview_look;
bool sync_story_actor()
{
    const uint32_t who = played_character();
    const uintptr_t actor = real_player_ptr();
    static uintptr_t last_actor = 0;
    static uint32_t last_load = 0;
    static bool waiting = false;
    const bool ready = story_model(who,actor);
    if (!ready && !waiting)
        logf("story handoff: waiting for matching ID and body (%08x, %016llx)", who, (unsigned long long)sk_model_of(actor));
    if (ready && (waiting || who != g_who_played))
        logf("story handoff: confirmed %08x on %p", who, reinterpret_cast<void*>(actor));
    const bool changed = who != g_who_played || actor != last_actor ||
                         (last_load != g_load_over_gen && g_load_had_screen);
    if ((!ready && !waiting) || (ready && (waiting || changed))) {
        g_shape_hold = g_frame_ped = g_other_frame_ped = 0;
        g_cap = Cap::None;
        g_cap_saved.clear();
        if (coll_valid(g_pending)) {
            coll_release(g_pending);
            g_pending = 0xffffffff;
        }
        g_pending_reset.clear();
        g_played_look = {};
        g_preview_look = {};
        g_gt_pend = g_gt_cur = -1;
        g_wd_keep.drop();
        g_wd_exact = WdExact{};
        g_next = g_now;
    }
    waiting = !ready;
    if (!ready) return false;
    last_actor = actor;
    last_load = g_load_over_gen;
    g_subj.real_who = g_who_played = who;
    if (g_cc_who != who) cc_who_sync();
    return true;
}
#ifndef MODMEE_CHARACTER
#include "imported.inc"
#endif
bool clothing_rgb::busy()
{
    // Temporary outfits can still be replaced by the wardrobe on this tick.
    return (g_cc.open && (su_tryon_on() || wd_copy_asking() || tb_file_set())) ||
           g_bs_sv != 0 || g_bs_sq != 0 || g_bs.st != BodySwap::Off || importRunning || importPending;
}

bool clothing_rgb::eligibleWorld()
{
    // The last departing copy can stay recorded while the NPC keeper is idle.
    // Exclude that copy, and wait for the editor and its release to finish.
    if (g_load_now || g_load_screen || g_cc.open || g_subj.on || g_pe.on || g_bs_on ||
        g_doll.st != CcDoll::Off || g_cc_release.pending || ch_hold() || activity_holds_target(g_who_played))
        return false;
    const auto player = real_player_ptr();
    return player && player != g_doll_leaving && who_fresh();
}

#ifdef MODMEE_CHARACTER
#include "characters/module.inc"
#else
void VISE_CALL on_tick(void*, double dt)
{
    // dressgate.inc: the tick holds the dress gate's lock while it runs - the gate never reads the mod's state while a
    // tick may be changing it (the ticks run on several of the game's threads)
    const int64_t tk_asked = tk_qpc();
    if (!gt_tick_enter())
        return;  // this thread is inside the gate's own work: skipped rather than waiting for itself
    struct TickLock {
        ~TickLock()
        {
            tk_end();
            gt_tick_leave();
        }
    } tick_lock;
    tk_begin(tk_asked);
    if (dt > 0 && dt < 5)
        g_now += dt;
    {  // nopoll counters: once a minute
        static double wc_at = -1;
        if (wc_at < 0 || g_now < wc_at)
            wc_at = g_now;
        if (g_now - wc_at >= 60.0) {
            logf("writes/min: body controls %ld, size %ld, hair names %ld, outfits applied %ld, look dresses %ld (over %.0f s; editor %s)",
                 g_wc.body.exchange(0), g_wc.size.exchange(0), g_wc.hair.exchange(0), g_wc.outfit.exchange(0), g_wc.dress.exchange(0), g_now - wc_at,
                 g_subj.on ? "open" : "closed");
            wc_at = g_now;
        }
    }
    prog_note();
    cc_release_tick();  // FIX3: the pad owner can tick outside the stand-in's program / twin thread
    cc_menu_controls();  // frame-scoped input protection also runs outside the preview script
    vn::tick();  // vn.inc: ViceNet, when it runs in the same game
    tk_lap("start + ViceNet");
    if (g_subj.on) {
        // (12-11, the owner's fight at 02:14 local) The copy's script stopped running the mod for 10 s and came back
        // (the same program 0000002F0D800000 showed him and deleted the copy at 02:14:23.37): it paused, it did not end.
        // The copy can only be touched from that script (any other: the 0.4.0 null-read crash), so the editor waits for
        // it - said at 0.5 s and when it runs again, with how long; the 10 s fallback stays as the last resort.
        static bool wait_said = false;
        static uint32_t waited = 0;
        static double for_since = -1;
        if (g_subj.since != for_since)  // another stand-in (or another visit): nothing waited for yet
            for_since = g_subj.since, wait_said = false, waited = 0;
        // (SMOOTH-c: while the editor's twin copy stands, only in the script thread the twin's shows and hides are filed
        // from - the other thread of the same game script is left out like any other script; twin.inc tw_other_thread)
        g_subj.tick = in_owner_script(g_subj.owner) && !tw_other_thread();
        if (g_subj.tick) {
            if (wait_said)
                logf("stand-in: its script runs the mod again after %.2f s (%u ticks of other scripts meanwhile) - the editor goes on with the same copy",
                     g_now - g_subj.seen, waited);
            wait_said = false, waited = 0;
            g_subj.seen = g_now;
        } else if (g_now - g_subj.seen > 10.0) {  // its script stopped: back to the played character; the copy cannot be deleted from here
            logf("stand-in: its script has not run for 10 s - the editor is back on the played character");
            hh_clear_targets();
            g_subj = Subj{};
            wait_said = false, waited = 0;
        } else {
            ++waited;
            if (!wait_said && g_now - g_subj.seen > 0.5) {
                wait_said = true;
                int slot = -1;
                logf("stand-in: its script (game script %p) has not run the mod for %.2f s while other scripts did (this one %p) - the editor waits for it "
                     "(the copy can only be touched from there); back on the played one only after 10 s",
                     reinterpret_cast<void*>(g_subj.owner), g_now - g_subj.seen, reinterpret_cast<void*>(current_program(slot)));
            }
            cc_cam_lamp();
            return;
        }
    }
    if (g_now - g_cfg_check >= 1.0) {
        g_cfg_check = g_now;
        load_cfg(false);
    }
    if (g_base && g_stage != Stage::Init && !(g_stage != Stage::Broken && in_load()))
        choice_tick();  // every tick, also when the look part is stopped
    tk_lap("hotkeys, commands");
    if (g_base && g_stage != Stage::Init) {
        // "Become someone": the model the look comes from changed, or that person could not be read
        if (g_stage == Stage::Broken && !src_default() && g_src_active == g_cfg.src_model)
            become_fail("that person's look could not be read");
        else if ((g_cfg.src_model != g_src_active || g_cfg.head_model != g_head_active || g_src_force) && !in_load())
            source_reset();
    }
    if (g_stage == Stage::Broken) {
        hh_clear_targets();
        return;
    }

    if (g_stage == Stage::Init) {
        if (!find_image()) {
            if (static bool said = false; g_now > 30 && !said) {
                said = true;
                logf("the game's image is not found yet (no program image of the game's size in the process) - still looking");
            }
            return;
        }
        g_pool_ok = site_ok(S_OUTFIT_LOOKUP) && site_ok(S_LOCK_ENTER) && site_ok(S_LOCK_LEAVE);
        g_req_ok = site_ok(S_OUTFIT_REQUEST);
        g_shape_ok = site_ok(S_ENTITY_FROM_ID) && site_ok(S_SET_FLOAT_PARAM);
        g_wear_ok = site_ok(S_ARCHETYPE_FROM_HASH) && site_ok(S_MODEL_REQUEST) && site_ok(S_MODEL_REQUEST_LOADED) && site_ok(S_PED_OUTFIT_LIST) &&
                    site_ok(S_PED_OUTFIT_ID) && site_ok(S_PED_OUTFIT_LOADED);
        logf("model+outfit request %s", g_wear_ok ? "ok" : "MISMATCH (falls back to the plain model request)");
        g_spawn_ok = site_ok(S_TASK_PIN) && site_ok(S_TASK_UNPIN) && site_ok(S_ENTITY_TO_GUID);
        logf("ped spawn %s", g_spawn_ok ? "ok" : "MISMATCH");
        logf("game image at %p (found by its %s); outfit pool %s, outfit request %s, body controls %s, handle->entity %s", reinterpret_cast<void*>(g_base),
             g_image_how == 2 ? "code" : g_image_how == 3 ? "largest image, each feature checks its own data" : "header",
             g_pool_ok ? "ok" : "MISMATCH", g_req_ok ? "ok" : "MISMATCH", g_shape_ok ? "ok" : "MISMATCH", site_ok(S_HANDLE_TO_ENTITY) ? "ok" : "MISMATCH");
        g_lucia_model = vise::game::model_hash64("player_lucia");
        g_copy_models = {g_lucia_model, 0x6B13B6B43F959856ull};
        for (const char* n : {"cs_lucia", "csb_lucia", "ig_lucia", "lucia", "player_lucia_cs", "cs_player_lucia"}) {
            const uint64_t m = vise::game::model_hash64(n);
            if (m && std::find(g_copy_models.begin(), g_copy_models.end(), m) == g_copy_models.end())
                g_copy_models.push_back(m);
        }
        logf("player_lucia model hash %016llx, source model %016llx", (unsigned long long)g_lucia_model, (unsigned long long)g_cfg.src_model);
        if (!g_pool_ok) {
            logf("outfit pool code differs from 1.0.2.1 - stopping");
            g_stage = Stage::Broken;
            return;
        }
        load_shape();
        old_load();
        g_src_active = g_cfg.src_model;
        g_head_active = g_cfg.head_model;
        g_src_since = g_now;
        g_stage = Stage::WaitModel;
        return;
    }

    // bodyswap.inc: the other body for a look of the other sex. It runs before the loading check below: the controls go
    // back to the story body as a fade begins (nothing is touched once the screen is black or the loading screen is up).
    tk_lap("start checks");
    const bool bs_hold = bs_tick(!in_load() ? 0 : g_load_black ? 2 : 1);
    tk_lap("body swap");
    // While the game loads (black screen, loading screen) it takes the world and Lucia apart: touch nothing then.
    // 12-07/08: two of three loads that never ended had a body-shape write as the mod's last act.
    if (in_load()) {
        rig::stop();
        hh_clear_targets();  // A recycled ped must not inherit the outgoing character's collision size.
        static double next_req = 0;
        if (g_stage == Stage::WaitModel && g_now >= next_req) {  // requests only, no ped is touched
            next_req = g_now + 0.5;
            wait_model_step(true);
        }
        return;
    }

    if (!bs_hold && !g_bs_on && !g_subj.on && !sync_story_actor()) {
        rig::stop();
        hh_clear_targets();
        return;
    }
    shower_tick();
    gt_tick();       // the dress gate: the game's own outfits for the played one get the look and the set first
    tk_lap("dress gate");
    if (!bs_hold && imported::playtick(dt)) {
        rig::stop();
        hh_clear_targets();
        if (importRunning && (GetAsyncKeyState(VK_F5)&0x8000 || GetAsyncKeyState(VK_ESCAPE)&0x8000))
            cancelImport=true;
        return;
    }
    if (bs_hold) {
        rig::stop();
        cc_tick();  // the editor's keys (the story body takes the controls back first) and the people of the world; its parts for the played one hold still
        if (g_subj.on || g_pe.on) hh_tick();
        else hh_clear_targets();
        return;
    }
    become_tick();
    tk_lap("become");
    cc_tick();
    body_preset::tick();
    clothing_rgb::processLive();
    clothing_rgb::sync();
    live_tick();
    tk_lap("editor: the rest");
    hh_tick();  // after the editor has resolved the current preview, actor and file
    rigcheck::tick();
    rig::tick();
    tk_lap("hair hit");
    if (!activity_holds_target(g_who_played)) ol_tick();  // Jason: a person's whole look
    tk_lap("whole look");
    sk_tick();  // skin tone: the played character's and the saved people's
    tk_lap("skin");
    hc_tick();  // any colour for hair, beard and eyebrows (haircol_game.inc)
    tk_lap("hair colour");
    bed_body::tick();
    if (!shower_active(g_who_played)) {
        orig_tick();
        story_repair_tick();
    } else {
        if (g_story_fix.put.st || !g_story_fix.observed.empty()) g_story_fix.arm(0.75);
        g_story_fix.blocked = true;
    }
    tk_lap("original");

    // Hold the person's body every frame: the game writes its own values back when clothes change.
    if (g_shape_hold && g_cfg.shape && g_shape_ok) {
        const uintptr_t hp = player_ptr();
        if (hp && hp == g_shape_hold) {
            // only while the same character is played: the story characters share the ped, and the values held
            // here are those of the one played at the last full step
            if (who_fresh())
                do_shape(hp);
            else
                g_shape_hold = 0;
        }
    }
    if (g_other_frame_ped) {  // the other character's size from the creator: the game copies its own back when he moves
        if (player_ptr() == g_other_frame_ped && g_other_size > 0)
            frame_set(g_other_frame_ped, g_cc_size > 0 ? std::clamp(g_cc_size, std::max(g_other_size, CC_MIN_SIZE), CC_MAX_SIZE) - 1.f : g_other_want);
        else
            g_other_frame_ped = 0;
    }
    if (g_frame_ped && g_cfg.frame) {  // and her size: hold it every frame too
        const uintptr_t hp = player_ptr();
        if (hp && hp == g_frame_ped)
            frame_apply(hp);
    }
    if (activity_holds_target(g_who_played)) return;  // no street outfit on an active sleep or shower body
    // (12-10) Copies of Lucia - a cutscene's, a mirror's, her own body while Jason is played - are looked at four times a
    // second between the rounds as well (once a round before: a new copy showed her own head for a second or two, and
    // its look, asked for in one round, went on in the next)
    if (g_cfg.enabled && g_stage == Stage::Ready && g_now < g_next && !coll_valid(g_pending)) {
        static double next_copies = 0;
        if (g_now >= next_copies) {
            next_copies = g_now + 0.25;
            if (const auto cp = player_ped(); cp.valid())
                dress_copies(cp);
        }
    }
    if (g_now < g_next && !coll_valid(g_pending))
        return;
    g_shape_hold = 0;

    const auto ped = player_ped();
    if (!ped.valid())
        return;
    const uint64_t model = entity_model(ped);
    if (model != g_last_model) {
        logf("player model now %016llx (equipped outfit %08x, ped %p)", (unsigned long long)model, equipped_outfit(ped), reinterpret_cast<void*>(player_ptr()));
        g_last_model = model;
    }
    const uint32_t who = g_who_played;
    if (!who_fresh()) return;
    static uint32_t last_who = 1;
    if (who != last_who) {
        logf("character played now %08x%s", who, who == PERSCHAR_LUCIA ? " (Lucia)" : "");
        last_who = who;
        g_cc_lost_at = g_now + 2.0, g_cc_lost_until = g_now + 40.0;  // creator.inc: the new one's vehicle, once in sight
    }
    cc_who_sync();  // creator.inc: this character's own sliders, size and wardrobe set, before anything below uses them
    const bool is_lucia = who == PERSCHAR_LUCIA;
    if (is_lucia && !g_subj.on && (g_cfg.player_model ? model != g_cfg.player_model :
        who != g_cfg.character && model != g_lucia_model)) return;

    // request-mode apply finishing
    if (coll_valid(g_pending)) {
        if (!is_lucia || ped.lo != g_pending_ped.lo || ped.hi != g_pending_ped.hi) {
            logf("the player changed before the look loaded - dropped (not applied)");
            coll_release(g_pending);
            g_pending = 0xFFFFFFFF;
        } else if (request_loaded(g_pending_id)) {
            const bool current = g_pending_reset.empty() || gt_same_clothes(g_pending_reset, capture(ped));
            const bool ok = current && story_collection_ok(ped, g_pending) && apply_request(ped, g_pending_id);
            if (!ok && full_reselect(PERSCHAR_LUCIA)) g_lc.submitted = 0;
            if (!current && !g_cfg.enabled && !g_subj.on) g_own_back_real = true;
            if (ok && g_subj.on) g_next = g_now;  // verify the preview on the next pass
            g_pending_reset.clear();
            logf("request loaded after %.1fs, apply=%d", g_now - g_pending_at, ok);
            coll_release(g_pending);
            g_pending = 0xFFFFFFFF;
        } else if (g_now - g_pending_at > 30) {
            logf("request did not load in 30s - dropped");
            coll_release(g_pending);
            g_pending = 0xFFFFFFFF;
        }
        return;
    }

    if (g_stage == Stage::WaitModel) {
        g_next = g_now + 0.05;
        if (wait_model_step()) {
            logf(g_wear_word ? "the source model and its outfit are in memory (%.2f s)" : "the source model is loaded (%.2f s)", g_now - g_src_since);
            // Her look as read in an earlier start: no hidden copy needed, the swap can go on at once.
            bool have = look_load();
            if (face_only_on()) g_src_frame = 0;
            // A look kept from a record without body controls ("Read everyone" used to store none): her face and
            // body kept Lucia's control values. Such a look is read again from the person, once.
            if (have && !src_default() && g_src_dofs.empty()) {
                PersonRead r;
                if (!(person_load(g_cfg.src_model, r) && r.sure && r.dofs.empty())) {
                    logf("become: the saved look of model %016llx has no body controls - it is read again", (unsigned long long)g_cfg.src_model);
                    have = false;
                }
            }
            if (have && !src_default()) {
                // the file is checked again: adult head, nothing of a child's (body length was checked when it was written)
                std::string why;
                if (!src_adult(g_src_items, 0, g_cfg.src_model, why, SRC_MIN_STATURE)) {
                    logf("become: the saved look of model %016llx is refused - %s", (unsigned long long)g_cfg.src_model, why.c_str());
                    g_src_items.clear();
                    DeleteFileW(look_file().c_str());
                    become_fail("refused: adults only");
                    return;
                }
            }
            if (!have && (!src_default() || head_on())) {  // read once before (by either character, or by "Read everyone")
                PersonRead r;
                if (person_load(g_cfg.src_model, r) && (r.sure || head_on())) {
                    g_src_items = r.items;
                    src_head_from(g_src_items);
                    if (r.frame > 0 && !face_only_on())
                        g_src_frame = r.frame;
                    if (!r.dofs.empty()) {
                        g_src_dofs = r.dofs;
                        save_shape();
                    }
                    look_save();
                    have = true;
                    logf("become: this person was read before (%zu pieces, %zu body controls) - no hidden copy needed", r.items.size(), r.dofs.size());
                }
            }
            if (head_on()) {
                // the head side from the second person; both people passed person_load's adult check or nothing goes on
                PersonRead hb;
                std::string why;
                if (!have || !person_load(g_cfg.head_model, hb, &why)) {
                    logf("head from: no mixed look - %s (%s)", have ? "the head person is refused or was never read" : "the body person was never read",
                         why.c_str());
                    g_src_items.clear();
                    ini_set("head_model", "0");
                    become_fail("that mix could not be made");
                    return;
                }
                std::vector<Item> mix;
                size_t nb = 0, nh = 0;
                for (const auto& i : g_src_items)
                    if (body_side(i.h))
                        mix.push_back(i), ++nb;
                for (const auto& i : hb.items)
                    if (!body_side(i.h) && !contains(mix, i.h))
                        mix.push_back(i), ++nh;
                logf("head from: body side %zu of %zu pieces of model %016llx, head side %zu of %zu pieces of model %016llx", nb, g_src_items.size(),
                     (unsigned long long)g_cfg.src_model, nh, hb.items.size(), (unsigned long long)g_cfg.head_model);
                g_src_items = mix;
                src_head_from(g_src_items);
            }
            if (have) {
                complete_look_legs(g_cfg.src_model,g_src_items);
                const uint32_t hold = coll_new();
                int in = 0;
                if (coll_valid(hold))
                    for (const auto& i : g_src_items)
                        in += coll_insert(hold, i.h, i.v) ? 1 : 0;
                const bool req = coll_valid(hold) && internal_request(hold);
                g_hold = hold;
                g_shape_tried = true;
                g_capture_done = g_cfg.capture_shape;
                logf("look: %zu items from the look file (%d taken by the game), holding collection %08x (request=%d) - no hidden copy this start", g_src_items.size(), in, hold, req);
                if (in == static_cast<int>(g_src_items.size())) {
                    g_stage = Stage::Ready;
                    g_next = g_now;
                    return;
                }
                if (head_on()) {
                    logf("head from: the game did not take every piece of the mix (%d of %zu)", in, g_src_items.size());
                    if (coll_valid(hold))
                        coll_release(hold);
                    g_hold = 0xFFFFFFFF;
                    g_src_items.clear();
                    ini_set("head_model", "0");
                    become_fail("the game did not take that mix");
                    return;
                }
                logf("the game did not take every piece from the look file - reading her from a hidden copy instead");
                if (coll_valid(hold))
                    coll_release(hold);
                g_hold = 0xFFFFFFFF;
                g_src_items.clear();
            }
            g_stage = Stage::BuildSrc;
        } else if (!src_default() && g_now - g_src_since > 25) {
            become_fail("that person's model did not load in 25 s");
        } else if (g_wear_word && g_now - g_wear_at0 > 60) {
            logf("the person's outfit still not in memory after 60s");
            g_wear_at0 = g_now;
        }
        return;
    }

    if (g_stage == Stage::BuildSrc) {
        // Read the person's look from the person in the world: one the game already has, or a hidden copy
        // spawned 10 m below Lucia (frozen, invisible, no collision) and deleted right after.
        g_next = g_now + 0.05;
        if (!g_wear_word)
            request_model(g_cfg.src_model);
        switch (g_build) {
        case Build::Find: {
            auto found = peds_of_model(g_cfg.src_model, ped);
            if (!found.empty()) {
                g_mped = found.front().second;
                g_mped_ours = false;
                g_mped_at = g_now - 10;
                logf("found the person already in the world (ped %p) - reading her", reinterpret_cast<void*>(found.front().first));
                g_build = Build::Settle;
                return;
            }
            if (!g_spawn_ok) {
                logf("spawn code differs from 1.0.2.1 - cannot read the person's look");
                g_stage = Stage::Broken;
                return;
            }
            auto pos = coords_of(ped);
            if (pos.x == 0 && pos.y == 0 && pos.z == 0)
                return;
            pos.z -= 10.f;
            float spawn_head = 0.f;
            // made from a script that runs often (she can only be touched from it); any script after a second
            if (g_spawn_ask_at < 0)
                g_spawn_ask_at = g_now;
            if (!prog_frequent() && g_now - g_spawn_ask_at < 2.0) {
                g_next = g_now;
                return;
            }
            const std::string why = spawn_ped(g_cfg.src_model, pos, spawn_head, g_spawn);
            if (!why.empty()) {
                // VISE runs plugins inside whichever game script is ticking; only some of them can
                // spawn peds, so try again every frame until one of those is the host.
                g_next = g_now;
                static std::vector<uintptr_t> progs;
                if (g_last_prog && std::find(progs.begin(), progs.end(), g_last_prog) == progs.end() && progs.size() < 32)
                    progs.push_back(g_last_prog);
                static double last_log = -100;
                if (g_now - last_log > 3.0) {
                    last_log = g_now;
                    std::string l;
                    for (auto p : progs) {
                        char b[24];
                        snprintf(b, sizeof b, "%llx ", (unsigned long long)p);
                        l += b;
                    }
                    logf("spawn not started: %s; %zu host scripts seen: %s", why.c_str(), progs.size(), l.c_str());
                }
                if (++g_build_tries > 20000) {
                    logf("could not spawn the person - stopping");
                    g_stage = Stage::Broken;
                }
                return;
            }
            logf("spawning a hidden copy of the person 10 m below Lucia (%.1f %.1f %.1f), task %08x, from a script that runs %.1f times a second (the busiest that can: %.1f), %.2f s after asking",
                 pos.x, pos.y, pos.z, g_spawn.strong, g_prog_cur, g_prog_best, g_now - g_spawn_ask_at);
            logf("scripts hosting the mod, times a second (* can make a ped): %s", prog_text().c_str());
            g_spawn_ask_at = -1;
            g_build = Build::WaitSpawn;
            g_next = g_now;
            return;
        }
        case Build::WaitSpawn: {
            g_next = g_now;  // poll every frame so she is hidden at once
            vise::NativeHandle h{};
            const int r = spawn_poll(g_spawn, h, 20.0);
            if (r == 0)
                return;
            if (r < 0 || !exists(h)) {
                logf("spawn failed (%s)", r < 0 ? "refused or timed out" : "no ped");
                g_build = Build::Find;
                g_next = g_now + 3.0;
                if (++g_spawn_fails >= 3) {
                    logf("spawn failed 3 times - stopping");
                    g_stage = Stage::Broken;
                }
                return;
            }
            g_mped = h;
            g_mped_ours = true;
            g_mped_owner = g_spawn.prog;
            g_mped_at = g_now;
            logf("copy is in after %.2fs; hiding her from inside her own script", g_now - g_spawn.started);
            g_build = Build::Hide;
            return;
        }
        case Build::Hide: {
            g_next = g_now;
            if (!in_owner_script(g_mped_owner)) {
                if (g_now - g_mped_at > 30) {
                    logf("her script did not tick for 30 s - leaving the copy and trying again");
                    g_mped = {};
                    g_build = Build::Find;
                }
                return;
            }
            if (!exists(g_mped)) {
                logf("the copy is gone - trying again");
                g_mped = {};
                g_build = Build::Find;
                return;
            }
                hide_ped(g_mped);
            logf("copy hidden %.2fs after she appeared", g_now - g_mped_at);
            g_mped_at = g_now;
            g_build = Build::Settle;
            return;
        }
        case Build::Settle: {
            if (g_mped_ours && !in_owner_script(g_mped_owner)) {
                g_next = g_now;  // wait for a tick inside her script
                return;
            }
            g_next = g_now + 0.12;
            if (!exists(g_mped)) {
                logf("the copy is gone - trying again");
                g_mped = {};
                g_build = Build::Find;
                return;
            }
            if (g_now - g_mped_at < 0.25)
                return;
            const auto outfit = capture(g_mped);
            // settled: what she shows has not changed for 0.3 s (her script may only run twice a second)
            if (!outfit.empty() && outfit == g_last_cap)
                ++g_settle_n;
            else
                g_settle_n = 0, g_settle_at = g_now;
            g_last_cap = outfit;
            if ((g_settle_n < 1 || g_now - g_settle_at < 0.3) && g_now - g_mped_at < 20)
                return;
            // her body controls can arrive a moment after her pieces: wait for them, 3 s at most
            if (g_now - g_mped_at < 3.0 && read_body(ped_ptr_of(g_mped, g_cfg.src_model)).empty())
                return;
            const uint32_t ca = coll_new();
            const bool app_ok = coll_valid(ca) && coll_capture_appearance(ca, g_mped);
            const auto app = coll_items(ca);
            logf("outfit of the person (%zu items): %s", outfit.size(), dump(outfit).c_str());
            logf("appearance of the person, copy=%d (%zu items): %s", app_ok, app.size(), dump(app).c_str());
            std::vector<Item> items = app;
            for (const auto& o : outfit)
                if (!contains(items, o.h))
                    items.push_back(o);
            // body shape straight from her
            const uintptr_t mp = ped_ptr_of(g_mped, g_cfg.src_model);
            const auto md = read_body(mp);
            const auto ld = is_lucia ? read_body(player_ptr()) : std::vector<std::pair<uint32_t, float>>{};
            int common = 0, differ = 0;
            for (auto& [id, v] : md) {
                auto it = std::find_if(ld.begin(), ld.end(), [&](auto& q) { return q.first == id; });
                if (it == ld.end())
                    continue;
                ++common;
                if (std::fabs(it->second - v) > 1e-3f)
                    ++differ;
            }
            logf("body controls of the person (%zu, ped %p): %s", md.size(), reinterpret_cast<void*>(mp), dofs_text(md).c_str());
            logf("frame of the person: %s", pn_frame(mp).c_str());
            if (const float mf = frame_of(mp); mf > 0 && !face_only_on())
                g_src_frame = mf;
            if (is_lucia) {
                logf("frame of player: %s", pn_frame(player_ptr()).c_str());
            }
            if (is_lucia)
                logf("Lucia body controls (%zu): %s | shared %d, different %d", ld.size(), dofs_text(ld).c_str(), common, differ);
            if (!src_default()) {
                // Another person's look: adults only, checked on what was just read. Fail closed.
                std::string why;
                if (!src_adult(items, mp, g_cfg.src_model, why)) {
                    logf("become: model %016llx is refused - %s", (unsigned long long)g_cfg.src_model, why.c_str());
                    if (g_mped_ours)
                        delete_ped(g_mped);
                    g_mped = {};
                    if (coll_valid(ca))
                        coll_release(ca);
                    become_fail("refused: adults only");
                    return;
                }
            }
            if (!md.empty()) {
                g_src_dofs = md;
                save_shape();
            }
            if (!src_default() && !items.empty())
                person_save({g_cfg.src_model, src_stature(mp), g_src_frame, items, md, true});
            logf("the look was read %.2f s after it was asked for", g_now - g_src_since);
            g_shape_tried = true;
            g_capture_done = g_cfg.capture_shape;
            if (g_mped_ours) {
                delete_ped(g_mped);
                logf("hidden copy deleted");
            }
            g_mped = {};
            if (items.empty()) {
                coll_release(ca);
                logf("the person showed no items - trying again in 5 s");
                g_build = Build::Find;
                g_next = g_now + 5.0;
                if (++g_spawn_fails >= 3)
                    g_stage = Stage::Broken;
                return;
            }
            uint32_t hold = ca;
            if (complete_look_legs(g_cfg.src_model,items) || app.empty()) {
                coll_release(ca);
                hold = coll_new();
                if (coll_valid(hold))
                    for (const auto& i : items)
                        coll_insert(hold, i.h, i.v);
            }
            g_src_items = items;
            src_head_from(items);
            look_save();
            const bool req = coll_valid(hold) && internal_request(hold);
            g_hold = hold;
            logf("look: %zu items, holding collection %08x (request=%d)", items.size(), hold, req);
            g_stage = Stage::Ready;
            g_next = g_now;
            return;
        }
        }
        return;
    }

    // ---- Ready
    g_next = g_now + g_cfg.period;
    keep_src();
    if (src_lost_fresh())
        g_next = std::min(g_next, g_now + 0.1);  // the person's model just left memory: back within a tenth of a second or two
    if (g_cfg.enabled)
        dress_copies(ped);  // cutscene / NPC copies of Lucia, also while playing Jason
    if (!is_lucia) {
        // Another story character (Jason): the creator's body sliders on top of his own body, never Lucia's or the look's.
        static std::vector<std::pair<uint32_t, float>> other_story;
        auto& other = who == PERSCHAR_JASON ? g_jason_dofs : other_story;
        static uint32_t other_who = 0;
        const uintptr_t op = player_ptr();
        // (Never on a stand-in that is the body of the look's own person, g_subj.cross: his sliders and his size are not
        // hers, and nothing read from her body is his base or his own size.)
        if (op && who && g_cc_who == who && g_cfg.shape && g_shape_ok && !(g_subj.on && g_subj.cross)) {
            if (other_who != who) {
                other.clear();
                g_shape_base = &other;
                wchar_t fn[48];
                swprintf(fn, 48, L"modmee_shape_%08x.txt", who);
                if (FILE* f = _wfopen((g_dir / fn).c_str(), L"rb")) {
                    unsigned id;
                    float v;
                    while (fscanf(f, "%x %f", &id, &v) == 2 && other.size() < 2000)
                        other.emplace_back(id, v);
                    fclose(f);
                }
                if (who == PERSCHAR_JASON && !valid_story_controls(other)) other.clear();
                // his own size, read before anything of ours is written on him, kept for later starts
                g_other_size = 0;
                swprintf(fn, 48, L"modmee_size_%08x.txt", who);
                if (FILE* f = _wfopen((g_dir / fn).c_str(), L"rb")) {
                    float v = 0;
                    if (fscanf(f, "%f", &v) == 1 && v > 0.7f && v < 1.3f)
                        g_other_size = v;
                    fclose(f);
                }
                other_who = who;
            }
            // Native defaults, a selected look and a preview are distinct.
            // Only the first can be cached, and a failed read is retryable.
            const bool measured_now = other.empty();
            if (measured_now) {
                other = who == PERSCHAR_JASON ? read_story_defaults(who, op) : read_body(op);
                if (!other.empty()) {
                    wchar_t fn[48];
                    swprintf(fn, 48, L"modmee_shape_%08x.txt", who);
                    if (FILE* f = _wfopen((g_dir / fn).c_str(), L"wbx")) {
                        for (auto& [id, v] : other)
                            fprintf(f, "%08x %.6f\n", id, v);
                        fclose(f);
                    }
                }
            }
            // A preview or a selected look may have no native size on
            // file. Use Jason's normal scale until he can be measured.
            if (g_other_size <= 0) {
                if (who == PERSCHAR_JASON && (g_subj.on || other.empty() || (!measured_now && read_story_defaults(who, op).empty())))
                    g_other_size = 1.f;
                else {
                    float pm[16];
                    if (safe_read(op + 0x40, pm, sizeof pm) && std::isfinite(pm[7]) && std::fabs(pm[7]) < 0.3f && std::fabs(pm[7] - pm[11]) < 1e-5f) {
                        g_other_size = 1.f + pm[7];
                        wchar_t fn[48];
                        swprintf(fn, 48, L"modmee_size_%08x.txt", who);
                        if (FILE* f = _wfopen((g_dir / fn).c_str(), L"wbx")) {
                            fprintf(f, "%.5f\n", g_other_size);
                            fclose(f);
                        }
                    }
                }
            }
            // ol_tick ran before this pass learned who is played. Resolve the
            // saved look before the first shape write, or an already edited
            // body briefly gets its stock values until the next full pass.
            if (who == OL_JASON && (!g_ol.loaded || g_ol.who != who)) {
                if (shower_active(who) || !who_fresh() || !ol_copy_delete("the played character changed"))
                    return;
                ol_load(who);
            }
            if (!other.empty())
                g_shape_base = ol_shape(other);
            else if (who == OL_JASON && g_ol.who == who && ol_on() && !g_ol.dofs.empty())
                g_shape_base = &g_ol.dofs;
            else if (g_subj.on && op == g_subj.ptr && g_subj.who == who && !g_subj.preview_defaults.empty())
                g_shape_base = &g_subj.preview_defaults;
            else {
                g_shape_base = &other;
                return;
            }
            if (g_subj.on && op == g_subj.ptr)  // the editor's copy: his look (if he wears one) is on it and at rest
                g_subj.look_in = !g_ol_kick && (g_ol.who != who || !ol_busy());
            do_shape(op);
            g_shape_hold = op;
            if (g_cfg.frame && g_other_size > 0) {  // the creator's size: only upward from his own
                const float want = (g_cc_size > 0 ? std::clamp(g_cc_size, std::max(g_other_size, CC_MIN_SIZE), CC_MAX_SIZE) : g_other_size) - 1.f;
                // Also when nothing of ours is held on him: a size left on this body earlier (set in the editor on its
                // copy and then put back, or written before a reload) goes back to his own.
                float pm0[16];
                const bool off = g_cc_size <= 0 && safe_read(op + 0x40, pm0, sizeof pm0) && std::isfinite(pm0[7]) && std::fabs(pm0[7]) < 0.3f &&
                                 std::fabs(pm0[7] - pm0[11]) < 1e-5f && std::fabs(pm0[7] - want) > 1e-4f;
                if (off)
                    logf("size: character %08x stands at %.3f, the editor has his own %.3f - put back", who, 1.f + pm0[7], g_other_size);
                if (g_cc_size > 0 || g_other_frame_ped == op || off) {
                    static float said = -9;
                    if (frame_set(op, want) && said != want) {
                        said = want;
                        logf("size: character %08x set to %.3f (his own %.3f)", who, 1.f + want, g_other_size);
                    }
                    g_other_want = want;
                    g_other_frame_ped = g_cc_size > 0 ? op : 0;  // back at his own: written once, then let go
                }
            }
        }
        return;
    }
    // The editor's stand-in is the body of her look's own person (creator.inc, g_subj.cross: a man's look is on her and
    // the copy is made of his model, as the body swap plays her in the world). It is not her body: nothing of Lucia's
    // own is read from it (her pieces, her body values) and nothing of her look, her shape or her size is put on it.
    // The wardrobe dresses it in his record with her set (wear_ui.inc, wd_copy_tick).
    if (g_subj.on && g_subj.cross)
        return;
    const uintptr_t pptr = player_ptr();
    // The editor's copy of the played Lucia first gets what she wears (creator.inc, the stand-in's mirror): her look
    // step waits for it, so the clothes under her look and her set on it are hers, not a fresh copy's (12-11).
    if (cc_doll_mirroring() && pptr && pptr == g_subj.ptr) {
        g_next = g_now + 0.2;
        return;
    }

    // shape capture: wear the person's whole kit for a moment and read the body controls it brings
    if (!face_only_on() && (g_cap != Cap::None || (g_cfg.capture_shape != g_capture_done && g_shape_ok) || (g_src_dofs.empty() && g_shape_ok && g_cfg.shape && !g_shape_tried))) {
        switch (g_cap) {
        case Cap::None: {
            if (!lucia_defaults(pptr)) return;
            g_capture_done = g_cfg.capture_shape;
            g_shape_tried = true;
            g_cap_saved = capture(ped);
            logf("shape capture: Lucia body controls (%zu): %s", g_lucia_dofs.size(), dofs_text(g_lucia_dofs).c_str());
            std::vector<Item> kit = g_src_items;
            if (g_cfg.skip_noise)
                kit.erase(std::remove_if(kit.begin(), kit.end(), [](const Item& i) { return i.h == SRC_NOISE_LAYER; }), kit.end());
            dress(ped, kit, "shape capture: the person's whole kit");
            g_cap = Cap::Wait;
            g_cap_at = g_now;
            g_next = g_now + 0.5;
            return;
        }
        case Cap::Wait: {
            g_next = g_now + 0.5;
            if (g_now - g_cap_at < 4.0)
                return;
            auto now = capture(ped);
            g_src_dofs = read_body(pptr);
            logf("shape capture: wearing %zu items; body controls now (%zu): %s", now.size(), g_src_dofs.size(), dofs_text(g_src_dofs).c_str());
            int diff = 0;
            for (auto& [id, v] : g_src_dofs) {
                auto it = std::find_if(g_lucia_dofs.begin(), g_lucia_dofs.end(), [&](auto& p) { return p.first == id; });
                if (it == g_lucia_dofs.end() || std::fabs(it->second - v) > 1e-3f)
                    ++diff;
            }
            logf("shape capture: %d controls differ from Lucia's", diff);
            if (diff == 0) {
                logf("shape capture: the person's kit did not change the body controls (preset is per character) - shape copy off until measured another way");
                g_src_dofs.clear();
            } else
                save_shape();
            g_cap = Cap::Restore;
            return;
        }
        case Cap::Restore:
            dress(ped, g_cap_saved.empty() ? g_lucia_orig : g_cap_saved, "shape capture: back to Lucia's clothes");
            g_cap = Cap::None;
            g_next = g_now + 1.5;
            if (g_src_dofs.empty())
                g_capture_done = g_cfg.capture_shape;
            return;
        }
    }

    if (!g_cfg.enabled) {
        // Load and subsequent re-dresses are checked on the played character in story_repair_tick.
        // Issue #14 (a): with "Lucia's own look" chosen in the editor this way back ran on the editor's copy only (while the
        // editor is open the look step works on the copy), and nothing put it on the played Lucia at the close: she kept
        // the person's look, size and body ("reverted back to the last custom body"). It runs once more on her then.
        const bool on_copy = g_subj.on && pptr == g_subj.ptr;
        const bool real_due = g_own_back_real && !g_subj.on;
        if (g_was_enabled || real_due) {
            if (real_due)
                logf("Lucia's own look: it was chosen in the editor - the played Lucia gets it now too");
            const auto cur = capture(ped);
            const auto back = reset_body(PERSCHAR_LUCIA, cur, orig_due_for(PERSCHAR_LUCIA));
            if (!back.empty() && orig_sorted(back) != orig_sorted(cur)) {
                if (dress(ped, back, "Lucia body, current clothes") && coll_valid(g_pending))
                    g_pending_reset = back;
            }
            if (lucia_defaults(pptr)) restore_shape(pptr);
            frame_restore();
            // The editor copy has its own size hold. Releasing it cannot
            // restore the real actor's matrices after the copy has gone.
            if (real_due && !orig_due_for(PERSCHAR_LUCIA) && g_cfg.frame && !(g_cc_size > 0) && pptr == real_player_ptr() &&
                g_who_played == PERSCHAR_LUCIA && gt_who_of(pptr) == PERSCHAR_LUCIA)
                frame_set(pptr, CC_MIN_SIZE - 1.f);
            g_was_enabled = false;
            g_own_back_real = on_copy;  // done on the copy: the played one still wears the look
        }
        // the character creator works on Lucia herself too: her own values with the sliders on top
        g_shape_base = &g_lucia_dofs;
        if (g_subj.on && pptr == g_subj.ptr)
            g_subj.look_in = true;  // the editor's copy: no look to wait for
        if (g_cfg.shape && !lucia_defaults(pptr) && on_copy)
            g_shape_base = &g_subj.preview_defaults;
        if (g_cfg.shape && !g_shape_base->empty()) {
            do_shape(pptr);
            g_shape_hold = pptr;
        }
        if (g_cfg.frame && g_cc_size > 0) {
            float o1 = 0, o2 = 0;
            if (frame_set(pptr, std::clamp(g_cc_size, CC_MIN_SIZE, CC_MAX_SIZE) - 1.f, &o1, &o2) && pptr != g_frame_ped) {
                g_frame_ped = pptr;
                g_lucia_w1 = o1 != 0 ? o1 : -0.058f;
                g_lucia_w2 = g_lucia_w1;
            }
        } else if (g_frame_ped)
            frame_restore();
        return;
    }
    g_was_enabled = true;
    g_own_back_real = false;  // a look is on again: no way back is due
    g_shape_base = face_only_on() ? &g_lucia_dofs : &g_src_dofs;

    const auto now = capture(ped);
    if (now.empty())
        return;
    // Never learn the outgoing player's pieces as part of the incoming player's look.
    auto& current = g_subj.on ? g_preview_look : g_played_look;
    if (!current.may_replace(pptr, g_load_over_gen, g_subj.on ? g_subj.since : 0,
                             now, g_src_items, look_selected_meshes(who)))
        return;
    // A game outfit with teeth but no head or meshes must reach the repair tick unchanged.
    // Learning it as Lucia's original or dressing a whole look over it hides the damage.
    if (!g_subj.on && g_story_fix.armed && story_body::stripped(PERSCHAR_LUCIA, now))
        return;
    if (g_lucia_orig.empty()) {
        g_lucia_orig = body_preset::before_look(who,now);
        {
            // Lucia's own body/identity items, measured 12-06 on a fresh Lucia (prison prologue): the
            // items the swap drops. Plus whatever this session drops, unless she already wore the person's
            // look when the core loaded (a live reload), when "now" is not Lucia's own.
            g_lucia_ident = {{0x07d27af3, 0x44e21c90}, {0x492eee75, 0x44e21c90}, {0x1058a252, 0x44e21c90},
                             {0x02b84ee7, 0x44e21c90}, {0xafa8b4c2, 0x44e21c90}};
            const bool fresh = std::none_of(now.begin(), now.end(), [](const Item& i) {
                return contains(g_src_items, i.h) && !is_wearable(i.h) && i.h == g_src_head;
            });
            if (fresh) {
                const auto w = want_from_plain(now);  // her identity: never what the wardrobe changes
                for (const auto& i : now)
                    if (!contains(w, i.h) && !is_wearable(i.h) && !contains(g_lucia_ident, i.h))
                        g_lucia_ident.push_back(i);
            }
            logf("Lucia's own identity items (%zu): %s", g_lucia_ident.size(), dump(g_lucia_ident).c_str());
        }
        if (g_lucia_dofs.empty()) {
            const bool own = std::none_of(now.begin(), now.end(), [](const Item& i) { return contains(g_src_items, i.h) && !is_wearable(i.h); });
            if (own && g_cc_over.empty() && !g_subj.on && lucia_defaults(pptr))
                lucia_shape_save();
        }
        logf("Lucia wears %zu items: %s", now.size(), dump(now).c_str());
    }
    if (!game_layers(PERSCHAR_LUCIA)) {
        own_learn(now);
        glasses_watch(now, pptr);
    }
    // The wardrobe owns the entire close, from waiting for the model through
    // confirmation on the played body. A successful request may take another
    // frame to appear. Never start a second dressing request in that interval.
    const bool exact = !g_subj.on && !g_cc.open && wd_exact_live(who) &&
                       !game_layers(who) && story_ok(who, g_wd_exact.items);
    if (exact) {
        if (g_wd_keep.st == 1 || !g_wd_exact.puts || !wd_exact_same(now, g_wd_exact.items)) {
            g_next = g_now + 0.05;
            return;
        }
        finish_outfit(who);
    }
    const auto want = exact ? g_wd_exact.items : want_from(now);
    {
        static std::string said;
        if (g_custom_text != said) {
            said = g_custom_text;
            if (said.empty())
                logf("own look pieces: none - the person's look as it is");
            else
                logf("own look pieces kept (chosen in the game): %s", said.c_str());
        }
    }
    static int head_rounds = 0;  // rounds of three tries in a row that did not put the head on: the wait grows (5 s .. 30 s)
    {  // a loading or black screen is over (sleep, a cut, a save): what was given up on is tried again
        static uint32_t load_seen = 0;
        if (load_seen != g_load_over_gen) {
            load_seen = g_load_over_gen;
            if (!g_nostick.empty() || !g_stuck.empty())
                logf("look: a loading or black screen is over - the pieces given up on (%zu) are tried again", g_nostick.size() + g_stuck.size());
            g_nostick.clear(), g_stuck.clear(), g_fail_streak = 0, head_rounds = 0;
        }
    }
    std::vector<Item> missing, extra;
    const uint64_t look_model = g_src_active ? g_src_active : g_cfg.src_model;
    const int look_body = g_subj.on ? 1 : 0;  // her own body, or the editor's copy of her
    noshow_seed(look_model, look_body, now);  // what this look never shows on her is not missed (modmee_noshow.txt)
    if (g_subj.on && pptr == g_subj.ptr)
        g_subj.look_in = false;  // the editor's copy: until this step finds the look in place on it
    // The usual keeper compares hashes and can miss an explicit request
    // for another variant of the same garment. Submit that selection once.
    const bool reselect = full_reselect(PERSCHAR_LUCIA);
    const bool redress = reselect && g_lc.submitted != pptr && !gt_same_clothes(now, want);
    if (!converged(now, want, &missing, &extra, true) || redress) {
        const std::string d = dump(want);
        if (d != g_last_want_dump) {
            bool again = false;
            for (auto it = g_want_recent.begin(); it != g_want_recent.end();)
                if (g_now - it->second > 30.0)
                    it = g_want_recent.erase(it);
                else
                    again |= it->first == d, ++it;
            if (!again) {
                logf("Lucia now: %s", dump(now).c_str());
                logf("want     : %s", d.c_str());
                g_fail_streak = 0;
            } else {
                static double said = -100;
                if (g_now - said > 30.0) {
                    said = g_now;
                    logf("look: the want went back to one of the last 30 s (with / without a piece) - the tries go on counting (%d of 3)", g_fail_streak);
                }
            }
            if (g_want_recent.size() >= 6)
                g_want_recent.erase(g_want_recent.begin());
            g_want_recent.emplace_back(d, g_now);
            g_last_want_dump = d;
        }
        if (g_fail_streak >= 3) {
            // Three tries and the game still shows the same difference: accept it instead of
            // re-dressing her forever, and say which items they were.
            // Never on the head: a head that did not go on is tried again, at growing gaps (5, 10, 20, then every 30 s)
            // for as long as it takes (12-09: headless after the game changed her for the bed).
            bool head = false;
            for (const auto& m : missing) {
                if (in(zt::HEADS, m.h) || m.h == g_src_head)
                    head = true;
                else
                    g_nostick.insert(m.h);
            }
            for (const auto& e : extra)
                g_stuck.insert(e.h);
            if (!head)  // (with the head missing the look is not on her at all: nothing is learnt from that)
                noshow_note(look_model, look_body, missing);  // the ones of no known kind: not tried again for this look, in any start
            const double gap = std::min(30.0, 5.0 * static_cast<double>(1 << std::min(head_rounds, 3)));
            logf("3 tries did not stick; giving up on: missing %s| stays on %s%s", dump(missing).c_str(), dump(extra).c_str(),
                 head ? (" - the head is not given up on: again in " + std::to_string(static_cast<int>(gap)) + " s").c_str() : "");
            g_fail_streak = head ? 2 : 0;  // the head again: one try a round (three re-dressed her three times)
            if (head)
                g_next = g_now + gap, ++head_rounds;
            return;
        }
        if (!g_subj.on && gt_handles(want)) {  // dressgate.inc: this very outfit is the gate's, its files loading - it goes on from there
            g_next = g_now + 0.1;
            return;
        }
        if (dress(ped, want, "swap") && reselect)
            g_lc.submitted = pptr;
        if (g_dress_waited) {
            g_next = g_now + (src_lost_fresh() ? 0.1 : 1.0);
            return;
        }
        ++g_fail_streak;
        g_applied_once = true;
        g_next = g_now + 1.5;
    } else {
        if (g_subj.on && pptr == g_subj.ptr)
            g_subj.look_in = true;
        head_rounds = 0;
        g_want_recent.clear();  // nopoll N3: in place = no flip; the next want starts its own three tries (review 12-11 #6)
        if (g_fail_streak) {
            logf("look is in place: %s", dump(now).c_str());
            g_fail_streak = 0;
        }
        if (g_old_word || coll_valid(g_old_hold))
            old_release();  // the look used before may leave memory now
    }
    if (g_cfg.shape) {
        do_shape(pptr);
        g_shape_hold = pptr;
    }
    if (g_cfg.frame && !face_only_on())
        frame_apply(pptr);
    else if (g_frame_ped)
        frame_restore();
    static uintptr_t s_frame_ped = 0;
    if (pptr != s_frame_ped) {  // the game made her anew (save load, respawn): measure again
        s_frame_ped = pptr;
        logf("frame: player ped is new (%p)", reinterpret_cast<void*>(pptr));
        if (g_frame_check_at <= 0)
            g_frame_check_at = g_now + 3.0;
    }
    if (g_frame_check_at > 0 && g_now >= g_frame_check_at) {
        g_frame_check_at = 0;
        logf("frame of player now: %s", pn_frame(pptr).c_str());
        logf("addr player: %s", pn_addr(pptr).c_str());
        if (const uintptr_t mp2 = ped_ptr_of(g_mped, g_cfg.src_model))
            logf("addr source: %s", pn_addr(mp2).c_str());
    }
}


// Versions before 0.20.0 named their files after the first version of the mod ("lucia_mandy"). What such
// a version left here is taken over once under today's names, so settings and looks carry on. A file that
// already exists under the new name wins and the old one is left alone.
int g_adopted[3];  // taken over, left, failed
void adopt_old_files()
{
    static const wchar_t OLD[] = L"lucia_mandy";
    const size_t on = wcslen(OLD);
    std::error_code ec;
    std::vector<std::pair<std::filesystem::path, std::filesystem::path>> todo;
    for (const auto& e : std::filesystem::directory_iterator(g_dir, ec)) {
        if (!e.is_regular_file(ec))
            continue;
        const std::wstring n = e.path().filename().wstring();
        if (n.rfind(OLD, 0) != 0)
            continue;
        const std::wstring ext = e.path().extension().wstring(), rest = n.substr(on);
        if (ext != L".txt" && ext != L".ini" && ext != L".log")
            continue;
        std::wstring to;
        if (rest.rfind(L"_look", 0) == 0 || rest.rfind(L"_shape", 0) == 0)
            to = std::wstring(L"modmee_src") + rest;
        else if (rest == L".ini" || rest == L".log" || rest == L"_own.txt" || rest == L"_old.txt" || rest == L"_people.txt")
            to = std::wstring(MM_BASE) + rest;
        else
            continue;
        todo.emplace_back(e.path(), g_dir / to);
    }
    int& moved = g_adopted[0], &kept = g_adopted[1], &failed = g_adopted[2];
    for (const auto& [from, to] : todo) {
        std::error_code e2;
        if (std::filesystem::exists(to, e2)) {
            ++kept;
            continue;
        }
        std::filesystem::rename(from, to, e2);
        e2 ? ++failed : ++moved;
    }
}
}  // namespace

// ------------------------------------------------------------------------------------------------
// Core entry points. The loader (loader.cpp) loads this DLL from a copy and swaps it for a new
// build while the game runs; everything here runs on the script thread (inside the loader's tick).
// ------------------------------------------------------------------------------------------------
extern "C" __declspec(dllexport) int core_init(const vise_host_api_v1* host, const wchar_t* dir)
{
    g_host = vise::Host(host);
    g_dir = dir;
    adopt_old_files();  // before the log and the ini are opened: both may be among them
    g_log = _wfopen((g_dir / MM_BASE L".log").c_str(), L"ab");
    logf("---- " MM_NAME " core %s loaded", CORE_VERSION);
    if (g_adopted[0] || g_adopted[1] || g_adopted[2])
        logf("files of an earlier version (lucia_mandy*): %d taken over under the new names, %d left alone (the new one exists), %d could not be renamed",
             g_adopted[0], g_adopted[1], g_adopted[2]);
    g_adopted[0] = g_adopted[1] = g_adopted[2] = 0;
    // Read once, before ticks or card creation. Neither file is part of the plugin.
    static const bool observations = [] {
        wchar_t home[32768];
        const auto n = GetEnvironmentVariableW(L"LOCALAPPDATA", home, 32768);
        if (!n || n >= 32768 || !std::filesystem::path(home).is_absolute()) return false;
        const auto root = std::filesystem::path(home) / L"Modmee" / L"observations";
        auto colours = local_obs::load(root / L"skin.dat", UN_SKIN);
        auto states = local_obs::load(root / L"states.dat", WD_STATES);
        logf("local measurements %zu (%s), wardrobe states %zu (%s)", UN_SKIN.size(), colours, WD_STATES.size(), states);
        return true;
    }();
    if (!observations) logf("Local observations disabled, no local app data directory");
    load_cfg(true);
    return 0;
}

extern "C" __declspec(dllexport) void core_tick(double dt)
{
    on_tick(nullptr, dt);
}

extern "C" __declspec(dllexport) void core_shutdown()
{
    imported::release();
    rig::stop();
    gt_shutdown();  // first: no game thread may be in the dress gate's callback when this DLL goes
    hh_shutdown();  // nor in the hair hook's
    sk_shutdown();  // and none in our sorter callback
    hc_shutdown();  // the hair gets the game's own colour names back
    // Give back what this copy holds; the next copy asks again.
    probe_shutdown();
    cm_shutdown();  // clothmesh.inc: the worn pieces' own shape back (only where ours is still exactly in)
    fm_shutdown();  // the head meshes: the game's own positions back (the face sliders, the research tool)
    menu_shutdown();
    become_menu_shutdown();
    bed_body::reset();
    g_story_fix.put.drop();
    ol_shutdown();
    cc_shutdown();
    old_release();
    extra_shutdown();
    frame_restore();
    if (g_mped_ours && g_mped.valid() && g_base) {
        if (in_owner_script(g_mped_owner)) {
            delete_ped(g_mped);
            logf("hidden copy deleted on unload");
        } else
            logf("unloading outside her script - the hidden copy copy stays (invisible, frozen)");
    }
    if (g_head_word && g_base && site_ok(S_MODEL_REQUEST_RELEASE)) {
        auto f = reinterpret_cast<void (*)(uint16_t*)>(g_base + S_MODEL_REQUEST_RELEASE.rva);
        f(&g_head_word);
        g_head_word = 0;
    }
    if (g_wear_word && g_base && site_ok(S_MODEL_REQUEST_RELEASE)) {
        auto f = reinterpret_cast<void (*)(uint16_t*)>(g_base + S_MODEL_REQUEST_RELEASE.rva);
        f(&g_wear_word);
        g_wear_word = 0;
    }
    if (coll_valid(g_hold)) {
        coll_release(g_hold);
        g_hold = 0xFFFFFFFF;
    }
    if (coll_valid(g_pending)) {
        coll_release(g_pending);
        g_pending = 0xFFFFFFFF;
    }
    logf("core unloaded");
    if (g_log)
        fclose(g_log);
    g_log = nullptr;
    g_host = vise::Host(nullptr);
}

#endif
