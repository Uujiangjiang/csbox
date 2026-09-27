// ---------------------------------------------------------------------------
//  pixdiff.exe —— 比较两张 PNG 的像素差异，用来客观判定"界面确实变了"
//
//  用法: pixdiff.exe <a.png> <b.png> [x0,y0,x1,y1]
//
//  截图工具只能证明"进程没崩"，证明不了"画的是设置面板"。逐像素比一比
//  才有结论：差异像素数接近 0 就说明 --settings 根本没换视图。
// ---------------------------------------------------------------------------
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace Gdiplus;

static std::wstring widen(const char* s)
{
    if (!s) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    return w;
}

// 两像素的曼哈顿距离超过阈值才算"不同"，免得抗锯齿噪点把结论搅浑。
static int dist(const Color& a, const Color& b)
{
    return abs((int)a.GetR() - (int)b.GetR())
         + abs((int)a.GetG() - (int)b.GetG())
         + abs((int)a.GetB() - (int)b.GetB());
}

int wmain(int argc, wchar_t** argv)
{
    if (argc < 3)
    {
        fwprintf(stderr, L"用法: pixdiff.exe <a.png> <b.png> [x0,y0,x1,y1]\n");
        fwprintf(stderr, L"      pixdiff.exe <a.png> -sample  单图网格采样\n");
        return 2;
    }

    // 单图采样模式：只给一个文件加 -sample，直接读像素点。
    // 亮度均值会被"差异很少但很显眼"的情况骗过去，采样点是硬证据。
    const bool sample = (std::wstring(argv[2]) == L"-sample");

    GdiplusStartupInput si;
    ULONG_PTR tok = 0;
    if (GdiplusStartup(&tok, &si, nullptr) != Ok)
    {
        fwprintf(stderr, L"GDI+ 初始化失败\n");
        return 1;
    }

    if (sample)
    {
        // Bitmap 必须在 GdiplusShutdown 之前析构，不然进程以 0xC0000005 收场。
        // 所以图片对象关在自己的作用域里，shutdown 留在外面。
        {
            Bitmap a(argv[1]);
            if (a.GetLastStatus() != Ok) { fwprintf(stderr, L"读图失败\n"); }
            else
            {
                const int W = (int)a.GetWidth(), H = (int)a.GetHeight();
                wprintf(L"图像      %dx%d\n", W, H);
                for (int i = 1; i <= 5; ++i)
                    for (int j = 1; j <= 5; ++j)
                    {
                        Color c;
                        a.GetPixel(W * i / 6, H * j / 6, &c);
                        wprintf(L"  (%4d,%4d) #%02X%02X%02X  a=%3d  Y=%3d\n",
                                W * i / 6, H * j / 6, c.GetR(), c.GetG(), c.GetB(), c.GetA(),
                                (c.GetR() * 299 + c.GetG() * 587 + c.GetB() * 114) / 1000);
                    }
            }
        }
        GdiplusShutdown(tok);
        return 0;
    }

    int rc = 0;
    {
        Bitmap a(argv[1]);
        Bitmap b(argv[2]);
        if (a.GetLastStatus() != Ok || b.GetLastStatus() != Ok)
        {
            fwprintf(stderr, L"读图失败: a=%d b=%d\n", (int)a.GetLastStatus(),
                     (int)b.GetLastStatus());
            rc = 1;
        }
        else if (a.GetWidth() != b.GetWidth() || a.GetHeight() != b.GetHeight())
        {
            wprintf(L"尺寸不同: %ux%u vs %ux%u\n", a.GetWidth(), a.GetHeight(),
                    b.GetWidth(), b.GetHeight());
            rc = 1;
        }
        else
        {
            const int W = (int)a.GetWidth(), H = (int)a.GetHeight();
            int x0 = 0, y0 = 0, x1 = W, y1 = H;
            if (argc > 3)
                swscanf_s(argv[3], L"%d,%d,%d,%d", &x0, &y0, &x1, &y1);

            Rect box(x0, y0, x1 - x0, y1 - y0);
            BitmapData da{}, db{};
            if (a.LockBits(&box, ImageLockModeRead, PixelFormat32bppARGB, &da) != Ok ||
                b.LockBits(&box, ImageLockModeRead, PixelFormat32bppARGB, &db) != Ok)
            {
                fwprintf(stderr, L"LockBits 失败\n");
                rc = 1;
            }
            else
            {
                long long diff = 0, total = 0;
                int minx = W, miny = H, maxx = -1, maxy = -1;
                long long lum_a = 0, lum_b = 0;

                for (int y = 0; y < box.Height; ++y)
                {
                    const BYTE* pa = (const BYTE*)da.Scan0 + (size_t)y * da.Stride;
                    const BYTE* pb = (const BYTE*)db.Scan0 + (size_t)y * db.Stride;
                    for (int x = 0; x < box.Width; ++x)
                    {
                        Color ca(pa[x * 4 + 3], pa[x * 4 + 2], pa[x * 4 + 1], pa[x * 4 + 0]);
                        Color cb(pb[x * 4 + 3], pb[x * 4 + 2], pb[x * 4 + 1], pb[x * 4 + 0]);
                        ++total;
                        lum_a += (ca.GetR() * 299 + ca.GetG() * 587 + ca.GetB() * 114) / 1000;
                        lum_b += (cb.GetR() * 299 + cb.GetG() * 587 + cb.GetB() * 114) / 1000;
                        if (dist(ca, cb) > 24)
                        {
                            ++diff;
                            if (x < minx) minx = x;
                            if (y < miny) miny = y;
                            if (x > maxx) maxx = x;
                            if (y > maxy) maxy = y;
                        }
                    }
                }

                a.UnlockBits(&da);
                b.UnlockBits(&db);

                wprintf(L"区域      %d,%d - %d,%d\n", x0, y0, x1, y1);
                wprintf(L"像素总数  %lld\n", total);
                // 平均亮度是判断"遮罩到底画没画"最直接的指标 ——
                // 差异像素数会被背景图干扰，亮度差不会。
                wprintf(L"平均亮度  a=%.1f  b=%.1f  差=%.1f\n",
                        total ? (double)lum_a / (double)total : 0.0,
                        total ? (double)lum_b / (double)total : 0.0,
                        total ? ((double)lum_b - (double)lum_a) / (double)total : 0.0);
                wprintf(L"差异像素  %lld  (%.2f%%)\n", diff,
                        total ? 100.0 * (double)diff / (double)total : 0.0);
                if (maxx >= 0)
                    wprintf(L"差异范围  x %d..%d   y %d..%d\n", minx, maxx, miny, maxy);
                else
                    wprintf(L"差异范围  (无)\n");

                // 差异少于 0.5% 基本等于"没换视图"。
                const double pct = total ? 100.0 * (double)diff / (double)total : 0.0;
                wprintf(L"结论      %s\n", pct < 0.5 ? L"两图几乎相同" : L"两图明显不同");
            }
        }
    }

    GdiplusShutdown(tok);
    return rc;
}
