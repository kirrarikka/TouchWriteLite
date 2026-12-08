#include "app.h"

#include <shellapi.h>

namespace {
std::wstring DefaultOutputPath(const wchar_t* suffix) {
    wchar_t temp[MAX_PATH]{};
    DWORD length = GetTempPathW(MAX_PATH, temp);
    std::wstring path = length ? std::wstring(temp, length) : GetModuleDirectory() + L"\\";
    return path + suffix;
}

void ShowError(const std::wstring& text) {
    MessageBoxW(nullptr, text.c_str(), kAppName, MB_OK | MB_ICONERROR);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring command = argc > 1 ? argv[1] : L"";
    if (argv) LocalFree(argv);

    if (command == L"--diag" || command == L"--selftest") {
        std::wstring path;
        argc = 0;
        argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv) {
            if (argc > 2 && argv[2][0]) path = argv[2];
            LocalFree(argv);
        }
        if (path.empty()) path = DefaultOutputPath(command == L"--diag" ? L"TouchWriteLite-diag.txt" : L"TouchWriteLite-selftest.txt");
        std::wstring error;
        bool ok = command == L"--diag" ? App::RunDiagnostics(path, &error) : App::RunSelfTest(path, &error);
        if (!ok) ShowError(error);
        return ok ? 0 : 2;
    }

    if (command == L"--quit") {
        HWND existing = FindWindowW(kAppClass, nullptr);
        if (existing) PostMessageW(existing, WM_CLOSE, 0, 0);
        return 0;
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, kMutexName);
    if (!mutex) {
        ShowError(L"无法创建程序互斥量：" + FormatError(GetLastError()));
        return 1;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        return 0;
    }

    App app(instance);
    int result = app.Run();
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return result;
}
