// ---------------------------------------------------------------------------
//  CS Box C++ 版 · 入口
// ---------------------------------------------------------------------------
#include <windows.h>

#include "app.h"
#include "base.h"
#include "uikit.h"

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show)
{
    csbox::ui::App app;

    if (!app.init(inst, show))
    {
        MessageBoxW(nullptr, L"CS Box 启动失败，详情见日志目录。",
                    L"CS Box", MB_ICONERROR | MB_OK);
        csbox::ui::gdiplus_shutdown();
        return 1;
    }

    int rc = app.run();
    csbox::ui::gdiplus_shutdown();
    return rc;
}
