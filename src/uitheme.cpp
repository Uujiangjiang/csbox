// ---------------------------------------------------------------------------
//  CS Box C++ · 界面主题（色板 / 段位色 / 偏好读写）
// ---------------------------------------------------------------------------
#include "uitheme.h"

#include <windows.h>

#include <cstdio>
#include <optional>

#include "base.h"
#include "json.h"

namespace csbox {
namespace theme {

namespace {

const Palette kDark = {
    /* BG            */ 0x0e1116,
    /* PANEL         */ 0x161b22,
    /* PANEL_ALT     */ 0x1c232d,
    /* BORDER        */ 0x2a3441,
    /* TEXT          */ 0xe6edf3,
    /* DIM           */ 0x8b949e,
    /* ACCENT        */ 0x3ea6ff,
    /* WIN           */ 0x3fb950,
    /* LOSE          */ 0xf85149,
    /* GOLD          */ 0xd29922,
    /* BAN_BG        */ 0x2b1418,
    /* BAN_EDGE      */ 0x7a2a31,
    /* BAN_BG_WARN   */ 0x2a2314,
    /* BAN_EDGE_WARN */ 0x6e5a26,
    /* TREE_SEL      */ 0x24405c,
    /* BTN_BG        */ 0x1c232d,
    /* BTN_FG        */ 0xe6edf3,
    /* BTN_EDGE      */ 0x2a3441,
    /* BTN_HOVER     */ 0x2a3441,
    /* label         */ L"深色",
};

const Palette kLight = {
    /* BG            */ 0xf4f6f8,
    /* PANEL         */ 0xffffff,
    /* PANEL_ALT     */ 0xeceff3,
    /* BORDER        */ 0xd0d7de,
    /* TEXT          */ 0x1f2328,
    /* DIM           */ 0x656d76,
    /* ACCENT        */ 0x0969da,
    /* WIN           */ 0x1a7f37,
    /* LOSE          */ 0xcf222e,
    /* GOLD          */ 0x9a6700,
    /* BAN_BG        */ 0xffebe9,
    /* BAN_EDGE      */ 0xff8182,
    /* BAN_BG_WARN   */ 0xfff8c5,
    /* BAN_EDGE_WARN */ 0xd4a72c,
    /* TREE_SEL      */ 0xddf4ff,
    /* BTN_BG        */ 0xffffff,
    /* BTN_FG        */ 0x1f2328,
    /* BTN_EDGE      */ 0xd0d7de,
    /* BTN_HOVER     */ 0xeaeef2,
    /* label         */ L"浅色",
};

// 段位徽记色，与 ui/theme.py 的 _RANK_COLORS 逐项对齐。
// 键是服务端原值（C++/B++/A++），显示时才换成「精英X+」。
struct RankColor { const char* key; Rgb dark; Rgb light; };

const RankColor kRankColors[] = {
    { "S",   0xd29922, 0x9a6700 },
    { "A++", 0xd29922, 0x9a6700 },
    { "A+",  0xe3b341, 0xbf8700 },
    { "A",   0x79c0ff, 0x0969da },
    { "B++", 0x58a6ff, 0x0550ae },
    { "B+",  0x58a6ff, 0x0550ae },
    { "B",   0x56d4dd, 0x1b7c83 },
    { "C++", 0x56d4dd, 0x1b7c83 },
    { "C+",  0x7ee787, 0x1a7f37 },
    { "C",   0x7ee787, 0x1a7f37 },
};

Name g_current = Name::Dark;

}  // namespace

const Palette& of(Name n)
{
    return n == Name::Light ? kLight : kDark;
}

const Palette& current()
{
    return of(g_current);
}

Name from_string(const std::string& s)
{
    return (s == "light" || s == "Light") ? Name::Light : Name::Dark;
}

const char* to_string(Name n)
{
    return n == Name::Light ? "light" : "dark";
}

const wchar_t* display(Name n)
{
    return n == Name::Light ? L"浅色" : L"深色";
}

Name flip(Name n)
{
    return n == Name::Light ? Name::Dark : Name::Light;
}

Rgb rank_color(const std::string& grade, Name n)
{
    const Palette& p = of(n);
    if (grade.empty()) return p.DIM;
    if (grade == "未定级" || grade == "-") return p.DIM;

    // 「精英A+」-> 「A+」；S 档的「黄金S」之类也要落到 S
    std::string key = grade;
    if (key.rfind("精英", 0) == 0) key = key.substr(6);   // UTF-8 下「精英」是 6 字节
    if (!key.empty() && key.back() == 'S' && key != "S") key = "S";

    for (const RankColor& rc : kRankColors)
        if (key == rc.key) return n == Name::Light ? rc.light : rc.dark;
    return p.TEXT;
}

// ------------------------------------------------------------------ 偏好

std::wstring pref_path()
{
    return pwstat_dir() + L"\\ui.json";
}

Pref load_pref()
{
    Pref out;
    std::optional<std::string> text = read_text(pref_path());
    if (!text || text->empty()) return out;

    Json j = Json::parse(*text);
    if (!j.is_object()) return out;

    out.theme      = from_string(j["theme"].as_str("dark"));
    out.bg_image   = j["bg_image"].as_str("");
    std::string fit = j["bg_fit"].as_str("cover");
    if (fit == "cover" || fit == "contain" || fit == "tile") out.bg_fit = fit;
    out.bg_dim     = (int)j["bg_dim"].as_int(0);
    out.panel_tint = (int)j["panel_tint"].as_int(50);
    out.glass      = (int)j["glass"].as_int(0);

    if (out.bg_dim     < 0) out.bg_dim = 0;
    if (out.bg_dim     > 100) out.bg_dim = 100;
    if (out.panel_tint < 0) out.panel_tint = 0;
    if (out.panel_tint > 100) out.panel_tint = 100;
    if (out.glass      < 0) out.glass = 0;
    if (out.glass      > 100) out.glass = 100;

    g_current = out.theme;
    return out;
}

bool save_pref(const Pref& p)
{
    Json j = Json::object();
    j["theme"]      = Json(to_string(p.theme));
    j["bg_image"]   = Json(p.bg_image);
    j["bg_fit"]     = Json(p.bg_fit);
    j["bg_dim"]     = Json((long long)p.bg_dim);
    j["panel_tint"] = Json((long long)p.panel_tint);
    j["glass"]      = Json((long long)p.glass);

    return write_text_atomic(pref_path(), j.dump(2));
}

}  // namespace theme
}  // namespace csbox
