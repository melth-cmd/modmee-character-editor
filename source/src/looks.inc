// ------------------------------------------------------------------------------------------------
// Direct look apply: take one of a person's looks from the game's own look list, load its outfit,
// then hand that look record to the game's dress routine for the current player ped.
//
// No hidden copy and no Protagonist Swap LOAD_LOOK: the outfit is requested the same way the
// native "Become someone" path requests it, so the record's files are in memory. Keys:
//   look_mode=1, look_source=<model hash>, look_index=<n>   (enabled must be 0)
// ------------------------------------------------------------------------------------------------
#include <algorithm>
#include <cstring>

namespace {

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

void looks_tick()
{
    static uint64_t last_source = 0;
    static int last_index = -1;
    static int attempts = 0;
    static double retry_at = 0;
    static uint16_t wear_word = 0;
    static uint32_t wear_id = INVALID_MODEL_ID;
    static uint64_t said_missing = 0;
    static uint8_t look[16] = {};

    if (g_cfg.look_mode != 1) {
        last_source = 0, last_index = -1, attempts = 0, retry_at = 0;
        return;
    }
    if (g_cfg.enabled) {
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
        if (said_missing != g_cfg.look_source) {
            said_missing = g_cfg.look_source;
            logf("look: %016llx is not a model this game knows", (unsigned long long)g_cfg.look_source);
        }
        return;
    }
    const auto outfits = model_outfits(g_cfg.look_source);
    if (outfits.empty()) {
        if (said_missing != g_cfg.look_source) {
            said_missing = g_cfg.look_source;
            logf("look: %016llx (id %06x) has no outfits", (unsigned long long)g_cfg.look_source, source_id);
        }
        return;
    }
    const int index = std::clamp(g_cfg.look_index, 0, static_cast<int>(outfits.size()) - 1);
    const uint32_t kit = outfits[index].first;
    const uint32_t source_number = source_id & 0x3FFFFFu;  // NO_MODEL, as Protagonist Swap's lookup
    IdOut oid{};
    if (!model_outfit_id(source_id, kit, oid)) {
        if (said_missing != g_cfg.look_source) {
            said_missing = g_cfg.look_source;
            logf("look: no outfit id for model %06x kit %08x", source_id, kit);
        }
        return;
    }
    // Load the outfit's files and keep the request held; the dress routine needs the record.
    if (wear_id != source_id || !wear_word) {
        wear_word = request_model_wearing(source_id, oid);
        wear_id = source_id;
        logf("look: requested %016llx id %06x wearing %08x (index %d), request word %04x", (unsigned long long)g_cfg.look_source, source_id, kit,
             index, wear_word);
    }
    if (!model_outfit_loaded(source_id, oid)) {
        static double last_wait_log = 0;
        if (g_now - last_wait_log > 2.0) {
            last_wait_log = g_now;
            logf("look: waiting for outfit %08x to load", kit);
        }
        return;
    }
    look_default(source_number, static_cast<uint32_t>(index), look);
    const uint32_t look_id = look_u32(look);
    const uint32_t look_filed = look_u32(look + 4);
    const uint32_t look_kind = look_u32(look + 8);
    if (look_id == 0) {
        logf("look: index %d kit %08x -> no look", index, kit);
        return;
    }
    const bool changed = g_cfg.look_source != last_source || index != last_index;
    if (changed) {
        last_source = g_cfg.look_source;
        last_index = index;
        attempts = 0;
        retry_at = 0;
        logf("look: index %d kit %08x -> id %08x filed %08x kind %08x (outfit loaded)", index, kit, look_id, look_filed, look_kind);
    }
    if (!changed && (attempts == 0 || attempts >= 5 || g_now < retry_at))
        return;
    uintptr_t record = 0;
    logf("look: dress start index %d id %08x", index, look_id);
    const bool taken = look_dress(look, &record);
    logf("look: dress done %s (record %p)", taken ? "taken" : "refused", reinterpret_cast<void*>(record));
    if (taken) {
        attempts = 0;
        retry_at = 0;
    } else {
        ++attempts;
        retry_at = g_now + 1.0;
    }
}

}  // namespace
