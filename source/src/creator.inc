// ------------------------------------------------------------------------------------------------
// Modmee character creator (F5): an own panel over the game window with the body size and every
// body control as a slider. What is chosen lives in modmee_character.txt next to the ini, so it
// comes back after every load, every restart and in every save.
//
// ADULTS ONLY, fixed in code and not a setting: the size never goes below Lucia's own (CC_MIN_SIZE),
// the base look is always one that passed src_adult, and no head or wardrobe piece of a child is
// offered here. Do not add a switch for any of this.
//
// The game gives its body controls no names: "Measure" changes one control at a time on the player,
// looks which bones moved and names the slider after them (modmee_controls.txt).
//
// How this file is laid out, top to bottom:
//   1. What is chosen and its files          cc_save / cc_load, the slider names (CC_NAMES, cc_ctl_load)
//   2. The panel (its own thread)            CcView in, CcEv out; cc_paint, cc_wndproc, cc_ui_thread; typing
//   3. "Drag on the body" windows            cg_paint, cg_catch
//   4. Measure                               cc_meas_*: names the sliders nobody named
//   5. Pages, undo / redo / before           cc_pages, cc_snap_*, cc_undo, cc_cmp
//   6. People, "Head from", saved characters cc_pick_person, cc_pick_head, cc_slot_*
//   7. The editor's camera                   cv_frame_cb (called by the game for every picture), cc_cam_*
//   8. People of the world                   npc_*: an edited person, written onto everyone of that model
//   9. The other main character in the world  wself_*
//  10. The editor's copy                     cc_doll_tick: makes it, dresses it, hides the played character behind it
//  11. Lucia | Jason                         cc_who_*
//  12. The rows of a page and what they do   cc_build, cc_set_row, cc_press, cc_publish
//  13. Each game tick                        cc_tick; cc_toggle opens and closes; cc_shutdown before a reload
//
// Opening and closing, in order (every step that is taken on opening has its undoing on closing):
//   open   cc_toggle -> the panel thread starts -> cc_doll_tick asks the game for a copy of the played character in
//          his place -> the copy gets his pieces (or his look) -> g_subj points the sliders at the copy -> the played
//          character is hidden -> cc_cam_tick puts the editor's camera on the copy.
//   close  cc_toggle -> cc_cam_close lets the camera go and no longer wants the copy -> cc_doll_tick saves, hands the
//          look chosen on the copy to the played character through his look machine (g_ol_kick_real / g_ol_back_real),
//          points the sliders back at him, deletes the copy and shows him again (said again for 3 s).
//   A person of the world (pe_*) never becomes the played character: their copy has its own sliders, look and Save.
// The played character is only ever hidden while a copy stands in his place; a copy that fails leaves him shown.
// ------------------------------------------------------------------------------------------------
struct CcCtl {
    uint32_t id = 0;
    float effect = 0;
    bool rev = false;  // raising the game's value makes the part smaller: the slider runs the other way (a minus sign in the file)
    std::string group, label;
    std::string region;  // shop-ui: the group the measurement gave it (an unnamed slider's group becomes "Unnamed (guessed)")
};
std::vector<CcCtl> g_cc_ctls;
std::vector<std::string> g_cc_groups;
bool g_cc_dirty = false;
double g_cc_save_at = 0;
#include "wear.inc"

constexpr uint32_t PERSCHAR_JASON = 0x072B3FF4u;  // joaat32("player_jason")
uint32_t g_full_edit = 0;  // session only: reselecting a donor also asks for their clothes again
uint64_t g_full_model = 0;  // donor of the loaded character's full look
uint32_t g_cc_who = 0;  // whose choices are loaded: every story character has their own file
int g_cc_warmth = 0;
int g_cc_skin = 0;      // skin tone: -100 lighter .. 100 darker, 0 as the game made them (skin.inc puts it on)
int g_cc_wet = 0;       // wet skin: 0 as the game has it .. 100 soaked (cc_wet_tick keeps it on)
int g_cc_marks = 0;     // #6 freckles and moles of a person's look left off, by zone: 1 face, 2 upper body, 4 legs; 0 as the look has them (want_from_plain, ol_want)
// #6: a change of Freckles and moles puts a look on Jason once more (ol_marks_again); Lucia's look takes it by itself
// (her keeper compares her with what she should wear). Only on a change: nothing is put on twice for the same value.
void cc_marks_set(int v, const char* why)
{
    v &= 7;
    const int changed = v ^ g_cc_marks;
    if (!changed)
        return;
    g_cc_marks = v;
    logf("look: freckles and moles off on: %s%s%s%s (%s)", v & 1 ? "face " : "", v & 2 ? "upper body " : "", v & 4 ? "legs " : "", v ? "" : "nothing - as the look has them", why);
    ol_marks_again(changed);
}
std::filesystem::path cc_char_file_of(uint32_t who)
{
    if (!who || who == PERSCHAR_LUCIA)
        return g_dir / L"modmee_character.txt";
    wchar_t n[48];
    swprintf(n, 48, L"modmee_character_%08x.txt", who);
    return g_dir / n;
}
std::filesystem::path cc_char_file() { return cc_char_file_of(g_cc_who); }
bool cc_other() { return g_cc_who && g_cc_who != PERSCHAR_LUCIA; }
// the body sliders' names: measured per character; one who was never measured shows Lucia's list
std::filesystem::path cc_ctl_file(bool for_write = false)
{
    // The player's own measured list, else the list that came with the mod (so nobody has to measure first).
    std::error_code ec;
    const auto own_l = g_dir / L"modmee_controls.txt", def_l = g_dir / L"modmee_controls_default.txt";
    const auto lucia = for_write || std::filesystem::exists(own_l, ec) || !std::filesystem::exists(def_l, ec) ? own_l : def_l;
    if (!cc_other())
        return lucia;
    wchar_t n[48], d[56];
    swprintf(n, 48, L"modmee_controls_%08x.txt", g_cc_who);
    swprintf(d, 56, L"modmee_controls_default_%08x.txt", g_cc_who);
    if (for_write || std::filesystem::exists(g_dir / n, ec))
        return g_dir / n;
    return std::filesystem::exists(g_dir / d, ec) ? g_dir / d : lucia;
}
// the size the slider starts from: Lucia's (or the look's), or the other character's own
float cc_size_base()
{
    if (cc_other())
        return g_other_size > 0 ? g_other_size : 1.f;
    return g_cfg.enabled && g_src_frame > 0 ? g_src_frame : CC_MIN_SIZE;
}
float cc_size_now()
{
    const float base = cc_size_base();
    if (cc_other())
        return g_cc_size > 0 ? std::clamp(g_cc_size, std::max(base, CC_MIN_SIZE), CC_MAX_SIZE) : base;
    return cc_frame(base);
}
std::string cc_look_name();
std::string cc_head_name();
void su_prev_back(const char* why);  // shop-ui try-on (below)
void lc_cancel();                    // "Their clothes too" (below): a person's clothes still to come are not picked
bool su_wear_for_file(bool begin);
extern bool g_su_reselect;
struct CcView;  // ui2 build B: the card pictures (thumbs.inc, thumbcap.cpp)
void tb_init();
void tb_stop(const char* why);
bool tb_busy();
void tb_tick(const CcView& v);
void tb_fill(CcView& v);
std::string tb_sig(const CcView& v);
const WearSet* tb_file_set();
void tb_after_slot_save(int n);
void tc_stop();
void tb_cam_over();   // ui2 B2: the picture rack's camera over the editor's (cc_cam_tick)
void tb_rack_tick();  // ui2 B2: the picture rack's copies (cc_tick, after the orphan loop)
bool tb_esc();        // ui2 B2: Esc while the pictures are taken: a pause
void tb_on_press(int act);  // ui2 B2: a row pressed (cc_press_do): a pause, not for a page / kind change under the rack
// VIEWCOVER-2 (owner 12-11 14:32): input on the character view - the mouse over it (a real move), a click, the wheel, a
// drag, the view buttons, the pad's camera stick and R3 - counts here; tb_tick pauses the card pictures on a new count
// (the camera comes back at once, they go on 0.8 s after the last input). The list's keys and scrolling do not count.
std::atomic<uint32_t> g_tb_view_in{0};
// rel31 (owner 12-11 16:30 UTC, "it shouldn't block the view of the character in game ... so people still see what
// they're doing"): ANY editor input counts here - keys and the mouse (Windows' last input, while the game is in front), the
// panel's events, every pad button, the test keys. The card pictures pause on it, the camera is back on him in the same
// frame (tb_cam_over), and they go on 2 s after the last input (input_rest).
std::atomic<uint32_t> g_tb_any_in{0};
void cc_any_input() { g_tb_any_in.fetch_add(1, std::memory_order_relaxed); }
void cc_input_poll()  // keyboard + mouse: a new Windows input while the game (or the panel) is in front
{
    static DWORD last = 0;
    LASTINPUTINFO li{sizeof li};
    if (!GetLastInputInfo(&li) || li.dwTime == last)
        return;
    const bool first = last == 0;
    last = li.dwTime;
    if (first)
        return;
    DWORD pid = 0;
    if (HWND w = GetForegroundWindow())
        GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId())
        cc_any_input();
}
#include "viewcover.h"  // VIEWCOVER hold: vc_hold / vc_release / vc_held (thumbs.inc)
void cc_view_touched(UINT m = 0)
{
    if (m == WM_MOUSEMOVE) {  // only a real move (Windows sends one with no move when the windows above the mouse change)
        static POINT last{-99999, -99999};
        POINT p{};
        if (!GetCursorPos(&p))
            return;
        const bool moved = last.x != -99999 && std::abs(p.x - last.x) + std::abs(p.y - last.y) >= 3;
        if (last.x == -99999 || moved)
            last = p;
        if (!moved)
            return;
    }
    g_tb_view_in.fetch_add(1, std::memory_order_relaxed);
    cc_any_input();
}
namespace body_preset {
extern Choice saved;
extern bool browsing;
void write(FILE* f);
float control(uint32_t who, uint32_t id, float value);
bool slot_ok(const std::filesystem::path& file);
Choice parse(const char* line);
void select(Choice choice);
void leave();
void forget();
void rows(CcView& v);
void press(int act, int k);
void compose(uint32_t who, Items& items);
Items closing(Items items, bool unchanged = true);
std::string name(uint64_t model);
}
void cc_save_to(const std::filesystem::path& file, bool slot)
{
    const auto tmp = g_dir / L"modmee_character.tmp";
    if (FILE* f = _wfopen(tmp.c_str(), L"wb")) {
        fprintf(f, "# Modmee character creator: what you chose on F5. Delete this file to go back to the base look.\n");
        if (slot) {
            fprintf(f, "look %s\n", cc_look_name().c_str());  // a saved character: the person it sits on
            if (!cc_head_name().empty())
                fprintf(f, "headfrom %s\n", cc_head_name().c_str());  // and the person its head comes from
        }
        body_preset::write(f);
        if (g_full_model) fprintf(f, "full_look %016llx\n", (unsigned long long)g_full_model);
        fprintf(f, "size %.4f\n", g_cc_size);
        if (g_cc_warmth) fprintf(f, "warmth %d\n", g_cc_warmth);
        if (g_cc_skin)
            fprintf(f, "skin %d\n", g_cc_skin);
        if (g_cc_wet)
            fprintf(f, "wet %d\n", g_cc_wet);
        if (g_cc_marks)
            fprintf(f, "marks %d\n", g_cc_marks);  // #6: the zones whose freckles and moles stay off (1 face, 2 upper body, 4 legs)
        hc_write(f);  // any colour for hair and beard (haircol.inc): a line only for a target that was touched
        if (g_cc_head)
            fprintf(f, "head %08x\n", g_cc_head);
        for (auto& [id, v] : g_cc_over)
            fprintf(f, "c %08x %.4f\n", id, v);
        for (int c = 0; c < FS_N; ++c)
            if (g_fs_v[c] != 0)
                fprintf(f, "face %s %.5f\n", FS_CTLS[c].key, g_fs_v[c]);
        for (int c = 0; c < JG_N; ++c)
            if (g_jg_v[c] != JG_CTLS[c].def)
                fprintf(f, "jiggle %s %.3f\n", JG_CTLS[c].key, g_jg_v[c]);
        for (int c = 0; c < CF_N; ++c)
            if (g_cf_v[c] != 0)
                fprintf(f, "fit %s %.1f\n", CF_CTLS[c].key, g_cf_v[c]);
        cm_write(f);  // the shape of worn pieces (clothmesh.inc)
        wd_write_both(f);
        fclose(f);
        MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
}
uint32_t g_character_revision[2]{};
void cc_save()
{
    su_wear_for_file(true);  // shop-ui (review): a piece only being tried on never goes into the file (autosave, reload, crash)
    cc_save_to(cc_char_file(), false);
    ++g_character_revision[g_cc_who == PERSCHAR_JASON ? 1 : 0];
    su_wear_for_file(false);
    g_cc_dirty = false;
}
void cc_load_from(const std::filesystem::path& file, std::string* look)
{
    g_wear = {};
    g_wear_alt = {};
    g_full_model = 0;
    if (look) body_preset::select({}); else body_preset::forget();
    g_wear_cross = false;  // as in the file: their own body's set first; wd_sex_sync puts the right one in place
    g_cc_over.clear();
    g_cc_size = 0;
    g_cc_skin = 0;
    g_cc_warmth = 0;
    g_cc_wet = 0;
    g_cc_marks = 0;
    g_cc_hair = HcSpec{};
    g_cc_head = 0;
    for (int c = 0; c < FS_N; ++c)
        g_fs_v[c] = 0;
    g_fs_dirty = true;
    for (int c = 0; c < JG_N; ++c)
        g_jg_v[c] = JG_CTLS[c].def;
    for (float& x : g_cf_v)
        x = 0;
    g_cf_dirty = true;
    g_jg_dirty = true;
    g_cm_v.clear();
    if (FILE* f = _wfopen(file.c_str(), L"rb")) {
        char line[2400];
        while (fgets(line, sizeof line, f)) {
            unsigned id = 0;
            float v = 0;
            char key[40] = {};
            unsigned long long full = 0;
            if (!strncmp(line,"bodypreset ",11)) {
                const auto choice = body_preset::parse(line);
                if (choice.who == g_cc_who) body_preset::select(choice);
            } else if (sscanf(line, "full_look %llx", &full) == 1) {
                g_full_model = full;  // only used after an independently validated model matches
            } else if (wd_read_line(line, g_wear)) {
            } else if (cm_read_line(line)) {  // "cloth <piece> <row> <metres>"
            } else if (line[0] == 'x' && wd_read_line(line + 1, g_wear_alt)) {  // the set for the other sex's body
            } else if (hc_read_line(line)) {  // "haircol ...": any colour for hair and beard
            } else if (!strncmp(line, "look ", 5)) {
                if (look)
                    *look = trim(line + 5) + look->substr(std::min(look->size(), look->find('\t')));
            } else if (!strncmp(line, "headfrom ", 9)) {
                if (look)
                    *look = look->substr(0, look->find('\t')) + "\t" + trim(line + 9);
            } else if (sscanf(line, "face %39s %f", key, &v) == 2) {
                if (const int c = fs_find(key); c >= 0 && std::isfinite(v))
                    g_fs_v[c] = std::clamp(v, FS_CTLS[c].lo, FS_CTLS[c].hi);
            } else if (sscanf(line, "jiggle %39s %f", key, &v) == 2) {
                if (const int c = jg_find(key); c >= 0 && std::isfinite(v))
                    g_jg_v[c] = std::clamp(v, JG_CTLS[c].lo, JG_CTLS[c].hi);
            } else if (sscanf(line, "fit %39s %f", key, &v) == 2) {
                for (int c = 0; c < CF_N; ++c)
                    if (std::isfinite(v) && !strcmp(key, CF_CTLS[c].key))
                        g_cf_v[c] = std::clamp(v, CF_CTLS[c].lo, FIT_HI);
            } else if (int sv = 0; sscanf(line, "skin %d", &sv) == 1) {
                g_cc_skin = std::clamp(sv, -100, 100);
            } else if (int temp = 0; sscanf(line, "warmth %d", &temp) == 1) {
                g_cc_warmth = std::clamp(temp,-100,100);
            } else if (int wv = 0; sscanf(line, "wet %d", &wv) == 1) {
                g_cc_wet = std::clamp(wv, 0, 100);
            } else if (int mk = 0; sscanf(line, "marks %d", &mk) == 1) {
                g_cc_marks = mk & 7;
            } else if (sscanf(line, "head %x", &id) == 1)
                g_cc_head = std::binary_search(std::begin(zt::HEADS), std::end(zt::HEADS), id) ? id : 0;  // adult heads only
            else if (sscanf(line, "size %f", &v) == 1)
                g_cc_size = v > 0 ? std::clamp(v, CC_MIN_SIZE, CC_MAX_SIZE) : 0;
            else if (sscanf(line, "c %x %f", &id, &v) == 2 && std::isfinite(v) && g_cc_over.size() < 2000)
                g_cc_over[id] = std::clamp(v, CC_MIN_CTL, CC_MAX_CTL);
        }
        fclose(f);
        logf("creator: %zu body sliders, size %.3f, skin tone %d %% and %zu wardrobe kinds read from %ls", g_cc_over.size(), g_cc_size, g_cc_skin, g_wear.kinds.size(),
             file.filename().c_str());
    } else
        logf("creator: no %ls yet - this character starts with the game's own look", file.filename().c_str());
}
void cc_load()
{
    cc_load_from(cc_char_file(), nullptr);
    wd_sex_sync();
}
std::string cc_lower(std::string s)
{
    for (auto& ch : s)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}
std::string cc_upper(std::string s)
{
    for (auto& ch : s)
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return s;
}
// gcheadscale (both inputs): never offered here. Head size has its own capped sliders on "Face shape" (FS_HEAD_MAX).
constexpr uint32_t CC_HEAD_SCALE[2] = {0x9c978205u, 0x5ebebbe7u};
// sliders that only move teeth or the tongue, or move next to nothing, are not shown (they stay in the file)
bool cc_hidden(const CcCtl& c)
{
    if (c.id == CC_HEAD_SCALE[0] || c.id == CC_HEAD_SCALE[1] || c.id == 0x976BDCABu)  // and the game's age control: never offered
        return true;
    if (c.effect < 0.02f)
        return true;
    const std::string l = cc_lower(c.label);
    return l.find("teeth") != std::string::npos || l.find("tongue") != std::string::npos || l.find("facing dir") != std::string::npos;
}
// the measured names carry rig words: say them in plain words
std::string cc_nice(const std::string& label)
{
    std::string out, word;
    auto flush = [&]() {
        if (word.empty())
            return;
        const std::string l = cc_lower(word);
        std::string put = word;
        if (l == "gm" || l == "l01" || l == "xh" || l == "sec" || l == "cb" || l == "cf" || l == "c" || l == "rig" || l == "face" ||
            l == "oh" || l == "u01" || l == "srfl" || l == "cull" || l == "o")  // shop-ui: more rig words (OH_ helpers, u01, srfl/cull)
            put.clear();
        else if (l == "rb")  // shop-ui (review): a bone's side, kept in words
            put = "right back";
        else if (l == "lb")
            put = "left back";
        else if (l == "l")
            put = "left";
        else if (l == "r")
            put = "right";
        else if (l == "bot")
            put = "lower";
        else if (l == "lo")
            put = "lower";
        if (!put.empty()) {
            if (!out.empty() && out.back() != ' ')
                out += ' ';
            out += put;
        }
        word.clear();
    };
    for (char ch : label) {
        if (ch == ' ')
            flush();
        else
            word += ch;
    }
    flush();
    {  // shop-ui (review): a part made only of rig words leaves no lone "+" ("+ Look target", "Neck1 +", "A + + B")
        std::string t, w2;
        std::vector<std::string> ws;
        for (char ch : out + ' ')
            if (ch == ' ') {
                if (!w2.empty())
                    ws.push_back(w2), w2.clear();
            } else
                w2 += ch;
        for (size_t i = 0; i < ws.size(); ++i) {
            if (ws[i] == "+" && (t.empty() || i + 1 == ws.size() || ws[i + 1] == "+"))
                continue;
            t += (t.empty() ? "" : " ") + ws[i];
        }
        out = t;
    }
    if (out.empty())
        return label;
    {  // "Look target + look target" and "A + A (left)": once (the side the measurement adds stays)
        std::string side;
        if (out.size() > 3 && out.back() == ')')
            if (const size_t o = out.rfind(" ("); o != std::string::npos)
                side = out.substr(o), out.resize(o);
        if (const size_t plus = out.find(" + "); plus != std::string::npos && cc_lower(out.substr(0, plus)) == cc_lower(out.substr(plus + 3)))
            out.resize(plus);
        out += side;
    }
    out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}
// shop-ui (12-10 "make it nice"): the More page's guessed names in plain words. The measurement names a slider after the
// two bones it moved most ("Scapula + Gm u01 c spine4 rb (right) 6"); rig helpers that are no body part (look targets,
// directions, the secondary surface) are left out, the others said as parts of the body ("Shoulder blade and upper back
// (right)"). Nothing left: the part of the body the measurement put it in ("Head"), and *clear is false.
std::string su_more_name(const CcCtl& c, bool* clear = nullptr)
{
    std::string l = cc_lower(c.label), side;
    while (!l.empty() && (isdigit(static_cast<unsigned char>(l.back())) || l.back() == ' '))  // " 6": the measurement's count
        l.pop_back();
    for (const char* sd : {" (left)", " (right)"})
        if (l.size() > strlen(sd) && l.compare(l.size() - strlen(sd), strlen(sd), sd) == 0)
            side = sd, l.resize(l.size() - strlen(sd));
    std::vector<std::string> parts;
    int lefts = 0, rights = 0;
    size_t a = 0;
    while (a <= l.size()) {
        size_t b = l.find(" + ", a);
        if (b == std::string::npos)
            b = l.size();
        std::string raw = l.substr(a, b - a), words;
        a = b + 3;
        for (size_t i = 0, j; i < raw.size(); i = j + 1) {  // rig words out, sides counted
            j = raw.find(' ', i);
            if (j == std::string::npos)
                j = raw.size();
            const std::string w = raw.substr(i, j - i);
            if (w == "l" || w == "lf" || w == "lb")
                ++lefts;
            else if (w == "r" || w == "rf" || w == "rb")
                ++rights;
            if (w.empty() || w == "gm" || w == "u01" || w == "l01" || w == "oh" || w == "ch" || w == "c" || w == "l" || w == "r" ||
                w == "lf" || w == "rf" || w == "lb" || w == "rb" || w == "cf" || w == "o" || w == "i" || w == "srfl" || w == "cull" ||
                w == "xh" || w == "sec" || w == "face" || w == "rig" || w == "retargeting")
                continue;
            words += (words.empty() ? "" : " ") + w;
        }
        auto has = [&](const char* k) {  // at the start of a word ("pelvis rear" is no ear)
            for (size_t at = words.find(k); at != std::string::npos; at = words.find(k, at + 1))
                if (at == 0 || words[at - 1] == ' ')
                    return true;
            return false;
        };
        const char* put = nullptr;
        const bool helper = words.empty() || has("look") || has("facing") || has("torso dir") || has("direction") || has("secondary surface") ||
                            has("eyeball") || has("teeth") || has("tongue") || words == "root";
        if (helper)
            put = nullptr;  // a rig helper, no part of the body
        else if (has("eyebrow") || has("brow"))
            put = "eyebrows";
        else if (has("eye lid") || has("eyelid"))
            put = "eyelids";
        else if (has("lip"))
            put = "lips";
        else if (has("mastoid"))
            put = "behind the ear";
        else if (has("ear"))
            put = "ear";
        else if (has("trap"))
            put = "top of the shoulder";
        else if (has("neck back"))
            put = "back of the neck";
        else if (has("neck"))
            put = "neck";
        else if (has("head"))
            put = "head";
        else if (has("scapula") || has("teres"))
            put = "shoulder blade";
        else if (has("spine0") || has("spine1"))
            put = "lower back";
        else if (has("spine2") || has("spine3"))
            put = "middle back";
        else if (has("spine"))
            put = "upper back";
        else if (has("deltoid") || has("shoulder"))
            put = "shoulder";
        else if (has("arm pit") || has("armpit"))
            put = "armpit";
        else if (has("pectoralis") || has("chest"))
            put = "chest";
        else if (has("breast"))
            put = "breast";
        else if (has("elbow crease"))
            put = "inner elbow";
        else if (has("elbow upper"))
            put = "above the elbow";
        else if (has("elbow"))
            put = "elbow";
        else if (has("tricep"))
            put = "triceps";
        else if (has("bicep"))
            put = "biceps";
        else if (has("brachioradialis") || has("forearm"))
            put = "forearm";
        else if (has("upper arm"))
            put = "upper arm";
        else if (has("hand") || has("wrist"))
            put = "hand";
        else if (has("finger") || has("thumb"))
            put = "fingers";
        else if (has("hamstring"))
            put = "back of the thigh";
        else if (has("thigh") || has("quad"))
            put = "thigh";
        else if (has("calf"))
            put = "calf";
        else if (has("knee"))
            put = "knee";
        else if (has("toe"))
            put = "toes";
        else if (has("foot") || has("ankle") || has("metatarsal"))
            put = "foot";
        else if (has("cleavage"))
            put = "cleavage";
        else if (has("butt") || has("glute"))
            put = "butt";
        else if (has("hip") || has("pelvis"))
            put = "hips";
        else if (has("belly") || has("stomach") || has("abdom"))
            put = "belly";
        std::string name = put ? put : "";
        if (!put && !helper)
            name = words;  // a part this list does not know: its own words, without the rig ones
        if (!name.empty() && std::find(parts.begin(), parts.end(), name) == parts.end())
            parts.push_back(name);
    }
    std::string out;
    for (size_t i = 0; i < parts.size() && i < 2; ++i)
        out += (i ? " and " : "") + parts[i];
    if (clear)
        *clear = !out.empty();
    if (out.empty()) {
        const std::string& g = c.region;
        const char* r = g == "Neck and head" ? "Head" : g == "Chest" ? "Chest" : g == "Belly and waist" ? "Belly" : g == "Hips and butt" ? "Hips"
                      : g == "Legs" ? "Legs" : g == "Arms and shoulders" ? "Arms" : g == "Back" ? "Back" : "Body";
        out = r;  // (the page lists these last, under "Not clear what these move")
    }
    if (side.empty() && (lefts > 0) != (rights > 0))
        side = lefts ? " (left)" : " (right)";
    out += side;
    out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}
std::string cc_slider_name(const CcCtl& c);  // (below: a named slider's own name, an unnamed one's guess in plain words)
bool su_more_clear(const CcCtl& c);          // (below: an unnamed slider's guess names a part of the body)
// The game's own names of its body controls: each control has a rig input for values above zero and, for some, one
// for values below zero (driven by the amount). From the body-shape table of SixNG (holdmysocks/SixNG,
// crates/sixng-core/src/bodyshape.rs CONTROLS, GPL-3.0), the library behind OpenVI (TheoBIET/OpenVI). These names
// replace the guessed ones of the measurement; a slider without a name here goes to the group "Unnamed (guessed)".
struct CcName {
    uint32_t id;
    const char* group;
    const char* label;
};
const CcName CC_NAMES[] = {
    {0x722b3991u, "Back", "Back fat: more"},  // gcweightback
    {0xe79422cfu, "Back", "Back fat: less"},  // gcweightback, below zero
    {0xefc858c0u, "Belly and waist", "Belly fat: more"},  // gcweightbelly
    {0x74a5940eu, "Belly and waist", "Belly fat: less"},  // gcweightbelly, below zero
    {0xb65f7951u, "Hips and butt", "Butt fat: more"},  // gcweightbutt
    {0x1d70bfc2u, "Hips and butt", "Butt fat: less"},  // gcweightbutt, below zero
    {0x4c92b04au, "Legs", "Calves fat: more"},  // gcweightcalf
    {0xb3925c52u, "Legs", "Calves fat: less"},  // gcweightcalf, below zero
    {0xfbc18785u, "Chest", "Chest fat: more"},  // gcweightchest
    {0x47164eb7u, "Chest", "Chest fat: less"},  // gcweightchest, below zero
    {0x7e5f130bu, "Arms and shoulders", "Forearms fat: more"},  // gcweightforearm
    {0x49c5ac98u, "Arms and shoulders", "Forearms fat: less"},  // gcweightforearm, below zero
    {0x0978bf99u, "Hips and butt", "Hips fat: more"},  // gcweighthip
    {0x596b89f1u, "Hips and butt", "Hips fat: less"},  // gcweighthip, below zero
    {0xb0c81e7fu, "Belly and waist", "Love handles fat: more"},  // gcweightmuffin
    {0x9ffec641u, "Belly and waist", "Love handles fat: less"},  // gcweightmuffin, below zero
    {0x334633c1u, "Neck and head", "Neck fat: more"},  // gcweightneck
    {0xefc4dbffu, "Neck and head", "Neck fat: less"},  // gcweightneck, below zero
    {0x6d8264cau, "Arms and shoulders", "Shoulders fat: more"},  // gcweightshoulder
    {0xfb039566u, "Arms and shoulders", "Shoulders fat: less"},  // gcweightshoulder, below zero
    {0x525a6395u, "Legs", "Thighs fat: more"},  // gcweightthigh
    {0x7636ca63u, "Legs", "Thighs fat: less"},  // gcweightthigh, below zero
    {0xc8a41369u, "Arms and shoulders", "Upper arms fat: more"},  // gcweightupperarm
    {0x5a7029e5u, "Arms and shoulders", "Upper arms fat: less"},  // gcweightupperarm, below zero
    {0x083e8443u, "Back", "Back muscle"},  // gcmuscleback
    {0x860a629au, "Belly and waist", "Belly muscle"},  // gcmusclebelly
    {0x2267feebu, "Hips and butt", "Butt muscle"},  // gcmusclebutt
    {0x798aa11fu, "Legs", "Calves muscle"},  // gcmusclecalf
    {0xf8ca1901u, "Chest", "Chest muscle"},  // gcmusclechest
    {0x33c4e1eau, "Arms and shoulders", "Forearms muscle"},  // gcmuscleforearm
    {0xfc1aaed3u, "Hips and butt", "Hips muscle"},  // gcmusclehip
    {0x3f088cd7u, "Belly and waist", "Love handles muscle"},  // gcmusclemuffin
    {0x97d111cfu, "Neck and head", "Neck muscle"},  // gcmuscleneck
    {0xab82da7bu, "Arms and shoulders", "Shoulders muscle"},  // gcmuscleshoulder
    {0x9e37dc2eu, "Legs", "Thighs muscle"},  // gcmusclethigh
    {0x37657a6bu, "Arms and shoulders", "Upper arms muscle"},  // gcmuscleupperarm
    {0x5a502ae2u, "Hips and butt", "Butt size"},  // gcbutt
    {0x377b0101u, "Chest", "Breasts: bigger"},  // gcbreasts
    {0x48f90678u, "Chest", "Breasts: smaller"},  // gcbreasts, below zero
    {0xf9bc636eu, "Chest", "Breasts: higher"},  // gcbreastheight
    {0x12b6dd5fu, "Chest", "Breasts: lower"},  // gcbreastheight, below zero
    {0xb3e7142fu, "Chest", "Breasts: further apart"},  // gcbreastspacing
    {0x36c800c8u, "Chest", "Breasts: closer together"},  // gcbreastspacing, below zero
    {0xa064c82bu, "Chest", "Chest: higher"},  // gcchestheight
    {0x9b89a2b0u, "Chest", "Chest: lower"},  // gcchestheight, below zero
    {0x8a7d0c78u, "Chest", "Breasts: round and high-set"},  // gcplasticbreasts
    {0xb2efcb7fu, "Chest", "Breasts: less round"},  // gcplasticbreasts, below zero
    {0xf9dc7b4cu, "Chest", "Cleavage: more"},  // gccleavage
    {0xc7717edfu, "Chest", "Cleavage: less"},  // gccleavage, below zero
    {0xa1aede2au, "Belly and waist", "Belly roundness"},  // gcbellyround
    {0x6c83d62bu, "Hips and butt", "Hip width"},  // gchipwidth
    {0xa64a2b22u, "Hips and butt", "Hips: higher"},  // gchipheight
    {0xee16a69cu, "Hips and butt", "Hips: lower"},  // gchipheight, below zero
    {0xc0fd5915u, "Arms and shoulders", "Biceps muscle"},  // gcmusclebiceps
    {0xa981e727u, "Arms and shoulders", "Triceps muscle"},  // gcmuscletriceps
};
const char* const CC_UNNAMED = "Unnamed (guessed)";
const std::pair<std::string, bool>& su_more_guess(const CcCtl& c)  // game thread (the page is built every tick: remembered)
{
    static std::unordered_map<std::string, std::pair<std::string, bool>> memo;
    const std::string key = c.label + "|" + c.region;
    if (const auto it = memo.find(key); it != memo.end())
        return it->second;
    if (memo.size() > 2000)
        memo.clear();
    auto& m = memo[key];
    m.first = su_more_name(c, &m.second);
    return m;
}
std::string cc_slider_name(const CcCtl& c) { return c.group == CC_UNNAMED ? su_more_guess(c).first : cc_nice(c.label); }
bool su_more_clear(const CcCtl& c) { return c.group != CC_UNNAMED || su_more_guess(c).second; }
void cc_names_apply()
{
    int named = 0;
    for (CcCtl& c : g_cc_ctls) {
        const auto it = std::find_if(std::begin(CC_NAMES), std::end(CC_NAMES), [&](const CcName& n) { return n.id == c.id; });
        if (it != std::end(CC_NAMES)) {
            c.group = it->group;
            c.label = it->label;
            c.rev = false;  // the name says which way it goes
            c.effect = std::max(c.effect, 1.f);
            ++named;
        } else {
            if (c.group != CC_UNNAMED)
                c.region = c.group;
            c.group = CC_UNNAMED;
        }
    }
    if (!g_cc_ctls.empty())
        logf("creator: %d of %zu body sliders carry the game's own names", named, g_cc_ctls.size());
}
void cc_groups()
{
    static const char* ORDER[] = {"Chest", "Belly and waist", "Hips and butt", "Legs", "Arms and shoulders", "Back", "Neck and head", "Other"};
    g_cc_groups.clear();
    for (const char* o : ORDER)
        if (std::any_of(g_cc_ctls.begin(), g_cc_ctls.end(), [&](const CcCtl& c) { return c.group == o && !cc_hidden(c); }))
            g_cc_groups.emplace_back(o);
    for (const auto& c : g_cc_ctls)
        if (!cc_hidden(c) && std::find(g_cc_groups.begin(), g_cc_groups.end(), c.group) == g_cc_groups.end())
            g_cc_groups.push_back(c.group);
}
void cc_ctl_load()
{
    g_cc_ctls.clear();
    if (FILE* f = _wfopen(cc_ctl_file().c_str(), L"rb")) {
        char line[320];
        while (fgets(line, sizeof line, f) && g_cc_ctls.size() < 2000) {
            unsigned id = 0;
            float e = 0;
            int at = 0;
            if (line[0] == '#' || sscanf(line, "%x %f %n", &id, &e, &at) < 2 || !at)
                continue;
            std::string rest = trim(line + at);
            const auto bar = rest.find('|');
            if (bar == std::string::npos)
                continue;
            CcCtl c;
            c.id = id;
            c.effect = std::fabs(e);
            c.rev = e < 0;
            c.group = trim(rest.substr(0, bar));
            c.label = trim(rest.substr(bar + 1));
            if (!c.group.empty() && !c.label.empty())
                g_cc_ctls.push_back(c);
        }
        fclose(f);
    }
    cc_names_apply();
    cc_groups();
}

// ---- the panel: an own window on its own thread. While it is open it is the active window, so the
// game gets neither keys nor mouse (whatever route the runner reads them by), and the mouse works the
// sliders. The game's own window is never changed. The window is destroyed before this DLL is swapped.
struct CcRow {
    std::string text, value;
    int kind = 0;  // 0 button, 1 slider, 2 heading, 3 the search box, 4 a line of help, 5 a row of choices (text "a|b|c", value "010"), 6 a line of a list
    float frac = 0, base = -1;
    bool changed = false, on = false;  // on: a list line that is what is worn now
    int act = 0, arg = 0;  // the panel echoes these back, only the game thread executes the action
    bool rest = false;     // shop-ui: a slider that does nothing on the body shown (drawn dimmed)
    int pic = -1;          // ui1: a card of the Character page (kind 8): its picture - 0 Lucia, 1 Jason, 2 anyone, 3 a saved character, 4 a person, 5 the nearest
                           // ui1 snap 2: kind 6 - 50 a piece card, 51 one more style of the card above (drawn as its swatch, no line of its own);
                           // kind 4 - 30 the any-colour wheel (arg: hair 0 / beard 1), 40 an empty list ("nothing here")
    uint32_t key = 0;      // ui1 snap 2: a piece card's picture (the piece's name: modmee_thumbs\<key>.png), 0 none
    int wk = -1;           // ui1 snap 2: a piece card's wardrobe kind (its stand-in picture when it has none yet)
    int gx = -1;           // ui1 snap 2b: a piece card's column in the grid (0 starts a line, its height is the line's; 52 the others)
    std::string sub, var;  // ui1 snap 2: a piece card's second line ("replaces Rose"); its style or colour ("Light Pink")
    int ps = 0;   // ui2: a piece card's picture: 0 there (or on its way from the disk), 1 being taken (a bake has it), 2 none could be taken (the stand-in, logged)
    bool shareable = false, naming = false, copyClothes = false;
    int tag = 0;  // ui2: 1 the None card of a category, 2 its Default card (kind 6, pic 50/52)
    uint32_t outfitFp = 0;
    bool garment_pick = false;  // a fitted, selectable clothing card on a story character
    uint32_t dye_item = 0; // actual item ID, independent of the thumbnail and its cache key
    int dye_rgb = -1, dye_h = 0, dye_s = 0, dye_v = 0;
};
struct CcView {
    uint32_t dye_session = 0;
    bool open = false;
    uint32_t ver = 0;
    int sel = 0, tab = 0;
    std::string base, note;
    std::vector<std::string> tabs;
    std::vector<char> tab_changed;
    std::vector<CcRow> rows;
    int grab = -1;  // "Drag on the body": -1 not in this build, 0 off, 1 on
    int busy = 0;   // a look is being taken or put on: 1..8, the lit dot of the spinner; 0 none
    bool can_undo = false, can_redo = false, cmp = false;
    bool can_surprise = false;  // shop-ui (12-10): the SURPRISE ME tool (a whole random character)
    uint32_t top = 0;  // counts up when the list should jump back to its top
    std::string keys;  // the line of key help for this page
    std::string npc;   // the person of the world in the editor (who 3)
    int who = 0;       // the character on the screen: 1 Lucia, 2 Jason, 3 a person of the world, 0 someone else / not known
    int swap = 0;      // 0 the other one cannot be switched to now, 1 can, 2 switching
    int cam = -1;      // the view button that is lit: 0 face, 1 upper body, 2 whole body; -1 none
    std::string desc;  // shop-ui: what the chosen row does (shown at the panel's foot)
    std::vector<std::string> kinds;  // shop-ui: the page's kinds (Tops, Shirts...), a strip under the tabs; empty: none
    std::vector<char> kind_changed;  // a kind with a pick of its own has a mark
    int kind = -1;                   // the chosen kind
    std::string enter;               // shop-ui: what Enter / A does on the chosen row when it is not plain "Select" ("Add", "Take off")
    bool can_cmp = true;             // shop-ui: "Hold: before" can show something (not for a person, nor on the look's own body)
    // ui1 (12-11): a character coming into the editor - its copy is made, dressed, its look put on. The open picture is
    // covered by a curtain with these steps until the copy is calm (su_load_fill: the copy's own states, no timer)
    int load = 0;          // 0 nothing; 1 the copy is being made, 2 it is being dressed, 3 its look is going on, 4 ready (the curtain lifts)
    int load_slot = 0;     // the who button it is for: 1 Lucia, 2 Jason, 3 a person
    int load_ms = 0;       // how long it has taken so far
    std::string load_who;  // "Lucia", "Jason", a person's name
    std::string load_how;  // what the copy is made of ("a person of the world", "the look's own body"); may be empty
    // ui1: the top bar (SAVE LOOK, RESET) and a wardrobe page's extras
    bool can_save = false, can_reset = false;
    int npc_session = 0;
    uint32_t preset_who = 0;  // body preset list on the People page
    uint32_t npc_controls_who = 0;  // whose measured list the NPC body-part rows index
    std::vector<std::string> worn;  // the "wearing now" chips (a click on a chip's x takes it off: ev 26 a = index)
    std::vector<int> kind_count;    // the pieces of each kind of the kinds strip (-1: not counted)
    std::string hidden;             // what the filter row leaves out, in words ("142 for women hidden"); empty: nothing
    // ui2: real pictures - whose body the cards' pictures are of (modmee_thumbs\<body>\: 1 female, 2 male, 3 other), a count
    // of pictures taken (the panel looks again for the missing ones), the portraits of the one in the editor / coming in
    int tbody = 0;
    uint32_t tgen = 0, who_key = 0, load_key = 0;
    uint32_t tlook = 0;  // ui2 B2: the look whose pictures the cards show first (thumbs.inc; 0: the body's only)
    int bake_i = 0, bake_n = 0;          // the bake (pictures of a page's pieces): picture i of n; n 0: no bake
    std::string bake_kind, bake_what;    // the kind ("Hats") and the piece being photographed now
    bool bake_rack = false;              // rel31: the rack takes them (the editor's copy is not touched): no curtain, a small pill
};
struct CcEv {
    int type = 0, a = 0;  // 1 tab, 2 slider to f, 3 reset row, 4 button (f: which choice of a row of choices), 5 close, 6 choose row, 7 drag-on-body on/off, 8/9 body dot dragged sideways / up by f, 10 body dot reset,
                          // 13 a typed character, 14 undo, 15 redo, 16/17 compare held / let go, 18 character (a: 1 Lucia, 2 Jason), 19 view button a, 20/21 view turned sideways / up by f, 22 zoom by f,
                          // 23 remove the saved character of row a, 24 kind a of the kinds strip
    float f = 0;
    int npc_session = 0, tab = -1, act = 0, arg = 0;
    uint32_t preset_who = 0;  // body preset list on the People page
    uint32_t npc_controls_who = 0;
    uint32_t outfitFp = 0;
    uint32_t hair_key = 0;
    int hair_who = 0;
    uint32_t garment_key = 0;
    int garment_who = 0;
    uint32_t dye_session = 0;
    bool matches_row(const CcView& v) const
    {
        if (type == 31 || type == 32) {
            if (!garment_key || !dye_session || a < 0 || a >= static_cast<int>(v.rows.size())) return false;
            const auto& row = v.rows[a];
            return garment_who == v.who && tab == v.tab && !npc_session && !v.npc_session &&
                   !preset_who && !v.preset_who && garment_key == row.dye_item && act == row.act && arg == row.arg &&
                   (type == 31 || (dye_session == v.dye_session && row.dye_rgb >= 0));
        }
        // Material discovery runs independently of the list. A newer set of
        // editable layers invalidates a drag, not an unchanged wardrobe button.
        if ((type == 29 || type == 30 || type == 2 || type == 3) && dye_session != v.dye_session) return false;
        if (type == 4 && !garment_key && tab >= 0 && (dye_session || v.dye_session) &&
            (a < 0 || a >= static_cast<int>(v.rows.size()) || tab != v.tab || garment_who != v.who ||
             act != v.rows[a].act || arg != v.rows[a].arg)) return false;
        if (garment_key || (type == 4 && tab >= 0 && a >= 0 && a < static_cast<int>(v.rows.size()) && v.rows[a].garment_pick))
            return garment_key && garment_who == v.who && tab == v.tab && !npc_session && !v.npc_session &&
                   !preset_who && !v.preset_who && a >= 0 && a < static_cast<int>(v.rows.size()) &&
                   v.rows[a].garment_pick && garment_key == v.rows[a].key && act == v.rows[a].act && arg == v.rows[a].arg;
        // A fit suggestion can move the haircut cards between click and dispatch.
        if (hair_who)
            return hair_who == v.who && tab == v.tab && !v.npc_session && !preset_who && !v.preset_who &&
                   a >= 0 && a < static_cast<int>(v.rows.size()) && v.rows[a].wk == 31 &&
                   hair_key == v.rows[a].key && act == v.rows[a].act && arg == v.rows[a].arg;
        // A late click must never turn into a different body, Apply, or a whole look.
        if (tab >= 0 && (preset_who || v.preset_who))
            return preset_who && preset_who == v.preset_who && tab == v.tab &&
                   a >= 0 && a < static_cast<int>(v.rows.size()) && act == v.rows[a].act && arg == v.rows[a].arg;
        if ((type==4 || type==23 || type==6) && !npc_session && !v.npc_session &&
            (outfitFp || (a>=0 && a<static_cast<int>(v.rows.size()) && v.rows[a].outfitFp)))
            return outfitFp && a>=0 && a<static_cast<int>(v.rows.size()) && tab==v.tab &&
                   act==v.rows[a].act && arg==v.rows[a].arg && outfitFp==v.rows[a].outfitFp;
        if (tab < 0 || (!npc_session && !v.npc_session))
            return true;  // not a row event, or neither view is an NPC edit
        return npc_session > 0 && npc_session == v.npc_session && npc_controls_who == v.npc_controls_who && tab == v.tab &&
               a >= 0 && a < static_cast<int>(v.rows.size()) && act == v.rows[a].act && arg == v.rows[a].arg;
    }
};
// "Drag on the body": dots on the played character's body parts, grabbed with the mouse. The game thread
// says where they are on the screen (fractions of the game's picture) and what they stand at; the panel thread draws
// them in a see-through window over the game and sends the drags back.
#define CC_GRAB 1
constexpr float g_cg_fovk = 1.f;  // the camera's angle is used as the game gives it
constexpr bool g_cg_hfov = false, g_cg_rad = true;
constexpr int CG_MAX = 32;
struct CgPub {
    bool on = false;
    int n = 0;
    float x[CG_MAX] = {}, y[CG_MAX] = {}, hs[CG_MAX] = {}, vs[CG_MAX] = {}, as[CG_MAX] = {}, bs[CG_MAX] = {}, cx = 0.5f;
    char ok[CG_MAX] = {}, has[CG_MAX] = {};  // has: 1 sideways, 2 up/down, 4 Shift + sideways, 8 Shift + up/down
    const char* aname[CG_MAX] = {};
    const char* bname[CG_MAX] = {};
    const char* name[CG_MAX] = {};
    const char* hname[CG_MAX] = {};
    const char* vname[CG_MAX] = {};
    uint32_t ver = 0;
};
std::atomic<HWND> g_cc_wnd{nullptr};  // window used to order the editor cover
bool g_cg_on = false;  // Opt in with the Dots button for this session.
struct CcUi {
    HANDLE th = nullptr;
    std::atomic<bool> quit{false};
    std::mutex mx;
    CcView view;
    std::vector<CcEv> ev;
    CgPub grab;
    std::atomic<float> aspect{16.f / 9.f};
} g_ccui;
BOOL CALLBACK cc_enum(HWND h, LPARAM lp)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(h) || (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
        return TRUE;
    RECT r{};
    GetClientRect(h, &r);
    auto* best = reinterpret_cast<std::pair<HWND, long>*>(lp);
    const long area = (r.right - r.left) * (r.bottom - r.top);
    if (area > best->second)
        *best = {h, area};
    return TRUE;
}
// Optional UTF-8 display translations. Only text drawn on the editor's UI thread
// is translated. Original keys remain in the search, comparison and file paths.
// A language pack is plugins/modmee_language.<code>.tsv, one "English<tab>translated"
// row per line; a "#name: ..." line gives the name the Settings page shows. The older
// single-file plugins/modmee_language.tsv still works and is listed as "Custom file".
constexpr size_t UI_LANG_MAX_PACKS = 32;           // what a row of choices can hold
constexpr const char* UI_LANG_FILE_CODE = "file";  // the older plugins/modmee_language.tsv
struct UiLangPack {
    std::string code;  // "": the built-in English text
    std::string name;  // what the Settings row shows
};
// A code goes into a file name, so keep it to [A-Za-z0-9_-] and short.
std::string ui_lang_safe_code(std::string_view raw)
{
    std::string out;
    for (char c : raw) {
        if (!(isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_'))
            continue;
        out.push_back(c);
        if (out.size() >= 16)
            break;
    }
    return out;
}
std::wstring ui_lang_file(const std::string& code)
{
    if (code == UI_LANG_FILE_CODE)
        return L"modmee_language.tsv";
    std::wstring w(code.begin(), code.end());  // the code is ASCII by ui_lang_safe_code
    return L"modmee_language." + w + L".tsv";
}
// A name is drawn in a row of choices, which "|" and \x1f take apart.
std::string ui_lang_clean_name(std::string s)
{
    std::string out;
    for (char c : s) {
        if (c == '|' || static_cast<unsigned char>(c) < 32)
            continue;
        out.push_back(c);
        if (out.size() >= 48)
            break;
    }
    return out;
}
struct UiLanguage {
    std::unordered_map<std::string,std::string> labels;
    std::vector<UiLangPack> packs;  // English first; filled on the panel thread (ui_lang_init)
    std::string code;               // the chosen language ("": English)
    void add(std::string line) {
        if (line.rfind("\xEF\xBB\xBF",0)==0) line.erase(0,3);
        while (!line.empty() && (line.back()=='\n' || line.back()=='\r')) line.pop_back();
        if (line.empty() || line[0]=='#' || labels.size()>=4096) return;
        size_t tab=line.find('\t');
        if (!tab || tab==std::string::npos || tab+1>=line.size() || line.size()>2048) return;
        for (size_t i=0;i<line.size();++i)
            if (i!=tab && (unsigned char)line[i]<32) return;
        labels[line.substr(0,tab)]=line.substr(tab+1);
    }
    // Reads a pack. name_only stops at its "#name:" line, for the Settings row.
    static bool read(const std::wstring& file, UiLanguage* into, std::string* name, bool name_only) {
        FILE* fp=_wfopen((g_dir/file).c_str(),L"rb");
        if (!fp) return false;
        char b[2052];
        size_t bytes=0;
        while (fgets(b,sizeof b,fp)) {
            if ((bytes+=strlen(b))>1024*1024 || (!strchr(b,'\n') && !feof(fp))) break;
            if (MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,b,-1,nullptr,0)<=0) continue;
            std::string line=b;
            if (line.rfind("\xEF\xBB\xBF",0)==0) line.erase(0,3);
            while (!line.empty() && (line.back()=='\n' || line.back()=='\r')) line.pop_back();
            if (line.rfind("#name:",0)==0) {
                if (name && name->empty()) *name=ui_lang_clean_name(trim(line.substr(6)));
                if (name_only) break;
                continue;
            }
            if (name_only) continue;
            if (into) into->add(std::move(line));
        }
        fclose(fp);
        return true;
    }
    void load(const std::string& want) {
        labels.clear();
        code = want;
        if (!want.empty())
            read(ui_lang_file(want), this, nullptr, false);
    }
    bool known(const std::string& c) const {
        return std::find_if(packs.begin(), packs.end(), [&](const UiLangPack& p) { return p.code == c; }) != packs.end();
    }
    int index_of(const std::string& c) const {
        for (size_t i = 0; i < packs.size(); ++i)
            if (packs[i].code == c) return static_cast<int>(i);
        return -1;
    }
    // Looks for the packs next to the plugin. English is always the first choice.
    void scan() {
        std::vector<UiLangPack> found{{"", "English"}};
        WIN32_FIND_DATAW fd{};
        const HANDLE h = FindFirstFileW((g_dir / L"modmee_language.*").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                const std::wstring w = fd.cFileName;
                // (21 = "modmee_language." + at least one letter of a code + ".tsv")
                if (w.size() < 21 || _wcsnicmp(w.c_str(), L"modmee_language.", 16) != 0 ||
                    _wcsicmp(w.c_str() + w.size() - 4, L".tsv") != 0)
                    continue;
                std::string code_of;
                for (wchar_t c : w.substr(16, w.size() - 20)) {
                    if (c > 0x7f) { code_of.clear(); break; }
                    code_of.push_back(static_cast<char>(c));
                }
                if (code_of.empty() || code_of == "example" || ui_lang_safe_code(code_of) != code_of) continue;
                if (std::find_if(found.begin(), found.end(),
                                 [&](const UiLangPack& p) { return p.code == code_of; }) != found.end())
                    continue;
                std::string name;
                read(ui_lang_file(code_of), nullptr, &name, true);
                found.push_back({code_of, name.empty() ? code_of : name});
                if (found.size() >= UI_LANG_MAX_PACKS) break;
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        std::sort(found.begin() + 1, found.end(),
                  [](const UiLangPack& a, const UiLangPack& b) { return a.code < b.code; });
        // The older single file, if it is there, goes last so the codes above keep their order.
        if (found.size() < UI_LANG_MAX_PACKS) {
            std::string name;
            if (read(L"modmee_language.tsv", nullptr, &name, true))
                found.push_back({UI_LANG_FILE_CODE, name.empty() ? std::string("Custom file") : name});
        }
        packs = std::move(found);
    }
    const std::string& display(const std::string& original) const {
        if (labels.empty()) return original;
        const auto it=labels.find(original);
        return it==labels.end()?original:it->second;
    }
};
thread_local UiLanguage g_ui_language;
// The language the ini asks for. Without the key, the older single file still wins, as before.
void ui_lang_init()
{
    g_ui_language.scan();
    std::string want = ui_lang_safe_code(g_cfg.language);
    if (!g_cfg.language_seen || g_cfg.language.empty())
        want = g_ui_language.known(UI_LANG_FILE_CODE) ? UI_LANG_FILE_CODE : "";
    else if (want == "en" || !g_ui_language.known(want))
        want.clear();
    g_ui_language.load(want);
    logf("creator: menu language '%s'", want.empty() ? "English" : want.c_str());
}
std::wstring cc_w(const std::string& original, bool translate=true)
{
    const auto& s=translate?g_ui_language.display(original):original;
    std::wstring w(s.size() + 1, L'\0');
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), static_cast<int>(w.size()));
    w.resize(n > 0 ? n - 1 : 0);
    return w;
}
constexpr COLORREF CC_KEY = RGB(1, 0, 1);  // the panel's see-through colour
// everything below here is used by the panel thread only
struct CcWin {
    int W = 0, H = 0, scroll = 0, drag = -1, hover_row = -1, hover_tab = -1, last_sel = -1, last_tab = -1, hover_btn = -1;
    uint32_t last_top = 0;
    int hover_who = -1, hover_view = -1;
    float s = 1;
    bool dirty = false, hover_close = false, cmp_held = false;
    int sdrag = -1;            // the scroll bar is held: where on its thumb (pixels from the thumb's top)
    bool hover_sbar = false;   // the mouse is on the scroll bar
    int tscroll = 0;           // shopui.inc: the first tab the strip shows
    int drag_tab = -1;         // the page a slider drag started on
    int hover_kind = -1;       // the mouse is on this kind of the kinds strip (-2 / -3: its arrows)
    bool rehover = false;      // the rows moved under a still mouse (wheel, new page): find what it is on once they settle
    int hover_chip = -1;       // ui1: the mouse is on this "wearing now" chip's x
    ULONGLONG reset_arm = 0;   // ui1: RESET in the top bar was pressed once (a second press within 4 s does it)
    CcView v;
} g_ccw;
void cc_ev(int type, int a = 0, float f = 0)
{
    // Use the panel's displayed rows. The game may already have published a different list.
    const CcView& v = g_ccw.v;
    CcEv e{type, a, f};
    e.dye_session = v.dye_session;
    if (type == 2 || type == 3 || type == 4 || type == 6 || type == 23 || type == 31 || type == 32) {
        if (a < 0 || a >= static_cast<int>(v.rows.size()))
            return;
        e.npc_session = v.npc_session, e.tab = v.tab, e.act = v.rows[a].act, e.arg = v.rows[a].arg;
        e.garment_who = v.who;
        e.npc_controls_who = v.npc_controls_who;
        e.preset_who = v.preset_who;
        e.outfitFp = v.rows[a].outfitFp;
        if (type == 31 || type == 32) {
            e.garment_key = v.rows[a].dye_item;
        } else if ((type == 4 || type == 6) && v.rows[a].garment_pick) {
            if (!v.rows[a].key || v.npc_session || (v.who != 1 && v.who != 2))
                return;
            e.garment_key = v.rows[a].key;
            // A mouse click on a clothing card or swatch is an explicit choice.
            // Arrow and pad navigation still use the cancellable try-on.
            if (type == 6) e.type = 4, e.f = -1.f;
        }
        if ((type == 6 || type == 4) && (v.who == 1 || v.who == 2) && !v.npc_session && v.rows[a].wk == 31)
            e.hair_key = v.rows[a].key, e.hair_who = v.who;
    }
    std::lock_guard<std::mutex> lk(g_ccui.mx);
    if (!g_ccui.ev.empty() && g_ccui.ev.back().type == type && g_ccui.ev.back().a == a && type == 2 && g_ccui.ev.back().matches_row(v)) {
        g_ccui.ev.back().f = f;
        return;
    }
    if (!g_ccui.ev.empty() && g_ccui.ev.back().type == type && g_ccui.ev.back().a == a && (type == 8 || type == 9 || type == 11 || type == 12 || type == 20 || type == 21 || type == 22)) {
        g_ccui.ev.back().f += f;
        return;
    }
    if (g_ccui.ev.size() < 256) {
        // Two clicks can see the same panel before the selection is drawn.
        // Only a consecutive selection of the same haircut counts as a press.
        static uint32_t select_view = 0;
        static int select_row = -1;
        if (type == 6 && e.hair_key && select_view == v.ver && select_row == a)
            e.type = 4, e.f = -1.f;
        select_view = v.ver;
        select_row = e.type == 6 && e.hair_key ? a : -1;
        g_ccui.ev.push_back(e);
    }
}
int cc_px(float v) { return static_cast<int>(std::lround(v * g_ccw.s)); }
std::vector<std::string> cc_chips(const std::string& t)
{
    std::vector<std::string> v(1);
    for (char ch : t)
        if (ch == '|')
            v.emplace_back();
        else
            v.back() += ch;
    return v;
}
#include "shopui.inc"  // the panel drawn as the game's shops are (layout, picture, mouse)
// ---- "Drag on the body": two windows over the game's picture, left of the panel. One catches the mouse (next to
// invisible), one shows the dots (see-through where nothing is drawn, and it never takes the mouse).
struct CgWin {
    HWND catch_w = nullptr, marks_w = nullptr;
    int W = 0, H = 0, GW = 0, GH = 0, hover = -1, drag = -1, axis = 0, lx = 0, ly = 0, ax = 0, ay = 0;
    float sign = 1;
    bool dirty = false, shown = false, alt = false;  // alt: Shift was held when the dot was grabbed
    bool orbit = false;  // the mouse holds the picture itself (no dot): the view turns
    CgPub p;
} g_cgw;
constexpr COLORREF CG_KEY = RGB(1, 0, 1);
void cg_paint()
{
    CgWin& g = g_cgw;
    const CgPub& p = g.p;
    HDC dc = GetDC(g.marks_w);
    if (!dc)
        return;
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, g.W, g.H);
    HGDIOBJ ob = SelectObject(mem, bmp);
    auto shape = [&](int x, int y, int ww, int hh, int rad, COLORREF c, bool round) {
        HBRUSH b = CreateSolidBrush(c);
        HPEN pn = CreatePen(PS_SOLID, 1, c);
        HGDIOBJ o1 = SelectObject(mem, b), o2 = SelectObject(mem, pn);
        if (round)
            Ellipse(mem, x, y, x + ww, y + hh);
        else
            RoundRect(mem, x, y, x + ww, y + hh, rad, rad);
        SelectObject(mem, o1);
        SelectObject(mem, o2);
        DeleteObject(b);
        DeleteObject(pn);
    };
    {
        RECT r{0, 0, g.W, g.H};
        HBRUSH b = CreateSolidBrush(CG_KEY);
        FillRect(mem, &r, b);
        DeleteObject(b);
    }
    const COLORREF TEAL = RGB(141, 243, 214), PINK = RGB(255, 150, 214), DARK = RGB(14, 15, 20), TXT = RGB(234, 234, 242), DIM = RGB(170, 172, 190);
    HFONT f1 = CreateFontW(-cc_px(13), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
    HFONT f2 = CreateFontW(-cc_px(12), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
    SetBkMode(mem, TRANSPARENT);
    auto width = [&](HFONT f, const std::string& str) {
        HGDIOBJ o = SelectObject(mem, f);
        const std::wstring ws = cc_w(str);
        SIZE z{};
        GetTextExtentPoint32W(mem, ws.c_str(), static_cast<int>(ws.size()), &z);
        SelectObject(mem, o);
        return static_cast<int>(z.cx);
    };
    auto text = [&](HFONT f, const std::string& str, int x, int y, int ww, int hh, COLORREF c) {
        RECT r{x, y, x + ww, y + hh};
        HGDIOBJ o = SelectObject(mem, f);
        SetTextColor(mem, c);
        const std::wstring ws = cc_w(str);
        DrawTextW(mem, ws.c_str(), static_cast<int>(ws.size()), &r, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(mem, o);
    };
    const int act = g.drag >= 0 ? g.drag : g.hover;
    for (int i = 0; i < p.n; ++i) {
        if (!p.ok[i] || i == act || g.drag >= 0)  // while dragging: nothing on the body but a thin ring
            continue;
        const int px = static_cast<int>(p.x[i] * g.GW), py = static_cast<int>(p.y[i] * g.GH), r = cc_px(6);
        const bool set = std::fabs(p.hs[i]) > 0.005f || std::fabs(p.vs[i]) > 0.005f || std::fabs(p.as[i]) > 0.005f || std::fabs(p.bs[i]) > 0.005f;
        shape(px - r - 2, py - r - 2, 2 * r + 4, 2 * r + 4, 0, DARK, true);
        shape(px - r, py - r, 2 * r, 2 * r, 0, set ? PINK : TEAL, true);
        shape(px - r / 2, py - r / 2, r, r, 0, DARK, true);
    }
    if (act >= 0 && act < p.n && p.ok[act]) {
        const int px = static_cast<int>(p.x[act] * g.GW), py = static_cast<int>(p.y[act] * g.GH), r = cc_px(g.drag >= 0 ? 7 : 9);
        if (g.drag >= 0) {  // a thin ring, the body shows through its middle
            shape(px - r, py - r, 2 * r, 2 * r, 0, PINK, true);
            shape(px - r + 2, py - r + 2, 2 * r - 4, 2 * r - 4, 0, CG_KEY, true);
        } else {
            shape(px - r - 2, py - r - 2, 2 * r + 4, 2 * r + 4, 0, DARK, true);
            shape(px - r, py - r, 2 * r, 2 * r, 0, PINK, true);
            shape(px - r / 3, py - r / 3, 2 * (r / 3), 2 * (r / 3), 0, RGB(255, 255, 255), true);
        }
        // a small label beside the dot, as wide as its words
        char bl[4][160] = {"", "", "", ""};
        const bool sh = g.drag >= 0 ? g.alt : GetAsyncKeyState(VK_SHIFT) < 0;
        if (p.has[act] & 1)
            snprintf(bl[0], sizeof bl[0], "\xE2\x86\x94 %s %+.2f", p.hname[act], p.hs[act]);
        if (p.has[act] & 2)
            snprintf(bl[1], sizeof bl[1], "\xE2\x86\x95 %s %+.2f", p.vname[act], p.vs[act]);
        if (p.has[act] & 4)
            snprintf(bl[2], sizeof bl[2], "Shift \xE2\x86\x94 %s %+.2f", p.aname[act], p.as[act]);
        if (p.has[act] & 8)
            snprintf(bl[3], sizeof bl[3], "Shift \xE2\x86\x95 %s %+.2f", p.bname[act], p.bs[act]);
        const std::string nm = p.name[act] ? p.name[act] : "";
        const int lh = cc_px(17), pad = cc_px(8);
        int lines = 1, bw = width(f1, nm);
        for (const auto& l : bl)
            if (l[0])
                ++lines, bw = std::max(bw, width(f2, l));
        bw += 2 * pad;
        const int bh = lines * lh + pad;
        const int bx = cc_lay().pw + cc_px(16), by = cc_px(150);  // right of the panel: never over the body
        shape(bx, by, bw, bh, cc_px(8), DARK, false);
        int ly = by + pad / 2;
        text(f1, nm, bx + pad, ly, bw - 2 * pad, lh, PINK);
        for (int q = 0; q < 4; ++q) {
            if (!bl[q][0])
                continue;
            ly += lh;
            const bool live = g.drag >= 0 ? (g.alt == (q >= 2) && g.axis == (q % 2) + 1) : false;
            text(f2, bl[q], bx + pad, ly, bw - 2 * pad, lh, live ? TEAL : (sh == (q >= 2)) ? TXT : DIM);
        }
    } else if (p.on && !p.n) {  // (shop-ui review: not when the dots are off or rest on the look's own body - CgPub{} has n 0 too)
        const std::string t = "No dots: the character's body could not be read right now.";
        const int bw = width(f2, t) + cc_px(20), bh = cc_px(24);
        shape(cc_lay().pw + cc_px(16), cc_px(150), bw, bh, cc_px(8), DARK, false);
        text(f2, t, cc_lay().pw + cc_px(26), cc_px(150), bw - cc_px(20), bh, DIM);
    }
    BitBlt(dc, 0, 0, g.W, g.H, mem, 0, 0, SRCCOPY);
    DeleteObject(f1);
    DeleteObject(f2);
    SelectObject(mem, ob);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(g.marks_w, dc);
}
LRESULT cg_catch(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    CgWin& g = g_cgw;
    if (m == WM_MOUSEWHEEL || m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN || m == WM_MOUSEMOVE)
        cc_view_touched(m);  // VIEWCOVER-2
    switch (m) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(g.hover >= 0 || g.drag >= 0 ? 32649 : 32646)));  // a dot: the hand; the picture: the four arrows
        return TRUE;
    case WM_ERASEBKGND:
        return 1;
    case WM_CAPTURECHANGED:
        g.drag = -1;
        g.orbit = false;
        g.dirty = true;
        return 0;
    case WM_MOUSEWHEEL:
        cc_ev(22, 0, static_cast<short>(HIWORD(wp)) / 120.f);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_RBUTTONDOWN:
    case WM_MOUSEMOVE: {
        const int x = static_cast<short>(LOWORD(lp)), y = static_cast<short>(HIWORD(lp));
        if (g.orbit) {
            if (m == WM_LBUTTONUP) {
                g.orbit = false;
                ReleaseCapture();
            } else if (m == WM_MOUSEMOVE) {
                const float per = 1.f / cc_px(400);
                if (x != g.lx)
                    cc_ev(20, 0, (x - g.lx) * per);
                if (y != g.ly)
                    cc_ev(21, 0, (y - g.ly) * per);
                g.lx = x, g.ly = y;
            }
            return 0;
        }
        if (m == WM_LBUTTONUP) {
            if (g.drag >= 0)
                ReleaseCapture();
            g.drag = -1;
            g.dirty = true;
            return 0;
        }
        if (g.drag >= 0) {
            if (m != WM_MOUSEMOVE)
                return 0;
            int dx = x - g.lx, dy = y - g.ly;
            g.lx = x, g.ly = y;
            if (!g.axis) {  // the first few pixels decide which of the two it is
                g.ax += dx, g.ay += dy;
                const int thr = cc_px(7);
                if (std::abs(g.ax) < thr && std::abs(g.ay) < thr)
                    return 0;
                const int has = (g.drag < g.p.n ? g.p.has[g.drag] : 0) >> (g.alt ? 2 : 0) & 3;
                g.axis = has == 1 ? 1 : has == 2 ? 2 : std::abs(g.ax) >= std::abs(g.ay) ? 1 : 2;
                dx = g.ax, dy = g.ay;
                g.dirty = true;
            }
            const float per = 1.f / cc_px(240);
            if (g.axis == 1 && dx)
                cc_ev(g.alt ? 11 : 8, g.drag, g.sign * dx * per);
            if (g.axis == 2 && dy)
                cc_ev(g.alt ? 12 : 9, g.drag, -dy * per);
            return 0;
        }
        int best = -1;
        long bd = static_cast<long>(cc_px(46)) * cc_px(46);
        for (int i = 0; i < g.p.n; ++i) {
            if (!g.p.ok[i])
                continue;
            const long ddx = static_cast<long>(g.p.x[i] * g.GW) - x, ddy = static_cast<long>(g.p.y[i] * g.GH) - y;
            if (ddx * ddx + ddy * ddy < bd)
                bd = ddx * ddx + ddy * ddy, best = i;
        }
        if (best != g.hover)
            g.dirty = true;
        g.hover = best;
        if (best >= 0 && m == WM_LBUTTONDOWN) {
            g.drag = best;
            g.alt = GetAsyncKeyState(VK_SHIFT) < 0 && (g.p.has[best] & 12);
            g.axis = 0, g.ax = g.ay = 0, g.lx = x, g.ly = y;
            g.sign = g.p.x[best] < g.p.cx - 0.012f ? -1.f : 1.f;  // a dot left of the body's middle: pulling it outward is "more" too
            SetCapture(h);
            g.dirty = true;
        } else if (best >= 0 && m == WM_RBUTTONDOWN)
            cc_ev(10, best);
        else if (best < 0 && m == WM_LBUTTONDOWN) {  // the picture itself: turn the view
            g.orbit = true;
            g.lx = x, g.ly = y;
            SetCapture(h);
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}
// ---- typing (the search box). The game takes the keyboard in a way that leaves no key messages for a window of
// its process, so the letters are heard by a low-level keyboard hook: set only while the editor is open, acted on only
// while a window of the game is in front, and every key is passed on untouched. If the hook cannot be set, the key
// states are polled instead (cc_type_poll).
// One key as the search box takes it: a character, 8 for Backspace, or 0. Ctrl+Z / Ctrl+Y go out as undo / redo.
int cc_type_char(int vk, bool shift, bool ctrl)
{
    if (vk >= 'A' && vk <= 'Z') {
        if (ctrl && (vk == 'Z' || vk == 'Y')) {
            cc_ev(vk == 'Z' ? 14 : 15);
            return 0;
        }
        if (ctrl) return 0;
        return shift ? vk : vk + 32;
    }
    if (vk >= '0' && vk <= '9')
        return shift ? 0 : vk;
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
        return '0' + (vk - VK_NUMPAD0);
    switch (vk) {
    case VK_SPACE:
        return ' ';
    case VK_BACK:
        return 8;
    case VK_OEM_MINUS:
        return shift ? 0 : '-';
    case VK_OEM_7:
        return shift ? 0 : 39;
    case VK_OEM_PERIOD:
        return shift ? 0 : '.';
    }
    return 0;
}
void cc_type_poll(bool active)
{
    static bool was[256] = {};
    static ULONGLONG rep = 0;
    if (!active) {
        memset(was, 1, sizeof was);  // a key held while typing comes on is not a letter
        return;
    }
    auto down = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    const bool ctrl = down(VK_CONTROL), shift = down(VK_SHIFT);
    const ULONGLONG ms = GetTickCount64();
    auto key = [&](int vk) {
        const bool d = down(vk), first = d && !was[vk];
        was[vk] = d;
        bool hit = first;
        if (first)
            rep = ms + 420;
        else if (d && vk == VK_BACK && ms >= rep)  // only Backspace repeats while it is held
            hit = true, rep = ms + 45;
        if (hit)
            if (const int ch = cc_type_char(vk, shift, ctrl))
                cc_ev(13, ch);
    };
    for (int vk = 'A'; vk <= 'Z'; ++vk)
        key(vk);
    for (int vk = '0'; vk <= '9'; ++vk)
        key(vk);
    for (int vk = VK_NUMPAD0; vk <= VK_NUMPAD9; ++vk)
        key(vk);
    for (int vk : {VK_SPACE, VK_BACK, VK_OEM_MINUS, VK_OEM_7, VK_OEM_PERIOD})
        key(vk);
}
HHOOK g_ty_hook = nullptr;
std::atomic<bool> g_ty_active{false};
bool g_ty_shift = false, g_ty_ctrl = false;  // panel thread only (the hook is called on the thread that set it)
LRESULT CALLBACK cc_ty_ll(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION && lp) {
        const KBDLLHOOKSTRUCT* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
        const bool dn = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
        const int vk = static_cast<int>(k->vkCode);
        if (vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_SHIFT)
            g_ty_shift = dn;
        else if (vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_CONTROL)
            g_ty_ctrl = dn;
        else if (dn && g_ty_active.load())
            if (const int ch = cc_type_char(vk, g_ty_shift, g_ty_ctrl))
                cc_ev(13, ch);
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}
LRESULT CALLBACK cc_wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (h == g_cgw.catch_w && h)
        return cg_catch(h, m, wp, lp);
    if (h == g_cgw.marks_w && h)
        return m == WM_ERASEBKGND ? 1 : m == WM_MOUSEACTIVATE ? MA_NOACTIVATE : DefWindowProcW(h, m, wp, lp);
    CcWin& w = g_ccw;
    switch (m) {
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
        return TRUE;
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEWHEEL: {
        POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
        ScreenToClient(h, &pt);
        w.hover_row = -1, w.rehover = true;  // the row under it moves away: no lit row until the list settles
        const CcLay L = su_lay();
        const int notch = static_cast<short>(HIWORD(wp)) > 0 ? -1 : 1;  // wheel down: the next one
        if (pt.x >= L.hx0)
            cc_ev(22, 0, static_cast<short>(HIWORD(wp)) / 120.f);  // over the character: nearer / further
        else if (pt.x < su_rail_w()) {  // over the categories (ui1 snap 2b: the rail at the left edge): the one before / after
            std::vector<int> tops;
            for (int i = 0; i < static_cast<int>(w.v.tabs.size()); ++i)
                if (!su_is_sub(w.v.tabs[i]))
                    tops.push_back(i);
            const int g = su_group_of(w.v, w.v.tab);
            const auto it = std::find(tops.begin(), tops.end(), g);
            if (!tops.empty() && it != tops.end())
                cc_ev(1, tops[(static_cast<int>(it - tops.begin()) + notch + static_cast<int>(tops.size())) % tops.size()]);
        } else if (!w.v.kinds.empty() && pt.y >= L.sub_y && pt.y < L.sub_y + cc_px(30)) {  // over the kinds: the kind before / after
            const int nk = static_cast<int>(w.v.kinds.size());
            cc_ev(24, (std::max(w.v.kind, 0) + notch + nk) % nk);
        } else {
            w.scroll -= static_cast<short>(HIWORD(wp)) * cc_px(58) / 120;
            w.dirty = true;
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (g_suwh.drag) {  // ui1 snap 2: the wheel lost the mouse mid-drag: the colour it had is the last word
            g_suwh.drag = 0, g_suwh.let_go = GetTickCount64();
            su_send_wheel(w.v, true);
        }
        w.drag = -1;
        w.sdrag = -1;
        if (w.cmp_held) {
            w.cmp_held = false;
            cc_ev(17);
        }
        w.dirty = true;
        return 0;
    case WM_RBUTTONDOWN: {  // a slider: right click puts it back at its start
        const CcLay L = su_lay();
        const int row = su_row_at(L, static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)));
        if (row >= 0 && w.v.rows[row].kind == 1 && w.v.rows[row].changed)
            cc_ev(3, row);
        return 0;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_MOUSEMOVE: {
        const int x = static_cast<short>(LOWORD(lp)), y = static_cast<short>(HIWORD(lp));
        {  // ui1 snap 2: the any-colour wheel - a drag on the ring (hue) or the square (strength, brightness): the colour is
           // sent at most once every 100 ms while the mouse moves, and once more when it lets go (that one goes in Undo/recent)
            auto pick = [&](int mode) {
                if (mode == 1) {
                    float a = std::atan2(static_cast<float>(y) - g_suwh.cy, static_cast<float>(x) - g_suwh.cx) * 57.29578f;
                    g_suwh.h = static_cast<int>(std::lround(a < 0 ? a + 360.f : a)) % 360;
                    // Grey has no hue. Give the ring a visible starting colour.
                    if ((g_suwh.t == SU_CUSTOM || g_suwh.t == 17) && (!g_suwh.sv || !g_suwh.vv)) {
                        g_suwh.sv = 100;
                        g_suwh.vv = std::max(g_suwh.vv, 80);
                    }
                } else if (g_suwh.qs > 1) {
                    g_suwh.sv = std::clamp(static_cast<int>(std::lround((x - g_suwh.qx) / g_suwh.qs * 100)), 0, 100);
                    g_suwh.vv = std::clamp(static_cast<int>(std::lround((1.f - (y - g_suwh.qy) / g_suwh.qs) * 100)), 0, 100);
                }
                g_suwh.mine = true;
                w.dirty = true;
            };
            auto send = [&](bool fin) {
                g_suwh.sent = GetTickCount64();
                su_send_wheel(w.v, fin);
            };
            if (g_suwh.drag) {
                if (m == WM_MOUSEMOVE) {
                    pick(g_suwh.drag);
                    if (GetTickCount64() - g_suwh.sent >= 100)
                        send(false);
                } else if (m == WM_LBUTTONUP) {
                    pick(g_suwh.drag);
                    g_suwh.drag = 0, g_suwh.let_go = GetTickCount64();
                    send(true);
                    ReleaseCapture();
                }
                return 0;
            }
            if (m == WM_LBUTTONDOWN) {
                int widx = -1;
                const int wk = su_hit_box(x, y, &widx);
                if ((wk == 11 || wk == 12) && widx == g_suwh.row && widx >= 0 && widx < static_cast<int>(w.v.rows.size())) {
                    const bool in_ring = std::hypot(x - g_suwh.cx, y - g_suwh.cy) >= g_suwh.r0 - 4 * w.s;
                    if (wk == 12 || in_ring) {
                        float h0, s0, v0;
                        g_wheel_session = w.v.dye_session;
                        const auto& card = w.v.rows[widx];
                        g_custom_drag = g_suwh.t == SU_CUSTOM ? card.dye_item : 0;
                        if (g_custom_drag) {
                            h0 = float(card.dye_h); s0 = card.dye_s/100.f; v0 = card.dye_v/100.f;
                        } else su_hc_now(w.v, 0, h0, s0, v0);
                        if (!g_suwh.mine)
                            g_suwh.h = static_cast<int>(std::lround(h0)), g_suwh.sv = static_cast<int>(std::lround(s0 * 100)), g_suwh.vv = static_cast<int>(std::lround(v0 * 100));
                        g_suwh.drag = wk == 12 ? 2 : 1;
                        SetCapture(h);
                        pick(g_suwh.drag);
                        send(false);
                        return 0;
                    }
                } else if (wk == 14) {  // B2: the wheel's Default - the game's own colour
                    cc_ev(30, widx);
                    return 0;
                } else if (wk == 13) {  // a colour used before: at once
                    const int row = widx / 16, k = widx % 16;
                    if (row >= 0 && row < static_cast<int>(w.v.rows.size())) {
                        const auto rec = su_wheel_recent(w.v.rows[row].value);
                        if (k < static_cast<int>(rec.size())) {
                            g_suwh.row = row, g_suwh.t = w.v.rows[row].arg, g_suwh.h = rec[k][0], g_suwh.sv = rec[k][1], g_suwh.vv = rec[k][2];
                            g_suwh.mine = true, g_suwh.let_go = GetTickCount64();
                            send(true);
                            w.dirty = true;
                        }
                    }
                    return 0;
                }
            }
        }
        const CcLay L = su_lay();
        int x0 = 0, x1 = 0;
        cc_track(L, x0, x1);
        const float frac = std::clamp(static_cast<float>(x - x0) / std::max(1, x1 - x0), 0.f, 1.f);
        if (w.sdrag >= 0) {  // the scroll bar is held: the list follows the mouse up and down
            if (m == WM_LBUTTONUP) {
                w.sdrag = -1;
                ReleaseCapture();
            } else if (int bh = 0, by = 0; m == WM_MOUSEMOVE && cc_sbar(L, bh, by))
                w.scroll = cc_sbar_scroll(L, bh, y - w.sdrag);
            w.dirty = true;
            return 0;
        }
        if (w.drag < 0 && !w.cmp_held) {  // the scroll bar: the strip between the list and the panel's edge
            int bh = 0, by = 0;
            const bool on_bar = x >= L.list_x1 && x < L.pw && y >= L.top && y < L.bot && cc_sbar(L, bh, by);
            if (on_bar != w.hover_sbar)
                w.hover_sbar = on_bar, w.dirty = true;
            if (on_bar && m == WM_LBUTTONDOWN) {
                w.sdrag = y >= by && y < by + bh ? y - by : bh / 2;  // held where it was grabbed; a click beside the thumb brings it there
                w.scroll = cc_sbar_scroll(L, bh, y - w.sdrag);
                SetCapture(h);
                w.dirty = true;
                return 0;
            }
        }
        if (m == WM_LBUTTONUP) {
            if (w.drag >= 0 || w.cmp_held)
                ReleaseCapture();  // (a held compare is let go in WM_CAPTURECHANGED)
            w.drag = -1;
            w.dirty = true;
            return 0;
        }
        if (w.drag >= 0) {
            if (m == WM_MOUSEMOVE && w.v.tab == w.drag_tab)  // (the page changed under the drag: that row is another slider now)
                cc_ev(2, w.drag, frac);
            return 0;
        }
        if (w.cmp_held)
            return 0;
        int idx = -1;
        const int kind = su_hit_box(x, y, &idx);
        const uint32_t hoverKey = (kind == 18 || kind == 10 || kind == 11 || kind == 12) &&
            idx >= 0 && idx < static_cast<int>(w.v.rows.size()) ? w.v.rows[idx].dye_item : 0;
        if (kind == 18 || (g_custom_hover && g_custom_hover != hoverKey)) {
            if (g_custom_hover != hoverKey) {
                g_custom_hover = kind == 18 ? hoverKey : 0;
                g_suwh.mine = false;
                w.dirty = true;
            }
            if (kind == 18) {
                if (m == WM_LBUTTONDOWN && hoverKey) cc_ev(31, idx);
                return 0;
            }
        }
        const int hb = kind == 3 ? idx : -1, hw = kind == 2 ? idx : -1, hv = kind == 4 ? idx : -1, tab = kind == 1 ? idx : -1, hp = kind == 6 ? idx : -1;
        const int hk = kind == 7 ? idx : -1;
        const bool close = kind == 5;
        // ui1 snap 2b: a piece card of the grid (or one of its style swatches) is a box of its own; the gaps between cards are nothing
        int row = kind == 10 ? idx : kind ? -1 : su_row_at(L, x, y);
        if (kind == 0 && row >= 0 && row < static_cast<int>(w.v.rows.size()) && su_is_card(w.v.rows[row]))
            row = -1;
        if (hb != w.hover_btn || hw != w.hover_who || hv != w.hover_view || tab != w.hover_tab || row != w.hover_row || close != w.hover_close ||
            hp != g_suh.hover_prompt || hk != w.hover_kind)
            w.dirty = true;
        w.hover_btn = hb, w.hover_who = hw, w.hover_view = hv, w.hover_tab = tab, w.hover_row = row, w.hover_close = close, w.hover_kind = hk;
        g_suh.hover_prompt = hp;
        if (m != WM_LBUTTONDOWN)
            return 0;
        logf("panel: click at %d,%d - box kind %d #%d, row %d", x, y, kind, idx, row);
        if (hw >= 0 || hv >= 0)
            cc_ev(hw >= 0 ? 18 : 19, hw >= 0 ? hw + 1 : hv);
        else if (hb >= 0) {
            if (hb == 1) {
                if (!w.v.can_cmp)
                    return 0;  // (greyed out: nothing to show before / after here)
                w.cmp_held = true;
                SetCapture(h);
                cc_ev(16);
            } else if (hb == 5) {  // ui1: RESET - a first press arms it (PRESS AGAIN), a second within 4 s does it
                if (!w.v.can_reset)
                    return 0;
                const ULONGLONG t = GetTickCount64();
                if (w.reset_arm && t - w.reset_arm < 4000)
                    w.reset_arm = 0, cc_ev(27);
                else
                    w.reset_arm = t;
                w.dirty = true;
            } else if (hb == 6) {  // ui1: WEAR - keeps the piece tried on (as Enter on its row)
                for (int i = 0; i < static_cast<int>(w.v.rows.size()); ++i)
                    if (w.v.rows[i].kind == 6 && w.v.rows[i].value == "trying on") {
                        cc_ev(4, i, -1.f);
                        break;
                    }
            } else if (hb == 7) {  // ui1: SAVE LOOK
                if (w.v.can_save)
                    cc_ev(28, w.v.npc_session);
            } else
                cc_ev(hb == 0 ? 7 : hb == 2 ? 15 : hb == 4 ? 25 : 14);  // (4: SURPRISE ME)
        } else if (close)
            cc_ev(5);
        else if (tab >= 0)
            cc_ev(1, tab);
        else if (hk >= 0)
            cc_ev(24, hk);  // a kind of the kinds strip (or the one its arrow leads to)
        else if (hp >= 0 && hp < static_cast<int>(g_suh.prompts.size())) {  // the buttons at the bottom right can be clicked too
            const SuPrompt& p = g_suh.prompts[hp];
            if (p.ev == 4 || p.ev == 3 || p.ev == 23 || p.ev == 24)
                cc_ev(p.ev, p.a, p.f);
            else if (p.ev == 5)
                cc_ev(5);
        } else if (row >= 0) {
            const CcRow& r = w.v.rows[row];
            const int ry = L.top + cc_row_y(row) - su_scroll_now();
            if (r.kind == 2 || r.kind == 4)
                ;  // words only
            else if (r.kind == 3) {
                if (!r.text.empty() && x >= L.list_x1 - cc_px(100))
                    cc_ev(13, 27);  // "clear"
            } else if (r.kind == 5) {
                const int nc = static_cast<int>(cc_chips(r.text).size());
                const int cx0 = L.list_x0 + cc_px(12), cw = L.list_x1 - L.list_x0 - cc_px(24);
                cc_ev(6, row);
                cc_ev(4, row, static_cast<float>(std::clamp((x - cx0) * nc / std::max(1, cw), 0, nc - 1)));
            } else if (r.kind == 7) {
                const auto chips = su_chips_of(r);
                const int nc = static_cast<int>(chips.size()), cur = std::max(0, static_cast<int>(r.value.find('1')));
                const float pvw = su_opt_vw_page(w.v);
                const int vx0 = L.list_x1 - cc_px(8) - static_cast<int>(pvw > 0 ? pvw : su_opt_vw(r));  // the value: "< Off >" at the row's right
                cc_ev(6, row);
                if (x >= vx0)
                    cc_ev(4, row, static_cast<float>((cur + (x < vx0 + cc_px(60) ? nc - 1 : 1)) % std::max(1, nc)));
            } else if (r.copyClothes && x >= L.list_x1 - cc_px(165)) {
                cc_ev(4, row, 103.f);
            } else if (r.shareable && x >= L.list_x1 - cc_px(218)) {
                cc_ev(4, row, x >= L.list_x1 - cc_px(112) ? 102.f : 101.f);
            } else if (r.kind == 6 && row != w.v.sel)
                cc_ev(6, row);  // only fitted clothing cards become a press in cc_ev
            else if (r.kind != 1)
                cc_ev(4, row, -1.f);
            else {
                cc_ev(6, row);
                if (y >= ry + cc_px(34)) {  // on the bar: the knob follows the mouse
                    w.drag = row;
                    w.drag_tab = w.v.tab;
                    SetCapture(h);
                    cc_ev(2, row, frac);
                }
            }
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}
DWORD WINAPI cc_ui_thread(void*)
{
    ui_lang_init();
    // the panel thread sees the screen in real pixels (the game itself is not DPI-aware: on a 4K screen at 200 % it
    // reads 1818 x 993 and Windows stretches what it draws): the windows made below are drawn sharp at full size.
    using DpiCtx = HANDLE(WINAPI*)(HANDLE);
    if (const auto set_dpi = reinterpret_cast<DpiCtx>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetThreadDpiAwarenessContext")))
        set_dpi(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)));  // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    wchar_t cls[64];
    swprintf(cls, 64, L"ModmeeCreator_%lu_%lu", GetCurrentProcessId(), GetTickCount());
    HINSTANCE hi = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&cc_ui_thread), &hi);
    WNDCLASSW wc{};
    wc.lpfnWndProc = &cc_wndproc;  // ours: the window is destroyed (cc_ui_stop) before this DLL is swapped
    wc.hInstance = hi;
    wc.lpszClassName = cls;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    if (!RegisterClassW(&wc))
        return 0;
    HWND wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, cls, L"Modmee", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, hi, nullptr);
    if (!wnd) {
        UnregisterClassW(cls, hi);
        return 0;
    }
    g_cc_wnd.store(wnd);
    // shopui.inc draws the window with UpdateLayeredWindow: its own see-through-ness per pixel; where nothing is drawn the
    // mouse goes on to the windows below (turning the view, the body dots)
    g_ccw = CcWin{};
    g_cgw = CgWin{};
    if (CC_GRAB) {
        g_cgw.catch_w = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, cls, L"Modmee body", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, hi, nullptr);
        g_cgw.marks_w = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, cls, L"Modmee dots", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, hi, nullptr);
        if (g_cgw.catch_w)
            SetLayeredWindowAttributes(g_cgw.catch_w, 0, 1, LWA_ALPHA);
        if (g_cgw.marks_w)
            SetLayeredWindowAttributes(g_cgw.marks_w, CG_KEY, 175, LWA_COLORKEY | LWA_ALPHA);
    }
    auto cg_hide = [&] {
        if (!g_cgw.shown)
            return;
        if (g_cgw.drag >= 0)
            ReleaseCapture();
        g_cgw.drag = g_cgw.hover = -1;
        ShowWindow(g_cgw.catch_w, SW_HIDE);
        ShowWindow(g_cgw.marks_w, SW_HIDE);
        g_cgw.shown = false;
    };
    HWND game = nullptr;
    uint32_t drawn = 0;
    bool shown = false;
    int lw = 0, lh = 0, lx = 0, ly = 0;
    while (!g_ccui.quit.load()) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 15, QS_ALLINPUT);
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        const int previous_session = g_ccw.v.npc_session;
        const uint32_t previous_controls = g_ccw.v.npc_controls_who;
        {
            std::lock_guard<std::mutex> lk(g_ccui.mx);
            if (g_ccui.view.ver != g_ccw.v.ver || g_ccui.view.open != g_ccw.v.open)
                g_ccw.v = g_ccui.view;
            if (g_ccui.grab.ver != g_cgw.p.ver) {
                g_cgw.p = g_ccui.grab;
                g_cgw.dirty = true;
            }
        }
        const CcView& v = g_ccw.v;
        // A story handoff can rebuild the part sliders even while the same NPC stays on the copy.
        // Release outside the queue lock because capture changes can send events.
        if (g_ccw.drag >= 0 && (v.npc_session != previous_session || v.npc_controls_who != previous_controls)) {
            g_ccw.drag = -1;
            if (GetCapture() == wnd)
                ReleaseCapture();
        }
        if (!game || !IsWindow(game)) {
            std::pair<HWND, long> best{nullptr, 0};
            EnumWindows(&cc_enum, reinterpret_cast<LPARAM>(&best));
            game = best.first;
        }
        const HWND fg = GetForegroundWindow();
        const bool want = v.open && game && (fg == game || fg == wnd);
        if (!want && g_ty_hook) {
            UnhookWindowsHookEx(g_ty_hook);
            g_ty_hook = nullptr;
            g_ty_active = false;
        }
        if (!want) {
            cg_hide();
            if (shown) {
                if (g_ccw.drag >= 0)
                    ReleaseCapture();
                ShowWindow(wnd, SW_HIDE);
                shown = false;
                if (fg == wnd && game)
                    SetForegroundWindow(game);  // the game hears keys and mouse again
            }
            continue;
        }
        RECT cr{};
        POINT o{0, 0};
        GetClientRect(game, &cr);
        ClientToScreen(game, &o);
        g_ccw.s = std::clamp(cr.bottom / 1080.f, 0.75f, 2.5f);
        const int W = cr.right, H = cr.bottom;  // the whole game window: a screen of its own
        const int x = o.x, y = o.y;
        if (W < 900 || H < 500)
            continue;
        if (cr.bottom > 0)
            g_ccui.aspect.store(static_cast<float>(cr.right) / cr.bottom);
        const bool moved = !shown || W != lw || H != lh || x != lx || y != ly;
        static ULONGLONG fade_t0 = 0;  // shop-ui: the panel fades in when it comes up
        if (!shown)
            fade_t0 = GetTickCount64();
        const ULONGLONG fade_ms = GetTickCount64() - fade_t0;
        if (fade_ms < 200)
            g_ccw.dirty = true;
        if (moved) {
            g_ccw.W = W;
            g_ccw.H = H;
            SetWindowPos(wnd, HWND_TOPMOST, x, y, W, H, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            shown = true;
            lw = W, lh = H, lx = x, ly = y;
        }
        if (fg == game) {  // open and the game is the active window: take keys and mouse away from it
            ClipCursor(nullptr);
            SetForegroundWindow(wnd);
        }
        {  // typing counts while the editor is up and any window of the game is the one in front
            DWORD fpid = 0;
            if (const HWND f2 = GetForegroundWindow())
                GetWindowThreadProcessId(f2, &fpid);
            const bool front = fpid == GetCurrentProcessId();
            if (!g_ty_hook) {
                g_ty_shift = g_ty_ctrl = false;  // a Shift let go while nothing listened is not held
                g_ty_hook = SetWindowsHookExW(WH_KEYBOARD_LL, &cc_ty_ll, GetModuleHandleW(nullptr), 0);
            }
            g_ty_active = g_ty_hook && front;
            cc_type_poll(!g_ty_hook && front);  // the key-state way only when the hook could not be set
        }
        {  // the search box's caret blinks: the page is drawn again at each half beat while one is on it
            static ULONGLONG beat = 0;
            const ULONGLONG nb = GetTickCount64() / 530;
            if (nb != beat) {
                beat = nb;
                for (const auto& r : v.rows)
                    if (r.kind == 3) {
                        g_ccw.dirty = true;
                        break;
                    }
            }
        }
        if (moved || v.ver != drawn || g_ccw.dirty) {
            g_ccw.dirty = false;
            if (v.ver != drawn)
                g_ccw.rehover = true;  // a new page or new rows under a mouse that has not moved
            if (su_render(v, g_ccw, W, H))
                su_present(wnd, x, y, fade_ms < 180 ? static_cast<int>(40 + 215 * fade_ms / 180) : 255);
            drawn = v.ver;
            if (g_sua.busy)  // the list or the bar is still on its way
                g_ccw.dirty = true;
            else if (g_ccw.rehover) {  // settled: light what the mouse is on now, as a move there would
                g_ccw.rehover = false;
                // (review: not while a slider, the scroll bar, the view or a dot is held - a made-up move would drag it again)
                const bool held = GetCapture() || g_ccw.drag >= 0 || g_ccw.sdrag >= 0 || g_ccw.cmp_held;
                POINT cp{};
                RECT wr{};
                if (!held && GetCursorPos(&cp) && GetClientRect(wnd, &wr) && ScreenToClient(wnd, &cp) && PtInRect(&wr, cp) && WindowFromPoint([&] {
                        POINT sp = cp;
                        ClientToScreen(wnd, &sp);
                        return sp;
                    }()) == wnd)
                    PostMessageW(wnd, WM_MOUSEMOVE, 0, MAKELPARAM(cp.x, cp.y));
            }
        }
        // Under the panel's see-through middle: the dots, and under them the window that takes the mouse there
        // (a dot is dragged, the picture itself turns the view). Both lie below the panel, so its bars cover them.
        const int gw = cc_lay().hx1, gh = cr.bottom;
        if (CC_GRAB && g_cgw.catch_w && g_cgw.marks_w && gw > 200) {
            if (!g_cgw.shown || moved || gw != g_cgw.W || gh != g_cgw.H) {
                g_cgw.W = gw, g_cgw.H = gh, g_cgw.GW = cr.right, g_cgw.GH = cr.bottom;
                SetWindowPos(g_cgw.marks_w, wnd, o.x, o.y, gw, gh, SWP_NOACTIVATE | SWP_SHOWWINDOW);
                SetWindowPos(g_cgw.catch_w, g_cgw.marks_w, o.x, o.y, gw, gh, SWP_NOACTIVATE | SWP_SHOWWINDOW);
                g_cgw.shown = true;
                g_cgw.dirty = true;
            }
            if (g_cgw.dirty) {
                g_cgw.dirty = false;
                cg_paint();
            }
        } else
            cg_hide();
    }
    if (g_ty_hook)
        UnhookWindowsHookEx(g_ty_hook);
    g_ty_hook = nullptr, g_ty_active = false;
    const bool mine = GetForegroundWindow() == wnd;
    if (g_cgw.drag >= 0)
        ReleaseCapture();
    if (g_cgw.catch_w)
        DestroyWindow(g_cgw.catch_w);
    if (g_cgw.marks_w)
        DestroyWindow(g_cgw.marks_w);
    g_cgw.catch_w = g_cgw.marks_w = nullptr;
    g_cc_wnd.store(nullptr);
    su_free();
    DestroyWindow(wnd);
    if (mine && game && IsWindow(game))
        SetForegroundWindow(game);
    UnregisterClassW(cls, hi);
    return 0;
}
void cc_ui_start()
{
    tb_init();  // ui2: the pictures' folder, set once before the panel's thread reads it
    if (g_ccui.th)
        return;
    g_ccui.quit.store(false);
    g_ccui.th = CreateThread(nullptr, 0, &cc_ui_thread, nullptr, 0, nullptr);
}
void cc_ui_stop()
{
    if (!g_ccui.th)
        return;
    g_ccui.quit.store(true);
    WaitForSingleObject(g_ccui.th, INFINITE);  // its window procedure lives in this DLL: never leave before it is gone
    CloseHandle(g_ccui.th);
    g_ccui.th = nullptr;
}

// ---- measuring what each control moves (needs the skeleton reader) -----------------
struct CcMeas {
    int st = 0;  // 0 off, 1 baseline, 2 set, 3 read, 4 settle
    size_t k = 0;
    int wait = 0, frames = 0, slots = 0;
    uintptr_t ped = 0, store = 0;
    std::vector<Dof> dofs;
    std::vector<float> base, lo, hi;
    std::vector<std::string> names;
    std::vector<CcCtl> out;
    float old = 0;
    bool had = false;
    double t0 = 0;
} g_ccm;
void cc_meas_start() { g_cc_note = "This build cannot measure; it uses the list that came with it."; }
void cc_meas_tick() {}
void cc_meas_end(const char*) {}

// ---- the pages and the keys (game thread) --------------------------------------------------------
// The pages come in the order a character is made: pick a person to start from, shape the face, shape the body
// (the whole body first, then part by part), clothes and motion, and the saved characters.
enum CcPage { P_BODY = -1, P_PEOPLE = -2, P_FACE = -3, P_EXTRA = -4, P_SAVED = -5, P_PELOOK = -6, P_WD = -7 };  // P_WD .. P_WD-4: the wardrobe pages
constexpr int P_WHO = -30;        // ui1 (12-11): the Character page (who is in the editor; ui1.inc)
constexpr int A_WHO_CARD = 900;   // ui1: a card of the Character page (arg 1 Lucia, 2 Jason, 3 any person, 4 the nearest)
constexpr int A_HC_PRESET = 902;  // ui1: any colour's presets row (arg: hair 0 / beard 1; the chip: the preset)
constexpr int A_HC_GROUP = 903, A_HC_PART = 904, A_HC_VIEW = 905;
constexpr int A_FREEZE_POSE = 907;
constexpr int A_HC_MODE = 908;
bool cc_is_wd(int pg) { return pg <= P_WD && pg > P_WD - WD_NPAGES; }
int cc_wd_index(int pg) { return P_WD - pg; }
enum CcAct {
    A_NONE, A_SIZE, A_JG, A_CF, A_GN, A_FS, A_CTL, A_PAIR, A_FAT, A_MUSCLE, A_SKIN, A_WET, A_WARMTH,  // sliders
    A_MEASURE, A_RESET_ALL, A_NAKED, A_GLASSES, A_HEADFROM, A_FACEFROM, A_FS_RESET, A_PERSON, A_OWN, A_NEAREST, A_FSEX, A_FAGE, A_FSKIN, A_RANDOM_PERSON,
    A_RANDOM_BODY, A_RANDOM_FACE, A_RESET_BODY, A_SLOT_NEW, A_SLOT, A_READ_ALL, A_SEARCH, A_NPC, A_NPC_NEAR,
    A_PE_SIZE, A_PE_CTL, A_PE_SAVE, A_PE_RESET, A_PE_LOOK, A_PE_SKIN,  // a person of the world in the editor: sliders, Save, Reset, their look
    A_WD_KIND, A_WD_PIECE, A_WD_NONE, A_WD_OWN, A_WD_RESET, A_WD_ALL, A_WD_JUMP,  // the wardrobe pages (wear_ui.inc)
    A_PE_SLOT, A_PE_SLOT_NEW,
    A_SETTING,  // shop-ui: a row of the Settings page (the trainer menu's pages in the editor)  // a person of the world: a saved character put on them, they saved as a character
    A_SURPRISE_WD, A_SURPRISE_PART, A_SURPRISE_ALL,  // shop-ui (12-10): "Surprise me" on a wardrobe page, a body part page, the whole character
    A_OUTFIT, A_OUTFIT_NEW,  // shop-ui (12-10): a saved outfit put on, the outfit worn now saved
    A_HC, A_HC_ON, A_HC_TIP,  // any colour for hair and beard (haircol.inc): a slider (arg: target * 16 + which), the two switches (arg: target)
    A_MARKS,  // #6 freckles and moles of a person's look (the Body page; arg: 0 face, 1 upper body, 2 legs): chip 0 as the look has them, 1 off
    A_ORIGINAL,  // "Back to the original Lucia / Jason" (orig.inc, issue #14)
    A_REPAIR_BODY,
    A_LOOK_CLOTHES,  // the look page's "Their clothes too" switch (lc_*, 12-11)
    A_WD_DEFAULT,  // ui2: a category's Default card - Lucia's / Jason's default outfit's pieces of that kind, a person's own (cat_reset.inc)
    A_DEFAULTS,  // "Return to Defaults": the first row of every category page - only that category goes back (cc_defaults)
    A_IX_PASTE, A_IX_EXPORT, A_IX_OPEN, A_IX_FILE, A_IX_REVEAL,
    A_CM, A_CM_PIECE, A_CM_RESET,  // clothmesh.inc: the shape of a worn piece (a row per region), which piece, that piece back as made
    A_PP_OUTFIT,  // the Outfits page: a person of the list's own clothes as one pick (issue #16)
    A_WD_HAIR_FIT,
    A_BP_OPEN, A_BP_PICK, A_BP_APPLY, A_BP_CANCEL, A_BP_WHOLE, A_BP_BASE
};
struct CcState {
    bool open = false, loaded = false, cmp = false;
    int page = P_PEOPLE;
    int sel = 0;
    int f_sex = 1, f_age = 0, f_skin = 0;  // the people list's filters: 0 any; sex 1 women 2 men
    uint32_t f_who = 0;  // the character the Show filter was last set up for: men first for Jason, women first for Lucia
    uint32_t ver = 0, top = 0;
    std::string last_sig, search;
} g_cc;
struct CcKey {
    bool was = false;
    double since = 0, next = 0;
    bool fresh = false;  // this tick's hit was a new press, not a repeat
};
// as if pressed, and the game counted as the window in front meanwhile, so the keyboard and pad paths can be driven
// while the game runs in the background. Nothing sets it in the public build (no command reader there).
struct HcKeys {  // the colour wheel moved by the arrow keys: the last move (the let-go step runs 0.8 s after it)
    int h = 0, s = 0, v = 0;
    bool dirty = false;
    double at = 0;
    int t = 0;
} g_hc_keys;
struct CcFake {
    int vk = 0;
    uint32_t pad = 0;
    double key_until = 0, pad_until = 0;
} g_ccfake;
// one press, then repeats while held
bool cc_key(int vk, CcKey& k, bool repeat)
{
    const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0 || (vk == g_ccfake.vk && g_now < g_ccfake.key_until);
    bool hit = false;
    k.fresh = false;
    if (down && !k.was) {
        hit = true;
        k.fresh = true;
        k.since = g_now;
        k.next = g_now + 0.35;
    } else if (down && repeat && g_now >= k.next) {
        hit = true;
        k.next = g_now + (g_now - k.since > 1.5 ? 0.03 : 0.08);
    }
    k.was = down;
    return hit;
}
// ---- the pad (owner 12-09: "Add controller support to the menu please") --------------------------
// The buttons come from the trainer page when the game's input layer provides one (a page at 0x5A524F580000: Zettrox's
// controller hold for the Z-ROX trainer, GPL-3.0): every pad the game reads (XInput pads, DualShock 4, DualSense). While
// the editor is open we say so there, and the input layer keeps the D-pad, A, B, LB and RB from the game, so they only
// work the editor. Without it, read the controller independently of the game.
// The Windows controller poll runs on its own thread: XInput can take 67 ms
// to answer about a slot with no pad, and the game's thread must never wait for that.
namespace cpad {
constexpr uint32_t START = 0x1, VIEW = 0x2, A = 0x4, B = 0x8, X = 0x10, Y = 0x20, UP = 0x40, DOWN = 0x80, LEFT = 0x100, RIGHT = 0x200,
                   LB = 0x400, RB = 0x800, L3 = 0x1000, R3 = 0x2000;
constexpr uintptr_t PAGE = 0x5A524F580000ull;
constexpr uint32_t MAGIC = 0x5A524F58u;
}  // namespace cpad
struct CcPadPage {  // the page's layout (version 1): five 32-bit fields
    volatile LONG magic, version, buttons, menu_open, heartbeat;
};
struct CcPad {
    CcPadPage* page = nullptr;
    double page_next = 0;
    bool told_none = false, seen = false;
    bool held = false;            // we said on the page that a menu is open
    uint32_t closing = 0;  // just the gesture that closed F5
    uint64_t closing_until = 0;
    uint32_t was = 0, mute = 0;   // mute: down when the editor opened or closed; such a button counts again once let go
    double since[16] = {}, next[16] = {};
    double a_at = -1;             // A went down on a slider at (held 0.5 s: the slider goes back to its start)
    int a_sel = -1, a_page = -1;
    uint32_t tab_btn = 0;         // the bumper that changed the page and is still down, the page it left
    int tab_from = -1, tab_sel = 0;
    double used = -1e9, kb = -1e9;  // the last time the pad / the keyboard worked the editor
    double last = 0;
    std::string combo_s = "\x01";
    uint32_t combo = 0, combo_last = 0;  // combo_last: the button that must be pressed last
    HANDLE th = nullptr;
    std::atomic<bool> quit{false}, want{false}, direct{false};
    std::atomic<uint32_t> xb{0};
    enum Source { Waiting, Xbox, Missing, PlayStation };
    std::atomic<int> rx{0}, ry{0}, xs{Waiting};
} g_cpad;
struct CcPadHit {
    bool up = false, dn = false, lf = false, rt = false, a = false, a_down = false, b = false, lb = false, rb = false, r3 = false, toggle = false;
    bool lr_fresh = false;  // Left / Right is a new press this tick (not a repeat)
    float turn = 0, zoom = 0;  // the right stick, already times the tick's length
};
// "RB+RIGHT", "rb + dpad_right", "L3+R3"...: the buttons that open and close the editor together; 0 = none ("off", unknown names)
uint32_t cc_pad_combo(const std::string& s, uint32_t* last)
{
    struct N {
        const char* n;
        uint32_t b;
    };
    static const N names[] = {{"A", cpad::A},       {"B", cpad::B},         {"X", cpad::X},         {"Y", cpad::Y},         {"LB", cpad::LB},
                              {"RB", cpad::RB},     {"L3", cpad::L3},       {"R3", cpad::R3},       {"UP", cpad::UP},       {"DOWN", cpad::DOWN},
                              {"LEFT", cpad::LEFT}, {"RIGHT", cpad::RIGHT}, {"START", cpad::START}, {"MENU", cpad::START}, {"VIEW", cpad::VIEW},
                              {"BACK", cpad::VIEW}};
    uint32_t m = 0;
    int parts = 0;
    std::string t;
    for (size_t i = 0; i <= s.size(); ++i) {
        const char ch = i >= s.size() ? '+' : (s[i] >= 'a' && s[i] <= 'z') ? static_cast<char>(s[i] - 32) : s[i];
        if (ch == '+' || ch == ',' || ch == ' ' || ch == '\t') {
            if (t.rfind("DPAD", 0) == 0)
                t.erase(0, 4);
            if (!t.empty()) {
                uint32_t b = 0;
                for (const N& n : names)
                    if (t == n.n)
                        b = n.b;
                if (!b)
                    return 0;
                m |= b;
                ++parts;
                if (last)
                    *last = b;  // the one pressed last, while the others are held
            }
            t.clear();
        } else if (ch != '_' && ch != '-')
            t += ch;
    }
    int bits = 0;
    for (uint32_t x = m; x; x &= x - 1)
        ++bits;
    return parts >= 2 && bits >= 2 ? m : 0;  // one button alone (also "RB+RB") would also be the game's
}
CcPadPage* cc_pad_page()
{
    if (g_cpad.page || g_now < g_cpad.page_next)
        return g_cpad.page;
    g_cpad.page_next = g_now + 5.0;
    MEMORY_BASIC_INFORMATION mi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(cpad::PAGE), &mi, sizeof mi) == sizeof mi && mi.State == MEM_COMMIT &&
        !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) && (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE))) {
        auto* p = reinterpret_cast<CcPadPage*>(cpad::PAGE);
        if (static_cast<uint32_t>(p->magic) == cpad::MAGIC) {
            g_cpad.page = p;
            logf("pad: the trainer page is there (version %ld): every pad the game reads works the editor, and while it is open the D-pad, A, B, LB and RB are kept from the game",
                 static_cast<long>(p->version));
            return p;
        }
    }
    if (!g_cpad.told_none && g_now > 60) {
        g_cpad.told_none = true;
        logf("pad: no trainer page, using Windows controllers and the game's input lock");
    }
    return nullptr;
}
// Standalone PlayStation input for runners without a trainer page. Read only
// recognized gamepads, shared with the game. Never change controller mode,
// install a window hook or replace the game's raw input registration.
namespace cpad {
struct Sample {
    uint32_t buttons;
    int rx, ry;
};
bool gamepad(unsigned vendor, unsigned product, unsigned page, unsigned usage)
{
    return page == 1 && (usage == 4 || usage == 5) && vendor == 0x054c &&
           (product == 0x0df2 || product == 0x0ce6 || product == 0x05c4 || product == 0x09cc);
}
bool decode(unsigned product, const uint8_t* r, size_t n, Sample& out)
{
    const bool sense = product == 0x0df2 || product == 0x0ce6;
    if (!sense && product != 0x05c4 && product != 0x09cc) return false;
    if (!r || n < 10) return false;
    unsigned sticks = 1, keys = 5;
    if (sense && r[0] == 0x31 && n == 78) {        // DualSense Bluetooth, full
        sticks = 2;
        keys = 9;
    } else if (!sense && r[0] == 0x11 && n == 78) { // DualShock 4 Bluetooth, full
        sticks = 3;
        keys = 7;
    } else if (r[0] == 1 && (n == 64 || n == 10 || n == 78)) {
        // USB or the short Bluetooth report (Windows can pad it to 78).
        if (sense && n == 64) keys = 8;
    } else return false;

    constexpr uint32_t hat[] = {UP, UP|RIGHT, RIGHT, RIGHT|DOWN, DOWN, DOWN|LEFT, LEFT, LEFT|UP, 0};
    unsigned d = r[keys] & 15;
    if (d >= std::size(hat)) return false;
    uint32_t b = hat[d];
    constexpr uint32_t map[] = {X, A, B, Y, LB, RB, 0, 0, VIEW, START, L3, R3};
    unsigned bits = (r[keys] >> 4) | (unsigned(r[keys + 1]) << 4);
    for (unsigned i = 0; i < std::size(map); ++i)
        if (bits & (1u << i)) b |= map[i];
    auto axis = [](int v) { return (2 * v - 255) * 32767 / 255; };
    out = {b, axis(r[sticks + 2]), -axis(r[sticks + 3])};
    return true;
}

// The input thread owns the event, request and buffer for the entire read.
// Wait in short slices so disconnects, focus changes and DLL unload stay safe.
struct SonyReader {
    HANDLE file = INVALID_HANDLE_VALUE;
    OVERLAPPED io{};
    uint8_t report[128]{};
    unsigned product = 0;
    bool pending = false;
    ULONGLONG last = 0;

    bool active() const { return file != INVALID_HANDLE_VALUE; }
    void close()
    {
        if (!active()) return;
        if (pending) {
            DWORD n;
            CancelIoEx(file, &io);
            GetOverlappedResult(file, &io, &n, TRUE);
            pending = false;
        }
        CloseHandle(file);
        CloseHandle(io.hEvent);
        file = INVALID_HANDLE_VALUE;
        io = {};
    }
    ~SonyReader() { close(); }
    void find()
    {
        UINT count = 0;
        if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 || !count) return;
        std::vector<RAWINPUTDEVICELIST> list(count);
        const UINT got = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
        if (got > list.size()) return; // retry on a hotplug during enumeration
        for (UINT i = 0; i < got; ++i) {
            if (list[i].dwType != RIM_TYPEHID) continue;
            HANDLE h = list[i].hDevice;
            RID_DEVICE_INFO info{};
            UINT size = info.cbSize = sizeof(info);
            if (GetRawInputDeviceInfoW(h, RIDI_DEVICEINFO, &info, &size) == UINT(-1)) continue;
            const auto& id = info.hid;
            if (!gamepad(id.dwVendorId, id.dwProductId, id.usUsagePage, id.usUsage)) continue;
            wchar_t path[1024]{};
            size = UINT(std::size(path));
            if (GetRawInputDeviceInfoW(h, RIDI_DEVICENAME, path, &size) >= std::size(path)) continue;
            file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
            if (!active()) continue;
            io.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!io.hEvent) {
                CloseHandle(file);
                file = INVALID_HANDLE_VALUE;
                return;
            }
            product = id.dwProductId;
            last = GetTickCount64();
            return;
        }
    }
    bool poll(Sample& sample)
    {
        DWORD n = 0;
        if (!pending) {
            if (!ReadFile(file, report, sizeof(report), &n, &io) && GetLastError() != ERROR_IO_PENDING) {
                close();
                return false;
            }
            pending = true;
        }
        if (WaitForSingleObject(io.hEvent, 10) == WAIT_TIMEOUT) {
            if (GetTickCount64() - last >= 250) close();
            return false;
        }
        if (!GetOverlappedResult(file, &io, &n, FALSE)) {
            close();
            return false;
        }
        pending = false;
        if (!decode(product, report, n, sample)) {
            if (GetTickCount64() - last >= 250) close();
            return false;
        }
        last = GetTickCount64();
        return true;
    }
};
}  // namespace cpad
DWORD WINAPI cc_pad_thread(LPVOID)
{
    typedef DWORD(WINAPI * XGet)(DWORD, void*);
    XGet get = nullptr;
    HMODULE m = GetModuleHandleW(L"xinput1_4.dll");
    if (!m)
        m = LoadLibraryExW(L"xinput1_4.dll", nullptr, 0x00000800 /* LOAD_LIBRARY_SEARCH_SYSTEM32 */);
    if (m)
        get = reinterpret_cast<XGet>(GetProcAddress(m, "XInputGetState"));
    struct {
        DWORD packet;
        WORD buttons;
        BYTE lt, rt;
        SHORT lx, ly, rx, ry;
    } st{};
    struct Map {
        WORD x;
        uint32_t p;
    };
    static const Map map[] = {{0x0001, cpad::UP}, {0x0002, cpad::DOWN}, {0x0004, cpad::LEFT}, {0x0008, cpad::RIGHT}, {0x0010, cpad::START},
                              {0x0020, cpad::VIEW}, {0x0040, cpad::L3}, {0x0080, cpad::R3}, {0x0100, cpad::LB}, {0x0200, cpad::RB},
                              {0x1000, cpad::A}, {0x2000, cpad::B}, {0x4000, cpad::X}, {0x8000, cpad::Y}};
    int slot = -1;
    cpad::SonyReader sony;
    ULONGLONG scan = 0;
    const auto clear = [] {
        g_cpad.xb.store(0);
        g_cpad.rx.store(0);
        g_cpad.ry.store(0);
        g_cpad.xs.store(CcPad::Missing);
    };
    while (!g_cpad.quit.load()) {
        if (!g_cpad.want.load()) {
            clear();
            sony.close();
            slot = -1;
            scan = 0;
            Sleep(50);
            continue;
        }
        if (slot < 0 && !sony.active() && GetTickCount64() >= scan) {
            for (DWORD s = 0; get && s < 4 && !g_cpad.quit.load(); ++s) {
                if (get(s, &st) == ERROR_SUCCESS) {
                    slot = static_cast<int>(s);
                    break;
                }
            }
            if (slot < 0 && g_cpad.direct.load()) sony.find();
            scan = GetTickCount64() + 1000;
        }
        if (sony.active()) {
            if (!g_cpad.direct.load()) sony.close();
            cpad::Sample sample{};
            if (sony.active() && sony.poll(sample)) {
                g_cpad.xb.store(sample.buttons);
                g_cpad.rx.store(sample.rx);
                g_cpad.ry.store(sample.ry);
                g_cpad.xs.store(CcPad::PlayStation);
            } else if (!sony.active()) clear();
            continue;
        }
        if (slot < 0 || !get || get(static_cast<DWORD>(slot), &st) != ERROR_SUCCESS) {
            slot = -1;
            clear();
            Sleep(20);
            continue;
        }
        uint32_t b = 0;
        for (const Map& e : map)
            if (st.buttons & e.x)
                b |= e.p;
        g_cpad.xb.store(b);
        g_cpad.rx.store(st.rx);
        g_cpad.ry.store(st.ry);
        g_cpad.xs.store(CcPad::Xbox);
        Sleep(8);
    }
    return 0;
}
void cc_pad_release()  // the input layer gives the buttons back to the game
{
    if (g_cpad.page && g_cpad.held)
        InterlockedExchange(&g_cpad.page->menu_open, 0);
    g_cpad.held = false;
}
void cc_pad_stop()  // before this DLL goes: the thread runs code of it
{
    cc_pad_release();
    if (!g_cpad.th)
        return;
    g_cpad.quit.store(true);
    WaitForSingleObject(g_cpad.th, INFINITE);
    CloseHandle(g_cpad.th);
    g_cpad.th = nullptr;
}
// Every tick, open or not. front: a window of the game is the one in front.
CcPadHit cc_pad_tick(bool front)
{
    CcPadHit h;
    const double dt = std::clamp(g_now - g_cpad.last, 0.0, 0.1);
    g_cpad.last = g_now;
    if (!g_cfg.pad) {
        cc_pad_release();
        g_cpad.want.store(false);
        g_cpad.was = g_cpad.mute = 0;
        return h;
    }
    CcPadPage* pg = cc_pad_page();
    g_cpad.direct.store(!pg);
    if (!g_cpad.th) {
        g_cpad.quit.store(false);
        g_cpad.th = CreateThread(nullptr, 0, &cc_pad_thread, nullptr, 0, nullptr);
    }
    g_cpad.want.store(g_cc.open || !pg);  // the sticks are only wanted in the editor; the buttons too when there is no page
    const int source = g_cpad.xs.load();
    const char* device = source == CcPad::PlayStation ? "PlayStation HID" :
                         source == CcPad::Xbox ? "XInput" : "none";
    static int last_source = CcPad::Waiting;
    if (!pg && source != last_source) {
        logf("pad: Windows controller source = %s", device);
        last_source = source;
    }
    const uint32_t b = (pg ? static_cast<uint32_t>(pg->buttons) : g_cpad.xb.load()) | (g_now < g_ccfake.pad_until ? g_ccfake.pad : 0u);
    const uint32_t fresh = b & ~g_cpad.was;
    g_cpad.was = b;
    g_cpad.mute &= b;
    if (!(b & g_cpad.tab_btn))
        g_cpad.tab_btn = 0;
    if (b && !g_cpad.seen) {
        g_cpad.seen = true;
        logf("pad: first buttons seen (%04x, from %s)", b, pg ? "the trainer page" : device);
    }
    if (g_cpad.combo_s != g_cfg.pad_open) {
        g_cpad.combo_s = g_cfg.pad_open;
        g_cpad.combo_last = 0;
        g_cpad.combo = cc_pad_combo(g_cpad.combo_s, &g_cpad.combo_last);
        logf("pad: %s opens and closes the editor (the last one pressed while the others are held)%s", g_cpad.combo_s.c_str(),
             g_cpad.combo ? "" : " - not a combination of two or more known buttons: off");
    }
    const uint32_t c = g_cpad.combo;
    // all down, the last-named one just now (a mute does not count here: closing again works while one is still held). Only in
    // that order: the game's own partner switch is the other way round (D-pad Right held for its menu, then RB), and must never
    // open the editor.
    if (c && (b & c) == c && (fresh & g_cpad.combo_last)) {
        if (front) {
            h.toggle = true;
            g_cpad.used = g_now;
        }
        g_cpad.mute |= b;  // nothing that is down now does more until it is let go
        return h;
    }
    if (!g_cc.open || !front)
        return h;
    auto hit = [&](uint32_t bit, bool repeat) {
        if (!(b & bit) || (g_cpad.mute & bit))
            return false;
        int i = 0;
        while (i < 15 && !((bit >> i) & 1u))
            ++i;
        if (fresh & bit) {
            g_cpad.since[i] = g_now;
            g_cpad.next[i] = g_now + 0.35;
            return true;
        }
        if (repeat && g_now >= g_cpad.next[i]) {
            g_cpad.next[i] = g_now + (g_now - g_cpad.since[i] > 1.5 ? 0.03 : 0.08);
            return true;
        }
        return false;
    };
    h.up = hit(cpad::UP, true);
    h.dn = hit(cpad::DOWN, true);
    h.lf = hit(cpad::LEFT, true);
    h.rt = hit(cpad::RIGHT, true);
    h.lr_fresh = (h.lf || h.rt) && (fresh & (cpad::LEFT | cpad::RIGHT));
    h.a = hit(cpad::A, false);
    h.a_down = (b & cpad::A) && !(g_cpad.mute & cpad::A);
    h.b = hit(cpad::B, false);
    h.lb = hit(cpad::LB, false);
    h.rb = hit(cpad::RB, false);
    h.r3 = hit(cpad::R3, false);
    auto dzf = [](float f, float d) {
        f = std::clamp(f, -1.f, 1.f);
        return std::fabs(f) < d ? 0.f : (f - std::copysign(d, f)) / (1.f - d);
    };
    if (source == CcPad::Xbox || (!pg && source == CcPad::PlayStation)) {
        h.turn = dzf(g_cpad.rx.load() / 32767.f, 0.25f) * static_cast<float>(dt);
        h.zoom = dzf(g_cpad.ry.load() / 32767.f, 0.25f) * static_cast<float>(dt);
    } else if (pg && g_cpad.seen) {
        // owner 12-10: "right stick isnt properly adjust the viewport" - a DualSense (or any pad that is not an Xbox one) has
        // no XInput slot, and the trainer page carries buttons only: its stick is read the way the game reads it, from the
        // game's own right-stick axes (PAD::GET_CONTROL_NORMAL, group 0). The game gets the stick too (it always did: only
        // the D-pad, A, B, LB and RB are kept from it). Only once a pad button was seen in this run: Larp turns a captured
        // mouse into the right stick in its mouse-and-keyboard mode, and the mouse belongs to the panel here.
        auto axis = [](uint32_t action) {
            vise::NativeCall nc{};
            nc.push_i32(0);
            nc.push_u32(action);
            const float v = call(0xACD84A9C13C36472ULL, nc) ? nc.return_f32() : 0.f;  // GET_CONTROL_NORMAL
            return std::isfinite(v) ? v : 0.f;
        };
        float x = axis(0xA6B769E9u), y = axis(0x27A5EBC0u);  // input_script_right_axis_x / _y
        if (x == 0 && y == 0)
            x = axis(0xA987235Fu), y = axis(0xD2047988u);  // input_look_lr / input_look_ud
        static bool told = false;
        if (!told && (std::fabs(x) > 0.3f || std::fabs(y) > 0.3f)) {
            told = true;
            logf("pad: the right stick comes from the game's own input (no XInput pad): x %.2f y %.2f", x, y);
        }
        // the game's up is -1 (as its look axis); XInput's up is +1, which is what zoom expects
        h.turn = dzf(x, 0.15f) * static_cast<float>(dt);
        h.zoom = dzf(-y, 0.15f) * static_cast<float>(dt);
    }
    if (h.up || h.dn || h.lf || h.rt || h.a || h.b || h.lb || h.rb || h.r3 || h.turn != 0 || h.zoom != 0)
        g_cpad.used = g_now;
    return h;
}
float cc_base_of(uint32_t id)
{
    for (auto& [i, v] : *g_shape_base)
        if (i == id)
            return body_preset::control(g_cc_who,id,v);
    return 0.f;
}
void cc_touch()
{
    g_cc_dirty = true;
    g_cc_save_at = g_now + 1.0;
}
bool cg_has(uint32_t id)
{
    return id && std::any_of(g_cc_ctls.begin(), g_cc_ctls.end(), [&](const CcCtl& c) { return c.id == id && !cc_hidden(c); });
}
float cg_val(uint32_t id)
{
    const auto it = g_cc_over.find(id);
    return it != g_cc_over.end() ? it->second : cc_base_of(id);
}
// one value for a control with a "more" and a "less" input: above zero is more, below zero is less
float cg_pair(uint32_t m, uint32_t l)
{
    if (!cg_has(m))
        return 0;
    return (cg_val(m) - cc_base_of(m)) - (cg_has(l) ? cg_val(l) - cc_base_of(l) : 0.f);
}
void cg_pair_range(uint32_t m, uint32_t l, float& lo, float& hi)
{
    const bool hl = cg_has(l);
    const float bm = cc_base_of(m), bl = hl ? cc_base_of(l) : 0.f;
    lo = std::min(hl ? -(CC_MAX_CTL - bl) : CC_MIN_CTL - bm, 0.f);
    hi = std::max(CC_MAX_CTL - bm, 0.f);
}
void cg_pair_add(uint32_t m, uint32_t l, float d, bool reset, bool direct = true)
{
    if (!cg_has(m))
        return;
    const bool hl = cg_has(l);
    const float bm = cc_base_of(m), bl = hl ? cc_base_of(l) : 0.f;
    float lo = 0, hi = 0;
    cg_pair_range(m, l, lo, hi);
    const float s = reset ? 0.f : std::clamp(cg_pair(m, l) + d, lo, hi);
    auto put = [direct](uint32_t id, float v, float base) {
        if (std::fabs(v - base) < 1e-4f) {
            if (!g_cc_over.erase(id))
                return;
        } else
            g_cc_over[id] = std::clamp(v, CC_MIN_CTL, CC_MAX_CTL);
        cc_retry_slider(id, direct);
    };
    put(m, bm + (hl ? std::max(s, 0.f) : s), bm);
    if (hl)
        put(l, bl + std::max(-s, 0.f), bl);
    cc_touch();
}
// The game's controls with a "more" and a "less" input are one slider each here: left is less, right is more.
struct CcPair {
    uint32_t m, l;
    const char* label;
    int fat;  // 1: one of the fat controls the "Body fat" slider moves together
};
const CcPair CC_PAIRS[] = {
    {0x722b3991u, 0xe79422cfu, "Back fat", 1},        {0xefc858c0u, 0x74a5940eu, "Belly fat", 1},       {0xb65f7951u, 0x1d70bfc2u, "Butt fat", 1},
    {0x4c92b04au, 0xb3925c52u, "Calves fat", 1},      {0xfbc18785u, 0x47164eb7u, "Chest fat", 1},       {0x7e5f130bu, 0x49c5ac98u, "Forearms fat", 1},
    {0x0978bf99u, 0x596b89f1u, "Hips fat", 1},        {0xb0c81e7fu, 0x9ffec641u, "Love handles", 1},    {0x334633c1u, 0xefc4dbffu, "Neck fat", 1},
    {0x6d8264cau, 0xfb039566u, "Shoulders fat", 1},   {0x525a6395u, 0x7636ca63u, "Thighs fat", 1},      {0xc8a41369u, 0x5a7029e5u, "Upper arms fat", 1},
    {0x377b0101u, 0x48f90678u, "Breast size", 0},     {0xf9bc636eu, 0x12b6dd5fu, "Breast height", 0},   {0xb3e7142fu, 0x36c800c8u, "Breasts apart", 0},
    {0xa064c82bu, 0x9b89a2b0u, "Chest height", 0},    {0x8a7d0c78u, 0xb2efcb7fu, "Breast roundness", 0}, {0xf9dc7b4cu, 0xc7717edfu, "Cleavage", 0},
    {0xa64a2b22u, 0xee16a69cu, "Hip height", 0},
};
// the muscle controls the "Muscle" slider moves together
const uint32_t CC_MUSCLE[] = {0x083e8443u, 0x860a629au, 0x2267feebu, 0x798aa11fu, 0xf8ca1901u, 0x33c4e1eau, 0xfc1aaed3u,
                              0x3f088cd7u, 0x97d111cfu, 0xab82da7bu, 0x9e37dc2eu, 0x37657a6bu, 0xc0fd5915u, 0xa981e727u};
const CcPair* cc_pair_of(uint32_t id)
{
    for (const CcPair& p : CC_PAIRS)
        if (p.m == id || p.l == id)
            return &p;
    return nullptr;
}
// the "whole body" sliders: the average of their controls; moving one sets all of them
float cc_macro(int act)
{
    float sum = 0;
    int n = 0;
    if (act == A_FAT) {
        for (const CcPair& p : CC_PAIRS)
            if (p.fat && cg_has(p.m))
                sum += cg_pair(p.m, p.l), ++n;
    } else
        for (uint32_t id : CC_MUSCLE)
            if (cg_has(id))
                sum += cg_pair(id, 0), ++n;
    return n ? sum / n : 0.f;
}
int cc_macro_n(int act)
{
    int n = 0;
    if (act == A_FAT) {
        for (const CcPair& p : CC_PAIRS)
            n += p.fat && cg_has(p.m);
    } else
        for (uint32_t id : CC_MUSCLE)
            n += cg_has(id);
    return n;
}
constexpr float CC_MACRO_LO[2] = {-1.0f, -0.4f}, CC_MACRO_HI[2] = {1.2f, 1.2f};  // fat, muscle
void cc_macro_set(int act, float v)
{
    if (act == A_FAT) {
        for (const CcPair& p : CC_PAIRS)
            if (p.fat && cg_has(p.m))
                cg_pair_add(p.m, p.l, v - cg_pair(p.m, p.l), false);
    } else
        for (uint32_t id : CC_MUSCLE)
            if (cg_has(id))
                cg_pair_add(id, 0, v - cg_pair(id, 0), false);
}
// what the page's sliders show, in order: a control with two inputs once
std::vector<const CcCtl*> cc_page_ctls()
{
    std::vector<const CcCtl*> v;
    if (g_cc.page >= 0 && g_cc.page < static_cast<int>(g_cc_groups.size()))
        for (const auto& c : g_cc_ctls) {
            if (c.group != g_cc_groups[g_cc.page] || cc_hidden(c))
                continue;
            if (const CcPair* p = cc_pair_of(c.id); p && p->l == c.id && cg_has(p->m))
                continue;  // the "less" input: it is the left half of the slider of its "more"
            v.push_back(&c);
        }
    std::stable_sort(v.begin(), v.end(), [](const CcCtl* a, const CcCtl* b) { return a->effect > b->effect; });  // what changes most comes first
    if (g_cc.page >= 0 && g_cc.page < static_cast<int>(g_cc_groups.size()) && g_cc_groups[g_cc.page] == CC_UNNAMED)  // shop-ui: the More
        std::stable_partition(v.begin(), v.end(), [](const CcCtl* c) { return su_more_clear(*c); });          // page's clear guesses first
    if (g_cc.page >= 0 && g_cc.page < static_cast<int>(g_cc_groups.size()) && g_cc_groups[g_cc.page] != CC_UNNAMED) {
        // shop-ui (12-10 "make it nice"): the game's named sliders in body order, top to bottom, muscle before fat
        // (the Arms page came mixed: Forearms fat, Upper arms muscle, Shoulders muscle, Upper arms fat ...)
        auto rank = [](const CcCtl* c) {
            const CcPair* p = cc_pair_of(c->id);
            const std::string l = cc_lower(p && p->m == c->id ? std::string(p->label) : c->label);
            static const char* const PART[] = {"neck", "shoulder", "chest", "breast", "cleavage", "upper arm", "bicep", "tricep",
                                               "forearm", "back", "belly", "love handle", "waist", "hip", "butt", "thigh", "calves", "calf"};
            int part = static_cast<int>(std::size(PART));
            for (int i = 0; i < static_cast<int>(std::size(PART)); ++i)
                if (l.rfind(PART[i], 0) == 0) {
                    part = i;
                    break;
                }
            const int kind = l.find("muscle") != std::string::npos ? 0 : l.find("fat") != std::string::npos ? 1 : 2;
            return part * 4 + kind;
        };
        std::stable_sort(v.begin(), v.end(), [&](const CcCtl* a, const CcCtl* b) { return rank(a) < rank(b); });
    }
    return v;
}

// ---- undo, redo and "before": everything the sliders hold, as one value --------------------------
// Most wardrobe steps change only picks. Follow game also removes cut
// history entries. Save them for that step alone, including empty rows.
struct CutHistory {
    bool release = false, was = false, base = false;
    std::vector<Item> previous, baseline, colour;
    void take(const WearSet& w) {
        release = wd_cut_pending(w);
        if (auto it = w.was.find(32); it != w.was.end() &&
            std::any_of(it->second.begin(), it->second.end(), wd_restore_cut))
            colour = it->second;
        if ((was = w.was.count(31) != 0)) previous = w.was.at(31);
        if ((base = w.base.count(31) != 0)) baseline = w.base.at(31);
    }
    void apply(WearSet& w, bool redo) const {
        if (!redo && was) w.was[31] = previous;
        else w.was.erase(31);
        if (!redo && base) w.base[31] = baseline;
        else w.base.erase(31);
        if (!colour.empty()) {
            if (redo) wd_release_colour_cut(w);
            else w.was[32] = colour;
        }
    }
};
struct CcSnap {
    CutHistory cut;
    body_preset::Choice preset;
    float size = 0;
    int skin = 0, wet = 0, marks = 0, warmth = 0;
    std::unordered_map<uint32_t, float> over;
    std::vector<float> fs, jg, cf, gn;
    std::map<uint64_t, CmVals> cm;  // clothmesh.inc: the shape of worn pieces
    // shop-ui (12-10 "make it nice"): the wardrobe picks too, so a kept piece, None or "own again" is one Undo step (Undo
    // said "Nothing to undo" after a kept piece). Lucia and Jason only (not a person of the world), and only put back on
    // the same character and the same of their sets (the set for the other sex's body is another one)
    bool wd = false;
    std::map<int, std::vector<Item>> wkinds;
    std::vector<Item> tattoo_off;
    uint32_t wowner = 0;
    bool wcross = false;
    // shop-ui (12-10): whose look was worn (cc_look_now). Put back by Undo/Redo only for a step that changed it
    // ("Surprise me: everything" picks a new person; before, its Undo kept that person on)
    int look = -2;
    bool look_ok = false;
    uint64_t full = 0;
    uint32_t full_edit = 0;
    uint32_t saved_head = 0;
    bool entire = false;
    WearSet native_set, other_set;
    HcSpec hair;  // any colour for hair and beard (haircol.inc)
    // "Back to the original" (orig.inc, review 12-11 #2 #4 #6): its Undo also drops the outfit still due and gives back
    // what the row cleared outside this snapshot (what they wore under the set, the set for her own body while a look of
    // the other sex is on, the other person's head); Redo clears them and asks for the outfit again
    bool orig = false;
    uint32_t orig_who = 0;
    std::map<int, std::vector<Item>> was_keep;
    bool alt_keep_on = false;
    WearSet alt_keep;
    uint64_t head_keep = 0;
};
int cc_look_now();            // (below)
void orig_cancel(uint32_t who);                                   // orig.inc
WearSet& wd_cur();                                                // wear_ui.inc
extern uint32_t g_wd_gen;                                         // wear_ui.inc
void cc_head_off();                                               // (below)
bool orig_pe_on();                                                // orig.inc: a person of the world is in the editor
void reset_layers(uint32_t who);
void cc_pick_person(int k);   // (below)
const char* orig_evidence(uint32_t who);
void orig_ask(uint32_t who);                                      // orig.inc
void orig_fresh(uint32_t who, const std::vector<Item>& fresh);   // orig.inc
std::string orig_what(uint32_t who);                              // orig.inc
bool su_undo_wd_take(std::map<int, std::vector<Item>>& kinds, uint32_t& owner, bool& cross, std::vector<Item>* off);  // (below, with the try-on)
void su_undo_wd_put(const std::map<int, std::vector<Item>>& kinds, uint32_t owner, bool cross, const std::vector<Item>& off);
CcSnap cc_snap_take()
{
    CcSnap s;
    s.size = g_cc_size;
    s.skin = g_cc_skin;
    s.warmth = g_cc_warmth;
    s.wet = g_cc_wet;
    s.marks = g_cc_marks;
    s.hair = g_cc_hair;
    s.over = g_cc_over;
    s.fs.assign(g_fs_v, g_fs_v + FS_N);
    s.jg.assign(g_jg_v, g_jg_v + JG_N);
    s.cf.assign(g_cf_v, g_cf_v + CF_N);
    s.cm = g_cm_v;
    s.wd = su_undo_wd_take(s.wkinds, s.wowner, s.wcross, &s.tattoo_off);
    s.preset = body_preset::saved;
    s.look = cc_look_now();
    s.full = g_full_model;
    s.full_edit = g_full_edit;
    return s;
}
CcSnap cc_snap_base()  // nothing changed: the base look
{
    CcSnap s;
    s.fs.assign(FS_N, 0.f);
    for (int c = 0; c < JG_N; ++c)
        s.jg.push_back(JG_CTLS[c].def);
    s.cf.assign(CF_N, 0.f);
    return s;
}
void cc_snap_put(const CcSnap& s, bool save)
{
    if (save && g_cfg.f5_session_yield) {  // reset / undo / redo, never temporary Compare
        if (auto* controls = f5_controls(sk_model_of(player_ptr())))
            for (const auto& [id, value] : g_cc_over)
                if (!s.over.count(id))
                    controls->manual.erase(id);
    }
    g_cc_over = s.over;
    g_cc_size = s.size;
    g_cc_skin = s.skin;
    g_cc_warmth = s.warmth;
    g_cc_wet = s.wet;
    const int marks_was = g_cc_marks;  // #6: put on below, once the look of the step is known
    g_cc_marks = s.marks & 7;
    g_cc_hair = s.hair;
    for (int c = 0; c < FS_N && c < static_cast<int>(s.fs.size()); ++c)
        g_fs_v[c] = s.fs[c];
    g_fs_dirty = true;
    for (int c = 0; c < JG_N && c < static_cast<int>(s.jg.size()); ++c)
        g_jg_v[c] = s.jg[c];
    g_jg_dirty = true;
    for (int c = 0; c < CF_N && c < static_cast<int>(s.cf.size()); ++c)
        g_cf_v[c] = s.cf[c];
    g_cf_dirty = true;
    g_cm_v = s.cm;
    if (s.look_ok) {
        g_full_model = s.full;
        g_full_edit = s.full_edit;
    }
    if (s.entire && s.wowner == g_cc_who && !orig_pe_on()) {
        g_wear = g_wear_cross ? s.other_set : s.native_set;
        g_wear_alt = g_wear_cross ? s.native_set : s.other_set;
        ++g_wd_gen;
        g_cc_head = s.saved_head;
        if (s.wowner == PERSCHAR_LUCIA && s.look != cc_look_now())
            g_bc_head_next = s.head_keep;
    } else if (s.wd)
        su_undo_wd_put(s.wkinds, s.wowner, s.wcross, s.tattoo_off);
    if (s.look_ok && s.look >= -1 && s.look != cc_look_now()) {  // the person of that step on again (-1: the character's own look)
        logf("creator: undo/redo - the look goes back to %s", s.look >= 0 && s.look < static_cast<int>(g_people.size()) ? g_people[s.look].second.c_str() : "the character's own");
        cc_pick_person(s.look);
    } else if (marks_was != g_cc_marks) {  // #6: the same look, its freckles and moles switched: it goes on once more
        logf("look: freckles and moles off now on zones %d (undo / redo; 1 face, 2 upper body, 4 legs)", g_cc_marks);
        ol_marks_again(marks_was ^ g_cc_marks);
    }
    g_cc_retry_all = true;
    if (save && !orig_pe_on()) body_preset::select(s.preset);
    if (save)
        cc_touch();
}
std::vector<CcSnap> g_cc_undo, g_cc_redo;
int g_cc_undo_key = 0;
double g_cc_undo_at = -1e9;
// before a change: what is there now can come back with Undo. One drag of one slider is one step.
bool cc_mark(int key)  // true: a new step was made (not merged into the last one)
{
    bool made = false;
    if (key != g_cc_undo_key || g_now - g_cc_undo_at > 1.0) {
        g_cc_undo.push_back(cc_snap_take());
        if (g_cc_undo.size() > 60)
            g_cc_undo.erase(g_cc_undo.begin());
        g_cc_redo.clear();
        made = true;
    }
    g_cc_undo_key = key;
    g_cc_undo_at = g_now;
    return made;
}
void su_surprise_cancel();  // (with "Surprise me", below)
void full_snapshot(CcSnap& s)
{
    s.entire = s.look_ok = true;
    s.saved_head = g_cc_head;
    s.native_set = g_wear_cross ? g_wear_alt : g_wear;
    s.other_set = g_wear_cross ? g_wear : g_wear_alt;
    s.head_keep = g_cc_who == PERSCHAR_LUCIA ? g_cfg.head_model : 0;
}
void cc_undo(bool redo)
{
    tb_stop("undo");  // ui2 B2: an Undo pauses the pictures (the list from before the bake first)
    su_surprise_cancel();  // a whole random character's clothes still to come are not picked after an Undo
    lc_cancel();
    auto& from = redo ? g_cc_redo : g_cc_undo;
    auto& to = redo ? g_cc_undo : g_cc_redo;
    if (from.empty()) {
        g_cc_note = redo ? "Nothing to redo." : "Nothing to undo.";
        return;
    }
    to.push_back(cc_snap_take());
    to.back().look_ok = from.back().look_ok;  // (a step that changed the person: Redo/Undo of it changes it again)
    const CcSnap& f = from.back();
    if (f.entire) full_snapshot(to.back());
    if (f.orig) {
        CcSnap& t = to.back();
        t.orig = true, t.orig_who = f.orig_who, t.was_keep = f.was_keep, t.alt_keep_on = f.alt_keep_on, t.alt_keep = f.alt_keep, t.head_keep = f.head_keep;
    }
    const size_t had = g_cc_over.size();
    const bool cut = f.cut.release && f.wowner == g_cc_who && f.wcross == g_wear_cross && !orig_pe_on();
    if (cut) {
        su_prev_back("undo hairstyle release");
        to.back().cut = f.cut;
    }
    cc_snap_put(f, true);
    if (cut) {
        f.cut.apply(g_wear, redo);
        // A pending restore can be cleared even with no pick in either snapshot.
        if (to.back().wkinds == f.wkinds) ++g_wd_gen;
    }
    if (f.orig && f.orig_who == g_cc_who && !orig_pe_on()) {
        if (!redo) {
            orig_cancel(f.orig_who);
            if (wd_cur().was.empty())
                wd_cur().was = f.was_keep;
            if (f.alt_keep_on && g_wear_cross && g_wear_alt.empty())
                g_wear_alt = f.alt_keep;
            if (f.head_keep && !g_cfg.head_model) {
                char b[24];
                snprintf(b, sizeof b, "%016llx", (unsigned long long)f.head_keep);
                ini_set("head_model", b);
            }
        } else {
            wd_cur().was.clear();
            if (f.alt_keep_on && g_wear_cross) {
                g_wear_alt.kinds.clear();
                g_wear_alt.tattoo_off.clear();
                g_wear_alt.was.clear();
            }
            if (f.orig_who == PERSCHAR_LUCIA)
                cc_head_off();
            orig_ask(f.orig_who);
        }
        ++g_wd_gen;
        cc_touch();
    }
    from.pop_back();
    g_cc_undo_key = 0;
    logf("creator: %s - %zu sliders before, %zu now, size %.3f, skin tone %d %%", redo ? "redo" : "undo", had, g_cc_over.size(), g_cc_size, g_cc_skin);
    g_cc_note = redo ? "Redone." : "Undone (Redo brings it back).";
}
CcSnap g_cc_cmp_keep;
// "Hold: before": while held the character shows without any of the sliders; let go and they are back
void cc_cmp(bool on)
{
    if (on == g_cc.cmp)
        return;
    if (on) {
        g_cc_cmp_keep = cc_snap_take();
        g_cc.cmp = true;
        cc_snap_put(cc_snap_base(), false);
        g_cc_note = "Before your changes (let go to see them again).";
    } else {
        g_cc.cmp = false;
        cc_snap_put(g_cc_cmp_keep, false);
        g_cc_note.clear();
    }
}
uint32_t g_cc_rng = 0;
float cc_rand(float lo, float hi)
{
    if (!g_cc_rng)
        g_cc_rng = GetTickCount() | 1u;
    g_cc_rng = g_cc_rng * 1664525u + 1013904223u;
    return lo + (hi - lo) * ((g_cc_rng >> 8) & 0xFFFF) / 65535.f;
}

// ---- the pages -------------------------------------------------------------------------------------
// A person of the world in the editor (12-09 rebuild): see pe_begin below.
struct PeSession {
    int session = 0;
    double apply_until = -1;
    bool on = false;
    uint64_t model = 0;
    uint32_t who = 0;  // the key their files go by (npc_who)
    std::string label;
    bool base_ok = false, saved = false, dirty = false, size_on = false;
    // A second press may confirm only the draft the first press referred to.
    void changed() { dirty = true; apply_until = -1; }
    // More clicks can arrive before the next copy tick releases this preview.
    // Zero belongs to the story Save button. A departing NPC accepts neither button.
    void leave() { if (on) session = -1, apply_until = -1; }
    std::vector<std::pair<uint32_t, float>> base;  // their own body controls, read on the fresh copy
    std::unordered_map<uint32_t, float> base_of;
    float own = 0;                            // their own size
    float size = 0;                           // the size chosen (0: their own)
    int skin = 0;                             // skin tone chosen: -100 lighter .. 100 darker (0: their own)
    std::unordered_map<uint32_t, float> over;  // the sliders moved: control -> value
    std::unordered_set<uint32_t> back;         // sliders put back: their own value is written once more
    std::unordered_map<uint32_t, CtlFight> fights;  // nopoll N2: + the game's last value and how often it moved
    std::unordered_set<uint32_t> let_go;
    double t0 = 0, next = 0;
    int sex = 0;                                    // theirs, from the people list (0: not known)
    uint64_t look = 0;                              // whose look they wear (0: their own)
    std::string look_label;
    std::vector<Item> look_items;                   // that person's pieces (their saved record, adult-checked)
    std::vector<std::pair<uint32_t, float>> look_dofs;  // and body controls
    std::unordered_map<uint32_t, float> look_of;
    int look_apply = 0;  // 1: their model asked for, 3: waiting for it, 4: the pieces asked for, 2: waiting for them
    uint32_t look_coll = 0xFFFFFFFF;
    std::pair<uint64_t, uint64_t> look_req{};
    double look_at = 0, keep = 0;
    uint16_t word = 0;  // the game's request for the look's person with their own outfit (their pieces are refused without it)
    uint32_t mid = 0;
    IdOut oid{};
    int owner_runs = 0;  // ticks inside the copy's own script since the last count (log)
    double count_at = 0;
    WearSet wear;  // the wardrobe pieces picked for them (wear.inc)
} g_pe;
extern bool g_npc_browse;
constexpr int P_SETTINGS = -20;  // shop-ui: everything of the trainer menu (F4) as rows of the editor
constexpr int P_OUTFITS = -21;   // shop-ui (12-10): saved outfits (the Clothes and Jewellery pages' picks, one file each)
std::vector<int> cc_pages()
{
    std::vector<int> p{P_WHO, P_PEOPLE};  // ui1: the Character page first, on every kind of visit
    if (g_npc_browse && !g_pe.on)
        return p;
    if (g_pe.on)
        p.push_back(P_PELOOK);
    else if (FS_N > 0)
        p.push_back(P_FACE);
    // The panel groups each indented tab under the preceding top-level page.
    // Keep the parts contiguous with Body for both players and NPCs.
    p.push_back(P_BODY);
    int unnamed = -1;
    for (int i = 0; i < static_cast<int>(g_cc_groups.size()); ++i)
        if (g_cc_groups[i] == CC_UNNAMED)
            unnamed = i;
        else
            p.push_back(i);
    if (g_pe.on)
        p.push_back(P_SAVED);
    for (int i = 0; i < WD_NPAGES; ++i)
        p.push_back(P_WD - i);
    p.push_back(P_OUTFITS);
    if (!g_pe.on) {
        p.push_back(P_EXTRA);
        p.push_back(P_SAVED);
    }
    if (unnamed >= 0)
        p.push_back(unnamed);
    if (!g_pe.on)
        p.push_back(P_SETTINGS);  // shop-ui: the trainer menu's pages
    return p;
}
int cc_tab_of(int page)
{
    const auto p = cc_pages();
    const auto it = std::find(p.begin(), p.end(), page);
    return it == p.end() ? 0 : static_cast<int>(it - p.begin());
}
int cc_page_of(int tab)
{
    const auto p = cc_pages();
    return p[std::clamp(tab, 0, static_cast<int>(p.size()) - 1)];
}
bool cc_fs_scale(int c) { return FS_CTLS[c].kind <= FS_SA; }
#include "people_tags.inc"
const char* const CC_SEX[] = {"everyone", "women", "men"};
const char* const CC_AGE[] = {"any age", "young adult", "middle-aged", "older"};
const char* const CC_SKIN[] = {"any skin", "white", "latin", "black", "east asian", "middle eastern", "south asian"};  // the game's cau, lat, afr, asi, mea, sas
const PTag* cc_tag(const std::string& model)
{
    for (const auto& t : PEOPLE_TAGS)
        if (model == t.name)
            return &t;
    return nullptr;
}
// 1 woman, 2 man, 0 not known: from the head part name, else from the list made by first name (people_tags.inc),
// Ambient, gang and service models put sex before the age code. Event models end in _f_NN or _m_NN.
int cc_sex(const std::string& model, const PTag* t)
{
    if (t)
        return t->sex;
    if (model.size() > 6 && (model[0] == 'a' || model[0] == 'g' || model[0] == 's') &&
        model[1] == '_' && model[3] == '_' && model[5] == '_')
        return model[2] == 'f' ? 1 : model[2] == 'm' ? 2 : 0;
    for (const auto& n : PEOPLE_SEX_BY_NAME)
        if (model == n.name)
            return n.sex;
    const size_t n = model.size();
    if (n > 5 && model[n - 5] == '_' && model[n - 3] == '_' && isdigit(static_cast<unsigned char>(model[n - 2])) && isdigit(static_cast<unsigned char>(model[n - 1])))
        return model[n - 4] == 'f' ? 1 : model[n - 4] == 'm' ? 2 : 0;
    return 0;
}
std::string cc_person_tags(int i)
{
    if (const PTag* t = cc_tag(g_people[i].first))
        return std::string(t->sex == 1 ? "woman" : "man") + ", " + CC_AGE[t->age] + ", " + CC_SKIN[t->skin];
    if (const int sx = cc_sex(g_people[i].first, nullptr))
        return sx == 1 ? "woman" : "man";
    return {};
}
const std::vector<uint64_t>& cc_people_hashes()
{
    static std::vector<uint64_t> hashes;
    if (g_people.empty())
        people_load();
    if (hashes.size() != g_people.size()) {
        hashes.clear();
        for (const auto& p : g_people)
            hashes.push_back(vise::game::model_hash64(p.first.c_str()));
    }
    return hashes;
}
// The people the list shows (indexes into g_people). A filter on age or skin type shows only the people whose head
// part name is known; the search box looks in the name and in those words. Adults only either way: every pick goes
// through src_adult.
extern bool g_npc_browse;
std::vector<int> cc_face_people()
{
    if (g_people.empty())
        people_load();
    if (g_cc.f_who != g_who_played) {  // the list starts on the character's own sex; a click on Show changes it
        g_cc.f_who = g_who_played;
        g_cc.f_sex = g_npc_browse || (g_who_played != 0x072B3FF4u && g_who_played != PERSCHAR_LUCIA) ? 0 : g_who_played == 0x072B3FF4u ? 2 : 1;
    }
    const std::string find = cc_lower(g_cc.search);
    const auto& hashes = cc_people_hashes();
    std::vector<int> v;
    for (size_t i = 0; i < g_people.size(); ++i) {
        if (not_offered(hashes[i]))
            continue;  // the adult check refused them when everyone was read
        const PTag* t = cc_tag(g_people[i].first);
        if (g_cc.f_age && (!t || t->age != g_cc.f_age))
            continue;
        if (g_cc.f_skin && (!t || t->skin != g_cc.f_skin))
            continue;
        if (g_cc.f_sex && cc_sex(g_people[i].first, t) != g_cc.f_sex)  // only people known to be that; the rest are under "everyone"
            continue;
        if (!find.empty() && cc_lower(g_people[i].second + " " + cc_person_tags(static_cast<int>(i)) +
                                      " " + g_people[i].first).find(find) == std::string::npos)
            continue;
        v.push_back(static_cast<int>(i));
    }
    return v;
}
// the person whose look is worn now: an index into g_people, -1 the character's own look, -3 someone not on the list
int cc_look_now()
{
    const auto& hashes = cc_people_hashes();
    uint64_t m = 0;
    if (cc_other()) {
        if (g_cc_who != PERSCHAR_JASON || !ol_on())
            return -1;
        m = g_ol.model;
    } else {
        if (!g_cfg.enabled)
            return -1;
        m = g_cfg.src_model;
    }
    for (size_t i = 0; i < hashes.size(); ++i)
        if (hashes[i] == m)
            return static_cast<int>(i);
    return -3;
}
std::string cc_look_name()
{
    const int k = cc_look_now();
    return k >= 0 ? g_people[k].first : k == -3 ? "?" : "";
}
// ---- experimental: "Head from" - the head side of a second person on the body of the first (Lucia only) ----
// Both people are read with person_load in plugin.cpp, so both go through the adults-only check every time.
extern uint64_t g_bc_head_next;
bool g_cc_head_pick = false;           // the next person clicked gives the head
bool g_cc_face_pick = false;           // the next person clicked gives the face only (head/face slots)
void cc_face_pick_end();
int g_cc_hp_sex = 0, g_cc_hp_skin = 0;  // the filters as they were before head picking narrowed them
int cc_head_now()  // index of the head person, -1 none, -3 not on the list
{
    if (!head_on() || !g_cfg.enabled || cc_other())
        return -1;
    const auto& hashes = cc_people_hashes();
    for (size_t i = 0; i < hashes.size(); ++i)
        if (hashes[i] == g_cfg.head_model)
            return static_cast<int>(i);
    return -3;
}
std::string cc_head_name()
{
    const int k = cc_head_now();
    return k >= 0 ? g_people[k].first : "";
}
// sex and skin type of the body person worn now (0 0: not known)
void cc_body_tags(int& sex, int& skin)
{
    sex = skin = 0;
    const int k = cc_look_now();
    if (k < 0)
        return;
    const PTag* t = cc_tag(g_people[k].first);
    sex = cc_sex(g_people[k].first, t);
    skin = t ? t->skin : 0;
}
void cc_head_pick_end()
{
    if (!g_cc_head_pick)
        return;
    g_cc_head_pick = false;
    g_cc.f_sex = g_cc_hp_sex;
    g_cc.f_skin = g_cc_hp_skin;
}
void cc_head_pick_begin()
{
    cc_face_pick_end();
    if (cc_other() || cc_look_now() == -1 || cc_look_now() == -3) {
        g_cc_note = "Put a person's look on Lucia first: the head goes onto that body.";
        return;
    }
    g_cc_head_pick = true;
    g_cc_hp_sex = g_cc.f_sex;
    g_cc_hp_skin = g_cc.f_skin;
    int sex = 0, skin = 0;
    cc_body_tags(sex, skin);
    if (sex)
        g_cc.f_sex = sex;
    g_cc.f_skin = skin;  // people of the body's skin type first, so that head and neck match
    g_cc_note = skin ? std::string("Now pick the person whose head goes on. The list shows people of the same skin type (") + CC_SKIN[skin] +
                           "), so that head and neck match."
                     : "Now pick the person whose head goes on. This body's skin type is not known: pick someone of a similar skin tone.";
}
void cc_pick_head(int k)
{
    if (k < 0 || k >= static_cast<int>(g_people.size()) || cc_other())
        return;
    const int body = cc_look_now();
    int bsex = 0, bskin = 0;
    cc_body_tags(bsex, bskin);
    cc_head_pick_end();
    if (body == -1 || body == -3) {
        g_cc_note = "Put a person's look on Lucia first: the head goes onto that body.";
        return;
    }
    const uint64_t m = vise::game::model_hash64(g_people[k].first.c_str());
    if (!m || m == g_cfg.src_model) {
        g_cc_note = "That is the person whose body is on already.";
        return;
    }
    char b[24];
    snprintf(b, sizeof b, "%016llx", (unsigned long long)m);
    if (body_preset::saved.body) { body_preset::select({}); cc_touch(); }
    ini_set("head_model", b);
    const PTag* t = cc_tag(g_people[k].first);
    g_cc_note = "Experimental: putting the head of " + g_people[k].second + " on this body...";
    if (bskin && (!t || t->skin != bskin))
        g_cc_note += " Their skin type differs from the body's, so the neck may show a line.";
    logf("creator: head from '%s' asked for (model %s)", g_people[k].first.c_str(), b);
}
void cc_head_off()
{
    cc_head_pick_end();
    if (g_cfg.head_model) {
        if (body_preset::saved.body) { body_preset::select({}); cc_touch(); }
        ini_set("head_model", "0");
        g_cc_note = "The other person's head is off: this body has its own head again.";
    }
}
// ---- "Face only from another person" (Lucia only): replaces only the head and face slots.
// Hair (and its colour), hair accessories, body, skin, size, clothes and wardrobe picks stay Lucia's,
// so the barbers' hair colour and cuts remain editable. Uses the accepted look donor in g_src_items.
int cc_face_now()  // index of the face person, -1 none, -3 not on the list
{
    if (!g_cfg.face_only || !g_cfg.enabled || cc_other())
        return -1;
    const auto& hashes = cc_people_hashes();
    for (size_t i = 0; i < hashes.size(); ++i)
        if (hashes[i] == g_cfg.src_model)
            return static_cast<int>(i);
    return -3;
}
void cc_face_pick_end() { g_cc_face_pick = false; }
void cc_face_pick_begin()
{
    if (g_cc_who != PERSCHAR_LUCIA || g_pe.on)
        return;
    cc_head_pick_end();
    g_cc_face_pick = true;
    g_cc_note = "Now pick the person whose face goes on Lucia. Only the head and face change; hair, body, clothes and makeup stay Lucia's.";
}
void cc_pick_face(int k)
{
    if (g_cc_who != PERSCHAR_LUCIA || g_pe.on || k < 0 || k >= static_cast<int>(g_people.size()))
        return;
    cc_face_pick_end();
    cc_head_pick_end();
    const uint64_t m = vise::game::model_hash64(g_people[k].first.c_str());
    if (!m)
        return;
    lc_cancel();
    g_full_model = 0;
    if (g_cfg.head_model)
        ini_set("head_model", "0");
    char b[24];
    snprintf(b, sizeof b, "%016llx", (unsigned long long)m);
    ini_set("face_only", "1");
    ini_set("source_kit", "0");
    ini_set("source_model", m == DEFAULT_SOURCE_MODEL ? "0" : b);
    if (!g_cfg.picked)
        ini_set("picked", "1");
    if (!g_cfg.enabled)
        ini_set("enabled", "1");
    g_cc_note = "Face only: taking the face of " + g_people[k].second + "...";
    logf("creator: face only from '%s' asked for (model %016llx)", g_people[k].first.c_str(), (unsigned long long)m);
}
void cc_face_off()
{
    cc_face_pick_end();
    if (!g_cfg.face_only && !g_cfg.enabled)
        return;
    lc_cancel();
    if (g_cfg.enabled)
        ini_set("enabled", "0");
    if (g_cfg.face_only)
        ini_set("face_only", "0");
    g_cc_note = "Face only is off: Lucia's own face is back.";
    logf("creator: face only off");
}
// a look is asked for: -1 the character's own, else a person on the list
// VIEWCOVER hold (owner 12-11 14:52): a person's look picked here holds the view still (viewcover.h) until the look is on
// the editor's copy and the copy was read back wearing it (the busy test of the editor's own busy mark, then look_in)
struct CcPickHold {
    bool on = false, busy_seen = false;
    double t0 = 0;
} g_cc_ph;
void cc_pick_hold()
{
    vc_hold("person look", 5.0);  // (pick -> "look is in place" took ~4 s with a new body in the 12-11 logs)
    g_cc_ph = CcPickHold{vc_held(), false, g_now};
}
bool su_covering();  // (below) a Surprise holds the view until its whole change is on the copy
void cc_pick_hold_tick()  // cc_tick
{
    if (!g_cc_ph.on)
        return;
    if (!vc_held()) {  // released meanwhile (the cap, input, another caller)
        g_cc_ph.on = false;
        return;
    }
    const bool busy = ol_busy() || (g_who_played != 0x072B3FF4u && g_cfg.enabled && (g_bc_want.load() != -1 || g_stage == Stage::WaitModel || g_stage == Stage::BuildSrc));
    if (busy) {
        g_cc_ph.busy_seen = true;
        return;
    }
    if ((g_cc_ph.busy_seen || g_now - g_cc_ph.t0 > 0.5) && g_subj.on && g_subj.look_in) {
        g_cc_ph.on = false;
        if (!su_covering())  // a Surprise asked for this look: its face, body and clothes are still to come under the same still
            vc_release("the look is on the editor's copy");
    }
}
void cc_pick_person(int k)
{
    if (cc_other() && g_cc_who != PERSCHAR_JASON) {
        g_cc_note = "Another person's look goes onto Lucia and Jason only.";
        return;
    }
    if (k >= static_cast<int>(g_people.size()))
        return;
    cc_head_pick_end();
    cc_face_pick_end();
    if (g_cfg.face_only)
        ini_set("face_only", "0");
    if (k < 0) {
        g_full_model = 0;
        reset_layers(g_cc_who);
    }
    cc_pick_hold();  // VIEWCOVER hold: the view stays still until the look is on the copy
    if (cc_other()) {  // Jason: the person's head, skin and body parts go onto him, his clothes stay (other_look.inc)
        if (k < 0)
            ol_ask(0, 0, "");
        else {
            g_cc_note = "Taking the look of " + g_people[k].second + "...";
            ol_ask(2, vise::game::model_hash64(g_people[k].first.c_str()), g_people[k].second);
        }
        return;
    }
    if (k == -1) {
        g_bc_want.store(-4);
        g_cc_note = "Lucia's own look.";
    } else {
        g_bc_want.store(k);
        g_cc_note = "Taking the look of " + g_people[k].second + "...";
    }
}

// ---- saved characters: the sliders and the person they sit on, one file each, per story character ----
struct CcSlot {
    int n = 0;
    uint64_t body = 0;
    std::string look, head, label, custom;
    int changes = 0;  // sliders moved (body, face, fit, jiggle, size, skin tone)
    int picks = 0;    // wardrobe kinds picked (12-10: the label counted every line of the file, wardrobe lines and all)
};
struct SlotEdit {
    int n = 0;
    uint32_t who = 0;
    std::string name;
    bool replace = false;
} g_slot_edit;
int g_focus_slot = 0;
bool ix_rename(int n, const std::string& name);
std::vector<CcSlot> g_cc_slots;
double g_cc_slots_at = -1e9;
std::filesystem::path cc_slot_file(int n)
{
    wchar_t fn[64];
    swprintf(fn, 64, L"character_%08x_%d.txt", g_cc_who ? g_cc_who : PERSCHAR_LUCIA, n);
    return g_dir / L"modmee_saved" / fn;
}
void cc_slots_scan()
{
    g_cc_slots.clear();
    g_cc_slots_at = g_now;
    for (int n = 1; n <= 40; ++n) {
        FILE* f = _wfopen(cc_slot_file(n).c_str(), L"rb");
        if (!f)
            continue;
        CcSlot s;
        s.n = n;
        char line[2400];
        while (fgets(line, sizeof line, f)) {
            if (line[0] == '#' && s.custom.empty())
                s.custom = ix::saved_name(ix::trim(line));
            if (!strncmp(line,"bodypreset ",11)) s.body = body_preset::parse(line).body;
            else if (!strncmp(line, "look ", 5))
                s.look = trim(line + 5);
            else if (!strncmp(line, "headfrom ", 9))
                s.head = trim(line + 9);
            else if (!strncmp(line, "wear ", 5))
                ++s.picks;  // (xwear: the other body's set, wearwas / wearbase: what was there before - not picks of this one)
            else if (!strncmp(line, "c ", 2) || !strncmp(line, "face ", 5) || !strncmp(line, "jiggle ", 7) || !strncmp(line, "fit ", 4) ||
                     !strncmp(line, "gen ", 4) || !strncmp(line, "skin ", 5) || !strncmp(line, "wet ", 4) ||
                     (!strncmp(line, "size ", 5) && strncmp(line, "size 0.0000", 11)))
                ++s.changes;
        }
        fclose(f);
        if (s.look == "*mandy")  // a character saved by a version before 0.22.5
            s.look = "cs_mandy";
        s.label = s.look.empty() ? "own look" : s.look;
        for (const auto& p : g_people)
            if (p.first == s.look)
                s.label = p.second;
        for (const auto& p : g_people)
            if (!s.head.empty() && p.first == s.head)
                s.label += " with the head of " + p.second;
        if (s.body) s.label += " / Body: " + body_preset::name(s.body);
        g_cc_slots.push_back(s);
    }
}
void cc_save_to(const std::filesystem::path& file, bool slot);
void cc_load_from(const std::filesystem::path& file, std::string* look);
void cc_start_name(int n)
{
    for (const auto& s : g_cc_slots)
        if (s.n == n) {
            g_slot_edit = {n, g_cc_who, s.custom, true};
            g_focus_slot = n;
            g_cc_note = "Type a name or paste with Ctrl+V. Enter saves. Esc cancels.";
            return;
        }
}
void cc_slot_new()
{
    std::error_code ec;
    std::filesystem::create_directories(g_dir / L"modmee_saved", ec);
    int n = 1;
    while (n <= 40 && std::filesystem::exists(cc_slot_file(n), ec))
        ++n;
    if (n > 40) {
        g_cc_note = "All 40 places are taken: remove one first (select it, press Delete).";
        return;
    }
    cc_save_to(cc_slot_file(n), true);
    cc_slots_scan();
    if (std::none_of(g_cc_slots.begin(),g_cc_slots.end(),[n](const CcSlot& s){return s.n==n;})) {
        g_cc_note = "Could not save this character.";
        return;
    }
    g_cc_note = "Saved as character " + std::to_string(n) + ". Use Rename in Saved characters to name it.";
    if (g_cc.page == P_SAVED) cc_start_name(n);
    logf("creator: saved as character %d (%ls)", n, cc_slot_file(n).filename().c_str());
    tb_after_slot_save(n);  // ui2: its portrait
}
void cc_slot_load(int n)
{
    std::error_code ec;
    if (!std::filesystem::exists(cc_slot_file(n), ec))
        return;
    if (!body_preset::slot_ok(cc_slot_file(n))) {
        g_cc_note = "Body preset or head unavailable. Current character unchanged.";
        return;
    }
    lc_cancel();
    cc_mark(-1);
    std::string look;
    cc_load_from(cc_slot_file(n), &look);
    if (auto* controls = f5_controls(sk_model_of(player_ptr())))
        controls->manual.clear();  // choosing a different slot ends the old manual overrides
    g_cc_retry_all = true;
    cc_touch();
    g_cc_note = "Character " + std::to_string(n) + " is on.";
    // the person the character sits on: asked for when it is not the one worn now
    std::string head;
    if (const auto tab = look.find('\t'); tab != std::string::npos) {
        head = look.substr(tab + 1);
        look.resize(tab);
    }
    cc_head_pick_end();
    const int now = cc_look_now();
    int want = -3;
    if (look.empty())
        want = -1;
    else {
        if (look == "*mandy")  // a character saved by a version before 0.22.5
            look = "cs_mandy";
        for (size_t i = 0; i < g_people.size(); ++i)
            if (g_people[i].first == look)
                want = static_cast<int>(i);
    }
    uint64_t hm = 0;  // the person its head comes from (Lucia only; a name that is not on the list: no mixed head)
    if (!cc_other() && want != -1 && want != -3)
        for (const auto& p : g_people)
            if (!head.empty() && p.first == head)
                hm = vise::game::model_hash64(head.c_str());
    if (want != -3 && want != now && !(cc_other() && g_cc_who != PERSCHAR_JASON)) {
        if (!cc_other())
            g_bc_head_next = hm;
        cc_pick_person(want);
    } else if (!cc_other() && want == now && want != -1 && hm != g_cfg.head_model) {
        char b[24];
        snprintf(b, sizeof b, "%016llx", (unsigned long long)hm);
        ini_set("head_model", hm ? b : "0");
    }
    logf("creator: character %d put on (look '%s')", n, look.c_str());
}
void cc_slot_del(int n)
{
    // one key press took a saved character for good (12-10). It goes into modmee_saved\removed instead, with the time in its name.
    std::error_code ec;
    const std::filesystem::path f = cc_slot_file(n), bin = f.parent_path() / L"removed";
    std::filesystem::create_directories(bin, ec);
    SYSTEMTIME t{};
    GetLocalTime(&t);
    wchar_t stamp[40];
    swprintf(stamp, 40, L"%04u%02u%02u-%02u%02u%02u-", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    ec.clear();
    std::filesystem::rename(f, bin / (std::wstring(stamp) + f.filename().wstring()), ec);
    if (!ec) {
        g_cc_note = "Character " + std::to_string(n) + " removed (a copy is kept in modmee_saved\\removed).";
        logf("creator: saved character %d moved to modmee_saved\\removed", n);
    } else {
        g_cc_note = "Character " + std::to_string(n) + " could not be removed.";
        logf("creator: saved character %d not moved: %s", n, ec.message().c_str());
    }
    cc_slots_scan();
}

// ---- the view. While the screen is open the picture the game is about to draw is replaced by ours: a camera that
// circles the character where they stand. No script camera is made; the game's own cameras keep running underneath
// and are back the moment the screen closes.
// The game writes its final camera picture in one place (a 15-byte routine); a stub there calls cv_frame_cb.
struct CvHook {
    uint64_t magic, target;
    void* volatile cb;   // void (*)(uintptr_t frame), or null
    volatile LONG busy;  // threads inside the callback
    uint32_t installed;
    RUNTIME_FUNCTION rf;
    uint8_t unwind[8];
    uint8_t stub[0x80];
};
constexpr uint64_t CV_MAGIC = 0x4d4f444d43414d31ULL;
const Site S_CAM_FINAL_SET{0x05DB2BD0, {0x48, 0x89, 0xca, 0x48, 0x8d, 0x0d, 0x66, 0xa3, 0x27, 0x04, 0xe9, 0xd1, 0xcc, 0x5f, 0xff, 0xcc}};
constexpr uint32_t CV_FINAL_RVA = 0x0A02CF40, CV_COPY_RVA = 0x053AF8B0;
CvHook* g_cvh = nullptr;
struct CvShared {
    std::atomic<int> on{0};
    std::atomic<float> tx{0}, ty{0}, tz{0};  // what the camera circles, in the world
    std::atomic<float> head{0}, pitch{0};    // radians: where the camera sits around it, how high
    std::atomic<float> dist{2.f}, fov{32.f}, side{0}, farc{0}, nearc{0.05f};
    std::atomic<uint32_t> frames{0};
    std::atomic<float> ease{0.30f};
    std::atomic<int> dof{1};
    std::atomic<float> fnum{3.5f};
    std::atomic<uint32_t> flips{0};   // times the game's camera changed its focus settings under the view
    float seen[0x2c] = {};
    struct Dbg {
        std::atomic<uintptr_t> f{0};
        std::atomic<uint32_t> origin{0}, n{0};
        std::atomic<float> x{0}, y{0}, z{0}, gx{0}, gy{0}, gz{0};  // ours (as written) and the game's own position (as found)
    } dbg[2];
} g_cv;
// The editor lamps from the view's own hook, once in every picture (12-09: drawn in the ticks, the pictures no tick fell
// on had no lamps - a flash, about 3 in 150; the game's light manager instead paused the whole game). The hook runs in
// the game's camera update, on another of the game's threads than VISE's ticks, and VISE calls natives only in its
// ticks: so the light routine behind GRAPHICS::DRAW_LIGHT_WITH_RANGE is called here as its handler does - under the
// game's light lock, which is always given back (a fault inside leaves no lock held) - only on a thread of the game's
// own, and only while the handler's code (its lock, its routine) is what this build expects. Else: lamps in the ticks.
const Site S_DRAW_LIGHT{0x03C07A90, {0x56, 0x57, 0x48, 0x83, 0xec, 0x48, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xce, 0x78, 0x53, 0x48}};  // the native's handler
const Site S_DRAW_LIGHT_FN{0x03C34B80, {0x48, 0x83, 0xec, 0x48, 0xc5, 0xf8, 0x28, 0x11, 0xc5, 0xfa, 0x10, 0x44, 0x24, 0x70, 0xc5, 0xfa}};  // its routine
constexpr uint32_t CVL_LOCK_RVA = 0x0AAD44E0;  // the lock the handler takes (lea rdi at +0xf), checked against the code
struct CvLamps {
    std::atomic<int> on{1};
    std::atomic<float> key{0.f};         // the key lamp's intensity for the hook (0: none from the hook)
    std::atomic<uintptr_t> fn{0}, lock{0};  // the light routine and its lock, once checked (fn 0 again after a fault)
    std::atomic<uint32_t> lit{0}, other_thread{0}, faults{0};
    std::atomic<int> title_slot{-1};  // -2 legacy, -1 unknown, otherwise the script-verified process TLS index
    std::atomic<uint32_t> lazy{0}, missing{0}, unready{0};
    std::atomic<bool> lazy_ok{false};
} g_cvl;
// ui2 B2 (thumbs.inc tb_cam_over): while the camera is on the picture rack, each copy gets its own key and fill lamp
// (n copies at x/y/z: the middle of what is photographed), range and strength from g_tbt.lamp_range / lamp_k
struct CvRack {
    std::atomic<int> n{0};
    std::atomic<float> x[8], y[8], z[8];
    std::atomic<float> range{2.f}, k{1.f};
} g_cvr;
// F5CLEAN GUESS L1. At 16:23:22..27 local 25/179 camera callbacks skipped their lights.
// The game reads its own thread block at the title index.
// A load in this DLL has no such redirection. array[0]+1454 was unrelated runner memory.
// The script tick publishes the index only. The callback must read its OWN thread's block.
// 1.0.2.1 lock enter 4B61 reads the cached thread ID. -1 means lazy GetCurrentThreadId
// (4BF3 -> 10D65A0), not a missing thread. Only accept that case with initialized title
// TLS and the matching native path. The lock itself initializes the ID, we never write TLS.
const Site S_CVL_TID{0x4B5E, {0x48,0x8b,0x00,0x8b,0xb8,0x54,0x14,0x00,0x00,0x83,0xff,0xff,0x0f,0x84,0x83,0x00,0x00,0x00}};
const Site S_CVL_LAZY{0x4BF3, {0x4c,0x8d,0xb0,0x54,0x14,0x00,0x00,0xe8,0xa1,0x19,0x0d,0x01,0x89,0xc7,0x41,0x89,0x06,0xe9,0x67,0xff,0xff,0xff}};
bool cvl_game_thread()
{
    const int slot = g_cvl.title_slot.load(std::memory_order_acquire);
    const uintptr_t blk = tls_block(slot == -2 ? 0 : slot);
    int32_t idx = -1;
    if (!blk || !rd(blk + 0x1454, idx)) {
        ++g_cvl.missing;
        return false;
    }
    if (idx != -1)
        return true;
    uint8_t init = 0;
    if (slot >= 0 && g_cvl.lazy_ok.load() && rd(blk + 8, init) && init) {
        ++g_cvl.lazy;
        return true;
    }
    ++g_cvl.unready;
    return false;
}
// One lamp. A plain function: the fault guard allows no C++ objects here.
bool cvl_draw(uintptr_t fn, uintptr_t lock, uintptr_t enter, uintptr_t leave, float x, float y, float z, int r, int g, int b, float range, float inten)
{
    alignas(16) float pos[4] = {x, y, z, 0.f};
    bool ok = true;
    reinterpret_cast<void (*)(uintptr_t)>(enter)(lock);
    __try {
        reinterpret_cast<void (*)(const float*, int, int, int, float, float)>(fn)(pos, r, g, b, range, inten);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    reinterpret_cast<void (*)(uintptr_t)>(leave)(lock);
    return ok;
}
void cv_frame_cb(uintptr_t F)
{
    if (!g_cv.on.load(std::memory_order_relaxed))
        return;
    float* m = reinterpret_cast<float*>(F);
    memcpy(g_cv.seen, m, sizeof g_cv.seen);
    const float wh = g_cv.head.load(), wp = g_cv.pitch.load(), wd = g_cv.dist.load(), fov = g_cv.fov.load();
    const float wt[3] = {g_cv.tx.load(), g_cv.ty.load(), g_cv.tz.load()};
    if (!std::isfinite(wh + wp + wd + fov + wt[0] + wt[1] + wt[2]) || !(wd > 0.1f) || !(fov >= 5.f && fov <= 90.f))
        return;
    // Every picture moves a part of the way to where the view was asked to be: a turn is smooth even when the
    // script that asks runs less often than the pictures are drawn.
    static float ch = 0, cp = 0, cd = 0, ct[3] = {};
    static uint32_t last_frame = 0xffffffffu;
    static ULONGLONG last_ms = 0;
    const ULONGLONG ms = GetTickCount64();
    const bool snap = last_frame == 0xffffffffu || ms - last_ms > 400 || !((wt[0] - ct[0]) * (wt[0] - ct[0]) + (wt[1] - ct[1]) * (wt[1] - ct[1]) + (wt[2] - ct[2]) * (wt[2] - ct[2]) < 1.f);
    last_ms = ms, last_frame = 0;
    const float e = snap ? 1.f : std::clamp(g_cv.ease.load(), 0.02f, 1.f);
    const float dh = std::remainder(wh - ch, 6.2831853f) * e;
    ch = snap ? wh : ch + dh;
    cp += (wp - cp) * e, cd += (wd - cd) * e;
    for (int i = 0; i < 3; ++i)
        ct[i] += (wt[i] - ct[i]) * e;
    const float h = ch, p = cp, d = cd;
    const float t[3] = {ct[0], ct[1], ct[2]};
    const float out[3] = {std::cos(p) * std::cos(h), std::cos(p) * std::sin(h), std::sin(p)};  // from the character to the camera
    const float f[3] = {-out[0], -out[1], -out[2]};
    float r[3] = {f[1], -f[0], 0.f};  // forward x up(0,0,1)
    const float rl = std::sqrt(r[0] * r[0] + r[1] * r[1]);
    if (!(rl > 1e-4f))
        return;
    r[0] /= rl, r[1] /= rl;
    const float u[3] = {r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
    const float sd = g_cv.side.load() * d;
    uint32_t w = 0;
    memcpy(&w, &m[15], 4);
    const float ox = 32.f * static_cast<int16_t>(w & 0xffff), oy = 32.f * static_cast<int16_t>(w >> 16);
    for (int i = 0; i < 3; ++i) {
        m[i] = r[i];
        m[4 + i] = f[i];
        m[8 + i] = u[i];
    }
    {
        const int k = g_cv.dbg[0].f.load() == F || g_cv.dbg[0].f.load() == 0 ? 0 : 1;
        auto& D = g_cv.dbg[k];
        D.f.store(F), D.origin.store(w), D.n.fetch_add(1);
        D.gx.store(m[12]), D.gy.store(m[13]), D.gz.store(m[14]);
    }
    m[12] = t[0] + out[0] * d + r[0] * sd - ox;
    m[13] = t[1] + out[1] * d + r[1] * sd - oy;
    m[14] = t[2] + out[2] * d;
    {
        const int k = g_cv.dbg[0].f.load() == F ? 0 : 1;
        g_cv.dbg[k].x.store(m[12]), g_cv.dbg[k].y.store(m[13]), g_cv.dbg[k].z.store(m[14]);
    }
    m[20] = fov;
    m[21] = g_cv.nearc.load();
    if (const float fc = g_cv.farc.load(); fc > 0.5f)
        m[22] = fc;
    // The focus. The frame carries the game camera's lens and focus (+0x40 .. +0xA0: +0x70 the lens, +0x74 the focus
    // distance, +0x78 how much of it is used, +0x7c/+0x80 how fast the focus follows; +0xa0 motion blur), and the game
    // changes cameras under the view (seen 12-09: focus about 2 m with lens 3.5, then 10 to 12 m with lens 2, back and forth),
    // so the character went soft and sharp again. The view's own: in focus where the character stands, one lens always.
    {
        static float last_lens = -1, last_spring = -1;
        const float lens = g_cv.seen[28], spring = g_cv.seen[31];
        if (last_lens >= 0 && (lens != last_lens || spring != last_spring))
            g_cv.flips.fetch_add(1, std::memory_order_relaxed);
        last_lens = lens, last_spring = spring;
    }
    if (g_cv.dof.load(std::memory_order_relaxed)) {
        for (int i = 16; i < 20; ++i)
            m[i] = 0.5f;
        m[23] = 1.f;
        m[24] = 1.5f, m[25] = 1.f, m[26] = 90.f, m[27] = 1.f;
        m[28] = std::clamp(g_cv.fnum.load(std::memory_order_relaxed), 1.f, 32.f);
        m[29] = d;  // the depth of the point the camera circles: the character
        m[30] = 1.f;
        m[31] = 100.f, m[32] = 300.f;
        for (int i = 33; i <= 40; ++i)  // the rest of the lens settings off, and no motion blur (+0xa0)
            m[i] = 0.f;
    }
    // the editor lamps in this picture: the editor lamp a little above and beside the camera, the fill from the other
    // side, weaker and lower, so the face has no black half
    if (const float key = g_cvl.key.load(std::memory_order_relaxed); key > 0 && g_cvl.on.load(std::memory_order_relaxed)) {
        const uintptr_t fn = g_cvl.fn.load(std::memory_order_relaxed), lk = g_cvl.lock.load(std::memory_order_relaxed);
        if (fn && lk && cvl_game_thread()) {
            const uintptr_t en = g_base + S_LOCK_ENTER.rva, lv = g_base + S_LOCK_LEAVE.rva;
            const float kh = h + 0.5f, fh = h - 0.9f;
            bool ok = true;
            if (const int rn = std::min(g_cvr.n.load(std::memory_order_relaxed), 8); rn > 0) {  // ui2 B2: the picture rack, a pair per copy
                const float rr = g_cvr.range.load(std::memory_order_relaxed), rk = key * g_cvr.k.load(std::memory_order_relaxed);
                for (int i = 0; i < rn && ok; ++i) {
                    const float cx = g_cvr.x[i].load(std::memory_order_relaxed), cy = g_cvr.y[i].load(std::memory_order_relaxed), cz = g_cvr.z[i].load(std::memory_order_relaxed);
                    ok = cvl_draw(fn, lk, en, lv, cx + std::cos(kh) * 0.9f, cy + std::sin(kh) * 0.9f, cz + 0.45f, 255, 244, 230, rr, rk) &&
                         cvl_draw(fn, lk, en, lv, cx + std::cos(fh) * 1.0f, cy + std::sin(fh) * 1.0f, cz + 0.1f, 214, 224, 255, rr, rk * 0.45f);
                }
            } else
                ok = cvl_draw(fn, lk, en, lv, t[0] + std::cos(kh) * 1.6f, t[1] + std::sin(kh) * 1.6f, t[2] + 0.7f, 255, 244, 230, 6.f, key) &&
                     cvl_draw(fn, lk, en, lv, t[0] + std::cos(fh) * 1.8f, t[1] + std::sin(fh) * 1.8f, t[2] + 0.15f, 214, 224, 255, 6.f, key * 0.45f);
            if (ok)
                g_cvl.lit.fetch_add(1, std::memory_order_relaxed);
            else
                g_cvl.faults.fetch_add(1, std::memory_order_relaxed), g_cvl.fn.store(0);  // not again until the next start
        } else if (fn)
            g_cvl.other_thread.fetch_add(1, std::memory_order_relaxed);
    }
    g_cv.frames.fetch_add(1, std::memory_order_relaxed);
}
CvHook* cv_hook_find()
{
    char v[40] = {};
    if (!GetEnvironmentVariableA("MODMEE_CAM_HOOK", v, sizeof v))
        return nullptr;
    const auto a = static_cast<uintptr_t>(_strtoui64(v, nullptr, 16));
    CvHook probe{};
    if (a < 0x10000 || !readable(a, sizeof(CvHook)) || !safe_read(a, &probe, sizeof probe) || probe.magic != CV_MAGIC || probe.target != g_base + S_CAM_FINAL_SET.rva)
        return nullptr;
    return reinterpret_cast<CvHook*>(a);
}
std::string cv_hook_install()
{
    if (!g_cvh)
        g_cvh = cv_hook_find();
    if (g_cvh && g_cvh->installed) {
        InterlockedExchangePointer(&g_cvh->cb, reinterpret_cast<void*>(&cv_frame_cb));
        return "";
    }
    if (!site_ok(S_CAM_FINAL_SET))
        return "the game's camera routine is not what this build expects";
    const uintptr_t target = g_base + S_CAM_FINAL_SET.rva;
    if (!g_cvh) {
        auto* h = static_cast<CvHook*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!h)
            return "no memory for the stub";
        memset(h, 0, sizeof *h);
        h->magic = CV_MAGIC;
        h->target = target;
        uint8_t* q = h->stub;
        auto put = [&](std::initializer_list<uint8_t> b) { for (uint8_t x : b) *q++ = x; };
        auto imm = [&](uint64_t x) { memcpy(q, &x, 8); q += 8; };
        const uint64_t fin = g_base + CV_FINAL_RVA, cp = g_base + CV_COPY_RVA;
        put({0x48, 0x83, 0xEC, 0x28});              // sub rsp, 28h
        put({0x48, 0x89, 0xCA});                    // mov rdx, rcx
        put({0x48, 0xB9}), imm(fin);                // mov rcx, final frame
        put({0x48, 0xB8}), imm(cp);                 // mov rax, the copy routine
        put({0xFF, 0xD0});                          // call rax
        put({0x49, 0xBA}), imm(reinterpret_cast<uint64_t>(&h->busy));
        put({0xF0, 0x41, 0xFF, 0x02});              // lock inc dword [r10]
        put({0x48, 0xB8}), imm(reinterpret_cast<uint64_t>(&h->cb));
        put({0x48, 0x8B, 0x00});                    // mov rax, [rax]
        put({0x48, 0x85, 0xC0});                    // test rax, rax
        put({0x74, 0x0C});                          // jz over the call
        put({0x48, 0xB9}), imm(fin);                // mov rcx, final frame
        put({0xFF, 0xD0});                          // call rax
        put({0x49, 0xBA}), imm(reinterpret_cast<uint64_t>(&h->busy));
        put({0xF0, 0x41, 0xFF, 0x0A});              // lock dec dword [r10]
        put({0x48, 0x83, 0xC4, 0x28, 0xC3});        // add rsp, 28h ; ret
        const uint8_t uw[8] = {0x01, 0x04, 0x01, 0x00, 0x04, 0x42, 0x00, 0x00};  // one code: sub rsp, 28h
        memcpy(h->unwind, uw, sizeof uw);
        const uintptr_t base = reinterpret_cast<uintptr_t>(h);
        h->rf.BeginAddress = static_cast<DWORD>(reinterpret_cast<uintptr_t>(h->stub) - base);
        h->rf.EndAddress = static_cast<DWORD>(reinterpret_cast<uintptr_t>(q) - base);
        h->rf.UnwindData = static_cast<DWORD>(reinterpret_cast<uintptr_t>(h->unwind) - base);
        FlushInstructionCache(GetCurrentProcess(), h, 0x1000);
        if (!RtlAddFunctionTable(&h->rf, 1, static_cast<DWORD64>(base)))
            logf("editor view: could not register the stub's unwind data (continuing)");
        char v[40];
        snprintf(v, sizeof v, "%llx", static_cast<unsigned long long>(base));
        SetEnvironmentVariableA("MODMEE_CAM_HOOK", v);
        g_cvh = h;
    }
    InterlockedExchangePointer(&g_cvh->cb, reinterpret_cast<void*>(&cv_frame_cb));
    uint8_t jmp[14] = {0xFF, 0x25, 0, 0, 0, 0};
    const uint64_t to = reinterpret_cast<uint64_t>(g_cvh->stub);
    memcpy(jmp + 6, &to, 8);
    int r = -2;
    for (int tries = 0; tries < 20 && r == -2; ++tries)
        r = st_patch_code(target, jmp, sizeof jmp, 15);
    if (r < 0)
        return r == -1 ? "could not list the threads" : r == -2 ? "a thread stayed inside the routine" : "could not make the code writable";
    g_cvh->installed = 1;
    logf("editor view: in place at %p (stub %p, %d threads held for the write)", reinterpret_cast<void*>(target), static_cast<void*>(g_cvh->stub), r);
    return "";
}
// The second place: where the game hands that final picture to the screen each frame. Ours goes over it just before.
const Site S_CAM_TO_VIEW{0x00A81B08, {0x48, 0x8d, 0x15, 0x31, 0xb4, 0x5a, 0x09, 0x48, 0x89, 0xf9, 0xe8, 0x99, 0xdd, 0x92, 0x04, 0x48}};
CvHook* g_cvh2 = nullptr;
CvHook* cv_hook2_find()
{
    char v[40] = {};
    if (!GetEnvironmentVariableA("MODMEE_CAM_HOOK2", v, sizeof v))
        return nullptr;
    const auto a = static_cast<uintptr_t>(_strtoui64(v, nullptr, 16));
    CvHook probe{};
    if (a < 0x10000 || !readable(a, sizeof(CvHook)) || !safe_read(a, &probe, sizeof probe) || probe.magic != CV_MAGIC + 1 || probe.target != g_base + S_CAM_TO_VIEW.rva)
        return nullptr;
    return reinterpret_cast<CvHook*>(a);
}
std::string cv_hook2_install()
{
    if (!g_cvh2)
        g_cvh2 = cv_hook2_find();
    if (g_cvh2 && g_cvh2->installed) {
        InterlockedExchangePointer(&g_cvh2->cb, reinterpret_cast<void*>(&cv_frame_cb));
        return "";
    }
    if (!site_ok(S_CAM_TO_VIEW))
        return "the game's picture routine is not what this build expects";
    const uintptr_t target = g_base + S_CAM_TO_VIEW.rva;
    if (!g_cvh2) {
        auto* h = static_cast<CvHook*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!h)
            return "no memory for the stub";
        memset(h, 0, sizeof *h);
        h->magic = CV_MAGIC + 1;
        h->target = target;
        uint8_t* q = h->stub;
        auto put = [&](std::initializer_list<uint8_t> b) { for (uint8_t x : b) *q++ = x; };
        auto imm = [&](uint64_t x) { memcpy(q, &x, 8); q += 8; };
        const uint64_t fin = g_base + CV_FINAL_RVA, cp = g_base + CV_COPY_RVA;
        put({0x49, 0xBA}), imm(reinterpret_cast<uint64_t>(&h->busy));
        put({0xF0, 0x41, 0xFF, 0x02});              // lock inc dword [r10]
        put({0x48, 0xB8}), imm(reinterpret_cast<uint64_t>(&h->cb));
        put({0x48, 0x8B, 0x00});                    // mov rax, [rax]
        put({0x48, 0x85, 0xC0});                    // test rax, rax
        put({0x74, 0x0C});                          // jz over the call
        put({0x48, 0xB9}), imm(fin);                // mov rcx, final frame
        put({0xFF, 0xD0});                          // call rax
        put({0x49, 0xBA}), imm(reinterpret_cast<uint64_t>(&h->busy));
        put({0xF0, 0x41, 0xFF, 0x0A});              // lock dec dword [r10]
        put({0x48, 0xBA}), imm(fin);                // mov rdx, final frame   (the game's own three instructions)
        put({0x48, 0x89, 0xF9});                    // mov rcx, rdi
        put({0x48, 0xB8}), imm(cp);                 // mov rax, the copy routine
        put({0xFF, 0xD0});                          // call rax
        put({0xFF, 0x25, 0, 0, 0, 0}), imm(target + 15);  // back into the game's routine
        FlushInstructionCache(GetCurrentProcess(), h, 0x1000);
        char v[40];
        snprintf(v, sizeof v, "%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(h)));
        SetEnvironmentVariableA("MODMEE_CAM_HOOK2", v);
        g_cvh2 = h;
    }
    InterlockedExchangePointer(&g_cvh2->cb, reinterpret_cast<void*>(&cv_frame_cb));
    uint8_t jmp[15] = {0xFF, 0x25, 0, 0, 0, 0};
    const uint64_t to = reinterpret_cast<uint64_t>(g_cvh2->stub);
    memcpy(jmp + 6, &to, 8);
    jmp[14] = 0x90;
    int r = -2;
    for (int tries = 0; tries < 20 && r == -2; ++tries)
        r = st_patch_code(target, jmp, sizeof jmp, 15);
    if (r < 0)
        return r == -1 ? "could not list the threads" : r == -2 ? "a thread stayed inside the routine" : "could not make the code writable";
    g_cvh2->installed = 1;
    logf("editor view: second place in at %p (stub %p, %d threads held for the write)", reinterpret_cast<void*>(target), static_cast<void*>(g_cvh2->stub), r);
    return "";
}
void cv_hook_release()  // the mod is being reloaded: the stub stays, it just calls nothing
{
    g_cv.on = 0;
    if (!g_cvh)
        g_cvh = cv_hook_find();
    if (g_cvh)
    InterlockedExchangePointer(&g_cvh->cb, nullptr);
    for (int i = 0; g_cvh && i < 2000 && g_cvh->busy > 0; ++i)
        Sleep(1);
    if (!g_cvh2)
        g_cvh2 = cv_hook2_find();
    if (g_cvh2) {
        InterlockedExchangePointer(&g_cvh2->cb, nullptr);
        for (int i = 0; i < 2000 && g_cvh2->busy > 0; ++i)
            Sleep(1);
    }
}
struct CcCam {
    float head = 180, pitch = 4;  // degrees: 180 = in front of the character; up
    float dist = 2.6f, lift = 0;  // metres from the point looked at; that point moved up or down
    int view = -1;                // the lit button (3 legs, 4 feet: shop framings with no button)
    int low = 0;                  // 1 legs, 2 feet: the point looked at is down the legs (zoom and turn keep it)
    bool held = false;            // our picture is on
    float face = 0;               // where the character faced when the screen opened (radians, world)
    std::string why;              // why the editor view is not on
} g_ccam;
float g_ccam_far = 2.5f;
float g_ccam_fov = 32.f;
float g_ccam_light = 200.f;
bool g_cc_quiet = true;
float g_ccam_settle = 0.02f;
float g_ccam_facez = -0.04f;
float g_ccam_near = 0.9f;
bool g_ccam_behind = false;  // cc_auto_frame turned the view round for the Back page; a view button turns it to the front
void cc_cam_view(int v)  // 0 face, 1 upper body, 2 whole body: all from the front; 3 legs, 4 feet (the shop's lower framings)
{
    g_ccam_behind = false;
    g_ccam.view = std::clamp(v, 0, 4);
    g_ccam.low = g_ccam.view == 3 ? 1 : g_ccam.view == 4 ? 2 : 0;
    g_ccam.head = 180;
    g_ccam.lift = 0;
    static const float PITCH[5] = {2.f, 4.f, 6.f, 14.f, 20.f}, DIST[5] = {1.0f, 1.9f, 3.7f, 2.2f, 1.5f};  // legs/feet: the game's shop looks down 15 and 22 degrees
    g_ccam.pitch = PITCH[g_ccam.view];
    g_ccam.dist = DIST[g_ccam.view];  // shop-ui: the character fills the open part as in a shop
    static const char* const NAME[5] = {"face", "upper body", "whole body", "legs", "feet"};
    logf("view: %s", NAME[g_ccam.view]);
}
void cc_cam_turn(float dh, float dp)
{
    cc_view_touched();  // VIEWCOVER-2 (a drag on the view, the pad's stick)
    g_ccam.head = std::remainder(g_ccam.head + dh, 360.f);
    g_ccam.pitch = std::clamp(g_ccam.pitch + dp, -35.f, 75.f);
}
void cc_cam_zoom(float steps)
{
    cc_view_touched();  // VIEWCOVER-2 (the wheel, the pad's stick)
    g_ccam.dist = std::clamp(g_ccam.dist * std::pow(0.88f, steps), 0.3f, 6.f);
    g_ccam.view = -1;
}
int g_ccam_show = 0;
uintptr_t cc_show_ptr()
{
    static uintptr_t ptr = 0;
    static double next = 0;
    static vise::NativeHandle was{};
    if (g_now < next)
        return ptr;
    next = g_now + 1.0;
    vise::NativeCall b{};
    vise::NativeHandle ped{};
    if (!call(0xDA47D31E9BE29968ULL, b) || !(ped = b.return_handle()).valid())  // _GET_PARTNER_PED
        return ptr = 0;
    const uintptr_t p = ped_ptr_by_handle(ped);
    if (p != ptr || ped.lo != was.lo || ped.hi != was.hi) {
        const vise::Vec3 c = coords_of(ped), me = player_ptr() ? coords_of(entity_guid(player_ptr())) : vise::Vec3{};
        logf("editor view: the other character is %s, at %.1f %.1f %.1f, %.0f m from the played one", p ? "in the world" : "not found among the people in the world", c.x, c.y, c.z,
             std::sqrt((c.x - me.x) * (c.x - me.x) + (c.y - me.y) * (c.y - me.y) + (c.z - me.z) * (c.z - me.z)));
    }
    was = ped;
    return ptr = p;
}
// owns. It stands still in its own spot, away from wherever the played character is, and is deleted when the screen closes.
constexpr uint64_t CC_DOLL_JASON = 0xFBF1DAE41545B75Dull;  // his model as the game plays him: accepted for a copy
// ---- A person in the world ("Person nearby"): the adult-checked person next to the played character is edited on a
// stand-in like the main characters. What is chosen is kept per model and written onto the people of that model in the
// world, whenever they are there (body sliders and size; nobody is made a mission person, nobody is switched).
struct CcNpc {
    uint64_t model = 0;
    uint32_t who = 0;  // the key their files go by
    std::string label;
    std::vector<Item> worn;
    std::vector<Item> fresh;  // what the editor's fresh copy of their model wore before anything was put on it
    uint32_t fresh_kit = 0;   // the outfit that fresh copy wore
    uintptr_t ptr = 0;        // "Person nearby": the very person picked (0: picked from the list)
    uint32_t worn_kit = 0;    // "Person nearby": the outfit that person wore when picked (0: from the list, or not told)
    bool checked = false;  // the adult check passed already (a saved record, or the person in the world); else it is made on the copy
} g_npc;
// The pieces that make the body (heads, upper and lower body): the same in a and b, and b has some.
bool npc_same_body(const std::vector<Item>& a, const std::vector<Item>& b)
{
    int n = 0;
    for (const auto& i : b)
        if (in(zt::HEADS, i.h) || is_body_mesh(i.h)) {
            ++n;
            if (!contains(a, i.h))
                return false;
        }
    for (const auto& i : a)
        if ((in(zt::HEADS, i.h) || is_body_mesh(i.h)) && !contains(b, i.h))
            return false;
    return n > 0;
}
// What the person picked wore is not their own body (someone's look, or what is left of one: 12-09 a person stood there
// in 21 pieces of another person's look, headless): their fresh copy tells.
bool npc_worn_foreign() { return g_npc.fresh.size() >= 3 && !g_npc.worn.empty() && !npc_same_body(g_npc.worn, g_npc.fresh); }
// "Their own look" on the copy: what they wore when picked, unless that is not their own body - then their fresh copy's.
const std::vector<Item>& npc_own() { return npc_worn_foreign() ? g_npc.fresh : g_npc.worn; }
// The outfit those pieces belong to (0: not known - hold_outfit takes the model's first): the one the person picked in
// the world wore; for someone from the list, or when their own look is the fresh copy's, the fresh copy's (a record
// from the list goes onto the fresh copy while that outfit is in memory).
uint32_t npc_own_kit() { return g_npc.ptr && g_npc.worn_kit && !npc_worn_foreign() ? g_npc.worn_kit : g_npc.fresh_kit; }
bool g_npc_browse = false;  // the list of everyone is open to pick a person of the world
struct NpcEdit {
    uint64_t model = 0;
    float size = 0;
    int skin = 0;  // skin tone (skin.inc puts it on everyone of this model)
    std::vector<std::pair<uint32_t, float>> ctl;
    uint64_t look = 0;  // whose look they wear in the world (0: their own); taken from that person's record when loaded
    std::vector<Item> look_items;
    std::vector<std::pair<uint32_t, float>> look_dofs;
    WearSet wear;  // the wardrobe pieces picked for them (wear.inc)
    uint32_t gen = 0;  // one more with every Save: the people of the world are dressed anew
    std::vector<Item> look_id;  // the look's own pieces without its clothes (head, skin, hair, body): on them in every outfit
    bool split_later = false;   // look_id could not be made yet (the game's item definitions not readable)
};
std::vector<NpcEdit> g_npc_edits;
uint32_t g_npc_gen = 0;
bool g_npc_loaded = false;
// ---- A changed person in every outfit (owner 12-09: "it should be the character I chose but with her bikini on")
// Before: the look went onto a person of the world once (up to 6 tries) and was never looked at again; when the game
// dressed them anew (a cutscene's bikini, an activity, a mission) it put their own head and body back with its outfit, and
// they stayed themselves. Now the chosen person's head, skin, hair and body go onto them with EVERY outfit the game
// gives them - the dress gate does it before the outfit goes on (dressgate.inc), the world tick checks every second
// and puts it right where the gate could not - and the clothes are the game's (their own, a cutscene's, a mission's),
// with their wardrobe set from the editor laid over them.
// Pieces as clothes or the body's own: the game's own split, read on a body with its appearance copy (head, skin, hair,
// tattoos, piercings, nails ...: COPY_APPEARANCE_OF_PED_TO_COLL) - what it wears beyond that is clothing. Learnt per piece
// and per place (each piece takes one place on a body; places are the same for everyone), on the mod's tick; a place
// never seen on a body: its wardrobe kind (clothing and accessories, or hair, makeup, tattoos ...). The item tables and
// the item definitions do not know a character's own pieces (cs_alicia: 40 of 44 in no table, her clothes no items).
std::unordered_map<uint32_t, uint8_t> g_pg_cls;    // piece -> 1 clothing, 2 the body's own
std::unordered_map<uint32_t, uint8_t> g_pg_place;  // place -> the same
uint8_t pg_cls(uint32_t h)  // memory only (the gate uses it too): 0 not known yet
{
    // Incomplete appearance reads can make an identity part look like clothing.
    if (in(zt::HEADS,h) || is_body_mesh(h)) return 2;
    if (const auto it = g_pg_cls.find(h); it != g_pg_cls.end())
        return it->second;
    const uint32_t sl = wd_slot(h);
    if (!sl)
        return 0;
    if (const auto it = g_pg_place.find(sl); it != g_pg_place.end())
        return it->second;
    if (const auto it = g_wd_slot_kind.find(sl); it != g_wd_slot_kind.end() && it->second >= 0 && it->second < WD_N)
        return wd::CATS[it->second].group == 0 ? 1 : 2;
    return 0;
}
// Kept across game starts in modmee_pieces.txt ("place <hex> <1|2>", "piece <hex> <1|2>"): a changed person is split
// right from the start of the next run, not only once their look has been on a body.
bool g_pg_dirty = false;
std::filesystem::path pg_file() { return g_dir / L"modmee_pieces.txt"; }
void pg_load()
{
    FILE* f = _wfopen(pg_file().c_str(), L"rb");
    if (!f)
        return;
    char line[96];
    size_t n = 0;
    while (fgets(line, sizeof line, f)) {
        unsigned h = 0, c = 0;
        if (sscanf(line, "place %x %u", &h, &c) == 2 && h && (c == 1 || c == 2))
            g_pg_place[h] = static_cast<uint8_t>(c), ++n;
        else if (sscanf(line, "piece %x %u", &h, &c) == 2 && h && (c == 1 || c == 2) && g_pg_cls.size() < 50000)
            g_pg_cls[h] = static_cast<uint8_t>(c), ++n;
    }
    fclose(f);
    logf("person edit: %zu places and %zu pieces known as clothes or the body's own (modmee_pieces.txt)", g_pg_place.size(), g_pg_cls.size());
}
void pg_save()
{
    if (!g_pg_dirty)
        return;
    const auto tmp = g_dir / L"modmee_pieces.tmp";
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f)
        return;
    fprintf(f, "# Modmee: what a body wears, split as the game splits it (its appearance, or clothing). Rebuilt by itself if deleted.\n");
    for (const auto& [h, c] : g_pg_place)
        fprintf(f, "place %08x %u\n", h, static_cast<unsigned>(c));
    for (const auto& [h, c] : g_pg_cls)
        fprintf(f, "piece %08x %u\n", h, static_cast<unsigned>(c));
    if (fclose(f) == 0 && MoveFileExW(tmp.c_str(), pg_file().c_str(), MOVEFILE_REPLACE_EXISTING))
        g_pg_dirty = false;
}
// What a body wears, split as the game splits it (the mod's tick only). false: its appearance could not be read.
bool pg_learn(vise::NativeHandle h, const std::vector<Item>& worn)
{
    if (worn.size() < 3)
        return false;
    std::vector<Item> app;
    if (const uint32_t c = coll_new(); coll_valid(c)) {
        if (coll_capture_appearance(c, h))
            app = coll_items(c);
        coll_release(c);
    }
    int own = 0;
    for (const auto& i : worn)
        own += contains(app, i.h) ? 1 : 0;
    if (own < 3)
        return false;  // not a whole appearance: nothing learnt
    for (const auto& i : worn) {
        const uint8_t c = (in(zt::HEADS,i.h) || is_body_mesh(i.h) || contains(app, i.h)) ? 2 : 1;
        if (g_pg_cls.size() < 50000) {
            auto [it, fresh] = g_pg_cls.try_emplace(i.h, c);
            if (fresh || it->second != c)
                it->second = c, g_pg_dirty = true;
        }
        if (const uint32_t sl = wd_slot(i.h)) {
            auto [it, fresh] = g_pg_place.try_emplace(sl, c);
            if (fresh || it->second != c)
                it->second = c, g_pg_dirty = true;
        }
    }
    return true;
}
// The look's own pieces, without its clothes (fewer than 3: the whole look as before - never a head missing). A piece
// not known yet: the whole look for now, split again by the world tick once it is (it learns from the people wearing it).
void npc_look_split(NpcEdit& e)
{
    e.look_id.clear();
    e.split_later = false;
    for (const auto& i : e.look_items) {
        const uint8_t c = pg_cls(i.h);
        if (c == 0)
            e.split_later = true;
        else if (c == 2)
            e.look_id.push_back(i);
    }
    if (e.split_later || e.look_id.size() < 3)
        e.look_id.clear();
}
// What a changed person wears with an outfit: the chosen person's own pieces first, then the clothes of the outfit
// (a later piece wins a place: clothes over the bare body), then their wardrobe set. Pieces not known yet as clothes or
// not are counted in *unknown and left out (the gate then leaves that outfit to the tick, which learns them first).
std::vector<Item> pg_want(const NpcEdit& e, const std::vector<Item>& game, int* unknown)
{
    std::vector<Item> w;
    if (e.look_items.empty())
        w = game;
    else if (e.look_id.empty())
        w = e.look_items;  // the look not told apart from its clothes yet: the whole look, as before
    else {
        w.reserve(e.look_id.size() + game.size());
        w = e.look_id;
        for (const auto& g : game) {
            const uint8_t c = pg_cls(g.h);
            if (c == 0 && unknown)
                ++*unknown;
            if (c == 1 && !contains(w, g.h))
                w.push_back(g);
        }
    }
    return e.wear.empty() ? w : wd_merge(w, e.wear, false, false, false);
}
// The people of the world with a change of a saved record, as the world tick knows them (also read by the dress gate,
// under its lock: the tick holds it while it runs).
struct PgSeen {
    uint64_t lo = 0;
    int ok = 0;  // 1 adult, -1 refused
    float own = 0;
    bool said = false;
    uint32_t pending = 0xFFFFFFFF;  // the look's pieces, asked of the game
    std::pair<uint64_t, uint64_t> id{};
    double at = 0, next = 0;
    int tries = 0;
    uint64_t look = 0;      // the look last put on them
    double dofs_until = 0;  // the look's body controls are written until then (after each time it goes on)
    bool put = false;       // the look went on them (said once)
    uint32_t gen = 0;       // the Save they were last dressed for
    double gate_at = -100;  // the dress gate gave them ours then: the tick looks again a moment later
    bool defer = false;     // the gate left an outfit of the game's to the tick (pieces not known yet, not checked yet)
    std::vector<double> redo;  // when the tick dressed them anew (at most 4 a minute)
    double quiet_until = 0;
    CtlHold hold;  // nopoll N2c: their body controls - written where they differ, let go when the game keeps them
};
std::unordered_map<uintptr_t, PgSeen> g_pg_seen;
std::atomic<uintptr_t> g_pg_missed{0};  // a person the gate could not answer for (the tick ran): looked at at once
// The models with a look or a wardrobe set, for the gate's quick test inside the game's call (no lock there)
std::atomic<uint64_t> g_pg_models[32];
std::atomic<uint32_t> g_pg_n{0};
void pg_models_sync()
{
    static uint32_t gen = 0xFFFFFFFFu;
    static size_t cnt = static_cast<size_t>(-1);
    if (gen == g_npc_gen && cnt == g_npc_edits.size())
        return;
    gen = g_npc_gen, cnt = g_npc_edits.size();
    uint32_t n = 0;
    g_pg_n.store(0, std::memory_order_release);
    for (const NpcEdit& e : g_npc_edits)
        if (n < 32 && (!e.look_items.empty() || !e.wear.empty()) && !model_child(e.model))
            g_pg_models[n++].store(e.model, std::memory_order_relaxed);
    g_pg_n.store(n, std::memory_order_release);
}
bool pg_listed(uintptr_t ped)  // memory reads only
{
    const uint32_t n = g_pg_n.load(std::memory_order_acquire);
    if (!n)
        return false;
    uintptr_t arch = 0;
    uint64_t m = 0;
    if (!rd(ped + 0x20, arch) || arch < 0x10000 || !rd(arch + 0x60, m) || !m)
        return false;
    for (uint32_t i = 0; i < n && i < 32; ++i)
        if (g_pg_models[i].load(std::memory_order_relaxed) == m)
            return true;
    return false;
}
// A person's saved look taken back (their own look again, another look, or Save with nothing kept): the people of that
// model in the world who still wear the old look get their own pieces back, as the editor's fresh copy of them wore
// them (owner 12-08: a person kept another's look, headless, after being set back to their own). Each person once,
// for three minutes after the Save.
struct NpcRestore {
    uint64_t model = 0;
    std::vector<Item> old;  // the pieces taken back: whoever wears 3 or more of them is put back
    std::vector<Item> own;  // their own pieces
    uintptr_t only = 0;     // the person picked, who wore no body of their own: put back whatever they wear
    uint32_t kit = 0;       // the outfit their own pieces belong to (the fresh copy's; 0: the model's first)
    double until = 0, ask = 0, seen = 0;  // seen: when people of the model were last in the world
    struct Pend {
        int st = 0;  // 1 asked of the game, 2 done (or given up)
        uint32_t coll = 0xFFFFFFFF;
        std::pair<uint64_t, uint64_t> req{};
        double at = 0, next = 0;
        int tries = 0;
    };
    std::unordered_map<uintptr_t, Pend> per;
};
std::vector<NpcRestore> g_npc_restore;
// A person's pieces on someone else stay only while that person's model with their outfit is in memory: the game lets
// them go a moment after nothing holds it any more (12-09: a person wore another's saved look for one second - until the
// editor's copy, which held that outfit, was deleted - then the pieces went and a retry put on only what the game
// still took: a half look, headless and naked). So while people of the world wear a person's pieces, that model with
// its outfit stays asked for here, as the look machines do for Jason and for the editor's copy.
struct OutfitHold {
    uint16_t word = 0;  // the game's request (model with outfit); 0: none
    uint32_t mid = INVALID_MODEL_ID;
    IdOut oid{};
    double used = 0, asked = 0, next = 0, in_at = 0;  // in_at: last seen in memory
    int said = 0;  // 1 told it could not be asked for, 2 told it is asked for
};
std::map<std::pair<uint64_t, uint32_t>, OutfitHold> g_holds;  // (model, outfit; 0: the model's first outfit)
// Keeps model m wearing outfit kit (0, or one the model does not have: its first) in memory while it is used (let go 30 s
// after the last use). 2: in memory, 1: go ahead all the same (it could not be asked for, or 8 s went by), 0: wait.
int hold_outfit(uint64_t m, uint32_t kit = 0)
{
    if (!m)
        return 1;
    OutfitHold& h = g_holds[{m, kit}];
    h.used = g_now;
    if (h.word && model_outfit_loaded(h.mid, h.oid))
        h.in_at = g_now;
    else if (h.word && g_now - std::max(h.asked, h.in_at) > 15.0) {  // asked for, yet not in memory for 15 s: asked anew
        ol_word_drop(h.word);
        h.next = 0;
    }
    if (!h.word && g_now >= h.next) {
        h.next = g_now + 5.0;
        if (!h.asked)
            h.asked = g_now;
        const uint32_t mid = g_wear_ok ? model_id_of(m) : INVALID_MODEL_ID;
        const auto outfits = mid != INVALID_MODEL_ID ? model_outfits(m) : std::vector<std::pair<uint32_t, bool>>{};
        uint32_t want = outfits.empty() ? 0 : outfits.front().first;
        if (kit && std::any_of(outfits.begin(), outfits.end(), [&](const auto& o) { return o.first == kit; }))
            want = kit;
        IdOut oid{};
        if (want && model_outfit_id(mid, want, oid)) {
            const uint16_t w = request_model_wearing(mid, oid);
            if (w & MODEL_REQUEST_INDEX_MASK)
                h.word = w, h.mid = mid, h.oid = oid, h.asked = g_now;
        }
        if (h.said < (h.word ? 2 : 1)) {
            h.said = h.word ? 2 : 1;
            logf("person edit: model %016llx wearing outfit %08x is kept in memory while people wear its pieces=%d", static_cast<unsigned long long>(m), want, h.word != 0);
        }
    }
    if (h.word && h.in_at == g_now)
        return 2;
    return g_now - h.asked > 8.0 ? 1 : 0;
}
// The editor's own request for a model with its first outfit is handed over (no moment without one), or let go.
void hold_adopt(uint64_t m, uint16_t& w, uint32_t mid, const IdOut& oid)
{
    if (!w)
        return;
    if (!m || !(w & MODEL_REQUEST_INDEX_MASK)) {
        ol_word_drop(w);
        return;
    }
    OutfitHold& h = g_holds[{m, 0u}];
    if (h.word) {
        ol_word_drop(w);
        return;
    }
    h.word = w, h.mid = mid, h.oid = oid, h.used = g_now, h.asked = g_now, h.said = 2;
    w = 0;
}
void holds_tick()
{
    for (auto it = g_holds.begin(); it != g_holds.end();) {
        if (g_now - it->second.used > 30.0) {
            ol_word_drop(it->second.word);
            it = g_holds.erase(it);
        } else
            ++it;
    }
}
void holds_drop()
{
    for (auto& [m, h] : g_holds)
        ol_word_drop(h.word);
    g_holds.clear();
}
// A person's putting back ends (a new look saved for that model): what was asked of the game is let go.
void npc_restore_drop(uint64_t model)
{
    for (auto& r : g_npc_restore)
        if (r.model == model)
            for (auto& [p, x] : r.per)
                if (coll_valid(x.coll))
                    coll_release(x.coll), x.coll = 0xFFFFFFFF;
    g_npc_restore.erase(std::remove_if(g_npc_restore.begin(), g_npc_restore.end(), [&](const NpcRestore& r) { return r.model == model; }), g_npc_restore.end());
}
uint32_t npc_who(uint64_t m)
{
    uint32_t k = static_cast<uint32_t>(m ^ (m >> 32));
    if (!k || k == PERSCHAR_LUCIA || k == PERSCHAR_JASON)
        k ^= 0x5BD1E995u;
    return k;
}
std::filesystem::path npc_file(uint64_t m)
{
    wchar_t n[64];
    swprintf(n, 64, L"modmee_npc_%016llx.txt", static_cast<unsigned long long>(m));
    return g_dir / n;
}
bool npc_read(const std::filesystem::path& f, NpcEdit& e)
{
    FILE* fp = _wfopen(f.c_str(), L"rb");
    if (!fp)
        return false;
    char line[2400];
    while (fgets(line, sizeof line, fp)) {
        unsigned id = 0;
        unsigned long long m = 0;
        float v = 0;
        if (wd_read_line(line, e.wear))
            continue;
        if (sscanf(line, "model %llx", &m) == 1)
            e.model = m;
        else if (sscanf(line, "look %llx", &m) == 1)
            e.look = m;
        else if (sscanf(line, "size %f", &v) == 1)
            e.size = v > 0 ? std::clamp(v, CC_MIN_SIZE, CC_MAX_SIZE) : 0;
        else if (int sv = 0; sscanf(line, "skin %d", &sv) == 1)
            e.skin = std::clamp(sv, -100, 100);
        else if (sscanf(line, "ctl %x %f", &id, &v) == 2 && std::isfinite(v) && e.ctl.size() < 2000)
            e.ctl.emplace_back(id, v);
    }
    fclose(fp);
    return e.model != 0;
}
void npc_load_all()
{
    g_npc_loaded = true;
    g_npc_edits.clear();
    if (static bool pieces = false; !pieces) {
        pieces = true;
        pg_load();
    }
    std::error_code ec;
    for (auto it = std::filesystem::directory_iterator(g_dir, ec); !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
        const std::wstring n = it->path().filename().wstring();
        if (n.rfind(L"modmee_npc_", 0) != 0 || it->path().extension() != L".txt")
            continue;
        NpcEdit e;
        if (!npc_read(it->path(), e) || model_child(e.model))
            continue;
        if (e.look) {  // the look's person: their record, adult-checked again now; nothing is taken from one that fails
            PersonRead r;
            std::string why;
            if (model_child(e.look) || !person_load(e.look, r, &why) || !r.sure || r.items.size() < 3) {
                logf("person edit: model %016llx - the look of model %016llx is not used (%s)", static_cast<unsigned long long>(e.model), static_cast<unsigned long long>(e.look),
                     why.empty() ? "their record is missing" : why.c_str());
                e.look = 0;
            } else {
                e.look_items = r.items, e.look_dofs = r.dofs;
                npc_look_split(e);
                if (!e.split_later)
                    logf("person edit: model %016llx - the look of model %016llx: %zu of its %zu pieces go on in every outfit (the rest are its clothes)",
                         static_cast<unsigned long long>(e.model), static_cast<unsigned long long>(e.look), e.look_id.size(), e.look_items.size());
            }
        }
        if (!e.ctl.empty() || e.size > 0 || e.look || !e.wear.empty()) {
            e.gen = ++g_npc_gen;
            g_npc_edits.push_back(e);
        }
    }
    if (!g_npc_edits.empty())
        logf("person edit: %zu people of the world have saved changes", g_npc_edits.size());
}
// ---- A person of the world in the editor (12-09 rebuild) ------------------------------------------------------------
// Their copy stands in the editor; the one you play stays who he is: no file, look, size or body of his is switched
// over to the person and back (that switch was what broke him). The person's sliders live here, are written onto
// their copy only, and Save puts them on every person of that model in the world (npc_world_tick, adults only).
bool pe_offered(uint32_t id)  // a body control this person has, and one that may be offered
{
    return id != CC_HEAD_SCALE[0] && id != CC_HEAD_SCALE[1] && id != 0x976BDCABu && g_pe.base_of.count(id) != 0;
}
float pe_base_val(uint32_t id)  // their own value, or the look's when they wear someone's look
{
    if (g_pe.look) {
        const auto lk = g_pe.look_of.find(id);
        if (lk != g_pe.look_of.end())
            return lk->second;
    }
    const auto it = g_pe.base_of.find(id);
    return it != g_pe.base_of.end() ? it->second : 0.f;
}
float pe_val(uint32_t id)
{
    const auto it = g_pe.over.find(id);
    return it != g_pe.over.end() ? it->second : pe_base_val(id);
}
void pe_begin()
{
    if (!g_npc_loaded)
        npc_load_all();
    g_pe = PeSession{};
    static int next_session = 0;
    g_pe.session = ++next_session;
    g_pe.on = true;
    g_cc.search.clear();  // shop-ui: the person's pages start unfiltered (the people search was for finding them)
    g_su_reselect = true;
    g_pe.model = g_npc.model, g_pe.who = g_npc.who, g_pe.label = g_npc.label.empty() ? std::string("This person") : g_npc.label;
    g_pe.t0 = g_now;
    for (const NpcEdit& e : g_npc_edits)
        if (e.model == g_pe.model) {
            for (const auto& [id, v] : e.ctl)
                g_pe.over[id] = v;
            g_pe.size = e.size;
            g_pe.skin = e.skin;
            g_pe.wear = e.wear;
            g_pe.saved = true;
            if (e.look && !e.look_items.empty()) {
                g_pe.look = e.look, g_pe.look_items = e.look_items, g_pe.look_dofs = e.look_dofs, g_pe.look_apply = 1;
                for (const auto& [id, v] : e.look_dofs)
                    g_pe.look_of[id] = v;
            }
        }
    const auto& hashes = cc_people_hashes();
    for (size_t i = 0; i < g_people.size() && i < hashes.size(); ++i) {
        if (hashes[i] == g_pe.model)
            g_pe.sex = cc_sex(g_people[i].first, cc_tag(g_people[i].first));
        if (g_pe.look && hashes[i] == g_pe.look)
            g_pe.look_label = g_people[i].second;
    }
    if (g_pe.look && g_pe.look_label.empty())
        g_pe.look_label = "someone";
    logf("person edit: %s is in the editor (model %016llx)%s - the one you play stays as he is", g_pe.label.c_str(), static_cast<unsigned long long>(g_pe.model),
         g_pe.saved ? ", with their saved change" : "");
}
// The game can keep using the previous edit if writing, replacing or removing
// the file fails. The loader only reads .txt files, never the staging file.
bool pe_persist(const NpcEdit& e, const std::string& label, bool clear)
{
    const auto file = npc_file(e.model);
    if (clear)
        return DeleteFileW(file.c_str()) != 0 || GetLastError() == ERROR_FILE_NOT_FOUND;
    auto tmp = file;
    tmp += L".tmp";
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f)
        return false;
    fprintf(f, "model %016llx\nlabel %s\nsize %.4f\n", static_cast<unsigned long long>(e.model), label.c_str(), e.size);
    if (e.look)
        fprintf(f, "look %016llx\n", static_cast<unsigned long long>(e.look));
    if (e.skin)
        fprintf(f, "skin %d\n", e.skin);
    for (const auto& [id, v] : e.ctl)
        fprintf(f, "ctl %08x %.6f\n", id, v);
    wd_write(f, e.wear);
    const bool written = !ferror(f);
    if (fclose(f) == 0 && written && MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    DeleteFileW(tmp.c_str());
    return false;
}
// Save: what differs from their own goes to modmee_npc_<model>.txt and onto everyone of that model in the world.
bool pe_apply_all(int session)
{
    PeSession& s = g_pe;
    if (!s.on || !s.model || !g_cc.open || g_subj.on || session != s.session || session <= 0 || !s.dirty || g_npc.model != s.model)
        return false;
    if (!s.base_ok) {
        g_cc_note = "Still reading " + s.label + "'s body: save again in a moment.";
        return false;
    }
    if (model_child(s.model)) {  // never: the adult check let them in, this only makes sure
        g_cc_note = "That person cannot be edited: adults only.";
        return false;
    }
    if (s.apply_until < g_now) {
        s.apply_until = g_now + 4;
        g_cc_note = "Update every " + s.label + " in the world? Press Apply to all again to confirm.";
        return false;
    }
    s.apply_until = -1;
    NpcEdit e;
    e.model = s.model;
    e.size = s.size > s.own + 0.002f ? std::clamp(s.size, std::max(s.own, CC_MIN_SIZE), CC_MAX_SIZE) : 0.f;
    e.skin = std::clamp(s.skin, -100, 100);
    for (const auto& [id, v] : s.over)
        if (pe_offered(id) && std::isfinite(v) && std::fabs(v - pe_base_val(id)) > 2e-3f)
            e.ctl.emplace_back(id, v);
    std::sort(e.ctl.begin(), e.ctl.end());
    if (s.look && !s.look_items.empty()) {
        e.look = s.look, e.look_items = s.look_items, e.look_dofs = s.look_dofs;
        npc_look_split(e);
    }
    e.wear = s.wear;
    const bool clear = e.ctl.empty() && e.size <= 0 && !e.skin && !e.look && e.wear.empty();
    if (!pe_persist(e, s.label, clear)) {
        g_cc_note = "Could not save " + s.label + ". The world is unchanged. Your preview is still open.";
        logf("person edit: %s - file %s failed, keeping previous world edit", s.label.c_str(), clear ? "removal" : "update");
        return false;
    }
    {  // what the people of this model in the world wore of the old record comes off them again (their own pieces back)
        const NpcEdit* was = nullptr;
        for (const NpcEdit& x : g_npc_edits)
            if (x.model == e.model)
                was = &x;
        std::vector<Item> old;
        if (was && was->look && was->look != e.look)
            old = was->look_items;
        if (was && !e.look)  // wardrobe pieces of the old set the new one no longer has
            for (const auto& [k, v] : was->wear.kinds)
                for (const auto& x : v)
                    if (!contains(old, x.h) && !(e.wear.has(k) && wd_item_in(e.wear.kinds.at(k), x.h)))
                        old.push_back(x);
        // their own pieces: as a fresh copy of their model wears them (whoever is put back wears the old look, not their
        // own); without a fresh copy, a record read from a hidden copy will do, never what a person nearby wore
        const std::vector<Item>* own = g_npc.fresh.size() >= 3 ? &g_npc.fresh : (!g_npc.ptr && g_npc.worn.size() >= 3) ? &g_npc.worn : nullptr;
        const uintptr_t only = npc_worn_foreign() ? g_npc.ptr : 0;  // the person picked wore no body of their own
        if (e.look || g_npc.model != e.model || !own || (old.empty() && !only)) {
            if (e.look)  // the new look goes over them: nothing to put back
                npc_restore_drop(e.model);
            if (!e.look && g_npc.model == e.model && !own && (!old.empty() || only))
                logf("person edit: %s - their own pieces are not known (no fresh copy read): the old look stays on the people of the world", s.label.c_str());
        } else {
            npc_restore_drop(e.model);
            NpcRestore r;
            r.model = e.model, r.old = old, r.own = *own, r.only = only, r.until = g_now + 180.0;
            r.kit = own == &g_npc.fresh ? g_npc.fresh_kit : 0;
            g_npc_restore.push_back(std::move(r));
            logf("person edit: %s - %s of model %016llx in the world get their own %zu pieces back (%s)", s.label.c_str(),
                 old.empty() ? "the person picked" : only ? "the person picked and everyone who wears the old look" : "everyone who wears the old look",
                 static_cast<unsigned long long>(e.model), own->size(), own == &g_npc.fresh ? "as a fresh copy of them wears them" : "from their record");
        }
    }
    g_npc_edits.erase(std::remove_if(g_npc_edits.begin(), g_npc_edits.end(), [&](const NpcEdit& x) { return x.model == e.model; }), g_npc_edits.end());
    s.dirty = false;
    if (clear) {
        ++g_npc_gen;
        s.saved = false;
        g_cc_note = "Saved: " + s.label + " is as the game made them again.";
        logf("person edit: %s saved as the game made them - no change kept", s.label.c_str());
        return true;
    }
    e.gen = ++g_npc_gen;
    g_npc_edits.push_back(e);
    s.saved = true;
    g_cc_note = "Saved: every " + s.label + " in the world gets this" + (e.look ? " - the look of " + s.look_label + " and the body." : " body.");
    logf("person edit: %s saved (model %016llx) - look %016llx, %zu body controls, size %.3f, skin tone %d %% and %zu wardrobe kinds for everyone of this model in"
         " the world", s.label.c_str(), static_cast<unsigned long long>(e.model), static_cast<unsigned long long>(e.look), e.ctl.size(), e.size, e.skin,
         e.wear.kinds.size());
    return true;
}
void pe_reset()
{
    PeSession& s = g_pe;
    if (!s.on)
        return;
    for (const auto& [id, v] : s.over)
        s.back.insert(id);
    s.over.clear();
    s.size = 0;
    s.skin = 0;
    if (s.look) {
        for (const auto& [id, v] : s.look_dofs)
            s.back.insert(id);
        s.look = 0, s.look_label.clear(), s.look_items.clear(), s.look_dofs.clear(), s.look_of.clear();
        s.look_apply = 1;  // their own pieces go back on the copy
    }
    s.changed();
    g_cc_note = s.label + " is back as the game made them here. Press Apply to all to keep it that way for everyone of them.";
}
// a slider of the person's (A_PE_SIZE, A_PE_CTL): only their copy and this record change
void pe_set_row(int act, int c, bool have_frac, float frac, int step, bool reset)
{
    PeSession& s = g_pe;
    if (!s.on || !s.base_ok)
        return;
    if (act == A_PE_SIZE) {
        const float lo = std::max(s.own, CC_MIN_SIZE), hi = CC_MAX_SIZE;  // only upward from their own
        const float cur = s.size > 0 ? s.size : s.own;
        float nv = reset ? 0.f : have_frac ? lo + frac * (hi - lo) : cur + step * 0.005f;
        nv = std::round(nv * 1000.f) / 1000.f;
        s.size = nv <= s.own + 0.0015f ? 0.f : std::clamp(nv, lo, hi);
    } else if (act == A_PE_SKIN) {
        const int nv = reset ? 0 : have_frac ? static_cast<int>(std::lround(-100.f + frac * 200.f)) : s.skin + step * 5;
        s.skin = std::clamp(nv, -100, 100);
    } else if (act == A_PE_CTL) {
        if (c < 0 || c >= static_cast<int>(g_cc_ctls.size()))
            return;
        const CcCtl& k = g_cc_ctls[c];
        if (!pe_offered(k.id) || cc_hidden(k))
            return;
        if (reset) {
            if (s.over.erase(k.id))
                s.back.insert(k.id);
        } else {
            if (k.rev)
                frac = 1.f - frac, step = -step;
            const float cur = pe_val(k.id);
            const float nv = have_frac ? std::round((CC_MIN_CTL + frac * (CC_MAX_CTL - CC_MIN_CTL)) * 100.f) / 100.f : std::round((cur + step * 0.05f) * 20.f) / 20.f;
            s.over[k.id] = std::clamp(nv, CC_MIN_CTL, CC_MAX_CTL);
        }
        s.fights.erase(k.id);
        s.let_go.erase(k.id);
    } else
        return;
    s.changed();
}
// "Their look": another person's look for this person of the world (row i of the people list; -1 their own).
// Both pass the adult check: the person in the editor got in through it, the look's person through their saved record.
void pe_look_pick(int i)
{
    PeSession& s = g_pe;
    if (!s.on)
        return;
    if (s.look_apply) {
        g_cc_note = "Still putting the last look on: try again in a moment.";
        return;
    }
    if (i < 0) {
        if (!s.look)
            return;
        for (const auto& [id, v] : s.look_dofs)
            s.back.insert(id);
        s.look = 0, s.look_label.clear(), s.look_items.clear(), s.look_dofs.clear(), s.look_of.clear();
        s.look_apply = 1;
        s.changed();
        g_cc_note = s.label + "'s own look again. Press Apply to all to keep it for everyone of them.";
        logf("person edit: %s - their own look again", s.label.c_str());
        return;
    }
    if (i >= static_cast<int>(g_people.size()))
        return;
    const uint64_t m = vise::game::model_hash64(g_people[i].first.c_str());
    if (!m || m == s.model || model_child(m) || not_offered(m) || m == CC_DOLL_JASON ||
        std::find(g_copy_models.begin(), g_copy_models.end(), m) != g_copy_models.end()) {
        g_cc_note = "That look cannot go on " + s.label + ".";
        return;
    }
    PersonRead r;
    std::string why;
    if (!person_load(m, r, &why) || !r.sure || r.items.size() < 3) {
        logf("person edit: the look of %s cannot go on %s - %s", g_people[i].second.c_str(), s.label.c_str(), why.empty() ? "never read, or not sure" : why.c_str());
        g_cc_note = g_people[i].second + "'s look is not known yet (adults only; everyone is read once with 'Read everyone' on Jason's 'Saved characters' page).";
        return;
    }
    for (const auto& [id, v] : s.look_dofs)
        s.back.insert(id);
    s.look = m, s.look_label = g_people[i].second, s.look_items = r.items, s.look_dofs = r.dofs, s.look_of.clear();
    for (const auto& [id, v] : s.look_dofs)
        s.look_of[id] = v;
    s.look_apply = 1;
    s.changed();
    g_cc_note = "The look of " + s.look_label + " goes on " + s.label + ". Press Apply to all: every " + s.label + " in the world gets it.";
    logf("person edit: %s gets the look of %s (model %016llx, %zu pieces, %zu body controls)", s.label.c_str(), s.look_label.c_str(), static_cast<unsigned long long>(m), r.items.size(),
         r.dofs.size());
}
// ---- Saved characters for a person of the world (12-10). A saved character (modmee_saved\character_<who>_<n>.txt,
// made on Lucia's or Jason's "Saved characters" page, or any other .txt of that kind put into the folder) goes onto the
// person in the editor: the look of the person it sits on, its body sliders, size, skin tone and wardrobe pieces. Save
// then gives it to everyone of that person in the world, like every person edit. The other way round, the person as
// they are in the editor is saved as a character for the story character of their sex. Adults only, as every person
// edit: a look goes on through pe_look_pick (the person's record is checked when read), the size only grows from the
// person's own, and wd_merge puts no child's piece on anyone.
struct PeSlot {
    std::filesystem::path file;
    std::string label, look;
    uint32_t who = 0;  // whose saved character (0: a file of another name)
    int n = 0, changes = 0;
};
std::vector<PeSlot> g_pe_slots;
double g_pe_slots_at = -1e9;
void pe_slots_scan()
{
    g_pe_slots.clear();
    g_pe_slots_at = g_now;
    std::error_code ec;
    std::filesystem::directory_iterator it(g_dir / L"modmee_saved", ec), end;
    for (; !ec && it != end && g_pe_slots.size() < 120; it.increment(ec)) {
        const std::filesystem::path path = it->path();
        if (!it->is_regular_file(ec) || path.extension() != L".txt")
            continue;
        PeSlot s;
        std::string custom;
        s.file = path;
        const std::wstring fn = path.filename().wstring();
        unsigned who = 0;
        int n = 0;
        if (swscanf(fn.c_str(), L"character_%8x_%d.txt", &who, &n) == 2)
            s.who = who, s.n = n;
        FILE* f = _wfopen(path.c_str(), L"rb");
        if (!f)
            continue;
        char line[2400];
        while (fgets(line, sizeof line, f)) {
            if (line[0] == '#' && custom.empty()) custom = ix::saved_name(ix::trim(line));
            if (!strncmp(line, "look ", 5))
                s.look = trim(line + 5);
            else if (line[0] != '#' && strncmp(line, "size 0.0000", 11) && strncmp(line, "headfrom ", 9) && trim(line).size() > 2)
                ++s.changes;
        }
        fclose(f);
        if (s.look == "*mandy")
            s.look = "cs_mandy";
        std::string on = s.look.empty() ? "own look" : s.look;
        for (const auto& pp : g_people)
            if (pp.first == s.look)
                on = pp.second;
        if (s.who == PERSCHAR_JASON || s.who == PERSCHAR_LUCIA)
            s.label = std::string(s.who == PERSCHAR_JASON ? "Jason's" : "Lucia's") + " character " + std::to_string(s.n) + "   -   " + on;
        else {
            std::string stem;
            for (wchar_t ch : path.stem().wstring())
                stem += ch >= 32 && ch < 127 ? static_cast<char>(ch) : '_';
            s.label = stem + "   -   " + on;
        }
        if (!custom.empty()) s.label = custom + " - " + s.label;
        g_pe_slots.push_back(std::move(s));
    }
    std::sort(g_pe_slots.begin(), g_pe_slots.end(), [](const PeSlot& a, const PeSlot& b) { return a.label < b.label; });
}
void pe_look_pick(int i);
extern uint32_t g_wd_gen;  // wear_ui.inc
void pe_put_saved(int idx)
{
    PeSession& s = g_pe;
    if (!s.on || idx < 0 || idx >= static_cast<int>(g_pe_slots.size()))
        return;
    if (!s.base_ok) {
        g_cc_note = "Still reading " + s.label + "'s body: try again in a moment.";
        return;
    }
    if (s.look_apply) {
        g_cc_note = "Still putting the last look on: try again in a moment.";
        return;
    }
    const PeSlot ps = g_pe_slots[idx];
    FILE* f = _wfopen(ps.file.c_str(), L"rb");
    if (!f) {
        g_cc_note = "That saved character is gone.";
        g_pe_slots_at = -1e9;
        return;
    }
    std::string look;
    float size = 0;
    int skin = 0;
    std::vector<std::pair<uint32_t, float>> ctl;
    WearSet own, alt;  // the set for the character's own body, and the one for the other sex's
    char line[2400];
    while (fgets(line, sizeof line, f)) {
        unsigned id = 0;
        float v = 0;
        int sv = 0;
        if (wd_read_line(line, own)) {
        } else if (line[0] == 'x' && wd_read_line(line + 1, alt)) {
        } else if (!strncmp(line, "look ", 5))
            look = trim(line + 5);
        else if (sscanf(line, "size %f", &v) == 1)
            size = std::isfinite(v) ? v : 0.f;
        else if (sscanf(line, "skin %d", &sv) == 1)
            skin = std::clamp(sv, -100, 100);
        else if (sscanf(line, "c %x %f", &id, &v) == 2 && std::isfinite(v) && ctl.size() < 2000)
            ctl.emplace_back(id, std::clamp(v, CC_MIN_CTL, CC_MAX_CTL));
    }
    fclose(f);
    if (look == "*mandy")
        look = "cs_mandy";
    int li = -1;
    for (size_t k = 0; k < g_people.size(); ++k)
        if (!look.empty() && g_people[k].first == look)
            li = static_cast<int>(k);
    // the body the character is made for: that of the person it sits on, else Lucia's (a woman's) or Jason's (a man's)
    const int own_sex = ps.who == PERSCHAR_JASON ? 2 : ps.who == PERSCHAR_LUCIA ? 1 : 0;
    const int look_sex = li >= 0 ? cc_sex(g_people[li].first, cc_tag(g_people[li].first)) : 0;
    const int body_sex = look_sex ? look_sex : own_sex;
    if (s.sex && body_sex && s.sex != body_sex) {
        g_cc_note = std::string("That character has a ") + (body_sex == 1 ? "woman's" : "man's") + " body: it does not go on " + s.label + ".";
        return;
    }
    // its look: the person it sits on (their own look when that is this very person, or when it sits on Lucia or Jason
    // themselves - a story character's own look goes on nobody)
    const uint64_t lm = li >= 0 ? vise::game::model_hash64(look.c_str()) : 0;
    if (lm && lm != s.model) {
        if (lm != s.look) {
            pe_look_pick(li);
            if (s.look != lm)
                return;  // refused: pe_look_pick said why
        }
    } else if (s.look)
        pe_look_pick(-1);
    // its body sliders: only the controls this person has
    for (const auto& [id, v] : s.over)
        s.back.insert(id);
    s.over.clear();
    int put = 0;
    for (const auto& [id, v] : ctl)
        if (pe_offered(id)) {
            s.over[id] = v;
            s.back.erase(id);
            ++put;
        }
    s.fights.clear();
    s.let_go.clear();
    // its size: only upward from the person's own (never below CC_MIN_SIZE); its skin tone
    s.size = size > s.own + 0.0015f ? std::clamp(size, std::max(s.own, CC_MIN_SIZE), CC_MAX_SIZE) : 0.f;
    s.skin = skin;
    // its wardrobe pieces: the set made for a body of this person's sex
    WearSet w = (own_sex && s.sex && own_sex != s.sex) ? alt : own;
    w.was.clear(), w.base.clear();  // (what Lucia or Jason wore before a pick: not this person's)
    s.wear = std::move(w);
    ++g_wd_gen;
    s.changed();
    char b[200];
    snprintf(b, sizeof b, ": %d sliders, %zu wardrobe kinds%s. Press Apply to all - every ", put, s.wear.kinds.size(), lm && lm != s.model ? ", the look" : "");
    g_cc_note = ps.label.substr(0, ps.label.find("   -")) + " is on " + s.label + b + s.label + " in the world gets it.";
    logf("person edit: %s gets the saved character %ls - look '%s', %d of %zu sliders, size %.3f, skin %d, %zu wardrobe kinds", s.label.c_str(), ps.file.filename().c_str(), look.c_str(), put,
         ctl.size(), s.size, s.skin, s.wear.kinds.size());
}
// The person as they are in the editor, saved as a character for the story character of their sex.
void pe_slot_new()
{
    PeSession& s = g_pe;
    if (!s.on || !s.base_ok)
        return;
    const uint32_t who = s.sex == 2 ? PERSCHAR_JASON : PERSCHAR_LUCIA;
    const uint64_t lm = s.look ? s.look : s.model;  // the person the character sits on: whose look they wear, or they themselves
    std::string key;
    const auto& hashes = cc_people_hashes();
    for (size_t i = 0; i < g_people.size() && i < hashes.size(); ++i)
        if (hashes[i] == lm)
            key = g_people[i].first;
    if (key.empty() || model_child(lm)) {
        g_cc_note = s.label + " is not on the list of people a look can come from: no character can be made of them.";
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(g_dir / L"modmee_saved", ec);
    std::filesystem::path file;
    int n = 1;
    for (; n <= 40; ++n) {
        wchar_t fn[64];
        swprintf(fn, 64, L"character_%08x_%d.txt", who, n);
        file = g_dir / L"modmee_saved" / fn;
        if (!std::filesystem::exists(file, ec))
            break;
    }
    if (n > 40) {
        g_cc_note = std::string(who == PERSCHAR_JASON ? "Jason" : "Lucia") + " has all 40 saved characters taken: remove one first.";
        return;
    }
    FILE* f = _wfopen(file.c_str(), L"wb");
    if (!f)
        return;
    fprintf(f, "# Modmee character creator: saved from %s, a person of the world.\n", s.label.c_str());
    fprintf(f, "look %s\n", key.c_str());
    fprintf(f, "size %.4f\n", s.size);
    if (s.skin)
        fprintf(f, "skin %d\n", s.skin);
    for (const auto& [id, v] : s.over)
        fprintf(f, "c %08x %.4f\n", id, v);
    wd_write(f, s.wear);
    fclose(f);
    g_pe_slots_at = -1e9;
    g_cc_slots_at = -1e9;
    const std::string whose = who == PERSCHAR_JASON ? "Jason" : "Lucia";
    g_cc_note = s.label + " is saved as " + whose + "'s character " + std::to_string(n) + ": put it on " + whose + " on their 'Saved characters' page.";
    logf("person edit: %s saved as character %d of %08x (look %s, %zu sliders, %zu wardrobe kinds)", s.label.c_str(), n, who, key.c_str(), s.over.size(), s.wear.kinds.size());
}
uintptr_t cc_doll_ptr();
vise::NativeHandle cc_doll_handle();
vise::NativeHandle cc_doll_any();
bool cc_doll_unseen();                          // the editor's copy is still kept unseen (not dressed yet)
bool bs_editor_wait();                          // bodyswap.inc
bool bs_enabled();                              // bodyswap.inc: the other body for a look of the other sex is switched on
bool bs_is_body(const vise::NativeHandle& h);  // bodyswap.inc: the other body of the played one (never a person of the world)
bool cc_doll_is(const vise::NativeHandle& h)  // the editor's copy, also in the moment before it is set up
{
    if (bs_is_body(h))
        return true;
    const vise::NativeHandle d = cc_doll_any();
    return d.valid() && h.lo == d.lo && h.hi == d.hi;
}
extern uintptr_t g_doll_leaving;
uintptr_t g_tw_ptr = 0;       // twin.inc (SMOOTH-c): the editor's twin copy - the editor's own, never a person of the world
vise::NativeHandle g_tw_h{};
// ---- The main character you are NOT playing, standing in the world: they get what the editor made of them (body
// controls and size, as they stand on the editor's copy). Kept in modmee_world_<who>.txt.
struct WorldSelf {
    uint32_t who = 0;
    float size = 0;
    std::vector<std::pair<uint32_t, float>> ctl;
    std::vector<Item> items;  // the pieces the editor's copy wore
    int gen = 0;
    bool loaded = false;
} g_wself[2];
// A whole-look selection is independent of any F5 mirror. Only a verified
// source of the correct character supplies identity. Clothing stays native.
struct CompanionChoice {
    uint32_t who = 0, file = 0, load = 0;
    uint64_t model = 0;
    std::vector<Item> source;
    bool valid(const std::vector<Item>& items) const {
        if (!model || items.empty() || source.empty()) return false;
        for (const auto& i : items) if (!i.h || in(zt::CHILD_ITEMS,i.h)) return false;
        return story_body::selected(story_body::inspect(items),items,source,look_selected_meshes(who),who);
    }
};
CompanionChoice read_companion(uint32_t who)
{
    CompanionChoice pick;
    pick.who=who; pick.load=g_load_over_gen; pick.file=g_ol_file_generation;
    if (who == PERSCHAR_LUCIA) {
        if (!g_cfg.enabled || g_stage!=Stage::Ready || g_src_active!=g_cfg.src_model) return pick;
        pick.model=g_src_active;
        pick.source=g_src_items;
    } else if (who == PERSCHAR_JASON) {
        FILE* f=_wfopen(ol_file(who).c_str(),L"rb");
        if (!f) return pick;
        char line[512];
        while (fgets(line,sizeof line,f)) {
            unsigned h=0,v=0;
            unsigned long long m=0;
            if (sscanf(line,"model %llx",&m)==1) pick.model=m;
            if (sscanf(line,"item %x %x",&h,&v)==2 && pick.source.size()<400) pick.source.push_back({h,v});
        }
        fclose(f);
        complete_look_legs(pick.model,pick.source);
    }
    bool adult=model_adult(pick.model);
    for (const auto& i:pick.source) {
        if (in(zt::CHILD_ITEMS,i.h)) { pick.model=0; break; }
        adult=adult || in(zt::HEADS,i.h);
    }
    if (!adult || model_child(pick.model) || !pick.model) pick.source.clear(),pick.model=0;
    return pick;
}
bool wself_selected(uint32_t who, const std::vector<Item>& items)
{
    if (who!=PERSCHAR_LUCIA && who!=PERSCHAR_JASON) return false;
    if (who==PERSCHAR_JASON && g_ol.who==who && ol_on()) return story_ok(who,items);
    return read_companion(who).valid(items);
}
bool companion_tick(uint32_t who, uintptr_t p, vise::NativeHandle h, bool cut, uint64_t actor);
WorldSelf& wself_of(uint32_t who)
{
    WorldSelf& w = g_wself[who == PERSCHAR_JASON ? 1 : 0];
    w.who = who;
    if (!w.loaded) {
        w.loaded = true;
        wchar_t fn[48];
        swprintf(fn, 48, L"modmee_world_%08x.txt", who);
        if (FILE* f = _wfopen((g_dir / fn).c_str(), L"rb")) {
            char k[16];
            while (fscanf(f, "%15s", k) == 1) {
                unsigned id = 0;
                float v = 0;
                if (!strcmp(k, "size") && fscanf(f, "%f", &v) == 1)
                    w.size = v > 0.7f && v < 1.4f ? v : 0;
                else if (!strcmp(k, "ctl") && fscanf(f, "%x %f", &id, &v) == 2 && std::isfinite(v) && w.ctl.size() < 2000)
                    w.ctl.emplace_back(id, v);
                else if (!strcmp(k, "item")) {
                    unsigned a = 0, b = 0;
                    if (fscanf(f, "%x %x", &a, &b) == 2 && w.items.size() < 200)
                        w.items.push_back(Item{a, b});
                }
            }
            fclose(f);
            if (story_body::inspect(w.items).mixed(who) && !wself_selected(who,w.items)) w.items.clear();
        }
    }
    return w;
}
void wself_save(const WorldSelf& w)
{
    wchar_t fn[48];
    swprintf(fn, 48, L"modmee_world_%08x.txt", w.who);
    if (FILE* f = _wfopen((g_dir / fn).c_str(), L"wb")) {
        fprintf(f, "size %.4f\n", w.size);
        for (const auto& [id, v] : w.ctl)
            fprintf(f, "ctl %08x %.6f\n", id, v);
        for (const auto& i : w.items)
            fprintf(f, "item %08x %08x\n", i.h, i.v);
        fclose(f);
    }
}
// The editor's copy may be read as the character's own body: it is not the body of a look's own person, its look is in
// place and the shape passes over it have been calm (plugin.cpp Subj and do_shape), the last of them a moment ago. With
// the shape off there is nothing to wait for. Before that the copy has its model's own body, or the game's values in
// the controls its look has just brought. (After 15 s without that nothing is held on this character's body - a look
// whose body was never read, a file that is gone - and the copy counts as it stands; wself_snapshot still checks the
// values it reads against the held ones.)
bool subj_body_ready()
{
    return g_subj.on && !g_subj.cross && (!g_cfg.shape || !g_shape_ok || (g_subj.shaped && g_now - g_subj.pass_at < 0.25) || g_now - g_subj.since >= 15.0);
}
// ... and its pieces as what the character wears: the body of a look's own person once it is shown (it is kept unseen
// until dressed), any other copy once it has the character's body - the look goes onto it in the same step, before that.
bool subj_pieces_ready()
{
    return g_subj.on && !cc_doll_unseen() && (g_subj.cross || subj_body_ready());
}
// own_body false: the copy is the body of the look's own person (g_subj.cross), or it does not have the character's
// body yet (subj_body_ready) - its body controls and its size are not the character's: only the pieces are taken, what
// was kept of their body before stays. dh not valid: no pieces either (a copy still unseen is not dressed).
void wself_snapshot(uint32_t who, uintptr_t doll, vise::NativeHandle dh, bool to_file, bool own_body = true)
{
    if ((who != PERSCHAR_LUCIA && who != PERSCHAR_JASON) || !doll)
        return;
    if (g_subj.on && doll == g_subj.ptr && g_shape_base == &g_subj.preview_defaults)
        own_body = false;
    std::vector<std::pair<uint32_t, float>> body;
    if (own_body) {
        body = read_body(doll);
        if (body.size() < 20)
            return;
        // The body as it is read must be the one that is held on it: a control the game has put back to its own value
        // since the last shape pass (a change of clothes does that) is not the character's - nothing of this body is
        // taken then; the next reading, or the record kept before, stands.
        if (g_subj.on && doll == g_subj.ptr)
            for (const auto& [id, v] : g_subj.held) {
                if (std::find(g_subj.let.begin(), g_subj.let.end(), id) != g_subj.let.end())
                    continue;
                const auto it = std::find_if(body.begin(), body.end(), [&](const auto& p) { return p.first == id; });
                if (it != body.end() && std::fabs(it->second - v) > 2e-3f) {
                    static double said = -1e9;
                    if (g_now - said > 5.0) {
                        said = g_now;
                        logf("world copy: the copy's body control %08x reads %.3f where %.3f is held - its body is not taken now", id, it->second, v);
                    }
                    own_body = false;
                    break;
                }
            }
    }
    if (!own_body && !dh.valid())
        return;
    WorldSelf& w = wself_of(who);
    if (own_body) {
        w.ctl.clear();
        for (const auto& [id, v] : body)
            if (std::isfinite(v))
                w.ctl.emplace_back(id, v);
        float pm[16], held = 0;
        // nopoll N1b: the size held on the editor's copy (frame_set), not its live slot - the game's own size shows there
        // for part of a tick when it copies it back, and went into the world copy's record (taller/shorter for a moment)
        if (held_size(doll, held, 1.5) && std::isfinite(held) && std::fabs(held) < 0.3f)
            w.size = 1.f + held;
        else
            w.size = safe_read(doll + 0x40, pm, sizeof pm) && std::isfinite(pm[7]) && std::fabs(pm[7]) < 0.3f ? 1.f + pm[7] : 0;
    }
    if (dh.valid()) {
        auto it = capture(dh);
        if (it.size() >= 10 && (!story_body::inspect(it).mixed(who) || story_ok(who,it)) && !(it.size() == w.items.size() && converged(it, w.items))) {
            w.items = std::move(it);
            ++w.gen;
        }
    }
    if (!to_file)
        return;
    wself_save(w);
    logf("world copy: %zu pieces kept with it", w.items.size());
    if (own_body)
        logf("world copy: %s as the editor left them - %zu body controls and size %.3f kept for the one standing in the world", who == PERSCHAR_JASON ? "Jason" : "Lucia", w.ctl.size(), w.size);
    else
        logf("world copy: %s - only the pieces are from this copy; the %zu body controls and size %.3f kept before stay (its body is not read as theirs)", who == PERSCHAR_JASON ? "Jason" : "Lucia",
             w.ctl.size(), w.size);
}
bool shower_active(uint32_t who);
bool story_saving();
bool gt_ped_live(uintptr_t ped);
uint32_t gt_who_of(uintptr_t ped);
int cc_q(uint64_t hash, vise::NativeHandle h);
int story_alpha(vise::NativeHandle h);
const float* fs_vals_of(uint32_t who, float* size = nullptr);

// Clothing and body controls can belong to the game while height remains
// an explicit editor choice. Never infer a choice from a captured matrix.
struct WorldHeight {
    float target = 0;
    bool wrote = false;
    static float desired(float own, float size, float model, bool enabled) {
        if (!enabled || !std::isfinite(own) || own < 0.9f || own > CC_MAX_SIZE) return 0;
        const float pick = size > 0 ? size : model;
        if (!height_override(pick,own,pick > own)) return 0;
        return std::clamp(pick,own,CC_MAX_SIZE);
    }
    // Only undo our own last write. Never restore over a changed matrix.
    float update(float own, float want, float live) {
        const bool undo = wrote && !want && std::fabs(live-target) <= 0.002f;
        if (want != target) wrote = false;
        target = want;
        if (undo) return own;
        return want && std::fabs(live-want)>0.002f ? want : 0.f;
    }
};
void wself_height(WorldHeight& state, uint32_t who, uintptr_t p, vise::NativeHandle h, float own)
{
    if (!p || p==real_player_ptr() || !h.valid() || g_load_screen || g_bs_on || g_pe.on ||
        (g_subj.on && g_subj.cross) || !gt_ped_live(p) || gt_who_of(p)!=who || story_saving()) return;
    float size=0;
    fs_vals_of(who,&size);
    const float model=who==PERSCHAR_LUCIA && g_cfg.enabled && g_stage==Stage::Ready &&
        g_src_active && g_src_active==g_cfg.src_model ? g_src_frame : 0.f;
    const float want=WorldHeight::desired(own,size,model,g_cfg.frame);
    if (!want && !state.target) return;
    float m[16];
    if (!safe_read(p+0x40,m,sizeof m) || !std::isfinite(m[7]) || !std::isfinite(m[11]) ||
        std::fabs(m[7])>0.3f || std::fabs(m[7]-m[11])>1e-5f) return;
    const bool changed=want!=state.target;
    const float apply=state.update(own,want,1.f+m[7]);
    if (apply && frame_set(p,apply-1.f) && want) state.wrote=true;
    if (want) held_note(p,want-1.f);
    if (want && g_cfg.stand) {
        hl_want(p,own,h);
        if (changed) g_hl_next_other=0;
    } else hl_drop(p);
    if (changed) logf("world height: %08x %p own %.3f choice %.3f target %.3f standing=%d",
        who,reinterpret_cast<void*>(p),own,size,want,g_cfg.stand);
}
bool gt_preview_piece(const Item& i);
extern bool g_gt_on, g_gt_test, g_game_cut, g_story_editor_hide;
extern int g_gt_pend;
const char* gt_why_not(uint32_t who, bool activity);
const char* bs_unsafe(vise::NativeHandle me, bool start);
bool bs_same(vise::NativeHandle a, vise::NativeHandle b);
bool wself_standin(uintptr_t p, vise::NativeHandle h);
// The editor mirror can only complete a native story body in free roam.
// Re-check the live pool and handle even after the outfit request has loaded.
bool wself_safe(uintptr_t player, uintptr_t p, vise::NativeHandle h)
{
    if (!player || player!=real_player_ptr() || player==p || g_who_played!=PERSCHAR_JASON ||
        g_cc_who!=PERSCHAR_JASON || !g_gt_on || g_gt_test || g_game_cut || g_hl_transition ||
        g_bs_on || g_pe.on || g_story_manual || g_story_editor_hide || g_gt_pend>=0 ||
        *gt_why_not(PERSCHAR_JASON,false) || *gt_why_not(PERSCHAR_LUCIA,false) || wd_at_work() ||
        !who_fresh() || gt_who_of(player)!=PERSCHAR_JASON || !gt_ped_live(p) ||
        gt_who_of(p)!=PERSCHAR_LUCIA || sk_model_of(p)!=0x6B13B6B43F959856ull ||
        pg_listed(p) || wself_standin(p,h) || bs_is_body(h) ||
        !bs_same(entity_guid(p),h) || !exists(h)) return false;
    const auto me=real_player_ped();
    vise::NativeCall movie{};
    return me.valid() && !bs_same(me,h) && !*bs_unsafe(me,false) &&
        call(0x5729033625EDA6F2ULL,movie) && !movie.return_bool() &&
        cc_q(0x18AFB44582A4E077ULL,me)==0 && cc_q(0x18AFB44582A4E077ULL,h)==0 &&
        cc_q(0x805BFB3500369134ULL,h)==1 && story_alpha(h)==255;
}
std::vector<Item> story_appearance(vise::NativeHandle me);
// #40: only the exact native Lucia remnant, plus known wardrobe layers.
// A missing catalog entry alone is ambiguous (private meshes, streaming).
// Keep the entire equipped row in order. Without legs, require independent
// evidence for every remaining native piece before adding the four gaps.
struct WorldGap {
    uint64_t event = 0, model = 0;
    uintptr_t player = 0;
    double since = 0, last = 0;
    bool meshes = false;
    std::vector<Item> source, appearance, want;

    bool prepare(const std::vector<Item>& row, vise::NativeHandle h, bool fullStrip)
    {
        using namespace story_body;
        const size_t missing = fullStrip ? 4 : 3;
        if (row.size()+missing > 255 || row.size()+missing < std::size(lucia)) return false;
        const auto body=inspect(row);
        if (body.mixed(PERSCHAR_LUCIA) || body.h.h || body.u.h || body.f.h ||
            (!fullStrip && body.l!=Item{0x07d27af3,base})) return false;
        auto result=row;
        for (const auto& part:lucia) {
            const Item i{part.h,part.variant};
            if (essential(part.place) && (fullStrip || part.place!=lower)) {
                if (contains(row,i.h)) return false;
                result.push_back(i);
            } else if (std::count(row.begin(),row.end(),i)!=1) return false;
        }
        for (const auto& i:row) {
            if (!i.h || in(zt::CHILD_ITEMS,i.h)) return false;
            const auto part=std::find_if(std::begin(lucia),std::end(lucia),[&](const Part& x){return x.h==i.h;});
            if (part!=std::end(lucia) ? part->variant!=i.v : !gt_preview_piece(i)) return false;
        }
        if (!own(PERSCHAR_LUCIA,inspect(result)) || !gt_same_clothes(row,result)) return false;
        // An independent appearance can supply a head absent from equipped.
        auto app=story_appearance(h);
        if (app.size()>row.size()) return false;
        if (fullStrip) {
            for (const auto& part:lucia)
                if (!essential(part.place) && std::count(app.begin(),app.end(),Item{part.h,part.variant})!=1)
                    return false;
        } else if (!contains(app,body.l.h) || !contains(app,0x9a20772d) || !contains(app,0x343c3d48) ||
            !contains(app,0x9d40f390)) return false;
        // Clothing can be absent from appearance. Each reported copy needs
        // a matching equipped copy with the same variant.
        for (const auto& i:app)
            if (std::count(app.begin(),app.end(),i)>std::count(row.begin(),row.end(),i)) return false;
        appearance=std::move(app);
        want=std::move(result);
        since=g_now;
        return true;
    }
};
// #40 diagnostic only. Both sides already hold the dress gate lock. Copy
// just the item keys from a successful companion read. Classify on the tick.
// A busy gate, failed read or overwritten slot leaves the request unknown.
struct WorldIncoming {
    struct Row {
        uint64_t event = 0;
        uint32_t who = 0, load = 0, count = 0;
        uint32_t keys[255]{};
    } rows[32]{};

    void record(uint64_t event, uint32_t who, uint32_t load, const Item* items, uint32_t n) noexcept {
        auto& row = rows[event % std::size(rows)];
        if (!event || !n || n > std::size(row.keys)) return;
        row.event = event;
        row.who = who;
        row.load = load;
        row.count = n;
        for (uint32_t i = 0; i < n; ++i) row.keys[i] = items[i].h;
    }

    // Face, head, upper, lower. Unknown slots cannot prove absence.
    const char* parts(uint64_t event, uint32_t who, uint32_t load, char (&out)[5]) const {
        const auto& row = rows[event % std::size(rows)];
        if (!event || row.event != event || row.who != who || row.load != load) return "unknown";
        std::fill_n(out,5,'\0');
        bool unknown = false;
        for (uint32_t i = 0; i < row.count; ++i) {
            switch (story_body::place(row.keys[i])) {
            case story_body::face:  out[0] = '1'; break;
            case story_body::head:  out[1] = '1'; break;
            case story_body::upper: out[2] = '1'; break;
            case story_body::lower: out[3] = '1'; break;
            case 0: unknown = true; break;
            }
        }
        for (int i = 0; i < 4; ++i) if (!out[i]) out[i] = unknown ? '?' : '0';
        return out;
    }
} g_world_incoming;
void wself_tick()
{
    static double next = 0, live = 0;
    if (g_now < next)
        return;
    next = g_now + 0.25;
    const uint32_t real = g_subj.on ? g_subj.real_who : g_who_played;
    if (!g_subj.on && (!who_fresh() || shower_active(real))) return;
    if (real != PERSCHAR_LUCIA && real != PERSCHAR_JASON)
        return;
    const uint32_t other = real == PERSCHAR_LUCIA ? PERSCHAR_JASON : PERSCHAR_LUCIA;
    const uintptr_t doll = cc_doll_ptr(), mine = real_player_ptr();
    const auto me = real_player_ped();
    if (!me.valid() || !mine)
        return;
    if (g_subj.on && g_subj.who == other && doll && g_now >= live) {  // while they are being edited: the world one follows
        live = g_now + 0.5;
        // (not from a copy that has not got their body yet, nor the pieces of one that is not dressed yet)
        wself_snapshot(other, doll, subj_pieces_ready() ? cc_doll_handle() : vise::NativeHandle{}, false, subj_body_ready());
    }
    WorldSelf& w = wself_of(other);
    struct Seen {
        uint64_t lo = 0, hi = 0;
        uint32_t owner = 0;
        float own = 0;
        bool said = false;
        CtlHold hold;  // nopoll N2c (was: up to 40 rewrites per control, also of the controls the game animates)
        uint32_t pending = 0xFFFFFFFF;
        std::pair<uint64_t, uint64_t> id{};
        double at = 0;
        WorldDress dress;
        WorldHeight height;
        WorldGap gap;
        bool repair = false;
        std::vector<Item> baseline;
        uint32_t load = 0;
        int last_cut = -1;
        uint64_t last_event = 0;
        uint64_t actor = 0;
        double sample_at = 0;
    };
    static std::unordered_map<uintptr_t, Seen> seen;
    if (seen.size() > 64) {
        for (auto& [sp, s] : seen)
            if (coll_valid(s.pending))
                coll_release(s.pending);
        seen.clear();
    }
    g_wself_peds.clear();
    // Use each protagonist's original scale even if a switch leaves the
    // previous player's scale in the live matrix for a frame.
    float stand = 0;
    if (other == PERSCHAR_LUCIA)
        stand = 0.942f;
    else {
        static float js = 0;
        static uint32_t read_gen = 0;
        static uint32_t read_revision = 0;
        static bool read_once = false;
        if (!read_once || read_gen != g_load_over_gen || (!js && read_revision != g_character_revision[1])) {
            read_revision = g_character_revision[1];
            read_once = true;
            read_gen = g_load_over_gen;
            js = 0;
            wchar_t fn[48];
            swprintf(fn, 48, L"modmee_size_%08x.txt", other);
            if (FILE* f = _wfopen((g_dir / fn).c_str(), L"rb")) {
                float v = 0;
                if (fscanf(f, "%f", &v) == 1 && v > 0.9f && v < 1.3f)
                    js = v;
                fclose(f);
            }
        }
        stand = js;
    }
    std::vector<uint64_t> models = {other == PERSCHAR_LUCIA ? 0x6B13B6B43F959856ull : CC_DOLL_JASON};
    if (other==PERSCHAR_LUCIA && g_lucia_model && g_lucia_model!=models.front())
        models.push_back(g_lucia_model);
    const vise::NativeHandle dany = cc_doll_any();
    vise::NativeCall movie{};
    const bool cut = call(0x5729033625EDA6F2ULL,movie) && movie.return_bool();
    const bool editing = g_subj.on && g_subj.who == other && doll && subj_pieces_ready();
    const bool stock = story_body::own(other,story_body::inspect(w.items));
    for (uint64_t m : models)
        for (const auto actors=peds_of_model(m,me); const auto& [p,h]:actors) {
            if (!p || p == doll || p == mine || p == g_doll_leaving || p == g_tw_ptr || (g_subj.on && p == g_subj.ptr) || (dany.valid() && h.lo == dany.lo && h.hi == dany.hi))
                continue;
            Seen& sn = seen[p];
            if (sn.lo != h.lo || sn.hi != h.hi || sn.owner != other || sn.load != g_load_over_gen) {
                if (coll_valid(sn.pending)) coll_release(sn.pending);
                hl_drop(p);
                sn = Seen{};
                sn.lo = h.lo;
                sn.hi = h.hi;
                sn.owner = other;
                sn.load = g_load_over_gen;
                static uint64_t next_actor = 0;
                sn.actor = ++next_actor;
                float pm[16];
                if (safe_read(p + 0x40, pm, sizeof pm) && std::isfinite(pm[7]) && std::fabs(pm[7]) < 0.3f)
                    sn.own = 1.f + pm[7];
            }
            if (auto it = g_editor_peds.find(p); it != g_editor_peds.end() && (it->second <= 0 || g_now < it->second)) continue;
            wself_height(sn.height,other,p,h,stand);
            // #40: follow each handle independently, including the alternate story model.
            // An equipped list and visibility flags are not proof that the meshes rendered.
            const auto observed = g_other_dresses.last(p);
            const bool edge = sn.last_cut != int(cut) || observed != sn.last_event;
            if (edge || (sn.sample_at && g_now >= sn.sample_at)) {
                const auto row = capture(h);
                const auto body = story_body::inspect(row);
                // A serial seen on first sight may belong to a previous handle.
                char parts[5];
                const char* incoming = sn.last_cut < 0 || observed == sn.last_event ? "unknown" :
                    g_world_incoming.parts(observed,other,sn.load,parts);
                logf("world copy check: %08x model %016llx actor=%llu role=unplayed-%s load=%u event=%llu cut=%d "
                     "new=%d incoming_FHUL=%s %s "
                     "visible=%d alpha=%d equipped=%zu face=%08x head=%08x upper=%08x lower=%08x stripped=%d",
                     other, (unsigned long long)m, (unsigned long long)sn.actor, m==models.front() ? "primary" : "alternate",
                     sn.load, (unsigned long long)observed, int(cut), int(sn.last_cut < 0), incoming, edge ? "edge" : "readback",
                     cc_q(0x805BFB3500369134ULL,h), story_alpha(h), row.size(), body.f.h, body.h.h,
                     body.u.h, body.l.h, int(story_body::stripped(other,row)));
                sn.last_cut = int(cut);
                sn.last_event = observed;
                sn.sample_at = edge ? g_now + 1.5 : 0;
            }
            if (m!=models.front()) continue;  // player_lucia already has a separate dressing path
            g_wself_peds.insert(p);
            if (companion_tick(other,p,h,cut,sn.actor) || w.ctl.empty()) {
                sn.gap={};
                if (coll_valid(sn.pending)) coll_release(sn.pending);
                sn.pending = 0xffffffff;
                sn.baseline.clear();
                continue;
            }
            const bool wasNative = sn.dress.native;
            const auto event = g_other_dresses.last(p);
            const bool incoming = event && event != sn.dress.serial;
            const bool tracked = sn.dress.revision==w.gen;
            auto& gap=sn.gap;
            if (sn.dress.update(w.gen,editing,event,cut) ||
                (gap.event && (event!=gap.event || gap.player!=mine || actors.size()!=1 ||
                    g_now-gap.last>0.75 || (cut && !gap.want.empty())))) {
                gap={};
                if (coll_valid(sn.pending)) coll_release(sn.pending);
                sn.pending = 0xffffffff;
                sn.baseline.clear();
            }
            // A stale serial on a newly spawned handle is not a witnessed dress.
            if (cut && incoming && tracked && other==PERSCHAR_LUCIA && actors.size()==1 &&
                !editing && !sn.dress.repaired) {
                gap.event=event;
                gap.player=mine;
                gap.model=g_cfg.enabled ? g_src_active : 0;
                gap.meshes=g_cfg.body_meshes;
                if (g_cfg.enabled) gap.source=g_src_items;
            }
            if (gap.event) gap.last=g_now;
            if (!wasNative && sn.dress.native)
                logf("world copy: %s keeps the game outfit and body controls actor=%llu role=mirror load=%u event=%llu cut=%d",
                     other == PERSCHAR_JASON ? "Jason" : "Lucia", (unsigned long long)sn.actor, sn.load,
                     (unsigned long long)event, int(cut));
            if (cut || incoming) continue;
            const auto current=[&] {
                return gap.event && sn.dress.native && !editing && sn.load==g_load_over_gen &&
                    gap.model==(g_cfg.enabled ? g_src_active : 0) && gap.meshes==g_cfg.body_meshes &&
                    (!g_cfg.enabled || gap.source==g_src_items) &&
                    (stock ? !g_cfg.enabled : wself_selected(other,w.items)) &&
                    wself_safe(gap.player,p,h) && gap.event==g_other_dresses.last(p);
            };
            if (coll_valid(sn.pending)) {
                // A transient recovery or outfit change invalidates the request
                // even if both reads match again when streaming finishes.
                if (gap.event && (!current() || g_now-sn.at>15 || (!sn.id.first && !sn.id.second) ||
                    capture(h)!=sn.baseline || story_appearance(h)!=gap.appearance)) {
                    logf("world copy: Lucia post-cut request expired or no longer safe");
                    coll_release(sn.pending);
                    sn.pending=0xffffffff;
                    gap={};
                } else if (request_loaded(sn.id)) {
                    const auto now = capture(h);
                    // The loader can drop pieces after accepting them. Check variants,
                    // multiplicity and the effective body (last item wins each slot).
                    const auto built = coll_items(sn.pending);
                    const auto& wanted=gap.event ? gap.want : w.items;
                    const bool exact = !built.empty() && std::is_permutation(built.begin(),built.end(),wanted.begin(),wanted.end());
                    const bool valid = exact && ((stock || gap.event) ? story_body::own(other,story_body::inspect(built)) : wself_selected(other,built)) &&
                        (!gap.event || (built==wanted && story_appearance(h)==gap.appearance && current()));
                    // A missed callback must not let an old request overwrite a later outfit.
                    if (!valid || (sn.repair && !gt_same_clothes(now,built))) {
                        logf("world copy: %08x skipped request, loaded=%zu wanted=%zu exact=%d valid=%d repair=%d",
                             other,built.size(),wanted.size(),int(exact),int(valid),int(sn.repair));
                    } else if (now == sn.baseline && (!sn.dress.native || sn.repair) && who_fresh() &&
                        real_player_ptr()!=p && event == g_other_dresses.last(p)) {
                        const bool ok = apply_request(h, sn.id);
                        logf("world copy: %08x actor=%llu load=%u event=%llu loaded=%zu apply returned=%d after %.1f s",
                             other,(unsigned long long)sn.actor,sn.load,(unsigned long long)event,built.size(),int(ok),g_now-sn.at);
                        if (ok) sn.sample_at = g_now + 1.5;
                    }
                    coll_release(sn.pending);
                    sn.pending = 0xFFFFFFFF;
                    gap={};
                } else if (g_now - sn.at > 15) {
                    logf("world copy: %08x request timed out",other);
                    coll_release(sn.pending);
                    sn.pending = 0xFFFFFFFF;
                }
            } else if (!w.items.empty() && sn.dress.inspect) {
                const auto worn = capture(h);
                const bool damaged = story_body::stripped(other,worn);
                if (gap.event) {
                    if (gap.want.empty()) {
                        // Keep the existing full-strip path only when the saved
                        // look preserves the clothes. Otherwise complete in place.
                        if (!damaged || !gt_same_clothes(worn,w.items)) {
                            if (current() && gap.prepare(worn,h,damaged)) {
                                sn.baseline=worn;
                            } else {
                                gap={};
                                sn.dress.inspect=false;
                            }
                            continue;
                        }
                        gap={};
                    } else if (!current() || worn!=sn.baseline || story_appearance(h)!=gap.appearance) {
                        gap={};
                        sn.dress.inspect=false;
                        continue;
                    } else if (g_now-gap.since<1.5) continue;
                }
                const bool stockPair = stock && story_body::own(other,story_body::inspect(worn));
                const bool repair=damaged || gap.event;
                if (!worn.empty() && sn.dress.ask(stockPair,editing,repair) &&
                    (repair || !converged(worn,w.items)) && (stock || wself_selected(other,w.items))) {
                    const auto& wanted=gap.event ? gap.want : w.items;
                    const uint32_t c = coll_new();
                    if (coll_valid(c)) {
                        // insert_items returns only refusals from Lucia's active source.
                        // A mirror can also contain stock anatomy, Jason's pieces and clothing.
                        int refused = 0;
                        insert_items(c,wanted,&refused,nullptr);
                        if (refused || !internal_request(c)) {
                            logf("world copy: %08x request failed, refused=%d of %zu repair=%d",
                                 other,refused,wanted.size(),int(repair));
                            coll_release(c);
                        } else {
                            sn.baseline = worn;
                            sn.repair = repair;
                            sn.pending = c;
                            sn.id = coll_request_id(c);
                            sn.at = g_now;
                            if (gap.event)
                                logf("world copy: Lucia post-cut native completion queued, kept %zu pieces",worn.size());
                        }
                    }
                }
                if (!coll_valid(sn.pending)) gap={};
            }
            if (sn.dress.native) continue;
            const uintptr_t st = store_of(p);
            if (!st)
                continue;
            const auto cur = read_body(p);
            const uint64_t body_model = g_cfg.f5_session_yield ? sk_model_of(p) : 0;
            int wrote = 0;
            for (const auto& [id, v] : w.ctl) {
                const auto it = std::find_if(cur.begin(), cur.end(), [&](const auto& c) { return c.first == id; });
                if (it == cur.end())
                    continue;
                if (ctl_put(sn.hold, st, id, v, true, it->second, false, 40, 30.0, "world copy", p, body_model) > 0)
                    ++wrote;
            }
            if (!sn.said && wrote) {
                sn.said = true;
                logf("world copy: %s stands in the world (ped %p, model %016llx) - %d body controls written, size %.3f (their own %.3f)", other == PERSCHAR_JASON ? "Jason" : "Lucia",
                     reinterpret_cast<void*>(p), static_cast<unsigned long long>(m), wrote, sn.height.target ? sn.height.target : stand, stand);
            }
        }
    // A missing or excluded actor cannot resume a pending completion.
    for (auto& [ptr,s]:seen) {
        if (!s.gap.event || s.gap.last==g_now) continue;
        if (coll_valid(s.pending)) coll_release(s.pending);
        s.pending=0xffffffff;
        s.gap={};
        s.baseline.clear();
    }
}
// (game4 12-11) The face shape on the other bodies of the main characters (sculpt.inc FsXtra): a cutscene's or a shop's
// copy of the played one (his own values) and the one not played, in the world and in his cutscenes (his values, from
// his file). The same bodies the world copy (wself_tick) and the dress gate's copies give the body, size and pieces.
const char* fs_who_name(uint32_t who) { return who == PERSCHAR_JASON ? "Jason" : who == PERSCHAR_LUCIA ? "Lucia" : "a main character"; }
const float* fs_vals_of(uint32_t who, float* size)
{
    if (who == (g_cc_who ? g_cc_who : PERSCHAR_LUCIA)) {
        if (size) *size=g_cc_size;
        return g_fs_v;
    }
    struct C {
        uint32_t who = 0;
        double next = 0;
        std::filesystem::file_time_type mt{};
        float v[FS_N] = {};
        float size = 0;
        uint32_t revision = 0;
    };
    static C cache[2];
    C& e = cache[who == PERSCHAR_JASON ? 1 : 0];
    const uint32_t revision = g_character_revision[who == PERSCHAR_JASON ? 1 : 0];
    if (e.who != who || e.revision != revision || g_now >= e.next) {
        e.next = g_now + 2.0;
        std::error_code ec;
        const auto file = cc_char_file_of(who);
        const auto mt = std::filesystem::last_write_time(file, ec);
        if (e.who != who || e.revision != revision || ec || mt != e.mt) {
            e.revision = revision;
            e.who = who, e.mt = ec ? std::filesystem::file_time_type{} : mt;
            e.size = 0;
            for (float& x : e.v)
                x = 0;
            if (FILE* f = _wfopen(file.c_str(), L"rb")) {
                char line[2400], key[40] = {};
                float v = 0;
                while (fgets(line, sizeof line, f)) {
                    if (sscanf(line, "size %f",&v)==1 && std::isfinite(v))
                        e.size=v>0 ? std::clamp(v,CC_MIN_SIZE,CC_MAX_SIZE) : 0.f;
                    else if (sscanf(line, "face %39s %f", key, &v) == 2)
                        if (const int c = fs_find(key); c >= 0 && std::isfinite(v))
                            e.v[c] = std::clamp(v, FS_CTLS[c].lo, FS_CTLS[c].hi);
                }
                fclose(f);
            }
        }
    }
    if (size) *size=e.size;
    return e.v;
}
void fs_copies_tick()
{
    static double next = 0;
    if (g_now >= next) {
        next = g_now + 0.5;
        const uint32_t real = g_who_played;
        const uintptr_t mine = real_player_ptr();
        const auto me = real_player_ped();
        // not while the editor is open (its copies and the picture rack are its own), nor in a body swap
        if (!g_bs_on && !g_cc.open && !g_subj.on && (real == PERSCHAR_LUCIA || real == PERSCHAR_JASON) && mine && me.valid()) {
            const uintptr_t doll = cc_doll_ptr();
            const vise::NativeHandle dany = cc_doll_any();
            const uint32_t other = real == PERSCHAR_LUCIA ? PERSCHAR_JASON : PERSCHAR_LUCIA;
            for (const uint32_t who : {real, other}) {
                const float* v = fs_vals_of(who);
                if (!fs_vals_any(v))
                    continue;
                std::vector<uint64_t> models;
                if (who == PERSCHAR_JASON)
                    models = {CC_DOLL_JASON};
                else {
                    models = {0x6B13B6B43F959856ull};
                    if (g_lucia_model && g_lucia_model != models[0])
                        models.push_back(g_lucia_model);
                }
                for (const uint64_t m : models)
                    for (const auto& [p, h] : peds_of_model(m, me)) {
                        if (!p || p == mine || p == doll || p == g_doll_leaving || p == g_tw_ptr || (dany.valid() && h.lo == dany.lo && h.hi == dany.hi))
                            continue;
                        if (const auto it = g_editor_peds.find(p); it != g_editor_peds.end() && (it->second <= 0 || g_now < it->second))
                            continue;
                        fs_x_want(p, who, v);
                    }
            }
        }
    }
    fs_x_tick();
}
// Every quarter second: the people of an edited model who are in the world get the saved change. Each one passes the
// adult check first (their own pieces, their own body length), once; a refused one is never touched.
// The people of a model whose saved look was taken back get their own pieces again (NpcRestore), from any script: their
// model is asked for first (the game refuses a person's pieces while nobody of that model is in memory).
void npc_restore_tick(vise::NativeHandle me, uintptr_t doll, uintptr_t mine)
{
    for (auto& r : g_npc_restore) {
        const bool live = g_now < r.until;
        const auto peds = peds_of_model(r.model, me);
        if (peds.empty())
            continue;
        r.seen = g_now;
        const int hs = hold_outfit(r.model, r.kit);  // their own outfit stays in memory while people of the model are about
        if (!live)
            continue;
        if (g_now >= r.ask)
            request_model(r.model), r.ask = g_now + 2.0;
        for (const auto& [p, h] : peds) {
            if (!p || p == doll || p == mine || p == g_doll_leaving || p == g_tw_ptr || (g_subj.on && p == g_subj.ptr) || cc_doll_is(h))
                continue;
            auto& x = r.per[p];
            if (x.st == 2)
                continue;
            if (x.st == 1) {
                if (request_loaded(x.req)) {
                    const bool ok = apply_request(h, x.req);
                    coll_release(x.coll);
                    x.coll = 0xFFFFFFFF, x.st = 2;
                    logf("person edit: a person of model %016llx in the world wears their own pieces again=%d", static_cast<unsigned long long>(r.model), ok);
                } else if (g_now - x.at > 15.0) {
                    coll_release(x.coll);
                    x.coll = 0xFFFFFFFF, x.st = 0, x.next = g_now + 2.0;  // asked again
                }
                continue;
            }
            if (hs == 0 || g_now < x.next)
                continue;
            x.next = g_now + 2.0;
            const auto worn = capture(h);
            if (worn.empty())
                continue;
            int had = 0;
            for (const auto& i : r.old)
                had += contains(worn, i.h) ? 1 : 0;
            const bool wears_old = !r.old.empty() && had >= std::min<int>(3, static_cast<int>(r.old.size()));
            if ((p != r.only && !wears_old) || converged(worn, r.own)) {
                x.st = 2;  // not wearing the old look, or their own already
                continue;
            }
            const uint32_t c = coll_new();
            if (!coll_valid(c))
                continue;
            int bad = 0;
            insert_items(c, r.own, &bad, nullptr);
            // never a half look: a piece refused while their outfit is not known to be in memory - asked again in 2 s
            if ((bad > 0 && hs < 2) || bad >= static_cast<int>(r.own.size()) || !internal_request(c)) {
                coll_release(c);
                if (++x.tries >= 8) {
                    x.st = 2;
                    logf("person edit: a person of model %016llx in the world keeps what they wear - the game took %d of their own %zu pieces", static_cast<unsigned long long>(r.model),
                         static_cast<int>(r.own.size()) - bad, r.own.size());
                }
                continue;
            }
            x.coll = c, x.req = coll_request_id(c), x.at = g_now, x.st = 1;
        }
    }
    // the three minutes over: a pending request is let go; the entry (and the outfit kept for them) ends a minute after
    // the last person of the model left
    for (auto& r : g_npc_restore)
        if (g_now >= r.until)
            for (auto& [p, x] : r.per)
                if (coll_valid(x.coll))
                    coll_release(x.coll), x.coll = 0xFFFFFFFF;
    g_npc_restore.erase(std::remove_if(g_npc_restore.begin(), g_npc_restore.end(), [](const NpcRestore& r) { return g_now >= r.until && g_now - r.seen > 60.0; }),
                        g_npc_restore.end());
}
// One world update only. Group slot numbers, never live handles. A newly
// arrived actor can wait for the next update, but a departed one must be skipped.
struct NpcPoolIndex {
    struct Slot { size_t i; uint32_t state; };
    std::unordered_map<uint64_t, std::vector<Slot>> wanted;
    RawPool snapshot{};
    NpcPoolIndex()
    {
        if (g_npc_edits.size() < 8) return;
        wanted.reserve(g_npc_edits.size());
        for (const auto& edit : g_npc_edits)
            if (!model_child(edit.model)) wanted.try_emplace(edit.model);
        if (wanted.empty()) return;
        visit_ped_pool([&](const RawPool& raw, size_t i, uint32_t state, uintptr_t, uint64_t m) {
            const auto it = wanted.find(m);
            if (it == wanted.end()) return;
            snapshot = raw;
            it->second.push_back({i, state});
        });
    }
    ModelPeds find(uint64_t model, vise::NativeHandle skip) const
    {
        if (wanted.empty()) return peds_of_model(model, skip);
        const auto it = wanted.find(model);
        if (it == wanted.end() || it->second.empty()) return {};
        uintptr_t pp = 0;
        RawPool raw{};
        if (!rd(g_base + RVA_PED_POOL, pp) || pp < 0x10000 || !rd(pp, raw) ||
            raw.storage != snapshot.storage || raw.slots != snapshot.slots || raw.stride != snapshot.stride ||
            raw.capacity != snapshot.capacity || raw.mask != snapshot.mask) return {};
        ModelPeds out;
        for (const auto& slot : it->second) {
            uint32_t state = 0;
            const auto p = raw.storage + slot.i * raw.stride;
            uintptr_t arch = 0;
            uint64_t m = 0;
            if (!rd(raw.slots + slot.i * sizeof(state), state) || state != slot.state ||
                !rd(p + 0x20, arch) || arch < 0x10000 || !rd(arch + 0x60, m) || m != model)
                continue;
            add_model_ped(out, p, skip);
        }
        return out;
    }
};
void npc_world_tick()
{
    if (!g_npc_loaded)
        npc_load_all();
    pg_models_sync();
    static double next = 0;
    const uintptr_t missed = g_pg_missed.exchange(0);
    bool poke = missed != 0;
    for (auto& [sp, x] : g_pg_seen)
        poke = poke || x.defer;
    if ((g_npc_edits.empty() && g_npc_restore.empty() && g_holds.empty()) || (g_now < next && !poke))
        return;
    next = g_now + 0.25;
    holds_tick();
    if (g_pg_seen.size() > 512) {
        for (auto& [sp, x] : g_pg_seen)
            if (coll_valid(x.pending))
                coll_release(x.pending);
        g_pg_seen.clear();
    }
    if (missed)
        if (const auto it = g_pg_seen.find(missed); it != g_pg_seen.end())
            it->second.defer = true;
    const auto me = real_player_ped();
    if (!me.valid())
        return;
    const uintptr_t doll = cc_doll_ptr(), mine = real_player_ptr();
    if (!g_npc_restore.empty())
        npc_restore_tick(me, doll, mine);
    if (static double leave_at = 0; g_doll_leaving) {  // the slot is free for a real person again soon after
        if (leave_at <= 0)
            leave_at = g_now;
        else if (g_now - leave_at > 3.0)
            g_doll_leaving = 0, leave_at = 0;
    }
    static std::unordered_map<uint64_t, double> keep;  // a look's person stays asked for while people wear their pieces
    if (static double saved_at = 0; g_pg_dirty && g_now - saved_at > 20.0) {
        saved_at = g_now;
        pg_save();
    }
    if (static bool boot = false; !boot && g_wd_slots_done) {  // the played one's pieces, split as the game splits them: a start
        const auto pw = capture(me);
        boot = pg_learn(me, pw);
        if (boot)
            logf("person edit: %zu pieces and %zu places known as clothes or the body's own (from the played character)", g_pg_cls.size(), g_pg_place.size());
    }
    for (NpcEdit& x : g_npc_edits)
        if (x.split_later) {
            npc_look_split(x);
            if (!x.split_later)
                logf("person edit: model %016llx - the look of model %016llx: %zu of its %zu pieces go on in every outfit (the rest are its clothes)",
                     static_cast<unsigned long long>(x.model), static_cast<unsigned long long>(x.look), x.look_id.size(), x.look_items.size());
        }
    const NpcPoolIndex index;
    for (const NpcEdit& e : g_npc_edits) {
        if (model_child(e.model))
            continue;
        const auto peds = index.find(e.model, me);
        if (e.look && !peds.empty() && g_now - keep[e.look] > 2.0) {
            request_model(e.look);
            keep[e.look] = g_now;
        }
        const int hs = e.look && !peds.empty() ? hold_outfit(e.look) : 2;  // the look's person with their outfit, in memory while they are about
        const int hw = !peds.empty() && !e.wear.empty() ? wd_hold_set(e.wear) : 2;  // and the owners of people's own pieces in their set
        const bool dress = !e.look_items.empty() || !e.wear.empty();
        for (const auto& [p, h] : peds) {
            if (!p || p == doll || p == mine || p == g_doll_leaving || p == g_tw_ptr || (g_subj.on && p == g_subj.ptr) || cc_doll_is(h))
                continue;
            PgSeen& sn = g_pg_seen[p];
            if (sn.lo != h.lo) {
                // a person not readable yet (still being made, a cutscene's new one): tried again 3 times, a second apart
                static std::unordered_map<uint64_t, std::pair<int, double>> unread;
                if (unread.size() > 2048)
                    unread.clear();
                auto& u = unread[h.lo];
                if (g_now < u.second)
                    continue;
                if (coll_valid(sn.pending))
                    coll_release(sn.pending);
                sn = PgSeen{};
                sn.lo = h.lo;
                std::string why;
                const auto worn = capture(h);
                if (worn.empty() && u.first < 3) {
                    ++u.first, u.second = g_now + 1.0;
                    sn.lo = 0;
                    continue;
                }
                sn.ok = !worn.empty() && (e.model == DEFAULT_SOURCE_MODEL || src_adult(worn, p, e.model, why)) ? 1 : -1;
                if (sn.ok < 0) {
                    // Said at most once a minute per model, with how many (12-10: 350 such lines in 3 MB of log - a model
                    // with many people about, whose pieces cannot be read while they are far off or still being made).
                    static std::unordered_map<uint64_t, std::pair<int, double>> said;  // model -> people since the last line, when that was written
                    if (said.size() > 256)
                        said.clear();
                    auto& sd = said[e.model];
                    ++sd.first;
                    if (sd.second <= 0 || g_now - sd.second > 60.0) {
                        logf("person edit: %d %s of model %016llx left alone - %s", sd.first, sd.first == 1 ? "person" : "people", static_cast<unsigned long long>(e.model),
                             worn.empty() ? "their pieces could not be read" : why.c_str());
                        sd.first = 0, sd.second = g_now;
                    }
                }
                float pm[16];
                if (sn.ok > 0 && safe_read(p + 0x40, pm, sizeof pm) && std::isfinite(pm[7]) && std::fabs(pm[7]) < 0.3f)
                    sn.own = 1.f + pm[7];
            }
            if (sn.ok <= 0)
                continue;
            if (sn.look != e.look || sn.gen != e.gen) {  // a new Save (a look, their own again, the wardrobe): asked anew
                sn.look = e.look, sn.gen = e.gen, sn.tries = 0, sn.next = 0, sn.put = false, sn.redo.clear(), sn.quiet_until = 0;
                sn.hold = CtlHold{};  // nopoll: a new Save - every control is asked again (what was let go included)
                if (coll_valid(sn.pending))
                    coll_release(sn.pending);
                sn.pending = 0xFFFFFFFF;
            }
            if (sn.defer) {  // the gate left an outfit of the game's to the tick: looked at now (anything of ours asked before is old)
                sn.defer = false, sn.next = 0, sn.gate_at = -100;
                if (coll_valid(sn.pending))
                    coll_release(sn.pending);
                sn.pending = 0xFFFFFFFF;
            }
            if (dress) {
                // The look (and the wardrobe set) on them in whatever the game dresses them in: looked at every second,
                // put on again whenever the game dressed them anew without the gate (at most 4 times a minute a person)
                if (coll_valid(sn.pending) && sn.gate_at > sn.at) {  // the game dressed them since and the gate answered: ours is old
                    coll_release(sn.pending);
                    sn.pending = 0xFFFFFFFF;
                } else if (coll_valid(sn.pending)) {
                    if (request_loaded(sn.id)) {
                        if (!e.look_items.empty() && !story_body::retains_model(e.look_items,coll_items(sn.pending))) {
                            coll_release(sn.pending);
                            sn.pending = 0xFFFFFFFF;
                            sn.next = g_now + 2.0;
                            if (sn.tries >= 3) sn.quiet_until = g_now + 60.0;
                            logf("person edit: incomplete model %016llx, keeping previous outfit",static_cast<unsigned long long>(e.look));
                            continue;
                        }
                        const bool ok = apply_request(h, sn.id);
                        coll_release(sn.pending);
                        sn.pending = 0xFFFFFFFF;
                        sn.dofs_until = g_now + 3.0;
                        sn.hold = CtlHold{};  // nopoll: the look went on again - its controls are asked again too
                        sn.gate_at = g_now;  // looked at again only once the game has shown it
                        if (!sn.put || !sn.redo.empty()) {
                            sn.put = true;
                            if (e.look_items.empty())
                                logf("person edit: a person of model %016llx in the world wears their wardrobe set=%d (try %d)", static_cast<unsigned long long>(e.model), ok, sn.tries);
                            else
                                logf("person edit: a person of model %016llx in the world wears the look of model %016llx=%d (try %d, its outfit %s, %s)",
                                     static_cast<unsigned long long>(e.model), static_cast<unsigned long long>(e.look), ok, sn.tries,
                                     hs == 2 ? "in memory" : "not known to be in memory", e.look_id.empty() ? "the whole look" : "in the clothes the game gave them");
                        }
                    } else if (g_now - sn.at > 15) {
                        coll_release(sn.pending);
                        sn.pending = 0xFFFFFFFF;
                    }
                } else if (g_now >= sn.next && g_now >= sn.quiet_until && g_now - sn.gate_at > 1.5 && (e.look_items.empty() || hs > 0) && hw > 0) {
                    sn.next = g_now + 1.0;
                    const auto worn = capture(h);
                    // pieces not known yet as clothes or the body's own (the look still to be split, an outfit not seen
                    // before): learnt from this body now, as the game splits it
                    if (!worn.empty() && (e.split_later || std::any_of(worn.begin(), worn.end(), [](const Item& i) { return pg_cls(i.h) == 0; })) &&
                        pg_learn(h, worn) && e.split_later)
                        for (NpcEdit& x : g_npc_edits)
                            if (x.model == e.model && x.split_later) {
                                npc_look_split(x);
                                if (!x.split_later)
                                    logf("person edit: model %016llx - the look of model %016llx: %zu of its %zu pieces go on in every outfit (the rest are its clothes)",
                                         static_cast<unsigned long long>(x.model), static_cast<unsigned long long>(x.look), x.look_id.size(), x.look_items.size());
                            }
                    bool off = false;
                    if (worn.empty()) {
                    } else if (!e.look_items.empty() && !e.look_id.empty()) {
                        // the look is gone when most of its own pieces are, or pieces of a body's own that are not the
                        // look's show (their own head, skin, hair)
                        int have = 0, theirs = 0;
                        for (const auto& l : e.look_id)
                            have += contains(worn, l.h) ? 1 : 0;
                        auto in_set = [&](uint32_t x) {
                            for (const auto& [k, v] : e.wear.kinds)
                                if (wd_item_in(v, x))
                                    return true;
                            return false;
                        };
                        for (const auto& w : worn)
                            theirs += pg_cls(w.h) == 2 && !contains(e.look_id, w.h) && !g_stuck.count(w.h) && !in_set(w.h) ? 1 : 0;
                        off = have * 2 < static_cast<int>(e.look_id.size()) || theirs >= 3 ||
                              (sn.tries < 3 && !story_body::retains_model(e.look_items,worn));
                        off = off || !wd_satisfied(worn, e.wear, false, false, false);
                    } else if (!e.look_items.empty())
                        off = !(converged(worn, pg_want(e, worn, nullptr)) && wd_satisfied(worn, e.wear, false, false, false)) && sn.tries < 6;  // whole look: as before
                    else
                        off = !wd_satisfied(worn, e.wear, false, false, false) && sn.tries < 6;
                    if (!worn.empty() && !off) {
                        if (!sn.put)
                            sn.put = true, sn.dofs_until = g_now + 3.0, sn.hold = CtlHold{};  // wears it already: its body controls once more
                    } else if (off) {
                        for (auto it = sn.redo.begin(); it != sn.redo.end();)
                            it = g_now - *it > 60.0 ? sn.redo.erase(it) : std::next(it);
                        if (sn.redo.size() >= 4) {
                            sn.quiet_until = g_now + 60.0;
                            sn.redo.clear();
                            logf("person edit: a person of model %016llx was dressed anew 4 times in a minute - left as the game has them for a minute", static_cast<unsigned long long>(e.model));
                        } else if (int unk = 0; (void)pg_want(e, worn, &unk), unk > 0 && !pg_learn(h, worn)) {
                            sn.next = g_now + 1.0;  // not known yet which of their pieces are clothes, and not readable now: in a second
                        } else if (const uint32_t c = coll_new(); coll_valid(c)) {
                            const auto want = pg_want(e, worn, nullptr);
                            ++sn.tries;
                            int bad = 0;
                            std::string ref;
                            std::vector<uint32_t> bad_h;
                            insert_items(c, want, &bad, &ref, &bad_h);
                            if (!e.wear.empty())
                                for (uint32_t bh : bad_h)
                                    wd_extra_refused(bh);  // a person's own piece of their set: left out for a while (wd_merge in pg_want)
                            if (bad > 0 && (!e.look_items.empty() ? hs < 2 : true)) {  // never a half look: again in 2 s
                                coll_release(c);
                                sn.next = g_now + 2.0;
                                if (sn.tries == 6)
                                    logf("person edit: a person of model %016llx in the world keeps what they wear for now - %d of %zu pieces refused (%s)",
                                         static_cast<unsigned long long>(e.model), bad, want.size(), ref.c_str());
                            } else if (bad >= static_cast<int>(want.size()) || !internal_request(c))
                                coll_release(c), sn.next = g_now + 5.0;
                            else {
                                sn.pending = c, sn.id = coll_request_id(c), sn.at = g_now;
                                if (sn.put)
                                    sn.redo.push_back(g_now);  // put on again: the game had dressed them anew
                            }
                        }
                    }
                }
            }
            const uintptr_t st = store_of(p);
            if (!st)
                continue;
            // nopoll N2c/N8: only where the body differs, with the let-go rule (ctl_put); the look's values are not the
            // user's sliders (let go at once when the game animates them), the saved sliders are
            const auto cur = dofs_of(st);
            const auto put = [&](uint32_t id, float v, bool user) {
                const auto it = std::find_if(cur.begin(), cur.end(), [&](const Dof& d) { return d.id == id; });
                if (it == cur.end())
                    return;  // not on the body yet (a piece still streaming in): nothing to write, nothing counted
                const bool has = it->has;
                ctl_put(sn.hold, st, id, v, has, has ? it->value : 0.f, user, 8, 3.0, "person edit", p);
            };
            if (!e.look_dofs.empty() && g_now < sn.dofs_until)  // the look's body controls; the saved sliders on top
                for (const auto& [id, v] : e.look_dofs)
                    if (std::none_of(e.ctl.begin(), e.ctl.end(), [&](const auto& c) { return c.first == id; }))
                        put(id, v, false);
            for (const auto& [id, v] : e.ctl)
                put(id, v, true);
            if (e.size > 0 && sn.own > 0 && e.size > sn.own + 0.002f) {  // only upward from their own
                frame_set(p, std::clamp(e.size, std::max(sn.own, CC_MIN_SIZE), CC_MAX_SIZE) - 1.f);
                hl_want(p, sn.own, h);  // and straight legs at that size
            }
            if (!sn.said) {
                sn.said = true;
                logf("person edit: a person of model %016llx is in the world (ped %p) - %zu body controls written, size %.3f (their own %.3f)",
                     static_cast<unsigned long long>(e.model), reinterpret_cast<void*>(p), e.ctl.size(), e.size, sn.own);
            }
        }
    }
}
// check when it was written and is checked again when loaded; nothing is taken from a record that fails.
bool npc_pick_named(const std::string& part)
{
    for (const auto& pr : g_people) {
        std::string a = pr.second, b = part;
        for (auto& c : a)
            c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        for (auto& c : b)
            c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        if (a.find(b) == std::string::npos)
            continue;
        const uint64_t m = vise::game::model_hash64(pr.first.c_str());
        PersonRead r;
        std::string why;
        if (!m || model_child(m) || std::find(g_copy_models.begin(), g_copy_models.end(), m) != g_copy_models.end() || !person_load(m, r, &why) || !r.sure || r.items.empty()) {
            logf("person edit: %s cannot go into the editor - %s", pr.second.c_str(), why.empty() ? "never read, or not sure" : why.c_str());
            g_cc_note = "That person cannot be edited (adults only, and they must have been read once).";
            return false;
        }
        g_npc = CcNpc{};
        g_npc.model = m, g_npc.who = npc_who(m), g_npc.worn = r.items, g_npc.label = pr.second, g_npc.checked = true;
        logf("person edit: %s from the list, model %016llx, %zu pieces - into the editor as %08x", g_npc.label.c_str(), static_cast<unsigned long long>(m), r.items.size(), g_npc.who);
        return true;
    }
    g_cc_note = "Nobody of that name.";
    return false;
}
// Anyone on the list of people (row i of g_people). With a saved record that passed the adult check they go straight in;
// someone never read is checked on the editor's copy itself before anything is shown or changed (cc_doll_tick).
bool npc_pick_index(int i)
{
    if (i < 0 || i >= static_cast<int>(g_people.size()))
        return false;
    const uint64_t m = vise::game::model_hash64(g_people[i].first.c_str());
    if (!m || model_child(m) || not_offered(m)) {
        g_cc_note = "That person cannot be edited: adults only.";
        return false;
    }
    if (std::find(g_copy_models.begin(), g_copy_models.end(), m) != g_copy_models.end() || m == CC_DOLL_JASON) {
        g_cc_note = "That is Lucia or Jason: use their own button.";
        return false;
    }
    PersonRead r;
    std::string why;
    const bool known = person_load(m, r, &why) && r.sure && !r.items.empty();
    g_npc = CcNpc{};
    g_npc.model = m, g_npc.who = npc_who(m), g_npc.label = g_people[i].second, g_npc.checked = known;
    if (known)
        g_npc.worn = r.items;
    logf("person edit: %s from the list, model %016llx (%s) - into the editor as %08x", g_npc.label.c_str(), static_cast<unsigned long long>(m),
         known ? "their saved record passed the adult check" : "never read: the adult check is made on the copy", g_npc.who);
    return true;
}
// "Person nearby": the person next to the played character goes into the editor, if they pass the adult check.
float g_npc_reach = 12.f;
uintptr_t g_doll_leaving = 0;  // the stand-in between the end of its edit and its deletion: never a person of the world
void commit_outfit(uint32_t who);
std::map<int,std::vector<Item>> g_game_open_clothes, g_game_open_set;
bool g_game_open_fit = false;
bool wd_hair_fitted();
uint32_t g_game_open_who = 0;
uint64_t g_game_open_full = 0;
uint32_t g_game_open_edit = 0;
struct CcOpeningOutfit {
    uintptr_t actor = 0;
    uint32_t load = 0, head = 0, edit = 0, kit = 0;
    uint64_t look = 0, other_head = 0, full = 0;
    bool fit = false, clothes = false, tracked = false;
    int marks = 0;
    HcSpec hair;
    decltype(g_wear.kinds) picks, was;

    void begin() {
        *this = {};
        if (g_cc_who != PERSCHAR_LUCIA || g_who_played != g_cc_who || g_wear_cross)
            return;
        tracked = true;
        actor = real_player_ptr();
        load = g_load_over_gen;
        head = g_cc_head;
        look = g_cfg.enabled ? g_cfg.src_model : 0;
        other_head = g_cfg.head_model;
        kit = g_cfg.source_kit;
        clothes = g_cfg.source_clothes;
        full = g_full_model;
        edit = g_full_edit;
        fit = g_game_open_fit;
        marks = g_cc_marks;
        hair = g_cc_hair;
        picks = g_game_open_set;
        was = g_wear.was;
    }
    bool same_appearance() const {
        return tracked && !g_wear_cross && head == g_cc_head && other_head == g_cfg.head_model &&
               look == (g_cfg.enabled ? g_cfg.src_model : 0) && g_bc_want.load() == -1 &&
               full == g_full_model && (!full || edit == g_full_edit) && fit == wd_hair_fitted() &&
               marks == g_cc_marks && hair == g_cc_hair;
    }
} g_cc_opening_outfit;
bool full_look_edited()
{
    return g_game_open_full != g_full_model || (g_full_model && g_game_open_edit != g_full_edit);
}
std::map<int,std::vector<Item>> wardrobe_clothes()
{
    auto pieces=g_wear.kinds;
    pieces.erase(pieces.upper_bound(30),pieces.end());
    return pieces;
}
bool wardrobe_edited(uint32_t who)
{
    return g_game_open_who==who && g_cc_who==who &&
           (full_look_edited() || g_game_open_clothes!=wardrobe_clothes());
}
bool g_wd_changed_in_subj = false;  // the wardrobe changed while the editor worked on the played character's copy
double g_wd_keep_kick = 0;          // when the editor closed with a changed set: the played character gets it at once
void wd_exact_note(uint32_t who, std::vector<Item> items);  // wear_ui.inc (note 7i): the copy's own list goes on the played one at the close
// A copy that goes: everything the mod keeps by its place in memory lets go of it. The game gives the place to the next
// body it makes (12-09: Lucia's copy went, Jason's copy came at the same place, and her size and body were written on
// him every second - he twitched).
void doll_forget(uintptr_t p)
{
    if (!p)
        return;
    if (g_frame_ped == p)
        g_frame_ped = 0;
    if (g_shape_hold == p)
        g_shape_hold = 0;
    if (g_other_frame_ped == p)
        g_other_frame_ped = 0;
    if (auto it = g_copies.find(p); it != g_copies.end()) {
        if (coll_valid(it->second.pending))
            coll_release(it->second.pending);
        g_copies.erase(it);
    }
    g_wself_peds.erase(p);
    if (auto it = g_editor_peds.find(p); it != g_editor_peds.end())
        it->second = g_now + 3.0;
    hl_drop(p);
}
bool npc_pick()
{
    const auto me = real_player_ped();
    uintptr_t p = 0;
    vise::NativeHandle g{};
    uint64_t m = 0;
    float d = 0;
    std::vector<Item> worn;
    g_near_skip = {cc_doll_ptr()};
    g_near_skip_model = CC_DOLL_JASON;
    bool got = false;
    int refused = 0;
    for (int n = 0; n < 12 && me.valid() && !got; ++n) {  // the nearest one who passes the adult check; a refused one is passed over
        p = 0;
        if (!nearest_person(me, p, g, m, d, g_npc_reach) || !p)
            break;
        g_near_skip.push_back(p);
        std::string why;
        worn = capture(g);
        if (worn.empty() || model_child(m) || (m != DEFAULT_SOURCE_MODEL && !src_adult(worn, p, m, why))) {
            logf("person edit: the person %.1f m away (model %016llx) is passed over - %s", d, static_cast<unsigned long long>(m), worn.empty() ? "their pieces could not be read" : why.c_str());
            ++refused;
            continue;
        }
        got = true;
    }
    g_near_skip.clear();
    g_near_skip_model = 0;
    if (!got) {
        g_cc_note = refused ? "Nobody near you can be edited (adults only). Stand next to the person, then press this again." : "Nobody close to you: stand near the person first, then press this again.";
        return false;
    }
    g_npc = CcNpc{};
    g_npc.model = m, g_npc.who = npc_who(m), g_npc.worn = worn, g_npc.checked = true, g_npc.ptr = p;
    g_npc.worn_kit = equipped_outfit(g);
    g_npc.label = "Person";
    for (const auto& pr : g_people)
        if (vise::game::model_hash64(pr.first.c_str()) == m) {
            g_npc.label = pr.second;
            break;
        }
    logf("person edit: %s, %.1f m away, model %016llx, %zu pieces worn - into the editor as %08x", g_npc.label.c_str(), d, static_cast<unsigned long long>(m), worn.size(), g_npc.who);
    return true;
}
int g_cc_vis_test = -1;
// him (as before); 0 = only SET_ENTITY_VISIBLE. That second call is not a visibility call (test 12-09 22:09: (0,0) left
// him visible; the game's table names it _ENSURE_ENTITY_IS_HIGH_PRIORITY).
bool g_story_editor_hide = false;  // the editor still owns a hide on the player
int g_cc_hide_mode = 0;  // off since 12-09 22:33: hiding is SET_ENTITY_VISIBLE alone
double g_show_until = -1;  // until then every show call goes onto the played character, ten times a second
// Copies of ours the editor no longer holds (deleted but still in the world, or left by an earlier load of the mod).
// A ped of ours can only be deleted from inside the game script that made it; while a copy of the played character
// stands in the world the game keeps him hidden (log 12-09 22:15: the show calls did nothing while one stood there).
struct CcOrphan {
    vise::NativeHandle h{};
    uintptr_t owner = 0;  // the game script that made it (0: unknown - the game says whose it is)
    uint64_t model = 0;
    double since = 0, wait = 0, first = 0;
    int tries = 0;
    bool said = false, check = false;  // check: a copy just deleted, only looked at again
    bool hidden = false;               // could not be deleted yet: kept out of sight meanwhile
    uintptr_t ptr = 0;                 // its place in the game's ped pool when it was let go of (12-11 note 7h: the old handle
                                       // stopped answering while the copy still stood - looked up by this place as well)
};
std::vector<CcOrphan> g_cc_orphans;
std::string g_cc_env_last;
// The copy the editor holds and every orphan, kept in the game's process environment: a later load of the mod (or
// this one after a reload in the middle of an editor session) still knows them and deletes them from their script.
void cc_env_sync(vise::NativeHandle doll, uintptr_t owner, uint64_t model)
{
    std::string v;
    char b[96];
    auto add = [&](vise::NativeHandle h, uintptr_t o, uint64_t m) {
        if (!h.valid())
            return;
        snprintf(b, sizeof b, "%llx %llx %llx %llx;", static_cast<unsigned long long>(h.lo), static_cast<unsigned long long>(h.hi),
                 static_cast<unsigned long long>(o), static_cast<unsigned long long>(m));
        v += b;
    };
    add(doll, owner, model);
    for (const CcOrphan& o : g_cc_orphans)
        add(o.h, o.owner, o.model);
    if (v == g_cc_env_last)
        return;
    g_cc_env_last = v;
    SetEnvironmentVariableA("MODMEE_DOLL_LIVE", v.empty() ? nullptr : v.c_str());
}
void cc_orphan_add(vise::NativeHandle h, uintptr_t owner, uint64_t model, double wait, bool check, uintptr_t ptr = 0)
{
    if (!h.valid())
        return;
    for (const CcOrphan& o : g_cc_orphans)
        if ((o.h.lo == h.lo && o.h.hi == h.hi) || (ptr && o.ptr == ptr))
            return;
    CcOrphan o;
    o.h = h, o.owner = owner, o.model = model, o.since = g_now, o.wait = wait, o.check = check, o.first = g_now, o.ptr = ptr;
    g_cc_orphans.push_back(o);
}
// Every stand-in made in this load of the mod, by its place in the ped pool: at the editor's close (and after a person switch)
// any of them still standing that is not the editor's copy now is let go of again (note 7h: a duplicate Lucia stood on)
struct CcMade {
    uintptr_t ptr = 0, owner = 0;
    uint64_t model = 0;
};
std::vector<CcMade> g_cc_made;
bool wself_standin(uintptr_t p, vise::NativeHandle h)
{
    for (const auto& o:g_cc_orphans)
        if (o.ptr==p || bs_same(o.h,h)) return true;
    for (const auto& copy:g_cc_made)
        if (copy.ptr==p) return true;
    return false;
}
double g_cc_made_sweep_at = 0;  // set when a copy is let go of (the close, a person switch): one look over g_cc_made then
void cc_made_note(uintptr_t ptr, uintptr_t owner, uint64_t model)
{
    if (!ptr || !model)
        return;
    for (const CcMade& m : g_cc_made)
        if (m.ptr == ptr && m.model == model)
            return;
    if (g_cc_made.size() >= 32)
        g_cc_made.erase(g_cc_made.begin());
    g_cc_made.push_back({ptr, owner, model});
}
int cc_q(uint64_t hash, vise::NativeHandle h)  // a yes/no question about an entity: 1, 0, or -1 when the call failed
{
    vise::NativeCall nc{};
    nc.push_handle(h);
    return call(hash, nc) ? (nc.return_bool() ? 1 : 0) : -1;
}
bool cc_seen(vise::NativeHandle h)  // IS_ENTITY_VISIBLE
{
    vise::NativeCall nc{};
    nc.push_handle(h);
    return call(0x805BFB3500369134ULL, nc) && nc.return_bool();
}
bool g_ccam_doll_auto = true;
constexpr uint64_t CC_DOLL_MODEL = 0x6B13B6B43F959856ull;  // the game's own copy of the player (its barber-shop copy); the player models themselves are refused
struct CcDoll {
    enum St { Off, Ask, Wait, Setup, On, Gone } st = Off;
    SpawnTask task;
    vise::NativeHandle h{};
    uintptr_t owner = 0, ptr = 0;
    double at = 0, ptr_next = 0;
    float up = 150.f;
    uint64_t model = 0;  // test: another model
    // A look of the other sex is on the character: the look's own person, whose model the copy is made of (cc_look_body;
    // 0: the character's own body). Decided when the copy is asked for (pre: 0 to decide, 1 her model is coming into
    // memory, 2 decided). look_no: a person the copy could not be made of - not tried again for this visit.
    // hint (with hinted): what the copy before this one was to become when it was made again for another look.
    // look_items: that person's record as read when the copy was asked for (it passed the adult check then). Lucia's
    // copy is dressed in it by the wardrobe (wd_copy_tick; look_put: done), as the body swap dresses that body in the
    // world; Jason's is dressed by his look machine.
    uint64_t look = 0, look_no = 0, hint = 0;
    int pre = 0;
    bool hinted = false, look_put = false;
    std::vector<Item> look_items;
    // Such a copy is not shown in what the game gave it: it stays unseen (as it arrives) until it wears the look -
    // 2.5 s at most. veil_at: since when; dressed_at: when the look was seen to be on (0: not yet).
    bool veiled = false;
    double veil_at = 0, dressed_at = 0;
    uint64_t made_of() const { return model ? model : look ? look : who == PERSCHAR_JASON ? CC_DOLL_JASON : CC_DOLL_MODEL; }
    uint32_t who = 0;    // the character it stands for
    uint32_t want_who = 0;
    bool want = false, said = false;
    std::vector<Item> mirror;  // the request sent to the stand-in
    std::vector<Item> worn;    // the played body's readback, if it differs from that request
    uint32_t coll = 0xFFFFFFFF;
    std::pair<uint64_t, uint64_t> req{};
    int mir = 0;  // 1 to ask, 2 loading, 3 waiting for the copy to wear the result
    double mir_at = 0;
    bool mir_ok = false;  // the copy really wears what the played character wore: only then is it a model for him
    bool crossed = false;
    std::vector<uint64_t> mirror_owners;
    bool mirror_retry = false;
} g_doll;

// Clothing specific to a donor can stream out after picking another look.
// Keep its actual model loaded, even when no shop sells that piece.
uint64_t outfit_owner(uint32_t h)
{
    const auto end = std::end(pp::PIECES);
    const auto it = std::lower_bound(std::begin(pp::PIECES), end, h,
                                     [](const pp::Piece& p, uint32_t id) { return p.h < id; });
    if (it == end || it->h != h || it->owner >= std::size(pp::MODELS)) return 0;
    const uint64_t model = pp::MODELS[it->owner];
    return model_adult(model) && !model_child(model) ? model : 0;
}
bool mirror_loading(const CcDoll& d)
{
    bool waiting = false;
    for (uint64_t owner : d.mirror_owners)
        if (hold_outfit(owner) == 0) waiting = true;
    return waiting;
}
// the played one's pieces are still on their way onto the editor's copy (plugin.cpp: Lucia's look step waits for them)
bool cc_doll_mirroring() { return g_subj.on && g_doll.mir != 0 && g_doll.st == CcDoll::On; }
void wd_copy_tick(CcDoll& d);  // wear_ui.inc: the wardrobe on the editor's copy
bool wd_exact_same(const std::vector<Item>& a, const std::vector<Item>& b);
void wd_copy_reset();
bool wd_copy_asking();         // wear_ui.inc: a put-on for the copy is on its way
void cc_who_sync();  // (below) the choices of the character worked on now, read from their own file
// ---- Whose body the stand-in of a main character is. A look of the other sex cannot fit their own body: nails, lashes,
// hair and clothes are made for their own skeleton (12-10: every woman's hairstyle tried on Jason's copy had a part of
// it floating above his head). In the world the game hands the controls to a person of the look's own model
// (bodyswap.inc); in the editor the copy is made of that same model, and the character's look machine dresses it as it
// dresses him. Nothing of the character's own body goes onto such a copy (g_subj.cross): it shows the body he is
// played on. Lucia with a man's look the same way: her look works through her own model (plugin.cpp), so that part
// rests on such a copy and the wardrobe dresses it in the person's record, as the body swap does in the world.
// ADULTS ONLY, fail-closed: never a child's model, never without a record of that person that passes the adult check
// again when the copy is asked for (person_load, in cc_doll_tick); only with the other body switched on (body_swap).
// The model m as the body of `who`'s stand-in, or 0: not a person of the other sex (as far as the people list knows).
uint64_t cc_look_body(uint32_t who, uint64_t m)
{
    const int other = who == PERSCHAR_JASON ? 1 : who == PERSCHAR_LUCIA ? 2 : 0;  // the sex that is not their own (wd_sex_of_model: 1 a woman, 2 a man)
    if (!other || !m || !bs_enabled() || model_child(m) || wd_sex_of_model(m) != other || m == CC_DOLL_JASON || m == CC_DOLL_MODEL ||
        std::find(g_copy_models.begin(), g_copy_models.end(), m) != g_copy_models.end())
        return 0;
    return m;
}
// What the stand-in of `who` should be made of now (0: their own body), by what their look machine does. cur: what it
// is made of. A look of the other sex that is on is her body. One that is still being fetched changes nothing yet (it
// may not come). His own look coming back, or a look of his own sex being fetched, is his own body at once when he is
// the one played (real): the machine then works on the played character himself and the new copy takes after him.
// When he is not the one played there is only the copy to work on: it changes once the machine has come to rest.
// Lucia: her look goes by the settings and is put together by the main step (plugin.cpp), whoever is played. While it
// is being put together (a person just picked, their look being read) nothing changes yet; her own look is her own
// body at once.
uint64_t cc_doll_look_want(uint32_t who, uint64_t cur, bool real)
{
    if (who == PERSCHAR_LUCIA) {
        if (!g_cfg.enabled || g_stage == Stage::Broken)
            return 0;
        if (g_stage != Stage::Ready || g_src_active != g_cfg.src_model)
            return cur;
        return g_src_items.empty() ? 0 : cc_look_body(who, g_cfg.src_model ? g_cfg.src_model : DEFAULT_SOURCE_MODEL);
    }
    if (who != PERSCHAR_JASON || g_ol.who != who || g_ol.read_only)
        return 0;
    switch (g_ol.st) {
    case OlState::Off: return 0;
    case OlState::On: return cc_look_body(who, g_ol.model);
    case OlState::Back: return real ? 0 : cur;
    default: return cc_look_body(who, g_ol.model) || !real ? cur : 0;
    }
}
// a body leaving the world: the straight-legs hold lets go of it at once (it never acts on a freed skeleton)
void hl_drop(uintptr_t ped)
{
    if (!ped)
        return;
    for (int i = 1; i < HL_N; ++i) {
        HlBody& B = g_hlb[i];
        if (B.ped != ped)
            continue;
        B.off.store(0);
        B.skel.store(0);
        B.owner.store(0);
        B.ped = 0;
    }
}
// ---- The game's own list of hides on a person. ENTITY::SET_ENTITY_VISIBLE on a person (game code 0x3C259A0) files
// {script id, reason 0x48391b87} in list 3 of the person's visibility part (0x51CCAF0), and a show takes back only the
// entry of the script that shows (see cur_script_key). A hide filed under a script that no longer runs the mod (left by
// an older build: log 12-08 22:57-23:00, Jason unseen after a reload too) is taken back with the game's own routine
// 0x19D0A70 (part + 0x10, list, entry) - the one every show ends in.
const Site S_VIS_PART{0x051CCAF0, {0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x8B, 0x15, 0xAB, 0xEC, 0x77, 0x05, 0x8B, 0x82, 0x48}};
const Site S_VIS_TAKE{0x019D0A70, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x48}};
constexpr uint32_t VIS_REASON_SCRIPT = 0x48391b87u;
uintptr_t vis_part(uintptr_t ent)
{
    static int ok = -1;
    if (ok < 0)
        ok = site_ok(S_VIS_PART) && site_ok(S_VIS_TAKE) ? 1 : 0;
    uint8_t type = 0;
    if (!ok || ent < 0x10000 || !rd(ent + 0x30, type) || type != 3)  // 3: a person
        return 0;
    return call_getter(g_base + S_VIS_PART.rva, ent);
}
struct VisEntry {
    int list;
    uint32_t id, reason;
};
void wd_close_player(const CcDoll& d);
std::vector<Item> wd_close_list(const CcDoll& d);  // wear_ui.inc (note 7i): the copy's list at the close
std::vector<VisEntry> vis_entries(uintptr_t part, int list_from, int list_to)
{
    std::vector<VisEntry> out;
    for (int k = list_from; k <= list_to && part; ++k) {
        const uintptr_t set = part + 0x10 + size_t(k) * 16 + 8;  // {u32 groups, u32 entries, groups*}: 16 marks + 16 entries of 8 bytes each
        uint32_t n = 0;
        uintptr_t groups = 0;
        if (!rd(set, n) || !rd(set + 8, groups) || n == 0 || n > 64 || (n & (n - 1)) || groups < 0x10000)
            continue;
        for (uint32_t g = 0; g < n; ++g) {
            uint8_t grp[0x90];
            if (!safe_read(groups + size_t(g) * 0x90, grp, sizeof grp))
                break;
            for (int s = 0; s < 16; ++s) {
                if (grp[s] >= 0x80)  // empty or taken back
                    continue;
                VisEntry e{k, 0, 0};
                memcpy(&e.id, grp + 0x10 + s * 8, 4);
                memcpy(&e.reason, grp + 0x14 + s * 8, 4);
                if (e.id || e.reason)
                    out.push_back(e);
            }
        }
    }
    return out;
}
bool vis_take(uintptr_t part, int list, uint32_t id, uint32_t reason)
{
    const uint64_t key = uint64_t(reason) << 32 | id;
    __try {
        reinterpret_cast<void (*)(uintptr_t, int, uint64_t)>(g_base + S_VIS_TAKE.rva)(part + 0x10, list, key);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// Writes the game's hides on the played character to the log and takes back every script hide (list 3) - only while
// the editor is closed and no cutscene plays. Returns how many were taken back (-1: the list cannot be read).
int cc_vis_untangle(const char* why, bool take = true)
{
    const auto me = real_player_ped();
    const uintptr_t part = vis_part(real_player_ptr());
    if (!part || !me.valid()) {
        logf("stand-in: the game's list of hides on him cannot be read (%s)", why);
        return -1;
    }
    const auto es = vis_entries(part, 0, 5);
    std::string l;
    for (const auto& e : es) {
        char b[64];
        snprintf(b, sizeof b, " [list %d: script %u, reason %08x]", e.list, e.id, e.reason);
        l += b;
    }
    vise::NativeCall cs{};
    const bool cut = call(0x5729033625EDA6F2ULL, cs) && cs.return_bool();  // _IS_CUTSCENE_PLAYING
    const int b1 = cc_q(0x805BFB3500369134ULL, me), b2 = cc_q(0x1880CDE50DEC38DBULL, me);
    int n = 0;
    if (take && !g_cc.open && !cut)
        for (const auto& e : es)
            if (e.list == 3 && e.reason == VIS_REASON_SCRIPT && vis_take(part, 3, e.id, e.reason))
                ++n;
    logf("stand-in: the game's hides on him (%s):%s - %d script hides taken back%s; visible %d -> %d, by scripts %d -> %d", why,
         l.empty() ? " none" : l.c_str(), n, !take ? " (only read)" : g_cc.open ? " (the editor is open: none)" : cut ? " (a cutscene plays: none)" : "", b1,
         cc_q(0x805BFB3500369134ULL, me), b2, cc_q(0x1880CDE50DEC38DBULL, me));
    return n;
}
// SMOOTH (a), owner 12-11 13:55 - the close hold (ch_*, further down, after the wardrobe)
bool ch_hold();
void ch_tick();
void ch_left(const CcDoll& d, bool relook, bool gone);
double g_unfz_at = -1;  // > 0: the check is due then
int g_unfz_step = 0;
// Act only on the SAME real player that stood there at the open, only when he was free (0) at the
// open and reads frozen 1 now; FREEZE 0 only (no collision write: its prior state is not known). Anything else: log, no write.
vise::NativeHandle g_unfz_h{};
int g_unfz_open_fz = -1;  // his frozen bit at the open (-1 unread)
static bool unfz_same(const vise::NativeHandle& a, const vise::NativeHandle& b) { return a.lo == b.lo && a.hi == b.hi; }
void cc_unfreeze_mark_open()
{
    g_unfz_h = real_player_ped();
    g_unfz_open_fz = exists(g_unfz_h) ? cc_q(0xA848BFF0F7C2B682ULL, g_unfz_h) : -1;
    g_unfz_at = -1;
    logf("close unfreeze: at the open the played one %llx:%llx frozen %d", static_cast<unsigned long long>(g_unfz_h.lo),
         static_cast<unsigned long long>(g_unfz_h.hi), g_unfz_open_fz);
}
bool cc_unfreeze_now(const char* why)  // true = FREEZE 0 sent
{
    const vise::NativeHandle me = real_player_ped();
    if (!exists(me) || !unfz_same(me, g_unfz_h)) {
        logf("close unfreeze: %s - the played one is not the one from the open (%llx:%llx now) - nothing sent", why,
             static_cast<unsigned long long>(me.lo), static_cast<unsigned long long>(me.hi));
        return false;
    }
    const int fz = cc_q(0xA848BFF0F7C2B682ULL, me);
    if (fz != 1 || g_unfz_open_fz != 0) {
        logf("close unfreeze: %s - frozen %d now, %d at the open - nothing sent", why, fz, g_unfz_open_fz);
        return false;
    }
    ent_call(nat::FREEZE_ENTITY_POSITION, me, 0);
    logf("close unfreeze: %s - the played one was free at the open and is frozen now; FREEZE 0 sent (collision untouched)", why);
    return true;
}
void cc_unfreeze_tick()
{
    if (g_unfz_at < 0 || g_now < g_unfz_at || g_cc.open) {
        if (g_cc.open)
            g_unfz_at = -1;
        return;
    }
    const vise::NativeHandle me = real_player_ped();
    if (!exists(me) || !unfz_same(me, g_unfz_h)) {
        logf("close unfreeze: check after the close - the played one changed, retry dropped");
        g_unfz_at = -1;
        return;
    }
    const int fz = cc_q(0xA848BFF0F7C2B682ULL, me);
    if (fz == 1 && g_unfz_step < 3) {
        ++g_unfz_step;
        if (cc_unfreeze_now("1 s after the close he is still frozen")) {
            g_unfz_at = g_now + 1.0;
            return;
        }
    }
    logf("close unfreeze: check %.1f s after the close - frozen %d%s", 1.0 * g_unfz_step + 1.0, fz, fz == 1 ? " (STILL FROZEN - left as it is)" : " (free)");
    g_unfz_at = -1;
}
void cc_doll_tick()
{
    CcDoll& d = g_doll;
    static bool hid = false;
    ch_tick();
    cc_unfreeze_tick();
    {  // the played character is not in the picture while the editor shows the copy in his place
        static double again = 0, need_until = 0, need_from = 0, ask_at = 0;
        if (g_show_until < 0)  // after a start: shown for certain (a load while he was hidden must not leave him so)
            g_show_until = g_now + 4.0, need_until = g_now + 60.0, need_from = g_now;
        // (also while a copy is being made again for another look - hinted: the played one stays out of the picture in between)
        // SMOOTH: ... and after the close for as long as the close hold says (ch_hold: what the close puts on him is not
        // on yet) - only the hide that already stands is kept, none is filed for it
        const bool want_hide = (g_cc.open && d.up == 0 && ((d.st == CcDoll::On && (g_subj.on || g_pe.on)) || (d.hinted && d.want && d.st != CcDoll::On))) ||
                               (ch_hold() && hid && !g_cc.open);
        if (want_hide != hid && !want_hide)
            g_show_until = g_now + 3.0, need_until = g_now + 60.0, need_from = g_now;
        // ... and until the game says he is drawn again (up to a minute): while a copy of him still stands in the world
        // the game keeps him hidden, and show calls that stopped after 3 s left him hidden for good once it was gone
        // (log 12-09 21:52 and 22:15).
        if (!want_hide && need_until > 0 && g_now >= ask_at) {
            ask_at = g_now + 0.25;
            const auto me = real_player_ped();
            if (me.valid() && exists(me)) {
                const int vis = cc_q(0x805BFB3500369134ULL, me), vs = cc_q(0x1880CDE50DEC38DBULL, me);  // IS_ENTITY_VISIBLE, _TO_SCRIPT
                if (vis == 1 && vs == 1) {
                    if (g_now - need_from > 3.5)
                        logf("stand-in: the played character is drawn again %.1f s after the editor let him go", g_now - need_from);
                    need_until = 0;
                } else if (g_now >= need_until) {
                    logf("stand-in: the played character is still not drawn a minute after the editor let him go (visible %d, by scripts %d) - 'dbg who' lists what is in the world",
                         vis, vs);
                    need_until = 0;
                } else if (g_now >= g_show_until)
                    g_show_until = g_now + 0.5;  // still hidden: the show calls go on
            }
        }
        // The game keeps a person's hide as one request per asking script and a show only takes back the request of
        // the script that shows (see cur_script_key). The editor used to hide him from whichever script ran its tick
        // and show him from others, so a hide left under a script that seldom runs the mod kept him unseen for
        // seconds to minutes after F5 (log 12-08: up to 170 s). Now his hide is filed from one script only - the
        // copy's own, which runs the mod about 40 times a second - and taken back from that same script.
        static bool filed = false;      // a hide of ours stands in the game's list
        static uint32_t key = 0;        // the script id it stands under
        static uintptr_t key_prog = 0;  // that script's program (for the log)
        static double unfile_from = -1;
        static bool wait_said = false;
        const uint32_t here = cur_script_key();
        if (want_hide) {
            unfile_from = -1;
            const bool from_here = d.owner ? in_owner_script(d.owner) : true;
            if (from_here && (!filed || (here == key && (key != 0 || in_owner_script(key_prog)))) && g_now >= again) {
                const auto me = real_player_ped();
                if (me.valid() && exists(me)) {
                    again = g_now + 0.5;  // said again now and then from the same script: the same request, nothing added
                    if (g_cc_hide_mode)
                        ent_call(nat::SET_ENTITY_VISIBLE_REAL, me, 0, 0);
                    ent_call(0x37B27ED0E86B4B03ULL, me, 0);
                    if (!filed) {
                        int slot = -1;
                        key_prog = current_program(slot);
                        filed = true, key = here;
                        logf("stand-in: the played character is hidden while the editor is open (filed under game script %p, script id %u; the copy's script %p; tls slot %d)",
                             reinterpret_cast<void*>(key_prog), key, reinterpret_cast<void*>(d.owner), g_tls_slot);
                    }
                }
            }
        } else if (filed) {
            if (unfile_from < 0)
                unfile_from = g_now, wait_said = false;
            // the script that filed the hide takes it back (with no script id to go by: the same game script)
            if (here == key && (key != 0 || in_owner_script(key_prog))) {
                const auto me = real_player_ped();
                if (me.valid() && exists(me)) {
                    ent_call(0x37B27ED0E86B4B03ULL, me, 1);
                    if (g_cc_hide_mode)
                        ent_call(nat::SET_ENTITY_VISIBLE_REAL, me, 1, 1);
                    vise::NativeCall nr{};
                    nr.push_handle(me);
                    call(0xB88626548BB4610BULL, nr);  // RESET_ENTITY_ALPHA
                    filed = false;
                    need_until = g_now + 60.0, need_from = unfile_from;  // still unseen after this: every script shows him (below)
                    logf("stand-in: the played character is shown again from the script that hid him (game script %p, script id %u, %.2f s after the editor let him go)",
                         reinterpret_cast<void*>(key_prog), key, g_now - unfile_from);
                }
            } else if (!wait_said && g_now - unfile_from > 3.0) {
                // that script has stopped running the mod: his hide is taken back with the game's own routine instead
                wait_said = true;
                logf("stand-in: the script that hid him (game script %p, script id %u) has not run the mod for 3 s - taken back from the game's list",
                     reinterpret_cast<void*>(key_prog), key);
                cc_vis_untangle("the script that hid him stopped running the mod");
                filed = false;
                need_until = g_now + 60.0, need_from = unfile_from;
            }
        }
        // Shown from every script the mod runs in (as before): after a start (a hide left by an older build, filed
        // under any script), for 3 s after the editor lets him go, and for as long as he is still unseen after that.
        const bool showing = !want_hide && !filed && g_now < g_show_until;
        if (showing && g_now >= again) {
            const auto me = real_player_ped();
            if (me.valid() && exists(me)) {
                again = g_now + 0.1;
                ent_call(0x37B27ED0E86B4B03ULL, me, 1);
                vise::NativeCall nr{};
                nr.push_handle(me);
                call(0xB88626548BB4610BULL, nr);  // RESET_ENTITY_ALPHA
                vise::NativeCall na{};
                na.push_handle(me);
                na.push_i32(255);
                na.push_bool(false);
                call(0xE2618458F20896D4ULL, na);  // SET_ENTITY_ALPHA
            }
        }
        g_story_editor_hide = hid = filed;
        {  // Still unseen 3 s after the editor let him go (or after a start) with no hide of ours standing: the game's
           // list holds hides of scripts that no longer run the mod - taken back with the game's own routine, once.
            static double untangled = -1;
            if (!want_hide && !filed && need_until > 0 && g_now - need_from > 3.0 && untangled != need_from && !g_cc.open) {
                untangled = need_from;
                const auto me = real_player_ped();
                if (me.valid() && exists(me) && cc_q(0x805BFB3500369134ULL, me) != 1)
                    cc_vis_untangle("still unseen 3 s after the editor let him go or the mod started");
            }
            // ... and 6 s after the played character changed (a switch: the game's own switch fade is over by then and
            // nothing is shown before that, so the fade is left alone): a hide left on that body comes off then.
            static uint32_t who_seen = 0;
            static double switch_check = -1;
            if (g_who_played != who_seen) {
                if (who_seen != 0)
                    switch_check = g_now + 6.0;
                who_seen = g_who_played;
            }
            if (switch_check > 0 && g_now >= switch_check && !g_cc.open) {
                switch_check = -1;
                const auto me = real_player_ped();
                if (me.valid() && exists(me) && cc_q(0x805BFB3500369134ULL, me) != 1)
                    cc_vis_untangle("still unseen 6 s after the played character changed");
            }
        }
    }
    if (d.st == CcDoll::Off) {
        if (!d.want || !g_cc.open)
            return;
        d.who = d.want_who;
        d.st = CcDoll::Ask, d.at = g_now, d.said = false;
        d.pre = 0, d.look = 0;  // whose body it is made of: decided anew (a try that failed leaves the copy's fields as they were)
        d.look_put = false, d.look_items.clear();
    }
    if (d.st == CcDoll::Ask) {
        if (!d.want || !g_cc.open) {
            d.st = CcDoll::Off;
            return;
        }
        // Whose body the copy is (cc_look_body): decided once, before the copy is asked for.
        if (d.pre == 0) {
            d.pre = 2;
            if (!d.model && d.who == PERSCHAR_JASON) {
                uint64_t lk = 0;
                if (g_ol.who == d.who && g_who_played == d.who && !g_subj.on) {  // he is the one played: his look machine knows
                    if (ol_busy() && !g_ol.read_only && g_now - d.at < 8.0) {  // (not for "Read everyone": that puts nothing on him)
                        d.pre = 0;
                        return;  // it is at work on him: what it leaves decides, and the copy takes after him then
                    }
                    lk = cc_doll_look_want(d.who, 0, true);
                } else if (d.hinted)
                    lk = cc_look_body(d.who, d.hint);  // he is not the one played: as his look machine had it on the copy before this one
                if (lk && lk != d.look_no) {
                    PersonRead pr;
                    std::string why;
                    if (person_load(lk, pr, &why) && pr.items.size() >= 3)  // adults only: their record, checked again now
                        d.look = lk, d.pre = 1, d.look_items = pr.items;
                    else {
                        d.look_no = lk;
                        logf("stand-in: the person whose look he wears (model %016llx) has no record that passes the adult check (%s) - the copy is his own body",
                             static_cast<unsigned long long>(lk), why.empty() ? "none on file" : why.c_str());
                    }
                }
            } else if (!d.model && d.who == PERSCHAR_LUCIA) {
                // a man's look that is still being put together (the game just started, or he was just picked): what it
                // becomes decides, and the copy is made then (a woman's look goes onto her own copy as ever: no wait)
                if (g_cfg.enabled && g_stage != Stage::Broken && (g_stage != Stage::Ready || g_src_active != g_cfg.src_model) &&
                    cc_look_body(d.who, g_cfg.src_model ? g_cfg.src_model : DEFAULT_SOURCE_MODEL) && g_now - d.at < 8.0) {
                    d.pre = 0;
                    return;
                }
                const uint64_t lk = cc_doll_look_want(d.who, 0, true);
                if (lk && lk != d.look_no) {
                    PersonRead pr;
                    std::string why;
                    if (person_load(lk, pr, &why) && pr.items.size() >= 3)  // adults only: their record, checked again now
                        d.look = lk, d.pre = 1, d.look_items = pr.items;
                    else {
                        d.look_no = lk;
                        logf("stand-in: the person whose look she wears (model %016llx) has no record that passes the adult check (%s) - the copy is her own body",
                             static_cast<unsigned long long>(lk), why.empty() ? "none on file" : why.c_str());
                    }
                }
            }
            d.at = g_now;  // (the wait above is over: the times below count from here)
        }
        if (d.pre == 1) {  // her model comes into memory first (as bodyswap.inc does)
            request_model(d.look);
            if (model_loaded(d.look))
                d.pre = 2, d.at = g_now;
            else if (g_now - d.at > 10.0) {
                logf("stand-in: the model of the person whose look is on (%016llx) did not load in 10 s - the copy is the character's own body", static_cast<unsigned long long>(d.look));
                d.look_no = d.look, d.look = 0, d.pre = 2, d.at = g_now;
                d.look_items.clear();
            } else
                return;
        }
        const uintptr_t me = real_player_ptr();
        if (!me)
            return;
        vise::Vec3 pos = coords_of(entity_guid(me));
        if (pos.x == 0 && pos.y == 0 && pos.z == 0)
            return;
        pos.z += d.up;
        if (d.up == 0) {  // in the played character's own place (who is hidden while the editor is open); beside a car when he sits in one
            vise::NativeCall nc{};
            nc.push_handle(real_player_ped());
            if (call(0xE2DA35F466854298ULL, nc) && nc.return_bool())  // IS_PED_IN_ANY_VEHICLE
                pos.x += 3.f, pos.z += 0.5f;
            pos.z -= 1.f;  // a copy is set down a metre above the place asked for (log 12-09: asked 2.9, stood at 3.9)
        }
        d.mirror.clear();
        d.worn.clear();
        d.mir_ok = false;
        d.crossed = false;
        if (d.who && d.who == g_npc.who)
            d.mirror = g_npc.worn;  // the person as they looked when picked
        else if (d.who && d.who == g_who_played && !g_subj.on && !d.look) {
            // What the played one wears now goes onto their stand-in. Lucia too (12-11, owner 04:08 "right now the menu and
            // the real character are different"): her copy was left in the clothes the game gives a fresh copy, with her
            // set over them, while the played Lucia wears the clothes the game's save holds under the same set. Her look
            // step waits until the copy wears what she wears (cc_doll_mirroring), then puts her look on it as on her.
            d.mirror = capture(player_ped());
            if (story_body::foreign_anatomy(d.who, d.mirror)) {
                d.crossed = true;
                d.mirror.clear();
                logf("stand-in: skipped cross-character outfit for %08x; keeping preview separate", d.who);
            }
            d.mirror_retry = false;
            d.mirror_owners.clear();
            for (const auto& piece : d.mirror)
                if (const auto owner = outfit_owner(piece.h); owner &&
                    std::find(d.mirror_owners.begin(), d.mirror_owners.end(), owner) == d.mirror_owners.end())
                    d.mirror_owners.push_back(owner);
            mirror_loading(d);  // overlap streaming with spawning the preview
            if (!d.crossed && d.who == PERSCHAR_JASON) {
                // The game adds or hides some pieces on a dressed body. Compare
                // readback to readback as well as to the reconstructed request.
                auto request = d.mirror;
                if (ol_naked_fill(request)) {
                    d.worn = std::move(d.mirror);
                    d.mirror = std::move(request);
                    if (!d.said)
                        logf("stand-in: Jason wears %zu pieces, requesting %zu from his look", d.worn.size(), d.mirror.size());
                    d.said = true;
                }
            }
        }
        const uint64_t model = d.made_of();
        const std::string why = (prog_frequent() || g_now - d.at > 2.0) ? spawn_ped(model, pos, 0.f, d.task) : std::string("waiting for a busy script");
        if (why.empty()) {
            logf("stand-in: asked for a copy (model %016llx) at %.1f %.1f %.1f", (unsigned long long)model, pos.x, pos.y, pos.z);
            d.st = CcDoll::Wait;
        } else if (g_now - d.at > 20.0) {
            logf("stand-in: no game script could make the copy in 20 s (%s)", why.c_str());
            d.want = false, d.st = CcDoll::Off;
        }
        return;
    }
    if (d.st == CcDoll::Wait) {
        vise::NativeHandle h{};
        const int r = spawn_poll(d.task, h, 15.0);
        if (r == 0)
            return;
        if (r < 0 || !exists(h)) {
            logf("stand-in: the copy was refused or timed out (answer %d, handle %llx %llx)", r, (unsigned long long)h.lo, (unsigned long long)h.hi);
            if (g_cc.open && !g_subj.on && !g_pe.on)
                g_cc_note = g_cc_who == PERSCHAR_JASON ? "Preview unavailable. You are editing Jason directly." :
                            g_cc_who == PERSCHAR_LUCIA ? "Preview unavailable. You are editing Lucia directly." :
                            "Preview unavailable. Try again in free roam.";
            d.want = false, d.st = CcDoll::Off;
            return;
        }
        d.h = h, d.owner = d.task.prog, d.at = g_now, d.st = CcDoll::Setup;
        cc_env_sync(d.h, d.owner, d.made_of());
        logf("stand-in: the copy is in after %.2f s (game script %p)", g_now - d.task.started, reinterpret_cast<void*>(d.owner));
        return;
    }
    if (!in_owner_script(d.owner))  // it can only be touched from the script that made it
        return;
    if (d.st == CcDoll::Setup) {
        if (!exists(d.h)) {
            logf("stand-in: the copy disappeared");
            d = CcDoll{};
            return;
        }
        ent_call(nat::FREEZE_ENTITY_POSITION, d.h, 1);
        if (d.model && g_npc.model == d.model && !g_npc.checked) {  // someone never read: adults only, checked here, fail-closed
            const uintptr_t cp = ped_ptr_by_handle(d.h);
            std::string why = "the copy could not be read";
            const auto worn = capture(d.h);
            if (!cp || worn.empty() || !src_adult(worn, cp, d.model, why)) {
                if (g_now - d.at < 3.0)
                    return;  // its pieces may still be loading
                logf("person edit: %s is refused - %s", g_npc.label.c_str(), why.c_str());
                const vise::NativeHandle was_h = d.h;
                const uintptr_t was_p = ped_ptr_by_handle(d.h);
                delete_ped(d.h);
                cc_orphan_add(was_h, d.owner, d.model, 0.5, true, was_p);  // looked at again: still there -> deleted again from its script
                cc_env_sync({}, 0, 0);
                const float up = d.up;
                d = CcDoll{};
                d.up = up;
                g_npc = CcNpc{};
                g_cc_note = "That person cannot be edited: adults only.";
                d.want_who = g_subj.real_who ? g_subj.real_who : g_who_played;  // back to the one you play
                d.want = g_ccam_doll_auto;
                return;
            }
            g_npc.checked = true, g_npc.worn = worn;
            logf("person edit: %s passed the adult check on the copy (%zu pieces)", g_npc.label.c_str(), worn.size());
        }
        ent_call(nat::SET_ENTITY_INVINCIBLE, d.h, 1);
        ent_call(nat::SET_ENTITY_COMPLETELY_DISABLE_COL, d.h, 0, 1);
        if (d.look && !d.model && d.who)  // the body of a look's own person: shown once it wears that look (On, below)
            d.veiled = true, d.veil_at = g_now, d.dressed_at = 0;
        else
            ent_call(0x37B27ED0E86B4B03ULL, d.h, 1);  // SET_ENTITY_VISIBLE: a ped made this way arrives invisible
        const vise::Vec3 c = coords_of(d.h);
        d.ptr = ped_ptr_by_handle(d.h);
        if (d.ptr)
            g_editor_peds[d.ptr] = 0;  // the editor's own: never one of Lucia's copies in the world
        cc_made_note(d.ptr, d.owner, d.made_of());
        logf("stand-in: standing still at %.1f %.1f %.1f (%s)", c.x, c.y, c.z, d.ptr ? "found among the people in the world" : "NOT found among the people in the world");
        d.st = CcDoll::On, d.ptr_next = g_now + 0.25;
        wd_copy_reset();  // a new copy: its wardrobe from the start
        if (d.ptr && d.who && d.model && d.model == g_npc.model && d.who == g_npc.who) {
            // a person of the world: their own mode (pe_*). The one you play stays the played character: nothing of his
            // (files, look, size, body) is switched to the person and back.
            {  // what a fresh copy of their model wears: their own look when what they wore is not their own body
                const auto fresh = capture(d.h);
                g_npc.fresh = fresh.size() >= 3 ? fresh : std::vector<Item>{};
                g_npc.fresh_kit = equipped_outfit(d.h);
                logf("person edit: a fresh copy of %s wears %zu pieces (outfit %08x)%s", g_npc.label.c_str(), fresh.size(), g_npc.fresh_kit,
                     npc_worn_foreign() ? " - what they wore is not their own body: their own look is the fresh copy's" : "");
            }
            if (g_cc_dirty)
                cc_save();
            pe_begin();
            g_ccam.held = false;
            if (!d.mirror.empty() && !npc_worn_foreign())
                d.mir = 1;  // the person's own pieces go onto the copy (not what is left of someone's look)
            g_cc.page = P_BODY, g_cc.sel = 0, g_cc.top = 0;
            g_cc_note = g_pe.label + ": preview only. Closing discards the preview. Apply to all updates matching NPCs.";
        } else if (d.ptr && d.who) {
            // F5 can open before the player has a verified base. Keep this
            // untouched copy's defaults local to this preview, before mirroring.
            std::vector<std::pair<uint32_t, float>> preview;
            if ((d.who == PERSCHAR_JASON || d.who == PERSCHAR_LUCIA) && !d.model && !d.look) {
                const auto fresh = capture(d.h);
                orig_fresh(d.who, fresh);
                if (d.who == PERSCHAR_JASON) ol_base_take(fresh);
                if (g_cfg.shape && g_shape_ok && story_body::own(d.who, story_body::inspect(fresh))) {
                    preview = read_body(d.ptr);
                    if (!valid_story_controls(preview)) preview.clear();
                }
            }
            if (g_cc_dirty)
                cc_save();  // the played character's choices, to their own file
            const uint32_t real = g_subj.real_who ? g_subj.real_who : g_who_played;
            g_subj = Subj{};
            g_subj.preview_defaults = std::move(preview);
            g_subj.on = true, g_subj.tick = true, g_subj.ptr = d.ptr, g_subj.owner = d.owner, g_subj.h = d.h, g_subj.who = d.who, g_subj.real_who = real, g_subj.seen = g_now;
            g_subj.since = g_now;
            g_subj.cross = d.look != 0;  // the body of the look's own person: nothing of his own body goes onto it
            if (d.look)
                logf("stand-in: %s wears a look of the other sex - the copy is a body of the look's own person (model %016llx), as %s is played in the world",
                     d.who == PERSCHAR_JASON ? "he" : "she", static_cast<unsigned long long>(d.look), d.who == PERSCHAR_JASON ? "he" : "she");
            if (!d.hinted)  // (a copy made again for another look goes on with the same visit: what was picked and changed still counts at the close)
            {
                // A direct pick for this lead can precede the copy's arrival.
                if (!g_cc.open || d.who != real || real != g_game_open_who || real != g_cc_who)
                    g_wd_changed_in_subj = false;
                g_ol_picked_in_subj = false;
            }
            g_next = g_now;
            g_ccam.held = false;
            if (!d.mirror.empty()) {
                d.mir = 1;
                if (d.who != PERSCHAR_LUCIA)
                    g_ol.next = g_now + 6.0;  // his look machine waits until the copy wears what he wears
            } else if (d.who == PERSCHAR_JASON)
                g_ol_kick = true;  // a look he wears is put on the copy
            logf("stand-in: the editor now works on the copy as character %08x (played: %08x)", d.who, real);
            // From here on the copy is that character: their own file at once. The rest of this pass (the sliders, the
            // face, the wardrobe keeper, his look machine) used to work with the choices of the one before.
            if (g_who_played != d.who) {
                g_who_played = d.who;
                cc_who_sync();
            }
        }
        return;
    }
    if (d.st == CcDoll::On) {
        const bool gone = !exists(d.h);
        if (!gone && d.mir == 1 && !(d.mirror_retry && g_cc.open && mirror_loading(d))) {
            d.coll = coll_new();
            int refused = 0;
            std::string ref;
            if (coll_valid(d.coll)) {
                insert_items(d.coll, d.mirror, &refused, &ref);
                if (refused && !d.mirror_retry && !d.mirror_owners.empty() && mirror_loading(d)) {
                    coll_release(d.coll);
                    d.coll = 0xFFFFFFFF;
                    d.mirror_retry = true;
                    logf("stand-in: waiting for the owner of a streamed outfit before retrying the mirror");
                    return;
                }
            }
            if (!coll_valid(d.coll) || refused > 0) {
                logf("stand-in: the game refused %d of the %zu pieces he wears (%s) - the copy keeps its own clothes", refused, d.mirror.size(), ref.c_str());
                if (coll_valid(d.coll))
                    coll_release(d.coll);
                d.coll = 0xFFFFFFFF, d.mir = 0;
                if (!g_pe.on)  // his look machine is his own: a person's copy never touches it
                    g_ol_kick = d.who == PERSCHAR_JASON, g_ol.next = 0;
            } else {
                internal_request(d.coll);
                d.req = coll_request_id(d.coll);
                d.mir = 2, d.mir_at = g_now;
            }
        } else if (!gone && d.mir == 2) {
            if (request_loaded(d.req)) {
                const bool ok = apply_request(d.h, d.req);
                logf("stand-in: requested %zu pieces for the copy, accepted=%d after %.2f s", d.mirror.size(), ok, g_now - d.mir_at);
                coll_release(d.coll);
                d.coll = 0xFFFFFFFF;
                d.mir = ok && !g_pe.on ? 3 : 0;
                d.mir_at = g_now;
                if (!g_pe.on)
                    g_ol.next = g_now + 1.5;
            } else if (g_now - d.mir_at > 10.0) {
                logf("stand-in: the played character's pieces did not load in 10 s - the copy keeps its own clothes");
                coll_release(d.coll);
                d.coll = 0xFFFFFFFF, d.mir = 0;
                if (!g_pe.on)
                    g_ol_kick = d.who == PERSCHAR_JASON, g_ol.next = 0;
            }
        } else if (!gone && d.mir == 3) {
            // Acceptance can precede the visible outfit by several ticks. Both
            // the look and the wardrobe must wait before learning a base.
            const bool superseded = !g_cc.open || !d.want;
            const double elapsed = g_now - d.mir_at;
            const auto copy = superseded ? std::vector<Item>{} : capture(d.h);
            const bool seen = !copy.empty() && (wd_exact_same(copy, d.mirror) ||
                                                (!d.worn.empty() && wd_exact_same(copy, d.worn)));
            if (seen || superseded || elapsed >= 1.5) {
                d.mir_ok = seen;
                d.mir = 0;
                g_next = g_now;
                logf("stand-in: mirror %s after %.2f s", seen ? "confirmed" : superseded ? "superseded" : "unconfirmed", elapsed);
            }
        }
        if (!gone)
            wd_copy_tick(d);  // what is picked in the wardrobe goes on at once
        if (!gone && d.veiled) {
            // The body of a look's own person, still unseen. Jason's is dressed by his look machine, which has taken
            // the copy up (g_ol_kick) and is at rest again: with the look just put on (fresh), or with a picture of the
            // copy that needed nothing put on - a copy that came wearing the look is shown at once. Lucia's is dressed
            // by the wardrobe, which notes when his record went on. After a put-on the pieces show first (0.3 s, and
            // not in the middle of the wardrobe's own put-on). After 2.5 s it is shown whatever it wears.
            bool now = false;
            if (!d.dressed_at && d.who == PERSCHAR_JASON && !g_ol_kick && g_ol.who == d.who && g_ol.st == OlState::On) {
                if (g_ol.fresh)
                    d.dressed_at = g_now;
                else if (g_ol.settled.size() > 1 || (g_ol.settled.size() == 1 && g_ol.settled[0].h != 1u))
                    now = true;
            }
            const bool late = g_now - d.veil_at > 2.5;
            if (now || (d.dressed_at > 0 && g_now - d.dressed_at > 0.3 && !wd_copy_asking()) || late) {
                ent_call(0x37B27ED0E86B4B03ULL, d.h, 1);  // SET_ENTITY_VISIBLE
                d.veiled = false;
                if (late && !now && !d.dressed_at)
                    logf("stand-in: the copy is shown after 2.5 s though the look is not on it yet");
            }
        }
        if (!gone && g_now >= d.ptr_next) {
            d.ptr_next = g_now + 0.25;
            d.ptr = ped_ptr_by_handle(d.h);
            if (d.ptr)
                g_editor_peds[d.ptr] = 0;
            cc_made_note(d.ptr, d.owner, d.made_of());
            if (g_subj.on)
                g_subj.ptr = d.ptr;
        }
        // A look of the other sex came or went, or it is another person's now: the copy is made again of the right body
        // (cc_doll_look_want), with the editor staying open. At most four times in 20 s, then not for two minutes: whatever
        // happens, it never goes back and forth.
        bool relook = false;
        uint64_t look_to = d.look;
        if (!gone && d.ptr && d.want && g_cc.open && g_subj.on && !g_pe.on && !d.model && (d.who == PERSCHAR_JASON || d.who == PERSCHAR_LUCIA) &&
            d.want_who == d.who && d.mir == 0) {
            static double first = -1e9;
            static int made = 0;
            look_to = cc_doll_look_want(d.who, d.look, g_subj.real_who == d.who);
            if (look_to != d.look && (!look_to || look_to != d.look_no)) {
                if (g_now - first > (made > 4 ? 120.0 : 20.0))
                    first = g_now, made = 0;
                if (made < 5)
                    ++made;
                if (made <= 4)
                    relook = true;
                else if (made == 5) {
                    made = 6;
                    logf("stand-in: the copy was made again for another look four times in 20 s - it stays as it is for two minutes");
                }
            }
        }
        // Two people of the same model share a who key, but each selection starts a new preview.
        if (!d.want || !g_cc.open || gone || !d.ptr || (d.who && !g_subj.on && !g_pe.on) || g_pe.session < 0 || d.want_who != d.who || relook) {
            editor_pose::stop();
            su_prev_back("the copy leaves");  // shop-ui (review): given back while its owner is still in place, before anything is saved
            if (g_pe.on) {  // Closing F5 or changing character never commits a draft to the world.
                if (g_pe.dirty)
                    logf("person edit: discarded preview of %s; saved world edits unchanged", g_pe.label.c_str());
                if (coll_valid(g_pe.look_coll))
                    coll_release(g_pe.look_coll);
                // the look's person (or theirs) with their outfit stays asked for: the people of the world who now wear
                // those pieces would lose them a moment after the copy is gone (12-09)
                hold_adopt(g_pe.look ? g_pe.look : g_pe.model, g_pe.word, g_pe.mid, g_pe.oid);
                hl_drop(d.ptr);
                logf("person edit: %s leaves the editor%s", g_pe.label.c_str(), g_pe.saved ? " - their change is on everyone of them in the world" : "");
                g_pe = PeSession{};
            }
            if (g_subj.on) {
                if (g_cc_dirty)
                    cc_save();  // the stand-in's character, to their own file
                const uint32_t real = g_subj.real_who;
                // Lucia or Jason: the one in the world follows (body and size; the pieces only of the one not played -
                // the played one's pieces belong to his look machine, and reading them back off a copy loses some)
                // (the body of a look's own person is not his: of such a copy only the pieces, and only for the one not played)
                // (a copy that is only made again for another look: no pieces - what it wears is on its way out, and the
                // copy the visit ends on is the one that counts)
                // (a copy that leaves before the character's body is on it: its body is still the model's own - what
                // was kept of their body before stays, and so do the pieces: it is not dressed either)
                if (!gone && d.ptr && g_cc_who == g_subj.who && !(g_subj.cross && (g_subj.who == real || relook))) {
                    const bool body = subj_body_ready();
                    if (!body && !g_subj.cross)
                        logf("world copy: the copy of %s leaves %.1f s after it came, before their body was on it - the body kept for the one in the world stays as it was",
                             g_subj.who == PERSCHAR_JASON ? "Jason" : "Lucia", g_now - g_subj.since);
                    if (!d.crossed)
                        wself_snapshot(g_subj.who, d.ptr, g_subj.who == real || relook || !subj_pieces_ready() ? vise::NativeHandle{} : d.h, true, body);
                }
                if (relook && g_ol.who == d.who) {  // the copy is made again and the editor stays open: nothing closes
                    if (look_to) {
                        // to the body of the look's own person: his look machine rests until that copy stands - it must not
                        // start on the played one in between (the look reaches him at the close, as ever)
                        if (g_ol.st == OlState::On)
                            g_ol.next = g_now + 8.0;
                    } else if (g_subj.who == real && ol_busy()) {
                        // to his own body while his look machine is at work (his own look back, or a look of his own sex):
                        // from here on it works on the played one himself, and with his set - nothing is left for the close
                        g_ol_picked_in_subj = false, g_ol_own_asked = false, g_wd_changed_in_subj = false;
                        if (g_ol.st == OlState::Back)
                            ol_drop(g_ol.coll);  // his own look was begun from what her body wears: put together anew from himself
                    }
                }
                if (!relook && !gone && d.ptr && g_subj.who == real && real == PERSCHAR_JASON && g_cc_who == real && g_ol.who == real) {
                    // The look chosen on the copy reaches him through his look machine, never as pieces read off the copy
                    // (such a read leaves the head out: that was "back to his own look and his head is gone").
                    if (g_ol.st == OlState::On) {
                        if (g_ol.model != g_ol_real_model || g_ol_picked_in_subj)
                            g_ol_kick_real = true;  // a person's look: put on him
                        if (g_ol_picked_in_subj)
                            g_ol_kick_force = true;  // picked in the editor (also the same one again): on him anew
                    } else if (g_ol.st == OlState::Off && (g_ol_own_asked || (g_ol_real_model && !g_ol_real_own.empty())))
                        g_ol_back_real = true;  // his own look: the person's look comes off him too (or his own goes on again)
                    g_ol_own_asked = false;
                }
                if (!relook && !gone && g_subj.who == real && g_cc_who == real && g_wd_changed_in_subj &&
                    g_game_open_who == real && (g_game_open_set != g_wear.kinds || g_game_open_tattoo_off != g_wear.tattoo_off ||
                                                g_game_open_fit != wd_hair_fitted() || full_look_edited())) {
                    // a changed set goes on the played one at once (12-09: it took ~30 s, until something else changed him)
                    commit_outfit(real);
                    g_wd_keep_kick = g_now;
                    if (real == PERSCHAR_JASON && g_ol.who == real && g_ol.st == OlState::On)
                        g_ol_kick_real = true;  // his look goes on again with the set laid over it
                    logf("wardrobe: the editor closed with a changed set - it goes on the played character now");
                }
                // Note 7i (12-11, the owner: "the menu isn't accurate to what you end up getting"): the played Lucia gets
                // the very pieces her copy wears at the close - the list read off the copy now, in one write
                // (wd_keep_tick), and the dress gate gives that list for the game's re-dress that follows (gt_body).
                if (!relook && !gone && !g_cc.open && d.ptr && real == PERSCHAR_LUCIA && g_subj.who == real && g_cc_who == real &&
                    !g_subj.cross && !g_pe.on && !game_layers(real) && !full_pending(real) && !shower_active(real))
                    wd_close_player(d);
                if (!relook)  // (made again for another look: what was picked and changed still counts at the close)
                    g_wd_changed_in_subj = false, g_ol_picked_in_subj = false;
                g_subj = Subj{};
                g_subj.real_who = real;
                g_next = g_now;
                g_ccam.held = false;
                // The played body is the one worked on again from this moment: its own character's file at once. Until
                // 12-10 the rest of this pass still took it for the copy's character - with the editor closed on Jason's
                // copy and Lucia played, the wardrobe keeper asked for his look and his set on her (wd_keep_tick).
                if (real && g_who_played != real) {
                    g_who_played = real;
                    cc_who_sync();
                }
            }
            if (coll_valid(d.coll))
                coll_release(d.coll);
            ch_left(d, relook, gone);  // SMOOTH: does the close put anything on the played one? Then he stays hidden until it is on
            g_doll_leaving = d.ptr;
            doll_forget(d.ptr);
            const vise::NativeHandle was_h = d.h;
            const uint64_t was_model = d.made_of();
            if (relook)
                logf("stand-in: the copy is made again - %s", look_to ? "a look of the other sex is on now: the body of the look's own person"
                                                                      : "no look of the other sex is on any more: the character's own body");
            delete_ped(d.h);
            logf("stand-in: %s", gone ? "the copy was already gone" : "the copy is deleted");
            wd_copy_reset();
            if (!gone)
                cc_orphan_add(was_h, d.owner, was_model, 0.5, true, d.ptr);  // looked at again: still there -> deleted again from its script
            g_cc_made_sweep_at = g_now + 1.0;  // and every other copy made in this load, a second later (note 7h)
            cc_env_sync({}, 0, 0);
            CcDoll n;
            n.want = d.want && g_cc.open && !gone && d.ptr, n.want_who = d.want_who, n.up = d.up, n.model = d.model;
            if (relook)  // the next copy: what it was made again for, and whom it could not be made of
                n.hinted = true, n.hint = look_to, n.look_no = d.look_no;
            d = n;
        }
    }
}
uintptr_t cc_doll_ptr()
{
    CcDoll& d = g_doll;
    return d.st == CcDoll::On ? d.ptr : 0;
}
bool cc_doll_unseen()
{
    return g_doll.veiled;
}
bool same_h(vise::NativeHandle a, vise::NativeHandle b);
uintptr_t cc_pose_target()
{
    const uintptr_t p = cc_doll_ptr();
    if (!g_cc.open || g_load_screen || !p || !g_doll.want || cc_doll_unseen() || g_pe.on ||
        !g_subj.on || g_subj.ptr != p || !same_h(g_subj.h,g_doll.h) || g_subj.who != g_cc_who)
        return 0;
    const auto real = real_player_ptr();
    return real && p != real && ped_ptr_by_handle(g_doll.h) == p ? p : 0;
}
// The look (or their own again) onto the person's copy, from inside its own script: their model and outfit first
// (the game refuses a person's pieces while nobody of that model is in memory), then the pieces.
void pe_look_step(CcDoll& d)
{
    PeSession& s = g_pe;
    if (s.look_apply == 1) {
        ol_word_drop(s.word);
        s.look_at = g_now;
        s.look_apply = 4;
        const uint64_t want_model = s.look ? s.look : s.model;  // the look's person, or theirs for their own look
        if (want_model && g_wear_ok) {
            const uint32_t mid = model_id_of(want_model);
            const auto outfits = model_outfits(want_model);
            IdOut oid{};
            if (mid != INVALID_MODEL_ID && !outfits.empty() && model_outfit_id(mid, outfits.front().first, oid)) {
                const uint16_t w = request_model_wearing(mid, oid);
                if (w & MODEL_REQUEST_INDEX_MASK) {
                    s.word = w, s.mid = mid, s.oid = oid;
                    s.look_apply = 3;
                }
            }
        }
        if (want_model)
            request_model(want_model);
        return;
    }
    if (s.look_apply == 3) {
        const bool in = model_outfit_loaded(s.mid, s.oid);
        if (!in && g_now - s.look_at < 8.0)
            return;
        logf("person edit: %s's model and outfit %s after %.2f s", s.look ? s.look_label.c_str() : s.label.c_str(), in ? "are in memory" : "did not load (the pieces are tried anyway)",
             g_now - s.look_at);
        s.look_apply = 4;
        return;
    }
    if (s.look_apply == 4) {
        const std::vector<Item>& items = s.look ? s.look_items : npc_own();
        if (items.empty()) {
            s.look_apply = 0;
            return;
        }
        const uint32_t c = coll_new();
        if (!coll_valid(c)) {
            if (g_now - s.look_at > 10.0) {
                s.look_apply = 0;
                g_cc_note = "The game had no room for that look just now: pick it again.";
            }
            return;
        }
        int bad = 0;
        std::string ref;
        insert_items(c, items, &bad, &ref);
        if (bad >= static_cast<int>(items.size()) || !internal_request(c)) {
            coll_release(c);
            s.look_apply = 0;
            logf("person edit: the game refused the look on %s (%d of %zu pieces refused)", s.label.c_str(), bad, items.size());
            g_cc_note = "The game refused that look on " + s.label + ".";
            return;
        }
        if (bad)
            logf("person edit: %d of %zu pieces of the look are refused on %s (%s)", bad, items.size(), s.label.c_str(), ref.c_str());
        s.look_coll = c, s.look_req = coll_request_id(c), s.look_at = g_now, s.look_apply = 2;
        return;
    }
    if (s.look_apply == 2) {
        if (request_loaded(s.look_req)) {
            const bool ok = apply_request(d.h, s.look_req);
            coll_release(s.look_coll);
            s.look_coll = 0xFFFFFFFF, s.look_apply = 0;
            s.fights.clear(), s.let_go.clear();
            logf("person edit: %s wears %s on the copy=%d after %.2f s", s.label.c_str(), s.look ? ("the look of " + s.look_label).c_str() : "their own look", ok, g_now - s.look_at);
        } else if (g_now - s.look_at > 15.0) {
            coll_release(s.look_coll);
            s.look_coll = 0xFFFFFFFF, s.look_apply = 0;
            logf("person edit: the look's pieces did not load in 15 s for %s", s.label.c_str());
            g_cc_note = "That look did not load: pick it again.";
        }
    }
}
// The person's copy, ten times a second: their own body read once (the base the sliders start from), then the
// sliders and the size written onto the copy - and onto nothing else.
void pe_tick()
{
    PeSession& s = g_pe;
    CcDoll& d = g_doll;
    if (!s.on || d.st != CcDoll::On || !d.ptr || d.mir != 0)
        return;
    // Pieces only from inside the copy's own script (an outfit call on our ped needs it); its body and size are
    // plain writes and go on every tick, so the sliders answer at once wherever the game ticks the mod.
    const bool own_script = in_owner_script(d.owner);
    if (own_script)
        ++s.owner_runs;
    if (g_now >= s.count_at) {
        if (s.count_at > 0 && (s.owner_runs < 20 || s.look_apply))
            logf("person edit: the copy's own script ran %d times in the last 5 s", s.owner_runs);
        s.owner_runs = 0, s.count_at = g_now + 5.0;
    }
    if (s.look && g_now - s.keep > 2.0) {  // the look's person stays asked for while the look is on the copy
        request_model(s.look);
        s.keep = g_now;
    }
    if (own_script && s.base_ok && s.look_apply)
        pe_look_step(d);
    if (g_now < s.next)
        return;
    s.next = g_now + 0.1;
    const uintptr_t p = d.ptr;
    if (!s.base_ok) {
        if (g_now - s.t0 < 0.6)
            return;  // their pieces (and with them their body controls) settle first
        std::vector<std::pair<uint32_t, float>> body = read_body(p);
        if (body.size() < 20 && g_now - s.t0 < 4.0)
            return;
        wchar_t fn[48];
        swprintf(fn, 48, L"modmee_shape_%08x.txt", s.who);
        std::vector<std::pair<uint32_t, float>> filed;
        if (FILE* f = _wfopen((g_dir / fn).c_str(), L"rb")) {
            unsigned id;
            float v;
            while (fscanf(f, "%x %f", &id, &v) == 2 && filed.size() < 2000)
                if (std::isfinite(v))
                    filed.emplace_back(id, v);
            fclose(f);
        }
        if (filed.size() >= 20)
            s.base = std::move(filed);  // the base their saved change was made against
        else if (body.size() >= 20) {
            s.base = body;
            if (FILE* f = _wfopen((g_dir / fn).c_str(), L"wb")) {
                for (const auto& [id, v] : s.base)
                    fprintf(f, "%08x %.6f\n", id, v);
                fclose(f);
            }
        }
        swprintf(fn, 48, L"modmee_size_%08x.txt", s.who);
        if (FILE* f = _wfopen((g_dir / fn).c_str(), L"rb")) {
            float v = 0;
            if (fscanf(f, "%f", &v) == 1 && v > 0.7f && v < 1.3f)
                s.own = v;
            fclose(f);
        }
        if (s.own <= 0) {
            float pm[16];
            if (safe_read(p + 0x40, pm, sizeof pm) && std::isfinite(pm[7]) && std::fabs(pm[7]) < 0.3f && std::fabs(pm[7] - pm[11]) < 1e-5f) {
                s.own = 1.f + pm[7];
                if (FILE* f = _wfopen((g_dir / fn).c_str(), L"wb")) {
                    fprintf(f, "%.5f\n", s.own);
                    fclose(f);
                }
            }
        }
        if (s.base.size() < 20 || s.own <= 0) {
            if (g_now - s.t0 > 6.0) {
                logf("person edit: %s - their body could not be read on the copy (%zu controls, size %.3f)", s.label.c_str(), s.base.size(), s.own);
                g_cc_note = s.label + "'s body could not be read: pick them again.";
                s.t0 = g_now;  // tried again, quietly
            }
            return;
        }
        for (const auto& [id, v] : s.base)
            s.base_of[id] = v;
        for (auto it = s.over.begin(); it != s.over.end();)  // a saved control this body does not have is dropped
            it = s.base_of.count(it->first) ? std::next(it) : s.over.erase(it);
        s.base_ok = true;
        logf("person edit: %s - %zu of their own body controls read on the copy, their own size %.3f", s.label.c_str(), s.base.size(), s.own);
    }
    const uintptr_t st = store_of(p);
    if (!st)
        return;
    const auto cur = read_body(p);
    auto now_of = [&](uint32_t id, float& out) {
        for (const auto& [i, v] : cur)
            if (i == id) {
                out = v;
                return true;
            }
        return false;
    };
    std::vector<std::pair<uint32_t, float>> wanted;  // the look's body controls, the sliders on top
    wanted.reserve(s.look_dofs.size() + s.over.size());
    if (s.look)
        for (const auto& [id, v] : s.look_dofs)
            if (!s.over.count(id) && s.base_of.count(id))
                wanted.emplace_back(id, v);
    for (const auto& [id, v] : s.over)
        wanted.emplace_back(id, v);
    for (const auto& [id, v] : wanted) {
        if (s.let_go.count(id))
            continue;
        float c = 0;
        if (!now_of(id, c) || std::fabs(c - v) <= 1e-4f)
            continue;
        auto& f = s.fights[id];
        if (g_now - f.t > 3.0)
            f = {0, g_now, c, 0};
        else if (std::fabs(c - f.gv) > 1e-4f)
            ++f.moved, f.gv = c;
        // the game's animation drives this one: holding it would twitch. nopoll N2: a value of the look (not a slider
        // the user set) whose game value keeps moving is let go after 8 set-backs, not 45
        if (++f.n > 45 || (!s.over.count(id) && f.n > 8 && f.moved >= 3)) {
            s.let_go.insert(id);
            logf("person edit: the game keeps setting control %08x on %s - left to the game (%d times in %.1f s, its value moved %d times)", id, s.label.c_str(), f.n, g_now - f.t, f.moved);
            continue;
        }
        set_param(st, id, v);
    }
    for (uint32_t id : s.back)  // put back: their own value once
        if (!s.over.count(id))
            set_param(st, id, pe_base_val(id));
    s.back.clear();
    float pm[16];
    if (s.size > s.own + 0.002f) {
        const float want = std::clamp(s.size, std::max(s.own, CC_MIN_SIZE), CC_MAX_SIZE);
        held_note(p, want - 1.f);  // held at that size also while the slot already shows it (the hip lift reads it)
        if (safe_read(p + 0x40, pm, sizeof pm) && std::isfinite(pm[7]) && std::fabs(1.f + pm[7] - want) > 0.002f)
            frame_set(p, want - 1.f);
        hl_want(p, s.own);  // straight legs at that size, as in the world
        s.size_on = true;
    } else if (s.size_on) {
        frame_set(p, s.own - 1.f);
        s.size_on = false;
    }
}
// after (1 SET_ENTITY_VISIBLE on, 2 the two-flag call 1 0, 3 the two-flag call 1 1, 4 alpha reset, 5 SET_ENTITY_VISIBLE
// off, 6 the two-flag call 0 0, 7 the two-flag call 0 1, 0 only asks).
void cc_vis_test()
{
    const int n = g_cc_vis_test;
    if (n < 0)
        return;
    g_cc_vis_test = -1;
    const auto me = real_player_ped();
    if (!me.valid() || !exists(me))
        return;
    const bool before = cc_seen(me);
    switch (n) {
    case 1: ent_call(0x37B27ED0E86B4B03ULL, me, 1); break;
    case 2: ent_call(nat::SET_ENTITY_VISIBLE_REAL, me, 1, 0); break;
    case 3: ent_call(nat::SET_ENTITY_VISIBLE_REAL, me, 1, 1); break;
    case 4: {
        vise::NativeCall nr{};
        nr.push_handle(me);
        call(0xB88626548BB4610BULL, nr);
        break;
    }
    case 5: ent_call(0x37B27ED0E86B4B03ULL, me, 0); break;
    case 6: ent_call(nat::SET_ENTITY_VISIBLE_REAL, me, 0, 0); break;
    case 7: ent_call(nat::SET_ENTITY_VISIBLE_REAL, me, 0, 1); break;
    default: break;
    }
    int slot = -1;
    logf("visibility test %d: the game said visible %d before, %d after (game script %p)", n, before ? 1 : 0, cc_seen(me) ? 1 : 0, reinterpret_cast<void*>(current_program(slot)));
}
vise::NativeHandle cc_doll_handle()
{
    CcDoll& d = g_doll;
    return d.st == CcDoll::On ? d.h : vise::NativeHandle{};
}
// the copy from the moment it stands in the world, before the editor has set it up (12-09: in that 0.1 s the world's
// writers took a new Lucia copy for the one standing in the world and wrote her record on it - a twitch)
vise::NativeHandle cc_doll_any()
{
    CcDoll& d = g_doll;
    return d.st != CcDoll::Off && d.h.valid() ? d.h : vise::NativeHandle{};
}
uint64_t cc_doll_model_of(const CcDoll& d) { return d.made_of(); }
void cc_env_resync()
{
    const CcDoll& d = g_doll;
    const bool live = d.h.valid() && (d.st == CcDoll::Setup || d.st == CcDoll::On);
    cc_env_sync(live ? d.h : vise::NativeHandle{}, live ? d.owner : 0, live ? cc_doll_model_of(d) : 0);
}
bool same_h(vise::NativeHandle a, vise::NativeHandle b) { return a.valid() && a.lo == b.lo && a.hi == b.hi; }
// Every tick: copies of ours the editor let go of. One still in the world is deleted from inside the game script that
// made it (DELETE_PED from any other script reads a null pointer, 12-06); once it is gone the played character is
// shown again. Copies left by an earlier load of the mod come from the process environment (MODMEE_DOLL_LIVE).
void cc_orphan_tick()
{
    static bool started = false;
    if (!started) {
        started = true;
        char v[1024] = {};
        const DWORD n = GetEnvironmentVariableA("MODMEE_DOLL_LIVE", v, sizeof v);
        int found = 0;
        if (n > 0 && n < sizeof v) {
            const char* s = v;
            unsigned long long lo = 0, hi = 0, ow = 0, mo = 0;
            int used = 0;
            while (found < 16 && sscanf(s, "%llx %llx %llx %llx;%n", &lo, &hi, &ow, &mo, &used) == 4 && used > 0) {
                vise::NativeHandle h{};
                h.lo = lo, h.hi = hi;
                cc_orphan_add(h, static_cast<uintptr_t>(ow), mo, 0.0, false);
                ++found;
                s += used;
                used = 0;
            }
        }
        SetEnvironmentVariableA("MODMEE_DOLL_LIVE", nullptr);
        g_cc_env_last.clear();
        if (found)
            logf("stand-in: %d copy(ies) an earlier load of the mod made may still stand in the world - each is deleted from inside its own game script", found);
    }
    // Every copy made in this load that still stands and is not the editor's copy now: let go of again, deleted from its
    // own script by the loop below. Not while a new copy is being made (its place in the pool may be an old one's).
    if (g_cc_made_sweep_at > 0 && g_now >= g_cc_made_sweep_at && (g_doll.st == CcDoll::Off || g_doll.st == CcDoll::On)) {
        g_cc_made_sweep_at = 0;
        const vise::NativeHandle me = real_player_ped();
        const uintptr_t now_p = cc_doll_ptr(), me_p = real_player_ptr();
        int still = 0;
        for (auto it = g_cc_made.begin(); it != g_cc_made.end();) {
            bool stands = false;
            if (it->ptr != now_p && it->ptr != me_p)
                for (const auto& [p, g] : peds_of_model(it->model, me)) {
                    if (p != it->ptr || same_h(g_doll.h, g) || same_h(g_ol.src, g) || same_h(g_mped, g) || same_h(g_tw_h, g))
                        continue;
                    if (cc_q(0xA848BFF0F7C2B682ULL, g) == 1 && cc_q(0x0D0FFA028A20618CULL, g) == 0) {  // frozen, cannot be hurt: ours
                        stands = true;
                        ++still;
                        cc_orphan_add(g, it->owner, it->model, 0.0, true, p);
                        logf("stand-in: a copy made earlier (%llx:%llx at %p) still stands in the world - let go of again", static_cast<unsigned long long>(g.lo),
                             static_cast<unsigned long long>(g.hi), reinterpret_cast<void*>(p));
                    }
                    break;
                }
            if (it->ptr == now_p || stands)
                ++it;
            else
                it = g_cc_made.erase(it);  // gone (or the played body): nothing more to look at
        }
        if (still)
            cc_env_resync();
    }
    if (g_cc_orphans.empty())
        return;
    bool changed = false;
    for (size_t i = 0; i < g_cc_orphans.size();) {
        CcOrphan& o = g_cc_orphans[i];
        if (g_now - o.since < o.wait) {
            ++i;
            continue;
        }
        if (!exists(o.h) && o.ptr && o.model) {
            // the old handle does not answer: the copy may still stand at its place in the ped pool (note 7h, 12-11)
            const vise::NativeHandle me = real_player_ped();
            for (const auto& [p, g] : peds_of_model(o.model, me)) {
                if (p != o.ptr || same_h(g_doll.h, g) || same_h(g_ol.src, g) || same_h(g_mped, g) || same_h(g_tw_h, g) || p == cc_doll_ptr())
                    continue;
                if (cc_q(0xA848BFF0F7C2B682ULL, g) == 1 && cc_q(0x0D0FFA028A20618CULL, g) == 0) {  // frozen, cannot be hurt: ours
                    logf("stand-in: copy %llx:%llx no longer answers to its old handle, but stands at its place %p - looked at as %llx:%llx",
                         static_cast<unsigned long long>(o.h.lo), static_cast<unsigned long long>(o.h.hi), reinterpret_cast<void*>(p),
                         static_cast<unsigned long long>(g.lo), static_cast<unsigned long long>(g.hi));
                    o.h = g;
                }
                break;
            }
        }
        const unsigned long long lo = o.h.lo, hi = o.h.hi;
        if (!exists(o.h) || (o.model && entity_model(o.h) != o.model)) {
            if (o.said || o.tries)
                logf("stand-in: copy %llx:%llx is out of the world now", lo, hi);
            if (o.said || o.tries || !o.check)
                g_show_until = (std::max)(g_show_until, g_now + 3.0);  // the played character is shown again now that it is gone
            g_cc_orphans.erase(g_cc_orphans.begin() + static_cast<std::ptrdiff_t>(i));
            changed = true;
            continue;
        }
        if (!o.said) {
            o.said = true;
            logf("stand-in: copy %llx:%llx (model %016llx, made in game script %p) still stands in the world%s - it is deleted from inside that script", lo, hi,
                 static_cast<unsigned long long>(o.model), reinterpret_cast<void*>(o.owner), o.check ? " half a second after it was deleted" : " (left by an earlier load)");
        }
        // Deleted only from the very script thread that made it: two runs of the same game script are told apart by
        // DOES_ENTITY_BELONG_TO_THIS_SCRIPT (12-09: four deletes from the right script but the wrong run, and a copy of
        // him stayed standing in the world).
        const bool prog = o.owner ? in_owner_script(o.owner) : true;
        const bool mine = prog && cc_q(0x341ECCCD9DD4E67FULL, o.h) == 1;  // DOES_ENTITY_BELONG_TO_THIS_SCRIPT
        if (!o.hidden && (o.tries >= 2 || g_now - o.first > 3.0)) {  // out of sight meanwhile: nobody sees a second him
            ent_call(0x37B27ED0E86B4B03ULL, o.h, 0);  // SET_ENTITY_VISIBLE
            o.hidden = true;
            logf("stand-in: copy %llx:%llx is not gone yet - hidden until it is deleted", lo, hi);
        }
        if (mine) {
            vise::NativeHandle h = o.h;
            delete_ped(h);
            ++o.tries;
            logf("stand-in: copy %llx:%llx deleted from inside its game script (try %d); still there %d", lo, hi, o.tries, exists(o.h) ? 1 : 0);
            g_show_until = (std::max)(g_show_until, g_now + 3.0);
            if (o.tries >= 8 && exists(o.h)) {
                logf("stand-in: copy %llx:%llx stays in the world after 8 deletes - it stays hidden", lo, hi);
                g_cc_orphans.erase(g_cc_orphans.begin() + static_cast<std::ptrdiff_t>(i));
                changed = true;
                continue;
            }
            o.since = g_now, o.wait = 0.5;
        } else if (g_now - o.first > 600.0) {
            logf("stand-in: the game script that made copy %llx:%llx did not delete it in ten minutes - it is left in the world%s", lo, hi, o.hidden ? ", hidden" : "");
            g_cc_orphans.erase(g_cc_orphans.begin() + static_cast<std::ptrdiff_t>(i));
            changed = true;
            continue;
        }
        ++i;
    }
    if (changed)
        cc_env_resync();
}
// The editor lamps, drawn every game tick (GRAPHICS::DRAW_LIGHT_WITH_RANGE lasts one frame); also in the ticks the rest
// of the mod skips while the editor works on a stand-in.
namespace material_rgb { bool garmentActive(); }
float g_ccam_doll_light = 8.f;
float g_ccam_doll_up = 0.f;
// how the ticks fall on the pictures while the view is on (for the check every few seconds in cc_cam_tick)
struct CvTicks {
    uint32_t cur = 0xffffffffu;
    int n = 0;
    uint32_t ticks = 0, pics = 0, multi = 0, missed = 0;
} g_cvt;
// While the editor is open nobody new comes into the world near it: people and cars that walked or drove into the
// picture showed for up to half a second before they were hidden, their headlights too (12-09: "flickering").
// The game's "this frame" density settings, asked for in every tick.
void cc_quiet_world()
{
    for (uint64_t h : {0x20E10293D13ADD21ULL /* SET_PED_DENSITY_MULTIPLIER_THIS_FRAME */, 0x03D84ECC9F9C8B14ULL /* SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME */,
                       0x6F1E15F3E06E2BBBULL /* SET_RANDOM_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME */, 0xC729E2B501205689ULL /* SET_PARKED_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME */}) {
        vise::NativeCall nc{};
        nc.push_f32(0.f);
        call(h, nc);
    }
    vise::NativeCall scn{};  // SET_SCENARIO_PED_DENSITY_MULTIPLIER_THIS_FRAME (one value in this game)
    scn.push_f32(0.f);
    call(0x5E3FC76785AA9EBCULL, scn);
}
struct CvFrames {  // the pictures while the view is on (its hook counts them): how many got no tick (no lamp)
    bool have = false;
    uint32_t last = 0;  // the picture the lamps last went into
    double at = 0;      // when the count last moved
    uint32_t frames = 0, lost = 0;
} g_cvf;
struct CvWhy {
    uint32_t skel = 0, pelvis = 0, lamp_calls = 0, lamp_shut = 0, lamp_same = 0, lamp_lit = 0;
} g_cvw;
void cc_cam_lamp()
{
    if (!g_cc.open)
        return;
    if (g_cc_quiet)
        cc_quiet_world();
    ++g_cvw.lamp_calls;
    if (!g_cv.on || !g_ccam.held) {
        ++g_cvw.lamp_shut;
        g_cvl.key.store(0.f, std::memory_order_relaxed);
        return;
    }
    const bool dye = material_rgb::garmentActive();
    const float strength = dye ? std::min(g_ccam_doll_light, 0.19f) : g_ccam_doll_light;
    const float lamp = g_ccam_light * (g_doll.st == CcDoll::On ? strength : 1.f);
    {  // the view's hook lights every picture when it can (CvLamps): the thread it may do it on, the handler checked once
        static bool checked = false;
        static uint32_t faults_said = 0;
        if (!checked) {
            checked = true;
            // the handler's code: "lea rdi, [lock]" at +0xf, "call lock enter" at +0x19, "call routine" at +0x4f, "jmp lock
            // leave" at +0x5d. 12-11 (owner: light flicker): since LarpCity rc.4 another tool of this game puts a 5-byte jump
            // over the handler's first bytes (a hit counter: "mov rax, counter; lock inc [rax]", the handler's own first
            // bytes, back to +6) - the whole-site check failed on every start and the lamps went in the ticks only (a
            // picture no tick falls on has no lamps: the flicker). The handler itself is never called here, only its routine
            // under its lock: so its first 5 bytes may be a jump; the rest of it, its lock, the lock's two routines it calls
            // and its routine are checked as before. Which part failed is said.
            const uintptr_t hd = g_base + S_DRAW_LIGHT.rva;
            const uintptr_t fn_at = g_base + S_DRAW_LIGHT_FN.rva, en_at = g_base + S_LOCK_ENTER.rva, lv_at = g_base + S_LOCK_LEAVE.rva;
            uint8_t hb[16] = {};
            int32_t rel = 0;
            uint8_t b3[3] = {}, b1 = 0;
            const char* why = nullptr;
            bool jumped = false;
            if (!safe_read(hd, hb, sizeof hb))
                why = "its handler cannot be read";
            else if (memcmp(hb, S_DRAW_LIGHT.bytes.data(), 16) != 0) {
                jumped = hb[0] == 0xe9 && memcmp(hb + 5, S_DRAW_LIGHT.bytes.data() + 5, 11) == 0;
                if (!jumped)
                    why = "its handler's first bytes differ";
            }
            if (!why && !site_ok(S_DRAW_LIGHT_FN))
                why = "its routine differs";
            else if (!why && !(site_ok(S_LOCK_ENTER) && site_ok(S_LOCK_LEAVE)))
                why = "the lock's routines differ";
            else if (!why && !(safe_read(hd + 0xf, b3, 3) && b3[0] == 0x48 && b3[1] == 0x8d && b3[2] == 0x3d && safe_read(hd + 0x12, &rel, 4) &&
                               hd + 0x16 + rel == g_base + CVL_LOCK_RVA))
                why = "the handler takes another lock";
            else if (!why && !(safe_read(hd + 0x19, &b1, 1) && b1 == 0xe8 && safe_read(hd + 0x1a, &rel, 4) && hd + 0x1e + rel == en_at))
                why = "the handler enters its lock another way";
            else if (!why && !(safe_read(hd + 0x4f, &b1, 1) && b1 == 0xe8 && safe_read(hd + 0x50, &rel, 4) && hd + 0x54 + rel == fn_at))
                why = "the handler calls another routine";
            else if (!why && !(safe_read(hd + 0x5d, &b1, 1) && b1 == 0xe9 && safe_read(hd + 0x5e, &rel, 4) && hd + 0x62 + rel == lv_at))
                why = "the handler leaves its lock another way";
            if (!why) {
                g_cvl.lazy_ok.store(site_ok(S_CVL_TID) && site_ok(S_CVL_LAZY));
                g_cvl.lock.store(g_base + CVL_LOCK_RVA);
                g_cvl.fn.store(fn_at);
                logf("editor view: the lamps go in from the view's hook (the light handler's lock and routine as this build expects%s)",
                     jumped ? "; its first 5 bytes are another tool's jump - not called here, only its routine" : "");
            } else
                logf("editor view: the game's light routine is not what this build expects (%s; handler bytes %02x %02x %02x %02x %02x %02x) - the lamps are drawn in the ticks",
                     why, hb[0], hb[1], hb[2], hb[3], hb[4], hb[5]);
        }
        if (const uint32_t f = g_cvl.faults.load(); f != faults_said) {
            faults_said = f;
            logf("editor view: a lamp drawn in the view's hook faulted - the lamps are drawn in the ticks until the next start");
        }
        g_cvl.title_slot.store(g_cfg.f5_lamp_tls ? g_tls_slot : -2, std::memory_order_release);
        g_cvl.key.store(g_cvl.on.load(std::memory_order_relaxed) ? lamp : 0.f, std::memory_order_relaxed);
    }
    // The picture: the lamps go into it once, whichever script's tick comes first in it (a second set in one picture
    // was a flash). Counted by the view's own hook, once per picture the game makes (12-09: the game's own frame count
    // stood still while the game was paused, and the lamps were lit in one frame only, then never again). A count that
    // stands still for a quarter of a second never leaves the view dark: then the lamps go on in every tick.
    const uint32_t pic = g_cv.frames.load(std::memory_order_relaxed);
    if (g_cvf.have && pic == g_cvf.last && g_now - g_cvf.at < 0.25) {
        ++g_cvw.lamp_same;
        return;
    }
    ++g_cvw.lamp_lit;
    if (!g_cvf.have || pic != g_cvf.last) {
        if (g_cvf.have && pic > g_cvf.last)
            g_cvf.frames += pic - g_cvf.last, g_cvf.lost += std::min<uint32_t>(pic - g_cvf.last - 1, 1000);
        g_cvf.have = true, g_cvf.last = pic, g_cvf.at = g_now;
    }
    const uint32_t fr = g_cv.frames.load(std::memory_order_relaxed);
    if (fr != g_cvt.cur) {
        if (g_cvt.cur != 0xffffffffu) {
            ++g_cvt.pics;
            g_cvt.multi += g_cvt.n > 1;
            g_cvt.missed += std::min<uint32_t>(fr - g_cvt.cur - 1, 1000);  // pictures no tick fell on
        }
        g_cvt.cur = fr, g_cvt.n = 0;
    }
    ++g_cvt.n, ++g_cvt.ticks;
    {  // the hook lit the pictures lately: nothing more here (a second set in a picture was a flash)
        static uint32_t lit_seen = 0;
        static double lit_at = -1;
        if (const uint32_t lit = g_cvl.lit.load(std::memory_order_relaxed); lit != lit_seen)
            lit_seen = lit, lit_at = g_now;
        if (lit_at >= 0 && g_now - lit_at < 0.25)
            return;
    }
    // the editor lamp a little above and beside the camera; the fill from the other side, weaker and lower, so the face
    // has no black half
    const float h = g_cv.head.load() + 0.5f, h2 = g_cv.head.load() - 0.9f;
    const vise::Vec3 key{g_cv.tx.load() + std::cos(h) * 1.6f, g_cv.ty.load() + std::sin(h) * 1.6f, g_cv.tz.load() + 0.7f};
    const vise::Vec3 fill{g_cv.tx.load() + std::cos(h2) * 1.8f, g_cv.ty.load() + std::sin(h2) * 1.8f, g_cv.tz.load() + 0.15f};
    // (12-09: not the game's light manager, GRAPHICS::_ACTIVATE_SCRIPT_LIGHTS and its managed lights: switching it on
    // paused the whole game - its photo mode - until _DEACTIVATE_SCRIPT_LIGHTS)
    if (const int rn = std::min(g_cvr.n.load(std::memory_order_relaxed), 8); rn > 0 && lamp > 0) {  // ui2 B2: the picture rack, a pair per copy
        const float rr = g_cvr.range.load(), rk = lamp * g_cvr.k.load();
        for (int i = 0; i < rn; ++i) {
            const float cx = g_cvr.x[i].load(), cy = g_cvr.y[i].load(), cz = g_cvr.z[i].load();
            vise::NativeCall a{}, b{};
            a.push_vec3(vise::Vec3{cx + std::cos(h) * 0.9f, cy + std::sin(h) * 0.9f, cz + 0.45f});
            a.push_i32(255), a.push_i32(244), a.push_i32(230);
            a.push_f32(rr), a.push_f32(rk);
            call(0xF206D80B2D261FB3ULL, a);
            b.push_vec3(vise::Vec3{cx + std::cos(h2) * 1.0f, cy + std::sin(h2) * 1.0f, cz + 0.1f});
            b.push_i32(214), b.push_i32(224), b.push_i32(255);
            b.push_f32(rr), b.push_f32(rk * 0.45f);
            call(0xF206D80B2D261FB3ULL, b);
        }
        return;
    }
    if (lamp > 0) {  // GRAPHICS::DRAW_LIGHT_WITH_RANGE: one frame each
        vise::NativeCall nc{};
        nc.push_vec3(key);
        nc.push_i32(255), nc.push_i32(244), nc.push_i32(230);
        nc.push_f32(6.f), nc.push_f32(lamp);
        call(0xF206D80B2D261FB3ULL, nc);
        vise::NativeCall n2{};
        n2.push_vec3(fill);
        n2.push_i32(214), n2.push_i32(224), n2.push_i32(255);
        n2.push_f32(6.f), n2.push_f32(lamp * 0.45f);
        call(0xF206D80B2D261FB3ULL, n2);
    }
}
void cc_cam_tick()  // open: every tick the point the camera circles follows the character
{
    const uintptr_t pp = cc_doll_ptr() ? cc_doll_ptr() : g_ccam_show == 1 ? cc_show_ptr() : player_ptr();
    StSkel s;
    if (!pp || !site_ok(S_BONE_ID_TO_IDX) || !site_ok(S_SKEL_WORLD_POS) || !st_open(pp, s)) {
        g_cv.on = 0;
        ++g_cvw.skel;
        return;
    }
    if (!g_ccam.held) {
        g_ccam.why = cv_hook_install();
        if (g_ccam.why.empty())
            g_ccam.why = cv_hook2_install();
        if (!g_ccam.why.empty()) {
            static bool said = false;
            if (!said)
                logf("editor view: not on - %s", g_ccam.why.c_str());
            said = true;
            return;
        }
        float em[8] = {};
        safe_read(s.emtx, em, sizeof em);
        g_ccam.face = std::atan2(em[1], em[0]) + 1.5707963f;
        if (g_ccam.view < 0)
            cc_cam_view(2);
        g_ccam.held = true;
        logf("editor view: on (the character faces %.0f degrees)", g_ccam.face * 57.29578f);
    }
    auto bone = [&](const char* n, float* o) {
        const int b = un_bone_idx(s.obj, st_bone_id(n));
        StV4 w;
        if (b < 0 || !st_world_pos(s.obj, b, w) || !std::isfinite(w.x + w.y + w.z))
            return false;
        o[0] = w.x, o[1] = w.y, o[2] = w.z;
        return true;
    };
    float pel[3], hd[3];
    if (!bone("skel_pelvis", pel)) {
        ++g_cvw.pelvis;
        return;
    }
    if (!bone("skel_head", hd))
        hd[0] = pel[0], hd[1] = pel[1], hd[2] = pel[2] + 0.62f;
    // near: the head; far: the middle of the body. In between the point slides from one to the other.
    const float k = std::clamp((g_ccam.dist - 0.9f) / 3.2f, 0.f, 1.f);
    const float top[3] = {hd[0], hd[1], hd[2] + g_ccam_facez}, mid[3] = {pel[0], pel[1], pel[2] - 0.08f};
    // The camera does not ride on the bones: they breathe and sway, and the picture swayed with them. The point it
    // circles and the body's height settle slowly; only a jump (another character, another size) is followed at once.
    static float st_t[3] = {}, st_tall = 1.f;
    static uintptr_t st_pp = 0;
    {
        float raw[3] = {top[0] + (mid[0] - top[0]) * k, top[1] + (mid[1] - top[1]) * k, top[2] + (mid[2] - top[2]) * k};
        if (g_ccam.low) {  // legs / feet: aimed from the feet themselves (any size, any pose); no feet: by the hips-to-head span
            float lf[3], rf[3];
            const bool fl = bone("skel_l_foot", lf), fr = bone("skel_r_foot", rf);
            raw[0] = pel[0], raw[1] = pel[1];
            if (fl || fr) {
                const float fz = fl && fr ? 0.5f * (lf[2] + rf[2]) : fl ? lf[2] : rf[2];
                raw[2] = g_ccam.low == 1 ? 0.5f * (pel[2] + fz) - 0.05f : fz + 0.12f;  // the legs' middle; just above the ankles
            } else {
                const float span = std::clamp(hd[2] - pel[2], 0.4f, 1.2f);
                raw[2] = pel[2] - span * (g_ccam.low == 1 ? 0.8f : 1.4f);
            }
        }
        const float raw_tall = std::clamp((hd[2] - pel[2]) / 0.64f, 1.f, 1.6f);
        const float dx = raw[0] - st_t[0], dy = raw[1] - st_t[1], dz = raw[2] - st_t[2];
        const bool jump = st_pp != pp || !(dx * dx + dy * dy < 1.f);
        const float a = jump ? 1.f : g_ccam_settle;
        st_t[0] += dx * a, st_t[1] += dy * a;
        st_t[2] += dz * (jump ? 1.f : std::max(a, 0.12f));  // up and down (zoom slides the point, the size slider) is followed faster
        st_tall += (raw_tall - st_tall) * (jump ? 1.f : 0.12f);
        st_pp = pp;
    }
    g_cv.tx = st_t[0];
    g_cv.ty = st_t[1];
    g_cv.tz = st_t[2] + g_ccam.lift;
    g_cv.head = g_ccam.face + (g_ccam.head - 180.f) * 0.01745329f;
    g_cv.pitch = g_ccam.pitch * 0.01745329f;
    // a taller body (size slider) stands further away by as much, so the same views still hold all of it
    const float tall = st_tall;
    g_cv.dist = g_ccam.dist * tall;
    g_cv.fov = g_ccam_fov;
    // the clear middle of the screen is left of the picture's middle: the camera steps sideways so the character stands in it
    // (Not before the panel has its size: with no width yet the open part came out hundreds of metres to the side, and
    // the camera with it - an empty beach instead of the character until the panel was first drawn.)
    const CcLay L = cc_lay();
    const float W = static_cast<float>(g_ccw.W), mid_x = W > 200.f ? 0.5f * (L.hx0 + L.hx1) / W : 0.5f;
    g_cv.side = std::clamp(std::tan(g_ccam_fov * 0.5f * 0.01745329f) * g_ccui.aspect.load() * (1.f - 2.f * mid_x), -1.f, 1.f);
    g_cv.farc = g_ccam_far > 0 ? g_ccam.dist * tall + g_ccam_far : 0.f;
    g_cv.nearc = g_ccam_near > 0 ? std::max(0.05f, g_ccam.dist * tall - g_ccam_near) : 0.05f;
    tb_cam_over();  // ui2 B2: while the picture rack is photographed, the camera is on it (thumbs.inc)
    g_cv.on = 1;
    cc_cam_lamp();
    static double check_at = 0;
    if (g_now - check_at >= 5.0) {  // the check: how the pictures went
        if (check_at > 0 && g_cvt.pics >= 30) {
            vise::NativeCall ic{};
            const bool idle = call(0x7A1B32DF74B52D9AULL, ic) && ic.return_i32() != 0;  // CAMERA::IS_CINEMATIC_IDLE_CAM_RENDERING
            static uint32_t lit0 = 0, oth0 = 0;
            const uint32_t lit1 = g_cvl.lit.load(), oth1 = g_cvl.other_thread.load();
            logf("editor view: %u pictures, %u ticks (%u pictures without a tick, %u with more than one); the game's frames %u, %u of them without a tick; lamps from the view's hook in %u pictures (%u not on a thread of the game's, %u faults); the game's camera changed its focus settings %u times (its focus %.1f m, lens %.1f); idle camera %s; the view's focus %s %.2f m",
                 g_cvt.pics, g_cvt.ticks, g_cvt.missed, g_cvt.multi, g_cvf.frames, g_cvf.lost, lit1 - lit0, oth1 - oth0, g_cvl.faults.load(),
                 g_cv.flips.load(), g_cv.seen[29], g_cv.seen[28], idle ? "on" : "off",
                 g_cv.dof.load() ? "own," : "the game's,", g_cv.dist.load());
            lit0 = lit1, oth0 = oth1;
            logf("F5CLEAN lamps: slot %d, lazy path checked %d; totals: lazy %u, missing %u, unready %u",
                 g_cvl.title_slot.load(), g_cvl.lazy_ok.load(), g_cvl.lazy.load(), g_cvl.missing.load(), g_cvl.unready.load());
            // game4 12-11: what the ticks cost meanwhile (pictures no tick falls on: a tick too long, or none asked)
            if (g_tkp.ticks > 0 && g_tkp.since >= 0 && g_now - g_tkp.since < 6.5) {
                int ord[40];
                const int pn = g_tkp.n;
                for (int i = 0; i < pn; ++i)
                    ord[i] = i;
                std::sort(ord, ord + pn, [](int a, int b) { return g_tkp.part[a].sum > g_tkp.part[b].sum; });
                std::string top;
                for (int k = 0; k < std::min(pn, 6); ++k) {
                    const TkPart& q = g_tkp.part[ord[k]];
                    char b[96];
                    snprintf(b, sizeof b, "%s%s %.2f/%.1f", k ? ", " : "", q.name, q.sum / g_tkp.ticks, q.max);
                    top += b;
                }
                logf("editor view ticks: %u ticks, %.2f ms each (longest %.1f, %u over 8 ms); between two ticks %.1f ms (longest %.1f, %u over 20 ms); "
                     "waiting for the dress gate's lock %.2f ms each (longest %.1f); parts, ms per tick / longest: %s",
                     g_tkp.ticks, g_tkp.tick_sum / g_tkp.ticks, g_tkp.tick_max, g_tkp.long_ticks, g_tkp.gap_sum / g_tkp.ticks, g_tkp.gap_max,
                     g_tkp.long_gaps, g_tkp.wait_sum / g_tkp.ticks, g_tkp.wait_max, top.c_str());
            }
        }
        tk_reset();
        g_tkp.since = g_now;
        check_at = g_now;
        g_cvt.ticks = g_cvt.pics = g_cvt.multi = g_cvt.missed = 0;
        g_cvf.frames = g_cvf.lost = 0;
        g_cv.flips = 0;
    }
}
void cc_cam_close()
{
    g_cv.on = 0;
    g_cvl.key.store(0.f);
    g_cvw = CvWhy{};
    g_cvt = CvTicks{};  // the next opening counts afresh
    g_cvf = CvFrames{};
    g_ccam_show = 0;
    g_doll.want = false;
    g_ccam = CcCam{};
}
// ---- Lucia | Jason: who is on the screen. 0 the other one cannot be switched to now, 1 can, 2 switching.
// The game's own switch between its two main characters (PLAYER::_CHANGE_PLAYER_TO_PED on the partner the game keeps).
// Nothing is made or moved here: the game is asked to hand the controls to the other one, where she or he stands.
struct CcWho {
    uint32_t home = 0;    // who was played before the first switch from this screen (0: no switch made)
    int state = 0;        // 0 cannot, 1 can, 2 switching
    double next = 0, until = 0;
    uint32_t want = 0;
} g_ccwho;
bool cc_who_partner(uint32_t want, vise::NativeHandle& ped, std::string& why)
{
    vise::NativeCall a{}, b{}, c{}, e{};
    if (!call(0xD619914E19AA62DDULL, a) || static_cast<uint32_t>(a.return_i32()) != want) {  // _GET_PARTNER_PLAYER_CHARACTER_HASH
        why = "the game has no such partner right now";
        return false;
    }
    if (!call(0xDA47D31E9BE29968ULL, b) || !(ped = b.return_handle()).valid()) {  // _GET_PARTNER_PED
        why = "the other character is not in the world right now";
        return false;
    }
    c.push_handle(ped);
    if (!call(0x317FC19343F91A7BULL, c) || !c.return_bool()) {  // _IS_PROTAGONIST_PED_READY_FOR_SWITCH
        why = "the game says the other character is not ready for a switch";
        return false;
    }
    uint8_t busy = 1;
    if ((call(0xDDDB538E4C474272ULL, e) && e.return_bool()) || !safe_read(g_base + 0x0A9515A0, &busy, 1) || busy) {  // a swap is running
        why = "the game is in the middle of a switch";
        return false;
    }
    return true;
}
// OFF: in the story the game's own switch started a cutscene and put the first character back (2026-12-08).
constexpr bool CC_WHO_ON = false;
// Instead: the chip picks whose stand-in the editor works on. Nobody is switched; the other character is a copy the
// mod makes in the editor's own place, and what is chosen there goes to that character's own file.
int cc_who_state()
{
    CcWho& w = g_ccwho;
    if (!CC_WHO_ON) {
        const uint32_t real = g_subj.on ? g_subj.real_who : g_who_played;
        if (real != PERSCHAR_LUCIA && real != PERSCHAR_JASON)
            return 0;
        return g_doll.st == CcDoll::Ask || g_doll.st == CcDoll::Wait || g_doll.st == CcDoll::Setup ? 2 : 1;
    }
    if (w.state == 2)
        return 2;
    if (g_now >= w.next) {
        w.next = g_now + 1.0;
        vise::NativeHandle ped;
        std::string why;
        const uint32_t other = g_who_played == PERSCHAR_LUCIA ? PERSCHAR_JASON : g_who_played == PERSCHAR_JASON ? PERSCHAR_LUCIA : 0;
        w.state = other && cc_who_partner(other, ped, why) ? 1 : 0;
    }
    return w.state;
}
bool cc_who_go(uint32_t want, std::string& why)
{
    if (ol_busy()) {
        why = "a look is still going on";
        return false;
    }
    vise::NativeHandle ped;
    if (!cc_who_partner(want, ped, why))
        return false;
    if (g_cc_dirty)
        cc_save();
    vise::NativeCall nc{};
    nc.push_u32(0);
    nc.push_handle(ped);
    nc.push_bool(false), nc.push_bool(false), nc.push_bool(false);
    const bool ok = call(0x0AB768C90340657CULL, nc);  // PLAYER::_CHANGE_PLAYER_TO_PED
    const bool res = ok && nc.return_bool();
    logf("switch: asked the game for %s - %s", want == PERSCHAR_LUCIA ? "Lucia" : "Jason", !ok ? "no answer" : res ? "done" : "the game said no");
    if (!res) {
        why = "the game refused the switch";
        return false;
    }
    return true;
}
void su_prev_back(const char* why);  // (below)
extern bool g_su_reselect;
void cc_who_ask(int who)
{
    su_prev_back("another character chosen");  // shop-ui: while the set it was made on is still the one in place
    if (who == 3) {  // anyone: the list of everybody opens
        g_cc.search.clear();  // shop-ui: another character is another shop visit: no search carried over
        g_su_reselect = true;
        g_npc_browse = true;
        g_cc.page = P_PEOPLE, g_cc.sel = 0, g_cc.top = 0;
        g_cc.f_sex = 0;
        g_cc_note = "Pick someone to preview. Only a confirmed Apply to all updates matching NPCs.";
        return;
    }
    if (who == 4 || who >= 100) {  // 4: the nearest person; 100 + i: row i of the list
        if ((g_doll.st != CcDoll::Off && g_doll.st != CcDoll::On) || ol_busy()) {
            g_cc_note = "Still busy with the last choice: try in a moment.";
            return;
        }
        if (who == 4 ? !npc_pick() : !npc_pick_index(who - 100))
            return;
        g_pe.leave();
        g_ccam_show = 0;
        g_doll.model = g_npc.model, g_doll.up = g_ccam_doll_up, g_doll.want_who = g_npc.who, g_doll.want = true;
        g_cc_note = g_npc.label + ": preview only. Confirm Apply to all to update matching NPCs.";
        return;
    }
    g_npc_browse = false;
    const uint32_t want = who == 1 ? PERSCHAR_LUCIA : PERSCHAR_JASON;
    if (CC_WHO_ON && (want == g_who_played || g_ccwho.state == 2))
        return;
    if (!CC_WHO_ON) {
        if (want == g_who_played && (g_subj.on || !g_ccam_doll_auto))
            return;
        const uint32_t real = g_subj.on ? g_subj.real_who : g_who_played;
        if (g_doll.st != CcDoll::Off && g_doll.st != CcDoll::On)
            return;
        if (ol_busy()) {
            g_cc_note = "Still busy with the last choice: try in a moment.";
            return;
        }
        g_ccam_show = 0;
        g_cc.search.clear();
        g_su_reselect = true;  // (and the page opens on what the next one wears, not on a row to try on)
        g_pe.leave();
        g_doll.model = 0, g_doll.up = g_ccam_doll_up, g_doll.want_who = want;
        g_doll.want = want != real || g_ccam_doll_auto;
        if (want == real)
            g_cc_note = want == PERSCHAR_LUCIA ? "Lucia, the one you play." : "Jason, the one you play.";
        else
            g_cc_note = want == PERSCHAR_LUCIA ? "Lucia: what you choose here is hers. You stay Jason." : "Jason: what you choose here is his. You stay Lucia.";
        return;
    }
    std::string why;
    const uint32_t was = g_who_played;
    if (!cc_who_go(want, why)) {
        g_cc_note = "Cannot switch: " + why + ".";
        return;
    }
    g_pe.leave();
    if (!g_ccwho.home)
        g_ccwho.home = was;
    g_ccwho.state = 2;
    g_cc.search.clear();
    g_su_reselect = true;
    g_ccwho.want = want;
    g_ccwho.until = g_now + 8.0;
    g_ccam.held = false;  // the view finds the new character
    g_cc_note = want == PERSCHAR_LUCIA ? "Lucia is on the screen." : "Jason is on the screen.";
}
void cc_who_tick()  // open or closed
{
    CcWho& w = g_ccwho;
    if (!CC_WHO_ON) {
        w = CcWho{};
        return;
    }
    if (w.state == 2 && (g_who_played == w.want || g_now >= w.until)) {
        if (g_who_played != w.want)
            logf("switch: the game still plays %08x after 8 s", g_who_played);
        w.state = 0, w.next = 0;
        g_ccam.held = false;
    }
    // closed: back to whoever was played before the screen switched
    if (!g_cc.open && w.home && w.state != 2 && g_now >= w.next) {
        w.next = g_now + 1.5;
        if (g_who_played == w.home) {
            w.home = 0;
            return;
        }
        std::string why;
        if (cc_who_go(w.home, why)) {
            w.state = 2, w.want = w.home, w.until = g_now + 8.0;
            w.home = 0;
        } else
            logf("switch: going back to who was played has to wait - %s", why.c_str());
    }
}
void cc_row_slider(CcView& v, const std::string& text, const std::string& value, float val, float lo, float hi, float base, bool changed, int act, int arg)
{
    CcRow r;
    r.kind = 1;
    r.text = text;
    r.value = value;
    r.frac = hi > lo ? (val - lo) / (hi - lo) : 0;
    r.base = hi > lo ? (base - lo) / (hi - lo) : -1;
    r.changed = changed;
    r.act = act, r.arg = arg;
    v.rows.push_back(r);
}
// the skin tone slider: -100 lighter .. 100 darker, 0 in the middle (as the game made them)
void cc_row_skin(CcView& v, int val, int act, const char* own)
{
    char b[40];
    if (val)
        snprintf(b, sizeof b, "%s %d %%", val > 0 ? "darker" : "lighter", std::abs(val));
    cc_row_slider(v, "Skin tone", val ? b : own, static_cast<float>(val), -100.f, 100.f, 0.f, val != 0, act, 0);
}
void cc_row(CcView& v, int kind, const std::string& text, int act = A_NONE, int arg = 0, const std::string& value = {}, bool on = false)
{
    CcRow r;
    r.kind = kind;
    r.text = text;
    r.value = value;
    r.act = act, r.arg = arg;
    r.on = on;
    v.rows.push_back(r);
}
// clothmesh.inc: no shape is written while the editor works on another body than the played one's
bool cm_rest() { return g_bs_on || g_pe.on || (g_subj.on && g_subj.cross); }
// "Shape of the clothes": the worn piece to change, a row per region it has, the piece back as made
void cm_rows(CcView& v)
{
    g_cm_rows_at = g_now;  // g4v: the cloth tick walks the pieces only while these rows are shown
    cc_row(v, 2, "Shape of the clothes");
    if (cm_rest()) {
        cc_row(v, 4, "The shape of clothes is changed on the played character's own body only.");
        return;
    }
    const auto off = cm_offered();
    CmPiece* P = cm_selected();
    if (!P) {
        cc_row(v, 4, g_fm_blobs.empty() ? "Looking for the clothes worn now ..." : "No piece worn now can be reshaped here (tops, trousers, dresses and suits can).");
        return;
    }
    char b[96];
    snprintf(b, sizeof b, "%s (%d of %zu)", cm_kind_name(P->kind), g_cm_sel + 1, off.size());
    cc_row(v, 0, "Piece", A_CM_PIECE, 0, b);
    const float hi = cm_hi();
    for (int r = 0; r < CM_N; ++r) {
        if (!P->regions[r])
            continue;
        const float x = cm_value(*P, r);
        snprintf(b, sizeof b, "%.0f mm %s", std::fabs(x) * 1000.f, x < 0 ? "tighter" : "looser");
        cc_row_slider(v, CM_CTLS[r].label, x == 0 ? "as made" : b, x, CM_LO, hi, 0, x != 0, A_CM, r);
    }
    if (g_cm_v.count(P->id))
        cc_row(v, 0, "This piece back as made", A_CM_RESET);
    cc_row(v, 4, hi > 0 ? "Tighter or looser around the body." : "Tighter around the body (looser does not fit in the space the game keeps for the piece).");
    cc_row(v, 4, "The shape is in the piece itself: everyone wearing the same piece shows it while it is worn.");
}
// ---- shop-ui: Settings. The trainer menu's pages (F4 -> Extensions) as rows: an on/off or one-of-a-group choice is one
// option row (kind 7: "Label\x1fA|B|C", value = which is set, like a row of choices), an action is a button. A choice goes
// the same way as the menu's own (its queue: the command runs, it is kept in the menu's own file, the menu shows it).
std::string cc_flags(int n, int on);
bool su_row_deletable(const CcRow& r) { return r.act == A_SLOT || r.act == A_OUTFIT; }  // a saved character, a saved outfit
std::vector<std::string> su_chips_of(const CcRow& r)
{
    if (r.kind == 7 || r.kind == 9) {  // (ui1: 9 a row of filter chips, "Show\x1fa|b|c" as 7)
        const auto k = r.text.find('\x1f');
        return cc_chips(k == std::string::npos ? r.text : r.text.substr(k + 1));
    }
    return cc_chips(r.text);
}
struct SuSet {
    std::string head, label, desc;
    int kind = 0;                    // 0 action, 1 on/off, 2 one of a group
    std::vector<int> rows;
    std::vector<std::string> chips;
};
std::vector<SuSet> su_settings()
{
    std::vector<SuSet> out;
    const char* const L[3] = {"A person's look", "Keep shop haircuts and tattoos", "Naked (to adjust the body)"};
    const char* const D[3] = {"On: the character wears the look of the person you picked (page Someone's look). Off: their own look.",
                              "Lucia's look can keep shop edits. To clear a hairstyle pick, use Hair > Follow game hairstyle.",
                              "Your character's clothes off until you switch this off (to adjust the body)."};
    for (int i = 0; i < 3; ++i) {
        SuSet s;
        s.head = "Look";
        s.label = L[i], s.desc = D[i], s.kind = 1, s.rows = {i}, s.chips = {"Off", "On"};
        out.push_back(s);
    }
    out.push_back({"Pictures", "Create preview pictures",
                   "Off keeps saved pictures and blocks new captures. On lets the editor take pictures from the game window.",
                   1, {3}, {"Off", "On"}});
    // The editor's own text. A pack is plugins/modmee_language.<code>.tsv (see ui_lang_*); the row is
    // left out while English is the only choice, but the button below is always there to look again.
    if (g_ui_language.packs.size() > 1) {
        SuSet s;
        s.head = "Language";
        s.label = "Language";
        s.desc = "The words the editor draws. Searching, saved names and file paths stay as they are.";
        s.kind = 2, s.rows = {4};
        for (const auto& p : g_ui_language.packs)
            s.chips.push_back(p.name);
        out.push_back(s);
    }
    out.push_back({"Language", "Look for language packs again",
                   "Reads plugins/modmee_language.*.tsv again, for a pack added or edited while the game runs.",
                   0, {5}, {}});
    return out;
}
// which of a setting's choices is set now (-1: none of them)
int su_setting_now(const SuSet& s)
{
    const int i = s.rows[0];
    if (i == 4) return g_ui_language.index_of(g_ui_language.code);
    if (i == 3) return g_cfg.f5_clean_cards ? 0 : 1;
    return (i == 0 ? g_cfg.enabled : i == 1 ? g_cfg.custom_looks : un_manual_on()) ? 1 : 0;
}
void su_settings_rows(CcView& v)
{
    v.keys = "Up/Down choose   Left/Right change   Enter: the next choice, or do it   PgUp/PgDn page   Esc or F5 close";
    const auto all = su_settings();
    std::string head;
    for (size_t i = 0; i < all.size(); ++i) {
        const SuSet& s = all[i];
        if (s.head != head)
            cc_row(v, 2, s.head), head = s.head;
        if (s.kind == 0) {
            cc_row(v, 0, s.label, A_SETTING, static_cast<int>(i));
            continue;
        }
        std::string t = s.label + "\x1f";
        for (size_t k = 0; k < s.chips.size(); ++k)
            t += (k ? "|" : "") + s.chips[k];
        cc_row(v, 7, t, A_SETTING, static_cast<int>(i), cc_flags(static_cast<int>(s.chips.size()), su_setting_now(s)));
    }
    if (all.empty())
        cc_row(v, 4, "Nothing to set here in this build.");
}
// a setting chosen: chip = which choice (-1: the next one, or do it)
void su_setting_press(int idx, int chip)
{
    const auto all = su_settings();
    if (idx < 0 || idx >= static_cast<int>(all.size()))
        return;
    const SuSet& s = all[idx];
    const int nc = static_cast<int>(s.chips.size()), now = su_setting_now(s);
    const int pick = s.kind == 0 ? 0 : chip >= 0 && chip < nc ? chip : (std::max(now, 0) + 1) % std::max(1, nc);
    const int i = s.rows[0];
    if (i == 4) {  // the editor's own text: a pack next to the plugin, or the built-in English
        const int ci = std::clamp(pick, 0, static_cast<int>(g_ui_language.packs.size()) - 1);
        const std::string want = g_ui_language.packs[ci].code;
        ini_set("language", want.empty() ? "en" : want);
        load_cfg(true);
        g_ui_language.load(want);  // the next drawing of a row shows it
        if (ui_lang_safe_code(g_cfg.language) != want && !(want.empty() && g_cfg.language == "en")) {
            g_cc_note = "Could not save the language setting.";
            return;
        }
        g_cc_note = g_ui_language.packs[ci].name;
        logf("creator: setting 'Language' -> %s", want.empty() ? "en" : want.c_str());
        return;
    }
    if (i == 5) {  // a pack added or edited while the game runs
        const std::string had = g_ui_language.code;
        g_ui_language.scan();
        g_ui_language.load(g_ui_language.known(had) ? had : std::string());  // its file gone: back to English
        g_cc_note = "Language packs found: " + std::to_string(g_ui_language.packs.size() - 1);
        logf("creator: %zu language pack(s) next to the plugin", g_ui_language.packs.size() - 1);
        return;
    }
    if (i == 3) {
        lk_write("f5_clean_cards", !pick);
        load_cfg(true);
        if (int(!g_cfg.f5_clean_cards) != pick) {
            g_cc_note = "Could not save picture settings.";
            return;
        }
    } else if (i < 2)
        g_lk_want[i].store(pick);
    else
        g_lk_naked.store(pick);
    g_cc_note = s.kind == 0 ? s.label + ": done" : s.label + ": " + s.chips[std::min(pick, nc - 1)];
    logf("creator: setting '%s' -> %s", s.label.c_str(), s.kind == 0 ? "pressed" : s.chips[std::min(pick, nc - 1)].c_str());
}
std::string cc_flags(int n, int on)
{
    std::string s(n, '0');
    if (on >= 0 && on < n)
        s[on] = '1';
    return s;
}
#include "wear_ui.inc"
#include "garment_rgb.inc"
#include "garment_live.inc"
bool importRunning=false, cancelImport=false, importPending=false;
#ifndef MODMEE_CHARACTER
namespace imported { void rows(CcView&); void press(int,int); }
#endif
void wd_close_player(const CcDoll& d)
{
    const auto& opening = g_cc_opening_outfit;
    if (opening.tracked && (!opening.actor || opening.actor != real_player_ptr() || opening.load != g_load_over_gen)) return;
    auto items = d.crossed ? std::vector<Item>{} : wd_close_list(d);
    if (!d.crossed && !wd_bare_for(d.who))
        items = body_preset::closing(std::move(items),opening.same_appearance() &&
                    opening.kit == g_cfg.source_kit && opening.clothes == g_cfg.source_clothes);
    if (!opening.same_appearance() || opening.kit != g_cfg.source_kit || opening.clothes != g_cfg.source_clothes ||
        opening.picks == g_wear.kinds || d.crossed ||
        g_game_open_tattoo_off != g_wear.tattoo_off || wd_bare_for(d.who) || orig_due_for(d.who)) {
        wd_exact_note(d.who, std::move(items));
        return;
    }
    // The copy can shed unrelated layers while an edit settles. Only a
    // confirmed change of selection gives its pieces authority over the player.
    g_wd_exact = {};
    const auto me = real_player_ped();
    if (!me.valid() || !exists(me) || items.size() < 8 || items.size() >= 255 ||
        !story_ok(d.who, items) || (g_cfg.enabled && g_stage == Stage::Ready && g_src_head && !contains(items, g_src_head)))
        return;
    const auto live = capture(me);
    if (live.size() < 8 || live.size() >= 255 || !story_ok(d.who, live) ||
        !opening.actor || opening.actor != real_player_ptr() || opening.load != g_load_over_gen)
        return;

    auto out = live;
    WearSet edits;
    for (int k = 0; k < WD_N; ++k) {
        const auto old = opening.picks.find(k);
        const auto now = g_wear.kinds.find(k);
        const bool own = now == g_wear.kinds.end();
        if (own && old == opening.picks.end()) continue;
        if (!own && old != opening.picks.end() && old->second == now->second) continue;

        // Own restores was. None clears all places of this kind. A toggle
        // removes only the withdrawn ID, even in a shared tattoo slot.
        const std::vector<Item> empty;
        const auto& was = g_wear.was.count(k) ? g_wear.was.at(k) : empty;
        const auto& before = old == opening.picks.end() ? was : old->second;
        const auto& after = own ? was : now->second;
        const auto belongs = [](Item i, Item choice) {
            if (i.h == choice.h) return true;
            const auto* kit = wd_piece_of_item(i.h);
            return kit && kit->h == choice.h;
        };
        bool added = false;
        for (const auto& x : after) {
            if (std::find(before.begin(),before.end(),x) != before.end()) continue;
            added = true;
            for (const auto& shown : items) {
                const bool fitted = k == 31 && !own && hairwear::active(d.who, g_wear);
                if (!belongs(shown, fitted ? Item{hairwear::choppy, WD_BASE} : x)) continue;
                for (auto& i : out)
                    if (i.h == shown.h) i = shown;
                edits.kinds[k].push_back(shown);
            }
        }
        if (added && !edits.has(k)) continue;  // refused replacement, keep the live choice
        if (!own && after.empty()) edits.kinds[k] = {};
        for (const auto& x : before)
            if (!wd_item_in(after,x.h))
                std::erase_if(out,[&](Item i){return belongs(i,x);});
    }
    // A place can hold several selected designs. Protect existing IDs
    // confirmed alongside the new pick, keeping the player's own variants.
    for (auto& [k, row] : edits.kinds) {
        if (!wd_stack(k) || row.empty() || !g_wear.has(k)) continue;
        for (const auto& x : out)
            if (wd_item_in(g_wear.kinds.at(k),x.h) && contains(items,x.h) && !wd_item_in(row,x.h) &&
                std::any_of(row.begin(),row.end(),[&](Item y){return wd_share_place(wd_places(y.h),wd_places(x.h));}))
                row.push_back(x);
    }
    out = wd_merge(out, edits, false, true);
    hairwear::trim(d.who, out, edits);
    if (wd_wrist_pending(d)) wd_apply_wrist(out);
    if (wd_cap_pending(d)) wd_apply_cap_undo(out, live);
    if (out.size() >= 255) return;
    wd_exact_note(d.who, std::move(out));
    if (g_wd_exact.who) g_wd_exact.before = live;
}
#include "ui1.inc"  // ui1 (12-11): the Character page, the loading curtain's steps
// ---- The played Lucia or Jason, with the editor closed: the pieces kept for the one standing in the world follow what
// the played body itself wears (issue 9). The close of the editor takes only the body and the size of the played one
// off its copy (cc_doll_tick: a copy read as him loses pieces; what was picked reaches him a moment later, through his
// look machine and the wardrobe keeper) - so a hairstyle, a beard, tattoos or clothes set while playing them never
// reached their record, and after a switch of character they stood in the world as they were last edited as the one
// not played. Read off the body only when it is theirs for sure and calm: their own model, their own look (a person's
// look needs that person's model in memory, which only the played one holds: such a record stays as it was), nothing
// loading, cut, swapped, with Naked on or on its way on, and three readings in a row the same. A record without a body
// (the character was never in the editor) is left alone: nothing of it is put on anyone.
uint64_t sk_model_of(uintptr_t ent);  // skin.inc
void wself_follow_tick()
{
    static double next = 0, calm_since = 0, wrote_at = -1e9;
    static uint32_t who_seen = 0;
    static std::vector<Item> last;
    static int same = 0;
    static double called_at = -1e9;
    const bool gap = g_now - called_at > 1.5;  // not called for a while: a loading or black screen (the tick stops before the editor's then)
    called_at = g_now;
    if (g_now < next && !gap)
        return;
    next = g_now + 0.5;
    const uint32_t who = g_who_played;
    const auto wait = [&] { calm_since = g_now, same = 0, last.clear(); };
    if (who != who_seen || gap) {  // (after a load the calm time starts anew: the game may still be dressing them)
        who_seen = who;
        wait();
    }
    if ((who != PERSCHAR_LUCIA && who != PERSCHAR_JASON) || g_cc.open || g_subj.on || g_bs_on || !who_fresh() || in_load() || un_manual_on() || shower_active(who) || game_layers(who) || wd_at_work()) {
        wait();
        return;
    }
    const bool whole = who == PERSCHAR_JASON ? ol_on() : g_cfg.enabled;
    if (who == PERSCHAR_JASON ? !(g_ol.loaded && g_ol.who == who && (ol_on() || g_ol.st == OlState::Off) &&
                                 !g_ol_back_real && !g_ol_kick_real && !g_ol.kill) :
        (whole && (g_stage != Stage::Ready || g_src_active != g_cfg.src_model))) {
        wait();  // a look is on its way on or off
        return;
    }
    {
        vise::NativeCall nc{};
        if (call(0x5729033625EDA6F2ULL, nc) && nc.return_bool()) {  // _IS_CUTSCENE_PLAYING: dressed for the cut
            wait();
            return;
        }
    }
    const auto me = real_player_ped();
    const uintptr_t mine = real_player_ptr();
    if (!me.valid() || !mine || sk_model_of(mine) != (who == PERSCHAR_LUCIA ? 0x6B13B6B43F959856ull : CC_DOLL_JASON)) {
        wait();
        return;
    }
    WorldSelf& w = wself_of(who);
    if (w.ctl.empty() || g_now - calm_since < 3.0 || g_cc_who != who || g_wear_cross)
        return;
    const auto by_piece = [](const Item& a, const Item& b) { return a.h != b.h ? a.h < b.h : a.v < b.v; };
    const std::vector<Item> worn = capture(me);
    // "Own look" can be what the look machine says while a person's look is still on the body (the way back did not
    // load or was refused: "the person's look stays on"; hers is still asked for). Then the pieces are not theirs: for
    // him a piece of the look that is none of his own is on him, for her neither her own head nor the editor's is.
    bool theirs = true;
    if (whole) {
        const auto& source = who == PERSCHAR_JASON ? g_ol.items : g_src_items;
        theirs = story_body::selected(story_body::inspect(worn),worn,source,look_selected_meshes(who),who);
    } else if (who == PERSCHAR_JASON) {
        for (const auto& i : worn)
            if (!ol_clothing(i.h) && contains(g_ol.items, i.h) && !contains(g_ol.own, i.h))
                theirs = false;
    } else
        theirs = !g_was_enabled && !coll_valid(g_pending);
    if (!whole) theirs = theirs && story_body::own(who, story_body::inspect(worn));
    // A temporary default during a switch is a valid story body but cannot replace a
    // confirmed editor choice. Wait for the selected pieces (same variant) to arrive.
    for (const auto& [kind, items] : g_wear.kinds)
        for (const auto& item : items)
            if (std::find(worn.begin(),worn.end(),item) == worn.end() &&
                !g_wd_readback.hidden(kind,item.h,worn)) theirs = false;
    if (!theirs) {
        wait();
        return;
    }
    std::vector<Item> now = worn;
    std::sort(now.begin(), now.end(), by_piece);
    if (now.size() < 10 || now != last) {
        same = now.size() < 10 ? 0 : 1;
        last = std::move(now);
        return;
    }
    if (++same < 3)
        return;
    same = 3;
    std::vector<Item> kept = w.items;
    std::sort(kept.begin(), kept.end(), by_piece);
    if (kept == last) {
        next = g_now + 1.0;  // the record is what they wear: looked at once a second
        return;
    }
    if (g_now - wrote_at < 5.0)
        return;
    const size_t before = w.items.size();
    w.items = worn;
    ++w.gen;
    wrote_at = g_now;
    wself_save(w);
    logf("world copy: %s's pieces follow the played body - %zu pieces kept for the one standing in the world (%zu before)", who == PERSCHAR_JASON ? "Jason" : "Lucia", w.items.size(),
         before);
}
// ---- shop-ui (12-10): "Surprise me" on every page, and saved outfits. Owner: "can we have a 'Surprise me' for each
// category including a complete everything 'Surprise me' that is absolutely random character" / "can we save custom
// outfits?". A random pick goes through the set as a pick on the page does (wd_note_was, gt_note_pick), so the keeper,
// Undo and the character file treat it as the owner's own pick.
void cc_random_body();
void cc_random_face();
int su_rand_i(size_t n) { return n ? static_cast<int>(std::min<size_t>(n - 1, static_cast<size_t>(cc_rand(0.f, 1.f) * static_cast<float>(n)))) : 0; }
bool su_chance(float p) { return cc_rand(0.f, 1.f) < p; }
// kind k's pieces for the body in the editor: its own sex only, whatever "Show pieces" says (the other sex's may not show)
std::vector<uint16_t> su_rand_pool(int k)
{
    std::vector<uint16_t> out;
    const int sex = wd_body_sex();
    const bool hat = k==31 && wd_worn_choice(wd_cur(),17)!=0;
    for (uint16_t i : wd_kind_list(k))
        if (wd_fits(wd::PIECES[i], sex) && wd_usable(wd::PIECES[i]) &&
            (k!=31 || !sex || hairfit::randomStyle(wd::PIECES[i].h,sex,hat)))
            out.push_back(i);
    return out;
}
// kind k of the set becomes v (empty: taken off), as a pick on the page makes it
void su_put(WearSet& w, int k, std::vector<Item> v)
{
    if (k < 0 || k >= WD_N || (v.empty() && !wd_can_none(k)))
        return;
    if (!v.empty() && wd_garment(k))
        wd_replace_conflicts(w,k,v.front());
    if (!w.has(k))
        wd_note_was(w, k);
    if (!g_pe.on)
        gt_note_pick(w, k, g_cc_who);
    if (k == 38) w.tattoo_off.clear();
    w.kinds[k] = std::move(v);
}
// one random piece of kind k (0: nothing of it for this body)
uint32_t su_rand_piece(int k)
{
    const auto pool = su_rand_pool(k);
    return pool.empty() ? 0 : wd::PIECES[pool[su_rand_i(pool.size())]].h;
}
bool su_put_one(WearSet& w, int k)
{
    const uint32_t h = su_rand_piece(k);
    if (h)
        su_put(w, k, {wd_catalog_item(h)});
    return h != 0;
}
// up to n random pieces of a kind that holds several, never two in one place
void su_put_some(WearSet& w, int k, int n)
{
    const auto pool = su_rand_pool(k);
    std::vector<Item> v;
    for (int t = 0; t < n * 8 && static_cast<int>(v.size()) < n && !pool.empty(); ++t) {
        const wd::Piece& p = wd::PIECES[pool[su_rand_i(pool.size())]];
        if (wd_item_in(v, p.h))
            continue;
        const auto pl = wd_places(p.h);
        if (!pl.empty() && std::any_of(v.begin(), v.end(), [&](const Item& x) { return wd_share_place(wd_places(x.h), pl); }))
            continue;
        v.push_back(wd_catalog_item(p.h));
    }
    su_put(w, k, std::move(v));
}
void su_maybe_some(WearSet& w, int k, float p, int n)  // with chance p some pieces, else none
{
    if (su_chance(p))
        su_put_some(w, k, n);
    else
        su_put(w, k, {});
}
// one of the kinds by weight, among those with pieces for this body (-1: none has any)
int su_pick_kind(std::initializer_list<std::pair<int, float>> ks)
{
    float sum = 0;
    for (const auto& [k, wt] : ks)
        if (!su_rand_pool(k).empty())
            sum += wt;
    float r = cc_rand(0.f, sum);
    for (const auto& [k, wt] : ks)
        if (!su_rand_pool(k).empty() && (r -= wt) <= 0)
            return k;
    return -1;
}
// everything of wardrobe page `page` (wear.inc WD_PAGES) at random, on the set of the body shown now. False: nothing
// changed (said in g_cc_note).
bool su_surprise_page(int page)
{
    WearSet& w = wd_cur();
    const int sex = wd_body_sex();
    switch (page) {
    case 0:  // hair and beard
        su_put_one(w, 31);
        su_put_one(w, 32);
        su_put_one(w, 35);
        if (sex != 1) {  // a man's: the beard, its colour, chest hair (a woman's body has none of them)
            if (su_chance(0.25f))
                su_put(w, 33, {});
            else
                su_put_one(w, 33);
            su_put_one(w, 34);
            if (su_chance(0.5f))
                su_put_one(w, 41);
            else
                su_put(w, 41, {});
        }
        return true;
    case 1:  // makeup and nails: made for a woman's face and hands - a man's body shows none of them (12-10 log)
        if (sex == 2) {
            g_cc_note = "Makeup and nails do not show on a man's body, so nothing was changed.";
            return false;
        }
        su_maybe_some(w, 36, 0.75f, 1 + su_rand_i(2));
        su_maybe_some(w, 37, 0.65f, 1);
        return true;
    case 2:  // tattoos
        su_maybe_some(w, 38, 0.85f, 2 + su_rand_i(5));
        return true;
    case 3: {  // clothes: a whole outfit - one top (and sometimes a layer over it) with pants, shorts or a skirt, or one
               // piece for the whole body; shoes. Underwear, swimwear, socks, gloves, bags and armour stay as they are.
        // Chosen first, put on after: a top or a bottom that cannot be found leaves the clothes as they were (never
        // a body left without them).
        const int full = su_chance(sex == 1 ? 0.25f : 0.06f) ? su_pick_kind({{8, 3.f}, {9, 1.f}, {29, 1.f}}) : -1;
        const uint32_t fp = full >= 0 ? su_rand_piece(full) : 0;
        // (the top kind by weight among those with pieces for this body: a kind with none for it must not end the pick)
        const int top = su_pick_kind({{0, 0.7f}, {1, 0.3f}}), over = su_chance(0.4f) ? su_pick_kind({{2, 1.f}, {3, 1.f}, {4, 1.5f}, {5, 0.3f}}) : -1;
        const int bot = sex == 1 ? su_pick_kind({{10, 1.8f}, {11, 1.2f}, {12, 1.f}}) : su_pick_kind({{10, 1.5f}, {11, 1.f}});
        const uint32_t tp = fp || top < 0 ? 0 : su_rand_piece(top), op = fp || over < 0 ? 0 : su_rand_piece(over), bp = fp || bot < 0 ? 0 : su_rand_piece(bot);
        const uint32_t sp = su_rand_piece(15);
        if (!fp && (!tp || !bp)) {
            g_cc_note = top < 0 || bot < 0 ? "No top or bottom for this body was found, so the clothes were left as they are."
                                           : "The wardrobe is still being read: try again in a few seconds.";
            return false;
        }
        for (int k : {0, 1, 2, 3, 4, 5, 8, 9, 29, 10, 11, 12, 14})
            su_put(w, k, {});
        if (fp)
            su_put(w, full, {wd_catalog_item(fp)});
        else {
            su_put(w, top, {wd_catalog_item(tp)});
            if (op)
                su_put(w, over, {wd_catalog_item(op)});
            su_put(w, bot, {wd_catalog_item(bp)});
        }
        if (sp)
            su_put(w, 15, {wd_catalog_item(sp)});
        return true;
    }
    case 4: {  // jewellery and accessories: now and then a hat or glasses, some jewellery; never a helmet
        const bool hat = su_chance(0.35f) && hairfit::randomStyle(wd_worn_choice(w,31),sex,true);
        if (hat)
            su_put_one(w, 17);
        else
            su_put(w, 17, {});
        su_put(w, 18, {});
        if (!hat && su_chance(0.04f))
            su_put_one(w, 19);
        else
            su_put(w, 19, {});
        if (su_chance(0.35f))
            su_put_one(w, 20);
        else
            su_put(w, 20, {});
        if (!hat && su_chance(0.08f))
            su_put_one(w, 21);
        else
            su_put(w, 21, {});
        su_maybe_some(w, 22, 0.4f, 1);
        su_maybe_some(w, 23, 0.45f, 1);
        su_maybe_some(w, 24, 0.25f, 1);
        su_maybe_some(w, 25, 0.25f, 1 + su_rand_i(2));
        su_maybe_some(w, 39, sex == 1 ? 0.5f : 0.3f, 1 + su_rand_i(2));
        if (su_chance(0.05f))
            su_put_one(w, 40);
        else
            su_put(w, 40, {});
        return true;
    }
    default:
        return false;
    }
}
void su_surprise_wd(int page)
{
    if (page < 0 || page >= WD_NPAGES)
        return;
    su_prev_back("surprise");
    if (!su_surprise_page(page))
        return;
    static const char* const what[] = {"hair", "makeup and nails", "set of tattoos", "outfit", "set of accessories"};
    wd_changed(std::string("Surprise: a random ") + (page < 5 ? what[page] : "pick") + " (again for another; Undo goes back).");
    logf("creator: surprise me - %s", WD_PAGES[page].tab);
}
// a body part page: every slider of it at random (most near the middle, a few far out)
void su_surprise_part()
{
    if (g_cc.page < 0 || g_cc.page >= static_cast<int>(g_cc_groups.size()) || g_pe.on)
        return;
    cc_mark(-9);
    int n = 0;
    for (const CcCtl* c : cc_page_ctls()) {
        const float r = (cc_rand(-1.f, 1.f) + cc_rand(-1.f, 1.f)) * 0.5f;
        if (const CcPair* p = cc_pair_of(c->id); p && p->m == c->id) {
            float lo = 0, hi = 0;
            cg_pair_range(p->m, p->l, lo, hi);
            const float want = std::round((r < 0 ? -r * lo : r * hi) * 0.6f * 100.f) / 100.f;
            cg_pair_add(p->m, p->l, want - cg_pair(p->m, p->l), false, false);
        } else {
            g_cc_over[c->id] = std::clamp(std::round((cc_base_of(c->id) + r * 0.5f) * 100.f) / 100.f, CC_MIN_CTL, CC_MAX_CTL);
            cc_retry_slider(c->id, false);
        }
        ++n;
    }
    cc_touch();
    const std::string& g = g_cc_groups[g_cc.page];
    g_cc_note = "Surprise: " + std::to_string(n) + " random sliders on " + (g == CC_UNNAMED ? std::string("More sliders") : g) + " (again for another; Undo goes back).";
    logf("creator: surprise me - %d sliders of '%s'", n, g.c_str());
}
// The whole character: someone's look (anyone the People page's filters show), a random face, body, size, skin tone and
// every wardrobe page.
// SURPRISE (12-11, the owner: "still shows all the glitchy swapping and twitching, and also sometimes does not apply
// properly"): ONE change per press. Until now the face and the body went on at the press (on the look still worn), the
// look a second later and the clothes half a second after it: three or four re-dresses in view. And a press while the
// look machine was still busy with the pick before lost its person without a word (ol_ask's "still busy" is a note
// only): the face and the body of the press went on the other look, and the clothes waited 25 s for a look nobody had
// asked for (log 12-11 09:51:17 "look Hotel Bartender": no "asked for the look of" line, no clothes line).
// Now the press only chooses the person; the look is asked for as soon as the look machine can take it (st 1), and
// when it is on (st 2) the rest goes on in one tick: face, body, size, skin tone and the clothes of every page as ONE
// wardrobe write. The view is held from the press until the copy shows all of it (st 3, su_cover).
struct SuSurprise {
    bool on = false;
    int st = 0;  // 1 the look is still to be asked for, 2 it is on its way, 3 all is written: the copy settles
    double at = 0, ready = 0, asked_at = 0, try_at = 0, off_at = 0, done_at = 0, calm_at = 0;
    int want = -9, tries = 0;
    uint32_t who = 0;
    size_t undo_n = 0;
    bool cover = false;
    std::string name;
} g_su_surp;
void tw_tick();                          // twin.inc: every tick, after the editor's copy
void tw_hold(bool on, const char* why);  // (below) the editor's twin copy shows the last settled state meanwhile (edit_twin=1)
// The view is held while a Surprise is on its way: the in-between steps are not for the eye.
// The view cover (viewcover.h) holds a still from the press until the whole change is on the copy: the look that
// comes first is asked for through cc_pick_person, whose own hold would let go as soon as the look is on - before the
// face, the body and the clothes are written (cc_pick_hold_tick leaves the release to us while we cover).
void su_cover(bool on)
{
    SuSurprise& s = g_su_surp;
    if (s.cover == on)
        return;
    s.cover = on;
    if (on)
        vc_hold("surprise", 8.0);
    else
        vc_release("the surprise is on the editor's copy");
    tw_hold(on, "surprise");
}
bool su_covering() { return g_su_surp.cover; }
void su_surprise_cancel()
{
    g_su_surp.on = false, g_su_surp.st = 0;
    su_cover(false);
}
void su_surprise_drop(const std::string& why, const std::string& note)
{
    logf("creator: surprise - nothing was changed: %s", why.c_str());
    if (!note.empty())
        g_cc_note = note;
    su_surprise_cancel();
}
// the look machines cannot take a pick now (Jason's: ol_ask refuses while it works, while its hidden copy still
// stands, and while everyone is read) / are still putting one on
bool su_look_busy(bool to_ask)
{
    if (to_ask && cc_other() && ((g_ol.src.valid() && g_ol.ours) || hv_on()))
        return true;
    return ol_busy() || (g_who_played != 0x072B3FF4u && g_cfg.enabled && (g_bc_want.load() != -1 || g_stage == Stage::WaitModel || g_stage == Stage::BuildSrc));
}
void su_surprise_clothes()
{
    for (int pg = 0; pg < WD_NPAGES; ++pg)
        if (!(pg == 1 && wd_body_sex() == 2))
            su_surprise_page(pg);
}
// everything but the look, in one tick: on the look (and the body) that is on now
void su_surprise_compose()
{
    SuSurprise& s = g_su_surp;
    body_preset::select({});  // the explicit whole-character action replaces the body too
    wd_sex_sync();  // the wardrobe set of the body that look has
    su_prev_back("surprise");
    const size_t un = g_cc_undo.size();
    cc_random_face();
    cc_random_body();
    while (g_cc_undo.size() > un)  // the face and the body mark their own steps: one Undo takes all of it back
        g_cc_undo.pop_back();
    if (g_cc_undo.size() == s.undo_n)
        g_cc_undo_key = -10;
    const float lo = cc_other() ? std::max(cc_size_base(), CC_MIN_SIZE) : CC_MIN_SIZE;  // (never below the adults' floor)
    g_cc_size = su_chance(0.5f) ? std::round(cc_rand(lo, lo + (CC_MAX_SIZE - lo) * 0.6f) * 1000.f) / 1000.f : 0.f;
    g_cc_warmth = 0;
    g_cc_skin = su_chance(0.4f) ? 5 * static_cast<int>(std::lround(cc_rand(-8.f, 8.f))) : 0;
    cc_touch();
    su_surprise_clothes();
    g_su_reselect = true;  // the page goes to what the Surprise put on (the row chosen before would be tried on over it)
    wd_changed("Surprise: " + s.name + " with a random face, body and clothes (again for another; Undo goes back).");
    logf("creator: surprise me - the whole character: look %s, size %.3f, skin tone %d %%; face, body and the clothes of %zu wardrobe kinds in one write, %.2f s after the press",
         s.name.c_str(), g_cc_size, g_cc_skin, wd_cur().kinds.size(), g_now - s.at);
    s.st = 3, s.done_at = g_now, s.calm_at = 0;
}
void su_surprise_tick();
void su_surprise_all()
{
    if (g_pe.on) {
        g_cc_note = "For a person of the world, use 'Surprise me' on each page.";
        return;
    }
    SuSurprise& s = g_su_surp;
    su_prev_back("surprise");
    g_su_reselect = true;  // (and not tried on again while the look comes: the header button leaves the row chosen)
    if (g_cc.page != P_PEOPLE && !g_cc.search.empty()) {  // typed on another page (a wardrobe kind's pieces), not whose look: it goes, as
        g_cc.search.clear();                             // when another character is chosen. Kept, it narrowed the people below and its
        ++g_cc.top, g_cc.sel = 0;                        // first piece was tried on over the Surprise (the People page's search stays)
    }
    lc_cancel();  // (a person's own clothes never come first: the Surprise picks its own)
    const bool again = s.on && s.st != 3;  // pressed again before the press before was written: that one is dropped
    if (!again) {
        if (cc_mark(-10))
            g_cc_undo.back().look_ok = true;  // this step can change the person: Undo puts the one before back on
        s.undo_n = g_cc_undo.size();
    }
    g_full_model = 0;
    cc_head_pick_end();
    int want = -9;
    if (!(cc_other() && g_cc_who != PERSCHAR_JASON)) {
        const auto ppl = cc_face_people();
        if (!ppl.empty())
            want = ppl[su_rand_i(ppl.size())];
    }
    const bool busy = su_look_busy(false);
    const bool new_look = want >= 0 && (busy || want != cc_look_now());
    s.on = true, s.at = g_now, s.want = want, s.who = g_cc_who, s.ready = 0, s.tries = 0, s.try_at = 0, s.off_at = 0;
    s.name = want >= 0 ? g_people[want].second : std::string("this look");
    su_cover(true);
    if (!new_look) {  // the look stays: all of it now
        su_surprise_compose();
        return;
    }
    s.st = 1;
    g_cc_note = "Surprise: taking the look of " + s.name + " - the face, the body and the clothes come with it.";
    logf("creator: surprise asked - the whole character: look %s%s%s", s.name.c_str(),
         su_look_busy(true) ? " (the look machine is busy with the pick before: asked for when it is free)" : "", again ? " (pressed again: the press before is dropped)" : "");
    su_surprise_tick();  // asked for at once when the look machine is free
}
void su_surprise_tick()
{
    SuSurprise& s = g_su_surp;
    if (!s.on)
        return;
    if (g_cc_who != s.who || g_pe.on || (!g_cc.open && s.st != 3)) {
        su_surprise_drop(g_cc.open ? "another character is in the editor" : "the editor closed before the look was on", "");
        return;
    }
    if (s.st == 1) {  // the look is still to be asked for
        if (su_look_busy(true) || g_now < s.try_at) {
            if (g_now - s.at > 8.0)
                su_surprise_drop("the look machine was busy for 8 s, the look of " + s.name + " could not be asked for",
                                 "Surprise: still busy with the choice before - try again in a moment.");
            return;
        }
        const size_t un = g_cc_undo.size();
        cc_pick_person(s.want);
        while (g_cc_undo.size() > un)
            g_cc_undo.pop_back();
        const bool taken = !cc_other() || (g_ol.model == vise::game::model_hash64(g_people[s.want].first.c_str()) && (ol_busy() || ol_on()));
        if (!taken) {
            if (++s.tries >= 3)
                su_surprise_drop("the look of " + s.name + " was not taken by the look machine (3 tries)", "Surprise: that look could not be taken - try again.");
            else
                s.try_at = g_now + 0.5;
            return;
        }
        if (g_now - s.at > 0.05)
            logf("creator: surprise - the look of %s is asked for now, %.2f s after the press", s.name.c_str(), g_now - s.at);
        g_cc_note = "Surprise: taking the look of " + s.name + " - the face, the body and the clothes come with it.";
        s.st = 2, s.asked_at = g_now, s.ready = 0, s.off_at = 0;
        return;
    }
    if (s.st == 2) {  // the look is on its way
        const bool busy = su_look_busy(false);
        if (busy || cc_look_now() != s.want) {
            s.ready = 0;
            if (busy)
                s.off_at = 0;
            else if (s.off_at == 0)
                s.off_at = g_now;
            if (!busy && g_now - s.off_at > 2.0)  // the look machine rests on another look: this one could not be taken
                su_surprise_drop("the look of " + s.name + " did not come (the look machine rests on another one)", "Surprise: that look could not be taken - try again.");
            else if (g_now - s.asked_at > 25)
                su_surprise_drop("the look of " + s.name + " did not come in 25 s", "Surprise: the look did not come in 25 s, so nothing else was changed.");
            return;
        }
        if (s.ready == 0) {
            s.ready = g_now;
            return;
        }
        if (g_now - s.ready < 0.5)  // (the wardrobe set for that body is in place: wd_sex_sync runs every tick)
            return;
        su_surprise_compose();
        return;
    }
    // st 3: all is written. The view is let go when the copy shows it: the wardrobe's write is on, the body is the
    // character's, and nothing moved for 0.3 s (6 s at most). One read of the copy then says what of the set it shows.
    const CcDoll& d = g_doll;
    const double t = g_now - s.done_at;
    const bool copy = g_subj.on && d.st == CcDoll::On;
    const bool calm = t > 0.3 && !su_look_busy(false) &&
                      (copy ? !d.veiled && d.mir == 0 && !wd_copy_asking() && (g_subj.cross || subj_body_ready()) : !d.want || d.st == CcDoll::Off);
    if (!calm)
        s.calm_at = 0;
    else if (s.calm_at == 0)
        s.calm_at = g_now;
    if (!(calm && g_now - s.calm_at >= 0.3) && t <= 6.0 && g_cc.open)
        return;
    int picked = 0, shown = 0;
    std::vector<uint32_t> left;
    if (copy && in_owner_script(d.owner) && exists(d.h)) {
        const auto cur = capture(d.h);
        for (const auto& kv : wd_cur().kinds)
            for (const Item& i : kv.second) {
                ++picked;
                if (contains(cur, i.h))
                    ++shown;
                else
                    left.push_back(i.h);
            }
    } else if (copy && g_cc.open && t <= 6.5)
        return;  // (read from the copy's own script)
    logf("creator: surprise done - %.2f s after the press, %.2f s after the write%s; the copy shows %d of the %d pieces of the wardrobe set%s%s", g_now - s.at, t,
         calm ? "" : " (not calm: let go after 6 s)", shown, picked, left.empty() ? "" : "; not shown: ", left.empty() ? "" : wd_names(left).c_str());
    s.on = false, s.st = 0;
    su_cover(false);
}

// ---- Saved outfits: the Clothes and the Jewellery and accessories pages as worn now, one small file each
// (modmee_saved\outfit_<n>.txt). They go on any body of the same sex: Lucia, Jason, a look of either, a person of the world.
#include "outfitlib.inc"
void su_outfit_new()
{
    // what the outfit pages show now: a kind picked as it is picked, the others as worn (their catalog pieces)
    const WearSet& w = wd_cur();
    WearSet o;
    for (int pg : SU_OUTFIT_PAGES)
        for (int k : WD_PAGES[pg].kinds) {
            if (w.has(k)) {
                o.kinds[k] = w.kinds.at(k);
                continue;
            }
            std::vector<Item> v;
            for (const auto& i : wd_worn_in(g_wd_seen, k))
                if (const wd::Piece* p = wd_piece_of_item(i.h); p && p->cat == k && !wd_item_in(v, p->h))
                    v.push_back(Item{p->h, p->h == i.h && i.v ? i.v : WD_BASE});  // worn in another variant (e.g. shoes 1e2f0834): kept as worn
            if (!v.empty())
                o.kinds[k] = std::move(v);
        }
    int pieces = 0;
    for (const auto& [k, v] : o.kinds)
        pieces += static_cast<int>(v.size());
    if (!pieces) {
        g_cc_note = "Nothing to save yet: pick clothes on the Clothes page first.";
        return;
    }
    std::string label;  // its main pieces, for the list
    for (int k : {8, 9, 29, 7, 0, 1, 2, 3, 4, 10, 11, 12, 15}) {
        const auto it = o.kinds.find(k);
        if (it == o.kinds.end() || it->second.empty() || std::count(label.begin(), label.end(), ',') >= 2)
            continue;
        if (const wd::Piece* p = wd_find(it->second[0].h))
            label += (label.empty() ? "" : ", ") + wd_label(*p);
        else if (const WdExtra* x = wd_extra(it->second[0].h))
            label += (label.empty() ? "" : ", ") + x->label;
    }
    if (label.empty())
        label = std::to_string(pieces) + " pieces";
    const int n = su_outfit_write_new(o,wd_body_sex(),label);
    if (!n) return;
    g_cc_note = "Saved as outfit " + std::to_string(n) + ": " + label + ".";
    logf("creator: outfit %d saved (%d pieces, body %d): %s", n, pieces, wd_body_sex(), label.c_str());
}
void su_outfit_load(int n)
{
    WearSet o;
    int sex = 0;
    std::string label;
    uint32_t fp=0;
    if (!su_outfit_read(n, o, sex, label, &fp) || !fp || fp!=su_outfit_listed(n)) {
        su_outfits_scan(true);
        g_cc_note="Outfit changed. Select it again.";
        return;
    }
    const int body = wd_body_sex();
    if (sex && body && sex != body) {
        g_cc_note = "Outfit " + std::to_string(n) + " was made for a " + (sex == 1 ? "woman's" : "man's") + " body, so it does not go on this one.";
        return;
    }
    g_su_outfit_last={n,fp};
    su_prev_back("outfit");
    WearSet& w = wd_cur();
    for (int pg : SU_OUTFIT_PAGES)
        for (int k : WD_PAGES[pg].kinds) {
            const auto it = o.kinds.find(k);
            if (it != o.kinds.end())
                su_put(w, k, it->second);
            else
                w.kinds.erase(k);  // not in the outfit: the character's own again
        }
    wd_changed("Outfit " + std::to_string(n) + " is on: " + label + ".");
    logf("creator: outfit %d put on (%s)", n, label.c_str());
}
// ---- People's outfits (issue #16, 12-11: "Hitman's clothes for Jason ... if already added can't find them anywhere"):
// the clothes of a person of the list as ONE pick on the Outfits page. Their pieces were offered before only one by one,
// at the end of each category's long list ("Hitman's jacket", "Hitman's top"). Made from the people's own pieces the
// wardrobe already offers (g_wd_extra, wear_ui.inc), in the variant they wear (the Hitman's brown jacket): no game read.
// Only their own pieces are known here - a catalog piece they also wear is not - so the other kinds stay as worn (None on
// the Clothes page takes a piece off). The picks are ordinary wardrobe picks, one Undo step (the saved outfits' way).
struct SuPpOutfit {
    std::string who, low;      // "Hitman", "hitman"
    std::vector<uint32_t> xs;  // g_wd_extra: their pieces of the outfit pages' kinds
    uint8_t sex = 0;           // the catalog's way: 1 men, 2 women, 0 anyone
    int clothes = 0;           // of them, pieces of the Clothes page
};
std::vector<SuPpOutfit> g_su_pp;
size_t g_su_pp_of = 0;  // g_wd_extra's size they were made from
void su_pp_build()
{
    if (!g_wd_extra_done || g_su_pp_of == g_wd_extra.size())
        return;
    g_su_pp_of = g_wd_extra.size();
    g_su_pp.clear();
    std::unordered_map<uint64_t, size_t> at;  // owner -> g_su_pp
    for (size_t i = 0; i < g_wd_extra.size(); ++i) {
        const WdExtra& x = g_wd_extra[i];
        if (x.stock) continue;  // alternate choices are not extra parts of a person's outfit
        const size_t cut = x.label.rfind("'s ");
        if (!x.model || x.h == WD_LUCIA_HAIR || !su_outfit_kind(x.kind) || cut == std::string::npos || cut == 0)
            continue;
        auto [it, fresh] = at.emplace(x.model, g_su_pp.size());
        if (fresh) {
            SuPpOutfit o;
            o.who = x.label.substr(0, cut);
            o.low = wd_lower(o.who);
            o.sex = x.sex;
            g_su_pp.push_back(std::move(o));
        }
        SuPpOutfit& o = g_su_pp[it->second];
        o.xs.push_back(static_cast<uint32_t>(i));
        for (int k : WD_PAGES[3].kinds)
            if (k == x.kind)
                ++o.clothes;
    }
    // an outfit is two pieces of clothes or more (a person with only a ring of their own is no outfit)
    g_su_pp.erase(std::remove_if(g_su_pp.begin(), g_su_pp.end(), [](const SuPpOutfit& o) { return o.clothes < 2; }), g_su_pp.end());
    std::stable_sort(g_su_pp.begin(), g_su_pp.end(), [](const SuPpOutfit& a, const SuPpOutfit& b) { return a.who < b.who; });
    logf("creator: people's outfits - %zu people with 2 or more pieces of clothes of their own (of %zu own pieces)", g_su_pp.size(), g_wd_extra.size());
}
// what of it goes on this body: kind -> pieces; the words for the row ("jacket, top, pants, shoes, glasses")
int su_pp_pick(const SuPpOutfit& o, int sex, std::map<int, std::vector<Item>>* picks, std::string* words)
{
    int n = 0;
    for (uint32_t xi : o.xs) {
        const WdExtra& x = g_wd_extra[xi];
        if (!wd_fits_sex(x.sex, sex))
            continue;
        if (picks) {
            auto& v = (*picks)[x.kind];
            if (wd_item_in(v, x.h))
                continue;
            v.push_back(Item{x.h, x.v});
        }
        ++n;
        if (words) {
            const size_t cut = x.label.rfind("'s ");
            const std::string w = cut == std::string::npos ? x.label : x.label.substr(cut + 3);
            if (words->find(w) == std::string::npos)
                *words += (words->empty() ? "" : ", ") + w;
        }
    }
    return n;
}
void su_pp_put(int i)
{
    if (i < 0 || static_cast<size_t>(i) >= g_su_pp.size())
        return;
    const SuPpOutfit& o = g_su_pp[static_cast<size_t>(i)];
    wd_sex_sync();
    const int sex = wd_body_sex();
    std::map<int, std::vector<Item>> picks;
    std::string words, put;
    const int n = su_pp_pick(o, sex, &picks, &words);
    if (!n) {
        g_cc_note = o.who + "'s clothes are made for a " + (sex == 1 ? "man's" : "woman's") + " body, so they do not go on this one.";
        return;
    }
    su_prev_back("people's outfit");
    WearSet& w = wd_cur();
    char b[16];
    for (auto& [k, v] : picks) {
        for (const auto& it : v)
            snprintf(b, sizeof b, "%08x ", it.h), put += b;
        su_put(w, k, std::move(v));
    }
    wd_changed(o.who + "'s outfit is on: " + words + ". The rest stays as it was worn (None on the Clothes page takes a piece off); Undo goes back.");
    logf("creator: people's outfit - %s: %d pieces of theirs picked once as wardrobe picks (%s), body %d", o.who.c_str(), n, put.c_str(), sex);
}
// Direct picks take the complete donor. Copy clothes and Surprise Me
// keep their separate wardrobe actions. Commit edits only on readback.
struct LookClothes {
    bool on = false;
    double at = 0, ready = 0;
    int want = -9;       // g_people index, -2: the nearest person
    uint32_t who = 0;
    uint64_t target = 0;
    std::unique_ptr<CcSnap> prior;
    uintptr_t submitted = 0;
    double settle = 0;
} g_lc;
void full_target(uint32_t who, uint64_t model)
{
    if (!g_lc.on || !model || who != g_lc.who || g_cc_who != who) return;
    if (g_lc.want >= 0) {
        const auto& hashes = cc_people_hashes();
        if (size_t(g_lc.want) >= hashes.size() || hashes[g_lc.want] != model) return;
    }
    g_lc.target = model;
}
bool full_pending(uint32_t who)
{
    return g_lc.on && g_lc.target && who == g_lc.who && g_cc_who == who && !g_pe.on &&
           (who == PERSCHAR_JASON ? g_ol.model : g_cfg.src_model) == g_lc.target;
}
bool full_pick(uint32_t who, uint64_t model)
{
    return model && who == g_cc_who && !g_pe.on &&
           (full_pending(who) ? model == g_lc.target : model == g_full_model);
}
uint64_t lc_model() { return cc_other() ? (g_cc_who == PERSCHAR_JASON && ol_on() ? g_ol.model : 0) : (g_cfg.enabled ? g_cfg.src_model : 0); }
void lc_cancel() { live_cancel(); g_lc = {}; }
// before the look is asked for (the Undo step holds the look and the clothes from before)
void lc_arm(int want)
{
    lc_cancel();
    if (g_pe.on || (g_cc_who != PERSCHAR_LUCIA && g_cc_who != PERSCHAR_JASON) || want >= int(g_people.size()))
        return;
    if (!g_cfg.look_clothes) { g_full_model = 0; return; }
    su_prev_back("full look");
    su_surprise_cancel();
    g_lc.on = true;
    g_lc.at = g_now;
    g_lc.want = want;
    g_lc.who = g_cc_who;
    g_lc.prior = std::make_unique<CcSnap>(cc_snap_take());
    full_snapshot(*g_lc.prior);
}
void lc_put(uint64_t model, const std::string& name, const std::vector<Item>* outfit=nullptr)
{
    if (!outfit && (cc_other() ? ol_cross() : (src_default() || src_clothes()))) {
        logf("creator: their clothes too - nothing to pick for %s: this look brings its clothes by itself", name.c_str());
        return;
    }
    wd_sex_sync();
    su_prev_back("their clothes");
    std::vector<Item> all;
    if (outfit)
        all = *outfit;
    else if (!cc_other())
        all = g_src_items;
    else if (PersonRead r; person_load(model, r))
        all = r.items;
    const int sex = wd_body_sex();
    std::map<int, std::vector<Item>> picks;
    std::unordered_set<int> held;  // kinds with a piece of theirs that is in no wardrobe table: left as they are
    bool blind = false;  // such a piece of no known kind: no kind is emptied
    std::string put, skipped;
    int n = 0, nskip = 0;
    for (const auto& i : all) {
        if (!ol_clothing(i.h) || std::binary_search(std::begin(zt::CHILD_ITEMS), std::end(zt::CHILD_ITEMS), i.h))
            continue;
        int k = -1;
        Item pick{};
        bool ok = false;
        if (const wd::Piece* p = wd_piece_of_item(i.h)) {
            k = p->cat;
            pick = Item{p->h, p->h == i.h && i.v ? i.v : WD_BASE};
            ok = wd_fits(*p, sex) && wd_usable(*p);
        } else if (const WdExtra* x = wd_extra(i.h)) {
            k = x->kind;
            pick = Item{x->h, x->v};
            ok = wd_fits_sex(x->sex, sex);
        }
        char b[48];
        if (ok && k >= 0 && su_outfit_kind(k)) {
            auto& v = picks[k];
            if (!wd_item_in(v, pick.h)) {
                v.push_back(pick);
                ++n;
                snprintf(b, sizeof b, "%08x ", pick.h);
                put += b;
            }
            continue;
        }
        const int kk = k >= 0 ? k : wd_kind_of(i.h);
        if (kk >= 0)
            held.insert(kk);
        else
            blind = true;
        ++nskip;
        snprintf(b, sizeof b, "%08x(kind %d) ", i.h, kk);
        skipped += b;
    }
    if (!n) {
        g_cc_note = "No compatible wardrobe pieces from " + name + ". Nothing changed.";
        logf("creator: their clothes too - %s: nothing picked%s%s", name.c_str(),
             skipped.empty() ? " (their record holds no clothes)" : "; in no wardrobe table, their kinds are left as they are: ", skipped.c_str());
        return;
    }
    WearSet& w = wd_cur();
    int none = 0;
    for (int pg : SU_OUTFIT_PAGES)
        for (int k : WD_PAGES[pg].kinds) {
            const auto it = picks.find(k);
            if (it != picks.end())
                su_put(w, k, it->second);
            else if (!outfit && pg == 3 && !blind && !held.count(k) && wd_can_none(k) &&
                     (w.has(k) ? !w.kinds.at(k).empty() : !wd_worn_in(g_wd_seen, k).empty())) {
                su_put(w, k, {});  // a kind of clothes they do not wear: off (the wardrobe's "None")
                ++none;
            }
        }
    std::string note = name + "'s clothes too: " + std::to_string(n) + (n == 1 ? " piece" : " pieces");
    if (nskip)
        note += ", " + std::to_string(nskip) + " not in the wardrobe (left as it was)";
    if (outfit) wd_changed("Copied " + std::to_string(n) + " compatible pieces from " + name + ". Undo restores your outfit.");
    else wd_changed(note + ". Undo goes back; 'Their clothes too' Off keeps the clothes.");
    logf("creator: their clothes too - %s: %d pieces picked once as wardrobe picks (%s), %d kinds of clothes emptied%s%s%s", name.c_str(), n,
         put.c_str(), none, blind ? " (none: a piece of theirs is of no known kind)" : "",
         skipped.empty() ? "" : "; in no wardrobe table, their kinds are left as they are: ", skipped.c_str());
}
// Explicit clothing-only copy. Never ask for a model change, and never clear a
// category when the donor had no compatible piece for that category.
void lc_copy(const CcRow& r)
{
    if (g_cc.page!=P_PEOPLE || !r.copyClothes || g_pe.on || g_cc_head_pick) return;
    if (!g_wd_slots_done || !g_wd_extra_done || ol_busy() || g_bc_want.load()!=-1) {
        g_cc_note="Still loading the look or wardrobe. Try again in a moment.";
        return;
    }
    PersonRead donor;
    if (r.act==A_NEAREST) {
        const auto me=real_player_ped();
        uintptr_t p=0;
        vise::NativeHandle person{};
        float distance=0;
        const auto skip=g_near_skip;
        const auto skipModel=g_near_skip_model;
        g_near_skip={cc_doll_ptr()};
        g_near_skip_model=CC_DOLL_JASON;
        const bool found=me.valid() && nearest_person(me,p,person,donor.model,distance);
        g_near_skip=skip;
        g_near_skip_model=skipModel;
        if (!found || !p) { g_cc_note="Move within 4 m of a person first."; return; }
        donor.items=capture(person);
        std::string why;
        if (donor.items.empty() || model_child(donor.model) || !src_adult(donor.items,p,donor.model,why)) {
            g_cc_note="Cannot verify this person's outfit. Nothing changed.";
            return;
        }
    } else if (r.act==A_PERSON && r.arg>=0 && size_t(r.arg)<g_people.size()) {
        const uint64_t m=vise::game::model_hash64(g_people[r.arg].first.c_str());
        if (!m || model_child(m) || !person_load(m,donor)) {
            g_cc_note="No verified outfit for "+r.text+" yet. Use Read everyone once on Saved characters.";
            return;
        }
    } else return;
    lc_cancel();
    lc_put(donor.model,r.text,&donor.items);
}
bool gt_preview_piece(const Item& i);
bool full_reselect(uint32_t who)
{
    return full_pending(who) && g_lc.prior && g_lc.prior->full == g_lc.target;
}
// A matching head and torso already belong to this actor before a reselect.
// Wait for the donor clothes too. After a successful request the game can
// keep an extra layer or remap a variant, but missing garments are not proof.
bool lc_clothes_ready(const std::vector<Item>& worn, bool lucia)
{
    if (!full_reselect(g_lc.who)) return true;
    const auto want = lucia ? want_from_plain(worn) : person_cloth(g_lc.target);
    if (gt_same_clothes(worn, want)) return true;
    if (lucia && g_lc.submitted != player_ptr()) return false;
    if (!g_lc.settle) g_lc.settle = g_now + 1.5;
    if (g_now < g_lc.settle) return false;
    for (const auto& i : want)
        if (gt_preview_piece(i) && !contains(worn, i.h)) return false;
    return true;
}
void lc_tick()
{
    LookClothes& s = g_lc;
    if (!s.on)
        return;
    if (g_cc_who != s.who || g_pe.on) {
        lc_cancel();
        logf("full look: cancelled after character change");
        return;
    }
    const bool lucia = s.who == PERSCHAR_LUCIA;
    const bool busy = lucia ? (g_bc_want.load() != -1 || g_stage == Stage::WaitModel || g_stage == Stage::BuildSrc) : ol_busy();
    const uint64_t m = lc_model();
    if (g_now - s.at > 25 || (!s.target && !busy && g_now - s.at > 3)) {
        lc_cancel();
        g_cc_note = "Could not confirm the new look. Your previous edits were kept.";
        return;
    }
    if (busy || !m || m != s.target || !s.prior || !full_pending(s.who)) return;
    if (cc_doll_mirroring() || wd_copy_asking()) return;
    if (lucia && (g_stage != Stage::Ready || g_src_active != m || g_src_force || coll_valid(g_pending))) return;
    if (g_now < s.ready) return;
    s.ready = g_now + 0.1;
    const auto& source = lucia ? g_src_items : g_ol.items;
    if (source.empty()) return;
    const auto worn = capture(player_ped());
    if (worn.empty() || !story_body::selected(story_body::inspect(worn), worn, source, look_selected_meshes(s.who), s.who)) return;

    if (!lc_clothes_ready(worn, lucia)) return;

    // Commit once, after the selected body comes back from the actual actor.
    // Clear the new body's overrides, not the other character or other sex.
    wd_sex_sync();
    g_cc_undo.push_back(std::move(*s.prior));
    if (g_cc_undo.size() > 60) g_cc_undo.erase(g_cc_undo.begin());
    g_cc_redo.clear();
    g_cc_undo_key = 0;
    g_full_model = m;
    lc_cancel();
    wd_copy_reset();
    g_wear = {};
    g_cc_head = 0;
    g_full_edit = ++g_wd_gen;
    g_wd_changed_in_subj = true;
    g_su_reselect = true;
    cc_snap_put(cc_snap_base(), true);
    g_next = g_now;
    g_cc_note = "Full look applied. Undo restores your previous look and edits.";
    logf("full look: %08x model %016llx verified on actor, %zu source items, %zu worn, previous edits saved for undo",
         g_cc_who, (unsigned long long)m, source.size(), worn.size());
}
// The first page is one of two different lists: who to edit (a person of the world comes into the editor), or whose
// look the played character gets. They are named and headed differently, and what was typed in one is not in the other.
bool cc_people_edit()
{
    return g_npc_browse || g_pe.on;
}
bool cc_has_search(const CcView& v)  // the page shows a search box: typing goes into it
{
    return std::any_of(v.rows.begin(), v.rows.end(), [](const CcRow& r) { return r.kind == 3; });
}
// shop-ui: the person's Save row, short enough for the panel (the old line was cut: "Nothing to save: Person is as the game made...")
std::string su_pe_save_text() { return g_pe.dirty ? (g_pe.apply_until >= g_now ? "Confirm update for every " : "Apply to all: ") + g_pe.label : g_pe.saved ? std::string("Applied") : std::string("No changes"); }
std::string su_pe_save_value() { return g_pe.dirty ? std::string() : g_pe.saved ? "every " + g_pe.label + " has it" : std::string("as the game made them"); }
// shop-ui: the names of a page's sliders, one each. Pair labels are reserved; a guessed name seen twice gets a number that
// no other slider of the page is called by ("Look target 6").
struct SuNames {
    std::unordered_set<std::string> all, used;
    void reserve(const std::string& n) { all.insert(cc_lower(n)), used.insert(cc_lower(n)); }
    void seen(const std::string& n) { all.insert(cc_lower(n)); }
    std::string get(std::string n)
    {
        if (used.insert(cc_lower(n)).second)
            return n;
        for (int k = 2; k < 100; ++k) {
            const std::string t = n + " " + std::to_string(k);
            if (!all.count(cc_lower(t)) && used.insert(cc_lower(t)).second)
                return t;
        }
        return n;
    }
};
// shop-ui: this page gets the body-swap help row at its top (the copy is the look's own body; its sliders rest there)
bool su_cross_page()
{
    return !g_pe.on && g_subj.on && g_subj.cross && (g_cc.page == P_FACE || g_cc.page == P_BODY || g_cc.page == P_EXTRA || g_cc.page >= 0);
}
void ix_rows(CcView& v);  // impex.inc: the 'Saved characters' page's shared characters (the folder's files as cards)
void ix_share(int n);
void ix_paste();
extern std::filesystem::path g_ix_last;
std::string ix_u8(const std::wstring& w);
// ---- "Return to Defaults" (owner 12-11 13:49: "we are missing the Return to Defaults for each category still"; 13:51:
// "reset should be at the top not bottom I didn't see them"). One row, the first of every category page, one action:
// ONLY the category in view goes back to the character's original defaults - a wardrobe kind to the pieces of that kind
// in their default outfit (cat_reset.inc; a person of the world: their own), a colour page to the game's own colour (the
// wheel's own way back: any colour off in the editor's record - never the "haircol off" switch), a slider page to every
// slider's start. One Undo step for Lucia and Jason; the other categories stay as they are. The pages' old reset rows
// ("Reset the face shape", "Reset the body", "Give everything on this page back") are this row now. The whole character
// ("Back to the original ...", "Reset everything to the base look") is a row of its own at the top of the Character page.
int cr_apply(int k);  // cat_reset.inc
int cd_kind() { return cc_is_wd(g_cc.page) ? g_wd_sel[cc_wd_index(g_cc.page)] : 0; }
int cd_arg() { return g_cc.page * 64 + cd_kind(); }  // one per page and kind: a first press on one does not arm another's
// what the row is about on the page in view ("": the page has no such row - a list to choose from, the saved ones, Settings)
std::string cd_what()
{
    const int pg = g_cc.page;
    if (g_npc_browse && !g_pe.on)
        return {};
    if (cc_is_wd(pg)) {
        const auto kinds = wd_page_kinds(cc_wd_index(pg), wd_ui_sex());
        const int k = cd_kind();
        if (k < 0 || k >= WD_N || std::find(kinds.begin(), kinds.end(), k) == kinds.end())
            return {};
        return wd_lower(WD_SHORT[k]);
    }
    if (pg == P_OUTFITS)
        return "the clothes and accessories";
    if (pg == P_BODY)
        return "the whole body";
    if (pg == P_PELOOK)
        return g_pe.on ? "the look" : std::string();
    if (pg >= 0 && pg < static_cast<int>(g_cc_groups.size()))
        return "the sliders of this page";
    if (g_pe.on)
        return {};
    if (pg == P_FACE)
        return "the face shape";
    if (pg == P_EXTRA)
        return "fit, build and motion";
    return {};
}
// the row's second half: what the defaults are
std::string cd_value()
{
    const int pg = g_cc.page;
    if (cc_is_wd(pg)) {
        const int k = cd_kind();
        return std::string(WD_SHORT[k]) + ": " + (hc_wheel_only(k) ? std::string("the game's own colour") : cr_default_word());
    }
    if (pg == P_OUTFITS)
        return cr_default_word() + " outfit";
    if (pg == P_BODY)
        return g_pe.on ? "size, skin tone, every body slider" : "size, skin, wet skin, every body slider";
    if (pg == P_PELOOK)
        return g_pe.label + "'s own look";
    if (pg == P_FACE)
        return "the face as the game made it";
    if (pg == P_EXTRA)
        return "the game's own fit and motion";
    return "every slider on this page";
}
void cc_defaults_row(CcView& v)
{
    if (!cd_what().empty())
        cc_row(v, 0, "Return to Defaults", A_DEFAULTS, cd_arg(), cd_value());
}
void cc_defaults(int arg)
{
    std::string what = cd_what();
    if (what.empty() || arg != cd_arg() || g_cc.cmp)
        return;
    const int pg = g_cc.page, k = cd_kind();
    const std::string who = wd_who();
    what[0] = static_cast<char>(toupper(static_cast<unsigned char>(what[0])));
    size_t n = 0;  // how many things went back
    bool wrist_reset = cc_is_wd(pg) && k == 23;
    auto outfit_kinds = [&](size_t& cnt) {  // an outfit: what the Clothes and the Jewellery and accessories pages show
        for (int page : {3, 4})
            for (int x : WD_PAGES[page].kinds)
                if (cr_apply(x)) {
                    ++cnt;
                    if (x == 23)
                        wrist_reset = true;
                }
    };
    if (g_pe.on) {  // a person of the world: their copy and their record (Save keeps it for everyone of them; no Undo there)
        PeSession& s = g_pe;
        if (cc_is_wd(pg) || pg == P_OUTFITS) {
            if (pg == P_OUTFITS)
                outfit_kinds(n);
            else
                n += cr_apply(k) ? 1 : 0;
            if (n)
                wd_changed(what + ": " + who + "'s own again. Press Apply to all to keep it that way for everyone of them.");
        } else if (pg == P_PELOOK) {
            if (s.look)
                pe_look_pick(-1), ++n;
        } else if (pg == P_BODY) {
            for (const auto& [id, val] : s.over)
                s.back.insert(id), ++n;
            s.over.clear();
            n += (s.size > 0 ? 1 : 0) + (s.skin != 0 ? 1 : 0);
            s.size = 0, s.skin = 0;
        } else {
            for (const CcCtl* c : cc_page_ctls()) {
                if (s.over.erase(c->id))
                    s.back.insert(c->id), ++n;
                if (const CcPair* p = cc_pair_of(c->id); p && p->m == c->id && s.over.erase(p->l))
                    s.back.insert(p->l), ++n;
            }
        }
        if (n)
            s.changed();
        if (!n)
            g_cc_note = what + ": " + who + "'s own already.";
        else if (!cc_is_wd(pg) && pg != P_OUTFITS)
            g_cc_note = what + ": " + who + "'s own again. Press Apply to all to keep it that way for everyone of them.";
        logf("creator: Return to Defaults (a person, %s) - page %d kind %d: %zu put back", who.c_str(), pg, k, n);
        return;
    }
    CcSnap pre = cc_snap_take();
    bool wd = false;
    if (cc_is_wd(pg)) {
        const int t = hc_wheel_only(k) ? hc_kind_target(k) : -1;
        if (t >= 0 && g_cc_hair.t[t].on)
            g_cc_hair.t[t].on = false, ++n;  // any colour off in the editor's record: the game's own colour shows again
        if (t < 0 || wd_cur().has(k)) {
            const size_t was = n;
            n += cr_apply(k) ? 1 : 0;
            wd = n != was;
        }
    } else if (pg == P_OUTFITS) {
        outfit_kinds(n);
        wd = n != 0;
    } else if (pg == P_FACE) {
        for (int c = 0; c < FS_N; ++c)
            if (g_fs_v[c] != 0)
                g_fs_v[c] = 0, ++n;
        if (n)
            g_fs_dirty = true;
    } else if (pg == P_BODY) {
        for (const auto& c : g_cc_ctls)
            if (c.group != CC_UNNAMED && g_cc_over.erase(c.id))
                cc_retry_slider(c.id), ++n;
        n += (g_cc_size > 0 ? 1 : 0) + (g_cc_skin != 0 ? 1 : 0) + (g_cc_warmth != 0) + (g_cc_wet != 0 ? 1 : 0) + (g_cc_marks & 1) + ((g_cc_marks >> 1) & 1) + ((g_cc_marks >> 2) & 1);
        g_cc_size = 0, g_cc_skin = 0, g_cc_warmth = 0, g_cc_wet = 0;
        cc_marks_set(0, "the Body page reset");
    } else if (pg == P_EXTRA) {
        bool cf = false, jg = false;
        for (int c = 0; c < CF_N; ++c)
            if (g_cf_v[c] != 0)
                g_cf_v[c] = 0, cf = true, ++n;
        for (int c = 0; c < JG_N; ++c)
            if (g_jg_v[c] != JG_CTLS[c].def)
                g_jg_v[c] = JG_CTLS[c].def, jg = true, ++n;
        if (cf)
            g_cf_dirty = true;
        if (jg)
            g_jg_dirty = true;
        if (un_manual_on())
            un_manual_set(false), ++n;  // "Naked while adjusting" goes off with it (not part of an Undo step)
    } else {
        for (const CcCtl* c : cc_page_ctls()) {
            if (g_cc_over.erase(c->id))
                cc_retry_slider(c->id), ++n;
            if (const CcPair* p = cc_pair_of(c->id); p && p->m == c->id && g_cc_over.erase(p->l))
                cc_retry_slider(p->l), ++n;
        }
    }
    if (!n) {
        if (cc_is_wd(pg) && wd_retry_wrist_default(k))
            return;
        g_cc_note = what + ": at " + who + "'s defaults already.";
        logf("creator: Return to Defaults - page %d kind %d: nothing to put back", pg, k);
        return;
    }
    g_cc_undo.push_back(std::move(pre));  // one Undo step
    if (g_cc_undo.size() > 60)
        g_cc_undo.erase(g_cc_undo.begin());
    g_cc_redo.clear();
    g_cc_undo_key = 0;
    const std::string note = what + ": back at " + who + "'s defaults (Undo brings it back).";
    if (wd) {
        wd_changed(note);
        // An outfit reset can leave the wrist selection unchanged while a removal is still loading.
        if (!wrist_reset)
            wd_follow_wrist_removal();
    } else
        cc_touch();
    g_cc_note = note;
    logf("creator: Return to Defaults - %s (page %d kind %d): %zu put back, the other categories untouched (Undo brings it back)", what.c_str(), pg, k, n);
}
void cc_build(CcView& v)
{
    {
        static int was = -1, was_page = 1;  // 1: no page yet
        const int mode = g_cc.page == P_PELOOK ? 2 : cc_people_edit() ? 1 : 0;
        if (was >= 0 && was != mode)
            g_cc.search.clear(), g_cc.top = 0;
        else if (was_page != 1 && was_page != g_cc.page)  // another page: what was typed on the last one goes
            g_cc.search.clear();
        was = mode, was_page = g_cc.page;
    }
    char b[96];
    v.rows.clear();
    v.dye_session = 0;
    v.preset_who = 0;
    v.kinds.clear(), v.kind_changed.clear(), v.kind = -1;
    v.tabs.clear();
    v.tab_changed.clear();
    const auto pages = cc_pages();
    int step = 0;
    for (int pg : pages) {
        bool ch = false;
        std::string name;
        if (pg == P_WHO)
            name = "Character";  // ui1
        else if (pg == P_PEOPLE) {
            name = std::to_string(++step) + (cc_people_edit() ? "  Choose who to edit" : "  Someone's look");
            ch = !cc_people_edit() && cc_look_now() != -1;
        } else if (pg == P_FACE) {
            name = std::to_string(++step) + "  Face";
            for (int c = 0; c < FS_N; ++c)
                ch = ch || g_fs_v[c] != 0;
        } else if (pg == P_PELOOK) {
            name = std::to_string(++step) + "  Their look";
            ch = g_pe.look != 0;
        } else if (pg == P_BODY && g_pe.on) {
            name = std::to_string(++step) + "  Body";
            ch = g_pe.size > 0 || g_pe.skin != 0 || !g_pe.over.empty();
        } else if (pg == P_BODY) {
            name = std::to_string(++step) + "  Body";
            ch = body_preset::saved.body || g_cc_size > 0 || g_cc_skin != 0 || g_cc_warmth != 0 || g_cc_wet != 0 || g_cc_marks != 0;
        } else if (cc_is_wd(pg)) {
            const WdPage& P = WD_PAGES[cc_wd_index(pg)];
            name = std::to_string(++step) + "  " + P.tab;
            const WearSet& w = g_pe.on ? g_pe.wear : g_wear;
            ch = std::any_of(P.kinds.begin(), P.kinds.end(), [&](int k) { return w.has(k); });
            ch = ch || (!g_pe.on && cc_wd_index(pg) == 0 && g_cc_hair.any());  // any colour for hair and beard
        } else if (pg == P_EXTRA) {
            name = std::to_string(++step) + "  Fit, naked and motion";
            ch = jg_any() || cf_any() || un_manual_on();
        } else if (pg == P_OUTFITS)
            name = std::to_string(++step) + "  Outfits";
        else if (pg == P_SAVED)
            name = std::to_string(++step) + "  Saved characters";
        else if (pg == P_SETTINGS)
            name = std::to_string(++step) + "  Settings";
        else {
            const std::string& g = g_cc_groups[pg];
            name = g == CC_UNNAMED ? std::string("More sliders") : " " + g;
            for (const auto& c : g_cc_ctls)
                ch = ch || (c.group == g && (g_pe.on ? g_pe.over.count(c.id) : g_cc_over.count(c.id)));
        }
        v.tabs.push_back(name);
        v.tab_changed.push_back(ch);
    }
    if (std::find(pages.begin(), pages.end(), g_cc.page) == pages.end())
        g_cc.page = pages[0];
    v.tab = cc_tab_of(g_cc.page);
    const int look = cc_look_now();
    const std::string who = g_pe.on ? g_pe.label : !cc_other() ? "Lucia" : g_cc_who == PERSCHAR_JASON ? "Jason" : "This character";
    v.base = g_pe.on ? g_pe.label + ": a person of the world" + (g_pe.dirty ? " - not saved yet" : g_pe.saved ? " - saved" : "")
                     : who + (look == -1 ? ": own look" : look >= 0 ? ": the look of " + g_people[look].second : ": someone's look");
    v.keys = "Up/Down choose   Left/Right move a slider   Delete: back to its start   PgUp/PgDn page   Ctrl+Z undo   Esc or F5 close";
    // shop-ui: the copy is the body of the look's own person (g_subj.cross): body, face and fit sliders rest on it, as on the
    // swapped body in the world. Say so at the top of those pages instead of offering sliders that silently do nothing.
    const bool cross = su_cross_page();
    if (cross)
        cc_row(v, 4, std::string("With body swap on, ") + who + " is shown with " + (look >= 0 ? g_people[look].second + "'s" : "the look's") + " own body: " +
                         (g_cc.page == P_BODY ? "height, shape and skin tone here do not change it (wet skin does)." : "the sliders here do not change it.") +
                         " On " + who + "'s own look they work again.");
    if (g_cc.page == P_WHO) {
        if (g_pe.on) clothing_rgb::rows(v);
        if (!g_pe.on && !g_npc_browse && !clothing_rgb::open)
        {
#ifndef MODMEE_CHARACTER
            imported::rows(v);
#endif
            material_rgb::rows(v);
        }
        // the whole character's way back: rows of their own, the first of the character's main page (owner 12-11 13:51)
        if (g_pe.on) {
            if (g_pe.base_ok)
                cc_row(v, 0, "Put " + g_pe.label + " back as the game made them", A_PE_RESET, 0, "the whole person");
        } else if (!g_npc_browse) {
            if (g_cc_who == PERSCHAR_LUCIA || g_cc_who == PERSCHAR_JASON)
                cc_row(v,0,"Body presets",A_BP_OPEN,0,"Keep my head and outfit");
            if (g_cc_who == PERSCHAR_LUCIA || g_cc_who == PERSCHAR_JASON)  // issue #14
                cc_row(v, 0, "Back to the original " + who, A_ORIGINAL, 0, orig_what(g_cc_who));
            if ((g_cc_who == PERSCHAR_LUCIA || g_cc_who == PERSCHAR_JASON) && (!g_subj.on || g_subj.real_who == g_cc_who))
                cc_row(v, 0, "Repair " + who + " body", A_REPAIR_BODY, 0, "Check the live and stored body. Backs up damaged appearance before repair.");
            if (const char* note = orig_evidence(g_cc_who))
                cc_row(v, 4, note);
            cc_row(v, 0, "Reset everything to the base look", A_RESET_ALL, 0, "every slider; the look and clothes stay");
        }
        su_who_build(v);  // ui1: the Character page
    } else if (g_cc.page == P_FACE) {
        if (!g_pe.on && !g_npc_browse) material_rgb::rows(v);
        // Her own head bones, moved and scaled: nobody's look is copied.
        const bool held = editor_pose::active.load() != 0;
        cc_row(v, 0, held ? "Resume movement" : "Freeze pose", A_FREEZE_POSE, 0,
               held ? "Held until you close F5 or switch characters" : "Hold the preview still while editing", held);
        cc_defaults_row(v);
        cc_row(v, 0, "Surprise me: a random face shape", A_RANDOM_FACE);
        const char* sect = "";
        for (int c = 0; c < FS_N; ++c) {
            const FsCtl& k = FS_CTLS[c];
            if (strcmp(sect, k.sect)) {
                sect = k.sect;
                cc_row(v, 2, sect);
            }
            if (cc_fs_scale(c))
                snprintf(b, sizeof b, "%+.0f %%", g_fs_v[c] * 100.f);
            else
                snprintf(b, sizeof b, "%+.1f mm", g_fs_v[c] * 1000.f);
            cc_row_slider(v, k.label, g_fs_v[c] == 0 ? "as is" : b, g_fs_v[c], k.lo, k.hi, 0, g_fs_v[c] != 0, A_FS, c);
        }
    } else if (g_cc.page == P_PEOPLE && cc_people_edit()) {
        // Anyone in the game: picked here, edited on the editor's copy, kept for them in the world.
        v.keys = "Type to search   Up/Down choose   Enter: bring them into the editor   Left/Right on a row of choices   PgUp/PgDn page   Esc or F5 close";
        cc_row(v, 2, "CHOOSE WHO TO EDIT");
        cc_row(v, 4, "This list picks who is in the editor. Pick anyone in the game: what you change (body, size) stays on them in the world.");
        cc_row(v, 4, "It puts nobody's look on Lucia or Jason: for that, press 'Lucia' or 'Jason' at the top.");
        cc_row(v, 3, g_cc.search, A_SEARCH, 0, "Search who to edit, e.g. bartender");
        cc_row(v, 7, "Show\x1f" "Everyone|Women|Men", A_FSEX, 0, cc_flags(3, g_cc.f_sex));
        cc_row(v, 7, "Age\x1f" "Any age|Young adult|Middle-aged|Older", A_FAGE, 0, cc_flags(4, g_cc.f_age));
        cc_row(v, 7, "Skin\x1f" "Any skin|White|Latin|Black|East Asian|Middle Eastern|South Asian", A_FSKIN, 0, cc_flags(7, g_cc.f_skin));
        const auto ppl = cc_face_people();
        cc_row(v, 6, "The nearest person to you", A_NPC_NEAR, 0, "whoever stands closest");
        snprintf(b, sizeof b, "%zu %s", ppl.size(), ppl.size() == 1 ? "person" : "people");
        cc_row(v, 2, b);
        for (int i : ppl) {
            const bool on = g_pe.on && vise::game::model_hash64(g_people[i].first.c_str()) == g_pe.model;
            cc_row(v, 6, g_people[i].second, A_NPC, i, on ? "in the editor now" : cc_person_tags(i), on);
        }
        if (ppl.empty())
            cc_row(v, 4, "Nobody fits. Clear the search box or choose 'Everyone', 'Any age' and 'Any skin'.");
    } else if (g_cc.page == P_PEOPLE && body_preset::browsing) {
        body_preset::rows(v);
    } else if (g_cc.page == P_PEOPLE) {
        // The game has no face, skin or age sliders: all three are built into the head and body parts. So a face
        // comes with its person: their head, skin and body go on (Jason keeps his clothes), the sliders stay on top.
        v.keys = "Type to search   Up/Down choose   Enter: put the look on   Left/Right on a row of choices   PgUp/PgDn page   Esc or F5 close";
        cc_row(v, 2, "PUT SOMEONE'S LOOK ON " + cc_upper(who));
        if (g_cc_who == PERSCHAR_LUCIA || g_cc_who == PERSCHAR_JASON)  // issue #14: one way back, always at the top
            cc_row(v, 0, "Back to the original " + who, A_ORIGINAL, 0, orig_what(g_cc_who));
        cc_row(v, 4, "This list changes how " + who + " looks: the head, skin and body of the person you pick go on.");
        cc_row(v, 4, "To edit a person of the world instead, press 'Any person' at the top.");
        cc_row(v, 3, g_cc.search, A_SEARCH, 0, "Search whose look, e.g. bartender");
        cc_row(v, 7, "Show\x1f" "Everyone|Women|Men", A_FSEX, 0, cc_flags(3, g_cc.f_sex));
        cc_row(v, 7, "Age\x1f" "Any age|Young adult|Middle-aged|Older", A_FAGE, 0, cc_flags(4, g_cc.f_age));
        cc_row(v, 7, "Skin\x1f" "Any skin|White|Latin|Black|East Asian|Middle Eastern|South Asian", A_FSKIN, 0, cc_flags(7, g_cc.f_skin));
        const auto ppl = cc_face_people();
        cc_row(v, 6, who + "'s own look", A_OWN, 0, look == -1 ? "on now" : "", look == -1);
        if (!g_pe.on && !(cc_other() && g_cc_who != PERSCHAR_JASON))  // (12-11) a person's look brings their clothes, once
            cc_row(v, 7, "Their clothes too\x1f" "Off|On", A_LOOK_CLOTHES, 0, g_cfg.look_clothes ? "01" : "10", g_cfg.look_clothes);
        if (!cc_other() && !head_on() && g_cfg.enabled && (src_default() || contains(g_src_items, SRC_GLASSES)))
            cc_row(v, 7, "This look's sunglasses\x1f" "Off|On", A_GLASSES, 0, g_cfg.glasses ? "01" : "10", g_cfg.glasses);  // shop-ui: an option row
        if (!cc_other() && look >= 0) {  // experimental: another person's head on this body
            const int hk = cc_head_now();
            if (g_cc_head_pick)
                cc_row(v, 0, "Experimental - head from: now click a person below (click here to cancel)", A_HEADFROM, 0, "", true);
            else if (hk != -1)
                cc_row(v, 0, "Experimental - head from: " + (hk >= 0 ? g_people[hk].second : std::string("someone")) + " (click to take it off)", A_HEADFROM, 0, "", true);
            else
                cc_row(v, 0, "Experimental - head from another person", A_HEADFROM, 0, "click, then pick a person");
        }
        if (g_cc_who == PERSCHAR_LUCIA && !g_pe.on) {  // face only: head/face slots, Lucia's hair/body/clothes stay
            const int fk = cc_face_now();
            if (g_cc_face_pick)
                cc_row(v, 0, "Face only: now click a person below (click here to cancel)", A_FACEFROM, 0, "", true);
            else if (fk != -1)
                cc_row(v, 0, "Face only from: " + (fk >= 0 ? g_people[fk].second : std::string("someone")) + " (click to take it off)", A_FACEFROM, 0, "head and face only; hair, body and clothes stay yours", true);
            else
                cc_row(v, 0, "Face only from another person", A_FACEFROM, 0, "click, then pick a person; only the head/face changes, hair and body stay yours");
        }
        cc_row(v, 6, "The nearest person", A_NEAREST, 0, "stand within 4 m of them");
        const bool copyOK = !g_cc_head_pick && !g_cc_face_pick && !g_pe.on && (g_cc_who==PERSCHAR_LUCIA || g_cc_who==PERSCHAR_JASON);
        v.rows.back().copyClothes=copyOK;
        if (!(cc_other() && g_cc_who != PERSCHAR_JASON))  // shop-ui (12-10): a whole random character
            cc_row(v, 6, "Surprise me: everything", A_SURPRISE_ALL, 0, "look, face, body, clothes");
        if (ppl.size() > 1)
            cc_row(v, 6, "Surprise me: just the look", A_RANDOM_PERSON, 0, "any of the " + std::to_string(ppl.size()) + " below");  // shop-ui: short enough not to be cut
        snprintf(b, sizeof b, "%zu %s%s", ppl.size(), ppl.size() == 1 ? "person" : "people", hv_on() ? ("   -   " + hv_status()).c_str() : "");
        cc_row(v, 2, b);
        const int head_index = cc_head_now();
        for (int i : ppl) {
            cc_row(v, 6, g_people[i].second, A_PERSON, i, (g_cfg.face_only && g_cfg.enabled && g_cfg.src_model == cc_people_hashes()[i]) ? "face on now" : look == i ? "on now" : head_index == i ? "head on now" : cc_person_tags(i), look == i || head_index == i || (g_cfg.face_only && g_cfg.enabled && g_cfg.src_model == cc_people_hashes()[i]));
            v.rows.back().copyClothes=copyOK;
        }
        if (ppl.empty())
            cc_row(v, 4, "Nobody fits. Clear the search box or choose 'Everyone', 'Any age' and 'Any skin'.");
    } else if (g_cc.page == P_PELOOK && g_pe.on) {
        // whose look this person of the world gets: a list of its own, apart from the list of who to edit
        v.keys = "Type to search   Up/Down choose   Enter: put that look on   PgUp/PgDn page   Esc or F5 close (discard preview)";
        cc_row(v, 2, "PUT SOMEONE'S LOOK ON " + cc_upper(g_pe.label));
        cc_defaults_row(v);
        cc_row(v, 4, "The head, hair, skin and clothes of the person you pick go onto " + g_pe.label + ". Apply to all updates every " + g_pe.label + " in the world.");
        cc_row(v, 4, "To edit someone else instead, use '1  Choose who to edit'.");
        if (g_pe.base_ok)
            cc_row(v, 0, su_pe_save_text(),
                   A_PE_SAVE, g_pe.session, su_pe_save_value(), g_pe.dirty);
        cc_row(v, 3, g_cc.search, A_SEARCH, 0, "Search whose look, e.g. bartender");
        cc_row(v, 7, "Age\x1f" "Any age|Young adult|Middle-aged|Older", A_FAGE, 0, cc_flags(4, g_cc.f_age));
        cc_row(v, 7, "Skin\x1f" "Any skin|White|Latin|Black|East Asian|Middle Eastern|South Asian", A_FSKIN, 0, cc_flags(7, g_cc.f_skin));
        const int keep = g_cc.f_sex;
        g_cc.f_sex = 0;
        std::vector<int> ppl = cc_face_people();
        g_cc.f_sex = keep;
        const auto& hs = cc_people_hashes();
        ppl.erase(std::remove_if(ppl.begin(), ppl.end(), [&](int i) {  // the same sex as them (looks of the other one do not fit the body), never themselves
                      const uint64_t m = i < static_cast<int>(hs.size()) ? hs[i] : 0;
                      return !m || m == g_pe.model || (g_pe.sex && cc_sex(g_people[i].first, cc_tag(g_people[i].first)) != g_pe.sex);
                  }),
                  ppl.end());
        cc_row(v, 6, g_pe.label + "'s own look", A_PE_LOOK, -1, g_pe.look ? "" : "on now", !g_pe.look);
        snprintf(b, sizeof b, "%zu %s", ppl.size(), ppl.size() == 1 ? "person" : "people");
        cc_row(v, 2, b);
        for (int i : ppl) {
            const bool on = g_pe.look && i < static_cast<int>(hs.size()) && hs[i] == g_pe.look;
            cc_row(v, 6, g_people[i].second, A_PE_LOOK, i, on ? (g_pe.look_apply ? "going on ..." : "on now") : cc_person_tags(i), on);
        }
        if (ppl.empty())
            cc_row(v, 4, "Nobody fits. Clear the search box or choose 'Any age' and 'Any skin'.");
    } else if (g_cc.page == P_BODY && g_pe.on) {
        // a person of the world: only what is kept for them (their size and body), and an explicit Save
        v.keys = "Up/Down choose   Left/Right move a slider   Delete: back to their own   PgUp/PgDn page   Esc or F5 close (discard preview)";
        cc_row(v, 2, cc_upper(g_pe.label) + " - A PERSON OF THE WORLD");
        if (g_pe.base_ok)
            cc_defaults_row(v);
        cc_row(v, 4, "Preview only. Save a character under Saved characters, or use Apply to all to update every " + g_pe.label + ".");
        if (!g_pe.base_ok)
            cc_row(v, 4, "Reading " + g_pe.label + "'s body ...");
        else {
            cc_row(v, 0, su_pe_save_text(),
                   A_PE_SAVE, g_pe.session, su_pe_save_value(), g_pe.dirty);
            cc_row(v, 2, "The whole body");
            const float lo = std::max(g_pe.own, CC_MIN_SIZE), now = g_pe.size > 0 ? g_pe.size : g_pe.own;
            snprintf(b, sizeof b, "%.3f", now);
            cc_row_slider(v, "Height and build", g_pe.size > 0 ? b : "their own", std::max(now, lo), lo, CC_MAX_SIZE, lo, g_pe.size > 0, A_PE_SIZE, 0);
            cc_row_skin(v, g_pe.skin, A_PE_SKIN, "their own");
            cc_row(v, 4, "Part by part: Chest, Belly and the other parts in the strip at the top.");
        }
    } else if (g_cc.page == P_BODY) {
        if (g_cc_who == PERSCHAR_LUCIA || g_cc_who == PERSCHAR_JASON)
            cc_row(v,0,"Body presets",A_BP_OPEN,0,"Keep my head and outfit");
        cc_defaults_row(v);
        cc_row(v, 2, "The whole body");
        const float base = cc_size_base(), size = cc_size_now();
        snprintf(b, sizeof b, "%.3f", size);
        cc_row_slider(v, "Height and build", b, size, CC_MIN_SIZE, CC_MAX_SIZE, base, g_cc_size > 0, A_SIZE, 0);
        for (int a : {A_FAT, A_MUSCLE})
            if (cc_macro_n(a)) {
                const float m = cc_macro(a), lo = CC_MACRO_LO[a - A_FAT], hi = CC_MACRO_HI[a - A_FAT];
                snprintf(b, sizeof b, "%+.2f", m);
                cc_row_slider(v, a == A_FAT ? "Body fat (all parts together)" : "Muscle (all parts together)", std::fabs(m) < 0.005f ? "as is" : b, std::clamp(m, lo, hi), lo, hi, 0,
                              std::fabs(m) >= 0.005f, a, 0);
            }
        cc_row_skin(v, g_cc_skin, A_SKIN, "as made");
        snprintf(b,sizeof b,"%s %d %%", g_cc_warmth<0 ? "cooler" : "warmer",std::abs(g_cc_warmth));
        cc_row_slider(v,"Skin warmth",g_cc_warmth ? b : "as made",float(g_cc_warmth),-100.f,100.f,0.f,g_cc_warmth!=0,A_WARMTH,0);
        snprintf(b, sizeof b, "%d %%", g_cc_wet);
        cc_row_slider(v, "Wet skin", g_cc_wet ? b : "as the game has it", static_cast<float>(g_cc_wet), 0.f, 100.f, 0.f, g_cc_wet != 0, A_WET, 0);
        // #6: the freckles, moles and age spots of a person's look, per zone (8 places of the game's skin layers: wear_ui.inc skin_mark)
        {
            static const char* const ZONE[] = {"Freckles and moles: face\x1f" "On|Off", "Freckles and moles: upper body\x1f" "On|Off", "Freckles and moles: legs\x1f" "On|Off"};
            for (int z = 0; z < 3; ++z) {
                const bool off = (g_cc_marks >> z) & 1;
                cc_row(v, 7, ZONE[z], A_MARKS, z, off ? "01" : "10", off);
            }
            if (g_cc_marks)
                cc_row(v, 4, "Off: a person's look goes on without its freckles, moles and age spots there. Lucia's and Jason's own are not touched.");
        }
        if (g_cc_ctls.empty())
            cc_row(v, 4, "No slider list found: the modmee_controls_default files belong next to the mod.");
        else {
            cc_row(v, 0, "Surprise me: a random body", A_RANDOM_BODY);
            cc_row(v, 4, cross ? "Part by part: Chest, Belly and the other parts in the strip at the top." : "Part by part: Chest, Belly and the other parts in the strip at the top, or drag the dots on the body itself.");
        }
    } else if (cc_is_wd(g_cc.page)) {
        if (!clothing_rgb::clothesPanel(v)) {
            wd_build(v, cc_wd_index(g_cc.page));
            if (material_rgb::clothes() && !g_pe.on && !g_cc.cmp) {
                for (auto& row : v.rows)
                    if (row.kind == 6 && row.act == A_WD_PIECE && wd_arg_ok(row.arg))
                        row.dye_item = wd_arg_item(row.arg).h;
                clothing_rgb::decorate(v);
            }
        }
    } else if (g_cc.page == P_OUTFITS) {  // shop-ui (12-10): saved outfits
        v.keys = "Up/Down choose   Enter: put that outfit on   Type a name: find a person's outfit   Delete: remove a saved one   Ctrl+Z undo   Esc or F5 close";
        if (g_now - g_su_outfits_at > 3.0)
            su_outfits_scan();
        const int body = wd_body_sex();
        cc_row(v, 2, "OUTFITS - " + cc_upper(who));
        cc_defaults_row(v);
        cc_row(v, 4, "An outfit is what the Clothes and the Jewellery and accessories pages show: save it once, put it on again any time, on anyone with the same body (a woman's or a man's).");
        cc_row(v, 0, "Save what " + who + " wears now as a new outfit", A_OUTFIT_NEW);
        cc_row(v, 0, "Surprise me", A_SURPRISE_WD, 3, "a random outfit");
        su_outfit_rows(v,body,who);
        cc_row(v, 4, "An outfit is one small text file in the modmee_saved folder (outfit_<number>.txt): it can be copied and shared.");
        // issue #16: the people's own clothes, one pick each ("Hitman's outfit")
        su_pp_build();
        cc_row(v, 2, "People's outfits");
        cc_row(v, 3, g_cc.search, A_SEARCH, 0, "Search people's outfits, e.g. hitman");
        const std::string q = wd_lower(g_cc.search);
        int pp = 0;
        for (size_t i = 0; i < g_su_pp.size(); ++i) {
            const SuPpOutfit& o = g_su_pp[i];
            if (!wd_fits_sex(o.sex, body) || (!q.empty() && o.low.find(q) == std::string::npos))
                continue;
            std::string words;
            if (su_pp_pick(o, body, nullptr, &words) < 2)
                continue;
            cc_row(v, 6, o.who + "'s outfit", A_PP_OUTFIT, static_cast<int>(i), words);
            ++pp;
        }
        if (!pp)
            cc_row(v, 4, !g_wd_extra_done ? "The people's outfits come once the wardrobe has read the game's pieces (a few seconds after the game loads)."
                         : !q.empty()     ? "No person's outfit has \"" + g_cc.search + "\" in their name."
                                          : "No person of the list has clothes of their own for this body.");
        else
            cc_row(v, 4, "A person's outfit puts on the clothes they wear that are their own (not in the shops). The rest stays as worn: None on the Clothes page takes a piece off.");
    } else if (g_cc.page == P_EXTRA) {
        cc_defaults_row(v);
        cc_row(v, 2, "Clothes fit");
        cc_row(v, 7, "Naked while adjusting\x1f" "Off|On", A_NAKED, 0, un_manual_on() ? "01" : "10", un_manual_on());  // shop-ui: an option row
        for (int c = 0; c < CF_N; ++c) {  // clothes fit: centimetres outward (+) or inward (-), 0 is the game's own fit
            if (c == CF_AXIAL)
                cc_row(v, 2, "Build (the body and the clothes together)");
            snprintf(b, sizeof b, "%+.1f cm", g_cf_v[c]);
            cc_row_slider(v, CF_CTLS[c].label, g_cf_v[c] == 0 ? "as made" : b, g_cf_v[c], CF_CTLS[c].lo, FIT_HI, 0, g_cf_v[c] != 0, A_CF, c);
        }
        cc_row(v, 2, "Motion");
        for (int c = 0; c < JG_N; ++c) {  // jiggle: 0 is the game's own motion
            const JgCtl& k = JG_CTLS[c];
            if (c==JG_HEIGHT) snprintf(b,sizeof b,"%+.0f mm",g_jg_v[c]);
            else snprintf(b, sizeof b, "%.0f %%", g_jg_v[c] * 100.f);
            cc_row_slider(v, k.label, c < 2 && g_jg_v[c] <= 0 ? "off" : b, g_jg_v[c], k.lo, k.hi, k.def, g_jg_v[c] != k.def, A_JG, c);
        }
    } else if (g_cc.page == P_SETTINGS) {  // shop-ui: the trainer menu's pages, one row per choice
        su_settings_rows(v);
    } else if (g_cc.page == P_SAVED && g_pe.on) {  // a person of the world: saved characters put on them
        v.keys = "Up/Down choose   Enter: put that saved character on   PgUp/PgDn page   Esc or F5 close (discard preview)";
        if (g_now - g_pe_slots_at > 3.0)
            pe_slots_scan();
        cc_row(v, 2, "PUT A SAVED CHARACTER ON " + cc_upper(g_pe.label));
        cc_row(v, 4, "A character you saved for Lucia or Jason goes onto " + g_pe.label + ": the look it sits on, its body sliders, size, skin tone and wardrobe pieces. "
                     "A woman's goes on women, a man's on men.");
        if (g_pe.base_ok)
            cc_row(v, 0, su_pe_save_text(),
                   A_PE_SAVE, g_pe.session, su_pe_save_value(), g_pe.dirty);
        else
            cc_row(v, 4, "Reading " + g_pe.label + "'s body ...");
        for (size_t i = 0; i < g_pe_slots.size(); ++i) {
            const PeSlot& ps = g_pe_slots[i];
            snprintf(b, sizeof b, "%d change%s", ps.changes, ps.changes == 1 ? "" : "s");
            cc_row(v, 6, ps.label, A_PE_SLOT, static_cast<int>(i), b);
        }
        if (g_pe_slots.empty())
            cc_row(v, 4, "No saved characters yet. Make one on Lucia's or Jason's 'Saved characters' page, or put a saved character's .txt file into the modmee_saved folder.");
        cc_row(v, 2, "The other way round");
        cc_row(v, 0, "Save " + g_pe.label + ", as they are now, as a new character for " + (g_pe.sex == 2 ? "Jason" : "Lucia"), A_PE_SLOT_NEW);
        cc_row(v, 0, "Export " + g_pe.label + " to share", A_IX_EXPORT, 0, g_pe.saved && !g_pe.dirty ? "one file, everything saved" : "apply to all first");
        ix_rows(v);
    } else if (g_cc.page == P_SAVED) {
        v.keys = "Enter: wear   F2: rename   Ctrl+C: share file   Ctrl+V: import file   Delete: remove";
        if (g_now - g_cc_slots_at > 3.0)
            cc_slots_scan();
        cc_row(v, 2, who + "'s saved characters");
        cc_row(v, 0, "Save current character", A_SLOT_NEW, 0, "Give it a name");
        cc_row(v, 0, "Import copied file", A_IX_PASTE, 0, "Ctrl+V");
        cc_row(v, 0, g_ix_last.empty() ? "Open shared folder" : "Show last export", A_IX_REVEAL, 0, g_ix_last.empty() ? "Browse files" : ix_u8(g_ix_last.filename().wstring()));
        for (const CcSlot& s : g_cc_slots) {
            const bool naming = g_slot_edit.n == s.n && g_slot_edit.who == g_cc_who;
            if (naming || g_focus_slot == s.n) {
                g_cc.sel = static_cast<int>(v.rows.size());
                g_focus_slot = 0;
            }
            std::string title = s.custom.empty() ? "Character " + std::to_string(s.n) + " - " + s.label : s.custom;
            if (naming) title = g_slot_edit.name.empty() ? "Type a name..." : g_slot_edit.name + (g_slot_edit.replace ? "" : "|");
            cc_row(v, 6, title, A_SLOT, s.n, naming ? "Editing" : "");
            v.rows.back().shareable = true;
            v.rows.back().naming = naming;
            if (g_cc.sel == static_cast<int>(v.rows.size()) - 1) v.enter = naming ? "Save name" : "Wear";
        }
        cc_row(v, 0, "Surprise me: a whole random character", A_SURPRISE_ALL, 0, "save it if you like it");
        if (g_cc_slots.empty())
            cc_row(v, 4, "Nothing saved yet. What is on now is kept anyway: it comes back after every load and restart.");
        ix_rows(v);
        cc_row(v, 2, "Tools");
        cc_row(v, 0, hv_on() ? "Stop reading everyone" : "Read everyone once", A_READ_ALL, 0, hv_on() ? hv_status() : g_ol.st != OlState::Off ? std::string("own look first") : std::string("for faster looks"), hv_on());
        cc_row(v, 4, "Reading everyone takes some minutes; you can keep playing. Nothing is put on anyone. After that every look goes on in about a second.");
    } else if (g_pe.on) {  // a person of the world, part by part: every control of this page their body has
        v.keys = "Up/Down choose   Left/Right move a slider   Delete: back to their own   PgUp/PgDn page   Esc or F5 close (discard preview)";
        if (!g_pe.base_ok)
            cc_row(v, 4, "Reading " + g_pe.label + "'s body ...");
        else {
            cc_defaults_row(v);
            cc_row(v, 0, su_pe_save_text(),
                   A_PE_SAVE, g_pe.session, su_pe_save_value(), g_pe.dirty);
            SuNames names;
            for (const CcCtl* c : cc_page_ctls())
                if (!cc_hidden(*c) && pe_offered(c->id))
                    names.seen(cc_slider_name(*c));
            bool unclear = false;
            for (const CcCtl* c : cc_page_ctls()) {
                if (cc_hidden(*c) || !pe_offered(c->id))
                    continue;
                if (!unclear && !su_more_clear(*c))  // shop-ui: the More page's guesses that name no part come last, under their own heading
                    cc_row(v, 2, "Not clear what these move"), unclear = true;
                const float base = pe_base_val(c->id), val = pe_val(c->id);
                const float dv = (val - base) * (c->rev ? -1.f : 1.f);  // shop-ui: the change from their own, as the other sliders say it
                snprintf(b, sizeof b, "%+.2f", dv);
                cc_row_slider(v, names.get(cc_slider_name(*c)), std::fabs(dv) < 0.005f ? "as is" : b, val, CC_MIN_CTL, CC_MAX_CTL, base, g_pe.over.count(c->id) != 0, A_PE_CTL, static_cast<int>(c - g_cc_ctls.data()));
                if (c->rev)
                    v.rows.back().frac = 1.f - v.rows.back().frac, v.rows.back().base = 1.f - v.rows.back().base;
            }
            if (v.rows.size() <= 1)
                cc_row(v, 4, g_pe.label + "'s body has none of these.");
        }
    } else {
        if (!cc_page_ctls().empty())
            cc_defaults_row(v);
        if (g_cc.page >= 0 && g_cc.page < static_cast<int>(g_cc_groups.size()) && g_cc_groups[g_cc.page] == CC_UNNAMED)  // shop-ui: say what this page is
            cc_row(v, 4, "Sliders the game gives no name. Each name is a guess from the parts of the body it was seen to move; what moves most comes first.");
        if (!cross && !cc_page_ctls().empty())  // shop-ui (12-10): every page gets its "Surprise me"
            cc_row(v, 0, "Surprise me", A_SURPRISE_PART, 0, "random sliders on this page");
        SuNames names;  // shop-ui: one name per slider on the page (pairs keep theirs; a repeated guessed name gets a number)
        bool unclear = false;
        for (const CcCtl* c : cc_page_ctls())
            if (const CcPair* p = cc_pair_of(c->id); p && p->m == c->id)
                names.reserve(p->label);
            else
                names.seen(cc_slider_name(*c));
        for (const CcCtl* c : cc_page_ctls()) {
            if (const CcPair* p = cc_pair_of(c->id); p && p->m == c->id) {
                float lo = 0, hi = 0;
                cg_pair_range(p->m, p->l, lo, hi);
                const float s = cg_pair(p->m, p->l);
                snprintf(b, sizeof b, "%+.2f", s);
                cc_row_slider(v, p->label, std::fabs(s) < 0.005f ? "as is" : b, s, lo, hi, 0, std::fabs(s) >= 0.005f, A_PAIR, static_cast<int>(p - CC_PAIRS));
                continue;
            }
            if (!unclear && !su_more_clear(*c))  // shop-ui: the More page's guesses that name no part come last, under their own heading
                cc_row(v, 2, "Not clear what these move"), unclear = true;
            const auto it = g_cc_over.find(c->id);
            const float base = cc_base_of(c->id);
            const float val = it != g_cc_over.end() ? it->second : base;
            const float dv = (val - base) * (c->rev ? -1.f : 1.f);  // shop-ui: the change from the base look ("+0.30"), as pairs, fat and muscle say it; was the raw value
            snprintf(b, sizeof b, "%+.2f", dv);
            cc_row_slider(v, names.get(cc_slider_name(*c)), std::fabs(dv) < 0.005f ? "as is" : b, val, CC_MIN_CTL, CC_MAX_CTL, base, it != g_cc_over.end(), A_CTL, static_cast<int>(c - g_cc_ctls.data()));
            if (c->rev)
                v.rows.back().frac = 1.f - v.rows.back().frac, v.rows.back().base = 1.f - v.rows.back().base;  // to the right is always bigger
        }
        if (v.rows.size() <= (cross ? 1u : 0u))
            cc_row(v, 4, "No sliders here for this character.");
    }
    if (cross)  // shop-ui: the sliders that rest on the look's own body are drawn dimmed (wet skin still works there)
        for (auto& r : v.rows)
            if (r.kind == 1 && r.act != A_WET)
                r.rest = true;
    if (g_cfg.pad && g_cpad.used > g_cpad.kb && g_now - g_cpad.used < 600)  // the pad was used last: its buttons in the help line
        v.keys = g_cc.sel >= 0 && g_cc.sel < static_cast<int>(v.rows.size()) && v.rows[g_cc.sel].kind == 4 && v.rows[g_cc.sel].pic == 30
                     ? "Pad: D-pad Left/Right colour   A held + D-pad Up/Down brightness, Left/Right strength   A held alone: the game's own colour   D-pad Up/Down choose   LB/RB page   B close"
                     : "Pad: D-pad choose, move a slider   A pick (hold on a slider: back to its start)   LB/RB page   right stick turn, zoom   R3 view   B back, close";
    if (g_cfg.editor_vk != VK_F5)  // another key opens and closes the editor (editor_key=): the help line names that one
        if (const auto at = v.keys.rfind("Esc or F5 close"); at != std::string::npos)
            v.keys.replace(at + 7, 2, g_cfg.editor_key);
    const int n = static_cast<int>(v.rows.size());
    g_cc.sel = std::clamp(g_cc.sel, 0, std::max(0, n - 1));
    // words are never the chosen row; the colour wheel (a kind-4 row, pic 30) is a row like any other (owner 12-11 15:05:
    // "UI gets stuck in color wheel": it was skipped here and pinned in cc_tick instead, so nothing could leave it)
    auto words_at = [&](int i) { return v.rows[i].kind == 2 || v.rows[i].kind == 3 || (v.rows[i].kind == 4 && v.rows[i].pic != 30); };
    for (int k = 0; k < n && words_at(g_cc.sel); ++k)
        g_cc.sel = (g_cc.sel + 1) % n;
    v.sel = g_cc.sel;
    if (material_rgb::garmentActive()) v.dye_session = clothing_rgb::session;
    v.note = g_cc_note;
    v.open = g_cc.open;
    v.grab = CC_GRAB && !g_pe.on && !(g_subj.on && g_subj.cross) ? (g_cg_on ? 1 : 0) : -1;  // the dots move the played character's sliders: never on a person
    v.can_undo = !g_pe.on && !g_cc_undo.empty();
    v.can_surprise = !g_pe.on && !(cc_other() && g_cc_who != PERSCHAR_JASON);
    v.npc_session = g_pe.on ? g_pe.session : 0;
    v.npc_controls_who = g_pe.on && g_cc.page >= 0 ? g_cc_who : 0;
    v.can_save = g_pe.on ? g_pe.base_ok && g_pe.dirty : !g_npc_browse;
    v.can_reset = g_pe.on ? g_pe.base_ok : !g_npc_browse;  // ui1: RESET (press twice: everything back to the base look)
    v.can_redo = !g_pe.on && !g_cc_redo.empty();
    v.cmp = g_cc.cmp;
    v.can_cmp = !g_pe.on && !(g_subj.on && g_subj.cross);
    v.who = (g_npc_browse || g_pe.on) ? 3 : g_who_played == PERSCHAR_LUCIA ? 1 : g_who_played == PERSCHAR_JASON ? 2 : 0;
    v.npc = g_pe.on ? g_pe.label : std::string();
    v.swap = cc_who_state();
    v.cam = g_ccam.view;
    v.top = g_cc.top;
    const bool busy = ol_busy() || (g_who_played != 0x072B3FF4u && g_cfg.enabled && (g_bc_want.load() != -1 || g_stage == Stage::WaitModel || g_stage == Stage::BuildSrc));
    v.busy = busy ? 1 + static_cast<int>(g_now * 10.0) % 8 : 0;
}
// shop logic: each category frames the character the way a shop does (face for hair and makeup, the upper body for
// the chest and arms, the whole body for clothes and legs). The view buttons, the wheel and the stick still work after.
bool g_su_autoframe = true;
void su_kind_pick(int i)  // shop-ui: the kinds strip (a click, an arrow, Left/Right on the list): kind i of the page
{
    if (cc_is_wd(g_cc.page) && i >= 0)
        wd_press(A_WD_KIND, cc_wd_index(g_cc.page) * 100, i);
}
int cc_kind_view(int k)  // a wardrobe kind's framing, as the game's shop frames its racks
{
    switch (k) {
    case 0: case 1: case 2: case 3: case 4: case 5: case 6: case 7: case 26: case 28: case 41: case 22: case 23: case 24: case 25:
        return 1;  // tops, gloves, armour, chest hair, necklaces, watches, bracelets, rings: the upper body
    case 10: case 11: case 12: case 13: case 14:
        return 3;  // pants, shorts, skirts, bikini, leggings: the legs
    case 15: case 16:
        return 4;  // shoes, socks: the feet
    case 17: case 18: case 19: case 20: case 21: case 31: case 32: case 33: case 34: case 35: case 36: case 37: case 39: case 40:
        return 0;  // hats, helmets, masks, glasses, headphones, hair, beard, eyebrows, makeup, nails, piercings, grills: the face
    default:
        return 2;  // dresses, coveralls, outfits, bags, tattoos, other: the whole body
    }
}
int cc_page_view(int pg)
{
    if (pg == P_FACE)
        return 0;
    if (cc_is_wd(pg)) {
        return cc_kind_view(g_wd_sel[cc_wd_index(pg)]);
    }
    if (pg >= 0 && pg < static_cast<int>(g_cc_groups.size())) {
        const std::string& g = g_cc_groups[pg];
        if (g == "Neck and head")
            return 0;
        if (g == "Legs")
            return 3;
        if (g == "Chest" || g == "Belly and waist" || g == "Arms and shoulders" || g == "Back")
            return 1;
    }
    return 2;
}
// the Back page shows the character from behind (12-10 "make it nice": it showed the front)
bool cc_page_back(int pg)
{
    return !cc_is_wd(pg) && pg != P_FACE && pg >= 0 && pg < static_cast<int>(g_cc_groups.size()) && g_cc_groups[pg] == "Back";
}
void cc_auto_frame()
{
    static int last = 1 << 30;
    static double pend = -1;  // the editor just opened: its camera is set up first, the page's framing comes after
    if (!g_cc.open) {
        last = 1 << 30, pend = -1, g_ccam_behind = false;
        return;
    }
    bool now = false;
    const int key = g_cc.page * 1000 + cc_page_view(g_cc.page);  // a new page, or a kind on it that is framed otherwise
    if (key != last) {
        const bool first = last == (1 << 30);
        last = key;
        if (first)
            pend = g_now + 0.8;
        else
            now = true, pend = -1;
    } else if (pend > 0 && g_now >= pend)
        now = true, pend = -1;
    if (now && g_su_autoframe) {
        if (g_ccam.view != cc_page_view(g_cc.page)) {
            const float head = g_ccam.head;
            const bool bh = g_ccam_behind;
            cc_cam_view(cc_page_view(g_cc.page));
            g_ccam.head = head;  // the turn the player gave the view stays
            g_ccam_behind = bh;
        }
        if (const bool back = cc_page_back(g_cc.page); back != g_ccam_behind) {  // half a turn round, the player's own turn kept
            g_ccam.head = std::remainder(g_ccam.head + 180.f, 360.f);
            g_ccam_behind = back;
            logf("view: %s", back ? "from behind (Back page)" : "from the front again");
        }
    }
}
std::vector<int> su_covers(int k);
// Keep the selected top visible. A preview temporarily removes outer layers,
// so use the outfit from before the first hover, even on the second shirt.
// An explicit wardrobe choice takes precedence over a stale rack read.
bool su_uncover_dyed(int arg, const std::vector<Item>& original)
{
    if (g_pe.on || g_cc.cmp || !wd_arg_ok(arg))
        return false;
    const int kind = wd_arg_kind(arg);
    if (kind < 0 || kind > 5 || !g_wear.has(kind))
        return false;
    if (wd_arg_extra(arg) && !wd_stock_ready(g_wd_extra[arg - WD_XARG]))
        return false;
    const int fit = wd_garment_arg(arg, wd_main_sex(g_cc_who));
    if (fit < 0 || !wd_item_in(g_wear.kinds.at(kind), wd_arg_item(fit).h))
        return false;
    bool changed = false;
    for (int c : su_covers(kind)) {
        auto layer = g_wear.has(c) ? g_wear.kinds.at(c) : wd_worn_in(original, c);
        if (layer.size() != 1 || !wd_can_none(c))
            continue;
        const bool dyed = std::any_of(clothing_rgb::choices.begin(), clothing_rgb::choices.end(), [&](const auto& dye) {
            return !dye.restore && dye.who == g_cc_who && dye.source.g.item == layer.front().h;
        });
        // Tops are alternatives to a sweatshirt or hoodie. This also
        // handles an outfit loaded after its session dye was discarded.
        if (!dyed && !(kind == 0 && (c == 2 || c == 3)))
            continue;
        g_wear.was.try_emplace(c, layer);
        gt_note_pick(g_wear, c, g_cc_who);
        auto& base = g_wear.base[c];
        if (base.size() < 120 && !wd_item_in(base, layer.front().h))
            base.push_back(layer.front());
        g_wear.kinds[c].clear();
        changed = true;
    }
    return changed;
}
// shop logic: trying on. Resting on a piece of a wardrobe page puts it on the character in the editor at once, as a
// shop's rack does; Enter / A keeps it. Going off it (another row, another page or kind, closing, another character)
// gives back everything as it was. Watches have their own stack snapshot. Other jewellery, tattoos and makeup keep their
// own press-to-add, press-to-remove.
bool g_su_preview = true;
struct SuPrev {
    bool on = false, pe = false;
    WearSet saved;           // the whole set before the first try-on
    std::vector<Item> cover_base;  // original layers, before hovering hides them
    std::vector<Item> watch_base;  // never build a watch stack from another preview
    uint32_t originalHair=0,originalHat=0;
    int piece = -1;          // the piece on now as a try-on
    int sel = -1, page = 0, arg = -1;
    double rest = 0;
    std::vector<int> uncovered;  // kinds taken off while the try-on is looked at (a jacket over a tried-on top)
    uint64_t cover_worn = 0;     // covering kinds seen worn on the copy at any try-on of this visit (bit per kind)
    bool pe_dirty = false;       // a person's "not saved yet" before the first try-on (looking is not a change)
    bool subj_changed = false;   // g_wd_changed_in_subj before the first try-on (given back = no change of the visit)
    uint32_t owner = 0;          // whose set it is: the story character (g_cc_who) or the person (g_pe.who)
    bool cross = false;          // and which of their sets (g_wear_cross: the set for the other sex's body)
} g_sup;
bool su_tryon_on() { return g_sup.on; }  // wear_ui.inc: a piece is only tried on now
uint32_t su_set_owner() { return g_pe.on ? g_pe.who : g_cc_who; }
// Both the wardrobe and autosave need the story character's own set before
// a temporary preview, and only while the same character and body are active.
const WearSet* su_before_preview()
{
    if (const WearSet* bake = tb_file_set())
        return bake;
    return g_sup.on && !g_sup.pe && !g_pe.on && g_sup.owner == g_cc_who && g_sup.cross == g_wear_cross ? &g_sup.saved : nullptr;
}
// Keep suggestion rows stable while hovering, even after the copy redresses.
uint32_t su_fit_worn(int k)
{
    if(g_sup.on && g_sup.pe==g_pe.on && g_sup.owner==su_set_owner() && (g_pe.on || g_sup.cross==g_wear_cross))
        return k==31 ? g_sup.originalHair : g_sup.originalHat;
    return wd_worn_choice(wd_cur(),k);
}
// the story character's file gets what is worn, not a piece only being tried on: begin swaps the try-on's saved set in for
// the write, end puts the try-on back (12-10 review: the 1 s autosave wrote try-ons to the file)
bool su_wear_for_file(bool begin)
{
    static WearSet held;
    static bool swapped = false;
    if (begin) {
        const WearSet* saved = wd_confirmed_for_save(su_before_preview());
        swapped = saved != nullptr;
        if (swapped)
            held = g_wear, g_wear = *saved;
        return swapped;
    }
    if (swapped)
        g_wear = held, held = {}, swapped = false;
    return false;
}
// the kinds worn over a kind: taken off for a try-on, as a shop shows a top without the jacket over it
std::vector<int> su_covers(int k)
{
    switch (k) {
    case 0: case 1: return {2, 3, 4, 5};        // tops, shirts: sweatshirts, hoodies, jackets, vests
    case 2: case 3: return {4, 5};              // sweatshirts, hoodies: jackets, vests
    case 5: return {4};                         // vests: jackets
    case 6: return {0, 1, 2, 3, 4, 5};          // bras: everything on top of them
    case 10: case 11: case 12: case 14: return {8, 9};  // pants, shorts, skirts, leggings: dresses, coveralls
    case 16: return {15};                       // socks: shoes
    default: return {};
    }
}
void su_wd_touched()  // the set changed under the try-on: the copy follows
{
    ++g_wd_gen;
    wd_follow_wrist_removal();  // uncovering a shirt or putting its jacket back
    if (g_pe.on)
        g_pe.changed();
    else {
        cc_touch();
        g_wd_changed_in_subj = true;
    }
}
// A click before the preview delay follows the same rule as Keep.
void su_wardrobe_press(int act, int arg, int chip, const std::vector<Item>& original)
{
    const auto gen = g_wd_gen;
    wd_press(act, arg, chip);
    if (act == A_WD_PIECE && su_uncover_dyed(arg, original) && gen == g_wd_gen)
        su_wd_touched();  // clicking the shirt already underneath the hoodie
}
void su_prev_back(const char* why)
{
    tb_stop(why);  // ui2: whatever gives a try-on back ends a bake too (its list back first)
    if (!g_sup.on)
        return;
    // (another character or another of their sets is in place now: that set is not the one tried on, nothing to give back
    // there - 12-10: a try-on begun on Jason just before a switch to Lucia would have put his set onto her)
    const bool same = g_sup.pe == g_pe.on && g_sup.owner == su_set_owner() && (g_pe.on || g_sup.cross == g_wear_cross);
    if (same)
        wd_cur() = g_sup.saved;
    g_sup.on = false;
    g_sup.piece = -1;
    g_sup.sel = -1;  // (review: the next piece needs its rest again, also under a new owner)
    g_sup.uncovered.clear();
    if (same) {
        ++g_wd_gen;
        if (!g_pe.on) wd_cancel_preview();
        cc_touch();
        if (!g_pe.on)
            g_wd_changed_in_subj = g_sup.subj_changed;  // (12-10: looked at and given back is no change of the visit)
        else
            g_pe.dirty = g_sup.pe_dirty;  // looked at, given back: nothing to save from it
    }
    if (g_cc_note.rfind("Trying on ", 0) == 0)  // "... Enter keeps it" no longer holds
        g_cc_note.clear();
    logf("creator: try-on ended (%s): %s", why, same ? "back to what was on" : "another character, nothing given back");
}
// Undo and the wardrobe: what Lucia or Jason wear as picks (while a piece is only tried on: what they wore before it)
bool su_undo_wd_take(std::map<int, std::vector<Item>>& kinds, uint32_t& owner, bool& cross, std::vector<Item>* off = nullptr)
{
    if (g_pe.on)
        return false;
    const bool tryon = g_sup.on && !g_sup.pe && g_sup.owner == g_cc_who && g_sup.cross == g_wear_cross;
    const auto& set = tryon ? g_sup.saved : g_wear;
    kinds = set.kinds;
    if (off) *off = set.tattoo_off;
    owner = g_cc_who;
    cross = g_wear_cross;
    return true;
}
void su_undo_wd_put(const std::map<int, std::vector<Item>>& kinds, uint32_t owner, bool cross, const std::vector<Item>& off = {})
{
    if (g_pe.on || owner != g_cc_who || cross != g_wear_cross)
        return;  // another character or another of their sets: not a step of this one
    std::map<int, std::vector<Item>> now;
    uint32_t o = 0;
    bool c = false;
    std::vector<Item> removed;
    if (!su_undo_wd_take(now, o, c, &removed) || (now == kinds && removed == off))
        return;
    su_prev_back("undo");
    g_wear.kinds = kinds;
    g_wear.tattoo_off = off;
    ++g_wd_gen;
    wd_undo_picks(now);
    g_wd_changed_in_subj = true;
    g_sup.sel = -1;
    g_su_reselect = true;  // the page goes to what is worn now (12-10 test: resting on the piece undone tried it on again at once)
    logf("creator: undo/redo - the wardrobe picks go back (%zu kinds picked before, %zu now)", now.size(), kinds.size());
}
// Enter / A or a click on a row while a piece is tried on: the same piece is kept, anything else first gives it back
bool su_prev_press(const CcRow& r)
{
    if (!g_sup.on)
        return false;
    if (r.act == A_WD_PIECE && r.arg == g_sup.piece && wd_arg_ok(r.arg) && g_sup.pe == g_pe.on &&
        g_sup.owner == su_set_owner() && (g_pe.on || g_sup.cross == g_wear_cross) && g_cc.page == g_sup.page) {
        if (!g_sup.uncovered.empty()) {  // what was taken off to show it goes back on: only the piece is kept
            WearSet& w = wd_cur();
            for (int c : g_sup.uncovered) {
                const auto it = g_sup.saved.kinds.find(c);
                if (it != g_sup.saved.kinds.end())
                    w.kinds[c] = it->second;
                else
                    w.kinds.erase(c);
            }
            su_uncover_dyed(r.arg, g_sup.cover_base);
            g_sup.uncovered.clear();
            su_wd_touched();
        }
        g_sup.on = false;
        g_sup.piece = -1;
        // Autosave during a preview writes the old set. Save the accepted
        // set without restarting the copy's in-flight wardrobe request.
        if (!g_pe.on) {
            cc_touch();
            g_wd_changed_in_subj = true;
        }
        g_cc_note = wd_arg_label(r.arg) + ": kept";
        if (!g_pe.on && wd_keep_wrist(r.arg)) {
            su_wd_touched();
            g_cc_note += " (the other wrist piece did not fit)";
        }
        logf("creator: try-on kept");
        return true;  // it is on already
    }
    su_prev_back("another row was pressed");
    return false;
}
void su_prev_tick(const CcView& v)
{
    if (!g_cc.open) {
        su_prev_back("the editor closed");
        g_sup.sel = -1;
        return;
    }
    const CcRow* r = v.sel >= 0 && v.sel < static_cast<int>(v.rows.size()) ? &v.rows[v.sel] : nullptr;
    // Ownerless game pieces use the same rack as shop pieces. NPC-owned pieces continue
    // to require an explicit choice before requesting their owner.
    const int kind = r && r->act == A_WD_PIECE && wd_arg_ok(r->arg) ? wd_arg_kind(r->arg) : -1;
    const bool watch = kind == 23;
    // A selected donor can preview its own alternate without streaming
    // a new owner. A different donor still requires Enter.
    const auto* extra = kind >= 0 && wd_arg_extra(r->arg) ? &g_wd_extra[r->arg - WD_XARG] : nullptr;
    const auto& kept = g_sup.on ? g_sup.saved : wd_cur();
    const bool held = extra && !g_pe.on && g_wd_states.count(extra->h) && kept.has(kind) &&
                      wd_item_in(kept.kinds.at(kind), extra->h);
    const bool piece = kind >= 0 && kind < WD_N && (g_pe.on || kind != 32) && (watch || !wd_stack(kind)) &&
                       (!extra || ((!extra->model || held) && wd_stock_ready(*extra)));
    if (g_sup.on && (g_sup.pe != g_pe.on || g_sup.owner != su_set_owner() || !piece || !cc_is_wd(g_cc.page) ||
                     g_cc.page != g_sup.page || (!g_pe.on && g_sup.cross != g_wear_cross) ||
                     (g_sup.piece >= 0 && (!wd_arg_ok(g_sup.piece) || wd_arg_kind(g_sup.piece) != kind)))) {
        su_prev_back(!piece ? "moved off the pieces" : "another page or character");
        return;
    }
    if (!piece || !g_su_preview || g_cc.cmp || !cc_is_wd(g_cc.page)) {
        g_sup.sel = -1;
        return;
    }
    // The dwell starts on this body, even if the previous selection had not triggered a preview yet.
    if (v.sel != g_sup.sel || g_cc.page != g_sup.page || r->arg != g_sup.arg ||
        g_sup.pe != g_pe.on || g_sup.owner != su_set_owner() || (!g_pe.on && g_sup.cross != g_wear_cross)) {
        g_sup.sel = v.sel, g_sup.page = g_cc.page, g_sup.arg = r->arg;
        g_sup.pe = g_pe.on, g_sup.owner = su_set_owner(), g_sup.cross = g_wear_cross;
        g_sup.rest = g_now;
        return;
    }
    if (g_now - g_sup.rest < 0.3 || g_sup.piece == r->arg || (!g_sup.on && r->on))
        return;  // still moving, tried on already, or it is what they wear anyway
    if (watch) {
        if (!g_sup.on)
            g_sup.watch_base = g_wd_seen;
        const WearSet& original = g_sup.on ? g_sup.saved : wd_cur();
        const auto& worn = original.has(23) ? original.kinds.at(23) : g_sup.watch_base;
        // wd_press toggles a stack. Returning to the original watch is a
        // cancellation, never a request to remove it.
        if (wd_item_in(worn, wd_arg_item(r->arg).h)) {
            if (g_sup.on) su_prev_back("back to worn watch");
            return;
        }
    }
    if (!g_sup.on) {
        g_sup.saved = wd_cur();
        g_sup.cover_base = g_wd_seen;
        g_sup.originalHair=wd_worn_choice(g_sup.saved,31);
        g_sup.originalHat=wd_worn_choice(g_sup.saved,17);
        g_sup.pe = g_pe.on;
        g_sup.pe_dirty = g_pe.dirty;
        g_sup.owner = su_set_owner(), g_sup.cross = g_wear_cross;
        g_sup.subj_changed = g_wd_changed_in_subj;
        g_sup.cover_worn = 0;
        g_sup.on = true;
    } else
        wd_cur() = g_sup.saved;  // one try-on at a time: the last one comes off first
    if (watch) g_wd_seen.swap(g_sup.watch_base);
    wd_press(A_WD_PIECE, r->arg, -1);
    if (watch) g_wd_seen.swap(g_sup.watch_base);
    g_sup.piece = r->arg;
    g_sup.uncovered.clear();
    std::string off;
    {  // a layer over it comes off while it is looked at
        WearSet& w = wd_cur();
        // owner 12-10: "items like sweaters are only applying properly every 2nd choice otherwise it shows the old clothes".
        // A kind the set leaves to the character (his own sweatshirt) was judged by what the copy wears this moment - and
        // the copy still had it off from the try-on before, so the next one left it on and his own came back over the new
        // top. What was seen worn at any try-on of this visit counts.
        for (int c : su_covers(kind))
            if (c >= 0 && c < 64 && !wd_worn_in(g_wd_seen, c).empty())
                g_sup.cover_worn |= 1ull << c;
        for (int c : su_covers(kind)) {
            const bool worn = w.has(c) ? !w.kinds.at(c).empty()
                                       : (!wd_worn_in(g_wd_seen, c).empty() || (c >= 0 && c < 64 && (g_sup.cover_worn >> c) & 1));
            if (!worn || !wd_can_none(c))
                continue;
            w.kinds[c].clear();
            g_sup.uncovered.push_back(c);
            off += std::string(off.empty() ? "" : ", ") + wd_lower(WD_SHORT[c]);
        }
        if (!g_sup.uncovered.empty())
            su_wd_touched();
        std::string seen;  // (the log: what is worn over it, kind by kind, and what the body wears in all)
        for (int c : su_covers(kind))
            seen += std::string(" ") + WD_SHORT[c] + "=" + std::to_string(w.has(c) ? w.kinds.at(c).size() : wd_worn_in(g_wd_seen, c).size()) + (w.has(c) ? "(set)" : "");
        std::map<int, int> per;
        for (const auto& i : g_wd_seen)
            ++per[wd_kind_of(i.h)];
        std::string all;
        for (const auto& [kk, nn] : per)
            all += std::string(" ") + (kk >= 0 ? WD_SHORT[kk] : "-") + "=" + std::to_string(nn);
        logf("creator: try-on %s (%s): over it%s; taken off: %s | worn by kind:%s", wd_arg_label(r->arg).c_str(), WD_SHORT[kind],
             seen.empty() ? " nothing" : seen.c_str(), off.empty() ? "nothing" : off.c_str(), all.c_str());
    }
    g_cc_note = "Trying on " + wd_arg_label(r->arg) + (off.empty() ? "" : " (" + off + " off to show it)") + " - " +
                (g_cpad.used > g_cpad.kb ? "A" : "Enter") + " keeps it";
}
// shop logic: a wardrobe page (or another kind on it) opens on what is worn now, as a shop's rack does
// Keep the fit switch stable while another cut is only being tried on.
bool su_hair_fit_available()
{
    const bool trying = g_sup.on && !g_sup.pe && g_sup.owner == g_cc_who && g_sup.cross == g_wear_cross;
    return hairwear::available(g_cc_who, trying ? g_sup.saved : g_wear);
}
// shop-ui: a reset waiting for its second press (see su_confirm)
struct SuConfirm {
    int act = 0, arg = 0;
    double until = 0;
    double armed = 0;  // when the first press came: a second one within 0.35 s is the same double-click, not a yes
} g_su_conf;
bool g_su_reselect = false;  // return to the worn row, even with a search still active after Undo
bool su_conf_pending(const CcRow& r) { return g_su_conf.act && g_su_conf.act == r.act && g_su_conf.arg == r.arg && g_now < g_su_conf.until; }
void su_open_on_worn(CcView& v)
{
    static int last = 1 << 30;
    static uint32_t last_owner = 0;
    static bool last_cross = false;
    const bool cross_now = !g_pe.on && g_wear_cross;  // (a person's pages do not follow the story character's sets)
    const bool reselect = g_su_reselect;
    if (reselect || su_set_owner() != last_owner || cross_now != last_cross) {  // (another character or set: on what they wear)
        g_su_reselect = false;
        last = 1 << 30;
        last_owner = su_set_owner(), last_cross = cross_now;
    }
    if (!g_cc.open || !cc_is_wd(g_cc.page)) {
        last = 1 << 30;
        return;
    }
    const int key = g_cc.page * 1000 + g_wd_sel[cc_wd_index(g_cc.page)];
    if (key == last)
        return;
    last = key;
    if (!reselect && !g_cc.search.empty()) {  // a jump from another kind kept the search: choose the first result
        for (size_t i = 0; i < v.rows.size(); ++i)
            if (v.rows[i].act == A_WD_PIECE) {
                g_cc.sel = v.sel = static_cast<int>(i);
                break;
            }
        return;
    }
    for (size_t i = 0; i < v.rows.size(); ++i)
        if (v.rows[i].on && (v.rows[i].act == A_WD_PIECE || v.rows[i].act == A_WD_OWN || v.rows[i].act == A_WD_NONE || v.rows[i].act == A_WD_DEFAULT)) {
            g_cc.sel = v.sel = static_cast<int>(i);
            return;
        }
    // The worn piece can be filtered out or missing. Rest on a card with no automatic try-on
    // so the previous selection cannot cover the restored outfit. This does not apply Default.
    if (reselect && v.sel >= 0 && v.sel < static_cast<int>(v.rows.size()) && v.rows[v.sel].act == A_WD_PIECE)
        for (size_t i = 0; i < v.rows.size(); ++i)
            if (v.rows[i].act == A_WD_DEFAULT) {
                g_cc.sel = v.sel = static_cast<int>(i);
                return;
            }
}
void cc_publish()
{
    cc_auto_frame();
    {  // shop-ui (review): the body-swap help row comes or goes at the top of the page shown: the chosen row stays the same row
        static bool was_cross = false;
        static int was_page = 1 << 30;
        const bool c = su_cross_page();
        if (g_cc.page == was_page && c != was_cross)
            g_cc.sel = std::max(0, g_cc.sel + (c ? 1 : -1));
        was_cross = c, was_page = g_cc.page;
    }
    CcView v;
    cc_build(v);
    // F5CLEAN GUESS S1. 16:26:03.240 ready vs 05.235 first calm body. Only extend a curtain
    // already up on entry/remake. Never re-arm it on slider or wardrobe changes. If the body
    // never settles, after 3 s go back to the usual 350 ms wardrobe check and its existing cap.
    if (g_cfg.f5_reveal && g_sul.on && g_subj.on && !g_subj.cross && g_now - g_sul.t0 < 3.0 && !subj_body_ready())
        g_sul.ready_at = 0;
    su_load_fill(v);  // ui1: a character coming into the editor - the curtain's steps
    su_open_on_worn(v);
    cc_pick_hold_tick();  // VIEWCOVER hold
    tk_lap("editor: before pictures");
    tb_tick(v);  // ui2: pictures - a tried-on piece's, the page's bake (thumbs.inc)
    tk_lap("pictures (bake)");
    if (!tb_busy())  // (the bake puts the pieces on itself: no try-on meanwhile)
        su_prev_tick(v);
    if (g_sup.on && g_sup.pe == g_pe.on && g_sup.owner == su_set_owner())  // a try-on is only looked at: the marks say what is worn
        for (auto& r : v.rows) {                                               // (as a shop keeps "equipped" on yours meanwhile)
            const WearSet& w = g_sup.saved;
            if (r.act == A_WD_OWN && r.arg >= 0)
                r.on = r.arg == 31 ? !wd_cut_pending(w) : !w.has(r.arg);
            else if (r.act == A_WD_NONE && r.arg >= 0)
                r.on = w.has(r.arg) && w.kinds.at(r.arg).empty();
            else if (r.act == A_WD_DEFAULT && r.arg >= 0)
                r.on = cr_default_on(w, r.arg);
            else if (r.act == A_WD_PIECE && wd_arg_ok(r.arg)) {  // a catalog piece or a person's own (wear.inc)
                const int pk = wd_arg_kind(r.arg);
                r.on = w.has(pk) && wd_marked(w.kinds.at(pk), wd_arg_item(r.arg));
            } else
                continue;
            r.value = r.on ? "on now" : "";
        }
    if (g_sup.on)  // the piece being tried on says so (the panel's buttons offer to keep it)
        for (auto& r : v.rows)
            if (r.act == A_WD_PIECE && r.arg == g_sup.piece)
                r.value = "trying on", r.on = false;
    if (g_sup.on && g_sup.pe && g_pe.on && !g_sup.pe_dirty) {  // a person's try-on is only looked at: the head does not say "not saved yet"
        const std::string tag = " - not saved yet";
        if (const auto at = v.base.find(tag); at != std::string::npos)
            v.base.replace(at, tag.size(), g_pe.saved ? " - saved" : "");
    }
    if (g_sup.on && g_sup.pe == g_pe.on && g_wd_strip_kinds.size() == v.kind_changed.size())  // a try-on is only looked at: the marks show the picks
        for (size_t c = 0; c < v.kind_changed.size(); ++c)
            v.kind_changed[c] = g_sup.saved.has(g_wd_strip_kinds[c]) || hc_kind_on(g_wd_strip_kinds[c]) ? 1 : 0;
    if (g_sup.on && g_sup.pe == g_pe.on && cc_is_wd(g_cc.page) && v.tab >= 0 && v.tab < static_cast<int>(v.tab_changed.size())) {  // and the page's tab
        const WdPage& P = WD_PAGES[cc_wd_index(g_cc.page)];
        v.tab_changed[v.tab] = std::any_of(P.kinds.begin(), P.kinds.end(), [&](int k) { return g_sup.saved.has(k); }) ? 1 : 0;
    }
    if (g_su_conf.act && g_now >= g_su_conf.until) {  // a reset not pressed again: it lapses, and so does its note
        g_su_conf = {};
        if (g_cc_note.rfind("Press again to ", 0) == 0)
            g_cc_note.clear();
    }
    {  // shop-ui: what just happened is said on the page it happened on; another page starts without it (12-10: "Undone" stayed on every page)
        static int note_page = -1000000;
        static std::string note_seen;
        const int note_key = g_cc.page * 1000 + (cc_is_wd(g_cc.page) ? g_wd_sel[cc_wd_index(g_cc.page)] : 0);  // a kind of the strip too (12-10: "Tops: Jason's own again" stayed on Hoodies)
        if (note_key != note_page) {
            if (note_page != -1000000 && !g_cc_note.empty() && g_cc_note == note_seen && !v.busy && !g_sup.on)
                g_cc_note.clear();
            note_page = note_key;
        }
        note_seen = g_cc_note;
    }
    v.note = g_cc_note;
    tb_fill(v);  // ui2: the pictures' keys and states, the bake's curtain
    for (auto& r : v.rows)  // a reset waiting for its second press says so
        if (r.kind == 0 && su_conf_pending(r))
            r.value = "press again";
        else if (r.kind == 6 && su_row_deletable(r) && su_conf_pending(r))  // and a saved character or outfit about to be removed
            r.value = "press again to remove";
    if (v.sel >= 0 && v.sel < static_cast<int>(v.rows.size()) && v.rows[v.sel].act == A_WD_PIECE && v.rows[v.sel].value != "trying on" &&
        wd_arg_ok(v.rows[v.sel].arg) && wd_stack(wd_arg_kind(v.rows[v.sel].arg)))
        v.enter = v.rows[v.sel].on ? "Take off" : "Add";  // tattoos, makeup, jewellery: Enter adds or takes off, it does not replace
    if (g_cc.page == P_SETTINGS && v.sel >= 0 && v.sel < static_cast<int>(v.rows.size()) && v.rows[v.sel].act == A_SETTING) {
        const auto all = su_settings();
        if (v.rows[v.sel].arg >= 0 && v.rows[v.sel].arg < static_cast<int>(all.size()))
            v.desc = all[v.rows[v.sel].arg].desc;
    }
    std::string sig = v.base + "|" + v.npc + "|" + v.note + "|" + v.keys + "|" + std::to_string(v.sel) + "|" + std::to_string(v.tab) + (v.open ? "o" : "c") + std::to_string(v.grab) + "b" + std::to_string(v.busy) +
                      (v.can_undo ? "u" : "") + (v.can_redo ? "r" : "") + (v.cmp ? "m" : "") + std::to_string(v.top) + "w" + std::to_string(v.who * 100 + v.swap * 10 + v.cam + 1);
    sig += "L" + std::to_string(v.load * 10 + v.load_slot) + "/" + std::to_string(v.load_ms / 1000) + v.load_who + (v.can_save ? "S" : "") + (v.can_reset ? "R" : "");  // ui1
    for (int c : v.kind_count)
        sig += std::to_string(c) + ".";
    for (size_t i = 0; i < v.tabs.size(); ++i)
        sig += v.tabs[i] + (v.tab_changed[i] ? "*" : "") + ",";
    sig += "dye" + std::to_string(v.dye_session);
    for (auto& r : v.rows) {
        sig += r.text + "=" + r.value + (r.changed ? "*" : "") + (r.on ? "!" : "") + (r.frac >= 1.f && r.kind == 8 ? "~" : "") + "@" + r.var + ";";  // (var: the wheel's colour - keys move it with no other change, rel30 12-11)
        if (r.dye_item)
            sig += "d" + std::to_string(r.dye_item) + "/" + std::to_string(r.arg) + "/" + std::to_string(r.dye_rgb);
    }
    sig += "k" + std::to_string(v.kind) + "npc" + std::to_string(v.npc_session);
    if (v.npc_controls_who)
        sig += "ctl" + std::to_string(v.npc_controls_who);
    sig += tb_sig(v);
    for (size_t i = 0; i < v.kinds.size(); ++i)
        sig += v.kinds[i] + (i < v.kind_changed.size() && v.kind_changed[i] ? "*" : "") + ",";
    if (sig == g_cc.last_sig)
        return;
    g_cc.last_sig = sig;
    v.ver = ++g_cc.ver;
    std::lock_guard<std::mutex> lk(g_ccui.mx);
    g_ccui.view = std::move(v);
}
// (12-11 07:20 UTC, the owner: "seems to bug out if a pedestrian attacks me while I use the menu") While the editor is
// open the played one stands hidden in the world, and the people taken out of the picture still live: a fight with him
// went on unseen and the copy's script stopped running the mod for 10 s (02:14:13-02:14:23 local). Now nobody may hurt
// him or start on him while it is open: he cannot be hurt, everyone and the police leave him alone. Set once at the
// open, put back once at the close (no polling) - his can-be-hurt as it was read (bodyswap.inc 12-09: the invincible
// flag off alone left Jason unhurtable). The calls as the VISE trainer makes them (SET_EVERYONE/POLICE_IGNORE_PLAYER
// take the ped).
int bs_hurt_get(vise::NativeHandle h);              // bodyswap.inc
void bs_hurt_put(vise::NativeHandle h, int could);  // bodyswap.inc
constexpr uint64_t CCG_SET_EVERYONE_IGNORE_PLAYER = 0x76DA47ADCB9CF589ULL;  // PLAYER::SET_EVERYONE_IGNORE_PLAYER (Ped, b)
constexpr uint64_t CCG_SET_POLICE_IGNORE_PLAYER = 0x3CDC5451252F7504ULL;    // PLAYER::SET_POLICE_IGNORE_PLAYER (Ped, b)
struct CcGuard {
    bool on = false;
    vise::NativeHandle ped{};
    int could = -1;  // GET_ENTITY_CAN_BE_DAMAGED before the open (-1 not read)
} g_cc_guard;
void cc_guard(bool on)
{
    CcGuard& g = g_cc_guard;
    if (on == g.on)
        return;
    if (on) {
        if (g_bs_on) {  // the swap holds the bodies' can-be-hurt itself (bodyswap.inc): not touched
            logf("editor guard: not set - a body swap is on and holds the bodies' can-be-hurt itself");
            return;
        }
        const auto me = real_player_ped();
        if (!me.valid() || !exists(me))
            return;
        g.ped = me, g.could = bs_hurt_get(me);
        ent_call(nat::SET_ENTITY_INVINCIBLE, me, 1);
        ent_call(CCG_SET_EVERYONE_IGNORE_PLAYER, me, 1);
        ent_call(CCG_SET_POLICE_IGNORE_PLAYER, me, 1);
        g.on = true;
        logf("editor guard: on - while the editor is open the played one cannot be hurt and everyone (the police too) leaves him alone (can-be-hurt was %d, now %d)",
             g.could, bs_hurt_get(me));
        return;
    }
    const vise::NativeHandle ped = g.ped;
    const int could = g.could;
    g = CcGuard{};
    if (!ped.valid() || !exists(ped)) {
        logf("editor guard: off - the body it was set on is gone, nothing to put back");
        return;
    }
    bs_hurt_put(ped, could);
    ent_call(CCG_SET_EVERYONE_IGNORE_PLAYER, ped, 0);
    ent_call(CCG_SET_POLICE_IGNORE_PLAYER, ped, 0);
    logf("editor guard: off - can-be-hurt back to %d (read at the open: %d), everyone and the police see him again", bs_hurt_get(ped), could);
}
// #15 (issue "Disable controller input when Modmee menu is open": the pad still walked, jumped and opened the phone behind
// the editor). The game's own lock, as its shops use it while you browse (WorldEvents.Shops: player reasons 0 and 2 added
// under the shop's key at the open, removed at the close): the player's record holds a list of reasons, each under the key
// of whoever added it, and the game takes no control input from the player while any is held. Ours go in under our own
// key once at the open and come out once at the close and at the unload; a hot-load clears any of ours a crashed run
// left. With a key of its own we never take away a reason the game put there itself: control the game had off stays off.
// The panel gets keyboard and mouse input directly. Buttons come from the
// trainer page, XInput or PlayStation HID. A trainer page with no XInput
// slot still uses GET_CONTROL_NORMAL for the right stick (cc_pad_tick).
// (Native names in the VISE list are GTA V's: 0xD9EE36D7A7D55161 "SET_PLAYER_CONTROL" is this game's reason ADD with the
// shop's arguments (record, reason, key); 0xCCFB5B184D9361EA its REMOVE; 0x726FFB7950D1EB82 the local player's record.)
constexpr uint64_t CCL_REASON_ADD = 0xD9EE36D7A7D55161ULL;     // (PlayerRecordId, int reason, HashString key)
constexpr uint64_t CCL_REASON_REMOVE = 0xCCFB5B184D9361EAULL;  // REMOVE_PLAYER_REASON_OVERRIDE (PlayerRecordId, int reason, HashString key)
constexpr uint64_t CCL_LOCAL_RECORD = 0x726FFB7950D1EB82ULL;   // GET_LOCAL_PLAYER_RECORD_ID () -> PlayerRecordId (0: none)
constexpr uint32_t CCL_KEY = 0x4D4D4535u;                       // ours ("MME5"); the shops' is 0x1F1CFE57
constexpr int CCL_REASONS[] = {0, 2};                           // the two the shops hold while you browse
struct CcLock {
    bool on = false;
    int rec = 0;  // the record the reasons went on
    uintptr_t program = 0;
    uint32_t key = 0;
    uint32_t load = 0;
} g_cc_lock;
int ccl_record()
{
    vise::NativeCall nc{};
    return call(CCL_LOCAL_RECORD, nc) ? nc.return_i32() : 0;
}
bool ccl_reasons(uint64_t h, int rec)
{
    bool ok = true;
    for (int r : CCL_REASONS) {
        vise::NativeCall nc{};
        nc.push_i32(rec);
        nc.push_i32(r);
        nc.push_u32(CCL_KEY);
        ok = call(h, nc) && ok;
    }
    return ok;
}
bool cc_lock(bool on, const char* why)
{
    CcLock& l = g_cc_lock;
    if (on == l.on)
        return true;
    if (on) {
        int slot = -1;
        if (!g_cfg.pad_lock)
            return true;
        l.program = current_program(slot);
        l.key = cur_script_key();
        l.load = g_load_over_gen;
        if (g_cfg.f5_thread_release && (!l.program || !l.key)) {
            logf("FIX3 pad: no script identity at open - lock skipped");
            return false;
        }
        const int rec = ccl_record();
        if (rec == 0) {
            logf("pad lock: not set (%s) - the game names no player record now; the game still gets the pad", why);
            return false;
        }
        if (!ccl_reasons(CCL_REASON_ADD, rec)) {
            ccl_reasons(CCL_REASON_REMOVE, rec);
            logf("pad lock: not set (%s) - the game refused the call; the game still gets the pad", why);
            return false;
        }
        l.on = true, l.rec = rec;
        logf("pad lock: on (%s) - requested player reasons 0 and 2, record %d", why, rec);
        return true;
    }
    const int rec = l.rec, now = ccl_record();
    const bool removed = ccl_reasons(CCL_REASON_REMOVE, rec);
    if (removed) l = CcLock{};
    if (now != 0 && now != rec)
        ccl_reasons(CCL_REASON_REMOVE, now);  // (another record since: ours come off that one too - a key of ours, nobody else's)
    logf("pad lock: off (%s) - asked to remove our reasons (record %d%s, calls ok %d)", why, rec, now != 0 && now != rec ? ", and the one played now" : "", removed);
    return removed;
}
void cc_lock_boot()  // a hot-load after a run that ended without its close: any reason of ours it left comes off, once
{
    const int rec = ccl_record();
    if (rec != 0)
        ccl_reasons(CCL_REASON_REMOVE, rec);
}
void ch_begin();
// The game files MME5 reasons by script thread. One thread can run different
// programs between open and close, and one program can run on several threads.
// Removing our own reasons needs the thread. Keep the stronger program and
// player checks for the optional position reset, which isn't keyed to MME5.
struct CcRelease {
    bool pending = false;
    uintptr_t program = 0;
    uint32_t key = 0, load = 0;
    int rec = 0, tries = 0;
    uint64_t start = 0, next = 0;
    bool removed = false;
} g_cc_release;
void cc_release_tick()
{
    auto& r = g_cc_release;
    if (!r.pending)
        return;
    const uint64_t now = GetTickCount64();
    const bool late = now - r.start > 5000;
    // Do not discard an unserviced release. A paused owner may return after
    // many seconds. Only the short-lived position check expires.
    if (late && r.removed) {
        logf("FIX3 release: reasons removed, position still frozen or unknown; no further position changes");
        r.pending = false;
        return;
    }
    if (now < r.next || cur_script_key() != r.key || in_load())
        return;
    ++r.tries;
    r.next = now + (late ? 1000 : 100);
    if (!r.removed) {
        r.removed = cc_lock(false, "the editor closed on its opening thread");
        if (!r.removed) return;
    }
    const auto me = real_player_ped();
    if (r.load != g_load_over_gen || !unfz_same(me, g_unfz_h) || !exists(me) || ccl_record() != r.rec) {
        logf("FIX3 release: try %d thread %u - player or load changed, no FREEZE", r.tries, r.key);
        r.pending = false;
        return;
    }
    int fz = cc_q(0xA848BFF0F7C2B682ULL, me);
    const bool eligible = !late && g_cfg.close_unfreeze && g_unfz_open_fz == 0;
    if (eligible && fz == 1 && in_owner_script(r.program) && cc_unfreeze_now("FIX3 opening script"))
        fz = cc_q(0xA848BFF0F7C2B682ULL, me);
    logf("FIX3 release: try %d +%llu ms thread %u frozen %d (open %d, record %d)", r.tries,
         static_cast<unsigned long long>(now - r.start), r.key, fz, g_unfz_open_fz, r.rec);
    if (fz == 0 || !eligible)
        r.pending = false;
}
// Both runners map keyboard keys to gameplay actions even while a window
// in the game's process owns focus. Protect F5 at the game input layer.
// Requests expire with the frame. Never undo another script's lock.
constexpr uint32_t cc_input_hash(const char* name)
{
    uint32_t h = 0;
    while (*name) {
        h += static_cast<unsigned char>(*name++);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    return h + (h << 15);
}
void cc_pad_closing(uint32_t buttons)
{
    if (buttons != cpad::B && buttons != (cpad::RB | cpad::RIGHT)) return;
    g_cpad.closing = buttons & g_cpad.was;
    g_cpad.closing_until = GetTickCount64() + 500;  // bound a stale sample after disconnect
}
void cc_menu_controls()
{
    if (g_cc.open && g_cfg.pad && g_cpad.page) {
        InterlockedIncrement(&g_cpad.page->heartbeat);
        InterlockedExchange(&g_cpad.page->menu_open, 1);
        g_cpad.held = true;
    } else if (g_cpad.held) cc_pad_release();
    if (g_cc.open || !g_cfg.pad_lock || !g_cfg.pad) g_cpad.closing = 0;
    if (!g_cfg.pad_lock || (!g_cc.open && !g_cpad.closing)) return;
    bool ok = true;
    auto disable = [&](int group, uint32_t action) {
        vise::NativeCall nc{};
        nc.push_i32(group);
        nc.push_u32(action);
        nc.push_bool(g_cc.open);  // after close, never extend to related actions
        ok = call(0xF863094301664992ULL, nc) && ok;
    };
    if (!g_cc.open) {
        // The trainer page holds every menu button. Release it immediately
        // and suppress only a still-held closing gesture on either runner.
        if (GetTickCount64() >= g_cpad.closing_until) g_cpad.closing = 0;
        g_cpad.closing &= g_cpad.page ? static_cast<uint32_t>(g_cpad.page->buttons) : g_cpad.xb.load();
        if (g_cpad.closing & cpad::B) {
            disable(0, cc_input_hash("input_melee_attack"));
            disable(0, cc_input_hash("input_context_b"));
            disable(0, cc_input_hash("input_frontend_cancel"));
            disable(2, cc_input_hash("input_game_menu_cancel"));
            disable(2, cc_input_hash("input_script_rright"));
        }
        if (g_cpad.closing & cpad::RB) {
            disable(0, cc_input_hash("input_cover"));
            disable(2, cc_input_hash("input_game_menu_tab_right"));
            disable(2, cc_input_hash("input_script_rb"));
        }
        if (g_cpad.closing & cpad::RIGHT) {
            disable(0, cc_input_hash("input_frontend_right"));
            disable(0, cc_input_hash("input_character_wheel"));
            disable(0, cc_input_hash("input_show_switch_character"));
            disable(0, cc_input_hash("input_switch_character"));
            disable(0, cc_input_hash("input_switch_character_alt"));
            disable(2, cc_input_hash("input_game_menu_right"));
            disable(2, cc_input_hash("input_script_pad_right"));
        }
        return;
    }
    static_assert(cc_input_hash("input_map") == 0xE31C6A41u);
    static constexpr uint32_t actions[] = {
        cc_input_hash("input_map"), cc_input_hash("input_frontend_pause"), cc_input_hash("input_frontend_pause_alternate"),
        cc_input_hash("input_frontend_up"), cc_input_hash("input_frontend_down"), cc_input_hash("input_frontend_left"),
        cc_input_hash("input_frontend_right"), cc_input_hash("input_frontend_accept"), cc_input_hash("input_frontend_cancel"),
        cc_input_hash("input_next_camera"), cc_input_hash("input_next_camera_alt"),
        cc_input_hash("input_move_lr"), cc_input_hash("input_move_ud"), cc_input_hash("input_look_lr"), cc_input_hash("input_look_ud"),
        cc_input_hash("input_phone"), cc_input_hash("input_look_behind"), cc_input_hash("input_open_wheel_menu"),
        cc_input_hash("input_show_switch_character"), cc_input_hash("input_switch_character"), cc_input_hash("input_switch_character_alt"),
        cc_input_hash("input_character_wheel"), cc_input_hash("input_aim"), cc_input_hash("input_attack"), cc_input_hash("input_melee_attack"),
        cc_input_hash("input_context_a"), cc_input_hash("input_context_b"),
        cc_input_hash("input_context"), cc_input_hash("input_context_secondary"), cc_input_hash("input_sprint"), cc_input_hash("input_enter"),
        cc_input_hash("input_cover"), cc_input_hash("input_reload"), cc_input_hash("input_jump"), cc_input_hash("input_duck")
    };
    // Game menus and scripts also read group 2. Keep group 0's script
    // right-stick axes available for the trainer camera fallback.
    static constexpr uint32_t menu[] = {
        cc_input_hash("input_game_menu_up"), cc_input_hash("input_game_menu_down"),
        cc_input_hash("input_game_menu_left"), cc_input_hash("input_game_menu_right"),
        cc_input_hash("input_game_menu_accept"), cc_input_hash("input_game_menu_cancel"),
        cc_input_hash("input_game_menu_tab_left"), cc_input_hash("input_game_menu_tab_right"),
        cc_input_hash("input_game_menu_tab_left_secondary"), cc_input_hash("input_game_menu_tab_right_secondary"),
        cc_input_hash("input_game_menu_select"), cc_input_hash("input_game_menu_ls"),
        cc_input_hash("input_game_menu_rs"), cc_input_hash("input_script_pad_up"),
        cc_input_hash("input_script_pad_down"), cc_input_hash("input_script_pad_left"),
        cc_input_hash("input_script_pad_right"), cc_input_hash("input_script_rup"),
        cc_input_hash("input_script_rdown"), cc_input_hash("input_script_rleft"),
        cc_input_hash("input_script_rright"), cc_input_hash("input_script_lb"),
        cc_input_hash("input_script_rb"), cc_input_hash("input_script_lt"),
        cc_input_hash("input_script_rt"), cc_input_hash("input_script_ls"),
        cc_input_hash("input_script_rs"), cc_input_hash("input_script_select"),
        cc_input_hash("input_frontend_select"), cc_input_hash("input_frontend_pause"),
        cc_input_hash("input_frontend_pause_alternate"), cc_input_hash("input_map"),
    };
    for (uint32_t action : actions) disable(0, action);
    for (uint32_t action : menu) disable(2, action);
    static int last = -1;
    if (last != int(ok)) {
        logf("pad: panel action requests accepted=%d", ok);
        last = int(ok);
    }
}
void cc_pad_toggle()
{
    if (!g_cc.open && g_cfg.f5_thread_release) {
        const auto& l = g_cc_lock;
        if (!l.on) return;
        if (!l.program || !l.key) {
            logf("FIX3 release: no opening script identity, no FREEZE");
            cc_lock(false, "no opening script identity");
            return;
        }
        g_cc_release = {true, l.program, l.key, l.load, l.rec, 0, GetTickCount64(), 0};
        logf("FIX3 release: close on thread %u queued for thread %u", cur_script_key(), l.key);
        cc_release_tick();  // same script: synchronous, otherwise drained before the subject gate in on_tick
        return;
    }
    cc_lock(g_cc.open, g_cc.open ? "the editor opened" : "the editor closed");
    if (!g_cc.open && g_cfg.close_unfreeze) {
        cc_unfreeze_now("the editor closed");
        g_unfz_at = g_now + 1.0, g_unfz_step = 0;
    }
}
void cc_toggle()
{
    if (importRunning) { cancelImport=true; return; }
    if (g_cc_release.pending) {
        logf("FIX3 release: open ignored while the previous pad release is pending");
        return;
    }
    if (!g_cc.open && bs_editor_wait())
        return;  // bodyswap.inc: the story character's own body takes the controls back first; the editor opens then
    if (!g_cc.open)
        cc_unfreeze_mark_open();
    if (g_cc.open) {
        clothing_rgb::processLive(true);
        editor_pose::stop();
        su_prev_back("the editor closed");
        wd_finish_fitting();
        g_pe.leave();
        g_cc.search.clear();  // shop-ui: a shop starts each visit unfiltered
        cc_cmp(false);
        cc_cam_close();
        ch_begin();  // SMOOTH: the close hold starts with the copy still standing
    }
    if (!g_cc.open) {
        g_wd_changed_in_subj = false;  // the visit starts here, before the copy is ready
        g_game_open_who=g_cc_who;
        g_game_open_clothes=wardrobe_clothes();
        g_game_open_set=g_wear.kinds;
        g_game_open_tattoo_off=g_wear.tattoo_off;
        g_game_open_fit=wd_hair_fitted();
        g_game_open_full=g_full_model;
        g_game_open_edit=g_full_edit;
        g_cc_opening_outfit.begin();
    }
    live_cancel();
    g_cc.open = !g_cc.open;
    cc_menu_controls();  // claim the opening frame and release the trainer page on close
    if (g_cc.open) {
        g_cc_note.clear();  // shop-ui: a note from the last visit (or from the world while it was closed) is old news
        g_npc_browse = false;  // it always opens on the one you play
        // the editor's own place: a stand-in of the played character, so where they are (a car, a room) does not matter
        if (g_ccam_doll_auto && (g_who_played == PERSCHAR_LUCIA || g_who_played == PERSCHAR_JASON) && !g_subj.on && g_doll.st == CcDoll::Off)
            g_doll.model = 0, g_doll.up = g_ccam_doll_up, g_doll.want_who = g_who_played, g_doll.want = true;
        cc_ui_start();
        if (g_cc_ctls.empty())
            cc_ctl_load();
        g_cc_slots_at = -1e9;
    }
    logf("creator: %s", g_cc.open ? "opened (the panel takes keyboard and mouse from the game)" : "closed");
    cc_guard(g_cc.open);
    cc_pad_toggle();
    cc_publish();
}
void cc_reset_all()
{
    cc_mark(-2);
    cc_snap_put(cc_snap_base(), true);
    g_cc_note = "Everything is back at the base look (Undo brings it back).";
    logf("creator: reset to the base look");
}
// Reset the selected identity, sliders and cosmetic overrides. The game
// still owns its current outfit, including a mission costume or omitted layers.
void bs_back(const char* why, bool kill);  // bodyswap.inc
void cc_original()
{
    const uint32_t who = g_cc_who;
    if (g_pe.on || (who != PERSCHAR_LUCIA && who != PERSCHAR_JASON))
        return;
    su_prev_back("back to the original");
    lc_cancel();
    if (cc_mark(-14)) {
        CcSnap& u = g_cc_undo.back();
        u.look_ok = true;  // Undo puts the person's look back on too
        u.orig = true, u.orig_who = who, u.was_keep = wd_cur().was;
        u.head_keep = who == PERSCHAR_LUCIA ? g_cfg.head_model : 0;
        if (g_wear_cross)
            u.alt_keep_on = true, u.alt_keep = g_wear_alt;
    }
    const int look = cc_look_now();
    const size_t sliders = g_cc_over.size(), kinds = g_wear.kinds.size();
    cc_head_pick_end();
    cc_face_pick_end();
    if (g_cfg.face_only)
        ini_set("face_only", "0");
    if (who == PERSCHAR_LUCIA)  // the other person's head is Lucia's only (head_model): Jason's row leaves it alone
        cc_head_off();
    su_undo_wd_put({}, who, g_wear_cross);
    wd_cur().was.clear();
    if (g_wear_cross) {
        g_wear_alt.kinds.clear();
        g_wear_alt.tattoo_off.clear();
        g_wear_alt.was.clear();
        ++g_wd_gen;
    }
    g_full_model = 0;
    cc_snap_put(cc_snap_base(), true);
    if (look != -1)
        cc_pick_person(-1);
    if (g_bs_on)
        bs_back("back to the original", false);
    logf("back to the original: %s asked in the editor - look %d off, %zu sliders, %zu wardrobe kinds and the hair colour reset; next: %s",
         who == PERSCHAR_JASON ? "Jason" : "Lucia", look, sliders, kinds, orig_what(who).c_str());
    orig_ask(who);
    g_cc_note = std::string("Back to the original ") + (who == PERSCHAR_JASON ? "Jason" : "Lucia") + ": " + orig_what(who) + " (Undo brings your choices back).";
}
void cc_random_body()
{
    cc_mark(-3);
    const float fat = cc_rand(-0.45f, 0.7f), mus = cc_rand(-0.1f, 0.6f);
    for (const CcPair& p : CC_PAIRS)
        if (cg_has(p.m)) {
            const float want = p.fat ? fat + cc_rand(-0.15f, 0.15f) : cc_rand(-0.4f, 0.45f);
            cg_pair_add(p.m, p.l, want - cg_pair(p.m, p.l), false, false);
        }
    for (uint32_t id : CC_MUSCLE)
        if (cg_has(id))
            cg_pair_add(id, 0, mus + cc_rand(-0.12f, 0.12f) - cg_pair(id, 0), false, false);
    for (uint32_t id : {0x5a502ae2u, 0xa1aede2au, 0x6c83d62bu})  // butt size, belly roundness, hip width
        if (cg_has(id))
            cg_pair_add(id, 0, cc_rand(-0.15f, 0.5f) - cg_pair(id, 0), false, false);
    g_cc_note = "A random body (again for another; Undo goes back).";
}
void cc_reset_body()
{
    cc_mark(-4);
    // what a click on it took away is in the log (12-10: a character's 33 sliders and skin tone were gone and nothing said why)
    const size_t had = g_cc_over.size();
    const float size_was = g_cc_size;
    const int skin_was = g_cc_skin;
    for (const auto& c : g_cc_ctls)
        if (c.group != CC_UNNAMED && g_cc_over.erase(c.id))
            cc_retry_slider(c.id);
    g_cc_size = 0;
    g_cc_skin = 0;
    g_cc_warmth = 0;
    g_cc_wet = 0;
    cc_marks_set(0, "the body reset");
    cc_touch();
    logf("creator: the body is reset to the base look - %zu of %zu sliders put back, size %.3f -> 0, skin tone %d %% -> 0 (Undo brings them back)", had - g_cc_over.size(), had,
         size_was, skin_was);
    g_cc_note = "The body is back at the base look (Undo brings it back).";
}
void cc_random_face()
{
    cc_mark(-5);
    for (int c = 0; c < FS_N; ++c) {
        const FsCtl& k = FS_CTLS[c];
        if (!k.rnd)
            continue;
        const float r = (cc_rand(-0.5f, 0.5f) + cc_rand(-0.5f, 0.5f)) * 0.55f;  // most land near the middle, a few far out
        const float unit = cc_fs_scale(c) ? 0.01f : 0.0005f;
        g_fs_v[c] = std::clamp(std::round((r < 0 ? -r * k.lo : r * k.hi) / unit) * unit, k.lo, k.hi);
    }
    g_fs_dirty = true;
    cc_touch();
    g_cc_note = "A random face shape (again for another; Undo goes back).";
}
// one slider to a value
// The requested preview can spend several seconds loading while the previous
// character still owns the settings. Never send an edit to that character.
bool cc_face_wait()
{
    if (g_doll.want && (g_doll.model || (g_doll.want_who && g_doll.want_who != g_cc_who))) {
        g_cc_note = "Wait for the selected character to load before editing their face.";
        return true;
    }
    if (g_bs_on || (g_subj.on && g_subj.cross)) {
        g_cc_note = "Face editing is unavailable on a swapped body.";
        return true;
    }
    return false;
}
void cc_set_row(const CcRow& r, bool have_frac, float frac, int step, bool reset)
{
    if (r.act == A_FS && cc_face_wait()) return;
    if (r.kind != 1 || g_cc.cmp)
        return;
    if (r.act == material_rgb::slider) {
        material_rgb::channel(r.arg, have_frac, frac, step, reset);
        return;
    }
    if (r.act == A_PE_SIZE || r.act == A_PE_CTL || r.act == A_PE_SKIN) {  // a person of the world: their own record, not the played character's
        pe_set_row(r.act, r.arg, have_frac, frac, step, reset);
        return;
    }
    cc_mark(r.act * 4096 + r.arg + 1);
    const int c = r.arg;
    switch (r.act) {
    case A_FS: {
        if (c < 0 || c >= FS_N)
            return;
        const FsCtl& k = FS_CTLS[c];
        const float unit = cc_fs_scale(c) ? 0.01f : 0.0005f;  // 1 % or half a millimetre a step
        float nv = reset ? 0 : have_frac ? k.lo + frac * (k.hi - k.lo) : g_fs_v[c] + step * unit;
        nv = std::round(nv / unit) * unit;
        if (std::fabs(nv) < unit * 0.5f)
            nv = 0;
        g_fs_v[c] = std::clamp(nv, k.lo, k.hi);
        static double next_face_log = 0;
        static int last_face_control = -1;
        if (c != last_face_control || g_now >= next_face_log || reset) {
            logf("face slider: %s %.5f (%s, character %08x, editor copy %d, cross %d, swap %d)",
                 k.key, g_fs_v[c], k.mesh >= 0 ? "mesh" : "bone", g_cc_who, int(g_subj.on), int(g_subj.on && g_subj.cross), int(g_bs_on));
            next_face_log = g_now + 1.0;
            last_face_control = c;
        }
        g_fs_dirty = true;
        break;
    }
    case A_CM: {  // the shape of the chosen worn piece, a millimetre a step
        CmPiece* P = cm_selected();
        if (!P || c < 0 || c >= CM_N || !P->regions[c] || cm_rest())
            return;
        const float hi = cm_hi(), old = cm_value(*P, c);
        float nv = reset ? 0.f : have_frac ? CM_LO + frac * (hi - CM_LO) : old + step * 0.001f;
        nv = std::clamp(std::round(nv * 1000.f) / 1000.f, CM_LO, hi);
        cm_set_value(*P, c, nv);
        break;
    }
    case A_JG: {
        if (c < 0 || c >= JG_N)
            return;
        const JgCtl& k = JG_CTLS[c];
        if (c==JG_HEIGHT) {
            const float mm = reset ? k.def : have_frac ? k.lo+frac*(k.hi-k.lo) : g_jg_v[c]+step;
            g_jg_v[c]=std::clamp(std::round(mm),k.lo,k.hi);
            g_jg_dirty=true;
            break;
        }
        const float nv = reset ? k.def : have_frac ? k.lo + frac * (k.hi - k.lo) : g_jg_v[c] + step * 0.05f;
        g_jg_v[c] = std::clamp(std::round(nv * 20.f) / 20.f, k.lo, k.hi);
        g_jg_dirty = true;
        break;
    }
    case A_CF: {
        if (c < 0 || c >= CF_N)
            return;
        const float lo = CF_CTLS[c].lo;
        const float nv = reset ? 0.f : have_frac ? lo + frac * (FIT_HI - lo) : g_cf_v[c] + step * 0.5f;
        g_cf_v[c] = std::clamp(std::round(nv * 2.f) / 2.f, lo, FIT_HI);
        g_cf_dirty = true;
        break;
    }
    case A_SIZE:
        if (reset)
            g_cc_size = 0;
        else {
            const float nv = have_frac ? CC_MIN_SIZE + frac * (CC_MAX_SIZE - CC_MIN_SIZE) : cc_size_now() + step * 0.005f;
            g_cc_size = std::clamp(std::round(nv * 1000.f) / 1000.f, cc_other() ? std::max(cc_size_base(), CC_MIN_SIZE) : CC_MIN_SIZE, CC_MAX_SIZE);  // never below Lucia's own size, and never below the character's own
        }
        break;
    case A_WARMTH: {
        const int nv = reset ? 0 : have_frac ? int(std::lround(-100.f+frac*200.f)) : g_cc_warmth+step*5;
        g_cc_warmth=std::clamp(nv,-100,100);
        break;
    }
    case A_SKIN: {
        const int nv = reset ? 0 : have_frac ? static_cast<int>(std::lround(-100.f + frac * 200.f)) : g_cc_skin + step * 5;
        g_cc_skin = std::clamp(nv, -100, 100);
        break;
    }
    case A_WET: {
        const int nv = reset ? 0 : have_frac ? static_cast<int>(std::lround(frac * 100.f)) : g_cc_wet + step * 5;
        g_cc_wet = std::clamp(nv, 0, 100);
        break;
    }
    case A_HC: {  // any colour: hue, strength, brightness (root, then tip), streaks
        const int t = c / 16, f = c % 16;
        if (c < 0 || t >= HC_N || f > 6 || g_pe.on)
            return;
        HcCol& x = g_cc_hair.t[t];
        if (!t && f==6 && !x.on) {
            if (reset || (have_frac ? frac<=0 : step<=0)) return;
            if (!hc_begin(x)) {
                g_cc_note="Choose a base colour or wait for the hair to load.";
                return;
            }
        }
        const HcCol def;
        int* const val[] = {&x.h, &x.s, &x.v, &x.th, &x.ts, &x.tv, &x.streak};
        const int start[] = {def.h, def.s, def.v, def.th, def.ts, def.tv, def.streak};
        const bool hue = f == 0 || f == 3;
        const int hi = hue ? 359 : 100, unit = hue ? 3 : f == 6 ? 5 : 2;
        const int nv = reset ? start[f] : have_frac ? static_cast<int>(std::lround(frac * static_cast<float>(hi))) : *val[f] + step * unit;
        *val[f] = hue && !have_frac ? ((nv % 360) + 360) % 360 : std::clamp(nv, 0, hi);  // the keys go round the colour circle
        break;
    }
    case A_FAT:
    case A_MUSCLE: {
        const float lo = CC_MACRO_LO[r.act - A_FAT], hi = CC_MACRO_HI[r.act - A_FAT];
        const float nv = reset ? 0.f : have_frac ? lo + frac * (hi - lo) : cc_macro(r.act) + step * 0.05f;
        cc_macro_set(r.act, std::clamp(std::round(nv * 100.f) / 100.f, lo, hi));
        break;
    }
    case A_PAIR: {
        if (c < 0 || c >= static_cast<int>(std::size(CC_PAIRS)))
            return;
        const CcPair& p = CC_PAIRS[c];
        float lo = 0, hi = 0;
        cg_pair_range(p.m, p.l, lo, hi);
        const float cur = cg_pair(p.m, p.l);
        const float nv = have_frac ? std::round((lo + frac * (hi - lo)) * 100.f) / 100.f : std::round((cur + step * 0.05f) * 20.f) / 20.f;
        cg_pair_add(p.m, p.l, nv - cur, reset);
        break;
    }
    case A_CTL: {
        if (c < 0 || c >= static_cast<int>(g_cc_ctls.size()))
            return;
        const uint32_t id = g_cc_ctls[c].id;
        if (reset) {
            if (g_cc_over.erase(id))
                cc_retry_slider(id);
            break;
        }
        if (g_cc_ctls[c].rev)
            frac = 1.f - frac, step = -step;
        const float cur = cg_val(id);
        const float nv = have_frac ? std::round((CC_MIN_CTL + frac * (CC_MAX_CTL - CC_MIN_CTL)) * 100.f) / 100.f : std::round((cur + step * 0.05f) * 20.f) / 20.f;
        g_cc_over[id] = std::clamp(nv, CC_MIN_CTL, CC_MAX_CTL);
        cc_retry_slider(id);
        break;
    }
    default:
        return;
    }
    cc_touch();
}
void hv_start();
void hv_stop(const char* why);
// a button, a line of a list or one of a row of choices (chip: which one; -1: the next)
// shop-ui: a reset asks twice - the first press says what it will do and the row says PRESS AGAIN; a second press on the
// same row within 4 s does it. One stray click (or a slip of the pad's A) must not wipe a character.
bool su_confirm(const CcRow& r)
{
    const std::string dw = r.act == A_DEFAULTS ? "return " + cd_what() + (g_pe.on ? " to their own" : " to the defaults") + " - only this category changes" : std::string();
    const char* what = r.act == A_DEFAULTS   ? dw.c_str()
                     : r.act == A_RESET_BODY ? "reset the body: every body slider, the size and the skin tone go back to the base look"
                     : r.act == A_RESET_ALL  ? "reset everything to the base look"
                     : r.act == A_FS_RESET   ? "reset the face shape"
                     : r.act == A_WD_RESET   ? "give everything on this page back"
                     : r.act == A_PE_RESET   ? "put them back as the game made them: every change not saved goes"
                     : r.act == A_REPAIR_BODY ? "remove the active whole look and restore the played character's own body after closing"
                     : r.act == A_ORIGINAL   ? "restore the original look and check the played character's stored body. A damaged body is backed up before repair"
                                             : nullptr;
    if (!what) {
        g_su_conf = {};
        return true;
    }
    if (su_conf_pending(r)) {
        if (g_now - g_su_conf.armed < 0.35)  // the second click of a double-click (or a bounce of the pad's A)
            return false;
        g_su_conf = {};
        logf("panel: '%s' confirmed", r.text.c_str());
        return true;
    }
    g_su_conf = {r.act, r.arg, g_now + 4.0, g_now};
    // (the wardrobe's give-back and a person's reset are not in the undo: the note does not promise it there)
    const bool undo = r.act != A_REPAIR_BODY && r.act != A_WD_RESET && r.act != A_PE_RESET && !(r.act == A_DEFAULTS && g_pe.on);
    g_cc_note = std::string("Press again to ") + what + (undo ? ". Undo also brings it back." : ".");
    return false;
}
// shop-ui: removing a saved character asks twice too (the key, the pad and the REMOVE click)
bool su_slot_del_ok(const CcRow& r)
{
    if (su_conf_pending(r)) {
        if (g_now - g_su_conf.armed < 0.35)  // the second click of a double-click
            return false;
        g_su_conf = {};
        logf("panel: removing '%s' confirmed", r.text.c_str());
        return true;
    }
    g_su_conf = {r.act, r.arg, g_now + 4.0, g_now};
    g_cc_note = "Press again to remove " + r.text + ". A copy is kept in modmee_saved\\removed.";
    return false;
}
// shop-ui: after a saved character is removed, the selection stays on a saved character (the next one moves up into
// its place) or goes up to the one before / "Save ...". It used to drop forward onto the Tools heading and land on
// "Reset everything".
void su_sel_after_del(int at)
{
    CcView t;
    cc_build(t);
    const int n = static_cast<int>(t.rows.size());
    if (n == 0)
        return;
    at = std::clamp(at, 0, n - 1);
    if (su_row_deletable(t.rows[at])) {
        g_cc.sel = at;
        return;
    }
    for (int k = at; k >= 0; --k)
        if (t.rows[k].kind != 2 && t.rows[k].kind != 3 && t.rows[k].kind != 4) {
            g_cc.sel = k;
            return;
        }
}
void cc_press_do(const CcRow& r, int chip);
bool ix_press(const CcRow& r, int chip);  // impex.inc: an import / export press (true: done)
// a press on a row; a wardrobe press that changed what Lucia or Jason wear (a piece kept or put on, None, "own again", a
// page's reset) becomes one Undo step - a try-on (only looking) does not
void cc_press(const CcRow& r, int chip)
{
    clothing_rgb::cancelCard();
    const bool wd = !g_pe.on && !g_cc.cmp && (r.act == A_WD_PIECE || r.act == A_WD_NONE || r.act == A_WD_OWN || r.act == A_WD_DEFAULT || r.act == A_WD_RESET || r.act == A_SURPRISE_WD || r.act == A_OUTFIT || r.act == A_PP_OUTFIT || (r.copyClothes && chip==103));
    if (!wd) {
        cc_press_do(r, chip);
        return;
    }
    CcSnap pre = cc_snap_take();
    if (r.act == A_WD_OWN && r.arg == 31) {
        const auto* saved = su_before_preview();
        pre.cut.take(saved ? *saved : g_wear);
    }
    // Both direct clicks and accepted try-ons pass through here.
    const bool outfit = r.act == A_SURPRISE_WD && r.arg == 3;
    const bool fitting = outfit || (r.act == A_WD_PIECE && wd_arg_ok(r.arg) && wd_garment(wd_arg_kind(r.arg)));
    const auto* prior = fitting ? su_before_preview() : nullptr;
    WearSet before;
    if (fitting) before = prior ? *prior : g_wear;
    cc_press_do(r, chip);
    if (fitting) wd_track_pick(outfit ? -1 : wd_arg_kind(r.arg), before);
    std::map<int, std::vector<Item>> now;
    uint32_t o = 0;
    bool c = false;
    std::vector<Item> removed;
    if (pre.wd && su_undo_wd_take(now, o, c, &removed) && o == pre.wowner && c == pre.wcross &&
        (now != pre.wkinds || removed != pre.tattoo_off || pre.hair != g_cc_hair || (pre.cut.release && !wd_cut_pending(g_wear)))) {
        // Undo must also restore a native tattoo removed from a partial stack.
        // It may already be missing from the copy when the user presses Undo.
        if (r.act == A_WD_PIECE && pre.wkinds.count(38))
            for (const auto& x : removed)
                if (!wd_item_in(pre.tattoo_off, x.h) && !wd_item_in(pre.wkinds.at(38), x.h))
                    pre.wkinds.at(38).push_back(x);
        // Follow the equipped card if the haircut changed the fit hint row.
        if (r.act == A_WD_PIECE && wd_arg_ok(r.arg) && wd_arg_kind(r.arg) == 31)
            g_su_reselect = true;
        g_cc_undo.push_back(std::move(pre));
        if (g_cc_undo.size() > 60)
            g_cc_undo.erase(g_cc_undo.begin());
        g_cc_redo.clear();
        g_cc_undo_key = 0;
    }
}
void cc_press_do(const CcRow& r, int chip)
{
    if ((r.act == A_FS_RESET || r.act == A_RANDOM_FACE || (r.act == A_DEFAULTS && g_cc.page == P_FACE)) && cc_face_wait()) return;
    if (g_cc.cmp)
        return;
    tb_on_press(r.act);  // ui2 B2: a click or Enter on a row pauses the pictures (they go on after g_tbt.resume s); the rack's go on under a page change
    const auto& original = g_sup.on && !g_sup.pe && !g_pe.on && g_sup.owner == g_cc_who && g_sup.cross == g_wear_cross
                           ? g_sup.cover_base : g_wd_seen;
    if (su_prev_press(r))
        return;
    if (!su_confirm(r))
        return;
    if (chip==103 && r.copyClothes) { lc_copy(r); return; }
    if (ix_press(r, chip))
        return;
    auto cycle = [&](int& f, int n) {
        f = chip >= 0 && chip < n ? chip : (f + 1) % n;
        ++g_cc.top;
    };
    switch (r.act) {
#ifndef MODMEE_CHARACTER
    case 981: case 982: case 983:
        if (g_cc.page==P_WHO && !g_pe.on && !g_npc_browse && !clothing_rgb::open && !g_cc.cmp)
            imported::press(r.act,r.arg);
        return;
#endif
    case clothing_rgb::toggle: case clothing_rgb::next: case clothing_rgb::prev:
    case clothing_rgb::apply: case clothing_rgb::reset:
        if (r.act == clothing_rgb::toggle || r.act == clothing_rgb::next || r.act == clothing_rgb::prev) {
            if (r.act != clothing_rgb::toggle && r.arg != clothing_rgb::revision) break;
            clothing_rgb::processLive(true);
            clothing_rgb::press(r.act, clothing_rgb::revision);
        } else clothing_rgb::press(r.act, r.arg);
        return;
    case material_rgb::next: case material_rgb::previous: case material_rgb::save:
        material_rgb::press(r.act);
        return;
    case A_HC_ON:
    case A_HC_TIP: {  // any colour for hair and beard: on or off, tips of their own or not
        if (r.arg < 0 || r.arg >= HC_N || g_pe.on)
            break;
        HcCol& x = g_cc_hair.t[r.arg];
        HcCol next=x;
        if (r.act==A_HC_TIP && !r.arg && !next.on) {
            if (!chip) break;
            if (!hc_begin(next)) {
                g_cc_note="Choose a base colour or wait for the hair to load.";
                break;
            }
        }
        cc_mark(r.act * 4096 + r.arg + 1);
        x=next;
        bool& b = r.act == A_HC_ON ? x.on : x.tip;
        b = chip >= 0 && chip < 2 ? chip == 1 : !b;
        cc_touch();
        const char* what = r.arg ? "Beard and eyebrows" : "The hair";
        if (r.act == A_HC_ON)
            g_cc_note = std::string(what) + (b ? ": any colour is on - the sliders choose it." : ": the colour of the list again.");
        else
            g_cc_note = b ? "Tips use their own colour." : "Tips follow the base palette.";
        logf("creator: any colour - %s %s %s", r.arg ? "beard and eyebrows" : "hair", r.act == A_HC_ON ? "colour" : "tips", b ? "on" : "off");
        break;
    }
    case A_MARKS: {  // #6 freckles and moles of a person's look, one zone (arg 0 face, 1 upper body, 2 legs): On (as the look has them) or Off
        if (g_pe.on || r.arg < 0 || r.arg > 2)
            break;
        const int bit = 1 << r.arg;
        const bool was = (g_cc_marks & bit) != 0;
        const bool off = chip >= 0 && chip < 2 ? chip == 1 : !was;
        if (off == was)
            break;
        cc_mark(A_MARKS * 4096 + r.arg + 1);
        cc_marks_set(off ? g_cc_marks | bit : g_cc_marks & ~bit, "the Body page");
        cc_touch();
        static const char* const WHERE[] = {"face", "upper body", "legs"};
        g_cc_note = std::string("Freckles and moles, ") + WHERE[r.arg] + (off ? ": off - a person's look goes on without them there." : ": as the look has them.");
        break;
    }
    case A_SETTING:
        su_setting_press(r.arg, chip);
        break;
    case A_WD_KIND:
    case A_WD_PIECE:
    case A_WD_NONE:
    case A_WD_OWN:
    case A_WD_DEFAULT:
    case A_WD_RESET:
    case A_WD_ALL:
    case A_WD_HAIR_FIT:
    case A_WD_JUMP:
        if (!g_pe.on && ((r.act == A_WD_PIECE && wd_arg_ok(r.arg) && wd_arg_kind(r.arg) == 32) ||
                         ((r.act == A_WD_DEFAULT || r.act == A_WD_OWN) && r.arg == 32))) {
            g_hc_keys.dirty = false;
            if (g_cc_hair.t[0].on) {
                g_cc_hair.t[0] = HcCol{};
                cc_touch();
            }
        }
        su_wardrobe_press(r.act, r.arg, chip, original);
        break;
    case A_PE_SAVE:
        pe_apply_all(r.arg);
        break;
    case A_PE_SLOT:
        pe_put_saved(r.arg);
        break;
    case A_PE_SLOT_NEW:
        pe_slot_new();
        break;
    case A_PE_LOOK:
        pe_look_pick(r.arg);
        break;
    case A_PE_RESET:
        pe_reset();
        break;
    case A_NPC:
        cc_who_ask(100 + r.arg);
        break;
    case A_NPC_NEAR:
        cc_who_ask(4);
        break;
    case A_WHO_CARD:  // ui1: a card of the Character page
        su_who_pick(r.arg);
        break;
    case A_CLOTH_VIEW:
        clothcolour_press(r.arg, chip);
        break;
    case A_HC_VIEW:
        if (!g_pe.on) {
            g_hc_game_list = chip < 0 ? !g_hc_game_list : chip == 1;
            g_cc.search.clear();
            ++g_cc.top;
        }
        break;
    case A_HC_MODE:
        if (!g_pe.on) {
            g_hc_mode=static_cast<HcMode>(chip>=0 && chip<3 ? chip : (int(g_hc_mode)+1)%3);
            ++g_cc.top;
        }
        break;
    case A_HC_GROUP:
    case A_HC_PART:
        if (!g_pe.on) {
            int& f = r.act == A_HC_GROUP ? g_hc_pick.group : g_hc_pick.part;
            f = chip >= 0 && chip < 5 ? chip : (f + 1) % 5;
        }
        break;
    case A_HC_PRESET:  // ui1: any colour's presets
        su_hc_preset(r.arg, chip);
        break;
    case A_FSEX:
        cycle(g_cc.f_sex, 3);
        break;
    case A_FAGE:
        cycle(g_cc.f_age, 4);
        break;
    case A_FSKIN:
        cycle(g_cc.f_skin, 7);
        break;
    case A_BP_OPEN: case A_BP_PICK: case A_BP_WHOLE:
    case A_BP_APPLY: case A_BP_CANCEL: case A_BP_BASE:
        body_preset::press(r.act,r.arg);
        break;
    case A_OWN:  // note 7h B (owner 12-11): "Lucia's own look" / "Jason's own look" is the way back to their original defaults
        lc_cancel();
        if (!g_pe.on && (g_cc_who == PERSCHAR_LUCIA || g_cc_who == PERSCHAR_JASON))
            cc_original();
        else
            cc_pick_person(-1);
        break;
    case A_NEAREST:
        live_begin(cc_other(), true);
        break;
    case A_PERSON:
        if (g_cc_face_pick)
            cc_pick_face(r.arg);
        else if (g_cc_head_pick)
            cc_pick_head(r.arg);
        else {
            lc_arm(r.arg);  // their clothes too, once the look is on
            if (body_preset::saved.body) { body_preset::select({}); cc_touch(); }
            cc_pick_person(r.arg);
        }
        break;
    case A_LOOK_CLOTHES:
        if (chip >= 0 && (chip == 1) == g_cfg.look_clothes)
            break;
        ini_set("look_clothes", g_cfg.look_clothes ? "0" : "1");
        g_cc_note = g_cfg.look_clothes ? "A person's look comes without their clothes now." : "A person's look brings their clothes along now.";
        break;
    case A_RANDOM_PERSON: {
        lc_cancel();  // "Surprise me: just the look" is the look alone
        const auto ppl = cc_face_people();
        if (!ppl.empty()) {
            const int k = ppl[static_cast<size_t>(cc_rand(0, 0.9999f) * ppl.size()) % ppl.size()];
            if (g_cc_face_pick)
                cc_pick_face(k);
            else if (g_cc_head_pick)
                cc_pick_head(k);
            else {
                if (body_preset::saved.body) { body_preset::select({}); cc_touch(); }
                g_full_model = 0;
                cc_pick_person(k);
            }
        }
        break;
    }
    case A_HEADFROM:
        if (g_cc_face_pick) cc_face_pick_end();
        if (g_cc_head_pick) {
            cc_head_pick_end();
            g_cc_note = "Head picking cancelled.";
        } else if (cc_head_now() != -1)
            cc_head_off();
        else
            cc_head_pick_begin();
        break;
    case A_FACEFROM:
        if (g_cc_face_pick) {
            cc_face_pick_end();
            g_cc_note = "Face picking cancelled.";
        } else if (cc_face_now() != -1)
            cc_face_off();
        else
            cc_face_pick_begin();
        break;
    case A_RANDOM_FACE:
        cc_random_face();
        break;
    case A_CM_PIECE:
        if (const auto off = cm_offered(); !off.empty()) {
            g_cm_sel = (cm_selected() ? g_cm_sel + 1 : 0) % static_cast<int>(off.size());
            g_cm_sel_id = off[g_cm_sel]->id;
        }
        break;
    case A_CM_RESET:
        if (CmPiece* P = cm_selected(); P && g_cm_v.count(P->id)) {
            cc_mark(-7);
            g_cm_v.erase(P->id);
            cc_touch();
            logf("cloth shape: piece %u (%s) is set back as made (Undo brings the shape back)", P->el, cm_kind_name(P->kind));
            g_cc_note = "That piece is back as made (Undo brings the shape back).";
        }
        break;
    case A_FREEZE_POSE:
        if (editor_pose::active.load()) {
            editor_pose::stop();
            g_cc_note = "Preview movement resumed.";
        } else if (editor_pose::start(cc_pose_target())) {
            g_cc_note = "Pose held. You can still move the camera and adjust sliders.";
        } else {
            g_cc_note = "Freeze needs a ready editor preview with a supported skeleton.";
        }
        break;
    case A_FS_RESET:
        cc_mark(-6);
        for (int c = 0; c < FS_N; ++c)
            g_fs_v[c] = 0;
        g_fs_dirty = true;
        cc_touch();
        logf("creator: the face shape is reset to the game's own (Undo brings it back)");
        g_cc_note = "The face shape is back at the game's own (Undo brings it back).";
        break;
    case A_RANDOM_BODY:
        cc_random_body();
        break;
    case A_SURPRISE_WD:
        su_surprise_wd(r.arg);
        break;
    case A_SURPRISE_PART:
        su_surprise_part();
        break;
    case A_SURPRISE_ALL:
        su_surprise_all();
        break;
    case A_OUTFIT:
        su_outfit_load(r.arg);
        break;
    case A_OUTFIT_PAGE: su_outfit_page(r.arg); return;
    case A_OUTFIT_COPY: su_outfit_copy_classic(r.arg); return;
    case A_OUTFIT_NEW:
        su_outfit_new();
        break;
    case A_PP_OUTFIT:
        su_pp_put(r.arg);
        break;
    case A_RESET_BODY:
        cc_reset_body();
        break;
    case A_DEFAULTS:  // "Return to Defaults": only the category in view
        cc_defaults(r.arg);
        break;
    case A_NAKED:
        if (chip < 0 || (chip == 1) != un_manual_on())  // an option row: a click on the one set already changes nothing
            g_cc_note = un_manual_set(!un_manual_on());
        break;
    case A_GLASSES:
        if (chip >= 0 && (chip == 1) == g_cfg.glasses)
            break;
        ini_set("glasses", g_cfg.glasses ? "0" : "1");
        g_cc_note = g_cfg.glasses ? "The sunglasses are off." : "The sunglasses are on.";
        break;
    case A_SLOT_NEW:
        cc_slot_new();
        break;
    case A_SLOT:
        cc_slot_load(r.arg);
        break;
    case A_RESET_ALL:
        cc_reset_all();
        break;
    case A_REPAIR_BODY:
        story_request(g_cc_who);
        if (g_story_manual == g_cc_who && body_preset::saved.body) { body_preset::select({}); cc_touch(); }
        break;
    case A_ORIGINAL:
        cc_original();
        break;
    case A_READ_ALL:
        if (hv_on())
            hv_stop("stopped on the panel");
        else
            hv_start();
        break;
    case A_MEASURE:
        g_cc_note.clear();
        cc_meas_start();
        break;
    default:
        break;
    }
}
#if CC_GRAB
// ---- "Drag on the body", game thread: where the dots are, and what a drag does. Each dot sits on a bone (or between
// two) and has up to two of the game's own body controls: one for dragging sideways, one for up and down.
struct CgRegion {
    const char* name;
    int who;  // 0 everyone, 1 Lucia, 2 the others
    const char* a;  // the dot sits at bone a, or t of the way from a to b
    const char* b;
    float t;
    uint32_t hm, hl;  // sideways: the "more" and the "less" input (0: none)
    const char* hname;
    uint32_t vm, vl;  // up/down
    const char* vname;
    uint32_t am, al;  // Shift + sideways
    const char* aname;
    uint32_t bm, bl;  // Shift + up/down
    const char* bname;
};
const CgRegion CG_REGIONS[] = {
    {"Neck", 0, "skel_neck1", nullptr, 0, 0x334633c1u, 0xefc4dbffu, "Neck fat", 0x97d111cfu, 0, "Neck muscle", 0, 0, nullptr, 0, 0, nullptr},
    {"Shoulder", 0, "skel_l_upperarm", nullptr, 0, 0x6d8264cau, 0xfb039566u, "Shoulders fat", 0xab82da7bu, 0, "Shoulders muscle", 0, 0, nullptr, 0, 0, nullptr},
    {"Shoulder", 0, "skel_r_upperarm", nullptr, 0, 0x6d8264cau, 0xfb039566u, "Shoulders fat", 0xab82da7bu, 0, "Shoulders muscle", 0, 0, nullptr, 0, 0, nullptr},
    {"Chest", 2, "skel_spine3", nullptr, 0, 0xfbc18785u, 0x47164eb7u, "Chest fat", 0xf8ca1901u, 0, "Chest muscle", 0, 0, nullptr, 0xa064c82bu, 0x9b89a2b0u, "Chest height"},
    {"Breasts", 1, "sec_l_full_breast", nullptr, 0, 0x377b0101u, 0x48f90678u, "Breast size", 0xf9bc636eu, 0x12b6dd5fu, "Breast height", 0xb3e7142fu, 0x36c800c8u, "Breasts apart", 0x8a7d0c78u, 0xb2efcb7fu,
     "Round and high-set"},
    {"Chest", 1, "sec_r_full_breast", nullptr, 0, 0xf9dc7b4cu, 0xc7717edfu, "Cleavage", 0xa064c82bu, 0x9b89a2b0u, "Chest height", 0xfbc18785u, 0x47164eb7u, "Chest fat", 0xf8ca1901u, 0, "Chest muscle"},
    {"Upper arm", 0, "skel_l_upperarm", "skel_l_forearm", 0.5f, 0xc8a41369u, 0x5a7029e5u, "Upper arms fat", 0x37657a6bu, 0, "Upper arms muscle", 0xa981e727u, 0, "Triceps muscle", 0xc0fd5915u, 0, "Biceps muscle"},
    {"Upper arm", 0, "skel_r_upperarm", "skel_r_forearm", 0.5f, 0xc8a41369u, 0x5a7029e5u, "Upper arms fat", 0x37657a6bu, 0, "Upper arms muscle", 0xa981e727u, 0, "Triceps muscle", 0xc0fd5915u, 0, "Biceps muscle"},
    {"Forearm", 0, "skel_l_forearm", "skel_l_hand", 0.45f, 0x7e5f130bu, 0x49c5ac98u, "Forearms fat", 0x33c4e1eau, 0, "Forearms muscle", 0, 0, nullptr, 0, 0, nullptr},
    {"Forearm", 0, "skel_r_forearm", "skel_r_hand", 0.45f, 0x7e5f130bu, 0x49c5ac98u, "Forearms fat", 0x33c4e1eau, 0, "Forearms muscle", 0, 0, nullptr, 0, 0, nullptr},
    {"Belly", 0, "skel_spine0", "skel_spine1", 0.5f, 0xefc858c0u, 0x74a5940eu, "Belly fat", 0x860a629au, 0, "Belly muscle", 0xa1aede2au, 0, "Belly roundness", 0, 0, nullptr},
    {"Love handles", 0, "skel_l_thigh", "skel_spine1", 0.55f, 0xb0c81e7fu, 0x9ffec641u, "Love handles fat", 0x3f088cd7u, 0, "Love handles muscle", 0, 0, nullptr, 0, 0, nullptr},
    {"Love handles", 0, "skel_r_thigh", "skel_spine1", 0.55f, 0xb0c81e7fu, 0x9ffec641u, "Love handles fat", 0x3f088cd7u, 0, "Love handles muscle", 0, 0, nullptr, 0, 0, nullptr},
    {"Hips", 0, "skel_l_thigh", nullptr, 0, 0x0978bf99u, 0x596b89f1u, "Hips fat", 0xfc1aaed3u, 0, "Hips muscle", 0x6c83d62bu, 0, "Hip width", 0xa64a2b22u, 0xee16a69cu, "Hip height"},
    {"Hips", 0, "skel_r_thigh", nullptr, 0, 0x0978bf99u, 0x596b89f1u, "Hips fat", 0xfc1aaed3u, 0, "Hips muscle", 0x6c83d62bu, 0, "Hip width", 0xa64a2b22u, 0xee16a69cu, "Hip height"},
    {"Butt", 0, "skel_pelvis", nullptr, 0, 0xb65f7951u, 0x1d70bfc2u, "Butt fat", 0x5a502ae2u, 0, "Butt size", 0, 0, nullptr, 0x2267feebu, 0, "Butt muscle"},
    {"Thigh", 0, "skel_l_thigh", "skel_l_calf", 0.5f, 0x525a6395u, 0x7636ca63u, "Thighs fat", 0x9e37dc2eu, 0, "Thighs muscle", 0, 0, nullptr, 0, 0, nullptr},
    {"Thigh", 0, "skel_r_thigh", "skel_r_calf", 0.5f, 0x525a6395u, 0x7636ca63u, "Thighs fat", 0x9e37dc2eu, 0, "Thighs muscle", 0, 0, nullptr, 0, 0, nullptr},
    {"Calf", 0, "skel_l_calf", "skel_l_foot", 0.4f, 0x4c92b04au, 0xb3925c52u, "Calves fat", 0x798aa11fu, 0, "Calves muscle", 0, 0, nullptr, 0, 0, nullptr},
    {"Calf", 0, "skel_r_calf", "skel_r_foot", 0.4f, 0x4c92b04au, 0xb3925c52u, "Calves fat", 0x798aa11fu, 0, "Calves muscle", 0, 0, nullptr, 0, 0, nullptr},
    {"Back", 0, "skel_spine2", nullptr, 0, 0x722b3991u, 0xe79422cfu, "Back fat", 0x083e8443u, 0, "Back muscle", 0, 0, nullptr, 0, 0, nullptr},
};
constexpr int CG_N = static_cast<int>(std::size(CG_REGIONS));
static_assert(CG_N <= CG_MAX);
int g_cg_map[CG_MAX] = {};  // dot on the screen -> row of CG_REGIONS, as last told to the panel
int g_cg_shown = 0;
void cg_event(const CcEv& e)
{
    if (e.a < 0 || e.a >= g_cg_shown)
        return;
    const CgRegion& r = CG_REGIONS[g_cg_map[e.a]];
    if (g_cc.cmp)
        return;
    cc_mark(-100 - e.a * 8 - (e.type == 10 ? 0 : e.type - 7));
    if (e.type == 8)
        cg_pair_add(r.hm, r.hl, e.f, false);
    else if (e.type == 9)
        cg_pair_add(r.vm, r.vl, e.f, false);
    else if (e.type == 11)
        cg_pair_add(r.am, r.al, e.f, false);
    else if (e.type == 12)
        cg_pair_add(r.bm, r.bl, e.f, false);
    else {
        cg_pair_add(r.hm, r.hl, 0, true);
        cg_pair_add(r.vm, r.vl, 0, true);
        cg_pair_add(r.am, r.al, 0, true);
        cg_pair_add(r.bm, r.bl, 0, true);
    }
}
void cg_tick()
{
    static bool was = false;
    static uint32_t ver = 0;
    static double say_at = 0;
    if (!(g_cg_on && g_cc.open && !g_pe.on && !(g_subj.on && g_subj.cross))) {  // no dots on the look's own body (they would move his sliders)
        g_cg_shown = 0;  // a dot event still on its way finds no dot
        if (was) {
            std::lock_guard<std::mutex> lk(g_ccui.mx);
            g_ccui.grab = CgPub{};
            g_ccui.grab.ver = ++ver;
        }
        was = false;
        return;
    }
    was = true;
    CgPub p;
    p.on = true;
    StSkel s;
    const uintptr_t pp = player_ptr();
    vise::NativeCall c1{}, c2{}, c3{};
    c2.push_i32(2);
    const bool ok = pp && site_ok(S_BONE_ID_TO_IDX) && site_ok(S_SKEL_WORLD_POS) && st_open(pp, s) && call(0x13D4BE90ACAD1FDAULL, c1) &&  // GET_FINAL_RENDERED_CAM_COORD
                    call(0x7A22D9359FD97A42ULL, c2) && call(0xE1AF7095FB508868ULL, c3);                                                 // ..._ROT (order 2), ..._FOV
    if (ok) {
        const vise::Vec3 cam = c1.return_vec3(), rot = c2.return_vec3();
        const float fov = c3.return_f32(), aspect = g_ccui.aspect.load();
        const float rk = g_cg_rad ? 1.f : 0.0174532925f, rx = rot.x * rk, rz = rot.z * rk;
        const float f[3] = {-std::sin(rz) * std::cos(rx), std::cos(rz) * std::cos(rx), std::sin(rx)};
        const float r[3] = {std::cos(rz), std::sin(rz), 0.f};
        const float u[3] = {r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
        float th = std::tan(std::clamp(fov * g_cg_fovk, 5.f, 150.f) * 0.5f * 0.0174532925f), tw = th * aspect;
        if (g_cg_hfov)
            tw = th, th = tw / aspect;
        auto bone = [&](const char* n, float* o) {
            if (!n)
                return false;
            const int b = un_bone_idx(s.obj, st_bone_id(n));
            StV4 w;
            if (b < 0 || !st_world_pos(s.obj, b, w) || !std::isfinite(w.x + w.y + w.z))
                return false;
            o[0] = w.x, o[1] = w.y, o[2] = w.z;
            return true;
        };
        auto screen = [&](const float* w, float& sx, float& sy) {
            const float d[3] = {w[0] - cam.x, w[1] - cam.y, w[2] - cam.z};
            const float z = d[0] * f[0] + d[1] * f[1] + d[2] * f[2];
            if (!(z > 0.05f))
                return false;
            sx = 0.5f + 0.5f * (d[0] * r[0] + d[1] * r[1] + d[2] * r[2]) / (z * tw);
            sy = 0.5f - 0.5f * (d[0] * u[0] + d[1] * u[1] + d[2] * u[2]) / (z * th);
            return std::isfinite(sx + sy) && sx > -0.2f && sx < 1.2f && sy > -0.2f && sy < 1.2f;
        };
        float pel[3] = {0, 0, 0}, px = 0.5f, py = 0.5f;
        const bool pel_bone = bone("skel_pelvis", pel);
        const bool have_pel = pel_bone && screen(pel, px, py);
        if (have_pel)
            p.cx = px;
        const bool lucia = !cc_other();
        for (int i = 0; i < CG_N && p.n < CG_MAX; ++i) {
            const CgRegion& g = CG_REGIONS[i];
            if ((g.who == 1 && !lucia) || (g.who == 2 && lucia))
                continue;
            const int has = (cg_has(g.hm) ? 1 : 0) | (cg_has(g.vm) ? 2 : 0) | (cg_has(g.am) ? 4 : 0) | (cg_has(g.bm) ? 8 : 0);
            if (!has)
                continue;
            const int k = p.n++;
            g_cg_map[k] = i;
            p.name[k] = g.name, p.hname[k] = g.hname, p.vname[k] = g.vname, p.aname[k] = g.aname, p.bname[k] = g.bname;
            p.as[k] = cg_pair(g.am, g.al), p.bs[k] = cg_pair(g.bm, g.bl);
            p.has[k] = static_cast<char>(has);
            p.hs[k] = cg_pair(g.hm, g.hl), p.vs[k] = cg_pair(g.vm, g.vl);
            float a[3], b[3];
            if (!bone(g.a, a))
                continue;
            if (g.b && bone(g.b, b))
                for (int q = 0; q < 3; ++q)
                    a[q] += (b[q] - a[q]) * g.t;
            p.ok[k] = screen(a, p.x[k], p.y[k]) ? 1 : 0;
        }
        if (g_now >= say_at) {
            say_at = g_now + 10.0;
            int vis = 0;
            for (int k = 0; k < p.n; ++k)
                vis += p.ok[k];
            logf("grab: %d dots, %d on the screen; camera %.2f %.2f %.2f, turned %.1f %.1f %.1f, angle %.1f (x%.2f%s), picture %.3f; hips at %.3f %.3f%s; hips in the world %.2f %.2f %.2f (%s), turn in %s", p.n, vis, cam.x, cam.y,
                 cam.z, rot.x, rot.y, rot.z, fov, g_cg_fovk, g_cg_hfov ? ", sideways" : "", aspect, px, py, have_pel ? "" : " (not found)", pel[0], pel[1], pel[2],
                 pel_bone ? "read" : "NOT read", g_cg_rad ? "radians" : "degrees");
        }
    } else if (g_now >= say_at) {
        say_at = g_now + 10.0;
        logf("grab: the body or the camera could not be read (player %d, bone look-up %d, bone positions %d)", pp ? 1 : 0, site_ok(S_BONE_ID_TO_IDX) ? 1 : 0, site_ok(S_SKEL_WORLD_POS) ? 1 : 0);
    }
    g_cg_shown = p.n;
    p.ver = ++ver;
    std::lock_guard<std::mutex> lk(g_ccui.mx);
    g_ccui.grab = p;
}
#endif
// ---- Everyone else out of the picture while the editor is open (owner 12-08: "while editing can we hide all other
// NPCs etc and only show the editing place"). People and vehicles within 250 m of the editor's copy are hidden like the
// played character - from the copy's own script, the one script they are shown again from when the editor closes - and
// only what the game draws: what the game itself hides (the other story character it parks) stays the game's.
struct CcGone {
    vise::NativeHandle h;
    uintptr_t p;  // the person (for the game's own list if their script stops running the mod); 0 for a vehicle
};
std::vector<CcGone> g_cc_gone;
// Hidden by the editor but not in the world when it closed ("left the world meanwhile"): a story character's own
// vehicle can come back later with our hide still on it (owner 12-11 06:20: Lucia on an invisible scooter after a
// switch). Shown again once they are back, checked only on events (core load, character switch, editor close).
std::vector<vise::NativeHandle> g_cc_lost;
double g_cc_lost_at = 2.0;  // when to look (core load: 2 s in); -1 = nothing asked
double g_cc_lost_until = 0;
bool g_cc_gone_on = true;
uintptr_t g_cc_gone_prog = 0;  // the script they were hidden from
uint32_t g_cc_gone_key = 0;    // its id in the game's lists
template <class F>
void pool_each(uint32_t rva, F&& f)
{
    uintptr_t pp = 0;
    RawPool raw{};
    if (!rd(g_base + rva, pp) || pp < 0x10000 || !rd(pp, raw) || raw.storage < 0x10000 || raw.slots < 0x10000 || raw.stride < 0x40 ||
        raw.stride > 0x4000 || !raw.capacity || raw.capacity > 16384 || !raw.mask)
        return;
    std::vector<uint32_t> st(raw.capacity);
    if (!readable(raw.slots, st.size() * 4) || !safe_read(raw.slots, st.data(), st.size() * 4))
        return;
    for (size_t i = 0; i < st.size(); ++i)
        if ((st[i] & raw.mask) == raw.mask)
            f(raw.storage + i * raw.stride);
}
void cc_gone_tick()
{
    const CcDoll& d = g_doll;
    static double next = 0, let_go = -1, said_at = -1e9;
    static size_t said_people = 0, said_cars = 0;
    // kept hidden for as long as the editor is open (also while the copy changes, so nobody flickers back for a
    // moment); newcomers are looked for while the copy stands
    const bool keep = g_cc_gone_on && g_cc.open;
    const bool scan = keep && d.st == CcDoll::On && d.h.valid();
    int slot = -1;
    const uintptr_t prog = current_program(slot);
    if (!keep) {
        if (g_cc_gone.empty()) {
            let_go = -1;
            return;
        }
        if (let_go < 0)
            let_go = g_now;
        const bool same = prog && prog == g_cc_gone_prog;
        if (!same && g_now - let_go < 3.0)
            return;  // shown from the script they were hidden from: a tick or two
        size_t n = 0, listed = 0, gone = 0;
        for (const auto& g : g_cc_gone) {
            if (!exists(g.h)) {
                ++gone;
                if (g_cc_lost.size() >= 8192)
                    g_cc_lost.erase(g_cc_lost.begin(), g_cc_lost.begin() + 1024);
                g_cc_lost.push_back(g.h);
                continue;
            }
            if (same || !g.p) {  // a vehicle may be shown from any script: the game keeps no list for it
                ent_call(0x37B27ED0E86B4B03ULL, g.h, 1);
                ++n;
                continue;
            }
            const auto pg = entity_guid(g.p);  // still the same person in that place of the pool
            if (pg.lo == g.h.lo && pg.hi == g.h.hi)
                if (const uintptr_t part = vis_part(g.p); part && vis_take(part, 3, g_cc_gone_key, VIS_REASON_SCRIPT))
                    ++listed;
        }
        logf("editor: %zu people and vehicles shown again (%zu taken back from the game's list, %zu left the world meanwhile)%s", n + listed, listed, gone,
             same ? "" : " - their script stopped running the mod");
        g_cc_gone.clear();
        let_go = -1;
        g_cc_lost_at = g_now + 1.0, g_cc_lost_until = g_now + 30.0;  // and whatever was left from before
        return;
    }
    let_go = -1;
    if (!scan || g_now < next || !in_owner_script(d.owner) || (!g_cc_gone.empty() && prog != g_cc_gone_prog))
        return;  // only ever from one script
    next = g_now + 0.5;  // newcomers too
    const vise::Vec3 at = coords_of(d.h);
    if (at.x == 0 && at.y == 0 && at.z == 0)
        return;
    if (g_cc_gone.empty())
        g_cc_gone_prog = prog, g_cc_gone_key = cur_script_key();
    const uintptr_t me = real_player_ptr();
    std::vector<std::pair<uintptr_t, bool>> cand;
    cand.reserve(256);
    // 12-11 (owner 15:05 UTC "still making nonsense pictures"): the editor's own copies are never hidden here. The
    // picture rack's copies (g_editor_peds, thumbs.inc) were hidden within 0.5 s of being shown, so nearly every card
    // picture since the rack came was the empty sky and trees 12 m up (only one taken in that half second had him).
    // (the twin copy of twin.inc is one of them: shown for a cover, it must stay in the picture)
    pool_each(RVA_PED_POOL, [&](uintptr_t p) {
        if (p != me && p != d.ptr && !g_editor_peds.count(p))
            cand.emplace_back(p, false);
    });
    pool_each(0x0ABBE8C8u, [&](uintptr_t p) {  // vehicles (type 2)
        uint8_t t = 0;
        if (rd(p + 0x30, t) && t == 2)
            cand.emplace_back(p, true);
    });
    size_t people = 0, cars = 0;
    for (const auto& [p, veh] : cand) {
        const auto g = entity_guid(p);
        if (!g.valid() || (g.lo == d.h.lo && g.hi == d.h.hi))
            continue;
        bool known = false;
        for (const auto& k : g_cc_gone)
            if (k.h.lo == g.lo && k.h.hi == g.hi) {
                known = true;
                break;
            }
        if (known || !exists(g))
            continue;
        const auto c = coords_of(g);
        const float dx = c.x - at.x, dy = c.y - at.y, dz = c.z - at.z;
        if (dx * dx + dy * dy + dz * dz > 250.f * 250.f || cc_q(0x805BFB3500369134ULL, g) != 1)  // far off, or not drawn anyway
            continue;
        ent_call(0x37B27ED0E86B4B03ULL, g, 0);
        g_cc_gone.push_back({g, veh ? 0 : p});
        ++(veh ? cars : people);
    }
    said_people += people, said_cars += cars;
    if ((said_people || said_cars) && g_now - said_at > 5.0) {  // newcomers are written down every 5 s at most
        logf("editor: %zu people and %zu vehicles out of the picture (%zu in all, from game script %p, script id %u)", said_people, said_cars,
             g_cc_gone.size(), reinterpret_cast<void*>(g_cc_gone_prog), g_cc_gone_key);
        said_at = g_now, said_people = said_cars = 0;
    }
}
// Event check (not a timer re-apply): what the editor hid and could not show back, and the played character's own
// vehicle. Asked on core load, on a character switch and when the editor closes; waits (up to 30 s) until the played
// character is in sight and the editor is closed, then looks once.
void cc_lost_tick()
{
    if (g_cc_lost_at < 0 || g_now < g_cc_lost_at)
        return;
    const auto me = real_player_ped();
    const bool ready = !g_cc.open && me.valid() && exists(me) && cc_seen(me) && !in_load();
    if (!ready) {
        if (g_cc_lost_until && g_now > g_cc_lost_until) {
            logf("hidden check: the played character was not in sight for 30 s - not looked");
            g_cc_lost_at = -1, g_cc_lost_until = 0;
        } else
            g_cc_lost_at = g_now + 0.5;
        return;
    }
    g_cc_lost_at = -1, g_cc_lost_until = 0;
    size_t back = 0, still = 0;
    for (size_t i = 0; i < g_cc_lost.size();) {
        const auto h = g_cc_lost[i];
        if (!exists(h)) {
            ++still, ++i;
            continue;
        }
        if (!cc_seen(h))
            ent_call(0x37B27ED0E86B4B03ULL, h, 1), ++back;  // SET_ENTITY_VISIBLE
        g_cc_lost.erase(g_cc_lost.begin() + i);
    }
    int car = -1;  // -1 on foot, 0 vehicle drawn, 1 vehicle shown by us now
    if (back || car == 1 || g_cc_lost.size() != still)
        logf("hidden check: %zu hidden by the editor and back in the world shown again, %zu still away; the played character's vehicle: %s", back, still,
             car < 0 ? "none" : car ? "was invisible - shown again" : "drawn");
    else
        logf("hidden check: nothing to show (%zu still away); the played character's vehicle: %s", still, car < 0 ? "none" : "drawn");
}
// Wet skin: the game's own wetness on the played character (as the VISE trainer does it), put on again every half
// second because the game dries it off; back to dry once when the slider goes to 0.
void cc_wet_tick()
{
    if (g_bs_on)
        return;  // bodyswap.inc: the played one is on another body
    static double next = 0;
    static int was = 0;
    if (g_now < next || in_load())
        return;
    next = g_now + 0.5;
    if (!g_cc_wet && !was)
        return;
    const vise::NativeHandle ped = player_ped();
    if (!ped.valid())
        return;
    vise::NativeCall nc{};
    nc.push_handle(ped);
    bool ok;
    if (g_cc_wet > 0) {
        nc.push_f32(static_cast<float>(g_cc_wet) / 100.f);
        ok = call(0x8F175D3406300A44ULL, nc);  // _SET_PED_WETNESS_AMOUNT (Ped, f32 0..1)
    } else
        ok = call(0x255BC181638DF889ULL, nc);  // CLEAR_PED_WETNESS (Ped)
    if (was != g_cc_wet)
        logf("wet skin: %d %%%s", g_cc_wet, ok ? "" : " - the game did not take it");
    was = g_cc_wet;
}
bool mf_editor_open() { return g_cc.open; }
int fs_mesh_who() { return g_cc_who == PERSCHAR_JASON ? 1 : (!g_cc_who || g_cc_who == PERSCHAR_LUCIA) ? 0 : -1; }
// Another story character is played (or the editor's chip went to the other one's copy): their own choices are read,
// never the other one's used. Also called by the look step the moment it sees who is played, before it dresses and
// shapes anyone: the editor's tick runs before that step, so for one pass the new body got the sliders, the size and the
// wardrobe set of the one before (12-10, log: Jason's 26 sliders written onto Lucia's fresh copy, then put back; at the
// close Lucia's on Jason for a second - "hip lift 0.090" on him, then off).
void cc_who_sync()
{
    if (g_cc.loaded && g_who_played && g_who_played != g_cc_who) {  // another story character: their own choices, never the other one's
        su_prev_back("another character");  // shop-ui: a try-on is given back to the set it was made on, before that set goes
        if (g_cc_dirty)
            cc_save();  // still to the file of the one played before
        // No reads or writes using the previous character's slider base
        // between this settings change and the next full shape pass.
        static const std::vector<std::pair<uint32_t, float>> empty_base;
        g_shape_base = &empty_base;
        g_shape_hold = 0;
        cc_cmp(false);
        g_cc_undo.clear();
        g_cc_redo.clear();
        g_cc_slots_at = -1e9;
        g_cc_who = g_who_played;
        cc_load();
        cc_ctl_load();
        g_cc_retry_all = true;
        g_cc_note = "Another character: this one has their own settings.";
        logf("creator: character %08x is played now - their own file %ls", g_cc_who, cc_char_file().filename().c_str());
    }
}
// ---- SMOOTH (a), owner 12-11 13:55: "stop the glitching hair and clothes ... when you leave the editor" --------------
// Until now the played one was shown in the pass the editor closed, and what the close puts on him (the changed set, a
// person's look, the copy's own list, the original outfit) landed on a body already in the picture: the clothes
// changed, the hair started from rest, its colour followed. Now, when the close asks for anything on him, the editor's
// hide is simply not taken back yet: he stays hidden until nothing is on its way to him, the wardrobe keeper has looked
// at him since and found nothing more to put on, and the game has had a moment to build what was put on. A hard cap
// (close_hold= in the .ini, 1.5 s) shows him whatever is still on its way. A close that puts nothing on him shows him
// at once, as before. Nothing is put on by the hold itself and nothing is asked twice: it only waits (it starts at the
// close and ends by itself - no timer keeps running).
bool orig_due_for(uint32_t who);  // orig.inc
constexpr double CH_SETTLE = 0.25;  // after the last put-on: the game builds the pieces (the log: hair named 0.25-0.35 s after the ask)
struct CloseHold {
    int st = 0;  // 0 off, 1 the editor closed and the copy has not left yet, 2 holding
    double t0 = 0, left_at = 0;
    double cap = 0;  // rel31 (f): the cap chosen when the copy left - kept, not recomputed (orig_due_for drops once it is on)
    uint32_t who = 0;
    vise::NativeHandle me{};
    uintptr_t report_actor = 0;
    uint32_t report_load = 0, report_gen = 0;
    std::vector<Item> copy;  // what the copy wore at the close (the list it settled in; empty: not known)
    const char* what = nullptr;
} g_ch;
bool ch_hold() { return g_ch.st != 0; }
void ch_begin()  // the close was asked for (cc_toggle), the editor is still open in this moment
{
    g_ch = CloseHold{};
    const CcDoll& d = g_doll;
    if (g_cfg.close_hold <= 0 || d.st != CcDoll::On || d.up != 0 || !g_subj.on || g_pe.on || g_bs_on)
        return;
    if (g_subj.who != g_subj.real_who || (g_subj.who != PERSCHAR_LUCIA && g_subj.who != PERSCHAR_JASON))
        return;  // the copy of the one not played: the close puts nothing on the played one
    g_ch.st = 1, g_ch.t0 = g_now, g_ch.who = g_subj.who, g_ch.me = real_player_ped();
    if (g_ch.who == PERSCHAR_JASON) {
        g_ch.report_actor = real_player_ptr();
        g_ch.report_load = g_load_over_gen;
        g_ch.report_gen = g_wd_gen;
    }
}
void ch_left(const CcDoll& d, bool relook, bool gone)  // the copy leaves (cc_doll_tick), the close's own kicks are set
{
    CloseHold& g = g_ch;
    if (g.st != 1)
        return;
    const auto me = real_player_ped();
    if (relook || gone || g_cc.open || !me.valid() || me.lo != g.me.lo || me.hi != g.me.hi) {
        g = CloseHold{};  // not a close of the played one's own copy after all
        return;
    }
    const bool exact = wd_exact_live(g.who);
    if (exact)
        g.copy = g_wd_exact.items;
    else if (!g_subj.cross && g_wd_copy.st != 1 && g_wd_copy_gen == g_wd_gen && exists(d.h))
        g.copy = capture(d.h);
    // The last stable preview sample can still be the previous donor. Use the
    // close hold's actual list for Jason's log, never as a wardrobe request.
    if (g.who == PERSCHAR_JASON && d.who == g.who && !exact && !g.copy.empty() &&
        !d.mir && !d.veiled && !full_pending(g.who) && !g_pe.on && !g_bs_on) {
        WdExact report;
        report.who = g.who;
        report.actor = g.report_actor;
        report.load = g.report_load;
        report.gen = g.report_gen;
        if (report.current(g_who_played)) {
            report.items = g.copy;
            orig_match_close(report);
        }
    }
    const char* what = g_ol_kick_real || g_ol_kick_force                  ? "the look picked in the editor goes on"
                       : g_ol_back_real || g_ol_backing_real                ? "his own look goes back on"
                       : g_own_back_real || coll_valid(g_pending)           ? "her look is on its way"
                       : orig_due_for(g.who)                                ? "the original outfit goes on"
                       : g_wd_keep_kick > 0 && g_wd_keep_kick >= g.t0       ? "the changed set goes on"
                       : exact && g_wd_exact.puts == 0 && !wd_same(capture(me), g.copy) ? "the copy's own pieces go on"
                                                                            : nullptr;
    if (!what) {
        g = CloseHold{};  // nothing goes on him: shown at once, as before
        return;
    }
    g.st = 2, g.left_at = g_now, g.what = what;
    g.cap = orig_due_for(g.who) ? std::min(4.0, g_cfg.close_hold + 2.0) : g_cfg.close_hold;
    logf("close: %s - %s stays hidden until it is on (at most %.1f s)", what, g.who == PERSCHAR_JASON ? "Jason" : "Lucia", g.cap);
}
void ch_tick()
{
    CloseHold& g = g_ch;
    if (g.st == 0)
        return;
    const double t = g_now - g.t0;
    if (g.st == 1) {  // the copy leaves in the pass after the close
        if (g_cc.open || t > 1.0)
            g = CloseHold{};
        return;
    }
    const auto me = real_player_ped();
    if (g_cc.open || !me.valid() || me.lo != g.me.lo || me.hi != g.me.hi || g_who_played != g.who) {
        logf("close: the hold ends after %.2f s - %s", t, g_cc.open ? "the editor opened again" : "another body is played now");
        g = CloseHold{};
        return;
    }
    int puts = 0;
    double last = -1e9;
    for (const ApplyNote& a : g_apply_notes)
        if (a.at >= g.t0 && a.h.lo == me.lo && a.h.hi == me.hi)
            ++puts, last = std::max(last, a.at);
    const char* busy = g_wd_keep.st == 1                                                    ? "the set was still on its way"
                       : g_ol_kick_real || g_ol_kick_force                                   ? "the look was still due"
                       : g_ol_back_real || g_ol_backing_real                                 ? "his own look was still going back on"
                       : g_own_back_real || coll_valid(g_pending)                            ? "her look was still on its way"
                       : g.who == PERSCHAR_JASON && g_ol.who == g.who && ol_busy()           ? "his look machine was still at work"
                       : g.who == PERSCHAR_LUCIA && g_cfg.enabled && g_stage != Stage::Ready ? "her look was still being made ready"
                       : orig_due_for(g.who)                                                 ? "the original outfit was still due"
                       : g_wd_keep_done_at < std::max(g.left_at, last)                       ? "the wardrobe had not looked at the body since"
                       : puts > 0 && g_now - last < CH_SETTLE                                ? "the game was still building the pieces"
                                                                                             : nullptr;
    // 12-11 (15:04 UTC, "Back to the original" close: shown after the 1.5 s cap, equal=0, 11 pieces differ): the
    // original outfit goes on only 1.0 s after the close (orig_tick_one) and the game takes ~0.6 s to build it (on at
    // 1.64 s). While it is due the hold may last up to 2 s longer (at most 4 s).
    // rel31 (16:28 UTC, g5f: 'at most 3.5 s' logged, then 'shown after the 1.5 s cap' at 1.61 s): the cap was recomputed
    // here, and orig_due_for() turns false the moment the outfit is on - so the cap fell to 1.5 s while the game was
    // still building the pieces. The cap chosen at the close stands (it can only grow).
    const double cap = std::max(g.cap, orig_due_for(g.who) ? std::min(4.0, g_cfg.close_hold + 2.0) : g_cfg.close_hold);
    if (busy && t < cap)
        return;
    // the one line: how long, how many put-ons, and whether he wears what the copy wore (piece and variant)
    const auto cur = capture(me);
    char eq[48] = "?";
    if (!g.copy.empty() && !cur.empty()) {
        int only_h = 0, only_v = 0;
        for (const auto& i : g.copy)
            if (std::none_of(cur.begin(), cur.end(), [&](const Item& x) { return x == i; }))
                contains(cur, i.h) ? ++only_v : ++only_h;
        for (const auto& i : cur)
            if (!contains(g.copy, i.h))
                ++only_h;
        if (only_h == 0 && only_v == 0)
            snprintf(eq, sizeof eq, "1");
        else
            snprintf(eq, sizeof eq, "0 (%d pieces differ, %d in the variant only)", only_h, only_v);
    }
    if (busy)
        logf("close: shown after the %.1f s cap (%s) - %d apply so far, equal=%s; asked for: %s", cap, busy, puts, eq, g.what);
    else
        logf("close: dressed hidden in %.2f s, %d apply, equal=%s (%s)", t, puts, eq, g.what);
    g = CloseHold{};
}
bool bs_native_switching();  // bodyswap.inc
void cc_tick()
{
    cc_who_sync();
    wd_sex_sync();  // the wardrobe set for the body the edited character shows now
    su_surprise_tick();  // shop-ui: a whole random character's clothes, once its look is on
    lc_tick();           // "Their clothes too": a picked person's clothes, once their look is on
    tk_lap("editor: who, surprise, their clothes");
    if (!g_cc.loaded && (g_who_played || g_now > 8.0)) {  // wait until it is known who is played
        g_cc.loaded = true;
        g_cc_who = g_who_played;
        cc_lock_boot();  // #15
        cc_load();
        cc_ctl_load();
        if (!g_cc_ctls.empty())
            logf("creator: %zu named body sliders in %zu groups", g_cc_ctls.size(), g_cc_groups.size());
    }
    cc_who_tick();
    cc_doll_tick();
    clothing_rgb::refresh();
    if (const auto sk = editor_pose::active.load()) {
        StSkel current;
        const auto p = cc_pose_target();
        if (!p || p != editor_pose::actor || !st_open(p,current) || current.obj != sk)
            editor_pose::stop();
    }
    tk_lap("editor: the stand-in");
    tw_tick();  // SMOOTH-c: the editor's twin copy (edit_twin=1; twin.inc)
    cc_gone_tick();
    cc_lost_tick();
    cc_orphan_tick();
    tk_lap("editor: gone, lost, orphans");
    tb_rack_tick();  // ui2 B2: the picture rack's copies (made, dressed, let go of; thumbs.inc)
    tk_lap("picture rack");
    pe_tick();
    cc_vis_test();
    tk_lap("people edit, tests");
    // wd_slots_tick checks the game's catalog ready flag and walks its
    // table in batches. Do not classify clothes against a partial table.
    if (g_cc.loaded && !g_load_screen && g_who_played && real_player_ptr()) {
        wd_slots_tick(400);
        if (g_wd_slots_done) wd_kits_tick(150);
        wd_places_build();
        wd_extra_build();  // people's own pieces, offered besides the catalog (wear_ui.inc)
    }
    tk_lap("wardrobe reads");
    npc_world_tick();
    tk_lap("people of the world");
    wd_keep_tick();  // the played one wears their wardrobe set, in every look
    const bool story_player = !g_bs_on && !g_subj.on;
    hl_switch_tick(story_player, story_player && bs_native_switching());
    if (!g_bs_on) hl_tick();
    wself_tick();
    wself_follow_tick();
    tk_lap("wardrobe keep");
    hl_others_tick();
    tk_lap("hair of others");
    if (g_cc.open)
        cc_cam_tick();
    tk_lap("editor camera");
    cc_meas_tick();
    fs_tick([](uintptr_t head) {
        const int from = cc_head_now();
        const int look = from == -1 ? cc_look_now() : from;
        // Stock heads can also share a stream with another instance.
        uint64_t model = g_full_model;
        if (look == -1 && !model)
            model = sk_model_of(player_ptr());
        else if (look >= 0) {
            const auto& models = cc_people_hashes();
            if (static_cast<size_t>(look) < models.size()) model = models[look];
        }
        if (!model)
            return true;
        const auto me = real_player_ped();
        for (const auto& entry : peds_of_model(model, me)) {
            const uintptr_t p = entry.first;
            if (p && p != player_ptr() && p != cc_doll_ptr() && p != real_player_ptr() && fm_ped_head(p) == head)
                return true;
        }
        return false;
    });
    tk_lap("face shape");
    fs_copies_tick();  // game4 12-11: the face shape on cutscene copies and on the main character not played
    tk_lap("face shape on copies");
    // Legacy cloth rows are retained for file round trips. Their writer edits
    // shared geometry, so it cannot be used as a per-character override.
    if (!g_cm_v.empty()) {
        static bool warned = false;
        if (!warned)
            logf("cloth shape: shared garment data left untouched; keeping legacy values in the character file");
        warned = true;
    }
    tk_lap("cloth shape");
    cc_wet_tick();
    jg_tick();
    tk_lap("wet, jiggle");
    cf_tick();
    tk_lap("fit");
    if (g_cc_dirty && g_now >= g_cc_save_at && !g_cc.cmp)
        cc_save();
    static CcKey kf5, kup, kdn, kl, kr, kent, kdel, kesc, kpu, kpd, khome, ktab;
    // (owner 12-11) the editor reads its own key in every build: nothing else reacts to F5
    const bool f5 = cc_key(g_cfg.editor_vk, kf5, false);  // F5, or the key set with editor_key= in the .ini
    DWORD pid = 0;
    if (HWND w = GetForegroundWindow())
        GetWindowThreadProcessId(w, &pid);
    const bool front = pid == GetCurrentProcessId() || g_now < g_ccfake.key_until || g_now < g_ccfake.pad_until;  // (a test key: as if in front)
    const CcPadHit ph = cc_pad_tick(front);
    bool pad_toggle = ph.toggle;
    if (pad_toggle && g_cc.open && g_cpad.tab_btn && (g_cpad.combo & g_cpad.tab_btn) && g_cpad.tab_from >= 0) {
        g_cc.page = g_cpad.tab_from;  // the combination's bumper turned the page on its way: back to where it was
        g_cc.sel = g_cpad.tab_sel;
    }
    if (pad_toggle && g_cc.open) cc_pad_closing(g_cpad.combo);
    if ((f5 && front) || pad_toggle)
        cc_toggle();
    std::vector<CcEv> evs;
    {
        std::lock_guard<std::mutex> lk(g_ccui.mx);
        evs.swap(g_ccui.ev);
    }
    if (g_cc.open) {  // rel31: any editor input pauses the card pictures (thumbs.inc tb_cam_over / tb_tick)
        cc_input_poll();
        if (!evs.empty() || g_cpad.was != 0 || ph.up || ph.dn || ph.lf || ph.rt || ph.turn != 0 || ph.zoom != 0 || g_now < g_ccfake.key_until || g_now < g_ccfake.pad_until)
            cc_any_input();
    }
#if CC_GRAB
    cg_tick();
#endif
    if (!g_cc.open || g_cc.page != P_SAVED || g_pe.on || g_slot_edit.who != g_cc_who)
        g_slot_edit = {};
    if (!g_cc.open) {
        g_focus_slot = 0;
        for (CcKey* k : {&kup, &kdn, &kl, &kr, &kent, &kdel, &kesc, &kpu, &kpd, &khome, &ktab})  // a key held while opening does nothing (nor repeats)
            k->was = true, k->next = 1e18;
        g_cpad.mute |= g_cpad.was;  // the same for the pad's buttons
        g_cpad.a_at = -1;
        return;
    }
    tk_lap("editor: keys, pad");
    CcView now;  // the rows as they are: what a row does is looked up here
    cc_build(now);
    tk_lap("editor: rows");
    auto row_ok = [&](int i) { return i >= 0 && i < static_cast<int>(now.rows.size()); };
    bool nameAction = false;
    for (const CcEv& e : evs) {
        if (!e.matches_row(now))
            continue;  // a rebuild can put Apply to all at the index of an unrelated button
        if (e.type == 5) {
            if (g_cc.open)
                cc_toggle();
            return;
        }
        if (g_ccm.st)
            continue;  // measuring: hands off
        if (e.type == 17) {
            cc_cmp(false);
            cc_build(now);
            continue;
        }
        if (g_cc.cmp)
            continue;  // "before" is held: nothing else
        if (nameAction) continue;
        if (g_slot_edit.n) {
            auto& edit = g_slot_edit;
            if (e.type == 13) {
                if (e.a == 8) {
                    if (edit.replace) edit.name.clear();
                    else ix::erase_last(edit.name);
                    edit.replace = false;
                } else if (e.a >= 32 && e.a < 127 && GetAsyncKeyState(VK_CONTROL)>=0) {
                    if (edit.replace) edit.name.clear();
                    edit.replace = false;
                    if (edit.name.size() < 60 && (e.a != ' ' || !edit.name.empty())) edit.name += char(e.a);
                }
            } else if (e.type == 4 && row_ok(e.a) && now.rows[e.a].naming) {
                if (e.f == 101.f) {
                    edit = {};
                    g_cc_note = "Name unchanged.";
                } else if (ix_rename(edit.n,edit.name)) edit = {};
                nameAction = true;
            }
            continue;
        }
        if (e.type == 1) {
            g_cc.page = cc_page_of(e.a);
            g_cc.sel = 0;
        } else if (e.type == 6)
            g_cc.sel = e.a;
        else if (e.type == 2) {
            g_cc.sel = e.a;
            if (row_ok(e.a))
                cc_set_row(now.rows[e.a], true, std::clamp(e.f, 0.f, 1.f), 0, false);
        } else if (e.type == 3) {
            if (row_ok(e.a))
                cc_set_row(now.rows[e.a], false, 0, 0, true);
        } else if (e.type == 13) {  // typed: the page's search box (the people lists, the wardrobe pages); keys typed on a page without one are not used
            if (cc_has_search(now)) {
                const std::string before = g_cc.search;
                if (e.a == 27)
                    g_cc.search.clear();
                else if (e.a == 8) {
                    if (!g_cc.search.empty())
                        g_cc.search.pop_back();
                } else if (g_cc.search.size() < 40 && !(e.a == ' ' && g_cc.search.empty()))
                    g_cc.search += static_cast<char>(e.a);
                if (g_cc.search != before) {  // (a key that changed nothing leaves the list where it is)
                    ++g_cc.top;
                    g_cc.sel = 0;
                    cc_build(now);
                    if (g_cc.search.empty()) {
                        su_prev_back("the search was emptied");  // (else the piece tried on counts as the worn row and stays on)
                        g_su_reselect = true;  // shop-ui: emptied: back on the worn row; the first piece would be tried on
                    } else {
                        for (size_t i = 0; i < now.rows.size(); ++i)
                            if ((now.rows[i].act == A_BP_PICK && now.rows[i].arg >= 0) || now.rows[i].act == A_PERSON || now.rows[i].act == A_NPC || (now.rows[i].act == A_PE_LOOK && now.rows[i].arg >= 0) || now.rows[i].act == A_WD_PIECE || now.rows[i].act == A_PP_OUTFIT ||
                                now.rows[i].act == A_WD_JUMP || now.rows[i].act == A_WHO_CARD || (g_cc.page == P_WHO && (now.rows[i].act == A_SLOT || now.rows[i].act == A_PE_SLOT))) {  // Enter puts the first one found on (or takes the first kind that has it)
                                g_cc.sel = static_cast<int>(i);
                                break;
                            }
                        // The first result can change in place. Restore the outfit
                        // during the new item's dwell, even within the same category.
                        if (g_sup.on && (!row_ok(g_cc.sel) || now.rows[g_cc.sel].act != A_WD_PIECE ||
                                         now.rows[g_cc.sel].arg != g_sup.piece))
                            su_prev_back("search moved off the preview");
                    }
                }
            }
        } else if (e.type == 23) {  // shop-ui: "Remove" clicked on a saved character
            if (row_ok(e.a) && ((now.rows[e.a].act == A_SLOT && !g_pe.on) || now.rows[e.a].act == A_OUTFIT) && su_slot_del_ok(now.rows[e.a])) {
                const bool on_it = g_cc.sel == e.a;
                if (now.rows[e.a].act == A_OUTFIT)
                    su_outfit_del(now.rows[e.a].arg);
                else
                    cc_slot_del(now.rows[e.a].arg);
                if (on_it)
                    su_sel_after_del(e.a);
                else if (g_cc.sel > e.a)
                    --g_cc.sel;  // (a row above went: the chosen one moved up with the rest)
                cc_build(now);
            }
        } else if (e.type == 14 || e.type == 15) {
            if (!g_pe.on)  // the played character's undo: never while a person is in the editor
                cc_undo(e.type == 15);
        } else if (e.type == 27) {  // ui1: RESET in the top bar, pressed twice - the person's own, or everything back to the base look
            // note 7h B (owner 12-11 05:25): Lucia's and Jason's RESET is their original defaults - the game's default
            // outfit, their own head, body controls, size and hair colour, nothing of the mod's (cc_original)
            const bool main = g_cc_who == PERSCHAR_LUCIA || g_cc_who == PERSCHAR_JASON;
            if (g_pe.on)
                pe_reset();
            else if (!g_npc_browse && main)
                cc_original();
            else if (!g_npc_browse)
                cc_reset_all();
            logf("ui1: top bar RESET (%s)", g_pe.on ? "the person" : main ? "back to the original defaults" : "everything to the base look");
        } else if (e.type == 31) {
            const auto& card = now.rows[e.a];
            if (card.dye_rgb >= 0 && card.on) {
                clothing_rgb::cardColour(card,true,0);
            } else {
                // A single Custom click fits this exact style first. Keep the
                // normal ordering, undo history and failed-fit recovery.
                g_cc.sel = e.a;
                if (!card.on || (su_tryon_on() && g_sup.piece == card.arg)) cc_press(card,-1);
                clothing_rgb::requestCard(card.dye_item,card.wk);
            }
        } else if (e.type == 32) {
            clothing_rgb::cardColour(now.rows[e.a],false,static_cast<int>(e.f));
        } else if (e.type == 29) {  // ui1 snap 2: the any-colour wheel (a: track, hue, strength, brightness; f 1: let go)
            const int track = (e.a >> 24) & 255;
            if (material_rgb::owns(track))
                material_rgb::wheel(track, e.a >> 14 & 1023, e.a >> 7 & 127, e.a & 127);
            else
                su_hc_wheel(e.a, e.f > 0.5f);
        } else if (e.type == 30) {  // B2: the wheel's Default (a: track) - the game's own colour
            if (material_rgb::owns(e.a))
                material_rgb::wheel(e.a, 0, 0, 0, true);
            else
                hc_wheel_default(e.a, cc_is_wd(g_cc.page) ? g_wd_sel[cc_wd_index(g_cc.page)] : -1);
        } else if (e.type == 28) {
            if (g_pe.on && e.a == g_pe.session) {
                su_prev_back("apply NPC edits");
                pe_apply_all(e.a);
            } else if (!g_pe.on && !e.a && !g_npc_browse)
                cc_slot_new();
        } else if (e.type == 25) {  // shop-ui (12-10): SURPRISE ME clicked - a whole random character
            if (!g_pe.on && !g_cc.cmp)
                su_surprise_all();
        } else if (e.type == 16) {
            if (!g_pe.on && !(g_subj.on && g_subj.cross))  // (the look's own body: its sliders rest, before and after look the same)
                cc_cmp(true);
        }
#if CC_GRAB
        else if (e.type == 7 && !g_pe.on && !(g_subj.on && g_subj.cross)) {
            g_cg_on = !g_cg_on;
            g_cc_note = g_cg_on ? "Body dots are on: grab a dot and drag. Hold Shift for a dot's other controls. Right-click resets a dot." : "";
            logf("grab: drag on the body %s", g_cg_on ? "on" : "off");
        } else if (e.type >= 8 && e.type <= 12 && !g_pe.on && !(g_subj.on && g_subj.cross))
            cg_event(e);
#endif
        else if (e.type == 18)
            cc_who_ask(e.a);
        else if (e.type == 19)
            cc_view_touched(), cc_cam_view(e.a);  // (VIEWCOVER-2: a view button)
        else if (e.type == 20)
            cc_cam_turn(-e.f * 180.f, 0);
        else if (e.type == 21)
            cc_cam_turn(0, e.f * 90.f);
        else if (e.type == 22)
            cc_cam_zoom(e.f);
        else if (e.type == 24)
            su_kind_pick(e.a);
        else if (e.type == 4) {
            g_cc.sel = e.a;
            if (row_ok(e.a) && (e.f!=103.f || now.rows[e.a].copyClothes) &&
                ((e.f!=101.f && e.f!=102.f) || now.rows[e.a].shareable))
                cc_press(now.rows[e.a], static_cast<int>(e.f));
        }
        cc_build(now);
    }
    bool up = cc_key(VK_UP, kup, true), dn = cc_key(VK_DOWN, kdn, true), lf = cc_key(VK_LEFT, kl, true), rt = cc_key(VK_RIGHT, kr, true),
         en = cc_key(VK_RETURN, kent, false), bk = cc_key(VK_ESCAPE, kesc, false), del = cc_key(VK_DELETE, kdel, false),
         pu = cc_key(VK_PRIOR, kpu, true), pd = cc_key(VK_NEXT, kpd, true), home = cc_key(VK_HOME, khome, false);
    // Tab / Shift+Tab (owner 12-11 15:05): the next / the last row, and past the page's last (first) row out to the next
    // (last) page. Not while Alt is down (Alt+Tab is Windows').
    const bool tab = cc_key(VK_TAB, ktab, true) && GetAsyncKeyState(VK_MENU) >= 0;
    static CcKey renameKey, copyKey, pasteKey;
    const bool f2 = cc_key(VK_F2,renameKey,false);
    const bool copy = cc_key('C',copyKey,false) && GetAsyncKeyState(VK_CONTROL)<0;
    const bool paste = cc_key('V',pasteKey,false) && GetAsyncKeyState(VK_CONTROL)<0;
    if (up || dn || lf || rt || en || bk || del || pu || pd || home || tab)
        g_cpad.kb = g_now;  // the help line follows what was used last
    const int page_was = g_cc.page, sel_was = g_cc.sel;
    // the pad: the same as the keys (A = Enter, B = Esc, LB/RB = PgUp/PgDn); never Delete (it removes a saved character)
    up = up || ph.up, dn = dn || ph.dn, lf = lf || ph.lf, rt = rt || ph.rt, en = en || ph.a, bk = bk || ph.b, pu = pu || ph.lb, pd = pd || ph.rb;
    if (g_hc_keys.dirty && g_now - g_hc_keys.at > 0.8 && g_hc_keys.t >= 0 && g_hc_keys.t < HC_N) {  // the wheel's keys let go: one colour in the
        // The selected strand, preset or character can change before key-up. Never repaint it.
        su_hc_recent_push(g_hc_keys.t, g_hc_keys.h, g_hc_keys.s, g_hc_keys.v);
        g_hc_keys.dirty = false;
    }
    if (front && !g_ccm.st && !g_cc.cmp && copy && row_ok(g_cc.sel) && now.rows[g_cc.sel].copyClothes) {
        cc_press(now.rows[g_cc.sel],103);
        cc_publish();
        return;
    }
    if (front && !g_ccm.st && !g_cc.cmp && g_cc.page == P_SAVED && !g_pe.on) {
        if (nameAction || g_slot_edit.n) {
            if (!nameAction && bk) {
                g_slot_edit = {};
                g_cc_note = "Name unchanged.";
            } else if (!nameAction && paste) {
                std::string name;
                if (OpenClipboard(nullptr)) {
                    HANDLE data=GetClipboardData(CF_UNICODETEXT);
                    const size_t capacity=data ? GlobalSize(data)/sizeof(wchar_t) : 0;
                    if (capacity && capacity<=2048) {
                        if (auto t=static_cast<const wchar_t*>(GlobalLock(data))) {
                            const size_t len=wcsnlen_s(t,capacity);
                            if (len && len<capacity && len<=80 && !wmemchr(t,L'\r',len) && !wmemchr(t,L'\n',len)) {
                                const std::string s=ix_u8(std::wstring(t,len));
                                if (s.size()<=80) name=ix::display_name(s);
                            }
                            GlobalUnlock(data);
                        }
                    }
                    CloseClipboard();
                }
                if (name.empty()) g_cc_note="Copy one short line of text to use as a name.";
                else {
                    g_slot_edit.name=name;
                    g_slot_edit.replace=false;
                    g_cc_note="Enter saves this name. Esc cancels.";
                }
            } else if (!nameAction && en && ix_rename(g_slot_edit.n,g_slot_edit.name)) g_slot_edit = {};
            cc_publish();
            return;
        }
        if (paste) { ix_paste(); cc_publish(); return; }
        if ((copy || f2) && row_ok(g_cc.sel) && now.rows[g_cc.sel].shareable) {
            if (f2) cc_start_name(now.rows[g_cc.sel].arg);
            else ix_share(now.rows[g_cc.sel].arg);
            cc_publish();
            return;
        }
    }
    if (front && !g_ccm.st && !g_cc.cmp) {
        const int n = static_cast<int>(now.rows.size());
        auto words = [&](int i) { return now.rows[i].kind == 2 || now.rows[i].kind == 3 || (now.rows[i].kind == 4 && now.rows[i].pic != 30); };  // (B2: the wheel can be chosen)
        // the pad's A held half a second on a slider: back to its start (the keyboard's Delete); a tap does nothing there
        if (ph.a) {
            g_cpad.a_at = g_cc.sel < n && now.rows[g_cc.sel].kind == 1 ? g_now : -1;
            g_cpad.a_sel = g_cc.sel;
            g_cpad.a_page = g_cc.page;
        }
        if (!ph.a_down)
            g_cpad.a_at = -1;
        else if (g_cpad.a_at >= 0 && g_now - g_cpad.a_at >= 0.5) {
            if (g_cc.sel == g_cpad.a_sel && g_cc.page == g_cpad.a_page && g_cc.sel < n && now.rows[g_cc.sel].kind == 1)
                cc_set_row(now.rows[g_cc.sel], false, 0, 0, true);
            g_cpad.a_at = -1;
            g_cpad.mute |= cpad::A;
        }
        if (ph.r3)  // R3: the views in turn
        {  // shop-ui: face, upper body, legs, feet, whole body, as the buttons stand
            static const int order[5] = {0, 1, 3, 4, 2};
            int at = 0;
            while (at < 5 && order[at] != g_ccam.view)
                ++at;
            cc_view_touched();  // VIEWCOVER-2
            cc_cam_view(order[at < 5 ? (at + 1) % 5 : 0]);
        }
        if (ph.turn != 0)  // the right stick: sideways turns the view, up and down comes closer and goes back
            cc_cam_turn(-ph.turn * 140.f, 0);
        if (ph.zoom != 0)
            cc_cam_zoom(ph.zoom * 5.f);
        // B2 (owner 12-11 06:48): the colour wheel takes the arrows while it is chosen. 12-11 15:05 (owner: "UI gets stuck in
        // color wheel now that it's the only option I can't keep tabbing over"): it is one stop in the rows' order - it was
        // pinned as the chosen row on the hair / beard colour pages and took Up/Down, so nothing led away from it but
        // PgUp/PgDn. Now Up/Down and Tab / Shift+Tab go on to the next / the last row as everywhere; while it is chosen
        // Left/Right turn the colour, Shift + Up/Down the brightness, Shift + Left/Right the strength, Home the game's own
        // colour, Enter (eyebrows) on to the shapes. The pad: D-pad Left/Right the colour, A held + D-pad Up/Down the
        // brightness, A held + Left/Right the strength, A held 0.6 s without a move the game's own colour. The page's kinds:
        // Left/Right on any other row (Return to Defaults), as on every page.
        {
            int wrow = -1;
            for (int i = 0; i < n; ++i)
                if (now.rows[i].kind == 4 && now.rows[i].pic == 30) {
                    wrow = i;
                    break;
                }
            const int wk = cc_is_wd(g_cc.page) ? g_wd_sel[cc_wd_index(g_cc.page)] : -1;
            const bool wonly = wrow >= 0 && hc_wheel_only(wk);
            static double pad_a_at = -1;
            static bool pad_moved = false;
            bool& key_dirty = g_hc_keys.dirty;
            double& key_at = g_hc_keys.at;
            int& key_t = g_hc_keys.t;
            if (wrow >= 0 && g_cc.sel == wrow && !(pu || pd)) {
                const int t = now.rows[wrow].arg;
                const bool sh = GetAsyncKeyState(VK_SHIFT) < 0 || ph.a_down;
                if (ph.a)
                    pad_a_at = g_now, pad_moved = false;
                if (!ph.a_down)
                    pad_a_at = -1;
                if ((lf || rt || (sh && (up || dn))) && t >= 0 && (t < HC_N || material_rgb::owns(t)) && (!g_pe.on || t == material_rgb::garmentTrack)) {
                    int h = 0, sv = 0, vv = 0;
                    if (sscanf(now.rows[wrow].var.c_str(), "%d,%d,%d", &h, &sv, &vv) != 3)
                        return;
                    if ((lf || rt) && !sh)
                        h = ((h + (rt ? 5 : -5)) % 360 + 360) % 360;
                    else if (lf || rt)
                        sv = std::clamp(sv + (rt ? 4 : -4), 0, 100);
                    else
                        vv = std::clamp(vv + (up ? 4 : -4), 0, 100);
                    if (material_rgb::owns(t)) {
                        material_rgb::wheel(t, h, sv, vv);
                    } else {
                        su_hc_wheel(t << 24 | h << 14 | sv << 7 | vv, false);
                        g_hc_keys.h = h, g_hc_keys.s = sv, g_hc_keys.v = vv;
                        key_dirty = g_cc_hair.t[t].on, key_at = g_now, key_t = t;
                    }
                    pad_moved = true;
                }
                if (home || (pad_a_at >= 0 && !pad_moved && g_now - pad_a_at >= 0.6)) {
                    if (material_rgb::owns(t)) material_rgb::wheel(t, 0, 0, 0, true);
                    else hc_wheel_default(t, wk);
                    pad_a_at = -1;
                    g_cpad.mute |= cpad::A;
                }
                if (en && !wonly && !ph.a) {  // the eyebrows: Enter on to the shapes (the pad's A is the wheel's Shift; D-pad Down goes on)
                    for (int i = wrow + 1; i < n; ++i)
                        if (!words(i)) {
                            g_cc.sel = i;
                            break;
                        }
                }
                lf = rt = en = home = del = false;  // (used here)
                if (sh)
                    up = dn = false;  // (Shift / A held: the brightness; alone they choose the row)
            }
        }
        if (tab && n && !(pu || pd)) {  // Tab / Shift+Tab: the next / the last row; past the end of the page: the next / last page
            const bool back = GetAsyncKeyState(VK_SHIFT) < 0;
            int i = g_cc.sel;
            bool in = false;
            while (true) {
                i += back ? -1 : 1;
                if (i < 0 || i >= n)
                    break;
                if (!words(i)) {
                    in = true;
                    break;
                }
            }
            if (in)
                g_cc.sel = i;
            else {
                const int np = static_cast<int>(cc_pages().size());
                g_cc.page = cc_page_of((cc_tab_of(g_cc.page) + (back ? np - 1 : 1)) % np);
                g_cc.sel = 0;  // (the page's first row that is not words: cc_build)
                if (back) {    // Shift+Tab: on the last page's last row
                    CcView pv;
                    cc_build(pv);
                    for (int k = static_cast<int>(pv.rows.size()) - 1; k >= 0; --k)
                        if (!(pv.rows[k].kind == 2 || pv.rows[k].kind == 3 || (pv.rows[k].kind == 4 && pv.rows[k].pic != 30))) {
                            g_cc.sel = k;
                            break;
                        }
                }
            }
        }
        if ((up || dn) && n)
            for (int k = 0; k < n; ++k) {
                g_cc.sel = (g_cc.sel + (dn ? 1 : n - 1)) % n;
                if (!words(g_cc.sel))
                    break;
            }
        if (pu || pd) {
            if (ph.lb || ph.rb) {  // a bumper: remembered while it is down (the open combination puts the page back)
                g_cpad.tab_btn = ph.rb ? cpad::RB : cpad::LB;
                g_cpad.tab_from = page_was;
                g_cpad.tab_sel = sel_was;
            }
            const int np = static_cast<int>(cc_pages().size());
            g_cc.page = cc_page_of((cc_tab_of(g_cc.page) + (pd ? 1 : np - 1)) % np);
            g_cc.sel = 0;
        } else if (g_cc.sel < n && now.rows[g_cc.sel].kind == 1) {
            if (lf || rt)
                cc_set_row(now.rows[g_cc.sel], false, 0, rt ? 1 : -1, false);
            if (del)
                cc_set_row(now.rows[g_cc.sel], false, 0, 0, true);
        } else if (g_cc.sel < n && (now.rows[g_cc.sel].kind == 5 || now.rows[g_cc.sel].kind == 7) && (lf || rt || en)) {
            const int nc = static_cast<int>(su_chips_of(now.rows[g_cc.sel]).size());
            const int cur = static_cast<int>(now.rows[g_cc.sel].value.find('1'));
            // two choices (Off | On): a held key would flip it back and forth, so only a new press counts
            const bool fresh = en || ((lf || rt) && (((lf && kl.fresh) || (rt && kr.fresh)) || ph.lr_fresh));
            if (nc > 2 || fresh)
                cc_press(now.rows[g_cc.sel], (std::max(cur, 0) + (lf ? nc - 1 : 1)) % nc);
        } else if ((lf || rt) && !now.kinds.empty()) {  // shop-ui: sideways on a list goes through the page's kinds
            const int nk = static_cast<int>(now.kinds.size());
            su_kind_pick((std::max(now.kind, 0) + (lf ? nk - 1 : 1)) % nk);
        } else if (g_cc.sel < n && en)
            cc_press(now.rows[g_cc.sel], -1);
        else if (g_cc.sel < n && del && su_row_deletable(now.rows[g_cc.sel]) && su_slot_del_ok(now.rows[g_cc.sel])) {
            const int at = g_cc.sel;
            if (now.rows[at].act == A_OUTFIT)
                su_outfit_del(now.rows[at].arg);
            else
                cc_slot_del(now.rows[at].arg);
            su_sel_after_del(at);
        } else if (del || home) {  // ui2: a wardrobe page - Del: the category's None card, Home: its Default card
            for (int i = 0; i < n; ++i)
                if (now.rows[i].act == (del ? A_WD_NONE : A_WD_DEFAULT)) {
                    g_cc.sel = i;
                    cc_press(now.rows[i], -1);
                    break;
                }
        }
        if (bk && tb_esc())  // ui2 B2: Esc while the pictures are taken pauses them (a second Esc within 2 s closes)
            bk = false;
        if (bk) {
            if (!g_cc.search.empty() && cc_has_search(now)) {  // Esc empties the search box first
                g_cc.search.clear();
                ++g_cc.top;
                g_cc.sel = 0;
                su_prev_back("the search was emptied");  // (12-10 test: the piece tried on counted as worn and stayed on)
                g_su_reselect = true;  // shop-ui: back on the worn row (the row at the old place would be tried on)
            } else {
                if (ph.b) cc_pad_closing(cpad::B);
                cc_toggle();
                return;
            }
        }
    }
    cc_publish();
}
void cc_shutdown()
{
    body_preset::leave();
    editor_pose::stop();
    cc_guard(false);  // a reload with the editor open: he can be hurt again as he could before
    cc_lock(false, "the mod unloads");  // #15
    holds_drop();
    if (g_ccm.st)
        cc_meas_end("the mod is being reloaded");
    cc_cmp(false);
    su_prev_back("the mod is being reloaded");
    if (g_cc_dirty)
        cc_save();
    fs_shutdown();
    cf_shutdown();
    jg_shutdown();
    g_cvl.key.store(0.f);
    cv_hook_release();
    tc_stop();  // ui2: the picture taker's thread ends before the code it runs goes
    cc_ui_stop();
    cc_pad_stop();
}
