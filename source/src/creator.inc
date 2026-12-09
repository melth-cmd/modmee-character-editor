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
// ------------------------------------------------------------------------------------------------
struct CcCtl {
    uint32_t id = 0;
    float effect = 0;
    bool rev = false;  // raising the game's value makes the part smaller: the slider runs the other way (a minus sign in the file)
    std::string group, label;
};
std::vector<CcCtl> g_cc_ctls;
std::vector<std::string> g_cc_groups;
bool g_cc_dirty = false;
double g_cc_save_at = 0;

constexpr uint32_t PERSCHAR_JASON = 0x072B3FF4u;  // joaat32("player_jason")
uint32_t g_cc_who = 0;  // whose choices are loaded: every story character has their own file
std::filesystem::path cc_char_file()
{
    if (!g_cc_who || g_cc_who == PERSCHAR_LUCIA)
        return g_dir / L"modmee_character.txt";
    wchar_t n[48];
    swprintf(n, 48, L"modmee_character_%08x.txt", g_cc_who);
    return g_dir / n;
}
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
        fprintf(f, "size %.4f\n", g_cc_size);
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
        fclose(f);
        MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
}
void cc_save()
{
    cc_save_to(cc_char_file(), false);
    g_cc_dirty = false;
}
void cc_load_from(const std::filesystem::path& file, std::string* look)
{
    g_cc_over.clear();
    g_cc_size = 0;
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
    if (FILE* f = _wfopen(file.c_str(), L"rb")) {
        char line[160];
        while (fgets(line, sizeof line, f)) {
            unsigned id = 0;
            float v = 0;
            char key[40] = {};
            if (!strncmp(line, "look ", 5)) {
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
            } else if (sscanf(line, "head %x", &id) == 1)
                g_cc_head = std::binary_search(std::begin(zt::HEADS), std::end(zt::HEADS), id) ? id : 0;  // adult heads only
            else if (sscanf(line, "size %f", &v) == 1)
                g_cc_size = v > 0 ? std::clamp(v, CC_MIN_SIZE, CC_MAX_SIZE) : 0;
            else if (sscanf(line, "c %x %f", &id, &v) == 2 && std::isfinite(v) && g_cc_over.size() < 2000)
                g_cc_over[id] = std::clamp(v, CC_MIN_CTL, CC_MAX_CTL);
        }
        fclose(f);
        logf("creator: %zu body sliders and size %.3f read from %ls", g_cc_over.size(), g_cc_size, file.filename().c_str());
    } else
        logf("creator: no %ls yet - this character starts with the game's own look", file.filename().c_str());
}
void cc_load() { cc_load_from(cc_char_file(), nullptr); }
std::string cc_lower(std::string s)
{
    for (auto& ch : s)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}
// gcheadscale (both inputs): never offered here. Head size has its own capped sliders on "Face shape" (FS_HEAD_MAX).
constexpr uint32_t CC_HEAD_SCALE[2] = {0x9c978205u, 0x5ebebbe7u};
// sliders that only move teeth or the tongue, or move next to nothing, are not shown (they stay in the file)
bool cc_hidden(const CcCtl& c)
{
    if (c.id == CC_HEAD_SCALE[0] || c.id == CC_HEAD_SCALE[1])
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
        if (l == "gm" || l == "l01" || l == "xh" || l == "sec" || l == "cb" || l == "cf" || l == "c" || l == "rig" || l == "face")
            put.clear();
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
    if (out.empty())
        return label;
    out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}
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
        } else
            c.group = CC_UNNAMED;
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
    int act = 0, arg = 0;  // game thread only: what the row does
};
struct CcView {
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
    uint32_t top = 0;  // counts up when the list should jump back to its top
    std::string keys;  // the line of key help for this page
};
struct CcEv {
    int type = 0, a = 0;  // 1 tab, 2 slider to f, 3 reset row, 4 button (f: which choice of a row of choices), 5 close, 6 choose row, 7 drag-on-body on/off, 8/9 body dot dragged sideways / up by f, 10 body dot reset,
                          // 13 a typed character, 14 undo, 15 redo, 16/17 compare held / let go
    float f = 0;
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
bool g_cg_on = CC_GRAB != 0;  // game thread; on from the start (the header button switches it off)
struct CcUi {
    HANDLE th = nullptr;
    std::atomic<bool> quit{false};
    std::mutex mx;
    CcView view;
    std::vector<CcEv> ev;
    CgPub grab;
    std::atomic<float> aspect{16.f / 9.f};
} g_ccui;
void cc_ev(int type, int a = 0, float f = 0)
{
    std::lock_guard<std::mutex> lk(g_ccui.mx);
    if (!g_ccui.ev.empty() && g_ccui.ev.back().type == type && g_ccui.ev.back().a == a && type == 2) {
        g_ccui.ev.back().f = f;
        return;
    }
    if (!g_ccui.ev.empty() && g_ccui.ev.back().type == type && g_ccui.ev.back().a == a && (type == 8 || type == 9 || type == 11 || type == 12)) {
        g_ccui.ev.back().f += f;
        return;
    }
    if (g_ccui.ev.size() < 256)
        g_ccui.ev.push_back({type, a, f});
}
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
std::wstring cc_w(const std::string& s)
{
    std::wstring w(s.size() + 1, L'\0');
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), static_cast<int>(w.size()));
    w.resize(n > 0 ? n - 1 : 0);
    return w;
}
// everything below here is used by the panel thread only
struct CcWin {
    int W = 0, H = 0, scroll = 0, drag = -1, hover_row = -1, hover_tab = -1, last_sel = -1, last_tab = -1, hover_btn = -1;
    uint32_t last_top = 0;
    float s = 1;
    bool dirty = false, hover_close = false, cmp_held = false;
    CcView v;
} g_ccw;
int cc_px(float v) { return static_cast<int>(std::lround(v * g_ccw.s)); }
struct CcLay {
    int head, foot, tabw, tabh, cx, cw, top, bot;
};
CcLay cc_lay()
{
    CcLay L{};
    L.head = cc_px(66);
    L.foot = cc_px(62);
    L.tabw = cc_px(210);
    L.tabh = cc_px(42);
    L.cx = L.tabw + cc_px(20);
    L.cw = g_ccw.W - L.cx - cc_px(22);
    L.top = L.head + cc_px(12);
    L.bot = g_ccw.H - L.foot;
    return L;
}
int cc_row_h(const CcRow& r)
{
    static const int HGT[7] = {50, 58, 40, 52, 28, 46, 38};
    return cc_px(HGT[r.kind >= 0 && r.kind < 7 ? r.kind : 0]);
}
// the header's buttons, from the right: 0 body dots, 1 hold to compare, 2 redo, 3 undo
bool cc_hbtn(int i, int W, int& x, int& ww)
{
    static const int X[4] = {212, 334, 408, 482}, WW[4] = {144, 114, 66, 66};
    if (i < 0 || i > 3)
        return false;
    x = W - cc_px(X[i]);
    ww = cc_px(WW[i]);
    return true;
}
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
int cc_row_y(int i)
{
    int y = 0;
    for (int k = 0; k < i && k < static_cast<int>(g_ccw.v.rows.size()); ++k)
        y += cc_row_h(g_ccw.v.rows[k]);
    return y;
}
void cc_track(const CcLay& L, int& x0, int& x1)
{
    x0 = L.cx + cc_px(12);
    x1 = L.cx + L.cw - cc_px(12);
}
void cc_paint(HWND wnd)
{
    CcWin& w = g_ccw;
    const CcView& v = w.v;
    const int W = w.W, H = w.H;
    HDC dc = GetDC(wnd);
    if (!dc)
        return;
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, W, H);
    HGDIOBJ ob = SelectObject(mem, bmp);
    auto fill = [&](int x, int y, int ww, int hh, COLORREF c) {
        RECT r{x, y, x + ww, y + hh};
        HBRUSH b = CreateSolidBrush(c);
        FillRect(mem, &r, b);
        DeleteObject(b);
    };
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
    const COLORREF BG = RGB(14, 15, 20), SIDE = RGB(20, 21, 29), CARD = RGB(29, 30, 42), SEL = RGB(52, 40, 102), ACC = RGB(150, 122, 255),
                   AMB = RGB(255, 190, 84), TXT = RGB(234, 234, 242), DIM = RGB(140, 141, 160), TRK = RGB(58, 60, 78);
    HFONT f1 = CreateFontW(-cc_px(23), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HFONT f2 = CreateFontW(-cc_px(16), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HFONT f3 = CreateFontW(-cc_px(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HFONT f4 = CreateFontW(-cc_px(16), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HFONT f5 = CreateFontW(-cc_px(13), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    SetBkMode(mem, TRANSPARENT);
    auto text = [&](HFONT f, const std::string& str, int x, int y, int ww, int hh, COLORREF c, UINT fmt) {
        RECT r{x, y, x + ww, y + hh};
        HGDIOBJ o = SelectObject(mem, f);
        SetTextColor(mem, c);
        const std::wstring ws = cc_w(str);
        DrawTextW(mem, ws.c_str(), static_cast<int>(ws.size()), &r, fmt | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(mem, o);
    };
    const CcLay L = cc_lay();
    fill(0, 0, W, H, BG);
    // header
    fill(0, 0, W, L.head, RGB(26, 20, 46));
    fill(0, L.head - cc_px(2), W, cc_px(2), ACC);
    text(f1, "Modmee", cc_px(22), cc_px(8), cc_px(160), cc_px(30), TXT, DT_LEFT);
    text(f2, "Character creator", cc_px(130), cc_px(11), cc_px(300), cc_px(28), ACC, DT_LEFT);
    text(f3, v.base, cc_px(22), cc_px(38), W - cc_px(510), cc_px(20), DIM, DT_LEFT);
    for (int i = 0; i < 4; ++i) {
        int bx = 0, bw = 0;
        cc_hbtn(i, W, bx, bw);
        if (i == 0 && v.grab < 0)
            continue;
        const bool lit = i == 0 ? v.grab > 0 : i == 1 ? v.cmp : false, can = i == 2 ? v.can_redo : i == 3 ? v.can_undo : true;
        const char* t = i == 0 ? (v.grab > 0 ? "Body dots: ON" : "Body dots: off") : i == 1 ? "Hold: before" : i == 2 ? "Redo" : "Undo";
        shape(bx, cc_px(14), bw, cc_px(36), cc_px(12), lit ? ACC : (w.hover_btn == i && can) ? RGB(52, 54, 74) : CARD, false);
        text(f4, t, bx, cc_px(14), bw, cc_px(36), lit ? RGB(16, 14, 30) : can ? TXT : RGB(92, 93, 110), DT_CENTER);
    }
    if (w.hover_close)
        shape(W - cc_px(52), cc_px(14), cc_px(36), cc_px(36), cc_px(10), RGB(120, 40, 60), false);
    text(f1, "\xC3\x97", W - cc_px(52), cc_px(12), cc_px(36), cc_px(36), TXT, DT_CENTER);
    // tabs
    fill(0, L.head, L.tabw, H - L.head - L.foot, SIDE);
    for (int i = 0; i < static_cast<int>(v.tabs.size()); ++i) {
        const int y = L.top + i * L.tabh;
        if (y + L.tabh > L.bot)
            break;
        const bool on = i == v.tab;
        if (on || i == w.hover_tab)
            shape(cc_px(8), y + cc_px(2), L.tabw - cc_px(16), L.tabh - cc_px(4), cc_px(10), on ? SEL : RGB(32, 33, 46), false);
        if (on)
            shape(cc_px(8), y + cc_px(9), cc_px(4), L.tabh - cc_px(18), cc_px(4), ACC, false);
        const bool sub = !v.tabs[i].empty() && v.tabs[i][0] == ' ';  // a part of the body: under "Body"
        text(on ? f4 : sub ? f3 : f2, sub ? v.tabs[i].substr(1) : v.tabs[i], cc_px(sub ? 50 : 24), y, L.tabw - cc_px(sub ? 78 : 52), L.tabh, on ? TXT : sub ? RGB(170, 171, 188) : RGB(206, 206, 220), DT_LEFT);
        if (i < static_cast<int>(v.tab_changed.size()) && v.tab_changed[i])
            shape(L.tabw - cc_px(28), y + L.tabh / 2 - cc_px(4), cc_px(8), cc_px(8), 0, AMB, true);
    }
    // rows
    const int n = static_cast<int>(v.rows.size());
    const int total = cc_row_y(n), room = L.bot - L.top;
    const bool to_top = v.tab != w.last_tab || v.top != w.last_top;
    if (to_top)
        w.scroll = 0;
    w.last_top = v.top;
    if (!to_top && v.sel != w.last_sel && v.sel >= 0 && v.sel < n && w.drag < 0) {
        const int y0 = cc_row_y(v.sel), h0 = cc_row_h(v.rows[v.sel]);
        if (y0 < w.scroll)
            w.scroll = y0;
        if (y0 + h0 > w.scroll + room)
            w.scroll = y0 + h0 - room;
    }
    w.last_sel = v.sel;
    w.last_tab = v.tab;
    w.scroll = std::clamp(w.scroll, 0, std::max(0, total - room));
    IntersectClipRect(mem, L.tabw, L.top, W, L.bot);
    int x0 = 0, x1 = 0;
    cc_track(L, x0, x1);
    for (int i = 0; i < n; ++i) {
        const CcRow& r = v.rows[i];
        const int y = L.top + cc_row_y(i) - w.scroll, rh = cc_row_h(r);
        if (y + rh < L.top || y > L.bot)
            continue;
        const bool sel = i == v.sel, hov = i == w.hover_row || i == w.drag;
        if (r.kind == 1) {
            if (sel || hov)
                shape(L.cx, y + cc_px(2), L.cw, rh - cc_px(4), cc_px(12), sel ? CARD : RGB(22, 23, 32), false);
            text(sel ? f4 : f2, r.text, x0, y + cc_px(6), L.cw - cc_px(150), cc_px(24), r.changed ? AMB : TXT, DT_LEFT);
            text(f2, r.value, x1 - cc_px(r.changed ? 118 : 64), y + cc_px(6), cc_px(64), cc_px(24), r.changed ? AMB : DIM, DT_RIGHT);
            if (r.changed)
                text(f3, "reset", x1 - cc_px(46), y + cc_px(6), cc_px(46), cc_px(24), ACC, DT_RIGHT);
            const int ty = y + cc_px(40), tw = x1 - x0, kx = x0 + static_cast<int>(tw * std::clamp(r.frac, 0.f, 1.f));
            shape(x0, ty - cc_px(3), tw, cc_px(6), cc_px(6), TRK, false);
            // the lit part runs from where the slider starts (its mark) to the knob: left of the mark is less, right is more
            const int bx0 = r.base >= 0 && r.base <= 1 ? x0 + static_cast<int>(tw * r.base) : x0;
            if (std::abs(kx - bx0) > cc_px(3))
                shape(std::min(kx, bx0), ty - cc_px(3), std::abs(kx - bx0), cc_px(6), cc_px(6), r.changed ? AMB : ACC, false);
            if (r.base >= 0 && r.base <= 1)
                fill(x0 + static_cast<int>(tw * r.base) - cc_px(1), ty - cc_px(7), cc_px(2), cc_px(14), RGB(200, 200, 215));
            const int kr = cc_px(hov ? 10 : 8);
            shape(kx - kr, ty - kr, kr * 2, kr * 2, 0, RGB(250, 250, 255), true);
        } else if (r.kind == 2) {  // heading
            text(f4, r.text, x0, y + cc_px(8), L.cw - cc_px(24), rh - cc_px(10), ACC, DT_LEFT);
            fill(x0, y + rh - cc_px(3), x1 - x0, 1, RGB(48, 50, 66));
        } else if (r.kind == 4) {  // help
            text(f3, r.text, x0, y, L.cw - cc_px(24), rh, DIM, DT_LEFT);
        } else if (r.kind == 3) {  // the search box: what is typed goes here
            shape(L.cx, y + cc_px(6), L.cw, rh - cc_px(12), cc_px(12), RGB(60, 62, 84), false);
            shape(L.cx + 1, y + cc_px(6) + 1, L.cw - 2, rh - cc_px(12) - 2, cc_px(12), RGB(18, 19, 26), false);
            if (r.text.empty())
                text(f2, r.value, L.cx + cc_px(16), y, L.cw - cc_px(32), rh, DIM, DT_LEFT);
            else {
                text(f4, r.text + "|", L.cx + cc_px(16), y, L.cw - cc_px(120), rh, TXT, DT_LEFT);
                text(f3, "clear", x1 - cc_px(50), y, cc_px(46), rh, ACC, DT_RIGHT);
            }
        } else if (r.kind == 5) {  // a row of choices
            const auto chips = cc_chips(r.text);
            const int nc = static_cast<int>(chips.size()), gap = cc_px(6), cw = (L.cw - gap * (nc - 1)) / std::max(1, nc);
            for (int c = 0; c < nc; ++c) {
                const bool lit = c < static_cast<int>(r.value.size()) && r.value[c] == '1';
                const int bx = L.cx + c * (cw + gap);
                shape(bx, y + cc_px(5), cw, rh - cc_px(10), cc_px(18), lit ? ACC : sel ? RGB(48, 44, 80) : RGB(34, 36, 49), false);
                text(lit ? (nc > 4 ? f5 : f4) : f3, chips[c], bx + cc_px(2), y, cw - cc_px(4), rh, lit ? RGB(16, 14, 30) : TXT, DT_CENTER);
            }
        } else if (r.kind == 6) {  // a line of a list
            if (sel || hov || r.on)
                shape(L.cx, y + cc_px(2), L.cw, rh - cc_px(4), cc_px(10), sel ? SEL : r.on ? RGB(40, 34, 70) : RGB(30, 32, 44), false);
            if (r.on)
                shape(L.cx + cc_px(6), y + cc_px(10), cc_px(4), rh - cc_px(20), cc_px(4), AMB, false);
            text(sel || r.on ? f4 : f2, r.text, L.cx + cc_px(20), y, L.cw - cc_px(r.value.empty() ? 40 : 300), rh, r.on ? AMB : TXT, DT_LEFT);
            if (!r.value.empty())
                text(f3, r.value, x1 - cc_px(270), y, cc_px(270), rh, r.on ? AMB : DIM, DT_RIGHT);
        } else {
            shape(L.cx, y + cc_px(5), L.cw, rh - cc_px(10), cc_px(12), sel ? SEL : hov ? RGB(44, 46, 62) : RGB(34, 36, 49), false);
            if (r.on)
                shape(L.cx + cc_px(8), y + cc_px(14), cc_px(4), rh - cc_px(28), cc_px(4), AMB, false);
            text(f2, r.text, L.cx + cc_px(14), y, L.cw - cc_px(28), rh, r.on ? AMB : TXT, DT_CENTER);
        }
    }
    SelectClipRgn(mem, nullptr);
    if (total > room) {
        const int bh = std::max(cc_px(30), room * room / total), by = L.top + (room - bh) * w.scroll / std::max(1, total - room);
        shape(W - cc_px(9), by, cc_px(5), bh, cc_px(5), TRK, false);
    }
    // footer
    fill(0, H - L.foot, W, 1, TRK);
    if (v.busy) {  // a ring of eight dots, the lit one going round: something is happening
        static const int RX[8] = {0, 7, 10, 7, 0, -7, -10, -7}, RY[8] = {-10, -7, 0, 7, 10, 7, 0, -7};
        const int cx = cc_px(32), cy = H - L.foot + cc_px(18);
        for (int k = 0; k < 8; ++k) {
            const int age = ((v.busy - 1) - k + 8) % 8;
            const int d = cc_px(age == 0 ? 5 : 4);
            shape(cx + cc_px(RX[k]) - d / 2, cy + cc_px(RY[k]) - d / 2, d, d, d, age == 0 ? AMB : age < 3 ? DIM : TRK, true);
        }
    }
    text(f2, v.busy && v.note.empty() ? std::string("Working on the look...") : v.note, cc_px(v.busy ? 52 : 22), H - L.foot + cc_px(6), W - cc_px(v.busy ? 74 : 44), cc_px(24), AMB, DT_LEFT);
    text(f3, v.keys, cc_px(22), H - cc_px(30), W - cc_px(44), cc_px(22), DIM, DT_LEFT);
    BitBlt(dc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    DeleteObject(f1);
    DeleteObject(f2);
    DeleteObject(f3);
    DeleteObject(f4);
    DeleteObject(f5);
    SelectObject(mem, ob);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(wnd, dc);
}
// ---- "Drag on the body": two windows over the game's picture, left of the panel. One catches the mouse (next to
// invisible), one shows the dots (see-through where nothing is drawn, and it never takes the mouse).
struct CgWin {
    HWND catch_w = nullptr, marks_w = nullptr;
    int W = 0, H = 0, GW = 0, GH = 0, hover = -1, drag = -1, axis = 0, lx = 0, ly = 0, ax = 0, ay = 0;
    float sign = 1;
    bool dirty = false, shown = false, alt = false;  // alt: Shift was held when the dot was grabbed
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
        const int bx = cc_px(16), by = cc_px(16);  // in the corner: never over the body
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
    } else if (!p.n) {
        const std::string t = "No dots: the character's body could not be read right now.";
        const int bw = width(f2, t) + cc_px(20), bh = cc_px(24);
        shape(cc_px(16), cc_px(16), bw, bh, cc_px(8), DARK, false);
        text(f2, t, cc_px(26), cc_px(16), bw - cc_px(20), bh, DIM);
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
    switch (m) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(g.hover >= 0 || g.drag >= 0 ? 32649 : 32512)));
        return TRUE;
    case WM_ERASEBKGND:
        return 1;
    case WM_CAPTURECHANGED:
        g.drag = -1;
        g.dirty = true;
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_RBUTTONDOWN:
    case WM_MOUSEMOVE: {
        const int x = static_cast<short>(LOWORD(lp)), y = static_cast<short>(HIWORD(lp));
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
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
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
    case WM_MOUSEWHEEL:
        w.scroll -= static_cast<short>(HIWORD(wp)) * cc_px(58) / 120;
        w.dirty = true;
        return 0;
    case WM_CAPTURECHANGED:
        w.drag = -1;
        if (w.cmp_held) {
            w.cmp_held = false;
            cc_ev(17);
        }
        w.dirty = true;
        return 0;
    case WM_CHAR:
        if (wp == 26)
            cc_ev(14);  // Ctrl+Z
        else if (wp == 25)
            cc_ev(15);  // Ctrl+Y
        else if (wp == 8 || (wp >= 32 && wp < 127))
            cc_ev(13, static_cast<int>(wp));
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_MOUSEMOVE: {
        const int x = static_cast<short>(LOWORD(lp)), y = static_cast<short>(HIWORD(lp));
        const CcLay L = cc_lay();
        int x0 = 0, x1 = 0;
        cc_track(L, x0, x1);
        const float frac = std::clamp(static_cast<float>(x - x0) / std::max(1, x1 - x0), 0.f, 1.f);
        if (m == WM_LBUTTONUP) {
            if (w.drag >= 0 || w.cmp_held)
                ReleaseCapture();  // (a held compare is let go in WM_CAPTURECHANGED)
            w.drag = -1;
            w.dirty = true;
            return 0;
        }
        if (w.drag >= 0) {
            if (m == WM_MOUSEMOVE)
                cc_ev(2, w.drag, frac);
            return 0;
        }
        if (w.cmp_held)
            return 0;
        const int n = static_cast<int>(w.v.rows.size());
        int tab = -1, row = -1, hb = -1;
        const bool close = x >= w.W - cc_px(56) && y < L.head;
        if (y >= cc_px(14) && y < cc_px(50))
            for (int i = 0; i < 4; ++i) {
                int bx = 0, bw = 0;
                cc_hbtn(i, w.W, bx, bw);
                if (x >= bx && x < bx + bw && !(i == 0 && w.v.grab < 0))
                    hb = i;
            }
        if (hb != w.hover_btn)
            w.dirty = true;
        w.hover_btn = hb;
        if (m == WM_LBUTTONDOWN && hb >= 0) {
            if (hb == 1) {
                w.cmp_held = true;
                SetCapture(h);
                cc_ev(16);
            } else
                cc_ev(hb == 0 ? 7 : hb == 2 ? 15 : 14);
            return 0;
        }
        if (x < L.tabw && y >= L.top && y < L.bot) {
            tab = (y - L.top) / L.tabh;
            if (tab >= static_cast<int>(w.v.tabs.size()))
                tab = -1;
        } else if (x >= L.tabw && y >= L.top && y < L.bot) {
            for (int i = 0; i < n; ++i) {
                const int ry = L.top + cc_row_y(i) - w.scroll;
                if (y >= ry && y < ry + cc_row_h(w.v.rows[i])) {
                    row = i;
                    break;
                }
            }
        }
        if (tab != w.hover_tab || row != w.hover_row || close != w.hover_close)
            w.dirty = true;
        w.hover_tab = tab;
        w.hover_row = row;
        w.hover_close = close;
        if (m == WM_LBUTTONDOWN) {
            if (close)
                cc_ev(5);
            else if (tab >= 0)
                cc_ev(1, tab);
            else if (row >= 0) {
                const CcRow& r = w.v.rows[row];
                const int ry = L.top + cc_row_y(row) - w.scroll;
                if (r.kind == 2 || r.kind == 4)
                    ;  // words only
                else if (r.kind == 3) {
                    if (!r.text.empty() && x >= x1 - cc_px(60))
                        cc_ev(13, 27);  // "clear"
                } else if (r.kind == 5) {
                    const int nc = static_cast<int>(cc_chips(r.text).size());
                    cc_ev(6, row);
                    cc_ev(4, row, static_cast<float>(std::clamp((x - L.cx) * nc / std::max(1, L.cw), 0, nc - 1)));
                } else if (r.kind != 1)
                    cc_ev(4, row, -1.f);
                else if (r.changed && x >= x1 - cc_px(50) && y < ry + cc_px(30))
                    cc_ev(3, row);
                else {
                    cc_ev(6, row);
                    if (y >= ry + cc_px(26)) {
                        w.drag = row;
                        SetCapture(h);
                        cc_ev(2, row, frac);
                    }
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
    SetLayeredWindowAttributes(wnd, 0, 246, LWA_ALPHA);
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
        if (!game || !IsWindow(game)) {
            std::pair<HWND, long> best{nullptr, 0};
            EnumWindows(&cc_enum, reinterpret_cast<LPARAM>(&best));
            game = best.first;
        }
        const HWND fg = GetForegroundWindow();
        const bool want = v.open && game && (fg == game || fg == wnd);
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
        g_ccw.s = std::clamp(cr.bottom / 1080.f, 1.f, 2.5f);
        const int W = std::min<int>(cc_px(800), cr.right - cc_px(40)), H = cr.bottom - cc_px(110);
        const int x = o.x + cr.right - W - cc_px(28), y = o.y + cc_px(60);  // right edge: characters stand left of centre
        if (W < 300 || H < 240)
            continue;
        if (cr.bottom > 0)
            g_ccui.aspect.store(static_cast<float>(cr.right) / cr.bottom);
        const bool moved = !shown || W != lw || H != lh || x != lx || y != ly;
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
        if (moved || v.ver != drawn || g_ccw.dirty) {
            g_ccw.dirty = false;
            cc_paint(wnd);
            drawn = v.ver;
        }
        const int gw = x - o.x - cc_px(10), gh = cr.bottom;
        if (CC_GRAB && g_cgw.catch_w && g_cgw.marks_w && g_cgw.p.on && gw > 200) {
            if (!g_cgw.shown || moved || gw != g_cgw.W || gh != g_cgw.H) {
                g_cgw.W = gw, g_cgw.H = gh, g_cgw.GW = cr.right, g_cgw.GH = cr.bottom;
                SetWindowPos(g_cgw.catch_w, HWND_TOPMOST, o.x, o.y, gw, gh, SWP_NOACTIVATE | SWP_SHOWWINDOW);
                SetWindowPos(g_cgw.marks_w, HWND_TOPMOST, o.x, o.y, gw, gh, SWP_NOACTIVATE | SWP_SHOWWINDOW);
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
    const bool mine = GetForegroundWindow() == wnd;
    if (g_cgw.drag >= 0)
        ReleaseCapture();
    if (g_cgw.catch_w)
        DestroyWindow(g_cgw.catch_w);
    if (g_cgw.marks_w)
        DestroyWindow(g_cgw.marks_w);
    g_cgw.catch_w = g_cgw.marks_w = nullptr;
    DestroyWindow(wnd);
    if (mine && game && IsWindow(game))
        SetForegroundWindow(game);
    UnregisterClassW(cls, hi);
    return 0;
}
void cc_ui_start()
{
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
enum CcPage { P_BODY = -1, P_PEOPLE = -2, P_FACE = -3, P_EXTRA = -4, P_SAVED = -5, P_LOOKS = -6 };
enum CcAct {
    A_NONE, A_SIZE, A_JG, A_CF, A_GN, A_FS, A_CTL, A_PAIR, A_FAT, A_MUSCLE,  // sliders
    A_MEASURE, A_RESET_ALL, A_NAKED, A_GLASSES, A_HEADFROM, A_FS_RESET, A_PERSON, A_OWN, A_NEAREST, A_FSEX, A_FAGE, A_FSKIN, A_RANDOM_PERSON,
    A_RANDOM_BODY, A_RANDOM_FACE, A_RESET_BODY, A_SLOT_NEW, A_SLOT, A_READ_ALL, A_SEARCH, A_LOOK, A_LOOK_OFF, A_LOOK_PIECE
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
uint64_t g_cc_looks_person = 0;  // the person whose looks the Looks page is showing
struct CcKey {
    bool was = false;
    double since = 0, next = 0;
};
// one press, then repeats while held
bool cc_key(int vk, CcKey& k, bool repeat)
{
    const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    bool hit = false;
    if (down && !k.was) {
        hit = true;
        k.since = g_now;
        k.next = g_now + 0.35;
    } else if (down && repeat && g_now >= k.next) {
        hit = true;
        k.next = g_now + (g_now - k.since > 1.5 ? 0.03 : 0.08);
    }
    k.was = down;
    return hit;
}
float cc_base_of(uint32_t id)
{
    for (auto& [i, v] : *g_shape_base)
        if (i == id)
            return v;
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
void cg_pair_add(uint32_t m, uint32_t l, float d, bool reset)
{
    if (!cg_has(m))
        return;
    const bool hl = cg_has(l);
    const float bm = cc_base_of(m), bl = hl ? cc_base_of(l) : 0.f;
    float lo = 0, hi = 0;
    cg_pair_range(m, l, lo, hi);
    const float s = reset ? 0.f : std::clamp(cg_pair(m, l) + d, lo, hi);
    auto put = [](uint32_t id, float v, float base) {
        if (std::fabs(v - base) < 1e-4f) {
            if (!g_cc_over.erase(id))
                return;
        } else
            g_cc_over[id] = std::clamp(v, CC_MIN_CTL, CC_MAX_CTL);
        g_cc_retry.insert(id);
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
    return v;
}

// ---- undo, redo and "before": everything the sliders hold, as one value --------------------------
struct CcSnap {
    float size = 0;
    std::unordered_map<uint32_t, float> over;
    std::vector<float> fs, jg, cf, gn;
};
CcSnap cc_snap_take()
{
    CcSnap s;
    s.size = g_cc_size;
    s.over = g_cc_over;
    s.fs.assign(g_fs_v, g_fs_v + FS_N);
    s.jg.assign(g_jg_v, g_jg_v + JG_N);
    s.cf.assign(g_cf_v, g_cf_v + CF_N);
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
    g_cc_over = s.over;
    g_cc_size = s.size;
    for (int c = 0; c < FS_N && c < static_cast<int>(s.fs.size()); ++c)
        g_fs_v[c] = s.fs[c];
    g_fs_dirty = true;
    for (int c = 0; c < JG_N && c < static_cast<int>(s.jg.size()); ++c)
        g_jg_v[c] = s.jg[c];
    g_jg_dirty = true;
    for (int c = 0; c < CF_N && c < static_cast<int>(s.cf.size()); ++c)
        g_cf_v[c] = s.cf[c];
    g_cf_dirty = true;
    g_cc_retry_all = true;
    if (save)
        cc_touch();
}
std::vector<CcSnap> g_cc_undo, g_cc_redo;
int g_cc_undo_key = 0;
double g_cc_undo_at = -1e9;
// before a change: what is there now can come back with Undo. One drag of one slider is one step.
void cc_mark(int key)
{
    if (key != g_cc_undo_key || g_now - g_cc_undo_at > 1.0) {
        g_cc_undo.push_back(cc_snap_take());
        if (g_cc_undo.size() > 60)
            g_cc_undo.erase(g_cc_undo.begin());
        g_cc_redo.clear();
    }
    g_cc_undo_key = key;
    g_cc_undo_at = g_now;
}
void cc_undo(bool redo)
{
    auto& from = redo ? g_cc_redo : g_cc_undo;
    auto& to = redo ? g_cc_undo : g_cc_redo;
    if (from.empty()) {
        g_cc_note = redo ? "Nothing to redo." : "Nothing to undo.";
        return;
    }
    to.push_back(cc_snap_take());
    cc_snap_put(from.back(), true);
    from.pop_back();
    g_cc_undo_key = 0;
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
std::vector<int> cc_pages()
{
    std::vector<int> p{P_PEOPLE};
    p.push_back(P_LOOKS);
    if (FS_N > 0)
        p.push_back(P_FACE);
    p.push_back(P_BODY);
    int unnamed = -1;
    for (int i = 0; i < static_cast<int>(g_cc_groups.size()); ++i)
        if (g_cc_groups[i] == CC_UNNAMED)
            unnamed = i;
        else
            p.push_back(i);
    p.push_back(P_EXTRA);
    p.push_back(P_SAVED);
    if (unnamed >= 0)
        p.push_back(unnamed);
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
// 1 woman, 2 man, 0 not known: from the head part name, else from the list made by first name (people_tags.inc)
int cc_sex(const std::string& model, const PTag* t)
{
    if (t)
        return t->sex;
    for (const auto& n : PEOPLE_SEX_BY_NAME)
        if (model == n.name)
            return n.sex;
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
std::vector<int> cc_face_people()
{
    if (g_people.empty())
        people_load();
    if (g_cc.f_who != g_who_played) {  // the list starts on the character's own sex; a click on Show changes it
        g_cc.f_who = g_who_played;
        g_cc.f_sex = g_who_played == 0x072B3FF4u ? 2 : 1;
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
        if (!find.empty() && cc_lower(g_people[i].second + " " + cc_person_tags(static_cast<int>(i))).find(find) == std::string::npos)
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
        ini_set("head_model", "0");
        g_cc_note = "The other person's head is off: this body has its own head again.";
    }
}
// a look is asked for: -1 the character's own, else a person on the list
void cc_pick_person(int k)
{
    if (cc_other() && g_cc_who != PERSCHAR_JASON) {
        g_cc_note = "Another person's look goes onto Lucia and Jason only.";
        return;
    }
    if (k >= static_cast<int>(g_people.size()))
        return;
    cc_head_pick_end();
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
    std::string look, head, label;
    int changes = 0;
};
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
        char line[200];
        while (fgets(line, sizeof line, f)) {
            if (!strncmp(line, "look ", 5))
                s.look = trim(line + 5);
            else if (!strncmp(line, "headfrom ", 9))
                s.head = trim(line + 9);
            else if (line[0] != '#' && strncmp(line, "size 0.0000", 11) && trim(line).size() > 2)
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
        g_cc_slots.push_back(s);
    }
}
void cc_save_to(const std::filesystem::path& file, bool slot);
void cc_load_from(const std::filesystem::path& file, std::string* look);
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
    g_cc_note = "Saved as character " + std::to_string(n) + ".";
    logf("creator: saved as character %d (%ls)", n, cc_slot_file(n).filename().c_str());
}
void cc_slot_load(int n)
{
    std::error_code ec;
    if (!std::filesystem::exists(cc_slot_file(n), ec))
        return;
    cc_mark(-1);
    std::string look;
    cc_load_from(cc_slot_file(n), &look);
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
    std::error_code ec;
    if (std::filesystem::remove(cc_slot_file(n), ec))
        g_cc_note = "Character " + std::to_string(n) + " removed.";
    cc_slots_scan();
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
std::string cc_flags(int n, int on)
{
    std::string s(n, '0');
    if (on >= 0 && on < n)
        s[on] = '1';
    return s;
}
void cc_build(CcView& v)
{
    char b[96];
    v.rows.clear();
    v.tabs.clear();
    v.tab_changed.clear();
    const auto pages = cc_pages();
    int step = 0;
    for (int pg : pages) {
        bool ch = false;
        std::string name;
        if (pg == P_PEOPLE) {
            name = std::to_string(++step) + "  Pick a person";
            ch = cc_look_now() != -1;
        } else if (pg == P_LOOKS) {
            name = std::to_string(++step) + "  Looks";
            ch = g_cfg.look_mode == 1;
        } else if (pg == P_FACE) {
            name = std::to_string(++step) + "  Face";
            for (int c = 0; c < FS_N; ++c)
                ch = ch || g_fs_v[c] != 0;
        } else if (pg == P_BODY) {
            name = std::to_string(++step) + "  Body";
            ch = g_cc_size > 0;
        } else if (pg == P_EXTRA) {
            name = std::to_string(++step) + "  Clothes and motion";
            ch = g_jg_v[0] > 0 || g_jg_v[1] > 0 || cf_any() || un_manual_on();
        } else if (pg == P_SAVED)
            name = std::to_string(++step) + "  Saved characters";
        else {
            const std::string& g = g_cc_groups[pg];
            name = g == CC_UNNAMED ? std::string("More sliders") : " " + g;
            for (const auto& c : g_cc_ctls)
                ch = ch || (c.group == g && g_cc_over.count(c.id));
        }
        v.tabs.push_back(name);
        v.tab_changed.push_back(ch);
    }
    if (std::find(pages.begin(), pages.end(), g_cc.page) == pages.end())
        g_cc.page = pages[0];
    v.tab = cc_tab_of(g_cc.page);
    const int look = cc_look_now();
    const std::string who = !cc_other() ? "Lucia" : g_cc_who == PERSCHAR_JASON ? "Jason" : "This character";
    v.base = who + (look == -1 ? ": own look" : look >= 0 ? ": the look of " + g_people[look].second : ": someone's look");
    v.keys = "Up/Down choose   Left/Right move a slider   Delete: back to its start   PgUp/PgDn page   Ctrl+Z undo   Esc or F5 close";
    if (g_cc.page == P_FACE) {
        // Her own head bones, moved and scaled: nobody's look is copied.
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
        cc_row(v, 0, "Reset the face shape", A_FS_RESET);
    } else if (g_cc.page == P_PEOPLE && g_cc_who != PERSCHAR_JASON && cc_other()) {
        cc_row(v, 4, "Another person's look goes onto Lucia and Jason only. The other pages work for this character.");
    } else if (g_cc.page == P_PEOPLE) {
        // The game has no face, skin or age sliders: all three are built into the head and body parts. So a face
        // comes with its person: their head, skin and body go on (Jason keeps his clothes), the sliders stay on top.
        v.keys = "Type to search   Up/Down choose   Enter: put the look on   Left/Right on a row of choices   PgUp/PgDn page   Esc or F5 close";
        cc_row(v, 3, g_cc.search, A_SEARCH, 0, "Type a name to search, for example: bartender");
        cc_row(v, 5, "Everyone|Women|Men", A_FSEX, 0, cc_flags(3, g_cc.f_sex));
        cc_row(v, 5, "Any age|Young adult|Middle-aged|Older", A_FAGE, 0, cc_flags(4, g_cc.f_age));
        cc_row(v, 5, "Any skin|White|Latin|Black|E. Asian|Mid. East|S. Asian", A_FSKIN, 0, cc_flags(7, g_cc.f_skin));
        const auto ppl = cc_face_people();
        cc_row(v, 6, who + "'s own look", A_OWN, 0, look == -1 ? "on now" : "", look == -1);
        if (!cc_other() && !head_on() && g_cfg.enabled && (src_default() || contains(g_src_items, SRC_GLASSES)))
            cc_row(v, 0, g_cfg.glasses ? "This look's sunglasses: on (click to take them off)" : "This look's sunglasses: off (click to put them on)", A_GLASSES, 0, "", g_cfg.glasses);
        if (!cc_other() && look >= 0) {  // experimental: another person's head on this body
            const int hk = cc_head_now();
            if (g_cc_head_pick)
                cc_row(v, 0, "Experimental - head from: now click a person below (click here to cancel)", A_HEADFROM, 0, "", true);
            else if (hk != -1)
                cc_row(v, 0, "Experimental - head from: " + (hk >= 0 ? g_people[hk].second : std::string("someone")) + " (click to take it off)", A_HEADFROM, 0, "", true);
            else
                cc_row(v, 0, "Experimental - head from another person", A_HEADFROM, 0, "click, then pick a person");
        }
        cc_row(v, 6, "The nearest person", A_NEAREST, 0, "stand within 4 m of them");
        if (ppl.size() > 1)
            cc_row(v, 6, "Surprise me", A_RANDOM_PERSON, 0, "a random one of the " + std::to_string(ppl.size()) + " below");
        snprintf(b, sizeof b, "%zu %s%s", ppl.size(), ppl.size() == 1 ? "person" : "people", hv_on() ? ("   -   " + hv_status()).c_str() : "");
        cc_row(v, 2, b);
        for (int i : ppl)
            cc_row(v, 6, g_people[i].second, A_PERSON, i, look == i ? "on now" : cc_head_now() == i ? "head on now" : cc_person_tags(i), look == i || cc_head_now() == i);
        if (ppl.empty())
            cc_row(v, 4, "Nobody fits. Clear the search box or choose 'Everyone', 'Any age' and 'Any skin'.");
    } else if (g_cc.page == P_LOOKS) {
        v.keys = "Up/Down choose   Enter: put this look on   PgUp/PgDn page   Esc or F5 close";
        cc_row(v, 6, who + "'s own look", A_LOOK_OFF, 0, g_cfg.look_mode == 0 ? "on now" : "", g_cfg.look_mode == 0);
        const uint64_t person = g_cfg.enabled && g_cfg.src_model ? g_cfg.src_model : g_cfg.look_source;
        g_cc_looks_person = person;
        if (!person) {
            cc_row(v, 4, "Pick a person on the first page, or set look_source in the ini.");
        } else {
            std::string pname;
            for (const auto& pp : g_people)
                if (vise::game::model_hash64(pp.first.c_str()) == person) {
                    pname = pp.second;
                    break;
                }
            if (pname.empty()) {
                snprintf(b, sizeof b, "%016llx", (unsigned long long)person);
                pname = b;
            }
            static uint64_t lk_person = 0;
            static std::vector<std::pair<uint32_t, bool>> lk_outfits;
            if (lk_person != person) {
                lk_person = person;
                lk_outfits = model_outfits(person);
            }
            const auto& outfits = lk_outfits;
            cc_row(v, 2, "Looks of " + pname + "   (" + std::to_string(outfits.size()) + ")");
            if (outfits.empty())
                cc_row(v, 4, "No looks were found for this person.");
            for (size_t i = 0; i < outfits.size(); ++i) {
                snprintf(b, sizeof b, "%08x", outfits[i].first);
                const bool on = g_cfg.look_mode == 1 && g_cfg.look_source == person && g_cfg.look_index == static_cast<int>(i);
                cc_row(v, 6, "Look " + std::to_string(i), A_LOOK, static_cast<int>(i), on ? "on now" : b, on);
            }
            if (looks_piece_count() > 0) {
                cc_row(v, 2, "Pieces of this look (click one to leave it out)");
                for (int i = 0; i < looks_piece_count(); ++i) {
                    const uint32_t ph = looks_piece_hash(i);
                    char lab[96];
                    look_piece_label(ph, lab, sizeof lab);
                    const bool off = looks_piece_skipped(i);
                    cc_row(v, 6, lab, A_LOOK_PIECE, i, off ? "left out (click to put back)" : "", off);
                }
            }
        }
    } else if (g_cc.page == P_BODY) {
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
        if (g_cc_ctls.empty())
            cc_row(v, 4, "No slider list found: the modmee_controls_default files belong next to the mod.");
        else {
            cc_row(v, 0, "Surprise me: a random body", A_RANDOM_BODY);
            cc_row(v, 0, "Reset the body", A_RESET_BODY);
            cc_row(v, 4, "Part by part: the pages under 'Body' on the left, or drag the dots on the body itself.");
        }
    } else if (g_cc.page == P_EXTRA) {
        cc_row(v, 2, "Clothes");
        cc_row(v, 0, un_manual_on() ? "Naked: ON (click to dress again)" : "Naked: off (click to take the clothes off while adjusting)", A_NAKED, 0, "", un_manual_on());
        for (int c = 0; c < CF_N; ++c) {  // clothes fit: centimetres outward (+) or inward (-), 0 is the game's own fit
            if (c == CF_AXIAL)
                cc_row(v, 2, "Build (the body and the clothes together)");
            snprintf(b, sizeof b, "%+.1f cm", g_cf_v[c]);
            cc_row_slider(v, CF_CTLS[c].label, g_cf_v[c] == 0 ? "as made" : b, g_cf_v[c], CF_CTLS[c].lo, FIT_HI, 0, g_cf_v[c] != 0, A_CF, c);
        }
        cc_row(v, 2, "Motion");
        for (int c = 0; c < JG_N; ++c) {  // jiggle: 0 is the game's own motion
            const JgCtl& k = JG_CTLS[c];
            snprintf(b, sizeof b, "%.0f %%", g_jg_v[c] * 100.f);
            cc_row_slider(v, k.label, c < 2 && g_jg_v[c] <= 0 ? "off" : b, g_jg_v[c], k.lo, k.hi, k.def, g_jg_v[c] != k.def, A_JG, c);
        }
    } else if (g_cc.page == P_SAVED) {
        v.keys = "Up/Down choose   Enter: put a saved character on   Delete: remove it   PgUp/PgDn page   Ctrl+Z undo   Esc or F5 close";
        if (g_now - g_cc_slots_at > 3.0)
            cc_slots_scan();
        cc_row(v, 2, who + "'s saved characters");
        cc_row(v, 0, "Save what is on now as a new character", A_SLOT_NEW);
        for (const CcSlot& s : g_cc_slots) {
            snprintf(b, sizeof b, "%d slider%s", s.changes, s.changes == 1 ? "" : "s");
            cc_row(v, 6, "Character " + std::to_string(s.n) + "   -   " + s.label, A_SLOT, s.n, b);
        }
        if (g_cc_slots.empty())
            cc_row(v, 4, "Nothing saved yet. What is on now is kept anyway: it comes back after every load and restart.");
        cc_row(v, 2, "Tools");
        cc_row(v, 0, "Reset everything to the base look", A_RESET_ALL);
        cc_row(v, 0, hv_on() ? "Stop reading everyone   (" + hv_status() + ")" : std::string("Read everyone once: after that every look goes on in about a second"), A_READ_ALL, 0, "", hv_on());
        cc_row(v, 4, "Reading everyone takes some minutes; you can keep playing. Nothing is put on anyone.");
    } else {
        for (const CcCtl* c : cc_page_ctls()) {
            if (const CcPair* p = cc_pair_of(c->id); p && p->m == c->id) {
                float lo = 0, hi = 0;
                cg_pair_range(p->m, p->l, lo, hi);
                const float s = cg_pair(p->m, p->l);
                snprintf(b, sizeof b, "%+.2f", s);
                cc_row_slider(v, p->label, std::fabs(s) < 0.005f ? "as is" : b, s, lo, hi, 0, std::fabs(s) >= 0.005f, A_PAIR, static_cast<int>(p - CC_PAIRS));
                continue;
            }
            const auto it = g_cc_over.find(c->id);
            const float base = cc_base_of(c->id);
            const float val = it != g_cc_over.end() ? it->second : base;
            snprintf(b, sizeof b, "%.2f", val);
            cc_row_slider(v, cc_nice(c->label), b, val, CC_MIN_CTL, CC_MAX_CTL, base, it != g_cc_over.end(), A_CTL, static_cast<int>(c - g_cc_ctls.data()));
            if (c->rev)
                v.rows.back().frac = 1.f - v.rows.back().frac, v.rows.back().base = 1.f - v.rows.back().base;  // to the right is always bigger
        }
        if (v.rows.empty())
            cc_row(v, 4, "No sliders here for this character.");
    }
    const int n = static_cast<int>(v.rows.size());
    g_cc.sel = std::clamp(g_cc.sel, 0, std::max(0, n - 1));
    for (int k = 0; k < n && (v.rows[g_cc.sel].kind == 2 || v.rows[g_cc.sel].kind == 4 || v.rows[g_cc.sel].kind == 3); ++k)
        g_cc.sel = (g_cc.sel + 1) % n;  // words are never the chosen row
    v.sel = g_cc.sel;
    v.note = g_cc_note;
    v.open = g_cc.open;
    v.grab = CC_GRAB ? (g_cg_on ? 1 : 0) : -1;
    v.can_undo = !g_cc_undo.empty();
    v.can_redo = !g_cc_redo.empty();
    v.cmp = g_cc.cmp;
    v.top = g_cc.top;
    const bool busy = ol_busy() || (g_who_played != 0x072B3FF4u && g_cfg.enabled && (g_bc_want.load() != -1 || g_stage == Stage::WaitModel || g_stage == Stage::BuildSrc));
    v.busy = busy ? 1 + static_cast<int>(g_now * 10.0) % 8 : 0;
}
void cc_publish()
{
    CcView v;
    cc_build(v);
    std::string sig = v.base + "|" + v.note + "|" + v.keys + "|" + std::to_string(v.sel) + "|" + std::to_string(v.tab) + (v.open ? "o" : "c") + std::to_string(v.grab) + "b" + std::to_string(v.busy) +
                      (v.can_undo ? "u" : "") + (v.can_redo ? "r" : "") + (v.cmp ? "m" : "") + std::to_string(v.top);
    for (size_t i = 0; i < v.tabs.size(); ++i)
        sig += v.tabs[i] + (v.tab_changed[i] ? "*" : "") + ",";
    for (auto& r : v.rows)
        sig += r.text + "=" + r.value + (r.changed ? "*" : "") + (r.on ? "!" : "") + ";";
    if (sig == g_cc.last_sig)
        return;
    g_cc.last_sig = sig;
    v.ver = ++g_cc.ver;
    std::lock_guard<std::mutex> lk(g_ccui.mx);
    g_ccui.view = std::move(v);
}
void cc_toggle()
{
    if (g_cc.open)
        cc_cmp(false);
    g_cc.open = !g_cc.open;
    if (g_cc.open) {
        cc_ui_start();
        if (g_cc_ctls.empty())
            cc_ctl_load();
        g_cc_slots_at = -1e9;
    }
    logf("creator: %s", g_cc.open ? "opened (the panel takes keyboard and mouse from the game)" : "closed");
    cc_publish();
}
void cc_reset_all()
{
    cc_mark(-2);
    cc_snap_put(cc_snap_base(), true);
    g_cc_note = "Everything is back at the base look (Undo brings it back).";
    logf("creator: reset to the base look");
}
void cc_random_body()
{
    cc_mark(-3);
    const float fat = cc_rand(-0.45f, 0.7f), mus = cc_rand(-0.1f, 0.6f);
    for (const CcPair& p : CC_PAIRS)
        if (cg_has(p.m)) {
            const float want = p.fat ? fat + cc_rand(-0.15f, 0.15f) : cc_rand(-0.4f, 0.45f);
            cg_pair_add(p.m, p.l, want - cg_pair(p.m, p.l), false);
        }
    for (uint32_t id : CC_MUSCLE)
        if (cg_has(id))
            cg_pair_add(id, 0, mus + cc_rand(-0.12f, 0.12f) - cg_pair(id, 0), false);
    for (uint32_t id : {0x5a502ae2u, 0xa1aede2au, 0x6c83d62bu})  // butt size, belly roundness, hip width
        if (cg_has(id))
            cg_pair_add(id, 0, cc_rand(-0.15f, 0.5f) - cg_pair(id, 0), false);
    g_cc_note = "A random body (again for another; Undo goes back).";
}
void cc_reset_body()
{
    cc_mark(-4);
    for (const auto& c : g_cc_ctls)
        if (c.group != CC_UNNAMED && g_cc_over.erase(c.id))
            g_cc_retry.insert(c.id);
    g_cc_size = 0;
    cc_touch();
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
void cc_set_row(const CcRow& r, bool have_frac, float frac, int step, bool reset)
{
    if (r.kind != 1 || g_cc.cmp)
        return;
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
        g_fs_dirty = true;
        break;
    }
    case A_JG: {
        if (c < 0 || c >= JG_N)
            return;
        const JgCtl& k = JG_CTLS[c];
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
                g_cc_retry.insert(id);
            break;
        }
        if (g_cc_ctls[c].rev)
            frac = 1.f - frac, step = -step;
        const float cur = cg_val(id);
        const float nv = have_frac ? std::round((CC_MIN_CTL + frac * (CC_MAX_CTL - CC_MIN_CTL)) * 100.f) / 100.f : std::round((cur + step * 0.05f) * 20.f) / 20.f;
        g_cc_over[id] = std::clamp(nv, CC_MIN_CTL, CC_MAX_CTL);
        g_cc_retry.insert(id);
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
void cc_press(const CcRow& r, int chip)
{
    if (g_cc.cmp)
        return;
    auto cycle = [&](int& f, int n) {
        f = chip >= 0 && chip < n ? chip : (f + 1) % n;
        ++g_cc.top;
    };
    switch (r.act) {
    case A_FSEX:
        cycle(g_cc.f_sex, 3);
        break;
    case A_FAGE:
        cycle(g_cc.f_age, 4);
        break;
    case A_FSKIN:
        cycle(g_cc.f_skin, 7);
        break;
    case A_OWN:
        cc_pick_person(-1);
        break;
    case A_NEAREST:
        if (cc_other())
            ol_ask(1, 0, "");
        else {
            g_bc_want.store(-2);
            g_cc_note = "Taking the look of the nearest person (nobody within 4 m: nothing happens).";
        }
        break;
    case A_PERSON:
        if (g_cc_head_pick)
            cc_pick_head(r.arg);
        else
            cc_pick_person(r.arg);
        break;
    case A_LOOK:
        looks_pick(r.arg, g_cc_looks_person);
        break;
    case A_LOOK_OFF:
        looks_off();
        break;
    case A_LOOK_PIECE:
        looks_toggle_piece(r.arg);
        break;
    case A_RANDOM_PERSON: {
        const auto ppl = cc_face_people();
        if (!ppl.empty()) {
            const int k = ppl[static_cast<size_t>(cc_rand(0, 0.9999f) * ppl.size()) % ppl.size()];
            if (g_cc_head_pick)
                cc_pick_head(k);
            else
                cc_pick_person(k);
        }
        break;
    }
    case A_HEADFROM:
        if (g_cc_head_pick) {
            cc_head_pick_end();
            g_cc_note = "Head picking cancelled.";
        } else if (cc_head_now() != -1)
            cc_head_off();
        else
            cc_head_pick_begin();
        break;
    case A_RANDOM_FACE:
        cc_random_face();
        break;
    case A_FS_RESET:
        cc_mark(-6);
        for (int c = 0; c < FS_N; ++c)
            g_fs_v[c] = 0;
        g_fs_dirty = true;
        cc_touch();
        g_cc_note = "The face shape is back at the game's own (Undo brings it back).";
        break;
    case A_RANDOM_BODY:
        cc_random_body();
        break;
    case A_RESET_BODY:
        cc_reset_body();
        break;
    case A_NAKED:
        g_cc_note = un_manual_set(!un_manual_on());
        break;
    case A_GLASSES:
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
    if (!(g_cg_on && g_cc.open)) {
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
void cc_tick()
{
    if (g_cc.loaded && g_who_played && g_who_played != g_cc_who) {  // another story character: their own choices, never the other one's
        if (g_cc_dirty)
            cc_save();  // still to the file of the one played before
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
    if (!g_cc.loaded && (g_who_played || g_now > 8.0)) {  // wait until it is known who is played
        g_cc.loaded = true;
        g_cc_who = g_who_played;
        cc_load();
        cc_ctl_load();
        if (!g_cc_ctls.empty())
            logf("creator: %zu named body sliders in %zu groups", g_cc_ctls.size(), g_cc_groups.size());
    }
    cc_meas_tick();
    fs_tick();
    jg_tick();
    cf_tick();
    if (g_cc_dirty && g_now >= g_cc_save_at && !g_cc.cmp)
        cc_save();
    static CcKey kf5, kup, kdn, kl, kr, kent, kdel, kesc, kpu, kpd;
    const bool f5 = cc_key(VK_F5, kf5, false);
    DWORD pid = 0;
    if (HWND w = GetForegroundWindow())
        GetWindowThreadProcessId(w, &pid);
    const bool front = pid == GetCurrentProcessId();
    if (f5 && front)
        cc_toggle();
    std::vector<CcEv> evs;
    {
        std::lock_guard<std::mutex> lk(g_ccui.mx);
        evs.swap(g_ccui.ev);
    }
#if CC_GRAB
    cg_tick();
#endif
    if (!g_cc.open) {
        kup.was = kdn.was = kl.was = kr.was = kent.was = kdel.was = kesc.was = kpu.was = kpd.was = true;  // a key held while opening does nothing
        return;
    }
    CcView now;  // the rows as they are: what a row does is looked up here
    cc_build(now);
    auto row_ok = [&](int i) { return i >= 0 && i < static_cast<int>(now.rows.size()); };
    for (const CcEv& e : evs) {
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
        } else if (e.type == 13) {  // typed: the people list's search box
            if (g_cc.page == P_PEOPLE) {
                if (e.a == 27)
                    g_cc.search.clear();
                else if (e.a == 8) {
                    if (!g_cc.search.empty())
                        g_cc.search.pop_back();
                } else if (g_cc.search.size() < 40 && !(e.a == ' ' && g_cc.search.empty()))
                    g_cc.search += static_cast<char>(e.a);
                ++g_cc.top;
                g_cc.sel = 0;
                cc_build(now);
                for (size_t i = 0; i < now.rows.size(); ++i)
                    if (now.rows[i].act == A_PERSON) {  // Enter puts the first one found on
                        g_cc.sel = static_cast<int>(i);
                        break;
                    }
            }
        } else if (e.type == 14 || e.type == 15)
            cc_undo(e.type == 15);
        else if (e.type == 16)
            cc_cmp(true);
#if CC_GRAB
        else if (e.type == 7) {
            g_cg_on = !g_cg_on;
            g_cc_note = g_cg_on ? "Body dots are on: grab a dot and drag. Hold Shift for a dot's other controls. Right-click resets a dot." : "";
            logf("grab: drag on the body %s", g_cg_on ? "on" : "off");
        } else if (e.type >= 8 && e.type <= 12)
            cg_event(e);
#endif
        else if (e.type == 4) {
            g_cc.sel = e.a;
            if (row_ok(e.a))
                cc_press(now.rows[e.a], static_cast<int>(e.f));
        }
        cc_build(now);
    }
    const bool up = cc_key(VK_UP, kup, true), dn = cc_key(VK_DOWN, kdn, true), lf = cc_key(VK_LEFT, kl, true), rt = cc_key(VK_RIGHT, kr, true),
               en = cc_key(VK_RETURN, kent, false), bk = cc_key(VK_ESCAPE, kesc, false), del = cc_key(VK_DELETE, kdel, false),
               pu = cc_key(VK_PRIOR, kpu, true), pd = cc_key(VK_NEXT, kpd, true);
    if (front && !g_ccm.st && !g_cc.cmp) {
        const int n = static_cast<int>(now.rows.size());
        auto words = [&](int i) { return now.rows[i].kind == 2 || now.rows[i].kind == 3 || now.rows[i].kind == 4; };
        if ((up || dn) && n)
            for (int k = 0; k < n; ++k) {
                g_cc.sel = (g_cc.sel + (dn ? 1 : n - 1)) % n;
                if (!words(g_cc.sel))
                    break;
            }
        if (pu || pd) {
            const int np = static_cast<int>(cc_pages().size());
            g_cc.page = cc_page_of((cc_tab_of(g_cc.page) + (pd ? 1 : np - 1)) % np);
            g_cc.sel = 0;
        } else if (g_cc.sel < n && now.rows[g_cc.sel].kind == 1) {
            if (lf || rt)
                cc_set_row(now.rows[g_cc.sel], false, 0, rt ? 1 : -1, false);
            if (del)
                cc_set_row(now.rows[g_cc.sel], false, 0, 0, true);
        } else if (g_cc.sel < n && now.rows[g_cc.sel].kind == 5 && (lf || rt || en)) {
            const int nc = static_cast<int>(cc_chips(now.rows[g_cc.sel].text).size());
            const int cur = static_cast<int>(now.rows[g_cc.sel].value.find('1'));
            cc_press(now.rows[g_cc.sel], (std::max(cur, 0) + (lf ? nc - 1 : 1)) % nc);
        } else if (g_cc.sel < n && en)
            cc_press(now.rows[g_cc.sel], -1);
        else if (g_cc.sel < n && del && now.rows[g_cc.sel].act == A_SLOT)
            cc_slot_del(now.rows[g_cc.sel].arg);
        if (bk) {
            if (g_cc.page == P_PEOPLE && !g_cc.search.empty()) {  // Esc empties the search box first
                g_cc.search.clear();
                ++g_cc.top;
            } else {
                cc_toggle();
                return;
            }
        }
    }
    cc_publish();
}
void cc_shutdown()
{
    if (g_ccm.st)
        cc_meas_end("the mod is being reloaded");
    cc_cmp(false);
    if (g_cc_dirty)
        cc_save();
    fs_shutdown();
    cf_shutdown();
    jg_shutdown();
    cc_ui_stop();
}
