// ------------------------------------------------------------------------------------------------
// Phase 1 look spike: apply one of another person's looks directly (the engine from Protagonist
// Swap's wears.rs). No UI yet: look_mode/look_source/look_index in modmee.ini.
//
// The game's "outfit" list is the character's look list; model_outfits/model_outfit_id already
// give the 12-byte look (id/filed/kind). This file adds:
//   - the composer, to read a look's pieces and later to compose custom looks;
//   - ask_files + dress_player, the routines that put the look on the player;
//   - a dump of every look of a person (modmee_looks_<model>.txt);
//   - a tick that applies look_index once per selection, with a short retry.
// ------------------------------------------------------------------------------------------------
#include <cwchar>
#include <cstring>

namespace {

struct LookComposer {
    void (*alloc)(uint32_t*, uint8_t*, uint8_t);
    void (*release)(uint32_t);
    void (*clear)(uint32_t);
    uint8_t (*add_look)(uint32_t, const uint8_t*, uint8_t, uint32_t);
    uint64_t (*get)(uint32_t);
    void (*lock)(uintptr_t);
    void (*unlock)(uintptr_t);
    uintptr_t the_lock;
};

LookComposer look_composer()
{
    return LookComposer{
        reinterpret_cast<void (*)(uint32_t*, uint8_t*, uint8_t)>(g_base + 0x01ad8d40),
        reinterpret_cast<void (*)(uint32_t)>(g_base + 0x01ad8a70),
        reinterpret_cast<void (*)(uint32_t)>(g_base + 0x027750b0),
        reinterpret_cast<uint8_t (*)(uint32_t, const uint8_t*, uint8_t, uint32_t)>(g_base + 0x02775560),
        reinterpret_cast<uint64_t (*)(uint32_t)>(g_base + 0x02772490),
        reinterpret_cast<void (*)(uintptr_t)>(g_base + 0x00004b40),
        reinterpret_cast<void (*)(uintptr_t)>(g_base + 0x04d9dab0),
        g_base + 0x07895ab8,
    };
}

// The pieces of a look, read through the game's composer. False: the look could not be read.
bool look_read_pieces(const uint8_t* look, std::vector<Item>& pieces)
{
    if (!g_base)
        return false;
    LookComposer c = look_composer();
    uint32_t state = 0;
    uint8_t reused = 0;
    bool ok = false;
    c.lock(c.the_lock);
    c.alloc(&state, &reused, 1);
    if (state != 0 && state != 0xFFFFFFFFu) {
        c.clear(state);
        c.add_look(state, look, 0, 0);
        const uintptr_t entry = static_cast<uintptr_t>(c.get(state));
        uint32_t count = 0;
        uintptr_t pairs = 0;
        if (entry >= 0x10000 && rd(entry + 0x4c, count) && count <= 128 && rd(entry + 0x50, pairs)) {
            if (count == 0) {
                ok = true;
            } else if (pairs) {
                pieces.resize(count);
                ok = safe_read(pairs, pieces.data(), count * sizeof(Item));
                if (!ok)
                    pieces.clear();
            }
        }
        c.clear(state);
        c.release(state);
    }
    c.unlock(c.the_lock);
    return ok;
}

std::string look_piece_text(const std::vector<Item>& pieces)
{
    std::string s;
    char b[24];
    for (const Item& p : pieces) {
        std::snprintf(b, sizeof b, "%08x:%08x ", p.h, p.v);
        s += b;
    }
    return s;
}

// The look bytes, not the outfit request IdOut: model_outfit_id's third word is the
// request kind (ff030404), while the look's own kind is ff010404.  The game's default-look
// routine takes the model number (id & NO_MODEL, as Protagonist Swap's lookup does).
uint32_t look_model_number(uint32_t id)
{
    return id & 0x3FFFFFu;  // NO_MODEL, from wears.rs
}

void look_default(uint32_t model_number, uint32_t index, uint8_t* out)
{
    if (!g_base)
        return;
    auto f = reinterpret_cast<void (*)(uint8_t*, uint32_t, uint32_t)>(g_base + 0x05b56080);
    f(out, model_number, index);
}

// The game's own routines that take a look and dress the player in it (from wears.rs).
void look_ask_files(uint32_t model, const uint8_t* look)
{
    if (!g_base)
        return;
    auto load = reinterpret_cast<void (*)(uint8_t*, uint32_t, const uint8_t*, uint8_t)>(g_base + 0x05bafa20);
    // The game keeps the output buffer; a stack buffer dangles after the call and crashes.
    static uint8_t out[0x40];
    std::memset(out, 0, sizeof out);
    load(out, model, look, 1);
}

bool look_dress(const uint8_t* look)
{
    if (!g_base)
        return false;
    const uintptr_t player = player_ptr();
    if (!player)
        return false;
    auto record_of = reinterpret_cast<uint64_t (*)(const uint8_t*)>(g_base + 0x02778940);
    const uintptr_t record = static_cast<uintptr_t>(record_of(look));
    if (record < 0x10000)
        return false;
    uint64_t token = 0;
    if (!rd(record + 0x3d8, token))
        return false;
    auto dress = reinterpret_cast<uint8_t (*)(uintptr_t, const uint8_t*, uint8_t, uint64_t, const uint8_t*, const uint8_t*)>(g_base + 0x019e4e60);
    uint8_t blocks[2][32] = {};
    return dress(player, look, 2, token, blocks[0], blocks[1]) != 0;
}

// Writes every look of a person to modmee_looks_<model>.txt and logs the same lines.
void look_dump_source(uint64_t source, uint32_t lead_model_number)
{
    const uint32_t source_id = model_id_of(source);
    if (source_id == INVALID_MODEL_ID) {
        logf("look dump: model %016llx is not a model this game knows", (unsigned long long)source);
        return;
    }
    const auto outfits = model_outfits(source);
    if (outfits.empty()) {
        logf("look dump: model %016llx (id %06x) has no outfits", (unsigned long long)source, source_id);
        return;
    }
    wchar_t hex[17] = {};
    std::swprintf(hex, 17, L"%016llx", (unsigned long long)source);
    const std::filesystem::path file = g_dir / (std::wstring(L"modmee_looks_") + hex + L".txt");
    FILE* f = _wfopen(file.c_str(), L"wb");
    if (f)
        std::fprintf(f, "# model %016llx id %06x, %zu outfits\n", (unsigned long long)source, source_id, outfits.size());
    logf("look dump: model %016llx id %06x, %zu outfits -> %ls", (unsigned long long)source, source_id, outfits.size(), file.c_str());
    const uint32_t source_number = look_model_number(source_id);
    for (size_t i = 0; i < outfits.size(); ++i) {
        uint8_t look[16] = {};
        logf("look dump: %zu default-look start model=%06x", i, source_number);
        look_default(source_number, static_cast<uint32_t>(i), look);
        logf("look dump: %zu default-look done", i);
        const uint32_t id = static_cast<uint32_t>(look[0]) | (static_cast<uint32_t>(look[1]) << 8) | (static_cast<uint32_t>(look[2]) << 16) | (static_cast<uint32_t>(look[3]) << 24);
        const uint32_t filed = static_cast<uint32_t>(look[4]) | (static_cast<uint32_t>(look[5]) << 8) | (static_cast<uint32_t>(look[6]) << 16) | (static_cast<uint32_t>(look[7]) << 24);
        const uint32_t kind = static_cast<uint32_t>(look[8]) | (static_cast<uint32_t>(look[9]) << 8) | (static_cast<uint32_t>(look[10]) << 16) | (static_cast<uint32_t>(look[11]) << 24);
        if (id == 0) {
            logf("look dump: %zu outfit %08x -> no look", i, outfits[i].first);
            if (f)
                std::fprintf(f, "%zu %08x no-look\n", i, outfits[i].first);
            continue;
        }
        // No ask_files in the dump: the first crash came after this addition. Read the
        // pieces only; the apply path asks for files separately.
        std::vector<Item> pieces;
        logf("look dump: %zu pieces start", i);
        const bool read = look_read_pieces(look, pieces);
        logf("look dump: %zu pieces done read=%d n=%zu", i, read ? 1 : 0, pieces.size());
        const std::string text = read ? look_piece_text(pieces) : std::string("pieces-unread");
        if (f)
            std::fprintf(f, "%zu %08x %08x %08x %08x %zu %s\n", i, outfits[i].first, id, filed, kind, pieces.size(), text.c_str());
        logf("look dump: %zu outfit %08x -> id %08x filed %08x kind %08x, %zu pieces%s%s", i, outfits[i].first, id, filed, kind,
             pieces.size(), read ? "" : " (unread)", id != outfits[i].first ? " (outfit id differs)" : "");
    }
    if (f)
        std::fclose(f);
}

// Applies one look. Called after the game has loaded, once per selection; a refusal is retried.
void looks_tick()
{
    static uint64_t last_source = 0;
    static int last_index = -1;
    static uint8_t last_look[16] = {};
    static int attempts = 0;
    static double retry_at = 0;
    static bool said_both = false;
    static uint64_t dumped = 0;

    if (g_cfg.look_mode != 1) {
        last_source = 0, last_index = -1, attempts = 0, retry_at = 0;
        return;
    }
    if (g_cfg.enabled) {
        if (!said_both) {
            said_both = true;
            logf("look: look_mode is on but enabled is also on - the person/item look wins; set enabled=0 for the look spike");
        }
        return;
    }
    said_both = false;
    if (!g_cfg.look_source) {
        return;
    }
    // Wait until the game has told us which story character is played; Phase 1 is Lucia-only
    // (a female look on Jason's male skeleton is the known-bad case).
    if (!g_who_played)
        return;
    if (g_who_played != PERSCHAR_LUCIA) {
        static uint32_t said_who = 0;
        if (said_who != g_who_played) {
            said_who = g_who_played;
            logf("look: played character %08x is not Lucia - Phase 1 is Lucia-only; skipped", g_who_played);
        }
        return;
    }
    const uint32_t source_id = model_id_of(g_cfg.look_source);
    if (source_id == INVALID_MODEL_ID) {
        static uint64_t said = 0;
        if (said != g_cfg.look_source) {
            said = g_cfg.look_source;
            logf("look: model %016llx is not a model this game knows", (unsigned long long)g_cfg.look_source);
        }
        return;
    }
    const auto outfits = model_outfits(g_cfg.look_source);
    if (outfits.empty()) {
        static uint64_t said = 0;
        if (said != g_cfg.look_source) {
            said = g_cfg.look_source;
            logf("look: model %016llx (id %06x) has no outfits", (unsigned long long)g_cfg.look_source, source_id);
        }
        return;
    }
    const int index = std::clamp(g_cfg.look_index, 0, static_cast<int>(outfits.size()) - 1);
    const uint32_t source_number = look_model_number(source_id);
    uint8_t look[16] = {};
    logf("look: default-look start model=%06x index=%d", source_number, index);
    look_default(source_number, static_cast<uint32_t>(index), look);
    logf("look: default-look done");
    const uint32_t look_id = static_cast<uint32_t>(look[0]) | (static_cast<uint32_t>(look[1]) << 8) | (static_cast<uint32_t>(look[2]) << 16) | (static_cast<uint32_t>(look[3]) << 24);
    const uint32_t look_filed = static_cast<uint32_t>(look[4]) | (static_cast<uint32_t>(look[5]) << 8) | (static_cast<uint32_t>(look[6]) << 16) | (static_cast<uint32_t>(look[7]) << 24);
    const uint32_t look_kind = static_cast<uint32_t>(look[8]) | (static_cast<uint32_t>(look[9]) << 8) | (static_cast<uint32_t>(look[10]) << 16) | (static_cast<uint32_t>(look[11]) << 24);
    if (look_id == 0) {
        logf("look: index %d outfit %08x -> no look", index, outfits[index].first);
        return;
    }
    const uint64_t lead_hash = entity_model(player_ped());
    const uint32_t lead_id = model_id_of(lead_hash);
    const uint32_t lead_number = look_model_number(lead_id);
    static uint64_t said_lead = 0;
    if (said_lead != lead_hash) {
        said_lead = lead_hash;
        logf("look: lead model hash %016llx id %06x number %06x", (unsigned long long)lead_hash, lead_id, lead_number);
    }
    if (g_cfg.look_dump && dumped != g_cfg.look_source) {
        dumped = g_cfg.look_source;
        look_dump_source(g_cfg.look_source, lead_number);
    }
    const bool changed = g_cfg.look_source != last_source || index != last_index || std::memcmp(look, last_look, 12) != 0;
    if (changed) {
        last_source = g_cfg.look_source;
        last_index = index;
        std::memcpy(last_look, look, 12);
        attempts = 0;
        retry_at = 0;
    }
    if (!changed && (attempts == 0 || attempts >= 5 || g_now < retry_at))
        return;

    if (lead_number == 0x3FFFFF) {
        logf("look: the player's model is not known yet; waiting");
        return;
    }

    // ask_files/dress may keep the look pointer: pass a buffer that lives for the session.
    static uint8_t held[16];
    std::memcpy(held, look, 12);
    logf("look: ask-files start lead=%06x", lead_number);
    look_ask_files(lead_number, held);
    logf("look: ask-files done");
    std::vector<Item> pieces;
    logf("look: read-pieces start");
    const bool read = look_read_pieces(look, pieces);
    logf("look: read-pieces done read=%d n=%zu", read ? 1 : 0, pieces.size());
    if (changed) {
        logf("look: source %016llx id %06x, %zu outfits; index %d outfit %08x -> id %08x filed %08x kind %08x, %zu pieces%s", (unsigned long long)g_cfg.look_source,
             source_id, outfits.size(), index, outfits[index].first, look_id, look_filed, look_kind, pieces.size(), read ? "" : " (unread)");
        if (read)
            logf("look: pieces %s", look_piece_text(pieces).c_str());
    } else {
        logf("look: retry %d for index %d", attempts + 1, index);
    }
    logf("look: dress start index=%d id=%08x kind=%08x", index, look_id, look_kind);
    const bool taken = look_dress(held);
    logf("look: dress done %s", taken ? "taken" : "refused");
    logf("look: index %d (id %08x filed %08x kind %08x) dress %s", index, look_id, look_filed, look_kind, taken ? "taken" : "refused");
    if (taken) {
        attempts = 0;
        retry_at = 0;
    } else {
        ++attempts;
        retry_at = g_now + 1.0;
    }
}

}  // namespace
