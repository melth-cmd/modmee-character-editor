// ------------------------------------------------------------------------------------------------
// dressgate.inc - the game's own dressing of the played character, caught where it happens.
// Owner 12-09: "make it so buying items in shops works properly, right now while shopping items it changes back to
// Jason/Lucia, and not all the clothes changes apply and stick" - in every situation: the wardrobe, shopping, sleeping,
// cutscenes.
//
// Before this, the mod looked at the played character now and then (every 0.75 s / 1 s) and put the look and the
// wardrobe set back after the game had changed them: in a shop every preview showed Jason's or Lucia's own head for a
// second or two, and the set was laid over the shop's piece again (the piece "did not stick").
//
// Now: every time the game dresses a ped that exists it goes through one routine (0x2778520: rcx the ped, rdx the
// outfit it asks for; 6 callers, the dress wrapper 0x19e4e60 among them). A small permanent stub at its start calls
// this core first. When the ped is the played character and the outfit is the game's own (a shop's preview or a
// purchase, the wardrobe, a bed, a cut, a mission), the outfit is read, and what the character wears with it is worked
// out by the very rules the look machines use (ol_want for Jason's whole look, want_from for Lucia's, the wardrobe set
// laid over it): the person's head and body stay, the game's clothes stay. That outfit is put together on the spot with
// the game's own outfit routines, the same ones the mod's put-ons use, and handed to the game in place of its own: the
// character never shows their own head for a frame, and nothing has to be put right afterwards.
// Whatever is not sure leaves the game's outfit as it is (another thread, a piece refused, the game's own checks on the
// outfit not passed): the look machines then put it right as before.
//
// The wardrobe set and the game's own choices: a kind of the set gives way where the game's outfit shows something new
// in it (not the set's piece, not what the game showed there when the kind was last picked: WearSet::base): a shop's
// piece, the wardrobe's, a cutscene's. Where the game shows its usual pieces again (the shop left without buying, the
// cutscene over), the set is back. A purchase stays because the game itself keeps it from then on. Jewellery, makeup and
// tattoos (several at once): the game's new ones go on beside the set's.
// The game routines and the outfit layout were read from the 1.0.2.1 code; the composer's order of calls follows what
// the game's own request routine (0x27993D0, the mod's internal_request) does. Credit for first mapping the dress
// routine and the composer: the protagonist-swap mod (Sweet-Victory, GPL-3.0); no code of it is used here.
// ------------------------------------------------------------------------------------------------
const Site S_APPLY_OUTFIT{0x02778520, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xec, 0x08, 0x01, 0x00, 0x00}};
const Site S_RECORD_OF{0x02778940, {0x56, 0x57, 0x53, 0x48, 0x83, 0xec, 0x30, 0x48, 0x8d, 0x74, 0x24, 0x28, 0x48, 0x89, 0xca, 0x48}};
const Site S_C_ALLOC{0x01AD8D40, {0x56, 0x57, 0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x89, 0xce, 0x48, 0x8d, 0x0d, 0x67, 0xcd, 0xdb}};
const Site S_C_RELEASE{0x01AD8A70, {0x56, 0x48, 0x83, 0xec, 0x20, 0x89, 0xce, 0x48, 0x8d, 0x0d, 0x3a, 0xd0, 0xdb, 0x05, 0xe8, 0xbd}};
const Site S_C_CLEAR{0x027750B0, {0x56, 0x48, 0x83, 0xec, 0x20, 0x89, 0xce, 0x48, 0x8d, 0x0d, 0xfa, 0x09, 0x12, 0x05, 0xe8, 0x7d}};
const Site S_C_ADD{0x01D8E120, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xec, 0x28}};
const Site S_C_ADD_LOOK{0x02775560, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xec, 0xb8}};
const Site S_MASK_OK{0x055B1FC0, {0x89, 0xc8, 0xf6, 0xc2, 0x08, 0x75, 0x1b, 0xf6, 0xc2, 0x04, 0x75, 0x08, 0xf6, 0xc2, 0x02, 0x75}};
constexpr size_t GT_PATCH_LEN = 19;  // 8 pushes + sub rsp,108h: whole instructions, nothing position-dependent
constexpr uint64_t GT_HOOK_MAGIC = 0x314745454D444F4DULL;  // "MODMEEG1"

// the four argument registers as the stub keeps them; the routine's own stack arguments lie above them
struct GtRegs {
    uint64_t r9, r8, rdx, rcx;
};
struct GtHook {
    uint64_t magic;
    uint64_t target;
    void* volatile cb;   // void (*)(GtRegs*), or null
    volatile LONG busy;  // threads inside the callback
    uint32_t installed;
    uint8_t saved[24];   // the routine's first bytes
    uint64_t tramp;      // address of tramp_code (for the stub's indirect jump)
    RUNTIME_FUNCTION rf;
    uint8_t unwind[16];
    uint8_t stub[0x60];
    uint8_t tramp_code[0x40];
};
GtHook* g_gt_hook = nullptr;
// The stub: keeps the argument registers, calls the callback with them (it may give rdx another outfit), puts them
// back and goes on into the routine (its own first instructions, then a jump behind them). Nothing of the caller's
// stack changes, so the routine finds its stack arguments where they were.
void gt_hook_build(GtHook* h, uintptr_t target)
{
    memset(h, 0, sizeof *h);
    h->magic = GT_HOOK_MAGIC;
    h->target = target;
    memcpy(h->saved, reinterpret_cast<const void*>(target), GT_PATCH_LEN);
    uint8_t* t = h->tramp_code;
    memcpy(t, h->saved, GT_PATCH_LEN);
    t += GT_PATCH_LEN;
    st_emit(t, {0xFF, 0x25, 0, 0, 0, 0});
    const uint64_t back = target + GT_PATCH_LEN;
    memcpy(t, &back, 8);
    h->tramp = reinterpret_cast<uint64_t>(h->tramp_code);
    uint8_t* p = h->stub;
    st_emit(p, {0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x48, 0x83, 0xEC, 0x28});  // push rcx; push rdx; push r8; push r9; sub rsp,28h
    st_emit(p, {0xF0, 0xFF, 0x05});                                          // lock inc [busy]
    st_rel(p, &h->busy);
    st_emit(p, {0x48, 0x8B, 0x05});  // mov rax,[cb]
    st_rel(p, &h->cb);
    st_emit(p, {0x48, 0x85, 0xC0, 0x74, 0x07, 0x48, 0x8D, 0x4C, 0x24, 0x28, 0xFF, 0xD0});  // test rax,rax; jz +7; lea rcx,[rsp+28h]; call rax
    st_emit(p, {0xF0, 0xFF, 0x0D});                                                      // lock dec [busy]
    st_rel(p, &h->busy);
    st_emit(p, {0x48, 0x83, 0xC4, 0x28, 0x41, 0x59, 0x41, 0x58, 0x5A, 0x59});  // add rsp,28h; pop r9; pop r8; pop rdx; pop rcx
    st_emit(p, {0xFF, 0x25});                                                  // jmp [tramp]
    st_rel(p, &h->tramp);
    // unwind data for the stub's frame: push rcx, rdx, r8, r9, then 28h
    const uint8_t uw[16] = {0x01, 10, 5, 0x00, 10, 0x42, 6, 0x90, 4, 0x80, 2, 0x20, 1, 0x10, 0, 0};
    memcpy(h->unwind, uw, sizeof uw);
    const auto base = reinterpret_cast<uintptr_t>(h);
    h->rf.BeginAddress = static_cast<DWORD>(reinterpret_cast<uintptr_t>(h->stub) - base);
    h->rf.EndAddress = static_cast<DWORD>(reinterpret_cast<uintptr_t>(p) - base);
    h->rf.UnwindData = static_cast<DWORD>(reinterpret_cast<uintptr_t>(h->unwind) - base);
}
GtHook* gt_hook_find()
{
    char v[40] = {};
    if (!GetEnvironmentVariableA("MODMEE_DRESS_HOOK", v, sizeof v))
        return nullptr;
    const auto a = static_cast<uintptr_t>(_strtoui64(v, nullptr, 16));
    GtHook probe{};
    if (a < 0x10000 || !readable(a, sizeof(GtHook)) || !safe_read(a, &probe, sizeof probe) || probe.magic != GT_HOOK_MAGIC ||
        probe.target != g_base + S_APPLY_OUTFIT.rva)
        return nullptr;
    return reinterpret_cast<GtHook*>(a);
}
// Puts the stub in place (once per game run; an earlier core build's stub is used again). "" or why not.
std::string gt_hook_install()
{
    if (!g_gt_hook)
        g_gt_hook = gt_hook_find();
    if (g_gt_hook && g_gt_hook->installed) {
        uint8_t now[2] = {};
        if (!safe_read(g_base + S_APPLY_OUTFIT.rva, now, 2) || now[0] != 0xFF || now[1] != 0x25)
            return "the dress routine's jump to the stub is gone";
        return "";
    }
    if (!site_ok(S_APPLY_OUTFIT))
        return "the dress routine is not what this build expects (another mod may have changed it)";
    const uintptr_t target = g_base + S_APPLY_OUTFIT.rva;
    if (!g_gt_hook) {
        auto* h = static_cast<GtHook*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!h)
            return "no memory for the stub";
        gt_hook_build(h, target);
        FlushInstructionCache(GetCurrentProcess(), h, 0x1000);
        if (!RtlAddFunctionTable(&h->rf, 1, reinterpret_cast<DWORD64>(h)))
            logf("dress gate: could not register the stub's unwind data (continuing)");
        char v[40];
        snprintf(v, sizeof v, "%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(h)));
        SetEnvironmentVariableA("MODMEE_DRESS_HOOK", v);
        g_gt_hook = h;
    }
    uint8_t jmp[GT_PATCH_LEN];
    memset(jmp, 0x90, sizeof jmp);
    jmp[0] = 0xFF;
    jmp[1] = 0x25;
    jmp[2] = jmp[3] = jmp[4] = jmp[5] = 0;
    const uint64_t to = reinterpret_cast<uint64_t>(g_gt_hook->stub);
    memcpy(jmp + 6, &to, 8);
    int r = -2;
    for (int tries = 0; tries < 20 && r == -2; ++tries)
        r = st_patch_code(target, jmp, sizeof jmp, GT_PATCH_LEN);
    if (r < 0)
        return r == -1 ? "could not list the threads" : r == -2 ? "a thread stayed inside the routine's first bytes" : "could not make the code writable";
    g_gt_hook->installed = 1;
    logf("dress gate: hook in place at %p (stub %p, %d threads held for the write)", reinterpret_cast<void*>(target), static_cast<void*>(g_gt_hook->stub), r);
    return "";
}
void gt_cb(GtRegs* r);
void gt_hook_attach()
{
    if (g_gt_hook && g_gt_hook->installed)
        InterlockedExchangePointer(&g_gt_hook->cb, reinterpret_cast<void*>(&gt_cb));
}
// Clears the callback and waits until no thread is inside it (needed before this DLL is replaced).
void gt_hook_detach()
{
    if (!g_gt_hook && g_base)
        g_gt_hook = gt_hook_find();
    if (!g_gt_hook)
        return;
    InterlockedExchangePointer(&g_gt_hook->cb, nullptr);
    for (int i = 0; i < 2000 && g_gt_hook->busy > 0; ++i)
        Sleep(1);
}

// ---- The game's outfit routines, called directly (the natives cannot be used inside the game's own call)
using GtAlloc = void (*)(uint32_t*, uint8_t*, uint8_t);
using GtOnState = void (*)(uint32_t);
using GtAdd = uint8_t (*)(const uint32_t*, uint32_t, uint8_t, uint8_t);
using GtAddLook = uint8_t (*)(uint32_t, const uint8_t*, uint8_t, uint8_t);
using GtLookup = uintptr_t (*)(uint32_t);
using GtLock = void (*)(uintptr_t);
using GtRecordOf = uintptr_t (*)(const uint8_t*);
using GtMaskOk = uint8_t (*)(uint8_t, uint8_t);
using GtRequest = bool (*)(uint32_t, int32_t, const uint64_t*, const uint64_t*);
bool g_gt_sites = false;  // every routine the gate calls is the 1.0.2.1 code
bool gt_sites_ok()
{
    for (const Site* s : {&S_APPLY_OUTFIT, &S_RECORD_OF, &S_C_ALLOC, &S_C_RELEASE, &S_C_CLEAR, &S_C_ADD, &S_C_ADD_LOOK, &S_MASK_OK, &S_OUTFIT_LOOKUP,
                          &S_LOCK_ENTER, &S_LOCK_LEAVE, &S_OUTFIT_REQUEST})
        if (s != &S_APPLY_OUTFIT && !site_ok(*s))
            return false;
    return true;
}
constexpr uint32_t GT_MAX = 255;
// The pieces of an outfit the game asks for: put into an empty state of ours and read back (raw: no C++ objects here).
bool gt_read_raw(const uint8_t* look, Item* out, uint32_t* n)
{
    const auto enter = reinterpret_cast<GtLock>(g_base + S_LOCK_ENTER.rva);
    const auto leave = reinterpret_cast<GtLock>(g_base + S_LOCK_LEAVE.rva);
    const auto alloc = reinterpret_cast<GtAlloc>(g_base + S_C_ALLOC.rva);
    const auto release = reinterpret_cast<GtOnState>(g_base + S_C_RELEASE.rva);
    const auto clear = reinterpret_cast<GtOnState>(g_base + S_C_CLEAR.rva);
    const auto add_look = reinterpret_cast<GtAddLook>(g_base + S_C_ADD_LOOK.rva);
    const auto lookup = reinterpret_cast<GtLookup>(g_base + S_OUTFIT_LOOKUP.rva);
    const uintptr_t lock = g_base + RVA_OUTFIT_LOCK;
    volatile bool locked = false;
    volatile uint32_t state = 0;
    *n = 0;
    __try {
        enter(lock);
        locked = true;
        uint32_t s = 0;
        uint8_t reused = 0;
        alloc(&s, &reused, 1);
        bool ok = false;
        if (s && s != 0xFFFFFFFFu && (s & 0xFFFF) != 0xFFFF) {
            state = s;
            clear(s);
            add_look(s, look, 0, 0);
            const uintptr_t e = lookup(s);
            uint32_t cnt = 0;
            uintptr_t pairs = 0;
            if (e > 0x10000 && rd(e + OUTFIT_ITEM_COUNT, cnt) && rd(e + OUTFIT_ITEMS, pairs) && cnt <= GT_MAX && (cnt == 0 || pairs > 0x10000)) {
                ok = cnt == 0 || safe_read(pairs, out, cnt * sizeof(Item));
                if (ok)
                    *n = cnt;
            }
            clear(s);
            release(s);
            state = 0;
        }
        leave(lock);
        locked = false;
        return ok;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        __try {
            if (state) {
                clear(state);
                release(state);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
        if (locked) {
            __try {
                leave(lock);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
        *n = 0;
        return false;
    }
}
// An outfit of the pieces, put together by the game's own routines in a state of ours and asked for (files) as the
// mod's put-ons are: its 12 bytes, as the dress routine takes them. 1 made, 0 failed, -1 a piece refused (raw).
int gt_make_raw(const Item* items, uint32_t n, uint8_t* look12, uint32_t* state_out, uint32_t* refused_at)
{
    const auto enter = reinterpret_cast<GtLock>(g_base + S_LOCK_ENTER.rva);
    const auto leave = reinterpret_cast<GtLock>(g_base + S_LOCK_LEAVE.rva);
    const auto alloc = reinterpret_cast<GtAlloc>(g_base + S_C_ALLOC.rva);
    const auto release = reinterpret_cast<GtOnState>(g_base + S_C_RELEASE.rva);
    const auto clear = reinterpret_cast<GtOnState>(g_base + S_C_CLEAR.rva);
    const auto add = reinterpret_cast<GtAdd>(g_base + S_C_ADD.rva);
    const auto lookup = reinterpret_cast<GtLookup>(g_base + S_OUTFIT_LOOKUP.rva);
    const auto request = reinterpret_cast<GtRequest>(g_base + S_OUTFIT_REQUEST.rva);
    const uintptr_t lock = g_base + RVA_OUTFIT_LOCK;
    volatile bool locked = false;
    volatile uint32_t state = 0;
    *state_out = 0;
    __try {
        enter(lock);
        locked = true;
        uint32_t s = 0;
        uint8_t reused = 0;
        alloc(&s, &reused, 1);
        if (!s || s == 0xFFFFFFFFu || (s & 0xFFFF) == 0xFFFF) {
            leave(lock);
            locked = false;
            return 0;
        }
        state = s;
        clear(s);
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t pair[2] = {items[i].h, items[i].v};
            if (!add(pair, s, 0, 0)) {
                *refused_at = i;
                clear(s);
                release(s);
                state = 0;
                leave(lock);
                locked = false;
                return -1;
            }
        }
        leave(lock);
        locked = false;
        // the game's own request routine: works the outfit out, makes its record and asks for its files
        const uint64_t done[4] = {}, failed[4] = {};
        if (!request(s, OWNER_SCRIPT, done, failed)) {
            enter(lock);
            locked = true;
            clear(s);
            release(s);
            state = 0;
            leave(lock);
            locked = false;
            return 0;
        }
        enter(lock);
        locked = true;
        const uintptr_t e = lookup(s);
        const bool got = e > 0x10000 && safe_read(e, look12, 12);
        leave(lock);
        locked = false;
        if (!got) {
            enter(lock);
            locked = true;
            clear(s);
            release(s);
            state = 0;
            leave(lock);
            locked = false;
            return 0;
        }
        *state_out = s;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (!locked) {
            __try {
                enter(lock);
                locked = true;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
        __try {
            if (state) {
                clear(state);
                release(state);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
        if (locked) {
            __try {
                leave(lock);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
        *state_out = 0;
        return 0;
    }
}
void gt_release_raw(uint32_t s)
{
    const auto enter = reinterpret_cast<GtLock>(g_base + S_LOCK_ENTER.rva);
    const auto leave = reinterpret_cast<GtLock>(g_base + S_LOCK_LEAVE.rva);
    const auto release = reinterpret_cast<GtOnState>(g_base + S_C_RELEASE.rva);
    const auto clear = reinterpret_cast<GtOnState>(g_base + S_C_CLEAR.rva);
    const uintptr_t lock = g_base + RVA_OUTFIT_LOCK;
    volatile bool locked = false;
    __try {
        enter(lock);
        locked = true;
        clear(s);
        release(s);
        leave(lock);
        locked = false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (locked) {
            __try {
                leave(lock);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
    }
}
// The dress routine's own first checks, made on our outfit before it is handed over (else the routine would refuse it
// and the game's own change would be lost): its record is there, its kind fits the record, the caller's token matches.
// 1 fits; 0 no record; -1 kind; -2 token; -3 fault (raw).
int gt_fits_raw(const uint8_t* look12, uint64_t token, uint64_t* rec_token)
{
    const auto record_of = reinterpret_cast<GtRecordOf>(g_base + S_RECORD_OF.rva);
    const auto mask_ok = reinterpret_cast<GtMaskOk>(g_base + S_MASK_OK.rva);
    __try {
        const uintptr_t rec = record_of(look12);
        if (rec < 0x10000)
            return 0;
        uint8_t b39 = 0;
        uint64_t tok = 0;
        if (!rd(rec + 0x39, b39) || !rd(rec + 0x3D8, tok))
            return 0;
        *rec_token = tok;
        if (!(mask_ok(b39, look12[10]) & 1))
            return -1;
        if (tok != token)
            return -2;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -3;
    }
}

int gt_rec39_raw(const uint8_t* look12)  // the record's byte 0x39 of an outfit (-1: no record)
{
    const auto record_of = reinterpret_cast<GtRecordOf>(g_base + S_RECORD_OF.rva);
    __try {
        const uintptr_t rec = record_of(look12);
        uint8_t b = 0;
        return rec > 0x10000 && rd(rec + 0x39, b) ? b : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -2;
    }
}
std::string gt_hex(const uint8_t* p, int n)
{
    std::string s;
    char b[4];
    for (int i = 0; i < n; ++i) {
        snprintf(b, sizeof b, "%02x", p[i]);
        s += b;
        if (i % 4 == 3 && i + 1 < n)
            s += ' ';
    }
    return s;
}
// ---- What the game asks for, and what the played character wears with it
// The mod's ticks run on several of the game's threads, one after another (12-09 log: the tick moved between 3 threads
// within 0.1 s), and the game may dress the player on any of them. The tick holds this lock while it runs; the gate
// only works when it can take it at once (else the game's outfit is left as it is and the look machines put it right).
SRWLOCK g_gt_mx = SRWLOCK_INIT;
std::atomic<DWORD> g_gt_mx_owner{0};   // the thread holding it for a tick (0: none)
std::atomic<DWORD> g_gt_inside_tid{0};  // the thread inside the gate's own work (its tick waits for nothing then)
std::atomic<uint32_t> g_gt_busy{0};    // the game dressed the player while the mod's tick ran
bool g_gt_on = false;                  // the hook is in and the callback attached
bool g_gt_test = false;                // test only: the put-on now under way counts as the game's own
std::atomic<uint32_t> g_gt_own_seen{0}, g_gt_faults{0}, g_gt_calls{0};
uint32_t g_gt_done = 0, g_gt_left = 0, g_gt_failed = 0, g_gt_said = 0;
// The game's last outfit for a character (its own idea of what they wear): from the dress routine, or read off the
// body when nothing of the game's was seen (a start, a load the gate did not see)
struct GtGame {
    std::vector<Item> pieces;
    uintptr_t stripped_on = 0;
    bool from_game = false;  // asked for by the game itself (not read off the body)
    double at = 0;
    uint32_t gen = 0;
};
std::map<uint32_t, GtGame> g_gt_game;
uint32_t g_gt_game_gen = 0;
// Outfits of ours, put together and asked for (files loading or in). The dress routine takes an outfit only once its
// files are in (its record's byte 39 holds the parts loaded; 12-09: ours had 0 right after it was asked for, the
// game's own 15 a tenth of a second later). So: the one on the played character now (cur) is kept ready - the game's
// next re-dress with the same outfit (a bed, a cutscene's end, a shop left) is answered with it at once - and a new one
// (a shop's preview) is put together and asked for at once; till its files are in, the game gets the one on now
// (nothing on the body changes), and the new one goes on from the mod's tick as soon as they are (pend).
struct GtOut {
    uint32_t state = 0;
    uint8_t look[16] = {};
    std::vector<Item> want;
    double used = 0;
    uint32_t who = 0;        // the main character the gate last answered the game with it for (0: never)
};
std::vector<GtOut> g_gt_outs;
// Pin the actual complete outfit across the short gap between a mod put-on
// (which invalidates g_gt_cur) and the next wardrobe or cutscene request.
struct StoryReady {
    int index = -1;
    uintptr_t actor = 0;
    uint32_t who = 0, load = 0, set = 0;
} g_story_ready;
int g_gt_cur = -1;   // the outfit on the played one now (-1: not known)
int g_gt_pend = -1;  // the outfit to put on as soon as its files are in (-1: none)
double g_gt_pend_at = 0, g_gt_own_at = -100;
struct StoryPending {
    uintptr_t ped;
    uint32_t who, load, set, dresses;
    bool fade;
    bool wheel = false;
    bool interrupted_pick = false;
    bool current(uintptr_t p, uint32_t w, uint32_t epoch, uint32_t edit, uint32_t seq, bool loaded) const {
        return p && p == ped && w == who && edit == set && seq == dresses &&
            (load == epoch || (fade && !loaded && epoch == load + 1));
    }
};
StoryPending g_story_pending{};
void gt_queue_story(int index, uintptr_t ped, uint32_t who, bool native = false)
{
    g_gt_pend = index;
    g_gt_pend_at = g_now;
    g_story_pending = {ped, who, g_load_over_gen, g_wd_gen, g_story_dresses.load(),
                       native && g_load_now && !g_load_had_screen};
}
uint32_t g_gt_pend_gen = 0;  // counted up each time the waiting outfit went on (gt_handles: waiting for it again is a new wait)
std::atomic<bool> g_gt_own_far{false};        // the mod dressed the played one outside its tick: the outfit on now is not known
// (12-10, "suddenly you see Lucia again for a few frames") The game dressed the played one while a tick of the mod's ran
// on another thread: the gate could not answer, the game's own outfit (her own head) went on and stayed till the look
// machines' next round a second later - 31 to 37 times a session in the log. Now the gate waits a moment for the tick
// (gt_lock_wait), and what still slips through is marked here: the tick puts ours on at once (gt_missed_me).
std::atomic<uint32_t> g_gt_me_missed{0};  // the number of the tick it happened in, + 1 (0: nothing missed)
// A missed callback belongs to a specific actor, world and request.
struct MissedDress {
    uintptr_t ped = 0;
    uint32_t who = 0, seen = 0, event = 0, epoch = 0;
    bool current(uintptr_t p, uint32_t w, uint32_t s, uint32_t e, uint32_t world) const {
        return p && w && ped == p && who == w && seen == s && event == e && epoch == world;
    }
};
SRWLOCK g_gt_miss_mx = SRWLOCK_INIT;
Item g_gt_miss_items[GT_MAX];
uint32_t g_gt_miss_n = 0;
MissedDress g_missed;
std::atomic<uint32_t> g_gt_seen_seq{0};  // re-dresses of the played one the gate answered, counted (gt_body)
std::atomic<uint32_t> g_gt_tick_no{0};    // the mod's ticks, counted
uint32_t g_gt_waited = 0, g_gt_me_put = 0;  // re-dresses answered after a wait for the tick; missed ones put right from the tick
uint32_t g_gt_miss_old = 0;                 // ... whose note of the game's outfit was not the newest any more (dropped)
alignas(16) uint8_t g_gt_slots[8][16];
uint32_t g_gt_slot = 0;
struct GtRepeat {
    uint8_t look[12];
    int n;
    double first, quiet_until;
};
std::vector<GtRepeat> g_gt_rep;  // the game asking for the same outfit again and again: left to it for a while
std::vector<Item> g_gt_test_last;
// Copies of the played character that the game makes (12-09 17:08, seen live in a clothes shop: the shop hides the player
// - visible 0, by its script - and shows every preview on a stand-in of the same model 1.3 m away; cutscenes and the
// pause menu's character page show copies too). Each copy gets what the played one would wear with the outfit the game
// gives the copy. Keep the selected identity, including hair and cosmetics, but use the complete native clothing list.
struct GtCopy {
    bool await_catalog = false;
    std::vector<Item> repair_row;
    uint32_t who = 0, load = 0;
    bool shaped = false;
    uintptr_t ptr = 0;
    vise::NativeHandle h{};  // taken on the mod's tick (invalid till then)
    int cur = -1, pend = -1;  // ours on it now; ours waiting for its files
    double pend_at = 0, seen = 0;
    uint32_t done = 0;
};
std::vector<GtCopy> g_gt_copies;
std::atomic<uintptr_t> g_gt_copy_missed{0};  // a copy the game dressed while the mod's tick ran (the gate could not answer)
// Changed people of the world (a look or a wardrobe set saved in the editor, creator.inc): every outfit the game gives
// them gets the chosen person's head, skin, hair and body and their set before it goes on - a cutscene's, an activity's, a
// mission's, a change of clothes. Their clothes stay the game's. Only people the mod's tick has checked as adults (fail
// closed): anyone it has not checked yet, or an outfit with pieces it has not read yet, is left to the tick.
struct GtPerson {
    uintptr_t ptr = 0;
    uint64_t lo = 0, model = 0;
    int cur = -1, pend = -1;  // ours on them now; ours waiting for its files
    double pend_at = 0, seen = 0;
    uint32_t done = 0;
};
std::vector<GtPerson> g_gt_people;
GtPerson* gt_person_of(uintptr_t ped, uint64_t lo, uint64_t model, bool add)
{
    for (auto& x : g_gt_people)
        if (x.ptr == ped) {
            if (x.lo != lo && lo) {  // the slot holds someone else now
                if (!add)
                    return nullptr;
                x = GtPerson{};
                x.ptr = ped, x.lo = lo, x.model = model, x.seen = g_now;
            }
            return &x;
        }
    if (!add || g_gt_people.size() >= 16)
        return nullptr;
    g_gt_people.push_back(GtPerson{});
    auto& x = g_gt_people.back();
    x.ptr = ped, x.lo = lo, x.model = model, x.seen = g_now;
    return &x;
}
GtCopy* gt_copy_of(uintptr_t ped, bool add)
{
    for (auto& c : g_gt_copies)
        if (c.ptr == ped)
            return &c;
    if (!add || g_gt_copies.size() >= 8)
        return nullptr;
    g_gt_copies.push_back(GtCopy{});
    g_gt_copies.back().who = g_who_played;
    g_gt_copies.back().load = g_load_over_gen;
    g_gt_copies.back().ptr = ped;
    g_gt_copies.back().seen = g_now;
    return &g_gt_copies.back();
}
CompanionChoice g_companion;
// A model can be resident before its head is registered. Resume a
// rejected composition on a readiness change, never on a timer.
struct RefusedPiece {
    uint32_t item = 0;
    bool ready = false;
    bool resumed(bool available) {
        if (!item) return false;
        const bool changed = !ready && available;
        ready = available;
        return changed;
    }
};
bool companion_available(uint32_t h, int resident)
{
    if (!h || resident != 2) return false;
    return nk_def_type(h) != 0;
}
struct CompanionActor {
    RefusedPiece refused;
    vise::NativeHandle h{};
    uint64_t seq=0;
    bool applied=false, pending=false, seen=false, awaiting_source=false, queued_switch=false;
    int index=-1;
    double at=0;
    std::vector<Item> clothes,repair_row;
};
std::unordered_map<uintptr_t,CompanionActor> g_companion_actors;
#include "wheel.inc"
wheel::Snapshot g_wheel;
// an outfit of ours that is on someone now or waiting for its files: never given back
bool gt_out_busy(int i)
{
    if (!g_wheel.worn.empty() && g_gt_outs[size_t(i)].want==g_wheel.worn) return true;
    for (const auto& pair : g_companion_actors) if (pair.second.index==i) return true;
    if (i == g_gt_cur || i == g_gt_pend || i == g_story_ready.index)
        return true;
    for (const auto& c : g_gt_copies)
        if (i == c.cur || i == c.pend)
            return true;
    for (const auto& c : g_gt_people)
        if (i == c.cur || i == c.pend)
            return true;
    return false;
}
// Who a ped is, by its model (the model record at ped+0x20, as the game's model map has it): the played character
// switched (the character wheel) is never dressed as the one played a tick before.
uintptr_t g_gt_arch_jason = 0, g_gt_arch_lucia = 0, g_gt_arch_lucia2 = 0;  // Lucia: her story model, and "player_lucia" if it differs
uint32_t gt_who_of(uintptr_t ped)
{
    uintptr_t a = 0;
    if (!rd(ped + 0x20, a) || !a)
        return 0;
    return a == g_gt_arch_jason ? PERSCHAR_JASON : a == g_gt_arch_lucia || a == g_gt_arch_lucia2 ? PERSCHAR_LUCIA : 0;
}
bool g_gt_inside = false;  // the gate's own work is under way on this thread (no second one inside it)

bool gt_active(uint32_t who) { return g_gt_on && who && g_gt_game.count(who) != 0; }
// the clothes of the game's last own outfit for a main character (other_look.inc: the way back from a look of the other sex)
std::vector<Item> gt_game_cloth(uint32_t who)
{
    std::vector<Item> v;
    const auto it = g_gt_game.find(who);
    if (it != g_gt_game.end())
        for (const auto& i : it->second.pieces)
            if (ol_clothing(i.h))
                v.push_back(i);
    return v;
}
// a kind and the kinds it shares a body place with: a one-piece and tops or bottoms, the outer tops among themselves
// (t-shirt, shirt, sweatshirt, hoodie, jacket, vest: the game's outfit decides the layers), the bottoms among themselves
// (12-09 17:16, live in a shop: swim shorts the game put on stayed under the set's track pants - pants and shorts are
// two kinds), a hat and a helmet
inline bool gt_outer_top(int k) { return k >= 0 && k <= 5; }
inline bool gt_bottom(int k) { return k >= 10 && k <= 14; }
bool gt_related(int k, int k2)
{
    return k2 == k || (wd_full_body(k) && wd_top_bottom(k2)) || (wd_top_bottom(k) && wd_full_body(k2)) || (gt_outer_top(k) && gt_outer_top(k2)) ||
           (gt_bottom(k) && gt_bottom(k2)) || (k == 17 && k2 == 18) || (k == 18 && k2 == 17);
}
bool gt_in_related(int k, uint32_t h)
{
    for (int k2 = 0; k2 < WD_N; ++k2)
        if (gt_related(k, k2) && wd_in_kind(k2, h))
            return true;
    return false;
}
// A piece the game itself chose for them (a shop's, the wardrobe's, a cutscene's), not their own head and body and not a
// look's piece: Jason with a whole look - his clothes (his face and hair are the look's); Lucia with the person's
// look - her clothes and the looks chosen in the game's shops; without a look - anything.
bool is_old(uint32_t h);
bool gt_choice_piece(uint32_t who, uint32_t h)
{
    if (who == PERSCHAR_JASON && g_ol.who == who && g_ol.st != OlState::Off)
        return ol_clothing(h) && !contains(g_ol.items, h);
    if (who == PERSCHAR_LUCIA && g_cfg.enabled) {
        if (contains(g_src_items, h) || is_old(h))
            return false;
        return is_wearable(h) || ol_clothing(h) || is_custom_look(h, look_sub(h));
    }
    return true;
}
// The set's kind k gives way to the game: its outfit shows a piece of its own choice in k (or a kind sharing k's
// places) that is neither the set's nor what the game showed there when k was last picked.
bool gt_steps_aside(uint32_t who, int k, const std::vector<Item>& game, const WearSet& w)
{
    if (wd_stack(k) && w.has(k))
        return false;  // several at once: the game's new ones go on beside the set's (wd_merge keeps them)
    const auto b = w.base.find(k);
    if (b == w.base.end())
        return false;  // no baseline yet (a set from before this build): the set as it is
    const auto mine = w.kinds.find(k);
    const auto was = w.was.find(k);
    for (const auto& g : game) {
        if (wd_item_in(b->second, g.h) || (mine != w.kinds.end() && wd_item_in(mine->second, g.h)) || (was != w.was.end() && wd_item_in(was->second, g.h)))
            continue;
        if (k == 31 && g.h == hairwear::choppy && hairwear::available(who, w))
            continue;  // the last fitted sample is still ours when switching back to Original
        if (!gt_choice_piece(who, g.h) || !gt_in_related(k, g.h))
            continue;
        if (k == 31 && hairwear::mixed_cut(who, w, game, g))
            continue;
        return true;
    }
    return false;
}
bool shower_active(uint32_t who);
namespace garment { bool jewellery(int k); }
// A catalog revision is not an outfit choice. On entry to a character,
// preserve what that body wears until the player commits an outfit change.
struct GameLayers {
    uint32_t who = 0, load = 0;
    uintptr_t actor = 0;
    bool edited = false, style = false;
    // Keep the accepted copy's omissions only for this actor and outfit.
    // The pending exact request is cleared as soon as the game takes over.
    struct {
        uint32_t revision = 0;
        std::vector<Item> outfit, omitted;
    } close;
    bool same(uint32_t w, uintptr_t p, uint32_t gen) const {
        return w && p && who==w && actor==p && load==gen;
    }
    void observe(uint32_t w, uintptr_t p, uint32_t gen, bool dress=false) {
        if (dress || !same(w,p,gen)) *this={w,gen,p,false};
    }
    void commit(uint32_t w, uintptr_t p, uint32_t gen, bool clothing = true) {
        if (same(w,p,gen)) {
            close = {};
            edited = clothing;
            style = !clothing;
        }
    }
    // The editor's outfit is a single change. Once accepted, individual
    // removals (including a hat or glasses) belong to the game.
    void accepted(uint32_t w, uintptr_t p, uint32_t gen) {
        if (!same(w,p,gen)) return;
        edited = style = false;
        close = {};
        if (!g_wd_exact.current(w) || g_wd_copy_skip_who != w || g_wd_copy_skip_gen != g_wd_gen) return;
        for (const auto& [kind,row] : g_wd_copy_skip_set.kinds) {
            if (!garment::jewellery(kind)) continue;
            for (const auto& item : row)
                if (g_wd_copy_skip.has(item.h) && !contains(g_wd_exact.items,item.h))
                    close.omitted.push_back(item);
        }
        if (!close.omitted.empty()) {
            close.revision = g_wd_gen;
            close.outfit = g_wd_exact.items;
        }
    }
    bool keep(uint32_t w, uintptr_t p, uint32_t gen) const {
        return same(w,p,gen) && !edited;
    }
};
GameLayers g_game_layers;
bool g_game_cut = false, g_cancel_old_layers = false;
bool gt_preview_piece(const Item& i);
bool game_layers(uint32_t who)
{
    if (!g_gt_on || (who!=PERSCHAR_LUCIA && who!=PERSCHAR_JASON) ||
        g_bs_on || g_pe.on || g_gt_test || un_manual_on() || shower_active(who)) return false;
    const bool mirror=g_subj.on && g_subj.real_who==who && g_subj.who==who && !g_subj.cross;
    if (g_subj.on && (!mirror || wardrobe_edited(who) || full_pending(who))) return false;
    return who==g_who_played && (g_game_cut || g_game_layers.keep(who,real_player_ptr(),g_load_over_gen));
}
void choose_after_sleep(uint32_t who);
void commit_outfit(uint32_t who)
{
    const bool clothing = wardrobe_edited(who);
    if (clothing) choose_after_sleep(who);
    g_game_layers.commit(who,real_player_ptr(),g_load_over_gen,clothing);
}
bool game_style_due(uint32_t who)
{
    return g_game_layers.same(who,real_player_ptr(),g_load_over_gen) && g_game_layers.style;
}
void finish_outfit(uint32_t who)
{
    if (!g_subj.on && !g_cc.open && !g_bs_on && !g_pe.on && who == g_who_played &&
        wd_main_sex(who) == (who == PERSCHAR_JASON ? 2 : 1))
        g_game_layers.accepted(who,real_player_ptr(),g_load_over_gen);
}
// Removing a look is not a new clothing selection. Start a new editor
// baseline so explicitly picking clothes after the reset still works.
void reset_layers(uint32_t who)
{
    if (who != PERSCHAR_LUCIA && who != PERSCHAR_JASON) return;
    if (g_cc_who == who) {
        g_game_open_who = who;
        g_game_open_clothes = wardrobe_clothes();
        g_game_open_set = g_wear.kinds;
        g_game_open_tattoo_off = g_wear.tattoo_off;
        g_game_open_fit = wd_hair_fitted();
        g_game_open_full = g_full_model;
        g_game_open_edit = g_full_edit;
        g_wd_changed_in_subj = false;
        g_wd_copy.drop();
    }
    if (who != g_who_played || (g_subj.on && g_subj.real_who != who)) return;
    ++g_outfit_epoch;
    g_game_layers.observe(who, real_player_ptr(), g_load_over_gen, true);
    g_gt_cur = g_gt_pend = -1;
    g_wd_exact = WdExact{};
    g_wd_keep.drop();
}
bool wheel_current(uint32_t who)
{
    return g_wheel.matches(who,real_player_ptr(),g_load_over_gen,g_wd_gen,g_outfit_epoch.load());
}
// A wheel pick belongs to this body only. Never write it to a character file.
bool g_wheel_picked=false;
std::vector<Item> g_wheel_picks;
// Keep the last applied accessories while a replacement streams. A refused
// or superseded request must never become the next outfit's selection.
void wheel_applied(const std::vector<Item>& worn)
{
    g_wheel_picks=wheel::select(worn,true);
    g_wheel_picked=true;
}
// The played one's set as it goes on now: without the kinds that give way to the game's own choices.
WearSet g_gt_eff;
const WearSet& gt_native_set(uint32_t who)
{
    const uint32_t mine = g_cc_who ? g_cc_who : PERSCHAR_LUCIA;
    if (!who || who != mine || g_wear.empty()) return g_wear;
    if (game_layers(who) && wd_main_sex(who)==(who==PERSCHAR_JASON?2:1)) {
        g_gt_eff=g_wear;
        for (int k=0; k<=30; ++k) {
            g_gt_eff.kinds.erase(k);
            g_gt_eff.was.erase(k);
        }
        // A native clothing request can also be a barber preview. Give a
        // single new catalogue cut the usual temporary priority. Never
        // edit the saved pick or infer a purchase from the time in a chair.
        if (!g_wd_bake_saved && !g_wear_cross && !g_full_model && hairwear::played(who) &&
            g_wear.has(31) && g_wear.kinds.at(31).size() == 1 && gt_active(who)) {
            const auto& sample = g_gt_game.at(who);
            if (sample.from_game) {
                // Check the primary alone so a colour-only change cannot
                // make a return to the baseline look like a new haircut.
                const Item cut = wd_salon_cut(sample.pieces);
                if (cut.h && gt_steps_aside(who, 31, {cut}, g_wear)) {
                    g_gt_eff.kinds.erase(31);
                    g_gt_eff.was.erase(31);
                }
            }
        }
        return g_gt_eff;
    }
    if (!gt_active(who)) return g_wear;
    const auto& game = g_gt_game[who].pieces;
    std::vector<int> aside;
    for (const auto& [k, v] : g_wear.kinds)
        if (gt_steps_aside(who, k, game, g_wear))
            aside.push_back(k);
    for (const auto& [k, v] : g_wear.was)
        if (!g_wear.has(k) && gt_steps_aside(who, k, game, g_wear))
            aside.push_back(k);
    if (aside.empty())
        return g_wear;
    g_gt_eff = g_wear;
    for (int k : aside)
        g_gt_eff.kinds.erase(k), g_gt_eff.was.erase(k);
    return g_gt_eff;
}
const WearSet& gt_base_set(uint32_t who)
{
    if (g_wd_bake_saved) return gt_native_set(who);  // thumbnail for the unmodified shop item
    return hairwear::visible(who, gt_native_set(who), g_gt_eff);
}
const WearSet& gt_main_set(uint32_t who)
{
    const auto& base=gt_base_set(who);
    if (!g_wheel_picked || who!=g_who_played || g_subj.on || g_cc.open || g_pe.on ||
        g_bs_on || g_game_cut || !wheel_current(who) || shower_active(who)) return base;
    if (&base!=&g_gt_eff) g_gt_eff=base;
    for (int k : wheel::kinds) {
        g_gt_eff.was.erase(k);
        g_gt_eff.kinds[k].clear();
    }
    // Preserve unrelated entries in Other when changing a belt attachment.
    for (auto* group : {&g_gt_eff.kinds,&g_gt_eff.was})
        if (auto it=group->find(30); it!=group->end())
            std::erase_if(it->second,wheel::accessory);
    for (const auto& i:g_wheel_picks) g_gt_eff.kinds[wd_kind_of(i.h)].push_back(i);
    return g_gt_eff;
}
// A kind picked (or taken off) in the editor: what the game shows in it and the kinds sharing its places joins its
// baseline - the pick wins over the game's choices there up to now, a later one of the game's wins over it. Joined, not
// replaced: under a piece of the set the body does not show the game's own piece, and that one must stay known.
void gt_note_pick(WearSet& w, int k, uint32_t who)
{
    if (k < 0 || k >= WD_N)
        return;
    std::vector<Item>& b = w.base[k];
    auto take = [&](const std::vector<Item>& from) {
        for (const auto& i : from)
            if (gt_in_related(k, i.h) && !wd_item_in(b, i.h) && b.size() < 120)
                b.push_back(i);
    };
    if (who && who == g_who_played && g_gt_game.count(who))
        take(g_gt_game[who].pieces);
    take(g_wd_seen);
}
// The game's own outfit seen for the first time with a set made before this build: its pieces are each kind's baseline.
void gt_base_fill(uint32_t who, const std::vector<Item>& game)
{
    const uint32_t mine = g_cc_who ? g_cc_who : PERSCHAR_LUCIA;
    if (who != mine || g_wear.empty())
        return;
    int n = 0;
    auto fill = [&](int k) {
        if (g_wear.base.count(k))
            return;
        std::vector<Item> b;
        for (const auto& i : game)
            if (gt_in_related(k, i.h) && !wd_item_in(b, i.h))
                b.push_back(i);
        g_wear.base[k] = std::move(b);
        ++n;
    };
    for (const auto& [k, v] : g_wear.kinds)
        fill(k);
    for (const auto& [k, v] : g_wear.was)
        fill(k);
    if (n) {
        cc_touch();
        logf("dress gate: the game's own outfit is the baseline of %d kinds of the set from now on (the set from before: a shop's new piece wins over it, the usual ones do not)", n);
    }
}
bool shower_active(uint32_t who);
std::vector<Item> orig_game_baseline(uint32_t who);
void gt_note_game(uint32_t who, std::vector<Item> pieces, bool from_game)
{
    // A missed callback or a load can sample the activity too. Keep the prior street outfit.
    if (shower_active(who)) return;
    if (story_body::inspect(pieces).mixed(who)) return;
    if (from_game && !g_gt_test && !g_cc.open && !g_subj.on && !g_bs_on && !g_pe.on &&
        who==g_who_played && gt_who_of(real_player_ptr())==who && !un_manual_on() &&
        !story_body::stripped(who,pieces) && (story_body::own(who,story_body::inspect(pieces)) || story_ok(who,pieces))) {
        g_game_layers.observe(who,real_player_ptr(),g_load_over_gen,true);
        g_cancel_old_layers=true;
    }
    GtGame& g = g_gt_game[who];
    g.pieces = std::move(pieces);
    g.stripped_on = story_body::stripped(who, g.pieces) ? real_player_ptr() : 0;
    g.from_game = from_game;
    g.at = g_now;
    g.gen = ++g_gt_game_gen;
    if (from_game && !game_layers(who))
        gt_base_fill(who, g.pieces);
}
// The shower uses its own named outfit. Its cleanup checks this same character slot.
// Check on the script tick only. The dress callback runs on other threads and reads
// the snapshot under the gate lock. A normal wardrobe towel is not an activity.
struct ShowerOutfit {
    static constexpr uint32_t key = 0xa714bf1a;
    // BedAnimSceneActionV2 chooses a different wardrobe for each protagonist.
    static constexpr uint32_t jason_bed = 0x89db5aec, lucia_bed = 0x1116fccb;
    static bool named(uint32_t w, uint32_t id) {
        return (w == PERSCHAR_JASON && (id == key || id == jason_bed)) ||
               (w == PERSCHAR_LUCIA && (id == key || id == lucia_bed));
    }
    static bool same_request(uint32_t w, uintptr_t ped, uint32_t gen, uint32_t set,
                             uint32_t owner, uintptr_t source, uint32_t epoch, uint32_t revision) {
        return w && ped && w==owner && ped==source && gen==epoch && set==revision;
    }
    static bool entry(unsigned before, unsigned after) {
        // Complete outfit removes both outdoor layers and footwear at once.
        return (before & 3u) == 3u && !(after & 3u);
    }
    void anticipate(uint32_t w, uintptr_t ped, uint32_t gen, double now) {
        if (!active(w,ped,gen,now) && !chosen(w,ped,gen)) {
            *this = {};
            who=w; actor=ped; load=gen; until=now+0.20;
        }
    }
    template<class List, class Clothing>
    static List combine(const List& selected, const List& native, Clothing clothing) {
        List out;
        for (const auto& i : selected) if (!clothing(i)) out.push_back(i);
        for (const auto& i : native) if (clothing(i)) out.push_back(i);
        return out;
    }
    uint32_t who = 0, load = 0;
    uintptr_t actor = 0;
    double until = 0;
    bool active(uint32_t w, uintptr_t ped, uint32_t gen, double now) const {
        return w && w == who && ped && ped == actor && load == gen && now < until;
    }
    // Bed slots can stay selected in free roam. Only a deliberate clothing
    // change supersedes one, and only on this actor in this visit to bed.
    uint32_t slot = 0;
    bool edited = false;
    bool chosen(uint32_t w, uintptr_t ped, uint32_t gen) const {
        return edited && w && w == who && ped && ped == actor && gen == load;
    }
    bool choose(uint32_t w, uintptr_t ped, uint32_t gen, double now, bool cut) {
        if (cut || !active(w,ped,gen,now) || slot == key || !named(w,slot)) return false;
        edited = true;
        until = 0;
        return true;
    }
    void observe(uint32_t w, uintptr_t ped, uint32_t gen, double now, uint32_t id, bool cut = false) {
        if (!w || !ped || (w != PERSCHAR_LUCIA && w != PERSCHAR_JASON)) { *this = {}; return; }
        if (edited) {
            if (!cut && chosen(w,ped,gen) && id == slot) return;
            *this = {};
        }
        if (named(w,id)) { who=w; actor=ped; load=gen; slot=id; until=now+0.4; }
        else {
            slot = 0;  // grace for streaming never authorizes an override
            if (!active(w,ped,gen,now)) *this = {};
        }
    }
};
ShowerOutfit g_shower;
unsigned activity_layers(const std::vector<Item>& items)
{
    unsigned mask = 0;
    for (auto& i : items) {
        const auto k = wd_kind_of(i.h);
        if (wd_full_body(k) || (k >= 10 && k <= 12) || k == 14) mask |= 1;
        if (k == 15) mask |= 2;
    }
    return mask;
}
bool shower_active(uint32_t who)
{
    return g_shower.active(who, real_player_ptr(), g_load_over_gen, g_now);
}
// May the gate change what the game puts on the played one now? "" yes, else why not.
bool story_saving();
const char* gt_why_not(uint32_t who, bool activity = false)
{
    if (!activity && shower_active(who)) return "game activity outfit";
    if (!g_cfg.dress_gate)
        return "off in the ini";
    if (g_load_screen)
        return "a loading screen";
    if (story_saving())
        return "a save is in progress or queued";
    if (g_cc.open || g_subj.on)
        return "the editor is open";
    if (un_manual_on())
        return "Naked is on";
    if (who != PERSCHAR_JASON && who != PERSCHAR_LUCIA)
        return "not Lucia or Jason";
    if (who == PERSCHAR_JASON && g_ol.who == who && ol_busy())
        return "his look is going on";
    if (who == PERSCHAR_JASON && g_ol.who == who && ol_on() && (g_ol.items.empty() || g_ol.kill))
        return "his look is not ready";
    if (who == PERSCHAR_LUCIA && g_cfg.enabled && (g_stage != Stage::Ready || g_src_items.empty()))
        return "her look is going on";
    return "";
}
bool ol_recovery_wait()
{
    return g_gt_pend >= 0 || g_game_cut || g_cc.open || g_pe.on || g_story_manual ||
           orig_due_for(OL_JASON) || story_saving() || wd_at_work();
}
std::vector<Item> want_from(const std::vector<Item>& lucia);
std::vector<Item> story_restore(uint32_t who, const std::vector<Item>& worn, const std::vector<Item>& app);
// Grouping garments at the end turns an unchanged native outfit into a
// replacement. While it streams, the shop can change one item (even on a
// previously bare wrist) without sending another full outfit to the gate.
bool gt_keep_native_jason(uint32_t who, const std::vector<Item>& game, const std::vector<Item>& selected)
{
    return who == PERSCHAR_JASON && selected == game && !g_game_cut && !g_load_now && !g_story_manual &&
           !g_cc.open && !g_subj.on && !g_wheel_picked && !ol_on() && !full_pending(who) && !orig_due_for(who) &&
           game_layers(who) && story_body::own(who, story_body::inspect(game));
}
// What they wear with the game's outfit: their look machine's own rule, the set laid over it.
std::vector<Item> gt_compose(uint32_t who, const std::vector<Item>& game)
{
    if (who == PERSCHAR_JASON && ol_on() && g_ol.who == who && !g_ol.items.empty())
        return ol_want(game);
    if (who == PERSCHAR_LUCIA && g_cfg.enabled && g_stage == Stage::Ready && !g_src_items.empty())
        return want_from(game);
    auto selected = wd_on_main(game, who, false);
    if (gt_keep_native_jason(who, game, selected)) return selected;
    return retain_layers(who, std::move(selected), game);
}
// The deferred repair needs two stable reads, so letting a hollow outfit through first
// exposes it for at least 0.65 + 0.55 seconds. Rebuild only a positively identified
// stripped story outfit, before the game renders it. No native calls or visibility writes.
std::vector<Item> gt_want(uint32_t who, const std::vector<Item>& game)
{
    if (story_body::inspect(game).mixed(who)) return {};
    if (!story_body::stripped(who, game)) return gt_compose(who, game);
    if (g_bs_on || g_pe.on || g_story_editor_hide || g_story_manual || g_cc_who != who ||
        !real_player_ptr() || gt_who_of(real_player_ptr()) != who) return {};
    auto clean = story_restore(who, game, {});
    if (clean.empty() || clean.size() > GT_MAX) return {};
    auto want = gt_compose(who, clean);
    if (want.size() <= GT_MAX && story_ok(who, want)) return want;
    return clean;
}
std::string gt_diff(const std::vector<Item>& from, const std::vector<Item>& to)
{
    std::string s;
    int n = 0;
    for (const auto& i : from)
        if (!contains(to, i.h) && n++ < 10) {
            char b[16];
            snprintf(b, sizeof b, " -%08x", i.h);
            s += b;
        }
    for (const auto& i : to)
        if (!contains(from, i.h) && n++ < 20) {
            char b[16];
            snprintf(b, sizeof b, " +%08x", i.h);
            s += b;
        }
    return s;
}
void gt_say(const char* fmt, ...)  // the gate's own lines: at most 400 a run, then one in 50
{
    if (++g_gt_said > 400 && g_gt_said % 50 != 0)
        return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    logf("dress gate: %s", buf);
}
int gt_out_find(const std::vector<Item>& want)
{
    for (size_t i = 0; i < g_gt_outs.size(); ++i)
        if (g_gt_outs[i].want == want)  // a different variant or order can change the resolved body
            return static_cast<int>(i);
    return -1;
}
int gt_out_of_look(const uint8_t* look12)
{
    for (size_t i = 0; i < g_gt_outs.size(); ++i)
        if (!memcmp(g_gt_outs[i].look, look12, 12))
            return static_cast<int>(i);
    return -1;
}
void gt_out_drop(size_t i)  // given back (on one of the game's threads only)
{
    gt_release_raw(g_gt_outs[i].state);
    g_gt_outs.erase(g_gt_outs.begin() + static_cast<long>(i));
    auto fix = [&](int& x) {
        if (x == static_cast<int>(i))
            x = -1;
        else if (x > static_cast<int>(i))
            --x;
    };
    fix(g_gt_cur);
    for (auto& pair : g_companion_actors) fix(pair.second.index);
    fix(g_story_ready.index);
    fix(g_gt_pend);
    for (auto& c : g_gt_copies)
        fix(c.cur), fix(c.pend);
    for (auto& c : g_gt_people)
        fix(c.cur), fix(c.pend);
}
// Put together and asked for: its index, or -1 (why in *why). At most 6 are kept: the least used goes first, never the
// one on now or the one waiting.
int gt_out_make(const std::vector<Item>& want, std::string* why, uint32_t* refused = nullptr)
{
    while (g_gt_outs.size() >= 6) {
        int lru = -1;
        for (size_t i = 0; i < g_gt_outs.size(); ++i)
            if (!gt_out_busy(static_cast<int>(i)) && (lru < 0 || g_gt_outs[i].used < g_gt_outs[static_cast<size_t>(lru)].used))
                lru = static_cast<int>(i);
        if (lru < 0)
            break;
        gt_out_drop(static_cast<size_t>(lru));
    }
    GtOut o;
    uint32_t bad = 0;
    const int made = gt_make_raw(want.data(), static_cast<uint32_t>(want.size()), o.look, &o.state, &bad);
    if (made != 1) {
        if (made < 0 && bad < want.size() && refused)
            *refused = want[bad].h;
        else if (made < 0 && bad < want.size())
            wd_extra_refused(want[bad].h);  // a person's own piece of a wardrobe set: left out of the sets for a while, the rest goes on
        if (why) {
            char b[96];
            if (made < 0)
                snprintf(b, sizeof b, "a piece the game refuses now (%08x)", bad < want.size() ? want[bad].h : 0u);
            else
                snprintf(b, sizeof b, "it could not be put together");
            *why = b;
        }
        return -1;
    }
    o.want = want;
    o.used = g_now;
    g_gt_outs.push_back(std::move(o));
    return static_cast<int>(g_gt_outs.size()) - 1;
}
// Called only on a safe game tick with a healthy, equipped native outfit.
void gt_prime_body(uint32_t who, const std::vector<Item>& equipped)
{
    const auto actor = real_player_ptr();
    if (!g_gt_on || !actor || who != g_who_played || gt_who_of(actor) != who ||
        *gt_why_not(who) || g_gt_pend >= 0 || equipped.size() > GT_MAX ||
        !story_body::own(who, story_body::inspect(equipped))) return;
    int i = gt_out_find(equipped);
    if (i < 0) i = gt_out_make(equipped, nullptr);
    if (i < 0) return;
    auto& o = g_gt_outs[static_cast<size_t>(i)];
    o.who = who;
    o.used = g_now;
    g_story_ready = {i, actor, who, g_load_over_gen, g_wd_gen};
}
int gt_body_hold(uint32_t who, int hit, uint64_t token)
{
    const auto& b = g_story_ready;
    if (b.index < 0 || b.index == hit || b.who != who || b.actor != real_player_ptr() ||
        b.load != g_load_over_gen || b.set != g_wd_gen) return -1;
    const auto& o = g_gt_outs[static_cast<size_t>(b.index)];
    uint64_t rec = 0;
    return o.who == who && story_body::own(who, story_body::inspect(o.want)) &&
           gt_fits_raw(o.look, token, &rec) == 1 ? b.index : -1;
}
// The game's own outfit went on the played one and the gate could not put ours in its place: the look machines look in
// `in` seconds, not at their next round (a second, or the many seconds between tries for a head)
void gt_kick_looks(double in)
{
    const uint32_t who = g_who_played;
    if (who == PERSCHAR_LUCIA && g_cfg.enabled && g_stage == Stage::Ready) {
        g_next = std::min(g_next, g_now + in);
        g_keep_next = std::min(g_keep_next, g_now + in);  // and whether the person's model is still in memory (keep_src)
    }
    if (who == PERSCHAR_JASON && g_ol.who == who && g_ol.st == OlState::On)
        g_ol.next = std::min(g_ol.next, g_now + in);
}
// An outfit the mod had to repair says nothing about the next unassisted clothes change.
// Only track an explicit reset. Observations belong to a single character, actor and load.
struct OriginalCheck {
    enum State { Off, Reset, Waiting, Bad, Checking, Matched };
    State state = Off;
    uintptr_t actor = 0;
    uint32_t load = 0, set = 0, dresses = 0;
    double at = 0;
    int matches = 0;
    std::vector<Item> requested;
    void begin() { *this = {}; state = Reset; }
    bool same(uintptr_t p, uint32_t gen, uint32_t wardrobe) const {
        return actor && actor == p && load == gen && set == wardrobe;
    }
    void bind(uintptr_t p, uint32_t gen, uint32_t wardrobe) {
        actor = p; load = gen; set = wardrobe; state = Waiting;
    }
    void reject() {
        if (state != Off && state != Reset) state = Bad;
        matches = 0; requested.clear();
    }
    void incoming(uint32_t who, const std::vector<Item>& items, uint32_t seq, double now) {
        if (state == Off || state == Reset) return;
        reject();
        if (!story_body::own(who, story_body::inspect(items))) return;
        requested = items; dresses = seq; at = now + 1.0; state = Checking;
    }
    void readback(uint32_t seq, double now, bool identical) {
        if (state != Checking && state != Matched) return;
        if (seq != dresses) { reject(); return; }
        if (now < at) return;
        if (!identical) { reject(); return; }
        at = now + 0.75;
        if (++matches >= 2) state = Matched;
    }
};
OriginalCheck g_original_check[2];
OriginalCheck& original_check(uint32_t who) { return g_original_check[who == PERSCHAR_JASON ? 1 : 0]; }
void gt_hand(GtRegs* r, const uint8_t* look12)  // the game's dress call gets this outfit in place of its own
{
    if (r->rcx == real_player_ptr()) original_check(g_who_played).reject();
    uint8_t* slot = g_gt_slots[g_gt_slot++ % 8];
    memcpy(slot, look12, 12);
    memset(slot + 12, 0, 4);
    r->rdx = reinterpret_cast<uint64_t>(slot);
}
// Keep the verified activity outfit available to later game requests.
bool gt_preview_piece(const Item& i);
// Only repair a copy when it repeats the exact broken appearance of that
// character's own stored outfit. Never infer damage from a piece count,
// shared accessories, a haircut, or the last item in a slot.
struct CopyAppearance {
    std::vector<Item> bad, wardrobe, visible;
    bool from_switch=false, body_meshes=false;
    uint64_t model=0;
    std::vector<Item> selected;
    bool same_source(uint64_t m,const std::vector<Item>& source,bool body) const {
        return m && m==model && !source.empty() && selected==source && body_meshes==body;
    }
    static bool legal(const std::vector<Item>& row) {
        if (row.empty() || row.size()>GT_MAX) return false;
        for (const auto& i:row) if (!i.h || in(zt::CHILD_ITEMS,i.h)) return false;
        return true;
    }
    static bool damaged(uint32_t who,const std::vector<Item>& app) {
        if ((who!=PERSCHAR_JASON && who!=PERSCHAR_LUCIA) || !legal(app)) return false;
        const auto s=story_body::inspect(app);
        const auto other=who==PERSCHAR_JASON ? PERSCHAR_LUCIA : PERSCHAR_JASON;
        // A complete opposite story body, or a stored appearance with
        // story markers from both people and no body geometry at all.
        return story_body::own(other,s) ||
               (!s.f.h && !s.h.h && !s.u.h && !s.l.h && s.has_lucia && s.has_jason);
    }
    bool prepare(uint32_t who,const std::vector<Item>& app,const std::vector<Item>& clothes) {
        *this={};
        if (!damaged(who,app) || !legal(clothes) || app.size()+clothes.size()>GT_MAX) return false;
        for (const auto& i:clothes) {
            if (story_body::essential(story_body::place(i.h)) ||
                story_body::identity_piece(story_body::jason,i.h) || story_body::identity_piece(story_body::lucia,i.h) ||
                contains(app,i.h) || (!gt_preview_piece(i) && wd_kind_of(i.h)!=39)) return false;
        }
        bad=app; wardrobe=clothes;
        return true;
    }
    // When a mission changes the outfit, the portrait may wrap the stored
    // body in pieces from the active outfit. Verify the entire stored body
    // in order and every external item and variant against that same actor.
    bool live_layers(const std::vector<Item>& row, std::vector<Item>& layers) const {
        if (bad.empty() || !legal(visible) || !legal(row) || row.size()<=bad.size()) return false;
        auto body=std::search(row.begin(),row.end(),bad.begin(),bad.end());
        if (body==row.end()) return false;
        auto pos=visible.begin();
        bool garment=false;
        for (auto it=row.begin();it!=row.end();) {
            if (it==body) {it+=bad.size(); continue;}
            if (story_body::essential(story_body::place(it->h)) || contains(bad,it->h)) return false;
            auto hit=std::find(pos,visible.end(),*it);
            // Some portraits prepend the outfit's clothing underlayer when
            // the worn list omits it. Never accept anatomy or a new variant.
            const bool underlayer=it==row.begin() && body==it+1 && it->v==story_body::base && wd_kind_of(it->h)==13 && !contains(visible,it->h);
            if (hit==visible.end() && !underlayer) return false;
            if (contains(wardrobe,it->h) && std::find(wardrobe.begin(),wardrobe.end(),*it)==wardrobe.end()) return false;
            garment=garment || gt_preview_piece(*it) || wd_kind_of(it->h)==39;
            if (!underlayer) pos=hit+1;
            layers.push_back(*it++);
        }
        return garment;
    }
    bool matches(const std::vector<Item>& row) const { return !garments(row).empty(); }
    std::vector<Item> garments(const std::vector<Item>& row) const {
        if (bad.empty() || wardrobe.empty() || !legal(row) || row.size()<=bad.size()) return {};
        std::vector<Item> live;
        if (live_layers(row,live)) return live;
        if (!std::equal(bad.begin(),bad.end(),row.begin())) return {};
        auto next=wardrobe.begin();
        bool garment=false;
        for (auto it=row.begin()+bad.size(); it!=row.end(); ++it) {
            const auto found=std::find(next,wardrobe.end(),*it);
            if (found!=wardrobe.end()) { next=found+1; garment=true; continue; }
            if (contains(wardrobe,it->h) || story_body::essential(story_body::place(it->h)) ||
                std::find(visible.begin(),visible.end(),*it)==visible.end()) return {};
        }
        if (!garment) return {};
        return {row.begin()+bad.size(),row.end()};
    }
    static bool keeps(const std::vector<Item>& now, const std::vector<Item>& layers) {
        if (layers.empty() || now.size()<layers.size()) return false;
        return std::all_of(layers.begin(),layers.end(),[&](const auto& i) {
            return std::find(now.begin(),now.end(),i)!=now.end();
        });
    }
    std::vector<Item> restore(const std::vector<Item>& source,const std::vector<Item>& row) const {
        const auto requested=garments(row);
        if (!legal(source) || requested.empty()) return {};
        const auto included=[&](const Item& i) { return std::find(requested.begin(),requested.end(),i)!=requested.end(); };
        const bool extra=source==visible && requested.front()==row.front() && wd_kind_of(row.front().h)==13 &&
                         !contains(source,row.front().h) && row.size()>bad.size() && std::equal(bad.begin(),bad.end(),row.begin()+1);
        if (source==visible && std::all_of(requested.begin()+(extra?1:0),requested.end(),[&](const Item& i) {
                return std::find(source.begin(),source.end(),i)!=source.end();
            })) {
            // The portrait can intentionally omit glasses or a cap.
            std::vector<Item> same;
            if (extra) same.push_back(row.front());
            for (const auto& i:source) {
                const int kind=wd_kind_of(i.h);
                if (!included(i) && (kind==17 || kind==20 || contains(wardrobe,i.h))) continue;
                same.push_back(i);
            }
            return legal(same) ? same : std::vector<Item>{};
        }
        const auto first=requested.begin();
        const auto layer=[](const Item& i) { return gt_preview_piece(i) || wd_kind_of(i.h)==39; };
        if (std::all_of(first,requested.end(),[&](const auto& i) {return std::find(source.begin(),source.end(),i)!=source.end();}) &&
            std::none_of(source.begin(),source.end(),[&](const auto& i) {return layer(i) && std::find(first,requested.end(),i)==requested.end();}))
            return source; // preserve the exact, verified equipped order
        std::vector<Item> out;
        for (const auto& i:source)
            if (!layer(i) && std::find(first,requested.end(),i)==requested.end()) out.push_back(i);
        out.insert(out.end(),first,requested.end());
        if (!legal(out)) return {};
        return out;
    }
};
// Only prepare known-good inputs on the script tick. A failed speculative
// request must never mark a wardrobe item unavailable to the user.
void prime_portrait(const std::vector<Item>& row) {
    if (!CopyAppearance::legal(row)) return;
    int i=gt_out_find(row);
    uint32_t ignored=0;
    if (i<0 && g_gt_outs.size()<6) i=gt_out_make(row,nullptr,&ignored);
    if (i>=0) g_gt_outs[static_cast<size_t>(i)].used=g_now;
}
struct CopyRecovery {
    uintptr_t actor=0;
    uint32_t player=0,load=0,revision=0,dresses=0,epoch=0;
    CopyAppearance jason, lucia;
    CopyAppearance& slot(uint32_t who) { return who==PERSCHAR_JASON?jason:lucia; }
    bool current() const {
        return actor && actor==real_player_ptr() && player==g_who_played && player==g_cc_who &&
               gt_who_of(actor)==player && load==g_load_over_gen && revision==g_wd_gen &&
               dresses==g_story_dresses.load() && epoch==g_outfit_epoch.load();
    }
    bool allowed() const {
        return current() && g_gt_on && !g_gt_test && !g_subj.on && !g_bs_on && !g_pe.on &&
            !g_cc.open && !g_load_screen && !g_story_manual && !g_story_editor_hide &&
            !story_saving() && !shower_active(player) && !un_manual_on() && g_gt_pend<0;
    }
} g_copy_recovery;
std::vector<Item> gt_recover_display(uint32_t who,const std::vector<Item>& game) {
    if (who!=g_who_played || !g_copy_recovery.allowed()) return {};
    const auto& entry=g_copy_recovery.slot(who);
    if (entry.visible.empty() || !entry.matches(game) || !story_ok(who,entry.visible)) return {};
    auto want=entry.restore(entry.visible,game);
    if (want.empty() || !story_ok(who,want)) return {};
    gt_say("copy repair: %08x stored body matched, using verified player identity with %zu game pieces",who,game.size()-entry.bad.size());
    return want;
}
struct ActivityPlan {
    uintptr_t actor = 0;
    uint32_t who = 0, load = 0, slot = 0, set = 0, seq = 0;
    double deadline = 0;
    std::vector<Item> outfit;
    bool done = false, ready = false;
};
ActivityPlan g_activity;
// The native wardrobe sends a complete outfit. It can omit a layer, reuse
// an item from the saved baseline, or change only its variant. None of those
// are additions to the player's outfit. Never borrow or mutate the street
// history while composing a preview, including a missed dress on the tick.
bool gt_preview_piece(const Item& i)
{
    if (story_body::essential(story_body::place(i.h))) return false;
    if (i.h == 0x41bc0fed || i.h == 0x7998a2d4) return true;
    const int kind = wd_kind_of(i.h);
    if (kind >= 0) return kind <= 30;
    if (story_body::identity_piece(story_body::jason,i.h) ||
        story_body::identity_piece(story_body::lucia,i.h)) return false;
    return ol_clothing(i.h);
}
bool gt_copy_activity(uint32_t who)
{
    const auto& a = g_activity;
    return a.ready && shower_active(who) && !g_subj.on && !g_bs_on && !g_pe.on && !g_gt_test &&
        ShowerOutfit::same_request(who,real_player_ptr(),g_load_over_gen,g_wd_gen,
                                    a.who,a.actor,a.load,a.set) && story_ok(who,a.outfit);
}
std::vector<Item> gt_copy_want(uint32_t who, const std::vector<Item>& game)
{
    if (game.empty() || game.size() > GT_MAX) return {};
    // Some NPCs share a story accessory. Keep the exact-source check in
    // story_ok, rejecting foreign anatomy even under a later valid body.
    for (const auto& i : game)
        if (story_body::essential(story_body::place(i.h)) &&
            (who == PERSCHAR_JASON ? story_body::identity_piece(story_body::lucia,i.h)
                                  : story_body::identity_piece(story_body::jason,i.h))) return {};
    const bool held = shower_active(who);
    if (held ? !gt_copy_activity(who) : !gt_active(who)) return {};
    auto selected = held ? g_activity.outfit : gt_want(who,game);
    if (selected.empty() || !story_ok(who,selected)) return {};
    // An opposite-body look still needs its compatible set.
    if (wd_main_sex(who) != (who == PERSCHAR_JASON ? 2 : 1)) return selected;
    // A partial body repair without any clothes is not a preview.
    if (story_body::stripped(who,game) && !std::any_of(game.begin(),game.end(),gt_preview_piece))
        return selected;
    auto result = !held && gt_keep_native_jason(who, game, selected)
        ? std::move(selected) : ShowerOutfit::combine(selected,game,gt_preview_piece);
    if (result.empty() || result.size() > GT_MAX || !story_ok(who,result)) return {};
    for (const auto& i : result) if (!i.h || in(zt::CHILD_ITEMS,i.h)) return {};
    return result;
}
bool activity_answer(GtRegs* r, uint32_t who, uint64_t token, bool copy, const std::vector<Item>& incoming)
{
    const auto& a = g_activity;
    if (!a.ready || !ShowerOutfit::same_request(who,real_player_ptr(),g_load_over_gen,g_wd_gen,
        a.who,a.actor,a.load,a.set) || !shower_active(who) || *gt_why_not(who,true) ||
        g_subj.on || g_bs_on || g_pe.on || g_gt_test || !story_ok(who,a.outfit)) return false;
    // Never give a shop preview or the next street outfit a bed outfit.
    // A native re-dress with the story head is the one that needs our identity.
    const auto from = story_body::inspect(incoming);
    const auto to = story_body::inspect(a.outfit);
    if (from.mixed(who) || !from.h.h || from.h == to.h) return false;
    if (from.h.h != (who==PERSCHAR_JASON ? 0x1ffa54dcu : 0x144e6ee3u)) return false;
    if ((activity_layers(incoming) & ~activity_layers(a.outfit)) != 0) return false;
    // The sleep slot can stay active while browsing. The cached bed clothes
    // are only valid on a copy requesting those exact pieces and variants.
    if (copy && ShowerOutfit::combine(a.outfit,incoming,gt_preview_piece) != a.outfit) return false;
    const int match = gt_out_find(a.outfit);
    if (match < 0) return false;
    auto& out = g_gt_outs[static_cast<size_t>(match)];
    uint64_t actual = 0;
    if (gt_fits_raw(out.look,token,&actual) != 1) return false;
    gt_hand(r,out.look);
    out.used = g_now;
    if (copy) {
        if (auto* c = gt_copy_of(r->rcx,true)) { c->cur=match; ++c->done; }
    } else g_gt_cur = match;
    ++g_gt_done;
    gt_say("activity %08x %s preserved head %08x instead of %08x", a.slot,copy?"copy":"player",to.h.h,from.h.h);
    return true;
}
// game_layers() is also false for deliberate edits, copies and transitions.
// Only compensate for an unavailable gate on a settled, already worn full
// look. The ini switch and the normal gate (including an edited close) win.
extern story_body::WornLook g_played_look;
bool keep_whole_layers(uint32_t who, const std::vector<Item>& look, const std::vector<Item>& game)
{
    if (look.size() >= game.size() || game.size() > GT_MAX ||
        who != g_who_played || who != g_cc_who || *gt_why_not(who) ||
        !g_cfg.custom_looks || !g_cfg.look_clothes ||
        g_pe.on || g_bs_on || g_gt_test || g_game_cut || g_load_now || g_story_manual ||
        g_story_editor_hide || orig_due_for(who) || g_gt_pend >= 0 || g_wheel_picked ||
        g_lc.on || g_sup.on || body_preset::saved.body || g_cc_marks || !g_wear.empty() ||
        !gt_main_set(who).empty() || g_wd_keep.st == 1 || g_wd_exact.who || wardrobe_edited(who))
        return false;

    const auto actor = real_player_ptr();
    const bool jason = who == PERSCHAR_JASON;
    if (!actor || !story_model(who,actor) || !full_pick(who,jason ? g_ol.model : g_cfg.src_model))
        return false;
    if (jason) {
        if (!ol_on() || g_ol.who != who || g_ol_real_model != g_ol.model || g_ol_kick ||
            g_ol_kick_real || g_ol_kick_force || g_ol_back_real || g_ol_backing_real ||
            g_ol.played.actor != actor || g_ol.played.load != g_load_over_gen ||
            g_ol.played.source != g_ol.items) return false;
    } else if (!g_cfg.enabled || g_src_active != g_cfg.src_model || g_head_active != g_cfg.head_model ||
               g_src_force || g_bc_want.load() != -1 || coll_valid(g_pending) || g_own_back_real ||
               g_played_look.actor != actor || g_played_look.load != g_load_over_gen) return false;

    const auto& source = jason ? g_ol.items : g_src_items;
    if (!body_preset::complete(game) || !body_preset::complete(look) ||
        !story_body::selected(story_body::inspect(game),game,source,look_selected_meshes(who),who)) return false;

    // Check the full difference before keeping anything. A new item, changed
    // variant, duplicate hash or filtered piece is not a simple omission.
    std::unordered_set<uint32_t> seen;
    for (auto item : game)
        if (!seen.insert(item.h).second) return false;
    auto extra = game;
    for (auto item : look) {
        const auto it = std::find(extra.begin(),extra.end(),item);
        if (it == extra.end()) return false;
        extra.erase(it);
    }
    for (auto item : extra) {
        const auto* piece = wd_find(item.h);
        if (!piece || (piece->cat != 38 && (!wd_cloth(piece->cat) || piece->cat == 30 ||
                                           wheel::gear(piece->cat,item.h))) ||
            contains(source,item.h) || g_cfg.remove.count(item.h) || g_cfg.skip.count(item.h) ||
            g_cfg.look_drop.count(item.h) || g_cfg.look_drop.count(wd_slot(item.h)))
            return false;
    }
    return true;
}
std::vector<Item> companion_clothes(const std::vector<Item>& row) {
    std::vector<Item> clothes;
    for (const auto& i:row) if (gt_preview_piece(i)) clothes.push_back(i);
    std::sort(clothes.begin(),clothes.end(),[](Item a,Item b){return a.h==b.h?a.v<b.v:a.h<b.h;});
    return clothes;
}
// A temporary body may stand in for a damaged outfit. A healthy
// request must never wait behind an unrelated set of clothes.
bool gt_same_clothes(const std::vector<Item>& a,const std::vector<Item>& b)
{
    return !g_wd_kind_slots.empty() && companion_clothes(a)==companion_clothes(b);
}
// Keep the selected face/body. Every garment and variant, including an
// omitted layer, comes from the request, even if the cut has not started.
std::vector<Item> retain_layers(uint32_t who, std::vector<Item> look, const std::vector<Item>& game,
                                const std::vector<Item>* pending)
{
    // Leave a verified body-only outfit intact if this unchanged look
    // omits layers on its next rebuild. No effect on normal whole picks.
    const auto& preset = body_preset::active;
    const auto& receipt = preset.receipt;
    if (!pending && preset.id.body && who == g_cc_who && who == g_who_played && !g_pe.on && !g_bs_on &&
        !full_pending(who) && receipt.wardrobe == g_wd_gen && receipt.load == g_load_over_gen &&
        receipt.marks == g_cc_marks && receipt.copy == g_subj.on && receipt.owner &&
        receipt.owner == real_player_ptr() && preset.retains(who,look,game)) return game;
    if (!g_gt_on && !pending && !preset.id.body && keep_whole_layers(who,look,game)) return game;
    if (!game_layers(who) || game.empty() || wd_main_sex(who)!=(who==PERSCHAR_JASON?2:1) ||
        story_body::stripped(who,game)) return look;
    if (g_wd_kind_slots.empty()) return pending ? std::vector<Item>{} : game;
    auto merged=ShowerOutfit::combine(look,game,gt_preview_piece);
    // Hold builds the request before Apply. The selected body is not active
    // yet, so story_ok would discard it and reapply the old outfit as success.
    // Check the exact source here only. Apply still validates the actual collection.
    if (pending) {
        if (who != PERSCHAR_JASON || merged.size() > GT_MAX ||
            !story_body::selected(story_body::inspect(merged), merged, *pending, look_selected_meshes(who), who))
            return {};
        return merged;
    }
    if (merged.size()<=GT_MAX && story_ok(who,merged)) return merged;
    return story_ok(who,game) ? game : look;
}
// Sample the played actor on the script thread. A callback must never call a native.
bool wheel_allowed(uint32_t who)
{
    return who && who==g_who_played && who==g_cc_who && !g_game_cut && !g_load_now &&
        !g_bs_on && !g_pe.on && !g_gt_test && !g_story_manual && !orig_due_for(who) &&
        !*gt_why_not(who) && !full_pending(who) && !g_own_back_real && !g_ol_back_real &&
        !g_ol_backing_real && !g_story_editor_hide;
}
// Until the next equipped read, trust the last wheel collection only if its
// entire body and clothing still match the verified sample.
bool wheel_recent_pick(uint32_t who)
{
    if (!g_wheel_picked || size_t(g_gt_cur)>=g_gt_outs.size()) return false;
    const auto& cur=g_gt_outs[size_t(g_gt_cur)];
    return cur.who==who && !cur.want.empty() && cur.want!=g_wheel.worn &&
           wheel::select(cur.want,true)==g_wheel_picks &&
           wheel::compose(g_wheel.worn,cur.want)==cur.want;
}
void wheel_sample()
{
    const auto who=g_who_played;
    if (!wheel_current(who) || g_game_cut || g_load_now || shower_active(who)) {
        g_wheel={};
        g_wheel_picked=false;
    }
    static double next=0;
    if (g_now<next || g_gt_pend>=0 || !wheel_allowed(who)) return;
    next=g_now+0.35;
    const auto actor=real_player_ptr();
    if (!actor || gt_who_of(actor)!=who || !who_fresh()) return;
    const auto me=real_player_ped();
    if (!me.valid() || !exists(me) || bs_is_body(me)) return;
    auto cur=capture(me);
    if (cur.empty() || cur.size()>GT_MAX) return;
    wd_refresh_equipped(cur);
    if (!story_ok(who,cur) ||
        story_body::own(who,story_body::inspect(cur))) return;
    if (cur==g_wheel.worn) return;
    int i=gt_out_find(cur);
    if (i<0) {uint32_t refused=0; i=gt_out_make(cur,nullptr,&refused);}
    if (i<0) return;
    const auto body=story_body::inspect(cur);
    gt_say("wheel: %08x verified head=%08x upper=%08x lower=%08x pieces=%zu changes:%s",
           who,body.h.h,body.u.h,body.l.h,cur.size(),gt_diff(g_wheel.worn,cur).c_str());
    g_gt_outs[size_t(i)].who=who;
    g_wheel={who,g_load_over_gen,g_wd_gen,g_outfit_epoch.load(),actor,std::move(cur)};
}
bool wheel_answer(GtRegs* r, uint32_t who, const std::vector<Item>& game, uint64_t token, const MissedDress* missed=nullptr)
{
    if (!wheel_allowed(who) || !wheel_current(who) || (r && r->rcx!=g_wheel.actor) ||
        contains(game,0x7998a2d4) || !story_ok(who,g_wheel.worn)) return false;
    const auto body=story_body::inspect(game);
    const bool mixed=body.mixed(who);
    if (!mixed && !story_body::own(who,body) && !story_body::stripped(who,game)) return false;
    auto want=wheel::compose(g_wheel.worn,game,mixed);
    if (want.empty() || want.size()>GT_MAX || !story_ok(who,want)) return false;
    // A second wheel action can undo the first before the next equipped read.
    // Leave an unchanged stock outfit alone unless a pick really intervened.
    const auto sampled=wheel::select(g_wheel.worn,true);
    if (wheel::select(game,true)==sampled) {
        const bool undoing=g_wheel_picks!=sampled && wheel_recent_pick(who);
        const bool cancelling=g_story_pending.wheel &&
            g_story_pending.current(g_wheel.actor,who,g_load_over_gen,g_wd_gen,
                                    g_story_dresses.load()-1,g_load_had_screen) &&
            ((g_gt_pend>=0 && wheel::select(g_gt_outs[size_t(g_gt_pend)].want,true)!=sampled) ||
             (missed && g_story_pending.interrupted_pick));
        // Composition moves gear to the end. Restore the exact pinned order
        // on undo so the ready outfit isn't treated as a new streaming request.
        if (undoing || cancelling) want=g_wheel.worn;
        else if (!mixed || story_ok(who,game)) return false;
    }
    int hit=gt_out_find(want);
    if (hit<0) {uint32_t refused=0; hit=gt_out_make(want,nullptr,&refused);}
    uint64_t rec=0;
    const int fit=hit<0 ? 0 : gt_fits_raw(g_gt_outs[size_t(hit)].look,token,&rec);
    // Keep the complete, verified outfit on screen while new pieces stream.
    if (missed) {
        if ((fit!=1 && fit!=-1) || !missed->current(real_player_ptr(),who,g_gt_seen_seq.load(),
                                           g_story_dresses.load(),g_outfit_epoch.load())) return false;
        g_gt_cur=-1;
        ++g_gt_me_put;
    } else {
        int ready=fit==1 ? hit : gt_out_find(g_wheel.worn);
        if (fit!=1 && wheel_recent_pick(who) &&
            gt_fits_raw(g_gt_outs[size_t(g_gt_cur)].look,token,&rec)==1) ready=g_gt_cur;
        if (ready<0 || gt_fits_raw(g_gt_outs[size_t(ready)].look,token,&rec)!=1) return false;
        auto& o=g_gt_outs[size_t(ready)];
        gt_hand(r,o.look);
        o.who=who; o.used=g_now;
        g_gt_cur=ready; g_gt_pend=-1;
        ++g_gt_done;
    }
    if (fit==-1 || missed) {
        gt_queue_story(hit,g_wheel.actor,who);
        g_story_pending.wheel=true;
        if (missed) g_story_pending.dresses=missed->event;
        g_gt_outs[size_t(hit)].who=who;
    } else if (fit==1) {
        wheel_applied(want);
    }
    g_gt_seen_seq.fetch_add(1);
    gt_say("wheel: %08x %s equipped look, incoming head=%08x mixed=%d fit=%d changes:%s",
           who,missed?"queued":"kept",body.h.h,mixed,fit,gt_diff(g_wheel.worn,want).c_str());
    return true;
}
// One request of the game's to dress the played character (the mod's tick not running: its lock is held).
void gt_body(GtRegs* r, const uint8_t* look, uintptr_t caller, uint64_t token)
{
    const uint32_t who = g_who_played;
    if (gt_who_of(r->rcx) != who)
        return;  // the ped is not (yet) the one the mod knows as played: a switch of character under way
    if (g_gt_cur>=0 && g_gt_pend<0 && gt_out_of_look(look)==g_gt_cur &&
        g_gt_outs[static_cast<size_t>(g_gt_cur)].who==who) {
        // The game echoed the exact collection it received.
        g_gt_seen_seq.fetch_add(1);
        return;
    }
    Item raw[GT_MAX];
    uint32_t n = 0;
    if (!gt_read_raw(reinterpret_cast<const uint8_t*>(r->rdx), raw, &n) || n == 0) {  // the game's own outfit, where it keeps it
        ++g_gt_failed;
        gt_say("the game's outfit %08x:%08x (asked from game+%llx) could not be read - left as it is", *reinterpret_cast<const uint32_t*>(look),
               *reinterpret_cast<const uint32_t*>(look + 4), static_cast<unsigned long long>(caller));
        return;
    }
    std::vector<Item> game(raw, raw + n);
    auto& check = original_check(who);
    const bool checking = check.same(r->rcx, g_load_over_gen, g_wd_gen) && !g_gt_test &&
                          !*gt_why_not(who) && !contains(game, 0x7998a2d4) && !g_subj.on && !g_bs_on;
    if (checking) check.incoming(who, game, g_story_dresses.load(), g_now);
    if (!checking && wheel_answer(r,who,game,token)) return;
    g_wheel_picked=false;
    if (story_body::inspect(game).mixed(who)) {
        // #22. A reset can look fine until the game's next request still contains the
        // other protagonist. Keep the verified native body only on the same settled actor.
        g_gt_pend = -1;
        if (checking && check.state == OriginalCheck::Bad) {
            if (const int held = gt_body_hold(who, -1, token); held >= 0) {
                gt_hand(r, g_gt_outs[static_cast<size_t>(held)].look);
                g_gt_cur = held;
                ++g_gt_done;
                g_gt_seen_seq.fetch_add(1);
                gt_say("original check: foreign pieces returned for %08x, kept the restored outfit. Choose a different game outfit before removal.", who);
                return;
            }
        }
        ++g_gt_left;
        g_gt_seen_seq.fetch_add(1);
        return;  // wait for the incoming player's own outfit before using any preview
    }
    // Jason's first shower dress preceded the slot by 69 ms. A second
    // callback 30 ms later echoed the old outfit. Neither may seed street
    // history or restore the saved outfit during this short hand-off.
    if (!g_gt_test && !shower_active(who) && !g_cc.open && !g_subj.on &&
        !g_bs_on && !g_pe.on && story_ok(who,game)) {
        const auto it = g_gt_game.find(who);
        if (it != g_gt_game.end() &&
            ShowerOutfit::entry(activity_layers(it->second.pieces),activity_layers(game)))
            g_shower.anticipate(who,r->rcx,g_load_over_gen,g_now);
    }
    // The game's shower accessory can arrive one frame before the outfit slot changes.
    if (contains(game, 0x7998a2d4))
        g_shower.observe(who, r->rcx, g_load_over_gen, g_now, ShowerOutfit::key);
    if (shower_active(who)) {
        g_gt_cur = g_gt_pend = -1;
        g_gt_seen_seq.fetch_add(1);
        if (activity_answer(r,who,token,false,game)) return;
        ++g_gt_left;
        gt_say("game activity outfit on %08x: game request passed through", who);
        return;
    }
    gt_note_game(who, game, !g_gt_test && !(g_gt_test_last.size() == game.size() && wd_same(g_gt_test_last, game)));
    g_gt_seen_seq.fetch_add(1);  // a re-dress missed before this one (gt_miss_note) is the older outfit from here on
    const bool stripped = g_gt_game[who].stripped_on != 0;
    if (stripped)
        gt_say("body repair: incoming %s outfit has no head or body meshes (%u pieces). Checking before display",
               who == PERSCHAR_JASON ? "Jason" : "Lucia", n);
    if (const char* why = gt_why_not(who); *why) {
        ++g_gt_left;
        gt_say("the game dresses %s (%u pieces, asked from game+%llx) - left as it is: %s", who == PERSCHAR_JASON ? "Jason" : "Lucia", n,
               static_cast<unsigned long long>(caller), why);
        return;
    }
    // note 7i: the editor closed a moment ago - the copy's list goes on her as it is (wd_keep_tick puts it on; this
    // re-dress follows our own put-on): the list itself is what she wears, never an older outfit of ours
    // A later game outfit belongs to the shop/story. A stale preview must not mask it for 30 s.
    if (wd_exact_live(who) && (g_now - g_wd_exact.at > 2.0 || !story_ok(who, g_wd_exact.items)))
        g_wd_exact = WdExact{};
    const bool exact = !stripped && !game_layers(who) && wd_exact_live(who);
    auto want = exact ? g_wd_exact.items : gt_want(who, game);
    if (want.empty() || want.size() > GT_MAX || want==game || !story_ok(who, want)) {
        ++g_gt_left;
        gt_say("the game dresses %s (%u pieces, asked from game+%llx) - as the mod would: left as it is", who == PERSCHAR_JASON ? "Jason" : "Lucia", n,
               static_cast<unsigned long long>(caller));
        return;
    }
    const char* name = who == PERSCHAR_JASON ? "Jason" : "Lucia";
    int hit = gt_out_find(want);
    const bool fresh = hit < 0;
    std::string why;
    if (hit < 0)
        hit = gt_out_make(want, &why);
    if (hit < 0) {
        ++g_gt_failed;
        g_gt_cur = -1;
        gt_kick_looks(0.1);
        gt_say("the game dresses %s (%u pieces, asked from game+%llx): our outfit - %s - left as it is", name, n, static_cast<unsigned long long>(caller), why.c_str());
        return;
    }
    GtOut& o = g_gt_outs[static_cast<size_t>(hit)];
    o.used = g_now;
    o.who = who;
    uint64_t rec_token = 0;
    const int fits = gt_fits_raw(o.look, token, &rec_token);
    if (fits == 1) {  // ours is in: handed over in place of the game's
        gt_hand(r, o.look);
        g_gt_cur = hit;
        if (g_gt_pend == hit)
            g_gt_pend = -1, ++g_gt_pend_gen;
        ++g_gt_done;
        gt_say("the game dresses %s in its outfit %08x:%08x (%u pieces, asked from game+%llx) - given ours %08x:%08x instead (%zu pieces%s):%s", name,
               *reinterpret_cast<const uint32_t*>(look), *reinterpret_cast<const uint32_t*>(look + 4), n, static_cast<unsigned long long>(caller),
               *reinterpret_cast<const uint32_t*>(o.look), *reinterpret_cast<const uint32_t*>(o.look + 4), want.size(), fresh ? ", new" : ", kept ready",
               gt_diff(game, want).c_str());
        return;
    }
    if (fits == -2 || fits == 0 || fits == -3) {  // not the loading: the dress routine would not take ours at all
        ++g_gt_failed;
        g_gt_cur = -1;
        gt_kick_looks(0.1);
        gt_say("the game dresses %s: our outfit %s does not pass the dress routine's checks (%s; token %llx, its record's %llx) - left as it is", name,
               gt_hex(o.look, 12).c_str(), fits == 0 ? "no record" : fits == -2 ? "token" : "fault", static_cast<unsigned long long>(token),
               static_cast<unsigned long long>(rec_token));
        return;
    }
    // Give the game its native clothes now, and finish identity only for this request.
    gt_queue_story(hit, r->rcx, who, !stripped && !exact && game_layers(who) && story_ok(who, game));
    if (!stripped && story_ok(who,game)) {
        g_gt_cur=-1;
        ++g_gt_left;
        gt_say("native clothing now for %s (%u pieces), selected body pending, cut=%d",name,n,g_game_cut);
        return;
    }
    if (exact) {  // (note 7i) no outfit of ours from before the close in between: the game's own goes on until the list is in
        g_gt_cur = -1;
        ++g_gt_left;
        gt_say("the game dresses %s in its outfit %08x:%08x (%u pieces, asked from game+%llx) - the copy's list from the close (%zu pieces) is loading: "
               "left as it is, no older outfit of ours meanwhile:%s",
               name, *reinterpret_cast<const uint32_t*>(look), *reinterpret_cast<const uint32_t*>(look + 4), n, static_cast<unsigned long long>(caller), want.size(),
               gt_diff(game, want).c_str());
        return;
    }
    if (stripped) {
        if (const int held = gt_body_hold(who, hit, token); held >= 0) {
            gt_hand(r, g_gt_outs[static_cast<size_t>(held)].look);
            g_gt_cur = held;
            ++g_gt_done;
            gt_say("body repair: kept %s's complete outfit while the new clothes stream", name);
            return;
        }
    }
    if (g_gt_cur >= 0 && g_gt_cur != hit && g_gt_outs[static_cast<size_t>(g_gt_cur)].who == who &&
        (stripped || gt_same_clothes(game,g_gt_outs[static_cast<size_t>(g_gt_cur)].want)) &&
        story_ok(who, g_gt_outs[static_cast<size_t>(g_gt_cur)].want) &&
        gt_fits_raw(g_gt_outs[static_cast<size_t>(g_gt_cur)].look, token, &rec_token) == 1) {
        gt_hand(r, g_gt_outs[static_cast<size_t>(g_gt_cur)].look);
        ++g_gt_done;
        gt_say("the game dresses %s in its outfit %08x:%08x (%u pieces, asked from game+%llx) - kept in the outfit on now while ours (%zu pieces) loads:%s", name,
               *reinterpret_cast<const uint32_t*>(look), *reinterpret_cast<const uint32_t*>(look + 4), n, static_cast<unsigned long long>(caller), want.size(),
               gt_diff(game, want).c_str());
        return;
    }
    g_gt_cur = -1;  // the game's own goes on
    ++g_gt_left;
    gt_say("the game dresses %s in its outfit %08x:%08x (%u pieces, asked from game+%llx) - nothing of ours ready: left as it is, ours (%zu pieces) follows when its files are in",
           name, *reinterpret_cast<const uint32_t*>(look), *reinterpret_cast<const uint32_t*>(look + 4), n, static_cast<unsigned long long>(caller), want.size());
}
void gt_body_safe(GtRegs* r, const uint8_t* look, uintptr_t caller, uint64_t token)
{
    if (g_gt_inside)
        return;  // the game dresses again inside our own work: left as it is
    g_gt_inside = true;
    try {
        gt_body(r, look, caller, token);
    } catch (...) {
        g_gt_faults.fetch_add(1);
    }
    g_gt_inside = false;
}
// true when ped is a person in a used slot of the game's ped pool, found with memory reads only. A copy the game has
// let go of (the pause menu's, a shop's stand-in) is never handed to the game's own routines: on 12-09 the routine that
// gives a handle for a person read a freed copy, faulted inside a lock of the game's and left it held - the game froze.
bool gt_ped_live(uintptr_t ped)
{
    uintptr_t pp = 0;
    RawPool raw{};
    if (!ped || !rd(g_base + RVA_PED_POOL, pp) || pp < 0x10000 || !rd(pp, raw) || raw.storage < 0x10000 || raw.slots < 0x10000 || raw.stride < 0x40 ||
        raw.stride > 0x4000 || !raw.capacity || raw.capacity > 16384 || !raw.mask)
        return false;
    if (ped < raw.storage || ped >= raw.storage + static_cast<uintptr_t>(raw.capacity) * raw.stride || (ped - raw.storage) % raw.stride)
        return false;
    uint32_t st = 0;
    return rd(raw.slots + (ped - raw.storage) / raw.stride * 4, st) && (st & raw.mask) == raw.mask;
}
// One of the mod's own copies (the editor's, one it let go of, the stand-in it edits): never dressed by the gate.
bool bs_is_body_ptr(uintptr_t ped);  // bodyswap.inc
bool gt_copy_skip(uintptr_t ped)
{
    if (bs_is_body_ptr(ped))
        return true;  // the played one's other body (bodyswap.inc): its own person's look, never the gate's
    if (single_spawning || g_editor_peds.count(ped) || g_wself_peds.count(ped) || (g_subj.on && ped == g_subj.ptr) || ped == g_doll_leaving)
        return true;
    if (!gt_ped_live(ped))
        return true;  // not a person in the pool (any more): nothing to dress, nothing to ask the game about
    const vise::NativeHandle d = cc_doll_any();
    if (!d.valid() && g_cc_orphans.empty())
        return false;
    const vise::NativeHandle g = entity_guid(ped);
    if (!g.valid())
        return true;
    if (d.valid() && g.lo == d.lo && g.hi == d.hi)
        return true;
    for (const auto& o : g_cc_orphans)
        if (o.h.valid() && o.h.lo == g.lo && o.h.hi == g.hi)
            return true;
    return false;
}
// A complete wardrobe or cutscene request for a separate body.
void gt_copy_body(GtRegs* r, const uint8_t* look, uintptr_t caller, uint64_t token, uintptr_t ped)
{
    const uint32_t who = g_who_played;
    if (!who || gt_who_of(ped) != who)
        return;
    const char* name = who == PERSCHAR_JASON ? "Jason" : "Lucia";
    if (!gt_ped_live(ped)) {
        static double said = -100.0;
        if (g_now - said > 30.0) {
            said = g_now;
            gt_say("a copy of %s (ped %p) is not a person in the game's ped pool - left as it is", name, reinterpret_cast<void*>(ped));
        }
        return;
    }
    if (gt_copy_skip(ped))
        return;
    // The game can echo our temporary outfit while the selected row streams.
    // It is an acknowledgement, not a new request. Only the exact outfit
    // handed to this copy can preserve its pending row. Any real change wins.
    if (auto* prior = gt_copy_of(ped,false)) {
        if (prior->who == who && prior->load == g_load_over_gen && prior->cur >= 0 &&
            gt_out_of_look(look) == prior->cur) {
            prior->seen = g_now;
            return;
        }
        prior->await_catalog = false;
        prior->repair_row.clear();
        prior->pend = -1;
    }
    Item raw[GT_MAX];
    uint32_t n = 0;
    if (!gt_read_raw(reinterpret_cast<const uint8_t*>(r->rdx), raw, &n) || n == 0) {
        ++g_gt_failed;
        gt_say("a copy of %s (ped %p): the game's outfit (asked from game+%llx) could not be read - left as it is", name, reinterpret_cast<void*>(ped),
               static_cast<unsigned long long>(caller));
        return;
    }
    std::vector<Item> game(raw, raw + n);
    const bool held = shower_active(who);
    if (held && activity_answer(r,who,token,true,game)) return;
    if (const char* why = gt_why_not(who,held); *why) {
        ++g_gt_left;
        gt_say("the game dresses a copy of %s (ped %p, %u pieces, asked from game+%llx) - left as it is: %s", name, reinterpret_cast<void*>(ped), n,
               static_cast<unsigned long long>(caller), why);
        return;
    }
    if (g_wd_kind_slots.empty() && !story_body::stripped(who,game)) {
        // Let the game put the actual outfit on the copy first. Re-read
        // that same actor when the slot map is ready, never a saved outfit.
        if (auto* cp = gt_copy_of(ped,true)) {
            cp->await_catalog = true;
            cp->cur = -1;
            cp->seen = g_now;
        }
        return;
    }
    auto want = gt_copy_want(who,game);
    const bool recovering=want.empty();
    if (recovering) want=gt_recover_display(who,game);
    if (!want.empty()) {
        // Log a bounded sample of exact variants for comparing the wardrobe to a screenshot.
        static unsigned samples = 0;
        if (samples++ < 120) {
            std::string clothes;
            for (const auto& i : want) if (gt_preview_piece(i) && clothes.size()<200) {
                char buf[24];
                snprintf(buf,sizeof buf," %08x:%08x",i.h,i.v);
                clothes += buf;
            }
            gt_say("preview %p head %08x garments:%s",reinterpret_cast<void*>(ped),story_body::inspect(want).h.h,clothes.c_str());
        }
    }
    GtCopy* c = gt_copy_of(ped, true);
    if (!c) {
        ++g_gt_left;
        gt_say("a copy of %s (ped %p): more than 8 copies at once - left as it is", name, reinterpret_cast<void*>(ped));
        return;
    }
    c->seen = g_now;
    if (want.empty() || want.size() > GT_MAX || want == game || !story_ok(who, want)) {
        ++g_gt_left;
        c->cur = gt_out_find(want);
        gt_say("the game dresses a copy of %s (ped %p, %u pieces, asked from game+%llx) - %s",name,reinterpret_cast<void*>(ped),n,
               static_cast<unsigned long long>(caller),want.empty()?"no verified replacement":want==game?"already matches":"replacement failed identity checks");
        return;
    }
    int hit = gt_out_find(want);
    const bool fresh = hit < 0;
    std::string why;
    if (hit < 0)
        hit = gt_out_make(want, &why);  // never touches g_gt_copies: c stays good
    if (hit < 0) {
        ++g_gt_failed;
        c->cur = -1;
        gt_say("the game dresses a copy of %s (ped %p, %u pieces, asked from game+%llx): our outfit - %s - left as it is", name, reinterpret_cast<void*>(ped), n,
               static_cast<unsigned long long>(caller), why.c_str());
        return;
    }
    GtOut& o = g_gt_outs[static_cast<size_t>(hit)];
    o.used = g_now;
    uint64_t rec_token = 0;
    const int fits = gt_fits_raw(o.look, token, &rec_token);
    if (fits == 1) {  // ours is in: handed over in place of the game's
        gt_hand(r, o.look);
        c->cur = hit;
        if (c->pend == hit)
            c->pend = -1;
        ++g_gt_done;
        ++c->done;
        gt_say("the game dresses a copy of %s (ped %p) in its outfit %08x:%08x (%u pieces, asked from game+%llx) - given ours %08x:%08x instead (%zu pieces%s):%s", name,
               reinterpret_cast<void*>(ped), *reinterpret_cast<const uint32_t*>(look), *reinterpret_cast<const uint32_t*>(look + 4), n,
               static_cast<unsigned long long>(caller), *reinterpret_cast<const uint32_t*>(o.look), *reinterpret_cast<const uint32_t*>(o.look + 4), want.size(),
               fresh ? ", new" : ", kept ready", gt_diff(game, want).c_str());
        return;
    }
    if (fits == -2 || fits == 0 || fits == -3) {
        ++g_gt_failed;
        c->cur = -1;
        gt_say("the game dresses a copy of %s (ped %p): our outfit %s does not pass the dress routine's checks (%s; token %llx, its record's %llx) - left as it is", name,
               reinterpret_cast<void*>(ped), gt_hex(o.look, 12).c_str(), fits == 0 ? "no record" : fits == -2 ? "token" : "fault", static_cast<unsigned long long>(token),
               static_cast<unsigned long long>(rec_token));
        return;
    }
    // Only an outfit with the requested clothes can cover a healthy copy while it streams.
    c->pend = hit;
    c->pend_at = g_now;
    if (recovering) c->repair_row=game;
    int hold = story_body::stripped(who, game) ? gt_body_hold(who, hit, token) : -1;
    for (int candidate : {c->cur, g_gt_cur}) {
        if (hold >= 0) break;
        if (candidate < 0 || candidate == hit) continue;
        const auto& prev = g_gt_outs[static_cast<size_t>(candidate)];
        if ((story_body::stripped(who,game) || gt_same_clothes(game,prev.want)) &&
            story_ok(who, prev.want) && gt_fits_raw(prev.look, token, &rec_token) == 1) {
            hold = candidate;
            break;
        }
    }
    if (hold >= 0) {
        const bool own = hold == c->cur;
        gt_hand(r, g_gt_outs[static_cast<size_t>(hold)].look);
        c->cur = hold;
        ++g_gt_done;
        ++c->done;
        gt_say("the game dresses a copy of %s (ped %p) in its outfit %08x:%08x (%u pieces, asked from game+%llx) - kept in %s while ours (%zu pieces) loads:%s", name,
               reinterpret_cast<void*>(ped), *reinterpret_cast<const uint32_t*>(look), *reinterpret_cast<const uint32_t*>(look + 4), n,
               static_cast<unsigned long long>(caller), own ? "the outfit on it now" : "what the played one wears", want.size(), gt_diff(game, want).c_str());
        return;
    }
    c->cur = -1;
    ++g_gt_left;
    gt_say("the game dresses a copy of %s (ped %p) in its outfit %08x:%08x (%u pieces, asked from game+%llx) - nothing of ours ready: left as it is, ours (%zu pieces) follows when its files are in",
           name, reinterpret_cast<void*>(ped), *reinterpret_cast<const uint32_t*>(look), *reinterpret_cast<const uint32_t*>(look + 4), n,
           static_cast<unsigned long long>(caller), want.size());
}
void gt_copy_body_safe(GtRegs* r, const uint8_t* look, uintptr_t caller, uint64_t token, uintptr_t ped)
{
    if (g_gt_inside)
        return;
    g_gt_inside = true;
    try {
        gt_copy_body(r, look, caller, token, ped);
    } catch (...) {
        g_gt_faults.fetch_add(1);
    }
    g_gt_inside = false;
}
// May the gate dress changed people now? "" yes, else why not.
const char* gt_person_why_not()
{
    if (!g_cfg.dress_gate)
        return "off in the ini";
    if (g_load_screen)
        return "a loading screen";
    if (g_cc.open || g_subj.on)
        return "the editor is open";
    return "";
}
// One request of the game's to dress a changed person of the world (the mod's tick not running: its lock is held).
void gt_person_body(GtRegs* r, const uint8_t* look, uintptr_t caller, uint64_t token, uintptr_t ped)
{
    if (*gt_person_why_not() || !gt_ped_live(ped) || gt_copy_skip(ped))
        return;  // (the editor: its copy of the person is never touched; the tick looks at everyone afterwards)
    uintptr_t arch = 0;
    uint64_t m = 0;
    if (!rd(ped + 0x20, arch) || arch < 0x10000 || !rd(arch + 0x60, m) || !m || model_child(m))
        return;
    const NpcEdit* e = nullptr;
    for (const auto& x : g_npc_edits)
        if (x.model == m)
            e = &x;
    if (!e || (e->look_items.empty() && e->wear.empty()))
        return;
    const vise::NativeHandle g = entity_guid(ped);  // a person in a used slot of the pool: safe to ask
    const auto it = g_pg_seen.find(ped);
    PgSeen* sn = it != g_pg_seen.end() ? &it->second : nullptr;
    if (!g.valid() || !sn || sn->lo != g.lo || sn->ok == 0 || sn->look != e->look || sn->gen != e->gen) {
        g_pg_missed.store(ped);  // not checked yet (someone new, a cutscene's new one): the tick checks them and dresses them
        ++g_gt_left;
        gt_say("the game dresses a changed person (model %016llx, ped %p, asked from game+%llx) - not checked yet: left to the mod's tick", static_cast<unsigned long long>(m),
               reinterpret_cast<void*>(ped), static_cast<unsigned long long>(caller));
        return;
    }
    if (sn->ok < 0)
        return;  // refused by the adults-only check: never dressed
    Item raw[GT_MAX];
    uint32_t n = 0;
    if (!gt_read_raw(reinterpret_cast<const uint8_t*>(r->rdx), raw, &n) || n == 0) {
        ++g_gt_failed;
        sn->defer = true;
        gt_say("a changed person (model %016llx, ped %p): the game's outfit (asked from game+%llx) could not be read - left to the mod's tick", static_cast<unsigned long long>(m),
               reinterpret_cast<void*>(ped), static_cast<unsigned long long>(caller));
        return;
    }
    std::vector<Item> game(raw, raw + n);
    int unknown = 0;
    const auto want = pg_want(*e, game, &unknown);
    if (!story_body::retains_model(e->look_items,want)) {
        sn->defer = true;
        ++g_gt_left;
        return;
    }
    if (unknown > 0) {  // pieces the tick has not read yet (clothing or not): the tick reads them and dresses them
        sn->defer = true;
        ++g_gt_left;
        gt_say("the game dresses a changed person (model %016llx, ped %p) in its outfit %08x:%08x (%u pieces) - %d of its pieces not known yet: left to the mod's tick",
               static_cast<unsigned long long>(m), reinterpret_cast<void*>(ped), *reinterpret_cast<const uint32_t*>(look), *reinterpret_cast<const uint32_t*>(look + 4), n, unknown);
        return;
    }
    if (want.empty() || want.size() > GT_MAX || wd_same(want, game)) {
        ++g_gt_left;
        return;
    }
    // the same outfit asked for again and again within seconds: left to the game for a minute (as for the played one)
    for (auto it2 = g_gt_rep.begin(); it2 != g_gt_rep.end();)
        it2 = g_now - it2->first > 10.0 && g_now > it2->quiet_until ? g_gt_rep.erase(it2) : std::next(it2);
    GtRepeat* rep = nullptr;
    for (auto& x : g_gt_rep)
        if (!memcmp(x.look, look, 12))
            rep = &x;
    if (!rep && g_gt_rep.size() < 64) {
        g_gt_rep.push_back(GtRepeat{{}, 0, g_now, 0});
        memcpy(g_gt_rep.back().look, look, 12);
        rep = &g_gt_rep.back();
    }
    if (rep) {
        if (g_now < rep->quiet_until) {
            ++g_gt_left;
            return;
        }
        if (++rep->n > 8 && g_now - rep->first < 10.0) {
            rep->quiet_until = g_now + 60.0;
            ++g_gt_left;
            gt_say("the game asked for the same outfit of its own for a changed person (model %016llx) %d times in %.1f s - left to it for a minute", static_cast<unsigned long long>(m),
                   rep->n, g_now - rep->first);
            return;
        }
    }
    GtPerson* gp = gt_person_of(ped, g.lo, m, true);
    if (!gp) {
        ++g_gt_left;
        sn->defer = true;
        return;
    }
    gp->seen = g_now;
    int hit = gt_out_find(want);
    const bool fresh = hit < 0;
    std::string why;
    if (hit < 0)
        hit = gt_out_make(want, &why);  // never touches g_gt_people: gp stays good
    if (hit < 0) {
        ++g_gt_failed;
        gp->cur = -1;
        sn->defer = true;
        gt_say("the game dresses a changed person (model %016llx, ped %p, %u pieces, asked from game+%llx): our outfit - %s - left to the mod's tick", static_cast<unsigned long long>(m),
               reinterpret_cast<void*>(ped), n, static_cast<unsigned long long>(caller), why.c_str());
        return;
    }
    GtOut& o = g_gt_outs[static_cast<size_t>(hit)];
    o.used = g_now;
    uint64_t rec_token = 0;
    const int fits = gt_fits_raw(o.look, token, &rec_token);
    if (fits == 1) {  // ours is in: handed over in place of the game's
        gt_hand(r, o.look);
        gp->cur = hit;
        if (gp->pend == hit)
            gp->pend = -1;
        ++g_gt_done;
        ++gp->done;
        sn->gate_at = g_now, sn->dofs_until = g_now + 3.0;
        gt_say("the game dresses a changed person (model %016llx, ped %p) in its outfit %08x:%08x (%u pieces, asked from game+%llx) - given the look in its clothes instead (%zu pieces%s):%s",
               static_cast<unsigned long long>(m), reinterpret_cast<void*>(ped), *reinterpret_cast<const uint32_t*>(look), *reinterpret_cast<const uint32_t*>(look + 4), n,
               static_cast<unsigned long long>(caller), want.size(), fresh ? ", new" : ", kept ready", gt_diff(game, want).c_str());
        return;
    }
    if (fits == -2 || fits == 0 || fits == -3) {
        ++g_gt_failed;
        gp->cur = -1;
        sn->defer = true;
        gt_say("a changed person (model %016llx, ped %p): our outfit %s does not pass the dress routine's checks (%s) - left to the mod's tick", static_cast<unsigned long long>(m),
               reinterpret_cast<void*>(ped), gt_hex(o.look, 12).c_str(), fits == 0 ? "no record" : fits == -2 ? "token" : "fault");
        return;
    }
    // ours is still loading: on from the tick as soon as its files are in; till then they keep what they show (ours from
    // before) when that still fits - never their own head for a moment where it can be helped
    gp->pend = hit;
    gp->pend_at = g_now;
    sn->gate_at = g_now;
    if (gp->cur >= 0 && gp->cur != hit && gt_fits_raw(g_gt_outs[static_cast<size_t>(gp->cur)].look, token, &rec_token) == 1) {
        gt_hand(r, g_gt_outs[static_cast<size_t>(gp->cur)].look);
        ++g_gt_done;
        gt_say("the game dresses a changed person (model %016llx, ped %p) in its outfit %08x:%08x - kept in ours on them now while the new one (%zu pieces) loads",
               static_cast<unsigned long long>(m), reinterpret_cast<void*>(ped), *reinterpret_cast<const uint32_t*>(look), *reinterpret_cast<const uint32_t*>(look + 4), want.size());
        return;
    }
    gp->cur = -1;
    ++g_gt_left;
    gt_say("the game dresses a changed person (model %016llx, ped %p) in its outfit %08x:%08x (%u pieces) - ours (%zu pieces) follows when its files are in",
           static_cast<unsigned long long>(m), reinterpret_cast<void*>(ped), *reinterpret_cast<const uint32_t*>(look), *reinterpret_cast<const uint32_t*>(look + 4), n, want.size());
}
void gt_person_body_safe(GtRegs* r, const uint8_t* look, uintptr_t caller, uint64_t token, uintptr_t ped)
{
    if (g_gt_inside)
        return;
    g_gt_inside = true;
    try {
        gt_person_body(r, look, caller, token, ped);
    } catch (...) {
        g_gt_faults.fetch_add(1);
    }
    g_gt_inside = false;
}
// The mod's tick (or the gate itself, for another of the game's threads) holds the lock: waited for, for 4 ms at most -
// a tick is over in well under a millisecond. Never longer: a tick that itself waits for this thread must not hang the game.
bool gt_lock_wait()
{
    LARGE_INTEGER f, t0, t;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);
    for (;;) {
        if (TryAcquireSRWLockExclusive(&g_gt_mx))
            return true;
        QueryPerformanceCounter(&t);
        if ((t.QuadPart - t0.QuadPart) * 1000 >= f.QuadPart * 4)
            return false;
        SwitchToThread();
    }
}
// The game's own outfit of a re-dress of the played one the gate cannot answer (raw: no C++ objects; called from gt_cb
// on the game's thread, without the gate's lock - nothing of the mod's state is read or written but the buffer above)
void gt_miss_note(uintptr_t ped, const uint8_t* look, uint32_t event)
{
    const uint32_t who = gt_who_of(ped);
    if (!who)
        return;
    const MissedDress note{ped, who, g_gt_seen_seq.load(), event, g_outfit_epoch.load()};
    Item raw[GT_MAX];
    uint32_t n = 0;
    if (!gt_read_raw(look, raw, &n) || n == 0) return;
    AcquireSRWLockExclusive(&g_gt_miss_mx);
    if (event == g_story_dresses.load()) {
        memcpy(g_gt_miss_items, raw, n * sizeof(Item));
        g_gt_miss_n = n;
        g_missed = note;
    }
    ReleaseSRWLockExclusive(&g_gt_miss_mx);
}
// Only the script tick creates collections. The callback can reuse a ready
// one for exactly the same actor and garment list. A new outfit passes
// through until it can be composed. No retries based on elapsed time.
bool companion_tick(uint32_t who, uintptr_t p, vise::NativeHandle h, bool cut, uint64_t actor)
{
    auto& choice=g_companion;
    const uint64_t lucia=g_cfg.enabled && g_stage==Stage::Ready && g_src_active==g_cfg.src_model ? g_src_active:0;
    if (choice.who!=who || choice.load!=g_load_over_gen ||
        (who==PERSCHAR_JASON ? choice.file!=g_ol_file_generation : (choice.model!=lucia || (lucia && choice.source!=g_src_items)))) {
        choice=read_companion(who);
        g_companion_actors.clear();
    }
    if (!choice.model || choice.source.empty()) return false;
    if (g_subj.on || g_cc.open || g_load_screen || g_bs_on || g_pe.on || g_wd_kind_slots.empty() ||
        !g_gt_on || story_saving() || gt_who_of(p)!=who || !gt_ped_live(p) ||
        real_player_ptr()==p || who==g_who_played || !who_fresh()) return true;
    if (wd_sex_of_model(choice.model)!=(who==PERSCHAR_JASON?2:1)) return false;
    const int resident = hold_outfit(choice.model);
    auto& a=g_companion_actors[p];
    if (a.h.lo!=h.lo || a.h.hi!=h.hi) { a={}; a.h=h; }
    if (!resident) {
        a.refused.ready = false;
        return true;
    }
    const auto seq=g_other_dresses.last(p);
    auto& entry=g_copy_recovery.slot(who);
    const bool investigate=!cut && g_copy_recovery.allowed() && !entry.bad.empty();
    if (investigate && entry.from_switch && !entry.same_source(choice.model,choice.source,g_cfg.body_meshes)) {
        entry.visible.clear();
        entry.from_switch=false;
    }
    if (a.applied) {
        const auto shown=capture(h);
        if (shown.empty()) return true;
        const bool identity=choice.valid(shown);
        const bool garments=a.repair_row.empty() ? companion_clothes(shown)==a.clothes :
            CopyAppearance::keeps(shown,a.clothes);
        logf("companion: %08x actor=%llu load=%u event=%llu cut=%d model %016llx equipped=%d garments=%d pieces=%zu",
             who,(unsigned long long)actor,g_load_over_gen,(unsigned long long)seq,int(cut),
             (unsigned long long)choice.model,identity,garments,shown.size());
        a.applied=false;
    }
    // The damaged portrait and the healthy world copy can arrive in
    // either order. Revisit a rejection once when its evidence appears.
    const bool source_changed=investigate && !a.refused.item &&
        (a.awaiting_source ? (!entry.visible.empty() && !entry.from_switch) : (entry.from_switch || entry.visible.empty()) && a.index<0);
    if (a.seen && a.seq==seq && !a.pending && !source_changed) {
        if (!a.refused.resumed(companion_available(a.refused.item, resident))) return true;
        a.seen = false;  // this tick can still have no readable body
    }
    a.refused = {};
    auto now=capture(h);
    if (now.empty()) return true;
    a.awaiting_source=false;
    if (investigate && !a.applied && a.repair_row.empty() && choice.valid(now) && CopyAppearance::legal(now) &&
        !a.pending && (entry.from_switch || entry.visible.empty() || !choice.valid(entry.visible))) {
        entry.visible=now;
        entry.model=choice.model; entry.selected=choice.source; entry.body_meshes=g_cfg.body_meshes;
        entry.from_switch=false;
        prime_portrait(entry.visible);
        auto portrait=now;
        std::erase_if(portrait,[](const Item& i){const int k=wd_kind_of(i.h);return k==17 || k==20;});
        if (portrait!=now && choice.valid(portrait)) prime_portrait(portrait);
        gt_say("portrait: %08x verified %zu equipped companion pieces, %zu for the portrait",who,now.size(),portrait.size());
    }
    const bool repair=investigate && entry.matches(now);
    const auto& identity=repair && choice.valid(entry.visible) ? entry.visible : choice.source;
    // Revalidate the live source even for an already queued request. The
    // pool address can survive an actor change while the clothes stay equal.
    // A headless native appearance has no opposite head to trip the
    // anatomy check. Never pass it through ordinary clothing composition.
    const bool known_bad=investigate && std::search(now.begin(),now.end(),entry.bad.begin(),entry.bad.end())!=now.end();
    if (!repair && (known_bad || std::any_of(now.begin(),now.end(),[who](const Item& i) {
        return !i.h || in(zt::CHILD_ITEMS,i.h) ||
               (story_body::essential(story_body::place(i.h)) &&
                (who==PERSCHAR_JASON ? story_body::identity_piece(story_body::lucia,i.h)
                                     : story_body::identity_piece(story_body::jason,i.h)));
    }))) {
        a.pending=false;
        a.index=-1;
        // If the script tick is still acquiring verified evidence, do
        // not pin this rejection as final for the lifetime of this actor.
        a.awaiting_source=investigate && (entry.from_switch || entry.visible.empty());
        a.seen=g_copy_recovery.current() && !cut;
        a.seq=seq;
        return true;
    }
    auto clothes=repair ? entry.garments(now) : companion_clothes(now);
    if (a.pending && (clothes!=a.clothes || repair!=(!a.repair_row.empty()) ||
        (repair && (a.repair_row!=now || a.queued_switch!=entry.from_switch)))) { a.pending=false; a.index=-1; }
    if (a.pending) a.seq=seq;
    if (!a.pending) {
        a.seen=true; a.seq=seq;
        if (choice.valid(now)) {
            if (a.clothes!=clothes) a.index=-1;
            return true;
        }
        auto want=repair ? entry.restore(identity,now) : ShowerOutfit::combine(choice.source,now,gt_preview_piece);
        if (repair) gt_say("copy repair: %08x stored body matched on companion, using selected appearance and %zu wardrobe pieces",who,now.size()-entry.bad.size());
        const bool same=repair ? CopyAppearance::keeps(want,clothes) : companion_clothes(want)==clothes;
        if (want.size()>GT_MAX || !choice.valid(want) || !same) {
            logf("companion: %08x actor=%llu load=%u event=%llu cut=%d selected identity incomplete, keeping game outfit",
                 who,(unsigned long long)actor,g_load_over_gen,(unsigned long long)seq,int(cut));
            return true;
        }
        a.index=-1;
        int idx=gt_out_find(want);
        std::string why;
        if (idx<0) idx=gt_out_make(want,&why,&a.refused.item);
        if (idx<0) {
            a.refused.ready = companion_available(a.refused.item, resident);
            logf("companion: %08x actor=%llu load=%u event=%llu cut=%d outfit unavailable: %s, ready=%d",
                 who,(unsigned long long)actor,g_load_over_gen,(unsigned long long)seq,int(cut),why.c_str(),a.refused.ready);
            return true;
        }
        a.repair_row=repair ? now : std::vector<Item>{};
        a.queued_switch=repair && entry.from_switch;
        a.clothes=std::move(clothes); a.index=idx; a.pending=true; a.at=g_now;
        return true;
    }
    if (a.index<0 || g_now-a.at>15) { a.pending=false; a.index=-1; return true; }
    auto& o=g_gt_outs[static_cast<size_t>(a.index)];
    uint64_t token=0;
    if (gt_fits_raw(o.look,0,&token)!=1 || seq!=g_other_dresses.last(p)) return true;
    a.pending=false;
    if (choice.valid(now)) return true;
    if (repair && (!choice.valid(o.want) || !CopyAppearance::keeps(o.want,clothes) ||
        entry.restore(identity,now)!=o.want)) return true;
    std::pair<uint64_t,uint64_t> req{};
    memcpy(&req.first,o.look,8); memcpy(&req.second,o.look+8,4);
    a.applied=apply_request(h,req);
    logf("companion: %08x actor=%llu load=%u event=%llu selected %016llx with %zu game garments, applied=%d cut=%d",
         who,(unsigned long long)actor,g_load_over_gen,(unsigned long long)seq,
         (unsigned long long)choice.model,a.clothes.size(),a.applied,cut);
    return true;
}
void companion_answer(GtRegs* r, uintptr_t ped, uint64_t event) noexcept
try {
    const auto& c=g_companion;
    if (!c.model || c.load!=g_load_over_gen || c.who==g_who_played || gt_who_of(ped)!=c.who ||
        g_cc.open || g_subj.on || g_pe.on || g_bs_on || g_load_screen || story_saving() ||
        (c.who==PERSCHAR_JASON?c.file!=g_ol_file_generation:(!g_cfg.enabled || c.model!=g_src_active || c.source!=g_src_items))) return;
    Item raw[GT_MAX]; uint32_t n=0;
    if (!gt_read_raw(reinterpret_cast<const uint8_t*>(r->rdx),raw,&n) || !n) return;
    g_world_incoming.record(event,c.who,g_load_over_gen,raw,n);
    const std::vector<Item> game(raw,raw+n);
    // A portrait may be captured before the first companion tick. Only
    // substitute a ready, exact match. Never compose a collection here.
    const auto& evidence=g_copy_recovery.slot(c.who);
    if (!g_game_cut && g_copy_recovery.allowed() && !evidence.bad.empty() &&
        !single_spawning && !g_editor_peds.count(ped) && !bs_is_body_ptr(ped) && ped!=g_doll_leaving &&
        (!evidence.from_switch || evidence.same_source(c.model,c.source,g_cfg.body_meshes)) &&
        evidence.matches(game) && c.valid(evidence.visible)) {
        const auto wanted=evidence.restore(evidence.visible,game);
        const int k=gt_out_find(wanted);
        uint64_t t=0,rec=0;
        if (k>=0 && c.valid(wanted) && rd(reinterpret_cast<uintptr_t>(r)+sizeof(GtRegs)+0x28,t) &&
            gt_fits_raw(g_gt_outs[size_t(k)].look,t,&rec)==1) {
            gt_hand(r,g_gt_outs[size_t(k)].look);
            gt_say("portrait: %08x supplied %zu verified pieces on first request",c.who,wanted.size());
            return;
        }
    }
    auto it=g_companion_actors.find(ped);
    if (it==g_companion_actors.end() || it->second.index<0 || !it->second.repair_row.empty()) return;
    auto& a=it->second;
    const auto& o=g_gt_outs[static_cast<size_t>(a.index)];
    if (!story_body::own(c.who,story_body::inspect(game)) || companion_clothes(game)!=a.clothes) return;
    uint64_t token=0,rec=0;
    if (!rd(reinterpret_cast<uintptr_t>(r)+sizeof(GtRegs)+0x28,token) || gt_fits_raw(o.look,token,&rec)!=1) return;
    gt_hand(r,o.look);
    a.pending=false; a.applied=true;
} catch (...) { ++g_gt_faults; }
void gt_cb(GtRegs* r)
{
    volatile bool locked = false;
    __try {
        g_gt_calls.fetch_add(1, std::memory_order_relaxed);
        const uintptr_t ped = r->rcx;
        if (!ped || !g_base)
            return;
        const uintptr_t me = real_player_ptr();
        if (!me)
            return;
        bool copy = false, person = false, other = false;
        if (ped != me) {  // a copy of the played character (a shop's stand-in, a cutscene's copy): it is of the played one's model
            const uint32_t w = gt_who_of(ped);
            if (w && w == gt_who_of(me))
                copy = true;
            else if (pg_listed(ped))  // a changed person of the world (creator.inc)
                person = true;
            else if (w && g_gt_own.load() == 0)  // #17: the main character you are not playing, dressed by the game
                other = true;
            else
                return;
        }
        uint8_t look[12];
        if (r->rdx < 0x10000 || !safe_read(r->rdx, look, 12))
            return;
        if ((look[8] & 0xF) == 1)
            return;  // one piece the game adds on top (a bag, armour, a parachute): left to it
        // No natives or repair in the callback. Include missed reads and writes while the tick is busy.
        const uint32_t event = ped == me ? g_story_dresses.fetch_add(1) + 1 : 0;
        if (other) {  // #17: cancel stale editor requests on the tick
            const auto serial = g_other_dresses.note(ped);
            if (TryAcquireSRWLockExclusive(&g_gt_mx)) {
                locked=true;
                companion_answer(r,ped,serial);
                locked=false;
                ReleaseSRWLockExclusive(&g_gt_mx);
            }
            return;
        }
        const DWORD tid = GetCurrentThreadId();
        if (TryAcquireSRWLockExclusive(&g_gt_mx))
            locked = true;
        else if (g_gt_own.load() == 0 && g_gt_mx_owner.load() != tid && g_gt_inside_tid.load() != tid && gt_lock_wait()) {
            locked = true;  // the game's own, while the mod's tick ran on another thread: the tick was over within the wait
            ++g_gt_waited;
        } else if (!(g_gt_test && g_gt_mx_owner.load() == tid)) {  // a test put-on inside the mod's own tick: it holds the lock
            if (g_gt_own.load() > 0 && g_gt_mx_owner.load() == tid) {
                // one of the mod's own put-ons, inside its tick on this thread: which of our outfits is on now
                g_gt_own_seen.fetch_add(1);
                if (copy) {
                    if (GtCopy* c = gt_copy_of(ped, false))
                        c->cur = gt_out_of_look(look);
                } else if (person) {
                    for (auto& x : g_gt_people)
                        if (x.ptr == ped)
                            x.cur = gt_out_of_look(look);
                } else {
                    g_gt_cur = gt_out_of_look(look);
                    g_gt_own_at = g_now;
                }
            } else {
                if (g_gt_own.load() > 0 && !copy && !person)
                    g_gt_own_far.store(true);  // the mod's own, from another thread: the tick forgets which outfit is on
                if (g_gt_own.load() == 0 && !copy && !person) {
                    // the game's, on the played one, unseen: its pieces kept for the tick (read from the game's own
                    // outfit, as gt_body does), and the tick puts ours on
                    gt_miss_note(ped, reinterpret_cast<const uint8_t*>(r->rdx), event);
                    g_gt_me_missed.store(g_gt_tick_no.load() + 1);
                }
                if (copy && g_gt_own.load() == 0)
                    g_gt_copy_missed.store(ped);  // the game's, on a copy, unseen: the tick looks at that copy
                if (person && g_gt_own.load() == 0)
                    g_pg_missed.store(ped);  // the game's, on a changed person, unseen: the tick looks at them at once
                g_gt_busy.fetch_add(1);  // the mod's tick runs now: its state may be half changed
            }
            return;
        }
        if (g_gt_own.load() > 0 && !g_gt_test) {
            g_gt_own_seen.fetch_add(1);  // one of the mod's own put-ons, done after its tick
            if (copy) {
                if (GtCopy* c = gt_copy_of(ped, false))
                    c->cur = gt_out_of_look(look);
            } else if (person) {
                for (auto& x : g_gt_people)
                    if (x.ptr == ped)
                        x.cur = gt_out_of_look(look);
            } else {
                g_gt_cur = gt_out_of_look(look);
                g_gt_own_at = g_now;
            }
        } else {
            const uintptr_t entry_rsp = reinterpret_cast<uintptr_t>(r) + sizeof(GtRegs);
            uint64_t caller = 0, token = 0;
            rd(entry_rsp, caller);
            rd(entry_rsp + 0x28, token);
            g_gt_inside_tid.store(tid);
            if (copy)
                gt_copy_body_safe(r, look, caller >= g_base ? caller - g_base : caller, token, ped);
            else if (person)
                gt_person_body_safe(r, look, caller >= g_base ? caller - g_base : caller, token, ped);
            else
                gt_body_safe(r, look, caller >= g_base ? caller - g_base : caller, token);
            g_gt_inside_tid.store(0);
        }
        if (locked) {
            locked = false;
            ReleaseSRWLockExclusive(&g_gt_mx);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_gt_faults.fetch_add(1);
        g_gt_inside_tid.store(0);
        if (locked)
            ReleaseSRWLockExclusive(&g_gt_mx);
    }
}
// on_tick (plugin.cpp): the tick holds the gate's lock while it runs. false: this thread is inside the gate's own work
// (the game ran the tick from inside it) - the tick is skipped rather than waiting for itself.
bool gt_tick_enter()
{
    const DWORD tid = GetCurrentThreadId();
    if (g_gt_inside_tid.load() == tid)
        return false;
    AcquireSRWLockExclusive(&g_gt_mx);
    g_gt_mx_owner.store(tid);
    g_gt_tick_no.fetch_add(1);
    return true;
}
void gt_tick_leave()
{
    g_gt_mx_owner.store(0);
    ReleaseSRWLockExclusive(&g_gt_mx);
}

// ---- The mod's tick: the hook put in, outfits of ours given back, the game's outfit read where the gate saw none
// The callback could not acquire the gate. Consume each event once, even
// when two characters receive many requests during the same cinematic.
void gt_missed_me()
{
    Item raw[GT_MAX];
    AcquireSRWLockExclusive(&g_gt_miss_mx);
    const auto note = g_missed;
    const uint32_t n = g_gt_miss_n;
    g_gt_miss_n = 0;
    if (n) memcpy(raw, g_gt_miss_items, n * sizeof(Item));
    ReleaseSRWLockExclusive(&g_gt_miss_mx);
    const uint32_t who = g_who_played;
    const auto current = [&] {
        return note.current(real_player_ptr(), who, g_gt_seen_seq.load(), g_story_dresses.load(), g_outfit_epoch.load());
    };
    if (!n || !current() || gt_who_of(real_player_ptr()) != who) {
        ++g_gt_miss_old;
        return;
    }
    std::vector<Item> game(raw, raw + n);
    if (contains(game, 0x7998a2d4))
        g_shower.observe(who, real_player_ptr(), g_load_over_gen, g_now, ShowerOutfit::key);
    if (!original_check(who).same(note.ped,g_load_over_gen,g_wd_gen) &&
        wheel_answer(nullptr,who,game,0,&note)) return;
    g_wheel_picked=false;
    if (shower_active(who) || story_body::inspect(game).mixed(who)) return;
    g_gt_cur = -1;
    g_gt_own_at = g_now;
    const bool test = g_gt_test || g_gt_test_last == game;
    gt_note_game(who, game, !test);
    if (!gt_active(who) || *gt_why_not(who)) return;
    const auto me = real_player_ped();
    if (!me.valid()) return;
    const auto shown = capture(me);
    if (shown.empty() || !current()) return;
    const auto want = gt_want(who, game);
    if (want.empty() || want.size() > GT_MAX || shown == want || !story_ok(who, want)) return;
    // The missed dress passed through. Keep any newer native preview, but
    // still repair an incomplete or foreign body.
    if (gt_keep_native_jason(who, game, want) && story_body::own(who, story_body::inspect(shown))) return;
    const char* name = who == PERSCHAR_JASON ? "Jason" : "Lucia";
    // (what the body shows is not noted as the game's outfit: a tick later it may be half the mod's own already - the
    // game's outfit itself was noted above, from the re-dress)
    int k = gt_out_find(want);
    std::string why;
    if (k < 0)
        k = gt_out_make(want, &why);
    if (k < 0) {
        gt_say("the game dressed %s while the mod's tick ran - our outfit: %s (left to the look machines)", name, why.c_str());
        return;
    }
    if (!current()) return;
    gt_queue_story(k, real_player_ptr(), who);
    g_story_pending.dresses = note.event;
    g_gt_outs[static_cast<size_t>(k)].used = g_now;
    ++g_gt_me_put;
    gt_say("the game dressed %s while the mod's tick ran - ours (%zu pieces) goes on as soon as its files are in:%s", name, want.size(), gt_diff(shown, want).c_str());
}
// The look machines ask before they dress the played one: is this very outfit the gate's own, waiting for its files (2 s at
// most)? Then it goes on from the gate's tick, and a second request for the same pieces is left out.
bool gt_handles(const std::vector<Item>& want)
{
    // The 2 s run from the first time this outfit is waited for, not from g_gt_pend_at: the gate sets that anew with
    // every re-dress of the game's, and an outfit whose files never come in would be waited for without end. Once it
    // went on, waiting for it again is a new wait (else the same outfit asked for again within 10 s was dressed twice:
    // by the gate's tick and by the look machine).
    static uint8_t look[12] = {};
    static double since = -100, seen = -100;
    static uint32_t gen = 0;
    if (!g_gt_on || g_gt_pend < 0 || g_now - g_gt_pend_at > 2.0 || *gt_why_not(g_who_played))
        return false;
    const GtOut& o = g_gt_outs[static_cast<size_t>(g_gt_pend)];
    if (o.want.size() != want.size() || !wd_same(o.want, want))
        return false;
    if (memcmp(look, o.look, 12) || g_now - seen > 10.0 || gen != g_gt_pend_gen)  // another outfit, this one after a while or after it went on: counted anew
        memcpy(look, o.look, 12), since = g_now, gen = g_gt_pend_gen;
    seen = g_now;
    return g_now - since <= 2.0;
}
// Read the activity slot on the script thread. It is the game's collection,
// not the editor's saved street clothes. Never edit or release that collection.
std::vector<Item> orig_stored(uint32_t who, uint32_t key);
bool story_model(uint32_t who, uintptr_t p);
void activity_tick(uint32_t who, uintptr_t actor, uint32_t id)
{
    auto& plan = g_activity;
    if (!ShowerOutfit::named(who,id) || !actor || g_bs_on || g_pe.on || g_cc.open ||
        !g_gt_on || g_cc_who != who || !story_model(who,actor) || gt_who_of(actor) != who) {
        plan = {};
        return;
    }
    // On startup the player can already be in a sleep outfit. Read the
    // validated look even while normal street dressing is suspended.
    if (who == PERSCHAR_JASON && (!g_ol.loaded || g_ol.who != who)) {
        if (!who_fresh() || !ol_copy_delete("loading the active character's sleep look")) return;
        ol_load(who);
    }
    const bool fresh = plan.actor != actor || plan.who != who || plan.load != g_load_over_gen ||
                       plan.slot != id || plan.set != g_wd_gen;
    if (fresh) {
        plan = {};
        plan.actor = actor;
        plan.who = who;
        plan.load = g_load_over_gen;
        plan.slot = id;
        plan.set = g_wd_gen;
        plan.seq = g_story_dresses.load();
        plan.deadline = g_now + 2.0;
        logf("wardrobe: confirmed %s for %08x slot %08x",id==ShowerOutfit::key?"shower":"sleep",who,id);
    }
    // The named sleep slot stays selected across multiple scripted dresses,
    // including waking up. Recheck once per new request, never on a timer.
    if (plan.seq != g_story_dresses.load()) {
        plan.done = false;
        plan.deadline = g_now + 2.0;
        plan.seq = g_story_dresses.load();
    }
    if (plan.done || g_now > plan.deadline || *gt_why_not(who,true)) return;
    const auto me = real_player_ped();
    if (!me.valid() || !exists(me) || !who_fresh()) return;
    if (!plan.outfit.empty() && !story_ok(who,plan.outfit)) plan = {};
    if (!plan.actor) return;
    if (plan.outfit.empty()) {
        const auto native = orig_stored(who,id);
        if (native.empty() || native.size()>GT_MAX) return;
        const auto it = g_gt_game.find(who);
        // Hot reload while the sleep slot is still active has no street
        // history. Read the actor for composition only, never save it as street.
        const auto source = it == g_gt_game.end() ? capture(me) : it->second.pieces;
        if (source.empty()) return;
        const auto selected = gt_compose(who,source);
        if (!story_ok(who,selected)) return;
        auto clothing = [](const Item& i) {
            if (story_body::essential(story_body::place(i.h))) return false;
            const int k = wd_kind_of(i.h);
            return i.h == 0x7998a2d4 || i.h == 0x41bc0fed || (k >= 0 ? k <= 30 : is_wearable(i.h));
        };
        auto want = ShowerOutfit::combine(selected,native,clothing);
        if (want.empty() || want.size()>GT_MAX || !story_ok(who,want)) return;
        for (const auto& i : want)
            if (!i.h || in(zt::CHILD_ITEMS,i.h)) return;
        // Do not discard unknown activity-specific props or invent a sleep
        // outfit when the engine has not supplied one.
        for (const auto& i : native)
            if (!clothing(i) && !story_body::place(i.h) && wd_kind_of(i.h)<0 && !contains(selected,i.h)) {
                logf("wardrobe: unclassified activity item %08x, leaving the game request intact",i.h);
                plan.done = true;
                return;
            }
        if (id != ShowerOutfit::key && !std::any_of(native.begin(),native.end(),clothing)) return;
        plan.outfit = std::move(want);
        logf("wardrobe: activity slot %08x has %zu items, selected body with game clothing %zu",id,native.size(),plan.outfit.size());
    }
    int k = gt_out_find(plan.outfit);
    if (k < 0) k = gt_out_make(plan.outfit,nullptr);
    if (k < 0) { plan.done=true; return; }
    auto& out = g_gt_outs[static_cast<size_t>(k)];
    uint64_t token = 0;
    if (gt_fits_raw(out.look,0,&token) != 1) return;
    if (!story_ok(who,out.want) || real_player_ptr()!=actor || plan.seq!=g_story_dresses.load()) return;
    Item raw[GT_MAX];
    uint32_t count = 0;
    if (!gt_read_raw(out.look,raw,&count) || !count || !story_ok(who,std::vector<Item>(raw,raw+count))) return;
    std::pair<uint64_t,uint64_t> req{};
    memcpy(&req.first,out.look,8);
    memcpy(&req.second,out.look+8,4);
    plan.done = true; // one attempt per game request, no autonomous repeat
    const auto worn = capture(me);
    const auto target = story_body::inspect(out.want);
    const auto shown = story_body::inspect(worn);
    const bool already = shown.h == target.h && shown.u == target.u && shown.l == target.l &&
        std::all_of(out.want.begin(),out.want.end(),[&](const Item& i){return std::find(worn.begin(),worn.end(),i)!=worn.end();});
    const bool ok = already || apply_request(me,req);
    plan.seq = g_story_dresses.load(); // exclude our own Apply callback
    if (ok) {
        plan.ready = true;
        if (who == PERSCHAR_JASON && ol_on() && !g_ol.dofs.empty() &&
            !g_shape_hold && g_cfg.shape && g_shape_ok) {
            g_shape_base = &g_ol.dofs;
            g_shape_hold = actor;
        }
    }
    logf("wardrobe: activity %08x game clothing with selected body, head %08x -> %08x already=%d applied=%d",id,shown.h.h,target.h.h,already,ok);
}
void choose_after_sleep(uint32_t who)
{
    const auto actor = real_player_ptr();
    if (g_cc.open || g_bs_on || g_pe.on || g_game_cut || g_load_screen ||
        !actor || played_character() != who || !story_model(who,actor) || gt_who_of(actor) != who) return;
    if (!g_shower.choose(who,actor,g_load_over_gen,g_now,g_game_cut)) return;
    g_activity = {};
    logf("wardrobe: explicit outfit replaces bed slot %08x for %08x",g_shower.slot,who);
}
// A real activity owns the played body. The editor's separate, live copy
// can load a new look without ever becoming the activity's target.
bool activity_holds_target(uint32_t who)
{
    const bool preview = g_subj.on && g_subj.tick && g_subj.who == who &&
                         g_subj.ptr && g_subj.ptr != real_player_ptr();
    return !preview && shower_active(who);
}
void shower_tick()
{
    vise::NativeCall movie{};
    g_game_cut=call(0x5729033625EDA6F2ULL,movie) && movie.return_bool();
    if (g_cancel_old_layers && game_layers(g_who_played)) {
        if (coll_valid(g_pending)) {
            coll_release(g_pending);
            g_pending=0xffffffff;
        }
        if (g_who_played==PERSCHAR_JASON && g_ol.who==g_who_played && g_ol.st==OlState::Apply) {
            ol_drop(g_ol.coll);
            g_ol.st=OlState::Hold;
            g_ol.at=g_now;
        }
    }
    g_cancel_old_layers=false;
    static uint32_t held = 0, held_load = 0;
    static uintptr_t held_actor = 0;
    const uint32_t who = g_subj.on ? g_subj.real_who : g_who_played;
    const auto actor = real_player_ptr();
    uint32_t id = 0;
    // A missing sample at F5 open is not an activity exit. Never query the
    // stand-in or trust who_fresh()'s exemption for a preview or body swap.
    if ((who == PERSCHAR_LUCIA || who == PERSCHAR_JASON) && actor && !g_bs_on &&
        played_character() == who && story_model(who,actor)) {
        vise::NativeCall nc{};
        nc.push_u32(who);
        nc.push_bool(false);
        if (!call(0x191BF9A5317725A0ULL, nc)) return;
        id = static_cast<uint32_t>(nc.return_u64());
        static uint32_t sampled = 0, last_slot=0;
        static uintptr_t sampled_actor = 0;
        static bool last_cut=false;
        if (sampled != who || sampled_actor != actor || last_slot!=id || last_cut!=g_game_cut) {
            logf("wardrobe: game outfit slot for %08x = %08x, cut=%d model=%016llx actor_changed=%d",
                 who,id,g_game_cut,(unsigned long long)sk_model_of(actor),sampled_actor != actor);
            sampled = who; sampled_actor = actor; last_slot=id; last_cut=g_game_cut;
        }
    }
    g_shower.observe(who,actor,g_load_over_gen,g_now,id,g_game_cut);
    if (g_shower.chosen(who,actor,g_load_over_gen)) {
        // Preserve the new edit and its close request. Nothing from the
        // retired activity may cancel it on the next script tick.
        held = held_load = 0;
        held_actor = 0;
        return;
    }
    const uint32_t current = shower_active(who) ? who : 0;
    const bool same_actor = held == who && held_actor == actor && held_load == g_load_over_gen;
    // A grace period may suppress street clothes, but never authorizes
    // applying an old request after the game has changed slots.
    if (!g_subj.on) activity_tick(who,actor,id);
    if (held == current && (!current || same_actor)) return;
    g_gt_pend = g_gt_cur = -1;
    for (auto& cp : g_gt_copies) cp.pend = cp.cur = -1;
    g_gt_me_missed.store(0);
    g_gt_copy_missed.store(0);
    g_wd_exact = WdExact{};
    g_wd_keep.drop();
    if (coll_valid(g_pending)) {
        coll_release(g_pending);
        g_pending = 0xffffffff;
    }
    if (current == PERSCHAR_JASON && g_ol.who == current &&
        (g_ol.st == OlState::Apply || g_ol.st == OlState::Back)) {
        ol_drop(g_ol.coll);
        if (g_ol.st == OlState::Apply) g_ol.st = OlState::Hold;
        g_ol.at = g_now;
    }
    if (held) {
        logf("wardrobe: activity ended for %08x, checking current outfit", held);
        if (same_actor && who_fresh()) {
            g_wd_keep_kick = g_now;
            gt_kick_looks(0);
            ++g_story_dresses;
        }
    }
    held = current;
    held_load = g_load_over_gen;
    held_actor = actor;
    if (held) logf("wardrobe: activity hold for %08x, slot %08x", held,id);
}
void gt_tick()
{
    if (!g_subj.on) {
        for (auto it=g_companion_actors.begin(); it!=g_companion_actors.end();) {
            if (!g_gt_on || g_companion.load!=g_load_over_gen || g_companion.who==g_who_played ||
                it->first==real_player_ptr() || !gt_ped_live(it->first) || !exists(it->second.h) ||
                gt_who_of(it->first)!=g_companion.who)
                it=g_companion_actors.erase(it);
            else ++it;
        }
    }
    static bool tried = false;
    if (!tried && g_base) {
        tried = true;
        g_gt_sites = gt_sites_ok() && site_ok(S_ARCHETYPE_FROM_HASH);
        if (g_gt_sites) {
            auto arch = reinterpret_cast<uintptr_t (*)(uint64_t, uint32_t*, uint8_t)>(g_base + S_ARCHETYPE_FROM_HASH.rva);
            uint32_t id = 0;
            g_gt_arch_jason = arch(0xFBF1DAE41545B75Dull, &id, 0);
            g_gt_arch_lucia = arch(0x6B13B6B43F959856ull, &id, 0);
            if (g_lucia_model && g_lucia_model != 0x6B13B6B43F959856ull)
                g_gt_arch_lucia2 = arch(g_lucia_model, &id, 0);
            uintptr_t now = 0;
            rd(real_player_ptr() + 0x20, now);
            logf("dress gate: model records Jason %p, Lucia %p; the played one's ped has %p (%s)", reinterpret_cast<void*>(g_gt_arch_jason),
                 reinterpret_cast<void*>(g_gt_arch_lucia), reinterpret_cast<void*>(now),
                 now && now == g_gt_arch_jason ? "Jason" : now && (now == g_gt_arch_lucia || now == g_gt_arch_lucia2) ? "Lucia" : "neither - the gate leaves every outfit alone");
        }
        if (!g_cfg.dress_gate)
            logf("dress gate: off in the ini (dress_gate = 0) - the look machines put the game's changes right afterwards, as before");
        else if (!g_gt_sites)
            logf("dress gate: the game's outfit routines are not what this build expects - off (the look machines put the game's changes right afterwards)");
        else if (const std::string why = gt_hook_install(); !why.empty())
            logf("dress gate: not in place - %s", why.c_str());
        else {
            gt_hook_attach();
            g_gt_on = true;
            logf("dress gate: on - the game's own outfits for the played character get the look and the wardrobe set before they go on");
        }
    }
    if (g_gt_on && !g_cfg.dress_gate) {  // switched off in the ini: the callback goes, the stub stays (it does nothing)
        gt_hook_detach();
        g_gt_on = false;
        logf("dress gate: off (dress_gate = 0 in the ini)");
    } else if (!g_gt_on && tried && g_cfg.dress_gate && g_gt_sites && g_gt_hook && g_gt_hook->installed) {
        gt_hook_attach();
        g_gt_on = true;
        logf("dress gate: on again");
    }
    if (g_gt_inside) {  // never left set outside the gate's own work (a fault inside it): the gate works again
        g_gt_inside = false;
        logf("dress gate: its own work was cut off by a fault - it goes on with the next outfit");
    }
    if (g_story_ready.index >= 0 && (g_story_ready.actor != real_player_ptr() ||
        g_story_ready.who != g_who_played || g_story_ready.load != g_load_over_gen ||
        g_story_ready.set != g_wd_gen)) g_story_ready = {};
    if (g_gt_own_far.exchange(false))
        g_gt_cur = -1, g_gt_own_at = g_now;
    // outfits of ours not used for two minutes: given back (never the one on now or the one waiting)
    for (size_t i = 0; i < g_gt_outs.size();) {
        if (!gt_out_busy(static_cast<int>(i)) && g_now - g_gt_outs[i].used > 120.0)
            gt_out_drop(i);
        else
            ++i;
    }
    if (!g_gt_on)
        return;
    if (!g_subj.on && !g_cc.open && !g_bs_on && !g_pe.on && who_fresh() &&
        (g_who_played==PERSCHAR_LUCIA || g_who_played==PERSCHAR_JASON) &&
        gt_who_of(real_player_ptr())==g_who_played)
        g_game_layers.observe(g_who_played,real_player_ptr(),g_load_over_gen);
    // the game dressed the played one while an earlier tick ran (in this very tick: looked at in the next - its dress
    // routine may still be at work on the other thread)
    if (uint32_t m = g_gt_me_missed.load(); m && m != g_gt_tick_no.load() + 1 && g_gt_me_missed.compare_exchange_strong(m, 0))
        gt_missed_me();
    wheel_sample();
    if (g_gt_pend>=0 && g_story_pending.wheel && (!wheel_current(g_who_played) ||
        !wheel_allowed(g_who_played))) {
        g_gt_pend=-1;
        g_wheel_picked=false;
    }
    // A missed callback advances the serial now, but its note is read next
    // tick. Keep only evidence of a different pick for that one missed undo.
    g_story_pending.interrupted_pick=false;
    const auto discard_pending = [&] {
        g_story_pending.interrupted_pick=g_story_pending.wheel &&
            g_story_pending.dresses+1==g_story_dresses.load() &&
            wheel::select(g_gt_outs[size_t(g_gt_pend)].want,true)!=wheel::select(g_wheel.worn,true);
        g_gt_pend = -1;
    };
    // An outfit requested during a cinematic fade belongs to the cutscene
    // opening after it. Never carry a request through a real loading screen.
    if (g_gt_pend >= 0 && (!g_story_pending.current(real_player_ptr(), g_who_played, g_load_over_gen,
        g_wd_gen, g_story_dresses.load(), g_load_had_screen) ||
        !story_ok(g_who_played, g_gt_outs[static_cast<size_t>(g_gt_pend)].want))) {
        discard_pending();
    }
    // the outfit waiting for its files: on as soon as they are in (the mod's own put-on, as its machines do it)
    if (g_gt_pend >= 0) {
        const GtOut& o = g_gt_outs[static_cast<size_t>(g_gt_pend)];
        uint64_t tok = 0;
        const int f = gt_fits_raw(o.look, 0, &tok);
        const auto me = real_player_ped();
        const bool may = me.valid() && gt_who_of(real_player_ptr()) == g_who_played && !*gt_why_not(g_who_played);
        bool superseded = false;
        if (f == 1 && may && g_story_pending.load != g_load_over_gen) {
            // Confirm this actor actually received the scripted clothes. A reset,
            // changed variant or a newer game request wins over a ready collection.
            const auto shown = capture(me);
            const auto it = g_gt_game.find(g_who_played);
            superseded = !who_fresh() || !game_layers(g_who_played) || it == g_gt_game.end() ||
                !it->second.from_game || !story_ok(g_who_played, shown) ||
                !gt_same_clothes(shown, o.want) || !gt_same_clothes(it->second.pieces, o.want) ||
                shown == o.want || gt_want(g_who_played, it->second.pieces) != o.want ||
                g_story_pending.dresses != g_story_dresses.load();
            gt_say("after fade: %08x %s", g_who_played, superseded ? "kept current outfit" : "verified game clothing and selected body");
        }
        // A busy callback can advance the dress serial while we check
        // readiness. Never apply over that request or lose its undo.
        if (superseded || g_story_pending.dresses != g_story_dresses.load()) {
            discard_pending();
        } else if (f == 1 && !may) {
            if (g_now - g_gt_pend_at > 5.0) {
                gt_say("its outfit is in, but it cannot go on now (%s) - left to the look machines", *gt_why_not(g_who_played) ? gt_why_not(g_who_played) : "another character");
                g_gt_pend = -1;
            }
        } else if (f == 1) {
            std::pair<uint64_t, uint64_t> req{};
            memcpy(&req.first, o.look, 8);
            uint32_t k = 0;
            memcpy(&k, o.look + 8, 4);
            req.second = k;
            const int pend = g_gt_pend;
            const double waited = g_now - g_gt_pend_at;
            g_gt_pend = -1;
            const bool ok = apply_request(me, req);
            if (ok) {
                g_gt_cur = pend, ++g_gt_pend_gen;
                if (g_story_pending.wheel) wheel_applied(g_gt_outs[static_cast<size_t>(pend)].want);
            }
            gt_say("its outfit (%zu pieces) was in after %.2f s - on %s=%d", g_gt_outs[static_cast<size_t>(pend)].want.size(), waited,
                   g_who_played == PERSCHAR_JASON ? "Jason" : "Lucia", ok);
        } else if (f != -1 || g_now - g_gt_pend_at > 5.0) {
            gt_say("its outfit did not come in (%s) - left to the look machines", f == -1 ? "5 s" : f == 0 ? "no record" : f == -2 ? "token" : "fault");
            g_gt_pend = -1;
        }
    }
    // copies of the played character: gone ones forgotten, ours put on them once its files are in, and a copy the game
    // dressed while this tick ran (the gate could not answer then) looked at again
    {
        const uint32_t who = g_who_played;
        const char* name = who == PERSCHAR_JASON ? "Jason" : "Lucia";
        const uintptr_t me_ptr = real_player_ptr();
        const uintptr_t missed = g_gt_copy_missed.exchange(0);
        if (missed && who && missed != me_ptr && gt_ped_live(missed) && gt_who_of(missed) == who && (gt_active(who) || gt_copy_activity(who) || (g_copy_recovery.allowed() && !g_copy_recovery.slot(who).visible.empty())) && !gt_copy_skip(missed))
            gt_copy_of(missed, true);  // known from now on (looked at below)
        for (size_t i = 0; i < g_gt_copies.size();) {
            // still there? Asked with memory reads and its handle only: the pointer of a copy the game has let go of is
            // never handed to the game (see gt_ped_live)
            GtCopy& cp = g_gt_copies[i];
            bool keep = who && cp.who == who && cp.load == g_load_over_gen && cp.ptr != me_ptr && gt_ped_live(cp.ptr) && gt_who_of(cp.ptr) == who;
            if (keep && cp.h.valid()) {
                if (!exists(cp.h)) {  // the game's answer for that very person: gone
                    // ... but its slot of the pool can hold the next copy of the played one already (the game let one go
                    // and made another before this tick, and the pool hands out the slot let go of last). The entry then
                    // goes on with the new one: what the gate answered for it at the dress routine (ours on it, ours
                    // waiting for its files) is its own; only the count starts over
                    const vise::NativeHandle g = entity_guid(cp.ptr);  // a person in a used slot of the pool: safe to ask, once
                    if (g.valid() && !(g.lo == cp.h.lo && g.hi == cp.h.hi) && exists(g) && !gt_copy_skip(cp.ptr)) {
                        gt_say("a copy of %s (ped %p) is gone - the game's outfit was given ours %u times on it; the next copy of %s is in its place", name,
                               reinterpret_cast<void*>(cp.ptr), cp.done, name);
                        cp.await_catalog = false;
                        cp.shaped = false;
                        cp.pend = cp.cur = -1;
                        cp.h = g;
                        cp.done = 0;
                        cp.seen = g_now;
                    } else
                        keep = false;
                }
            } else if (keep) {
                const vise::NativeHandle g = entity_guid(cp.ptr);  // a person in a used slot of the pool: safe to ask, once
                if (!g.valid() || !exists(g))
                    keep = false;
                else
                    cp.h = g;
            }
            if (!keep) {
                gt_say("a copy of %s (ped %p) is gone - the game's outfit was given ours %u times on it", name, reinterpret_cast<void*>(g_gt_copies[i].ptr),
                       g_gt_copies[i].done);
                g_gt_copies.erase(g_gt_copies.begin() + static_cast<long>(i));
                continue;
            }
            // Safe script tick, after resolving the live entity and its model.
            // Wait for the current character's actual slider base, never adopt a
            // previous player, an F5 doll or a recycled handle as that base.
            if (g_shape_hold == me_ptr && me_ptr && g_cc_who == who && !g_cc.open &&
                !g_subj.on && !g_bs_on && !g_pe.on && !g_cc_busy && !story_saving() &&
                who_fresh() && gt_who_of(me_ptr) == who && !gt_copy_skip(cp.ptr) &&
                (who == PERSCHAR_LUCIA || (who == PERSCHAR_JASON && g_ol.loaded && g_ol.who == who))) {
                if (g_cfg.shape && g_shape_ok) do_shape(cp.ptr, true, who);
                if (g_cfg.frame && g_cc_size > 0) {
                    const float floor_size = who == PERSCHAR_JASON ? std::max(g_other_size, CC_MIN_SIZE) : CC_MIN_SIZE;
                    frame_set(cp.ptr, std::clamp(g_cc_size, floor_size, CC_MAX_SIZE) - 1.f);
                }
                if (!cp.shaped) {
                    cp.shaped = true;
                    logf("wardrobe: preview %p follows %08x (%zu sliders, size %.3f)", reinterpret_cast<void*>(cp.ptr), who, g_cc_over.size(), g_cc_size);
                }
            }
            const char* why_not = gt_why_not(who,gt_copy_activity(who));
            if (cp.ptr == missed) {
                cp.pend = -1;
                cp.repair_row.clear();
                cp.await_catalog = true;
            }
            if (cp.await_catalog && !g_wd_kind_slots.empty() && !*why_not && !gt_copy_skip(cp.ptr)) {
                const auto shown = capture(cp.h);
                if (!shown.empty()) {
                    cp.await_catalog = false;
                    auto want = gt_copy_want(who,shown);
                    const bool recovering=want.empty();
                    if (recovering) want=gt_recover_display(who,shown);
                    if (!want.empty() && want != shown) {
                        int k = gt_out_find(want);
                        std::string why;
                        if (k < 0)
                            k = gt_out_make(want, &why);  // never touches g_gt_copies
                        if (k >= 0) {
                            if (recovering) cp.repair_row=shown;
                            g_gt_copies[i].pend = k;
                            g_gt_copies[i].pend_at = g_now;
                            g_gt_outs[static_cast<size_t>(k)].used = g_now;
                            gt_say("rechecked the outfit of a copy of %s (ped %p) - ours (%zu pieces) goes on as soon as its files are in", name,
                                   reinterpret_cast<void*>(g_gt_copies[i].ptr), want.size());
                        } else
                            gt_say("rechecked the outfit of a copy of %s (ped %p) - our outfit: %s", name, reinterpret_cast<void*>(g_gt_copies[i].ptr),
                                   why.c_str());
                    }
                }
            }
            if (cp.pend >= 0 && !story_ok(who, g_gt_outs[static_cast<size_t>(cp.pend)].want))
                cp.pend = -1;
            if (g_gt_copies[i].pend >= 0) {
                const int pend = g_gt_copies[i].pend;
                const GtOut& o = g_gt_outs[static_cast<size_t>(pend)];
                uint64_t tok = 0;
                const int f = gt_fits_raw(o.look, 0, &tok);
                const double waited = g_now - g_gt_copies[i].pend_at;
                if (f == 1 && *why_not) {
                    if (waited > 5.0) {
                        gt_say("a copy of %s (ped %p): ours is in, but cannot go on now (%s) - left as it is", name, reinterpret_cast<void*>(g_gt_copies[i].ptr), why_not);
                        g_gt_copies[i].pend = -1;
                    }
                } else if (f == 1) {
                    std::pair<uint64_t, uint64_t> req{};
                    memcpy(&req.first, o.look, 8);
                    uint32_t k = 0;
                    memcpy(&k, o.look + 8, 4);
                    req.second = k;
                    const size_t pieces = o.want.size();
                    const vise::NativeHandle h = g_gt_copies[i].h;
                    g_gt_copies[i].pend = -1;
                    if (!cp.repair_row.empty()) {
                        auto requested=std::move(cp.repair_row);
                        cp.repair_row.clear();
                        if (gt_copy_skip(cp.ptr) || !g_copy_recovery.allowed() ||
                            capture(h)!=requested || gt_recover_display(who,requested)!=o.want) {
                            ++i;
                            continue;
                        }
                    }
                    const bool ok = apply_request(h, req);  // the gate sees it as the mod's own (nothing is added to the copies)
                    if (ok) {
                        g_gt_copies[i].cur = pend;
                        ++g_gt_copies[i].done;
                    }
                    gt_say("a copy of %s (ped %p): ours (%zu pieces) was in after %.2f s - on it=%d", name, reinterpret_cast<void*>(g_gt_copies[i].ptr), pieces, waited,
                           ok);
                } else if (f != -1 || waited > 5.0) {
                    gt_say("a copy of %s (ped %p): ours did not come in (%s) - left as it is", name, reinterpret_cast<void*>(g_gt_copies[i].ptr),
                           f == -1 ? "5 s" : f == 0 ? "no record" : f == -2 ? "token" : "fault");
                    g_gt_copies[i].pend = -1;
                }
            }
            ++i;
        }
    }
    // changed people of the world: gone ones forgotten, ours put on them once its files are in
    for (size_t i = 0; i < g_gt_people.size();) {
        GtPerson& gp = g_gt_people[i];
        bool keep = gt_ped_live(gp.ptr) && g_now - gp.seen < 900.0;
        vise::NativeHandle g{};
        if (keep) {
            g = entity_guid(gp.ptr);  // a person in a used slot of the pool: safe to ask
            keep = g.valid() && g.lo == gp.lo && exists(g);
        }
        if (!keep) {
            g_gt_people.erase(g_gt_people.begin() + static_cast<long>(i));
            continue;
        }
        if (gp.pend >= 0) {
            const int pend = gp.pend;
            const GtOut& o = g_gt_outs[static_cast<size_t>(pend)];
            uint64_t tok = 0;
            const int f = gt_fits_raw(o.look, 0, &tok);
            const double waited = g_now - gp.pend_at;
            const char* why_not = gt_person_why_not();
            if (f == 1 && *why_not) {
                if (waited > 5.0)
                    gp.pend = -1;
            } else if (f == 1) {
                std::pair<uint64_t, uint64_t> req{};
                memcpy(&req.first, o.look, 8);
                uint32_t k = 0;
                memcpy(&k, o.look + 8, 4);
                req.second = k;
                const size_t pieces = o.want.size();
                gp.pend = -1;
                const bool ok = apply_request(g, req);  // the gate sees it as the mod's own
                if (ok) {
                    gp.cur = pend;
                    ++gp.done;
                }
                if (const auto it = g_pg_seen.find(gp.ptr); it != g_pg_seen.end())
                    it->second.gate_at = g_now, it->second.dofs_until = g_now + 3.0;
                gt_say("a changed person (model %016llx, ped %p): the look in its clothes (%zu pieces) was in after %.2f s - on them=%d", static_cast<unsigned long long>(gp.model),
                       reinterpret_cast<void*>(gp.ptr), pieces, waited, ok);
            } else if (f != -1 || waited > 5.0) {
                gp.pend = -1;
                if (const auto it = g_pg_seen.find(gp.ptr); it != g_pg_seen.end())
                    it->second.defer = true;  // the tick dresses them
            }
        }
        ++i;
    }
    // Jason with a whole look: the person's model stays in memory, else the game refuses their pieces in our outfit
    if (g_who_played == PERSCHAR_JASON && ol_on() && g_ol.who == g_who_played)
        wd_hold_look(g_who_played);
    // people's own pieces in the played one's wardrobe set: their owners stay in memory all the while (the keeper asks
    // too, but not in a cutscene or while a look goes on - and the game refuses the piece in our outfit without them)
    if (!g_wear.empty() && g_who_played == (g_cc_who ? g_cc_who : PERSCHAR_LUCIA))
        wd_hold_set(g_wear);
    // the game's outfit read off the body: at the start, for a new character, after a load the gate saw nothing of
    // (what the game put on at the load is what the body shows before the mod touches it in this tick)
    {
        static uint32_t load_seen = 0;
        const uint32_t who = g_who_played;
        const bool fresh_load = load_seen != g_load_over_gen;
        load_seen = g_load_over_gen;
        const auto it = g_gt_game.find(who);
        const bool none = it == g_gt_game.end();
        static double retry_at = 0;
        static uint32_t last_player = 0;
        if (last_player != who || fresh_load) retry_at = 0;
        last_player = who;
        if (who && !g_cc.open && !g_subj.on && !shower_active(who) && g_now >= retry_at &&
            (none || (fresh_load && it->second.at < g_load_since)) && gt_who_of(real_player_ptr()) == who) {
            const auto me = player_ped();
            if (me.valid()) {
                retry_at = g_now + 0.75;
                auto cur = capture(me);
                const auto body = story_body::inspect(cur);
                // At a hot load the selected look is already equipped. It cannot
                // tell us which pieces came from the game. Only the script tick
                // may read the game's stored appearance and street outfit here.
                if (body.mixed(who) || (!story_body::own(who,body) && story_ok(who,cur)))
                    cur = orig_game_baseline(who);
                if (!cur.empty()) {
                    logf("dress gate: %s's starting game outfit verified (%zu pieces; %s)", who == PERSCHAR_JASON ? "Jason" : "Lucia", cur.size(),
                         none ? "a start" : "a load the gate saw nothing of");
                    gt_note_game(who, std::move(cur), false);
                }
            }
        }
    }
    // Not known which outfit of ours is on (the mod's machines dressed him last): what he should wear with the game's own
    // outfit is put together ahead once things are quiet, so the game's next re-dress is answered at once.
    if (g_gt_cur < 0 && g_gt_pend < 0 && g_now - g_gt_own_at > 1.5 && !g_cc.open && !g_subj.on) {
        static double next = 0;
        const uint32_t who = g_who_played;
        if (g_now >= next && gt_active(who) && !*gt_why_not(who) && gt_who_of(real_player_ptr()) == who) {
            next = g_now + 2.0;
            const auto w0 = gt_want(who, g_gt_game[who].pieces);
            if (!w0.empty() && w0.size() <= GT_MAX && story_ok(who, w0)) {
                int i = gt_out_find(w0);
                std::string why;
                if (i < 0)
                    i = gt_out_make(w0, &why);
                if (i >= 0) {
                    g_gt_cur = i;
                    auto& ready = g_gt_outs[static_cast<size_t>(i)];
                    ready.used = g_now;
                    ready.who = who;
                    gt_say("%s's outfit (%zu pieces) is kept ready for the game's next re-dress", who == PERSCHAR_JASON ? "Jason" : "Lucia", w0.size());
                } else
                    gt_say("%s's outfit could not be kept ready: %s", who == PERSCHAR_JASON ? "Jason" : "Lucia", why.c_str());
            }
        }
    }
    static double next_say = 0;
    if (g_now >= next_say) {
        next_say = g_now + 60.0;
        static uint32_t last[5] = {};
        const uint32_t now[5] = {g_gt_done, g_gt_left, g_gt_failed, g_gt_busy.load(), g_gt_faults.load()};
        if (memcmp(now, last, sizeof now)) {
            memcpy(last, now, sizeof now);
            logf("dress gate: so far %u outfits of the game's given the look, %u left as they were, %u could not be made, %u while the mod's tick ran (%u more waited for it, %u put right from the tick, %u of their notes not the newest), %u faults; %u of the mod's own seen; %u calls in all",
                 now[0], now[1], now[2], now[3], g_gt_waited, g_gt_me_put, g_gt_miss_old, now[4], g_gt_own_seen.load(), g_gt_calls.load());
        }
    }
}
void gt_shutdown()
{
    gt_hook_detach();
    g_gt_on = false;
    if (cvl_game_thread())  // the game's lock needs one of its own threads
        for (const auto& o : g_gt_outs)
            gt_release_raw(o.state);
    else if (!g_gt_outs.empty())
        logf("dress gate: %zu outfits of ours left to the game at unload (not on one of the game's threads)", g_gt_outs.size());
    g_companion_actors.clear();
    g_gt_outs.clear();
    g_gt_cur = g_gt_pend = -1;
    g_story_ready = {};
    g_gt_copies.clear();
    g_gt_people.clear();
    g_pg_n.store(0);  // the gate's quick test finds nobody from here on
}
