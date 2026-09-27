// 最小复现：验证 GDI+ 离屏位图的 Clear -> Save 链路。
// 目的只有一个 —— 确认"画上去的东西到底有没有留在位图里"。
#include <windows.h>
#include <gdiplus.h>
#include <stdio.h>
#include <vector>

namespace gd = Gdiplus;

static bool png_clsid(CLSID* out)
{
    UINT num = 0, size = 0;
    if (gd::GetImageEncodersSize(&num, &size) != gd::Ok || !size) return false;
    std::vector<BYTE> buf(size);
    auto* list = reinterpret_cast<gd::ImageCodecInfo*>(buf.data());
    if (gd::GetImageEncoders(num, size, list) != gd::Ok) return false;
    for (UINT i = 0; i < num; ++i)
        if (wcscmp(list[i].MimeType, L"image/png") == 0) { *out = list[i].Clsid; return true; }
    return false;
}

int wmain()
{
    gd::GdiplusStartupInput si;
    ULONG_PTR tok = 0;
    if (gd::GdiplusStartup(&tok, &si, nullptr) != gd::Ok) { wprintf(L"GDI+ 启动失败\n"); return 1; }

    CLSID png{};
    if (!png_clsid(&png)) { wprintf(L"找不到 PNG 编码器\n"); return 1; }
    // 三种像素格式都试一遍，看哪种的 Clear 会"丢"
    const struct { const wchar_t* name; INT fmt; } cases[] = {
        { L"32bppPARGB", PixelFormat32bppPARGB },
        { L"32bppARGB",  PixelFormat32bppARGB  },
        { L"32bppRGB",   PixelFormat32bppRGB   },
    };

    for (const auto& c : cases)
    {
        auto* bmp = new gd::Bitmap(64, 64, c.fmt);
        if (bmp->GetLastStatus() != gd::Ok) { wprintf(L"%ls 建图失败\n", c.name); delete bmp; continue; }

        {
            gd::Graphics g(bmp);
            // 复现主程序的全部 Graphics 设置，逐项排查是哪一项让 Clear 失效
            g.SetSmoothingMode(gd::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(gd::TextRenderingHintClearTypeGridFit);
            g.SetPixelOffsetMode(gd::PixelOffsetModeHalf);
            g.SetCompositingMode(gd::CompositingModeSourceOver);
            g.Clear(gd::Color(255, 255, 0, 0));   // 纯红
            g.Flush(gd::FlushIntentionSync);
        }

        gd::Color px;
        bmp->GetPixel(32, 32, &px);
        wprintf(L"%ls  内存像素=#%02X%02X%02X a=%d", c.name, px.GetR(), px.GetG(), px.GetB(), px.GetA());

        wchar_t path[260];
        swprintf(path, 260, L"D:\\ds\\_shots\\repro_%ls.png", c.name);
        const gd::Status st = bmp->Save(path, &png, nullptr);
        wprintf(L"  Save=%d  -> %ls\n", (int)st, path);

        delete bmp;   // 必须在 GdiplusShutdown 之前
    }

    gd::GdiplusShutdown(tok);
    return 0;
}
