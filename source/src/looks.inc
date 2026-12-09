// ------------------------------------------------------------------------------------------------
// Direct look apply: take one of a person's looks from the game's own look list, load its outfit,
// then hand that look record to the game's dress routine for the current player ped.
//
// No hidden copy and no Protagonist Swap LOAD_LOOK: the outfit is requested the same way the
// native "Become someone" path requests it, so the record's files are in memory. Keys:
//   look_mode=1, look_source=<model hash>, look_index=<n>   (enabled must be 0)
// ------------------------------------------------------------------------------------------------
#include <algorithm>
#include <atomic>
#include <cstring>

namespace {

uint64_t lk_source = 0;
int lk_index = -1;
int lk_attempts = 0;
double lk_retry_at = 0;
double lk_capture_at = 0;
double lk_check_at = 0;
bool lk_capture_look = false;  // wait for a just-dressed look to be visible before capturing it
int lk_capture_tries = 0;
bool lk_have = false;
std::vector<Item> lk_items;   // what to keep on (the look with skip/add/glasses applied)
std::vector<Item> lk_full;    // the whole look as it first went on
std::vector<Item> lk_own_items;  // the character's own outfit + appearance, saved before the look went on
bool lk_own_valid = false;
bool lk_need_own = true;         // capture it before the next direct dress (start, after a load)
uint16_t lk_wear_word = 0;
uint32_t lk_wear_id = INVALID_MODEL_ID;
uint64_t lk_said_missing = 0;
uint8_t lk_look[16] = {};
std::atomic<int> lk_pick{-1};

struct LookMenuState {
    const lk_ext_v1* ext = nullptr;
    lk_handle_t page = 0;
    bool built = false;
    uint64_t model = 0;
};
LookMenuState lk_menu;

void VISE_CALL look_pick_action(void* user) { lk_pick.store(static_cast<int>(reinterpret_cast<intptr_t>(user))); }

void looks_menu_shutdown()
{
    if (lk_menu.ext && lk_menu.page)
        lk_menu.ext->unregister_submenu(lk_menu.page);
    lk_menu = LookMenuState{};
}

// One page with a row per look of the configured person. Clicking a row sets look_index and
// lets the direct path put that look on; the list is rebuilt when the person changes.
void looks_menu()
{
    if (!g_cfg.look_source)
        return;
    if (lk_menu.built && lk_menu.model == g_cfg.look_source)
        return;
    looks_menu_shutdown();
    const lk_ext_v1* e = lk_find();
    if (!e || !e->register_action)
        return;
    const auto outfits = model_outfits(g_cfg.look_source);
    if (outfits.empty())
        return;
    if (e->register_submenu("modmee_looks", "Modmee: Looks", "One of this person's looks, put on directly and held.", &lk_menu.page) != VISE_OK)
        return;
    lk_menu.ext = e;
    lk_menu.model = g_cfg.look_source;
    lk_menu.built = true;
    for (size_t i = 0; i < outfits.size(); ++i) {
        char label[40], desc[96];
        std::snprintf(label, sizeof label, "Look %zu", i);
        std::snprintf(desc, sizeof desc, "%08x - this person's look %zu", outfits[i].first, i);
        lk_handle_t row = 0;
        e->register_action("modmee_looks", label, desc, &look_pick_action, reinterpret_cast<void*>(static_cast<intptr_t>(i)), &row);
    }
    logf("look menu: %zu looks of %016llx are in the menu (Modmee: Looks)", outfits.size(), (unsigned long long)g_cfg.look_source);
}

// The game's default-look routine fills the 12-byte look (id, filed, kind) of a model's look.
void look_default(uint32_t model_number, uint32_t index, uint8_t* out)
{
    auto f = reinterpret_cast<void (*)(uint8_t*, uint32_t, uint32_t)>(g_base + 0x05b56080);
    f(out, model_number, index);
}

uint32_t look_u32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

// Dress the current player ped in a look record (outfit_record_of + dress, as Protagonist Swap does).
bool look_dress(const uint8_t* look, uintptr_t* record_out = nullptr)
{
    if (!g_base)
        return false;
    const uintptr_t player = player_ptr();
    if (!player)
        return false;
    auto record_of = reinterpret_cast<uint64_t (*)(const uint8_t*)>(g_base + 0x02778940);
    const uintptr_t record = static_cast<uintptr_t>(record_of(look));
    if (record_out)
        *record_out = record;
    if (record < 0x10000)
        return false;
    uint64_t token = 0;
    if (!rd(record + 0x3d8, token))
        return false;
    auto dress = reinterpret_cast<uint8_t (*)(uintptr_t, const uint8_t*, uint8_t, uint64_t, const uint8_t*, const uint8_t*)>(
        g_base + 0x019e4e60);
    uint8_t blocks[2][32] = {};
    return dress(player, look, 2, token, blocks[0], blocks[1]) != 0;
}

void look_forget()
{
    lk_source = 0;
    lk_index = -1;
    lk_attempts = 0;
    lk_retry_at = 0;
    lk_capture_at = 0;
    lk_check_at = 0;
    lk_capture_look = false;
    lk_have = false;
    lk_items.clear();
}

// The full outfit of a ped: the outfit collection plus its appearance items (hair, make-up, ...).
std::vector<Item> look_capture_full(vise::NativeHandle ped)
{
    std::vector<Item> all;
    uint32_t c = coll_new();
    if (coll_valid(c)) {
        if (coll_capture(c, ped))
            all = coll_items(c);
        coll_release(c);
    }
    c = coll_new();
    if (coll_valid(c)) {
        if (coll_capture_appearance(c, ped)) {
            const auto app = coll_items(c);
            for (const auto& i : app)
                if (!contains(all, i.h))
                    all.push_back(i);
        }
        coll_release(c);
    }
    return all;
}

bool look_same_items(const std::vector<Item>& a, const std::vector<Item>& b)
{
    if (a.size() != b.size())
        return false;
    for (const auto& i : a)
        if (!contains(b, i.h))
            return false;
    return true;
}

// The look plus the piece options Modmee already has: skip=, add=, glasses, body meshes, noise.
std::vector<Item> look_want()
{
    std::vector<Item> w;
    for (const auto& i : lk_full) {
        if (g_cfg.skip.count(i.h))
            continue;
        if (!g_cfg.glasses && i.h == SRC_GLASSES)
            continue;
        if (g_cfg.skip_noise && i.h == SRC_NOISE_LAYER)
            continue;
        if (is_body_mesh(i.h) && !g_cfg.body_meshes)
            continue;
        w.push_back(i);
    }
    for (const auto& i : g_cfg.add)
        if (!contains(w, i.h))
            w.push_back(i);
    return w;
}

void look_apply_kept()
{
    lk_items = look_want();
    lk_have = !lk_items.empty();
    lk_check_at = g_now + 1.0;
    if (!lk_items.empty())
        dress(player_ped(), lk_items, "look: custom");
}

// A known item (the user's A/B labels), else the category the game's own tables give it.
const char* look_known_name(uint32_t h)
{
    switch (h) {
    case 0x25F7F467: return "arm bracelet";
    case 0x614A8CEF: return "fake nails";
    case 0x96BE1377: return "necklace/choker";
    case 0xC679FDE8: return "shorts";
    case 0x4D156356: return "fake lashes";
    case 0x1E21FAA6: return "hair style";
    case 0x740E5646: return "sunglasses";
    case 0x2BEF8F94: return "shoes";
    case 0x0E906361: return "torso";
    case 0x322B75C7: return "legs";
    case 0xD8E95667: return "eyes";
    case 0xE76EE9CC: return "head";
    case 0x9A20772D: return "teeth";
    case 0xB233FC57: return "eyebrow liner";
    case 0x85DE0416: return "freckles/moles";
    case 0x9349B1D7: return "lower-body tattoos";
    case 0x56C8472F: return "upper-body tattoos";
    default: return nullptr;
    }
}

// The game's live outfit catalog: each entry carries the slot/tag hash of the part it goes on
// (eyewear, hats, jewelry, pants, ...). Ported from VISE's scarlett_runtime (MIT; ACDevkit/
// Kerosene wardrobe data). Only readability-checked reads; built once.
struct LookRawOutfitCatalog {
    uintptr_t vtable;
    uint32_t capacity;
    uint32_t count;
    uintptr_t dense_array;
    uint32_t swiss_groups_n;
    uint32_t pad1c;
    uintptr_t swiss_groups;
    uint8_t is_ready;
    uint8_t pad29[7];
};
static_assert(sizeof(LookRawOutfitCatalog) == 0x30u);

const std::unordered_map<uint32_t, uint32_t>& look_live_tags()
{
    static std::unordered_map<uint32_t, uint32_t> map;
    static bool built = false;
    if (built)
        return map;
    built = true;
    if (!g_base)
        return map;
    uint32_t count = 0;
    uintptr_t ptr = 0;
    if (!rd(g_base + 0x0AB566BCu, count) || count == 0 || count > 4)
        return map;
    if (!rd(g_base + 0x0AB566C0u, ptr) || ptr < 0x10000)
        return map;
    for (uint32_t body = 0; body < count; ++body) {
        LookRawOutfitCatalog cat{};
        if (!safe_read(ptr + static_cast<uintptr_t>(body) * sizeof cat, &cat, sizeof cat))
            continue;
        if (cat.is_ready != 1u || cat.swiss_groups < 0x10000u || cat.swiss_groups_n == 0u || cat.swiss_groups_n > 65536u ||
            cat.dense_array < 0x10000u || cat.count == 0u)
            continue;
        for (uint32_t g = 0; g < cat.swiss_groups_n; ++g) {
            const uintptr_t grp = cat.swiss_groups + static_cast<uintptr_t>(g) * 0xD0u;
            uint8_t ctrl[16]{};
            if (!safe_read(grp, ctrl, sizeof ctrl))
                break;
            for (size_t s = 0; s < 16; ++s) {
                if (ctrl[s] >= 0x80u)
                    continue;
                uint32_t pair[2]{};
                if (!safe_read(grp + 0x10u + s * 12u, pair, sizeof pair))
                    continue;
                const uint32_t h = pair[0];
                const uint32_t idx = pair[1];
                if (h == 0u || idx >= cat.count)
                    continue;
                uint32_t tag = 0;
                if (rd(cat.dense_array + static_cast<uintptr_t>(idx) * 0x58u + 0x18u, tag) && tag != 0u)
                    map.emplace(h, tag);
            }
        }
    }
    logf("look: live outfit catalog: %zu item slot tags", map.size());
    return map;
}

const char* look_tag_name(uint32_t tag)
{
    static const std::pair<uint32_t, const char*> kTags[] = {
        {vise::game::joaat32("eyewear"), "Eyewear"},
        {vise::game::joaat32("hats"), "Hat/Headwear"},
        {vise::game::joaat32("masks"), "Mask"},
        {vise::game::joaat32("shirts"), "Shirt"},
        {vise::game::joaat32("shirts_full"), "Full Shirt"},
        {vise::game::joaat32("coats"), "Coat"},
        {vise::game::joaat32("pants"), "Pants"},
        {vise::game::joaat32("boots"), "Boots"},
        {vise::game::joaat32("shoes"), "Shoes"},
        {vise::game::joaat32("accessories"), "Accessories"},
        {vise::game::joaat32("jewelry"), "Jewelry"},
        {vise::game::joaat32("bags"), "Bag"},
        {vise::game::joaat32("gloves"), "Gloves"},
        {vise::game::joaat32("outfits"), "Outfit"},
        {vise::game::joaat32("dresses"), "Dress"},
        {vise::game::joaat32("skirts"), "Skirt"},
    };
    for (const auto& t : kTags)
        if (t.first == tag)
            return t.second;
    return nullptr;
}

const char* look_category_name(uint32_t h)
{
    const int sub = appear_sub(h);
    if (sub >= 0 && sub < 46)
        return zt::APPEAR_SUB_NAME[sub];
    const auto& tags = look_live_tags();
    if (const auto it = tags.find(h); it != tags.end()) {
        if (const char* part = look_tag_name(it->second))
            return part;
    }
    if (in(zt::HEADS, h)) return "head";
    if (in(zt::BODY_UPPER, h)) return "torso";
    if (in(zt::BODY_LOWER, h)) return "legs";
    if (in(zt::CLOTHING, h)) return "clothing";
    if (in(zt::WARDROBE, h)) return "wardrobe";
    if (in(zt::BOTTOMS, h)) return "bottoms";
    if (in(zt::PUBIC, h)) return "pubic";
    if (in(zt::BARE_LAYERS, h)) return "bare layer";
    return "other";
}

void look_piece_label(uint32_t h, char* out, size_t n)
{
    const char* k = look_known_name(h);
    const char* part = look_category_name(h);
    const bool useful_part = part && std::strcmp(part, "other") != 0 && std::strcmp(part, "wardrobe") != 0 && std::strcmp(part, "clothing") != 0;
    if (k && useful_part)
        std::snprintf(out, n, "%s · %s (%08x)", part, k, h);
    else if (k)
        std::snprintf(out, n, "%s (%08x)", k, h);
    else
        std::snprintf(out, n, "%08x  %s", h, part);
}

// A one-argument item-database call, guarded so a wrong signature cannot take the game down.
uint32_t look_call_item1(uint64_t hash, uint32_t arg, bool& ok)
{
    uint32_t out = 0;
    ok = false;
    __try {
        vise::NativeCall nc{};
        nc.push_u32(arg);
        if (call(hash, nc)) {
            out = static_cast<uint32_t>(nc.return_u64());
            ok = true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    return out;
}

// Experimental: ask the game's item database for the item's info (name/category/parent/
// slots). Guarded by SEH; enabled with look_dump=1. The output buffer is logged as u32s so
// the name field can be picked out and matched to the catalog names.
void look_probe_item_info()
{
    if (!g_cfg.look_dump || lk_full.empty())
        return;
    static bool done = false;
    if (done)
        return;
    done = true;
    const uint32_t h = lk_full[0].h;
    static uint8_t buf[0x200];
    std::memset(buf, 0, sizeof buf);
    bool ok = false, raised = false;
    __try {
        vise::NativeCall nc{};
        nc.push_u32(h);
        nc.push_u64(reinterpret_cast<uint64_t>(buf));
        nc.push_i32(static_cast<int32_t>(sizeof buf));
        ok = call(0x4023EC4D016F5443ULL, nc) && nc.return_bool();  // ITEMDATABASE_FILLOUT_ITEM_INFO
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        raised = true;
    }
    logf("look probe: item %08x FILLOUT_ITEM_INFO ok=%d raised=%d", h, ok ? 1 : 0, raised ? 1 : 0);

    // Kit/item -> parent item key and category key. One argument each, guarded.
    bool p_ok = false, c_ok = false;
    const uint32_t parent = look_call_item1(0xE3D22B2FE484F784ULL, h, p_ok);  // _GET_ITEM_PARENT_KEY
    const uint32_t cat = look_call_item1(0x84DF289BC5755C43ULL, h, c_ok);     // _GET_ITEM_CATEGORY
    logf("look probe: item %08x parentKey=%08x ok=%d category=%08x ok=%d", h, parent, p_ok ? 1 : 0, cat, c_ok ? 1 : 0);

    if (raised)
        return;
    char line[700];
    int pos = 0;
    for (int i = 0; i < 64 && pos < 620; ++i) {
        uint32_t v = 0;
        std::memcpy(&v, buf + i * 4, 4);
        pos += std::snprintf(line + pos, sizeof line - pos, "%08x ", v);
    }
    logf("look probe: %s", line);
}

int looks_piece_count() { return static_cast<int>(lk_full.size()); }
uint32_t looks_piece_hash(int i) { return i >= 0 && i < static_cast<int>(lk_full.size()) ? lk_full[i].h : 0; }
bool looks_piece_skipped(int i) { return i >= 0 && i < static_cast<int>(lk_full.size()) && g_cfg.skip.count(lk_full[i].h) != 0; }

// A piece clicked on the Looks page: leave it out of the look, or put it back.
void looks_toggle_piece(int i)
{
    if (i < 0 || i >= static_cast<int>(lk_full.size()))
        return;
    const uint32_t h = lk_full[i].h;
    if (g_cfg.skip.count(h))
        g_cfg.skip.erase(h);
    else
        g_cfg.skip.insert(h);
    std::string s;
    for (uint32_t x : g_cfg.skip) {
        char b[16];
        std::snprintf(b, sizeof b, "%08x,", x);
        s += b;
    }
    ini_set("skip", s);
    logf("look: piece %08x %s", h, g_cfg.skip.count(h) ? "left out" : "back in");
    look_apply_kept();
}

// A load tears the ped's clothes away and drops the outfit request: apply the look again after it.
void looks_load_cancel()
{
    look_forget();
    lk_wear_word = 0;
    lk_wear_id = INVALID_MODEL_ID;
    lk_own_valid = false;
    lk_own_items.clear();
    lk_need_own = true;  // the loaded save's own outfit is captured before the look goes on again
}

// A look picked in the F5 panel: set the direct path to this person/look and make it re-apply.
void looks_pick(int index, uint64_t source)
{
    char b[16];
    std::snprintf(b, sizeof b, "%d", index);
    if (source) {
        char h[24];
        std::snprintf(h, sizeof h, "%016llx", (unsigned long long)source);
        ini_set("look_source", h);
        g_cfg.look_source = source;
    }
    ini_set("look_mode", "1");
    ini_set("enabled", "0");
    ini_set("look_index", b);
    g_cfg.look_mode = 1;
    g_cfg.enabled = false;
    g_cfg.look_index = index;
    look_forget();
    lk_wear_word = 0;
    lk_wear_id = INVALID_MODEL_ID;
    logf("look: picked index %d of %016llx", index, (unsigned long long)g_cfg.look_source);
}

// The Looks page's "own look": stop the direct look and put the character's own outfit and
// appearance back from the snapshot taken before the look went on.
void looks_off()
{
    ini_set("look_mode", "0");
    g_cfg.look_mode = 0;
    g_cfg.enabled = false;
    g_was_enabled = false;  // the base's own-look path would keep pieces of the look (wearables)
    look_forget();
    lk_wear_word = 0;
    lk_wear_id = INVALID_MODEL_ID;
    if (lk_own_valid && !lk_own_items.empty()) {
        dress(player_ped(), lk_own_items, "look: own look");
        logf("look: off - the character's own look is put back (%zu items)", lk_own_items.size());
    } else {
        logf("look: off - no own look was saved yet");
    }
}

void looks_tick()
{
    looks_menu();
    if (const int p = lk_pick.exchange(-1); p >= 0) {
        char b[16];
        std::snprintf(b, sizeof b, "%d", p);
        ini_set("look_mode", "1");
        ini_set("enabled", "0");
        ini_set("look_index", b);
        g_cfg.look_mode = 1;
        g_cfg.enabled = false;
        g_cfg.look_index = p;
        look_forget();
        lk_wear_word = 0;
        lk_wear_id = INVALID_MODEL_ID;
        logf("look: menu picked index %d", p);
    }
    if (g_cfg.look_mode != 1) {
        look_forget();
        return;
    }
    if (g_cfg.enabled) {
        look_forget();  // the native person path owns the look now; re-apply when it lets go
        static bool said = false;
        if (!said) {
            said = true;
            logf("look: look_mode is on but enabled is also on - the person look wins; set enabled=0");
        }
        return;
    }
    if (!g_cfg.look_source)
        return;
    if (!g_who_played)
        return;  // wait for the game to say who is played
    const uint32_t source_id = model_id_of(g_cfg.look_source);
    if (source_id == INVALID_MODEL_ID) {
        if (lk_said_missing != g_cfg.look_source) {
            lk_said_missing = g_cfg.look_source;
            logf("look: %016llx is not a model this game knows", (unsigned long long)g_cfg.look_source);
        }
        return;
    }
    const auto outfits = model_outfits(g_cfg.look_source);
    if (outfits.empty()) {
        if (lk_said_missing != g_cfg.look_source) {
            lk_said_missing = g_cfg.look_source;
            logf("look: %016llx (id %06x) has no outfits", (unsigned long long)g_cfg.look_source, source_id);
        }
        return;
    }
    const int index = std::clamp(g_cfg.look_index, 0, static_cast<int>(outfits.size()) - 1);
    const uint32_t kit = outfits[index].first;
    const uint32_t source_number = source_id & 0x3FFFFFu;  // NO_MODEL, as Protagonist Swap's lookup
    IdOut oid{};
    if (!model_outfit_id(source_id, kit, oid)) {
        if (lk_said_missing != g_cfg.look_source) {
            lk_said_missing = g_cfg.look_source;
            logf("look: no outfit id for model %06x kit %08x", source_id, kit);
        }
        return;
    }
    // Load the outfit's files and keep the request held; the dress routine needs the record.
    if (lk_wear_id != source_id || !lk_wear_word) {
        lk_wear_word = request_model_wearing(source_id, oid);
        lk_wear_id = source_id;
        logf("look: requested %016llx id %06x wearing %08x (index %d), request word %04x", (unsigned long long)g_cfg.look_source, source_id, kit,
             index, lk_wear_word);
    }
    if (!model_outfit_loaded(source_id, oid)) {
        static double last_wait_log = 0;
        if (g_now - last_wait_log > 2.0) {
            last_wait_log = g_now;
            logf("look: waiting for outfit %08x to load", kit);
        }
        return;
    }
    look_default(source_number, static_cast<uint32_t>(index), lk_look);
    const uint32_t look_id = look_u32(lk_look);
    const uint32_t look_filed = look_u32(lk_look + 4);
    const uint32_t look_kind = look_u32(lk_look + 8);
    if (look_id == 0) {
        logf("look: index %d kit %08x -> no look", index, kit);
        return;
    }
    const bool changed = g_cfg.look_source != lk_source || index != lk_index;
    if (changed) {
        lk_source = g_cfg.look_source;
        lk_index = index;
        lk_attempts = 0;
        lk_retry_at = 0;
        lk_check_at = 0;
        lk_have = false;
        lk_items.clear();
        lk_full.clear();
        logf("look: index %d kit %08x -> id %08x filed %08x kind %08x (outfit loaded)", index, kit, look_id, look_filed, look_kind);
    }
    // The direct dress takes a frame or two to show. Capture the look only once it differs from the
    // character's own snapshot, otherwise a stale capture makes the hold enforce the own look.
    if (lk_capture_look && g_now >= lk_capture_at) {
        const auto full = look_capture_full(player_ped());
        if (!full.empty() && !look_same_items(full, lk_own_items)) {
            lk_full = full;
            lk_items = look_want();
            lk_have = !lk_items.empty();
            lk_capture_look = false;
            lk_check_at = g_now + 0.5;
            logf("look: applied %zu items: %s", lk_full.size(), dump(lk_full).c_str());
            look_probe_item_info();
            if (!look_same_items(lk_full, lk_items)) {
                logf("look: keeping %zu items (skip/add/glasses) - dressing that list", lk_items.size());
                dress(player_ped(), lk_items, "look: custom");
                lk_check_at = g_now + 1.0;
            }
        } else {
            ++lk_capture_tries;
            if (lk_capture_tries > 15) {
                lk_capture_look = false;
                logf("look: the dress did not show on the ped - not holding it");
            } else
                lk_capture_at = g_now + 0.2;
        }
    }
    // Check the kept item list every half second; only a real difference triggers a dress, so the
    // look does not flicker while it is on. A skipped piece that the game put back also counts.
    bool force = false;
    if (lk_have && g_now >= lk_check_at) {
        lk_check_at = g_now + 0.5;
        const auto now = look_capture_full(player_ped());
        int missing = 0, extra = 0;
        for (const auto& w : lk_items)
            if (!contains(now, w.h))
                ++missing;
        for (const auto& n : now)
            if (contains(lk_full, n.h) && !contains(lk_items, n.h))
                ++extra;
        if (missing > 0 || extra > 0) {
            force = true;
            logf("look: the game changed the look (%d missing, %d left out) - putting it back", missing, extra);
        }
    }
    if (!changed && !force && (lk_attempts == 0 || lk_attempts >= 5 || g_now < lk_retry_at))
        return;
    if (lk_need_own) {
        lk_own_items = look_capture_full(player_ped());
        lk_own_valid = !lk_own_items.empty();
        lk_need_own = false;
        logf("look: saved the character's own %zu items (outfit and appearance) to put back later", lk_own_items.size());
    }
    if (force && !changed && !lk_items.empty()) {
        // Put the item list back: this is what carries skip/add/glasses to a look already worn.
        logf("look: putting the %zu kept items back", lk_items.size());
        const bool ok = dress(player_ped(), lk_items, "look: hold");
        lk_check_at = g_now + 1.0;
        if (ok) {
            lk_attempts = 0;
            lk_retry_at = 0;
        } else {
            ++lk_attempts;
            lk_retry_at = g_now + 1.0;
        }
        return;
    }
    uintptr_t record = 0;
    logf("look: dress start index %d id %08x", index, look_id);
    const bool taken = look_dress(lk_look, &record);
    logf("look: dress done %s (record %p)", taken ? "taken" : "refused", reinterpret_cast<void*>(record));
    if (taken) {
        lk_attempts = 0;
        lk_retry_at = 0;
        lk_capture_look = true;
        lk_capture_at = g_now + 0.2;
        lk_capture_tries = 0;
        lk_have = false;
        lk_full.clear();
        lk_items.clear();
    } else {
        ++lk_attempts;
        lk_retry_at = g_now + 1.0;
    }
}

}  // namespace
