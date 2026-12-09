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
#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "zrox_tables.hpp"
#include "zrox_appear.hpp"

#define CORE_VERSION "0.22.8"
// Local build marker (set by CMake; a test can see it in modmee.log).
#ifndef MODMEE_LOCAL_BUILD
#define MODMEE_LOCAL_BUILD dev
#endif
#define MM_STRINGIFY2(x) #x
#define MM_STRINGIFY(x) MM_STRINGIFY2(x)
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
                pe == 0x4550 && rd(b + lfanew + 24 + 56, size) && size == IMAGE_SIZE_1021) {
                g_base = b;
                if (site_ok(S_OUTFIT_LOOKUP))
                    return b;
                g_base = 0;
            }
        }
        if (next <= cur)
            break;
        cur = next;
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
bool g_load_now = false;
bool g_load_entered = false;  // a load started this tick: the swap in flight must be cancelled
double g_load_asked = -1, g_load_since = 0;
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
    if (v != g_load_now) {
        if (v)
            g_load_since = g_now, g_load_entered = true,
            logf("load: the game is loading or the screen is black (loading screen %d, faded out %d, fading out %d) - the mod touches nothing", scr, out, fading);
        else
            logf("load: over after %.1f s - the mod works again", g_now - g_load_since);
        g_load_now = v;
    }
    return v;
}
vise::NativeHandle player_ped()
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
bool coll_force_apply_plain(uint32_t c, vise::NativeHandle ped)
{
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
bool apply_request(vise::NativeHandle ped, std::pair<uint64_t, uint64_t> id)
{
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

std::vector<Item> coll_items(uint32_t c)
{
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
        if (rd(e + OUTFIT_ITEM_COUNT, n) && rd(e + OUTFIT_ITEMS, p) && p) {
            n = std::min(n, OUTFIT_MAX_ITEMS);
            out.resize(n);
            if (!safe_read(p, out.data(), n * sizeof(Item)))
                out.clear();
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
    auto f = reinterpret_cast<void (*)(uintptr_t, uint32_t, float)>(g_base + S_SET_FLOAT_PARAM.rva);
    f(s, id, v);
}
uintptr_t player_ptr()
{
    uintptr_t p = 0;
    rd(g_base + RVA_PLAYER_PED, p);
    return p;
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
    bool active = false;
    uint64_t holder[4] = {};
    uint32_t strong = 0;
    int slot = -1;
    double started = 0;
};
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
// Peds of a model in the ped pool: {CPed*, handle}; skip = a handle to leave out (the player).
std::vector<std::pair<uintptr_t, vise::NativeHandle>> peds_of_model(uint64_t model, vise::NativeHandle skip)
{
    std::vector<std::pair<uintptr_t, vise::NativeHandle>> out;
    uintptr_t pp = 0;
    RawPool raw{};
    if (!rd(g_base + RVA_PED_POOL, pp) || pp < 0x10000 || !rd(pp, raw) || raw.storage < 0x10000 || raw.slots < 0x10000 ||
        raw.stride < 0x40 || raw.stride > 0x4000 || !raw.capacity || raw.capacity > 16384 || !raw.mask)
        return out;
    std::vector<uint32_t> st(raw.capacity);
    if (!readable(raw.slots, st.size() * 4) || !safe_read(raw.slots, st.data(), st.size() * 4))
        return out;
    for (size_t i = 0; i < st.size(); ++i) {
        if ((st[i] & raw.mask) != raw.mask)
            continue;
        const uintptr_t p = raw.storage + i * raw.stride;
        uintptr_t arch = 0;
        uint64_t m = 0;
        if (!rd(p + 0x20, arch) || arch < 0x10000 || !rd(arch + 0x60, m) || m != model)
            continue;
        const auto g = entity_guid(p);
        if (!g.valid() || (g.lo == skip.lo && g.hi == skip.hi) || !exists(g))
            continue;
        out.emplace_back(p, g);
    }
    return out;
}
uintptr_t ped_ptr_of(vise::NativeHandle h, uint64_t model)
{
    for (auto& [p, g] : peds_of_model(model, {}))
        if (g.lo == h.lo && g.hi == h.hi)
            return p;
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
    bool picked = false;       // a person was picked at least once (the look switch needs one)
    bool picked_seen = false;  // the ini has the key
    bool enabled = false;      // false: Lucia stays herself (the default); true: she wears the chosen person's look
    bool body_meshes = true;   // take the person's plain body parts too (false: keep Lucia's)
    bool shape = true;         // copy the person's body controls
    bool frame = true;  // The person's frame size (height, limb length) instead of Lucia's smaller one
    bool skip_noise = true;    // leave out the person's layer that draws as noise outside Darner
    bool glasses = true;       // The person's sunglasses (off: her look without them)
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
    // Direct look apply (looks.inc): take a model's look by index instead of the whole person.
    int look_mode = 0;
    uint64_t look_source = 0;
    int look_index = 0;
    bool look_dump = false;
};
Config g_cfg;
constexpr uint64_t DEFAULT_SOURCE_MODEL = 0x95460BFDB3907738ull;  // cs_mandy
bool src_default() { return g_cfg.src_model == DEFAULT_SOURCE_MODEL; }
bool src_clothes() { return g_cfg.source_clothes && !src_default(); }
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

const char* DEFAULT_INI =
    "# " MM_NAME ".ini - read again whenever it changes (no restart needed)\n"
    "# 0: Lucia stays herself. 1: she wears the look of the person chosen in the menu or on F5\n"
    "enabled=0\n"
    "# take the person's plain body parts (arms, torso, legs) too; 0 keeps Lucia's\n"
    "body_meshes=1\n"
    "# copy the person's body controls (shape, weight, height ...)\n"
    "shape=1\n"
    "# the person's frame size (height, limb length) instead of Lucia's smaller one\n"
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
    "# Lucia's stock hair style and hair colours (hex): wearing these means \"no choice made\" = the person's hair\n"
    "stock=02b84ee7,afa8b4c2,18661102\n"
    "add=\n"
    "remove=\n"
    "keep=\n"
    "skip=\n";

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
        else if (k == "look_mode") c.look_mode = atoi(v.c_str());
        else if (k == "look_source") c.look_source = parse_hex(v);
        else if (k == "look_index") c.look_index = std::max(0, atoi(v.c_str()));
        else if (k == "look_dump") c.look_dump = on;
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
    g_cfg = std::move(c);
    g_nostick.clear();
    g_stuck.clear();
    g_apply_mode_cfg = g_cfg.apply_mode;
    if (g_custom_menu >= 0)
        g_cfg.custom_looks = g_custom_menu != 0;  // the menu's choice wins over the file
    logf("config: enabled=%d body_meshes=%d shape=%d skip_noise=%d keep_unknown=%d apply_mode=%d period=%.2f capture_shape=%d add=%zu remove=%zu keep=%zu skip=%zu",
         g_cfg.enabled, g_cfg.body_meshes, g_cfg.shape, g_cfg.skip_noise, g_cfg.keep_unknown, g_cfg.apply_mode, g_cfg.period,
         g_cfg.capture_shape, g_cfg.add.size(), g_cfg.remove.size(), g_cfg.keep.size(), g_cfg.skip.size());
    logf("config look: mode=%d source=%016llx index=%d dump=%d", g_cfg.look_mode, (unsigned long long)g_cfg.look_source, g_cfg.look_index,
         g_cfg.look_dump);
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
int g_fail_streak = 0;
bool g_shape_tried = false;
std::string g_last_want_dump;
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
void src_gone(const char* why)
{
    if (g_lost_at < 0) {
        g_lost_at = g_now;
        logf("the person's look left memory (%s) - asking for it again; no half looks meanwhile", why);
    }
    ask_for_src();
    g_keep_next = g_now + 1.0;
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
        logf("the person's look is back in memory after %.1fs", g_now - g_lost_at);
        g_lost_at = -1;
        // whatever "did not stick" while she was gone may stick now
        g_nostick.clear();
        g_stuck.clear();
        g_fail_streak = 0;
        g_last_want_dump.clear();
        ++g_back_gen;  // cutscene copies get fresh tries too
    }
}
// Puts the items in; returns how many of the person's items the game refused (0 = all in).
int insert_items(uint32_t c, const std::vector<Item>& items, int* refused_all, std::string* ref)
{
    int refused = 0, all = 0;
    for (const auto& i : items)
        if (!coll_insert(c, i.h, i.v)) {
            ++all;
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
    if (r.empty())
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
bool dress(vise::NativeHandle ped, const std::vector<Item>& items, const char* why)
{
    g_dress_waited = 0;
    g_dress_at = g_now;
    const uint32_t c = coll_new();
    if (!coll_valid(c)) {
        logf("dress(%s): no free outfit collection", why);
        return false;
    }
    int refused = 0;
    std::string ref;
    if (insert_items(c, items, &refused, &ref) > 0) {
        coll_release(c);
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
// The sub-page of a look piece: from the table, or learned.
int look_sub(uint32_t h)
{
    const int s = appear_sub(h);
    if (s >= 0)
        return s;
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
std::vector<Item> want_from(const std::vector<Item>& lucia)
{
    std::vector<Item> w;
    uint64_t custom_subs = 0;  // sub-pages in which the player made a choice: the person's piece steps aside
    for (const auto& l : lucia) {
        const int sub = look_sub(l.h);
        if (!g_cfg.remove.count(l.h) && !is_old(l.h) && !contains(g_src_items, l.h) && is_custom_look(l.h, sub))
            custom_subs |= 1ull << sub;
    }
    std::unordered_set<uint32_t> aside;  // pieces of the person's that one of her own pieces took the place of
    if (g_cfg.custom_looks)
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
        const int sub = appear_sub(m.h);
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
    g_custom_text = text;
    return w;
}

// The game changed her look itself (a shop): one piece of a kind went (the person's, or a learned one) and one
// unknown piece came in the same moment, while she kept the person's head. The new piece is of that kind.
void own_learn(const std::vector<Item>& now)
{
    static std::vector<Item> prev;
    own_load();
    if (g_cfg.custom_looks && !prev.empty() && contains(now, g_src_head) && contains(prev, g_src_head)) {
        std::vector<uint32_t> fresh;
        std::vector<int> gone;            // kinds (sub-pages) that went
        std::vector<uint32_t> gone_item;  // pieces of the look of no known kind that went
        for (const auto& n : now)
            if (!contains(prev, n.h) && !is_known_identity(n.h) && !contains(g_src_items, n.h) && !g_own.count(n.h) && !g_rep.count(n.h))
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

// Converged: every wanted look/extra item is worn and none of the dropped Lucia items is.
bool converged(const std::vector<Item>& now, const std::vector<Item>& want, std::vector<Item>* missing = nullptr, std::vector<Item>* extra = nullptr)
{
    bool ok = true;
    for (const auto& w : want)
        if (!contains(now, w.h) && (!is_wearable(w.h) || src_clothes()) && !g_nostick.count(w.h)) {
            ok = false;
            if (missing) missing->push_back(w);
        }
    for (const auto& n : now)
        if (!contains(want, n.h) && (!is_wearable(n.h) || src_clothes()) && !g_stuck.count(n.h)) {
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
float cc_frame(float base) { return g_cc_size > 0 ? std::clamp(g_cc_size, CC_MIN_SIZE, CC_MAX_SIZE) : base; }
uintptr_t g_frame_arch = 0;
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
bool frame_set(uintptr_t ped, float want, float* old1 = nullptr, float* old2 = nullptr)
{
    float pm[16];
    if (!ped || !safe_read(ped + 0x40, pm, sizeof pm))
        return false;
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
            wrote = true;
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
void do_shape(uintptr_t ped, bool copy = false)
{
    // A copy of Lucia while another character is played gets the look's body with HER sliders, never the played
    // character's base or sliders (Jason's physique went on her copies, and her own slider choices were lost there).
    const bool foreign = copy && g_who_played && g_who_played != PERSCHAR_LUCIA;
    const std::vector<std::pair<uint32_t, float>>* const base = foreign ? &g_src_dofs : g_shape_base;
    const std::unordered_map<uint32_t, float>& over = foreign ? lucia_over() : g_cc_over;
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
    static std::unordered_set<uint32_t> touched;
    if (!foreign) {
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
    // The story characters share one ped: what was written for the one played before and is not part of this
    // one's body goes back to 0, if the game left it as we wrote it (Jason's values stayed on Lucia).
    static std::unordered_map<uint32_t, float> wrote;
    static uint32_t wrote_who = 0;
    static uintptr_t wrote_ped = 0;
    if (!copy && (wrote_who != g_who_played || wrote_ped != ped)) {
        if (wrote_ped == ped && wrote_who && g_who_played) {
            int z = 0;
            for (auto& [id, wv] : wrote) {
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
    int n = 0;
    std::string what;
    // A control the game sets back again and again is one its animation drives (head, face ...): holding it
    // makes her twitch (seen 12-08 walking in the prologue). More than 45 rewrites in 3 s: let the game have it.
    static std::unordered_map<uint32_t, std::pair<int, double>> fights;
    static std::unordered_set<uint32_t> let_go;
    static uintptr_t fight_ped = 0;
    if (ped != fight_ped) {
        fight_ped = ped;
        fights.clear();
        let_go.clear();
    }
    if (g_cc_retry_all) {
        g_cc_retry_all = false;
        fights.clear();
        let_go.clear();
    }
    for (uint32_t id : g_cc_retry) {  // a slider just moved: try that control again
        fights.erase(id);
        let_go.erase(id);
    }
    g_cc_retry.clear();
    for (auto& [id, v] : eff) {
        if (let_go.count(id))
            continue;
        auto it = std::find_if(cur.begin(), cur.end(), [&](const Dof& d) { return d.id == id; });
        if (it == cur.end())
            continue;
        if (!it->has || std::fabs(it->value - v) > 1e-4f) {
            auto& f = fights[id];
            if (g_now - f.second > 3.0)
                f = {0, g_now};
            if (++f.first > 45) {
                let_go.insert(id);
                logf("shape: the game keeps setting control %08x to %.3f (the person's %.3f), %d times in %.1f s - left to the game on this ped", id, it->has ? it->value : 0.f, v, f.first, g_now - f.second);
                continue;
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
void restore_shape(uintptr_t ped)
{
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
struct CopyState {
    uint32_t pending = 0xFFFFFFFF;
    std::pair<uint64_t, uint64_t> id{};
    double at = 0, next = 0;
    int tries = 0;
    bool logged = false;
    bool has_look = false;  // already wears the look's head: the game's own changes to it are left alone
};
std::unordered_map<uintptr_t, CopyState> g_copies;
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

void dress_copies(vise::NativeHandle player)
{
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
        next_scan = g_now + 0.5;
        found.clear();
        for (uint64_t m : g_copy_models)
            for (auto& pg : peds_of_model(m, player))
                found.push_back(pg);
        static double next_models = 0;
        if (g_now >= next_models) {
            next_models = g_now + 3.0;
            log_new_models(player);
        }
        // forget copies that are gone
        for (auto it = g_copies.begin(); it != g_copies.end();) {
            const bool still = std::any_of(found.begin(), found.end(), [&](auto& f) { return f.first == it->first; });
            if (!still) {
                if (coll_valid(it->second.pending))
                    coll_release(it->second.pending);
                it = g_copies.erase(it);
            } else
                ++it;
        }
    }
    for (auto& [p, g] : found) {
        auto& cs = g_copies[p];
        if (coll_valid(cs.pending)) {
            if (request_loaded(cs.id)) {
                const bool ok = apply_request(g, cs.id);
                logf("copy %p: look applied=%d after %.1fs", reinterpret_cast<void*>(p), ok, g_now - cs.at);
                coll_release(cs.pending);
                cs.pending = 0xFFFFFFFF;
            } else if (g_now - cs.at > 15) {
                coll_release(cs.pending);
                cs.pending = 0xFFFFFFFF;
            }
            continue;
        }
        if (cs.has_look && g_cfg.frame && g_src_frame > 0)
            frame_set(p, g_src_frame - 1.f);  // the mirror copy gets the person's size as well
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
        if (ident < 2 && !has_src_head)
            continue;  // not Lucia (Jason or someone else on the shared model)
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
vise::NativeHandle g_pick{};     // The person picked in the world: read this one, not just anyone of the model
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
    g_pick = {};
    ini_set("source_model", "0");
}
// A person's look could not be put on (refused, did not load, could not be read): Lucia's own look.
void become_fail(const char* why)
{
    logf("become: back to Lucia (%s)", why);
    g_cc_note = std::string("Back to Lucia: ") + why + ".";
    g_pick = {};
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
    if (const uintptr_t pp = player_ptr(); pp && !g_lucia_dofs.empty() && !g_src_dofs.empty())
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
    g_lost_at = -1;
    g_shape_tried = false;
    g_shape_hold = 0;
    load_shape();
    g_stage = Stage::WaitModel;
    g_next = g_now;
}

// The person nearest to the player, within 4 m.
bool nearest_person(vise::NativeHandle player, uintptr_t& p_out, vise::NativeHandle& g_out, uint64_t& m_out, float& d_out)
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
    float best = 4.0f;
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
        while (fgets(line, sizeof line, f) && g_people.size() < 2000) {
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
        if (e->register_submenu("modmee_become_00", "Modmee: Become someone", "For this character: in the F5 panel.", &h) != VISE_OK)
            return;
        g_bc.ext = e;
        g_bc.pages.push_back(h);
        e->register_action("modmee_become_00", "Use the F5 panel", "For this character another person's look is chosen in the F5 panel, on the page 'A person's whole look'.",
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
        g_pick = {};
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
    if (w == -2) {
        const auto me = player_ped();
        uintptr_t p = 0;
        vise::NativeHandle g{};
        uint64_t m = 0;
        float d = 0;
        if (!me.valid() || !nearest_person(me, p, g, m, d)) {
            logf("become: nobody within 4 m");
            return;
        }
        std::string why;
        const auto worn = capture(g);
        if (m != DEFAULT_SOURCE_MODEL && !src_adult(worn, p, m, why)) {
            logf("become: the person %.1f m away (model %016llx) is refused - %s", d, (unsigned long long)m, why.c_str());
            return;
        }
        const uint32_t kit = equipped_outfit(g);
        logf("become: the person %.1f m away, model %016llx, outfit %08x, %zu items worn", d, (unsigned long long)m, kit, worn.size());
        g_pick = g;
        g_src_force = true;
        const uint64_t was = g_cfg.src_model;
        g_cfg.src_model = m;  // for the file name
        DeleteFileW(look_file().c_str());
        g_cfg.src_model = was;
        snprintf(hex, sizeof hex, "%08x", kit);
        ini_set("source_kit", hex);
        snprintf(hex, sizeof hex, "%016llx", (unsigned long long)m);
        ini_set("source_model", m == DEFAULT_SOURCE_MODEL ? "0" : hex);
        return;
    }
    if (w >= 0 && static_cast<size_t>(w) < g_people.size()) {
        const uint64_t m = vise::game::model_hash64(g_people[w].first.c_str());
        if (!m || model_id_of(m) == INVALID_MODEL_ID) {
            logf("become: '%s' is not a person model this game knows", g_people[w].first.c_str());
            return;
        }
        logf("become: '%s' (%s), model %016llx", g_people[w].second.c_str(), g_people[w].first.c_str(), (unsigned long long)m);
        g_pick = {};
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
void scene_shutdown() {}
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
            e->register_toggle("modmee_look", "A person's look", "On: Lucia wears the look of the person you picked (F5 panel, or Become someone). Off (the default): her own look.", g_cfg.enabled ? 1 : 0, &lk_on_toggle,
                               reinterpret_cast<void*>(static_cast<intptr_t>(0)), &g_lk.row[0]);
            e->register_toggle("modmee_look", "Keep shop haircuts and tattoos", "On: what you pick at a barber or tattoo shop stays. Off: always the person's own hair and skin.",
                               g_cfg.custom_looks ? 1 : 0, &lk_on_toggle, reinterpret_cast<void*>(static_cast<intptr_t>(1)), &g_lk.row[1]);
            e->register_toggle("modmee_look", "Naked (to adjust the body)", "Your character's clothes off until you switch this off. Also on F5, page Clothes and motion.", 0,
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
            logf("menu: the look switch stays off - pick a person first (F5 panel, or the menu Become someone)");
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
#include "sculpt.inc"
#include "jiggle.inc"
#include "fit.inc"
#include "other_look.inc"
#include "looks.inc"
#include "creator.inc"

// A load tears the world down. A "become" swap that was mid-flight must not
// resume against the rebuilt world (stale hidden copy, stale outfit request).
// Release what is ours, forget the peds without touching them, and rebuild the
// look from the model wait once the load is over. A look already in place
// (Stage::Ready) is left alone: it re-converges when the player is back.
void load_cancel_inflight()
{
    if (coll_valid(g_pending)) {
        coll_release(g_pending);
        g_pending = 0xFFFFFFFF;
    }
    if (g_stage == Stage::BuildSrc) {
        g_mped = {};
        g_mped_ours = false;
        g_mped_owner = 0;
        g_pick = {};
        g_spawn = SpawnTask{};
        g_spawn_ask_at = -1;
        g_build = Build::Find;
        g_build_tries = 0;
        g_settle_n = 0;
        g_last_cap.clear();
        // The load drops the model/outfit request with the world: ask again.
        g_wear_word = 0;
        g_wear_tried = false;
        g_src_id = INVALID_MODEL_ID;
        g_src_outfit = IdOut{};
        g_wear_at0 = g_now;
        g_stage = Stage::WaitModel;
    }
    g_next = g_now;
    ol_load_cancel();
    looks_load_cancel();
    logf("load: the swap in flight was cancelled (stage %d) - it starts again after the load", static_cast<int>(g_stage));
}

void VISE_CALL on_tick(void*, double dt)
{
    if (dt > 0 && dt < 5)
        g_now += dt;
    prog_note();
    if (g_now - g_cfg_check >= 1.0) {
        g_cfg_check = g_now;
        load_cfg(false);
    }
    // On the tick a load starts, cancel a swap that is in flight: the load is
    // about to take the world (and any hidden copy) apart. Once per load edge.
    if (g_base && g_stage != Stage::Init) {
        if (in_load()) {
            if (g_load_entered) {
                g_load_entered = false;
                load_cancel_inflight();
            }
        } else {
            g_load_entered = false;
        }
    }
    if (g_base && g_stage != Stage::Init && !(g_stage != Stage::Broken && in_load()))
        choice_tick();  // every tick, also when the look part is stopped
    if (g_base && g_stage != Stage::Init) {
        // "Become someone": the model the look comes from changed, or that person could not be read
        if (g_stage == Stage::Broken && !src_default() && g_src_active == g_cfg.src_model)
            become_fail("that person's look could not be read");
        else if ((g_cfg.src_model != g_src_active || g_cfg.head_model != g_head_active || g_src_force) && !in_load())
            source_reset();
    }
    if (g_stage == Stage::Broken)
        return;

    if (g_stage == Stage::Init) {
        if (!find_image()) {
            if (g_now > 30) {
                logf("game image not found (size %u) - stopping", IMAGE_SIZE_1021);
                g_stage = Stage::Broken;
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
        logf("game image at %p; outfit pool %s, outfit request %s, body controls %s, handle->entity %s", reinterpret_cast<void*>(g_base),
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

    // While the game loads (black screen, loading screen) it takes the world and Lucia apart: touch nothing then.
    // 12-07/08: two of three loads that never ended had a body-shape write as the mod's last act.
    if (in_load()) {
        static double next_req = 0;
        if (g_stage == Stage::WaitModel && g_now >= next_req) {  // requests only, no ped is touched
            next_req = g_now + 0.5;
            wait_model_step(true);
        }
        return;
    }

    become_tick();
    cc_tick();
    ol_tick();  // Jason: a person's whole look
    looks_tick();  // direct look apply (look_mode), the dresser path

    // Hold the person's body every frame: the game writes its own values back when clothes change.
    if (g_shape_hold && g_cfg.shape && g_shape_ok) {
        const uintptr_t hp = player_ptr();
        if (hp && hp == g_shape_hold) {
            // only while the same character is played: the story characters share the ped, and the values held
            // here are those of the one played at the last full step
            uint32_t who_now = 0;
            vise::NativeCall nc{};
            nc.push_i32(0);
            if (call(nat::GET_PLAYER_CHARACTER_HASH, nc))
                who_now = static_cast<uint32_t>(nc.return_u64());
            if (who_now == g_who_played)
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
    uint32_t who = 0;
    {
        vise::NativeCall nc{};
        nc.push_i32(0);
        if (call(nat::GET_PLAYER_CHARACTER_HASH, nc))
            who = static_cast<uint32_t>(nc.return_u64());
    }
    g_who_played = who;
    static uint32_t last_who = 1;
    if (who != last_who) {
        logf("character played now %08x%s", who, who == PERSCHAR_LUCIA ? " (Lucia)" : "");
        last_who = who;
    }
    const bool is_lucia = g_cfg.player_model ? model == g_cfg.player_model : (who == g_cfg.character || model == g_lucia_model);

    // request-mode apply finishing
    if (coll_valid(g_pending)) {
        if (!is_lucia || ped.lo != g_pending_ped.lo || ped.hi != g_pending_ped.hi) {
            logf("the player changed before the look loaded - dropped (not applied)");
            coll_release(g_pending);
            g_pending = 0xFFFFFFFF;
        } else if (request_loaded(g_pending_id)) {
            const bool ok = apply_request(ped, g_pending_id);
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
                    if (r.frame > 0)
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
            if (g_pick.valid()) {  // The person picked in the world, not just anyone of that model
                const auto it = std::find_if(found.begin(), found.end(), [](const auto& f) { return f.second.lo == g_pick.lo && f.second.hi == g_pick.hi; });
                if (it != found.end())
                    std::swap(*it, found.front());
                else
                    logf("become: the person picked is gone - reading another of the same model, or a hidden copy");
                g_pick = {};
            }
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
            if (const float mf = frame_of(mp); mf > 0)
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
            if (app.empty()) {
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
    if (g_cfg.enabled)
        dress_copies(ped);  // cutscene / NPC copies of Lucia, also while playing Jason
    if (!is_lucia) {
        // Another story character (Jason): the creator's body sliders on top of his own body, never Lucia's or the look's.
        static std::vector<std::pair<uint32_t, float>> other;
        static uint32_t other_who = 0;
        const uintptr_t op = player_ptr();
        if (op && who && g_cc_who == who && g_cfg.shape && g_shape_ok) {
            if (other_who != who) {
                other.clear();
                wchar_t fn[48];
                swprintf(fn, 48, L"modmee_shape_%08x.txt", who);
                if (FILE* f = _wfopen((g_dir / fn).c_str(), L"rb")) {
                    unsigned id;
                    float v;
                    while (fscanf(f, "%x %f", &id, &v) == 2 && other.size() < 2000)
                        other.emplace_back(id, v);
                    fclose(f);
                }
                if (other.empty()) {  // first time: his body as the game has it now is the base, kept for later starts
                    other = read_body(op);
                    if (FILE* f = _wfopen((g_dir / fn).c_str(), L"wb")) {
                        for (auto& [id, v] : other)
                            fprintf(f, "%08x %.6f\n", id, v);
                        fclose(f);
                    }
                }
                // his own size, read before anything of ours is written on him, kept for later starts
                g_other_size = 0;
                swprintf(fn, 48, L"modmee_size_%08x.txt", who);
                if (FILE* f = _wfopen((g_dir / fn).c_str(), L"rb")) {
                    float v = 0;
                    if (fscanf(f, "%f", &v) == 1 && v > 0.7f && v < 1.3f)
                        g_other_size = v;
                    fclose(f);
                }
                if (g_other_size <= 0) {
                    float pm[16];
                    if (safe_read(op + 0x40, pm, sizeof pm) && std::isfinite(pm[7]) && std::fabs(pm[7]) < 0.3f && std::fabs(pm[7] - pm[11]) < 1e-5f) {
                        g_other_size = 1.f + pm[7];
                        if (FILE* f = _wfopen((g_dir / fn).c_str(), L"wb")) {
                            fprintf(f, "%.5f\n", g_other_size);
                            fclose(f);
                        }
                    }
                }
                logf("size: character %08x - his own size is %.3f", who, g_other_size);
                swprintf(fn, 48, L"modmee_shape_%08x.txt", who);
                other_who = who;
                logf("shape: character %08x - %zu of his own body-control values are the base for the sliders (%ls)", who, other.size(), fn);
            }
            g_shape_base = ol_shape(other);
            do_shape(op);
            g_shape_hold = op;
            if (g_cfg.frame && g_other_size > 0) {  // the creator's size: only upward from his own
                const float want = (g_cc_size > 0 ? std::clamp(g_cc_size, std::max(g_other_size, CC_MIN_SIZE), CC_MAX_SIZE) : g_other_size) - 1.f;
                if (g_cc_size > 0 || g_other_frame_ped == op) {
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
    const uintptr_t pptr = player_ptr();

    // shape capture: wear the person's whole kit for a moment and read the body controls it brings
    if (g_cap != Cap::None || (g_cfg.capture_shape != g_capture_done && g_shape_ok) || (g_src_dofs.empty() && g_shape_ok && g_cfg.shape && !g_shape_tried)) {
        switch (g_cap) {
        case Cap::None: {
            g_capture_done = g_cfg.capture_shape;
            g_shape_tried = true;
            g_cap_saved = capture(ped);
            if (g_lucia_dofs.empty())
                g_lucia_dofs = read_body(pptr);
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
        static bool head_checked = false;  // loaded with "Lucia" already chosen: a head left missing by 0.10.5 is put back once
        bool no_head = false;
        if (!g_was_enabled && !head_checked) {
            const auto c0 = capture(ped);
            if (c0.empty())
                return;
            head_checked = true;
            no_head = !contains(c0, g_lucia_face[0].h) && !(g_cc_head && contains(c0, g_cc_head));
            if (no_head)
                logf("Lucia's own head piece is not on her: putting her own look back");
        }
        if (g_was_enabled || no_head) {
            head_checked = true;
            // Lucia herself: what she wears now without the look's own pieces, plus her own identity pieces.
            // (Not "what she wore when the core loaded": after a live reload that is the look.)
            std::vector<Item> back;
            const auto cur = capture(ped);
            for (const auto& i : g_lucia_face)  // first, so a piece of this save (barber hair) wins over it
                back.push_back(i);
            for (const auto& i : cur)
                if (!contains(back, i.h) && (is_wearable(i.h) || (!contains(g_src_items, i.h) && !g_old.count(i.h))))
                    back.push_back(i);
            for (const auto& i : g_lucia_ident)
                if (!contains(back, i.h))
                    back.push_back(i);
            for (const auto& i : g_lucia_orig)
                if (!is_wearable(i.h) && !contains(back, i.h) && !contains(g_src_items, i.h) && !g_old.count(i.h))
                    back.push_back(i);
            if (!cur.empty()) {
                logf("Lucia's own look: %s", dump(back).c_str());
                dress(ped, back, "disabled: Lucia's own look back");
            }
            if (g_lucia_dofs.empty())
                lucia_shape_load();
            restore_shape(pptr);
            frame_restore();
            g_was_enabled = false;
        }
        // the character creator works on Lucia herself too: her own values with the sliders on top
        g_shape_base = &g_lucia_dofs;
        if (g_lucia_dofs.empty()) {  // loaded with "Lucia" chosen and nothing to repair: her values were never read (0.11.0: sliders did nothing)
            static bool tried = false;
            if (!tried) {
                tried = true;
                if (!lucia_shape_load()) {
                    g_lucia_dofs = read_body(pptr);
                    logf("shape: no modmee_lucia_shape.txt - her body as it is now (%zu controls) is the base for the sliders", g_lucia_dofs.size());
                }
            }
        }
        if (g_cfg.shape && (!g_lucia_dofs.empty() || !g_cc_over.empty())) {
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
    g_shape_base = &g_src_dofs;

    const auto now = capture(ped);
    if (now.empty())
        return;
    if (g_lucia_orig.empty()) {
        g_lucia_orig = now;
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
                const auto w = want_from(now);
                for (const auto& i : now)
                    if (!contains(w, i.h) && !is_wearable(i.h) && !contains(g_lucia_ident, i.h))
                        g_lucia_ident.push_back(i);
            }
            logf("Lucia's own identity items (%zu): %s", g_lucia_ident.size(), dump(g_lucia_ident).c_str());
        }
        if (g_lucia_dofs.empty()) {
            const bool own = std::none_of(now.begin(), now.end(), [](const Item& i) { return contains(g_src_items, i.h) && !is_wearable(i.h); });
            if (own && g_cc_over.empty()) {
                g_lucia_dofs = read_body(pptr);
                lucia_shape_save();
            } else if (!lucia_shape_load()) {
                g_lucia_dofs = read_body(pptr);
                logf("shape: Lucia's own body values are not known (she already wore the look, no modmee_lucia_shape.txt) - 'Lucia' keeps the look's body until a start without it");
            }
        }
        logf("Lucia wears %zu items: %s", now.size(), dump(now).c_str());
    }
    own_learn(now);
    glasses_watch(now, pptr);
    const auto want = want_from(now);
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
    std::vector<Item> missing, extra;
    if (!converged(now, want, &missing, &extra)) {
        const std::string d = dump(want);
        if (d != g_last_want_dump) {
            logf("Lucia now: %s", dump(now).c_str());
            logf("want     : %s", d.c_str());
            g_last_want_dump = d;
            g_fail_streak = 0;
        }
        if (g_fail_streak >= 3) {
            // Three tries and the game still shows the same difference: accept it instead of
            // re-dressing her forever, and say which items they were.
            for (const auto& m : missing)
                g_nostick.insert(m.h);
            for (const auto& e : extra)
                g_stuck.insert(e.h);
            logf("3 tries did not stick; giving up on: missing %s| stays on %s", dump(missing).c_str(), dump(extra).c_str());
            g_fail_streak = 0;
            return;
        }
        dress(ped, want, "swap");
        if (g_dress_waited) {
            g_next = g_now + 1.0;
            return;
        }
        ++g_fail_streak;
        g_applied_once = true;
        g_next = g_now + 1.5;
    } else {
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
    if (g_cfg.frame)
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
    logf("local build: %s", MM_STRINGIFY(MODMEE_LOCAL_BUILD));
    if (g_adopted[0] || g_adopted[1] || g_adopted[2])
        logf("files of an earlier version (lucia_mandy*): %d taken over under the new names, %d left alone (the new one exists), %d could not be renamed",
             g_adopted[0], g_adopted[1], g_adopted[2]);
    g_adopted[0] = g_adopted[1] = g_adopted[2] = 0;
    load_cfg(true);
    return 0;
}

extern "C" __declspec(dllexport) void core_tick(double dt)
{
    on_tick(nullptr, dt);
}

extern "C" __declspec(dllexport) void core_shutdown()
{
    // Give back what this copy holds; the next copy asks again.
    probe_shutdown();
    menu_shutdown();
    become_menu_shutdown();
    looks_menu_shutdown();
    ol_shutdown();
    cc_shutdown();
    old_release();
    scene_shutdown();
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
