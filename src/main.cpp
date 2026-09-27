// Application owns the UI and releases every GDI+ object before shutdown.
#include "app.h"

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show)
{
    csbox::ui::App app;
    if (!app.init(inst, show))
    {
        MessageBoxW(nullptr, L"CS Box 启动失败，详情见日志目录。",
                    L"CS Box", MB_ICONERROR | MB_OK);
        return 1;
    }
    return app.run();
}
