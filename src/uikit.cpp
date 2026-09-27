// ---------------------------------------------------------------------------
//  CS Box C++ · GDI+ 绘制工具箱
// ---------------------------------------------------------------------------
#include "uikit.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

#include "base.h"

namespace csbox {
namespace ui {

// GDI+ 的 REAL 在 Gdiplus 命名空间里，本文件几乎每个函数都要用
using REAL = Gdiplus::REAL;

namespace {

ULONG_PTR g_token = 0;
bool      g_ready = false;

// 字体按 (像素高, 加粗, 等宽) 缓存，省掉每帧新建 HFONT 的开销
struct FontKey
{
    int  px;
    bool bold;
    bool mono;
    bool operator<(const FontKey& o) const
    {
        if (px != o.px) return px < o.px;
        if (bold != o.bold) return bold < o.bold;
        return mono < o.mono;
    }
};

std::map<FontKey, gd::Font*>& font_cache()
{
    static std::map<FontKey, gd::Font*> cache;
    return cache;
}

std::map<FontKey, gd::FontFamily*>& family_cache()
{
    static std::map<FontKey, gd::FontFamily*> cache;
    return cache;
}

// 取或建一个字体族。中文字体用 Microsoft YaHei UI，数字列用 Consolas。
gd::FontFamily* family(int px, bool bold, bool mono)
{
    (void)px;
    (void)bold;
    FontKey k{ 0, false, mono };
    auto it = family_cache().find(k);
    if (it != family_cache().end()) return it->second;

    const wchar_t* name = mono ? L"Consolas" : L"Microsoft YaHei UI";
    gd::FontFamily* fam = new gd::FontFamily(name);
    if (fam->GetLastStatus() != gd::Ok)
    {
        delete fam;
        fam = new gd::FontFamily(L"Segoe UI");       // 兜底
    }
    family_cache()[k] = fam;
    return fam;
}

BYTE chan(Rgb c, int shift)
{
    return (BYTE)((c >> shift) & 0xFF);
}

double luma_of(Rgb c)
{
    // 与 Python 版 _luma 一致：加权亮度
    return 0.299 * chan(c, 16) + 0.587 * chan(c, 8) + 0.114 * chan(c, 0);
}

}  // namespace

// ------------------------------------------------------------------ 初始化

bool gdiplus_init()
{
    if (g_ready) return true;
    gd::GdiplusStartupInput in;
    Gdiplus::Status st = gd::GdiplusStartup(&g_token, &in, nullptr);
    if (st != gd::Ok)
    {
        LOGE("GdiplusStartup 失败：status=%d", (int)st);
        return false;
    }
    g_ready = true;
    return true;
}

void gdiplus_shutdown()
{
    for (auto& kv : font_cache())   delete kv.second;
    for (auto& kv : family_cache()) delete kv.second;
    font_cache().clear();
    family_cache().clear();

    if (g_ready)
    {
        gd::GdiplusShutdown(g_token);
        g_ready = false;
        g_token = 0;
    }
}

// ------------------------------------------------------------------ 字体

gd::Font* font(int px, bool bold)
{
    FontKey k{ px, bold, false };
    auto it = font_cache().find(k);
    if (it != font_cache().end()) return it->second;

    gd::Font* f = new gd::Font(family(px, bold, false),
                               (REAL)px,
                               bold ? gd::FontStyleBold : gd::FontStyleRegular,
                               gd::UnitPixel);
    if (f->GetLastStatus() != gd::Ok)
    {
        delete f;
        f = new gd::Font(L"Segoe UI", (REAL)px, gd::FontStyleRegular, gd::UnitPixel);
    }
    font_cache()[k] = f;
    return f;
}

gd::Font* mono(int px, bool bold)
{
    FontKey k{ px, bold, true };
    auto it = font_cache().find(k);
    if (it != font_cache().end()) return it->second;

    gd::Font* f = new gd::Font(family(px, bold, true),
                               (REAL)px,
                               bold ? gd::FontStyleBold : gd::FontStyleRegular,
                               gd::UnitPixel);
    if (f->GetLastStatus() != gd::Ok)
    {
        delete f;
        f = font(px, bold);
    }
    font_cache()[k] = f;
    return f;
}

// ------------------------------------------------------------------ 画布

Canvas::Canvas() {}

Canvas::~Canvas()
{
    reset();
}

void Canvas::reset()
{
    delete bmp_;
    bmp_ = nullptr;
    w_ = h_ = 0;
}

bool Canvas::ensure(int w, int h)
{
    if (w <= 0 || h <= 0) return false;
    if (bmp_ && w == w_ && h == h_) return true;

    reset();
    // PARGB：预乘 alpha，分层窗口下才不会被画成黑边
    bmp_ = new gd::Bitmap(w, h, PixelFormat32bppPARGB);
    if (bmp_->GetLastStatus() != gd::Ok)
    {
        reset();
        return false;
    }
    w_ = w;
    h_ = h;
    return true;
}

void Canvas::blit(HDC dc)
{
    if (!bmp_ || w_ <= 0 || h_ <= 0) return;
    gd::Graphics target(dc);
    target.SetCompositingMode(gd::CompositingModeSourceCopy);
    target.SetInterpolationMode(gd::InterpolationModeNearestNeighbor);
    target.DrawImage(bmp_, gd::Rect(0, 0, w_, h_), 0, 0, w_, h_, gd::UnitPixel);
}

bool Canvas::probe(int x, int y, gd::Color* out) const
{
    if (!bmp_ || !out) return false;
    if (x < 0 || y < 0 || x >= w_ || y >= h_) return false;
    return bmp_->GetPixel(x, y, out) == gd::Ok;
}

bool Canvas::save_png(const wchar_t* path)
{
    if (!bmp_ || !path) return false;

    // GDI+ 不导出 PNG 编码器的 CLSID 常量，只能按 MIME 从编码器表里翻。
    UINT num = 0, size = 0;
    if (gd::GetImageEncodersSize(&num, &size) != gd::Ok || size == 0) return false;

    std::vector<BYTE> buf(size);
    auto* list = reinterpret_cast<gd::ImageCodecInfo*>(buf.data());
    if (gd::GetImageEncoders(num, size, list) != gd::Ok) return false;

    CLSID png{};
    bool found = false;
    for (UINT i = 0; i < num; ++i)
    {
        if (wcscmp(list[i].MimeType, L"image/png") == 0)
        {
            png = list[i].Clsid;
            found = true;
            break;
        }
    }
    if (!found) return false;
    return bmp_->Save(path, &png, nullptr) == gd::Ok;
}

// ------------------------------------------------------------------ 原语

void fill_rect(gd::Graphics& g, const RECT& r, Rgb c)
{
    gd::SolidBrush br(rgb(c));
    g.FillRectangle(&br, gd::Rect(r.left, r.top, r.right - r.left, r.bottom - r.top));
}

void fill_round(gd::Graphics& g, const RECT& r, int radius, Rgb c)
{
    gd::SolidBrush br(rgb(c));
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return;
    if (radius <= 0)
    {
        g.FillRectangle(&br, gd::Rect(r.left, r.top, w, h));
        return;
    }
    gd::GraphicsPath path;
    int d = std::min(radius * 2, std::min(w, h));
    path.AddArc(r.left, r.top, d, d, 180.0f, 90.0f);
    path.AddArc(r.right - d, r.top, d, d, 270.0f, 90.0f);
    path.AddArc(r.right - d, r.bottom - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.left, r.bottom - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
    g.FillPath(&br, &path);
}

void stroke_round(gd::Graphics& g, const RECT& r, int radius, Rgb c, float width)
{
    gd::Pen pen(rgb(c), width);
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return;
    // 描边要落在矩形里侧，否则右/下边会被裁掉
    gd::RectF rf((REAL)r.left + width / 2, (REAL)r.top + width / 2,
                 (REAL)w - width, (REAL)h - width);
    if (radius <= 0)
    {
        g.DrawRectangle(&pen, rf.X, rf.Y, rf.Width, rf.Height);
        return;
    }
    gd::GraphicsPath path;
    REAL d = (REAL)std::min(radius * 2, std::min(w, h));
    path.AddArc(rf.X, rf.Y, d, d, 180.0f, 90.0f);
    path.AddArc(rf.X + rf.Width - d, rf.Y, d, d, 270.0f, 90.0f);
    path.AddArc(rf.X + rf.Width - d, rf.Y + rf.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(rf.X, rf.Y + rf.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
    g.DrawPath(&pen, &path);
}

void vline(gd::Graphics& g, int x, int y0, int y1, Rgb c)
{
    gd::Pen pen(rgb(c), 1.0f);
    g.DrawLine(&pen, x, y0, x, y1);
}

void hline(gd::Graphics& g, int x0, int x1, int y, Rgb c)
{
    gd::Pen pen(rgb(c), 1.0f);
    g.DrawLine(&pen, x0, y, x1, y);
}

namespace {

void draw_run(gd::Graphics& g, const std::wstring& s, const gd::RectF& box,
              Rgb c, int px, bool bold, Align align, bool mono_font,
              gd::StringFormat& fmt)
{
    gd::SolidBrush br(rgb(c));
    if (mono_font)
    {
        gd::Font* f = mono(px, bold);
        g.DrawString(s.c_str(), -1, f, box, &fmt, &br);
    }
    else
    {
        gd::Font* f = font(px, bold);
        g.DrawString(s.c_str(), -1, f, box, &fmt, &br);
    }
}

}  // namespace

void text(gd::Graphics& g, const std::wstring& s, const RECT& r, Rgb c,
          int px, bool bold, Align align, bool clip, bool use_mono)
{
    if (s.empty()) return;

    gd::StringFormat fmt;
    fmt.SetFormatFlags(gd::StringFormatFlagsNoWrap);
    fmt.SetTrimming(clip ? gd::StringTrimmingEllipsisCharacter : gd::StringTrimmingNone);
    if (align == A_CENTER)
    {
        fmt.SetAlignment(gd::StringAlignmentCenter);
        fmt.SetLineAlignment(gd::StringAlignmentCenter);
    }
    else if (align == A_RIGHT)
    {
        fmt.SetAlignment(gd::StringAlignmentFar);
        fmt.SetLineAlignment(gd::StringAlignmentCenter);
    }
    else
    {
        fmt.SetAlignment(gd::StringAlignmentNear);
        fmt.SetLineAlignment(gd::StringAlignmentCenter);
    }

    gd::RectF box((REAL)r.left, (REAL)r.top,
                  (REAL)(r.right - r.left), (REAL)(r.bottom - r.top));

    if (!clip)
    {
        draw_run(g, s, box, c, px, bold, align, use_mono, fmt);
        return;
    }

    gd::GraphicsState st = g.SetClip(
        gd::Rect(r.left, r.top, r.right - r.left, r.bottom - r.top));
    draw_run(g, s, box, c, px, bold, align, use_mono, fmt);
    g.Restore(st);
}

int text_width(gd::Graphics& g, const std::wstring& s, int px, bool bold, bool use_mono)
{
    if (s.empty()) return 0;
    gd::Font* f = use_mono ? mono(px, bold) : font(px, bold);
    gd::RectF box;
    g.MeasureString(s.c_str(), -1, f, gd::PointF(0, 0), &box);
    return (int)std::ceil(box.Width);
}

// ------------------------------------------------------------------ 背景图

bool bg_load(const std::wstring& path, gd::Bitmap** out)
{
    *out = nullptr;
    if (path.empty()) return false;

    gd::Bitmap* b = gd::Bitmap::FromFile(path.c_str(), FALSE);
    if (!b || b->GetLastStatus() != gd::Ok)
    {
        delete b;
        return false;
    }
    if (b->GetWidth() == 0 || b->GetHeight() == 0)
    {
        delete b;
        return false;
    }
    *out = b;
    return true;
}

void bg_free(gd::Bitmap* bmp)
{
    delete bmp;
}

namespace {

// 算出把图放到 w x h 里的目标矩形
gd::Rect fit_rect(int iw, int ih, int w, int h, bool cover)
{
    if (iw <= 0 || ih <= 0) return gd::Rect(0, 0, w, h);
    double sx = (double)w / iw, sy = (double)h / ih;
    double s = cover ? std::max(sx, sy) : std::min(sx, sy);
    int tw = std::max(1, (int)std::lround(iw * s));
    int th = std::max(1, (int)std::lround(ih * s));
    return gd::Rect((w - tw) / 2, (h - th) / 2, tw, th);
}

}  // namespace

void bg_draw(gd::Graphics& g, gd::Bitmap* bmp, int w, int h,
             const std::string& fit, int dim, Rgb bg)
{
    fill_rect(g, RECT{ 0, 0, w, h }, bg);
    if (!bmp || w <= 0 || h <= 0) return;

    int iw = (int)bmp->GetWidth(), ih = (int)bmp->GetHeight();

    if (fit == "tile")
    {
        gd::TextureBrush tb(bmp, gd::WrapModeTile);
        g.FillRectangle(&tb, gd::Rect(0, 0, w, h));
    }
    else
    {
        gd::Rect d = fit_rect(iw, ih, w, h, fit != "contain");
        g.SetInterpolationMode(gd::InterpolationModeHighQualityBicubic);
        g.DrawImage(bmp, d, 0, 0, iw, ih, gd::UnitPixel);
    }

    if (dim > 0)
    {
        int a = (int)(255.0 * (dim > 100 ? 100 : dim) / 100.0);
        gd::SolidBrush veil(gd::Color((BYTE)a, 0, 0, 0));
        g.FillRectangle(&veil, gd::Rect(0, 0, w, h));
    }
}

Rgb bg_avg(gd::Bitmap* bmp, const RECT& at, int w, int h,
           const std::string& fit, Rgb fallback)
{
    if (!bmp || w <= 0 || h <= 0) return fallback;

    int iw = (int)bmp->GetWidth(), ih = (int)bmp->GetHeight();
    if (iw <= 0 || ih <= 0) return fallback;

    // 把窗口坐标映射回图片坐标；tile 模式下原点就是原点
    double ox = 0, oy = 0;
    if (fit != "tile")
    {
        gd::Rect d = fit_rect(iw, ih, w, h, fit != "contain");
        if (d.Width <= 0 || d.Height <= 0) return fallback;
        ox = (double)d.X;
        oy = (double)d.Y;
        double s = (double)d.Width / iw;
        double sx = ((double)at.left - ox) / s;
        double sy = ((double)at.top - oy) / s;
        double sw = (double)(at.right - at.left) / s;
        double sh = (double)(at.bottom - at.top) / s;

        // 越界就直接给底色，别拿糊掉的边缘去染色
        if (sx >= iw || sy >= ih || sx + sw <= 0 || sy + sh <= 0) return fallback;

        int x0 = (int)std::max(0.0, sx), y0 = (int)std::max(0.0, sy);
        int x1 = (int)std::min<double>(iw, sx + sw), y1 = (int)std::min<double>(ih, sy + sh);
        if (x1 <= x0 || y1 <= y0) return fallback;

        // 跳采，别逐像素扫
        int step = std::max(8, std::min(x1 - x0, y1 - y0) / 10);
        double r = 0, gg = 0, b = 0;
        int n = 0;
        for (int yy = y0; yy < y1; yy += step)
        {
            for (int xx = x0; xx < x1; xx += step)
            {
                gd::Color px;
                if (bmp->GetPixel(xx, yy, &px) != gd::Ok) continue;
                r += px.GetRed(); gg += px.GetGreen(); b += px.GetBlue(); ++n;
            }
        }
        if (n == 0) return fallback;
        return ((Rgb)(r / n) << 16) | ((Rgb)(gg / n) << 8) | (Rgb)(b / n);
    }

    // tile：采样窗口区域，按图片尺寸取模
    int step = std::max(8, (int)std::min(at.right - at.left,
                                         at.bottom - at.top) / 10);
    double r = 0, gg = 0, b = 0;
    int n = 0;
    for (int yy = at.top; yy < at.bottom; yy += step)
    {
        for (int xx = at.left; xx < at.right; xx += step)
        {
            int px = ((xx % iw) + iw) % iw;
            int py = ((yy % ih) + ih) % ih;
            gd::Color c;
            if (bmp->GetPixel(px, py, &c) != gd::Ok) continue;
            r += c.GetRed(); gg += c.GetGreen(); b += c.GetBlue(); ++n;
        }
    }
    if (n == 0) return fallback;
    return ((Rgb)(r / n) << 16) | ((Rgb)(gg / n) << 8) | (Rgb)(b / n);
}

Rgb blend_safe(Rgb base, Rgb avg, double k)
{
    if (k <= 0) return base;
    if (k > 1) k = 1;

    double y_base = luma_of(base);
    double y_avg  = luma_of(avg);

    // 护栏：混出来的亮度不能越界，否则深色主题下的白字会被亮图吃掉。
    // 跟 Python 版 _tint_safe 同一个阈值，两版看上去才一致。
    if (std::fabs(y_avg - y_base) > 0.5)
    {
        double limit = (y_base < 128) ? 118.0 : 138.0;
        double y_mix = y_base + (y_avg - y_base) * k;
        if (y_base < 128)
        {
            if (y_mix > limit) k = std::min(k, (limit - y_base) / (y_avg - y_base));
        }
        else
        {
            if (y_mix < limit) k = std::min(k, (limit - y_base) / (y_avg - y_base));
        }
        if (k < 0) k = 0;
    }

    auto mix = [&](int shift) -> Rgb {
        double b = chan(base, shift), a = chan(avg, shift);
        double v = b + (a - b) * k;
        if (v < 0) v = 0;
        if (v > 255) v = 255;
        return (Rgb)std::lround(v);
    };
    return (mix(16) << 16) | (mix(8) << 8) | mix(0);
}

}  // namespace ui
}  // namespace csbox
