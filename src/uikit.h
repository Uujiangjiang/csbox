// ---------------------------------------------------------------------------
//  CS Box C++ · GDI+ 绘制工具箱
//
//  只做四件事：初始化 GDI+、给一张离屏位图当画布、画矩形/圆角/文字、
//  以及把背景图按 cover/contain/tile 铺上去。
//
//  所有绘制都走离屏 + 一次贴图，避免闪烁；窗口本身要「全透明」时由 app.cpp
//  走 WS_EX_LAYERED，这里不掺和窗口层的事。
// ---------------------------------------------------------------------------
#ifndef CSBOX_UIKIT_H
#define CSBOX_UIKIT_H

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include <string>

#include "uitheme.h"

namespace csbox {
namespace ui {

namespace gd = Gdiplus;

// 进程级初始化，必须在任何 GDI+ 调用之前。失败会落日志并返回 false。
bool gdiplus_init();
void gdiplus_shutdown();

// 0x00RRGGBB + 可选 alpha -> GDI+ 颜色
inline gd::Color rgb(Rgb c, BYTE a = 255)
{
    return gd::Color(a, (BYTE)((c >> 16) & 0xFF), (BYTE)((c >> 8) & 0xFF), (BYTE)(c & 0xFF));
}

// 保存变换和裁剪状态，离开作用域后恢复。
class GraphicsStateGuard
{
public:
    explicit GraphicsStateGuard(gd::Graphics& g) : g_(g), state_(g.Save()) {}
    ~GraphicsStateGuard() { g_.Restore(state_); }
    GraphicsStateGuard(const GraphicsStateGuard&) = delete;
    GraphicsStateGuard& operator=(const GraphicsStateGuard&) = delete;
private:
    gd::Graphics& g_;
    gd::GraphicsState state_;
};

// ------------------------------------------------------------------ 字体

// 按像素高取字体；同参数只建一次。中文字体固定 Microsoft YaHei UI。
gd::Font* font(int px, bool bold = false);
// 等宽字体，给数字列用
gd::Font* mono(int px, bool bold = false);

// ------------------------------------------------------------------ 画布

class Canvas
{
public:
    Canvas();
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    // 尺寸变了就重建位图；相同尺寸复用
    bool ensure(int w, int h);
    void reset();

    bool ok() const { return bmp_ != nullptr; }
    int  width()  const { return w_; }
    int  height() const { return h_; }

    // 画布位图本体。调用方的 Graphics 必须在 blit 前结束生命周期。
    gd::Bitmap* raw() const { return bmp_; }

    // 贴到窗口 DC。target 的 (0,0) 就是画布左上角。
    void blit(HDC dc);

private:
    gd::Bitmap* bmp_ = nullptr;
    int w_ = 0, h_ = 0;
};

// ------------------------------------------------------------------ 原语

void fill_rect (gd::Graphics& g, const RECT& r, Rgb c);
void fill_round(gd::Graphics& g, const RECT& r, int radius, Rgb c);
void stroke_round(gd::Graphics& g, const RECT& r, int radius, Rgb c, float width = 1.0f);
void vline(gd::Graphics& g, int x, int y0, int y1, Rgb c);
void hline(gd::Graphics& g, int x0, int x1, int y, Rgb c);

enum Align { A_LEFT = 0, A_CENTER = 1, A_RIGHT = 2 };

// 在 r 里画一行字，垂直居中。clip=true 时超出 r 的部分会被裁掉。
void text(gd::Graphics& g, const std::wstring& s, const RECT& r, Rgb c,
          int px, bool bold = false, Align align = A_LEFT, bool clip = true,
          bool use_mono = false);

int text_width(gd::Graphics& g, const std::wstring& s, int px, bool bold = false,
               bool use_mono = false);

// ------------------------------------------------------------------ 背景图

// 背景图缓存。load 失败返回 false，调用方应把偏好里的路径清掉，免得每帧重试。
bool bg_load(const std::wstring& path, gd::Bitmap** out);
void bg_free(gd::Bitmap* bmp);

// 把图铺到 (0,0,w,h)。fit 取 cover / contain / tile。
// dim 是 0..100 的压暗强度。图不合法时用 bg 色填满。
void bg_draw(gd::Graphics& g, gd::Bitmap* bmp, int w, int h,
             const std::string& fit, int dim, Rgb bg);

// 取背景图上某矩形区域的平均色 —— 面板跟色要用
Rgb bg_avg(gd::Bitmap* bmp, const RECT& at, int w, int h,
           const std::string& fit, Rgb fallback);

// 把 base 朝 avg 混合 k（0..1），带亮度护栏，防止亮图吃掉白字
Rgb blend_safe(Rgb base, Rgb avg, double k);

}  // namespace ui
}  // namespace csbox

#endif  // CSBOX_UIKIT_H
