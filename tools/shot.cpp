// ---------------------------------------------------------------------------
//  CS Box C++ · 窗口截图工具（开发自用，不进发行包）
//
//  用法：shot.exe <class> <输出png> [等待毫秒] [pid]
//  没有 pid 时自己把目标进程拉起来，抓完再关掉。
//
//  为什么用 PrintWindow 而不是 BitBlt：主窗是全自绘的，被别的窗口压住时
//  屏幕 DC 上根本不是它的内容，而 PrintWindow 会触发 WM_PRINT 让它自己重画，
//  拿到的始终是"窗口应该长什么样"。
// ---------------------------------------------------------------------------
#include <windows.h>
#include <gdiplus.h>

#include <cstdio>
#include <string>
#include <vector>

#pragma comment(lib, "user32.lib")

using namespace Gdiplus;

static std::wstring ansi(const char* s)
{
    if (!s) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
    return w;
}

static int encode_png(Bitmap* bmp, const std::wstring& path)
{
    CLSID clsid;
    UINT  n = 0, sz = 0;
    if (GetImageEncodersSize(&n, &sz) != Ok || sz == 0) return 1;

    std::vector<BYTE> buf(sz);
    auto* info = reinterpret_cast<ImageCodecInfo*>(buf.data());
    if (GetImageEncoders(n, sz, info) != Ok) return 2;

    for (UINT i = 0; i < n; ++i)
    {
        if (wcscmp(info[i].MimeType, L"image/png") == 0)
        {
            clsid = info[i].Clsid;
            break;
        }
    }
    return bmp->Save(path.c_str(), &clsid, nullptr) == Ok ? 0 : 3;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc < 3)
    {
        fwprintf(stderr, L"用法: shot.exe <进程exe> <输出png> [等待毫秒]\n");
        return 2;
    }

    const std::wstring exe   = argv[1];
    const std::wstring out   = argv[2];
    int wait_ms = (argc > 3) ? _wtoi(argv[3]) : 12000;
    if (wait_ms < 500) wait_ms = 500;

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};

    std::wstring cmdline = L"\"" + exe + L"\"";
    // 第 6 个及以后的参数原样追加到目标命令行。用来给主程序传 --settings
    // 这类调试开关 —— 否则截图工具只能抓到默认主界面，点不了按钮。
    for (int i = 6; i < argc; ++i) { cmdline += L' '; cmdline += argv[i]; }
    std::vector<wchar_t> cmd(cmdline.begin(), cmdline.end());
    cmd.push_back(L'\0');

    // 偶尔会撞上 0xC0000142（STATUS_DLL_INIT_FAILED）—— 系统刚收尾完别的东西
    // 时启动会有这种瞬时失败，重试几次就好。
    BOOL started = FALSE;
    for (int attempt = 0; attempt < 4 && !started; ++attempt)
    {
        if (attempt) Sleep(700);
        started = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE,
                                 0, nullptr, nullptr, &si, &pi);
        if (!started)
            wprintf(L"CreateProcess 第 %d 次失败 err=%lu\n", attempt + 1, GetLastError());
    }
    if (!started)
    {
        wprintf(L"CreateProcess 彻底失败\n");
        return 1;
    }

    wprintf(L"已启动 PID=%lu，等 %d 毫秒…\n", pi.dwProcessId, wait_ms);
    Sleep((DWORD)wait_ms);

    if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0)
    {
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        wprintf(L"进程已退出，exitcode=%lu\n", code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return 1;
    }

    // 必须按 PID 认窗：FindWindowW 拿的是系统里第一个同名窗口，
    // 只要有一个没清干净的旧实例还开着，截到的就是它的主界面，
    // 而不是刚启动的这个进程（表现就是"改了代码截图却毫无变化"）。
    struct FindCtx { DWORD pid; HWND hwnd; };
    FindCtx ctx{ pi.dwProcessId, nullptr };
    auto cb = [](HWND h, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<FindCtx*>(lp);
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == c->pid && IsWindowVisible(h))
        {
            c->hwnd = h;
            return FALSE;
        }
        return TRUE;
    };

    HWND hwnd = nullptr;
    for (int i = 0; i < 40 && !hwnd; ++i)
    {
        EnumWindows(cb, reinterpret_cast<LPARAM>(&ctx));
        hwnd = ctx.hwnd;
        if (!hwnd) Sleep(250);
    }
    if (!hwnd)
    {
        wprintf(L"没找到 PID=%lu 的窗口\n", pi.dwProcessId);
        TerminateProcess(pi.hProcess, 0);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return 1;
    }
    wprintf(L"窗口属于 PID=%lu\n", pi.dwProcessId);

    RECT rc{};
    GetWindowRect(hwnd, &rc);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    wprintf(L"窗口 %d x %d\n", w, h);

    GdiplusStartupInput gin;
    ULONG_PTR tok = 0;
    GdiplusStartup(&tok, &gin, nullptr);

    HDC screen = GetDC(nullptr);
    HDC mem    = CreateCompatibleDC(screen);
    HBITMAP hb = CreateCompatibleBitmap(screen, w, h);
    HGDIOBJ old = SelectObject(mem, hb);

    SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    UpdateWindow(hwnd);
    RedrawWindow(hwnd, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);

    BOOL ok = PrintWindow(hwnd, mem, PW_RENDERFULLCONTENT);
    wprintf(L"PrintWindow = %d\n", ok);

    // 可选裁剪 + 整数放大，用来盯顶栏那几十个像素的细节
    int cx = 0, cy = 0, cw = w, ch = h, scale = 1;
    if (argc > 5)
    {
        swscanf_s(argv[4], L"%d,%d,%d,%d", &cx, &cy, &cw, &ch);
        scale = _wtoi(argv[5]);
        if (scale < 1) scale = 1;
        if (scale > 8) scale = 8;
        if (cx < 0) cx = 0;
        if (cy < 0) cy = 0;
        if (cx + cw > w) cw = w - cx;
        if (cy + ch > h) ch = h - cy;
        wprintf(L"裁剪 %d,%d %dx%d 放大 %d 倍\n", cx, cy, cw, ch, scale);
    }

    int rc2 = 0;
    {
        // Bitmap 必须在 GdiplusShutdown 之前析构，否则会去访问已经卸掉的 GDI+
        Bitmap bmp(hb, nullptr);
        if (scale > 1)
        {
            Bitmap out_bmp(cw * scale, ch * scale, PixelFormat32bppARGB);
            Graphics og(&out_bmp);
            og.SetInterpolationMode(InterpolationModeNearestNeighbor);
            og.SetPixelOffsetMode(PixelOffsetModeHalf);
            og.DrawImage(&bmp, Rect(0, 0, cw * scale, ch * scale),
                         cx, cy, cw, ch, UnitPixel);
            rc2 = encode_png(&out_bmp, out);
        }
        else if (cw != w || ch != h)
        {
            Bitmap out_bmp(cw, ch, PixelFormat32bppARGB);
            Graphics og(&out_bmp);
            og.DrawImage(&bmp, Rect(0, 0, cw, ch), cx, cy, cw, ch, UnitPixel);
            rc2 = encode_png(&out_bmp, out);
        }
        else
        {
            rc2 = encode_png(&bmp, out);
        }
    }
    wprintf(L"存图 %s -> %d\n", out.c_str(), rc2);

    SelectObject(mem, old);
    DeleteObject(hb);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);

    GdiplusShutdown(tok);

    TerminateProcess(pi.hProcess, 0);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return rc2;
}
