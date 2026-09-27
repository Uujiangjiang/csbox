// ---------------------------------------------------------------------------
//  CS Box C++ · 界面主题
//
//  色板与 Python 版 ui/theme.py 逐键对齐：19 个色键 + 两套段位色，
//  偏好文件也是同一个 %APPDATA%\pwstat\ui.json，两版可以互相读。
//
//  颜色用 0x00RRGGBB 的整数存，不直接用 Win32 的 COLORREF（那个是 0x00BBGGRR，
//  极易把红蓝写反）。要交给 GDI+ 时走 gdip_color()。
// ---------------------------------------------------------------------------
#ifndef CSBOX_UITHEME_H
#define CSBOX_UITHEME_H

#include <string>
#include <vector>

namespace csbox {

// 0x00RRGGBB
typedef unsigned Rgb;

namespace theme {

enum class Name { Dark, Light };

// 19 个色键，顺序与 ui/theme.py 的 _KEYS 一致
struct Palette
{
    Rgb BG;             // 窗口底色
    Rgb PANEL;          // 卡片底
    Rgb PANEL_ALT;      // 次级卡片底（比赛信息条）
    Rgb BORDER;         // 边框 / 分隔线
    Rgb TEXT;           // 正文
    Rgb DIM;            // 次要文字
    Rgb ACCENT;         // 强调
    Rgb WIN;            // 己方
    Rgb LOSE;           // 对方
    Rgb GOLD;           // 警告 / 未授权
    Rgb BAN_BG;         // PAC 封禁横幅底
    Rgb BAN_EDGE;       // PAC 封禁横幅边
    Rgb BAN_BG_WARN;    // 非 PAC 封禁横幅底
    Rgb BAN_EDGE_WARN;  // 非 PAC 封禁横幅边
    Rgb TREE_SEL;       // 选中行底
    Rgb BTN_BG;
    Rgb BTN_FG;
    Rgb BTN_EDGE;
    Rgb BTN_HOVER;
    const wchar_t* label;   // "深色" / "浅色"
};

const Palette& of(Name n);
const Palette& current();

Name from_string(const std::string& s);
const char* to_string(Name n);
const wchar_t* display(Name n);
// 在 dark / light 之间切
Name flip(Name n);

// 段位徽记色。吃 "S"/"A++"/"精英A+" 这类显示值，未知回落到 TEXT。
Rgb rank_color(const std::string& grade, Name n = Name::Dark);

// ------------------------------------------------------------------ 偏好
//
// ui.json 与 Python 版共用，键名一字不差：
//   {"theme":"dark","bg_image":"","bg_fit":"cover","bg_dim":0,
//    "panel_tint":50,"glass":0}
struct Pref
{
    Name        theme      = Name::Dark;
    std::string bg_image;                 // 背景图绝对路径，空 = 无
    std::string bg_fit     = "cover";     // cover / contain / tile
    int         bg_dim     = 0;           // 0..100 压暗
    int         panel_tint = 50;          // 0..100 面板跟色强度
    int         glass      = 0;           // 0..100 全透明强度
};

std::wstring pref_path();
Pref load_pref();
bool save_pref(const Pref& p);

}  // namespace theme
}  // namespace csbox

#endif  // CSBOX_UITHEME_H
