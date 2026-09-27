// pick.exe — sample pixels from a PNG
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <gdiplus.h>
#include <cstdio>
#include <string>

using namespace Gdiplus;
int wmain(int argc, wchar_t** argv) {
    if (argc < 2) { wprintf(L"usage: pick.exe <png> x,y ...\n"); return 1; }
    GdiplusStartupInput si; ULONG_PTR token;
    GdiplusStartup(&token, &si, NULL);
    Bitmap bmp(argv[1]);
    int w = bmp.GetWidth(), h = bmp.GetHeight();
    wprintf(L"%dx%d\n", w, h);
    for (int i = 2; i < argc; ++i) {
        std::wstring s(argv[i]);
        auto c = s.find(L',');
        int x = _wtoi(s.substr(0,c).c_str());
        int y = _wtoi(s.substr(c+1).c_str());
        Color clr;
        bmp.GetPixel(x, y, &clr);
        int Y = (int)(0.299*clr.GetRed() + 0.587*clr.GetGreen() + 0.114*clr.GetBlue());
        wprintf(L"(%4d,%4d) #%02X%02X%02X Y=%3d\n", x, y, clr.GetRed(), clr.GetGreen(), clr.GetBlue(), Y);
    }
    GdiplusShutdown(token);
    return 0;
}