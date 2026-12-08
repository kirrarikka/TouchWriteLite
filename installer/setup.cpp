#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objbase.h>

#include <algorithm>
#include <cwchar>
#include <string>
#include <vector>

#include "setup_resource.h"

namespace {

constexpr wchar_t kAppName[] = L"TouchWrite Lite";
constexpr wchar_t kVersion[] = L"1.0.0";
constexpr wchar_t kAppExeName[] = L"TouchWriteLite.exe";
constexpr wchar_t kUninstallerName[] = L"Uninstall.exe";
constexpr wchar_t kReadmeName[] = L"README.md";
constexpr wchar_t kLicenseName[] = L"LICENSE";
constexpr wchar_t kUninstallKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\TouchWriteLite";
constexpr wchar_t kAppPathsKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\TouchWriteLite.exe";
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"TouchWriteLite";
constexpr wchar_t kSettingsKey[] = L"Software\\TouchWriteLite";

struct InstallOptions {
    bool silent{};
    bool quiet{};
    bool uninstall{};
    bool noShortcuts{};
    bool noLaunch{};
    bool desktopShortcut{true};
    bool launchAfter{true};
    std::wstring installDir;
};

struct InstallerDialogState {
    InstallOptions* options{};
    bool installed{};
    bool busy{};
    HFONT titleFont{};
};

std::wstring Quote(const std::wstring& value) {
    return L"\"" + value + L"\"";
}

std::wstring JoinPath(const std::wstring& left, const std::wstring& right) {
    if (left.empty()) return right;
    if (right.empty()) return left;
    const wchar_t last = left.back();
    if (last == L'\\' || last == L'/') return left + right;
    return left + L"\\" + right;
}

std::wstring ParentDirectory(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    if (slash == 0) return path.substr(0, 1);
    return path.substr(0, slash);
}

std::wstring FileName(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring GetModulePath() {
    std::vector<wchar_t> buffer(1024);
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) return {};
        if (length < buffer.size()) return std::wstring(buffer.data(), length);
        if (buffer.size() >= 32768) return {};
        buffer.resize(buffer.size() * 2);
    }
}

std::wstring GetModuleDirectory() {
    return ParentDirectory(GetModulePath());
}

std::wstring KnownFolder(REFKNOWNFOLDERID folderId) {
    PWSTR raw = nullptr;
    if (FAILED(SHGetKnownFolderPath(folderId, KF_FLAG_DEFAULT, nullptr, &raw)) || !raw) {
        if (raw) CoTaskMemFree(raw);
        return {};
    }
    std::wstring result(raw);
    CoTaskMemFree(raw);
    return result;
}

std::wstring DefaultInstallDirectory() {
    std::wstring localAppData = KnownFolder(FOLDERID_LocalAppData);
    if (localAppData.empty()) {
        wchar_t buffer[MAX_PATH]{};
        const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, MAX_PATH);
        if (length > 0 && length < MAX_PATH) localAppData.assign(buffer, length);
    }
    if (localAppData.empty()) {
        wchar_t temp[MAX_PATH]{};
        const DWORD length = GetTempPathW(MAX_PATH, temp);
        if (length > 0 && length < MAX_PATH) localAppData.assign(temp, length);
    }
    return JoinPath(JoinPath(localAppData, L"Programs"), L"TouchWriteLite");
}

bool DirectoryExists(const std::wstring& path);

std::wstring Trim(const std::wstring& value) {
    size_t first = 0;
    while (first < value.size() && (value[first] == L' ' || value[first] == L'\t' ||
                                    value[first] == L'\r' || value[first] == L'\n')) {
        ++first;
    }
    size_t last = value.size();
    while (last > first && (value[last - 1] == L' ' || value[last - 1] == L'\t' ||
                            value[last - 1] == L'\r' || value[last - 1] == L'\n')) {
        --last;
    }
    return value.substr(first, last - first);
}

std::wstring NormalizeInstallDirectory(const std::wstring& input) {
    std::wstring value = Trim(input);
    if (value.size() >= 2 && value.front() == L'"' && value.back() == L'"') {
        value = Trim(value.substr(1, value.size() - 2));
    }
    if (value.empty()) return {};

    std::wstring expanded;
    const DWORD required = ExpandEnvironmentStringsW(value.c_str(), nullptr, 0);
    if (required > 0) {
        std::vector<wchar_t> buffer(required);
        const DWORD written = ExpandEnvironmentStringsW(value.c_str(), buffer.data(), required);
        if (written > 0 && written <= required) expanded.assign(buffer.data(), written - 1);
    }
    if (expanded.empty()) expanded = value;

    const DWORD fullLength = GetFullPathNameW(expanded.c_str(), 0, nullptr, nullptr);
    if (fullLength == 0) return {};
    std::vector<wchar_t> fullPath(fullLength);
    const DWORD written = GetFullPathNameW(expanded.c_str(), fullLength, fullPath.data(), nullptr);
    if (written == 0 || written >= fullLength) return {};
    std::wstring normalized(fullPath.data(), written);
    while (normalized.size() > 3 && (normalized.back() == L'\\' || normalized.back() == L'/')) {
        normalized.pop_back();
    }
    return normalized;
}

std::wstring DialogLocationText(HWND dialog) {
    HWND edit = GetDlgItem(dialog, IDC_LOCATION_EDIT);
    if (!edit) return {};
    const int length = GetWindowTextLengthW(edit);
    if (length <= 0) return {};
    std::vector<wchar_t> buffer(static_cast<size_t>(length) + 1);
    const int copied = GetWindowTextW(edit, buffer.data(), static_cast<int>(buffer.size()));
    if (copied <= 0) return {};
    return NormalizeInstallDirectory(std::wstring(buffer.data(), copied));
}
bool BrowseForFolder(HWND owner, const std::wstring& initialPath, std::wstring* result) {
    if (!result) return false;
    IFileOpenDialog* dialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&dialog));
    if (FAILED(hr) || !dialog) return false;

    FILEOPENDIALOGOPTIONS options{};
    if (SUCCEEDED(dialog->GetOptions(&options))) {
        dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    }
    dialog->SetTitle(L"选择 TouchWrite Lite 安装位置");
    dialog->SetOkButtonLabel(L"选择此文件夹");

    std::wstring existing = initialPath;
    while (existing.size() > 3 && !DirectoryExists(existing)) existing = ParentDirectory(existing);
    if (!existing.empty() && DirectoryExists(existing)) {
        IShellItem* folder = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(existing.c_str(), nullptr, IID_PPV_ARGS(&folder))) && folder) {
            dialog->SetFolder(folder);
            folder->Release();
        }
    }

    bool selected = false;
    if (dialog->Show(owner) == S_OK) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item)) && item) {
            PWSTR raw = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw)) && raw) {
                *result = NormalizeInstallDirectory(raw);
                selected = !result->empty();
                CoTaskMemFree(raw);
            }
            item->Release();
        }
    }
    dialog->Release();
    return selected;
}
std::wstring FormatError(DWORD code) {
    if (code == ERROR_SUCCESS) return {};
    wchar_t* raw = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&raw), 0, nullptr);
    std::wstring result = length && raw ? std::wstring(raw, length) : L"错误代码 " + std::to_wstring(code);
    if (raw) LocalFree(raw);
    while (!result.empty() && (result.back() == L'\r' || result.back() == L'\n' || result.back() == L' ')) {
        result.pop_back();
    }
    return result;
}

void SetError(std::wstring* error, const std::wstring& text) {
    if (error) *error = text;
}

void ShowError(HWND owner, const std::wstring& text) {
    MessageBoxW(owner, text.c_str(), L"TouchWrite Lite 安装程序", MB_OK | MB_ICONERROR);
}

void ShowInfo(HWND owner, const std::wstring& text) {
    MessageBoxW(owner, text.c_str(), kAppName, MB_OK | MB_ICONINFORMATION);
}

bool FileExists(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool DirectoryExists(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool EnsureDirectory(const std::wstring& path, std::wstring* error = nullptr) {
    if (path.empty()) {
        SetError(error, L"安装目录为空。");
        return false;
    }
    const int result = SHCreateDirectoryExW(nullptr, path.c_str(), nullptr);
    if (result == ERROR_SUCCESS || result == ERROR_ALREADY_EXISTS || result == ERROR_FILE_EXISTS) return true;
    SetError(error, L"无法创建安装目录：\n" + path + L"\n\n" + FormatError(static_cast<DWORD>(result)));
    return false;
}

bool ReadResource(DWORD id, const void** data, DWORD* size) {
    if (!data || !size) return false;
    HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!resource) return false;
    HGLOBAL loaded = LoadResource(nullptr, resource);
    if (!loaded) return false;
    *data = LockResource(loaded);
    *size = SizeofResource(nullptr, resource);
    return *data && *size > 0;
}

bool WriteEmbeddedFile(const std::wstring& path, DWORD resourceId, bool required,
                       std::wstring* error = nullptr) {
    const void* data = nullptr;
    DWORD size = 0;
    if (!ReadResource(resourceId, &data, &size)) {
        if (required) SetError(error, L"安装包资源不完整，无法安装。");
        return !required;
    }

    const std::wstring temporary = path + L".tmp";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        SetError(error, L"无法写入文件：\n" + path + L"\n\n" + FormatError(GetLastError()));
        return false;
    }

    const BYTE* cursor = static_cast<const BYTE*>(data);
    DWORD remaining = size;
    bool ok = true;
    while (remaining > 0) {
        const DWORD chunk = std::min<DWORD>(remaining, 1024 * 1024);
        DWORD written = 0;
        if (!WriteFile(file, cursor, chunk, &written, nullptr) || written == 0) {
            ok = false;
            break;
        }
        cursor += written;
        remaining -= written;
    }
    if (ok) ok = FlushFileBuffers(file) != FALSE;
    const DWORD writeError = ok ? ERROR_SUCCESS : GetLastError();
    CloseHandle(file);
    if (!ok) {
        DeleteFileW(temporary.c_str());
        SetError(error, L"写入安装文件失败：\n" + path + L"\n\n" + FormatError(writeError));
        return false;
    }
    if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD moveError = GetLastError();
        DeleteFileW(temporary.c_str());
        SetError(error, L"无法完成文件安装：\n" + path + L"\n\n" + FormatError(moveError));
        return false;
    }
    return true;
}

bool StopRunningApp(const std::wstring& appPath, const std::wstring& installDir,
                    std::wstring* error = nullptr) {
    if (!FileExists(appPath)) return true;

    std::wstring commandLine = Quote(appPath) + L" --quit";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(appPath.c_str(), commandLine.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, nullptr, installDir.c_str(),
                        &startup, &process)) {
        SetError(error, L"TouchWrite Lite 正在运行，且无法请求它退出。\n请先从托盘退出后再安装。\n\n" +
                            FormatError(GetLastError()));
        return false;
    }

    const DWORD wait = WaitForSingleObject(process.hProcess, 3000);
    DWORD exitCode = STILL_ACTIVE;
    GetExitCodeProcess(process.hProcess, &exitCode);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    if (wait == WAIT_TIMEOUT && exitCode == STILL_ACTIVE) {
        SetError(error, L"TouchWrite Lite 没有及时退出。\n请从系统托盘右键退出后再运行安装程序。");
        return false;
    }
    return true;
}

bool SaveShellLink(const std::wstring& linkPath, const std::wstring& targetPath,
                   const std::wstring& arguments, const std::wstring& description,
                   const std::wstring& workingDirectory, const std::wstring& iconPath) {
    if (!EnsureDirectory(ParentDirectory(linkPath))) return false;

    IShellLinkW* shellLink = nullptr;
    HRESULT result = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&shellLink));
    if (FAILED(result) || !shellLink) return false;

    result = shellLink->SetPath(targetPath.c_str());
    if (SUCCEEDED(result)) result = shellLink->SetArguments(arguments.empty() ? nullptr : arguments.c_str());
    if (SUCCEEDED(result)) result = shellLink->SetDescription(description.c_str());
    if (SUCCEEDED(result)) result = shellLink->SetWorkingDirectory(workingDirectory.c_str());
    if (SUCCEEDED(result)) result = shellLink->SetIconLocation(iconPath.c_str(), 0);

    IPersistFile* persistFile = nullptr;
    if (SUCCEEDED(result)) result = shellLink->QueryInterface(IID_PPV_ARGS(&persistFile));
    if (SUCCEEDED(result) && persistFile) result = persistFile->Save(linkPath.c_str(), TRUE);
    if (persistFile) persistFile->Release();
    shellLink->Release();
    return SUCCEEDED(result);
}

std::wstring StartMenuFolder() {
    return JoinPath(KnownFolder(FOLDERID_Programs), kAppName);
}

std::wstring DesktopShortcutPath() {
    return JoinPath(KnownFolder(FOLDERID_Desktop), std::wstring(kAppName) + L".lnk");
}

bool CreateShortcuts(const std::wstring& installDir, bool createDesktop,
                     std::wstring* warning = nullptr) {
    const std::wstring appPath = JoinPath(installDir, kAppExeName);
    const std::wstring uninstallPath = JoinPath(installDir, kUninstallerName);
    const std::wstring menuFolder = StartMenuFolder();
    if (menuFolder.empty()) {
        if (warning) *warning = L"无法找到开始菜单目录，开始菜单快捷方式未创建。";
        return false;
    }

    bool ok = SaveShellLink(JoinPath(menuFolder, std::wstring(kAppName) + L".lnk"),
                            appPath, L"", L"TouchWrite Lite 触控板手写输入",
                            installDir, appPath);
    ok = SaveShellLink(JoinPath(menuFolder, L"卸载 TouchWrite Lite.lnk"),
                       uninstallPath, L"--uninstall", L"卸载 TouchWrite Lite",
                       installDir, uninstallPath) && ok;

    if (createDesktop) {
        const std::wstring desktopPath = DesktopShortcutPath();
        if (!desktopPath.empty()) {
            ok = SaveShellLink(desktopPath, appPath, L"", L"TouchWrite Lite 触控板手写输入",
                               installDir, appPath) && ok;
        }
    }

    if (!ok && warning) *warning = L"程序已安装，但部分快捷方式创建失败。";
    return ok;
}

bool SetRegistryString(HKEY key, const wchar_t* name, const std::wstring& value) {
    return RegSetValueExW(key, name, 0, REG_SZ,
                          reinterpret_cast<const BYTE*>(value.c_str()),
                          static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool SetRegistryDword(HKEY key, const wchar_t* name, DWORD value) {
    return RegSetValueExW(key, name, 0, REG_DWORD,
                          reinterpret_cast<const BYTE*>(&value), sizeof(value)) == ERROR_SUCCESS;
}

ULONGLONG FileSize(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
    ULARGE_INTEGER size{};
    size.LowPart = data.nFileSizeLow;
    size.HighPart = data.nFileSizeHigh;
    return size.QuadPart;
}

bool RegisterInstall(const std::wstring& installDir, const std::wstring& uninstallerPath) {
    const std::wstring appPath = JoinPath(installDir, kAppExeName);
    HKEY key = nullptr;
    DWORD disposition = 0;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kUninstallKey, 0, nullptr, 0, KEY_WRITE,
                        nullptr, &key, &disposition) != ERROR_SUCCESS) {
        return false;
    }

    wchar_t installDate[16]{};
    SYSTEMTIME now{};
    GetLocalTime(&now);
    swprintf_s(installDate, L"%04u%02u%02u", now.wYear, now.wMonth, now.wDay);

    const ULONGLONG appSize = FileSize(appPath);
    const DWORD estimatedKb = static_cast<DWORD>(std::max<ULONGLONG>(64, (appSize + 1023) / 1024 + 32));

    bool ok = true;
    ok = SetRegistryString(key, L"DisplayName", kAppName) && ok;
    ok = SetRegistryString(key, L"DisplayVersion", kVersion) && ok;
    ok = SetRegistryString(key, L"Publisher", L"TouchWrite Lite contributors") && ok;
    ok = SetRegistryString(key, L"InstallLocation", installDir) && ok;
    ok = SetRegistryString(key, L"DisplayIcon", Quote(appPath) + L",0") && ok;
    ok = SetRegistryString(key, L"UninstallString", Quote(uninstallerPath) + L" --uninstall") && ok;
    ok = SetRegistryString(key, L"QuietUninstallString", Quote(uninstallerPath) + L" --uninstall --quiet") && ok;
    ok = SetRegistryString(key, L"InstallDate", installDate) && ok;
    ok = SetRegistryDword(key, L"EstimatedSize", estimatedKb) && ok;
    ok = SetRegistryDword(key, L"NoModify", 1) && ok;
    ok = SetRegistryDword(key, L"NoRepair", 1) && ok;
    RegCloseKey(key);

    if (RegCreateKeyExW(HKEY_CURRENT_USER, kAppPathsKey, 0, nullptr, 0, KEY_WRITE,
                        nullptr, &key, &disposition) == ERROR_SUCCESS) {
        ok = SetRegistryString(key, L"", appPath) && ok;
        ok = SetRegistryString(key, L"Path", installDir) && ok;
        RegCloseKey(key);
    } else {
        ok = false;
    }
    return ok;
}

void RemoveRegistryEntries() {
    RegDeleteTreeW(HKEY_CURRENT_USER, kUninstallKey);
    RegDeleteTreeW(HKEY_CURRENT_USER, kAppPathsKey);

    HKEY runKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &runKey) == ERROR_SUCCESS) {
        RegDeleteValueW(runKey, kRunValue);
        RegCloseKey(runKey);
    }
    RegDeleteTreeW(HKEY_CURRENT_USER, kSettingsKey);
}

void RemoveShortcuts() {
    const std::wstring menuFolder = StartMenuFolder();
    if (!menuFolder.empty()) {
        DeleteFileW(JoinPath(menuFolder, std::wstring(kAppName) + L".lnk").c_str());
        DeleteFileW(JoinPath(menuFolder, L"卸载 TouchWrite Lite.lnk").c_str());
        RemoveDirectoryW(menuFolder.c_str());
    }
    const std::wstring desktopPath = DesktopShortcutPath();
    if (!desktopPath.empty()) DeleteFileW(desktopPath.c_str());
}

bool LaunchApplication(const std::wstring& installDir) {
    const std::wstring appPath = JoinPath(installDir, kAppExeName);
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", appPath.c_str(), nullptr,
                                                   installDir.c_str(), SW_SHOWNORMAL)) > 32;
}

bool ScheduleUninstallerCleanup(const std::wstring& installDir) {
    wchar_t tempDirectory[MAX_PATH]{};
    const DWORD tempLength = GetTempPathW(MAX_PATH, tempDirectory);
    if (tempLength == 0 || tempLength >= MAX_PATH) return false;
    const std::wstring scriptPath = JoinPath(
        tempDirectory,
        L"TouchWriteLite-uninstall-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
            std::to_wstring(GetTickCount64()) + L".cmd");

    const char script[] =
        "@echo off\r\n"
        "setlocal\r\n"
        "ping 127.0.0.1 -n 3 >nul\r\n"
        "del /f /q \"%~1\\TouchWriteLite.exe\" >nul 2>&1\r\n"
        "del /f /q \"%~1\\README.md\" >nul 2>&1\r\n"
        "del /f /q \"%~1\\LICENSE\" >nul 2>&1\r\n"
        "del /f /q \"%~1\\Uninstall.exe\" >nul 2>&1\r\n"
        "rmdir \"%~1\" >nul 2>&1\r\n"
        "del /f /q \"%~f0\" >nul 2>&1\r\n";

    HANDLE file = CreateFileW(scriptPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL writeOk = WriteFile(file, script, static_cast<DWORD>(sizeof(script) - 1), &written, nullptr);
    CloseHandle(file);
    if (!writeOk || written != static_cast<DWORD>(sizeof(script) - 1)) {
        DeleteFileW(scriptPath.c_str());
        return false;
    }

    wchar_t systemDirectory[MAX_PATH]{};
    const UINT length = GetSystemDirectoryW(systemDirectory, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        DeleteFileW(scriptPath.c_str());
        return false;
    }
    const std::wstring cmdPath = JoinPath(systemDirectory, L"cmd.exe");
    std::wstring commandLine = Quote(cmdPath) + L" /d /s /c \"\"" + scriptPath + L"\" " +
                               Quote(installDir) + L"\"";

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(cmdPath.c_str(), commandLine.data(), nullptr, nullptr, FALSE,
                                        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, nullptr,
                                        nullptr, &startup, &process);
    if (!created) {
        DeleteFileW(scriptPath.c_str());
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}
bool InstallProduct(const InstallOptions& options, std::wstring* error, std::wstring* warning) {
    const std::wstring installDir = options.installDir.empty() ? DefaultInstallDirectory() : options.installDir;
    const std::wstring appPath = JoinPath(installDir, kAppExeName);
    const std::wstring uninstallerPath = JoinPath(installDir, kUninstallerName);

    if (!EnsureDirectory(installDir, error)) return false;
    if (!StopRunningApp(appPath, installDir, error)) return false;

    if (!WriteEmbeddedFile(appPath, IDR_APP_PAYLOAD, true, error)) return false;
    if (!WriteEmbeddedFile(JoinPath(installDir, kLicenseName), IDR_LICENSE, true, error)) return false;
    if (!WriteEmbeddedFile(JoinPath(installDir, kReadmeName), IDR_README, false, warning)) {
        if (warning && warning->empty()) *warning = L"程序已安装，但使用说明文件写入失败。";
    }

    const std::wstring selfPath = GetModulePath();
    if (_wcsicmp(selfPath.c_str(), uninstallerPath.c_str()) != 0) {
        SetFileAttributesW(uninstallerPath.c_str(), FILE_ATTRIBUTE_NORMAL);
        if (!CopyFileW(selfPath.c_str(), uninstallerPath.c_str(), TRUE)) {
            if (warning) *warning = L"程序已安装，但卸载程序写入失败。\n请重新运行安装包后再卸载。";
        }
    }

    if (!options.noShortcuts) {
        const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        const bool comInitialized = SUCCEEDED(comResult);
        std::wstring shortcutWarning;
        if (!CreateShortcuts(installDir, options.desktopShortcut, &shortcutWarning)) {
            if (warning && warning->empty()) *warning = shortcutWarning;
        }
        if (comInitialized) CoUninitialize();
    }

    if (!RegisterInstall(installDir, uninstallerPath)) {
        if (warning && warning->empty()) {
            *warning = L"程序已安装，但“应用和功能”卸载入口写入失败。";
        }
    }

    return true;
}

bool UninstallProduct(std::wstring* error) {
    const std::wstring installDir = GetModuleDirectory();
    const std::wstring selfPath = GetModulePath();
    if (_wcsicmp(FileName(selfPath).c_str(), kUninstallerName) != 0) {
        SetError(error, L"请通过“应用和功能”或开始菜单中的卸载快捷方式卸载 TouchWrite Lite。");
        return false;
    }

    const std::wstring appPath = JoinPath(installDir, kAppExeName);
    if (!StopRunningApp(appPath, installDir, error)) return false;

    RemoveShortcuts();
    RemoveRegistryEntries();

    DeleteFileW(appPath.c_str());
    DeleteFileW(JoinPath(installDir, kReadmeName).c_str());
    DeleteFileW(JoinPath(installDir, kLicenseName).c_str());
    RemoveDirectoryW(installDir.c_str());

    if (!ScheduleUninstallerCleanup(installDir)) {
        MoveFileExW(selfPath.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
    return true;
}

void SetBusy(HWND dialog, bool busy) {
    InstallerDialogState* state = reinterpret_cast<InstallerDialogState*>(
        GetWindowLongPtrW(dialog, GWLP_USERDATA));
    if (!state) return;
    state->busy = busy;
    EnableWindow(GetDlgItem(dialog, IDC_LOCATION_EDIT), !busy);
    EnableWindow(GetDlgItem(dialog, IDC_BROWSE), !busy);
    EnableWindow(GetDlgItem(dialog, IDC_DESKTOP_SHORTCUT), !busy);
    EnableWindow(GetDlgItem(dialog, IDC_LAUNCH_AFTER), !busy);
    EnableWindow(GetDlgItem(dialog, IDC_INSTALL_BUTTON), !busy);
    EnableWindow(GetDlgItem(dialog, IDCANCEL), !busy);
}

void ApplyDialogState(HWND dialog, InstallerDialogState& state) {
    SetWindowLongPtrW(dialog, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&state));
    SetDlgItemTextW(dialog, IDC_LOCATION_EDIT, state.options->installDir.c_str());
    CheckDlgButton(dialog, IDC_DESKTOP_SHORTCUT,
                   state.options->desktopShortcut ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(dialog, IDC_LAUNCH_AFTER,
                   state.options->launchAfter ? BST_CHECKED : BST_UNCHECKED);

    HDC dc = GetDC(dialog);
    const int height = -MulDiv(16, GetDeviceCaps(dc, LOGPIXELSY), 72);
    ReleaseDC(dialog, dc);
    state.titleFont = CreateFontW(height, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                                  L"Segoe UI");
    if (state.titleFont) SendDlgItemMessageW(dialog, IDC_TITLE, WM_SETFONT,
                                             reinterpret_cast<WPARAM>(state.titleFont), TRUE);
}

void CloseInstallerDialog(HWND dialog, InstallerDialogState& state) {
    if (state.busy) return;
    if (state.installed && state.options->launchAfter &&
        IsDlgButtonChecked(dialog, IDC_LAUNCH_AFTER) == BST_CHECKED) {
        LaunchApplication(state.options->installDir);
    }
    EndDialog(dialog, 0);
}

INT_PTR CALLBACK InstallerDialogProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    InstallerDialogState* state = reinterpret_cast<InstallerDialogState*>(
        GetWindowLongPtrW(dialog, GWLP_USERDATA));

    switch (message) {
    case WM_INITDIALOG:
        ApplyDialogState(dialog, *reinterpret_cast<InstallerDialogState*>(lParam));
        return TRUE;

    case WM_COMMAND: {
        const WORD command = LOWORD(wParam);
        if (command == IDC_BROWSE && state) {
            std::wstring current = DialogLocationText(dialog);
            if (current.empty()) current = state->options->installDir;
            std::wstring selected;
            if (BrowseForFolder(dialog, current, &selected)) {
                state->options->installDir = selected;
                SetDlgItemTextW(dialog, IDC_LOCATION_EDIT, selected.c_str());
            }
            return TRUE;
        }
        if (command == IDC_INSTALL_BUTTON && state) {
            state->options->desktopShortcut =
                IsDlgButtonChecked(dialog, IDC_DESKTOP_SHORTCUT) == BST_CHECKED;
            state->options->launchAfter =
                IsDlgButtonChecked(dialog, IDC_LAUNCH_AFTER) == BST_CHECKED;

            if (state->installed) {
                CloseInstallerDialog(dialog, *state);
                return TRUE;
            }

            const std::wstring location = DialogLocationText(dialog);
            if (location.empty()) {
                MessageBoxW(dialog, L"请输入有效的安装位置。", kAppName, MB_OK | MB_ICONWARNING);
                SetFocus(GetDlgItem(dialog, IDC_LOCATION_EDIT));
                return TRUE;
            }
            state->options->installDir = location;
            SetDlgItemTextW(dialog, IDC_LOCATION_EDIT, location.c_str());

            SetBusy(dialog, true);
            SetDlgItemTextW(dialog, IDC_STATUS, L"正在安装，请稍候…");
            UpdateWindow(dialog);

            std::wstring error;
            std::wstring warning;
            if (!InstallProduct(*state->options, &error, &warning)) {
                SetBusy(dialog, false);
                SetDlgItemTextW(dialog, IDC_STATUS, L"安装失败，请查看错误提示。");
                ShowError(dialog, error.empty() ? L"安装失败。" : error);
                return TRUE;
            }

            state->installed = true;
            SetBusy(dialog, false);
            EnableWindow(GetDlgItem(dialog, IDC_LOCATION_EDIT), FALSE);
            EnableWindow(GetDlgItem(dialog, IDC_BROWSE), FALSE);
            EnableWindow(GetDlgItem(dialog, IDC_DESKTOP_SHORTCUT), FALSE);
            EnableWindow(GetDlgItem(dialog, IDC_LAUNCH_AFTER), FALSE);
            SetDlgItemTextW(dialog, IDC_STATUS, L"安装完成，可以从开始菜单启动。");
            SetDlgItemTextW(dialog, IDC_INSTALL_BUTTON, L"完成");
            SetDlgItemTextW(dialog, IDCANCEL, L"关闭");
            if (!warning.empty()) MessageBoxW(dialog, warning.c_str(), kAppName, MB_OK | MB_ICONWARNING);
            return TRUE;
        }
        if (command == IDCANCEL && state) {
            CloseInstallerDialog(dialog, *state);
            return TRUE;
        }
        break;
    }

    case WM_CLOSE:
        if (state) CloseInstallerDialog(dialog, *state);
        return TRUE;

    case WM_DESTROY:
        if (state && state->titleFont) {
            DeleteObject(state->titleFont);
            state->titleFont = nullptr;
        }
        break;

    default:
        break;
    }
    return FALSE;
}

void ShowUsage() {
    ShowInfo(nullptr,
             L"TouchWrite Lite 安装程序\n\n"
             L"直接运行即可按当前用户安装，不需要管理员权限。\n\n"
             L"可选参数：\n"
             L"  --silent              静默安装\n"
             L"  --uninstall           卸载已安装版本\n"
             L"  --quiet               不显示卸载确认\n"

             L"  --install-dir <路径>  自定义安装目录（主要用于测试）");
}

int RunInstaller(const InstallOptions& options) {
    if (options.uninstall) {
        if (!options.quiet) {
            const int answer = MessageBoxW(
                nullptr,
                L"确定要卸载 TouchWrite Lite 吗？\n\n程序文件、快捷方式和个人设置都会被删除。",
                L"卸载 TouchWrite Lite",
                MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
            if (answer != IDYES) return 0;
        }
        std::wstring error;
        if (!UninstallProduct(&error)) {
            ShowError(nullptr, error.empty() ? L"卸载失败。" : error);
            return 2;
        }
        if (!options.quiet) ShowInfo(nullptr, L"TouchWrite Lite 已卸载，程序文件、快捷方式和个人设置已删除。");
        return 0;
    }

    if (options.silent) {
        std::wstring error;
        std::wstring warning;
        if (!InstallProduct(options, &error, &warning)) {
            ShowError(nullptr, error.empty() ? L"安装失败。" : error);
            return 2;
        }
        if (!warning.empty() && !options.quiet) {
            MessageBoxW(nullptr, warning.c_str(), kAppName, MB_OK | MB_ICONWARNING);
        }
        if (!options.noLaunch && options.launchAfter && !LaunchApplication(options.installDir)) {
            ShowError(nullptr, L"安装完成，但 TouchWrite Lite 未能自动启动。");
        }
        return 0;
    }

    InstallerDialogState state{};
    state.options = const_cast<InstallOptions*>(&options);
    const INT_PTR result = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_INSTALLER),
                                            nullptr, InstallerDialogProc,
                                            reinterpret_cast<LPARAM>(&state));
    if (result == -1) {
        ShowError(nullptr, L"无法打开安装界面。\n\n" + FormatError(GetLastError()));
        return 2;
    }
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    UNREFERENCED_PARAMETER(instance);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX controls{};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&controls);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    InstallOptions options;
    options.installDir = DefaultInstallDirectory();

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 2;
    bool showHelp = false;
    for (int i = 1; i < argc; ++i) {
        const std::wstring argument = argv[i];
        if (argument == L"--silent") {
            options.silent = true;
        } else if (argument == L"--quiet") {
            options.quiet = true;
        } else if (argument == L"--uninstall") {
            options.uninstall = true;
        } else if (argument == L"--no-shortcuts") {
            options.noShortcuts = true;
        } else if (argument == L"--no-launch") {
            options.noLaunch = true;
        } else if (argument == L"--install-dir" && i + 1 < argc) {
            options.installDir = argv[++i];
        } else if (argument == L"--help" || argument == L"-h" || argument == L"/?") {
            showHelp = true;
        }
    }
    LocalFree(argv);

    if (showHelp) {
        ShowUsage();
        CoUninitialize();
        return 0;
    }

    if (options.silent) options.launchAfter = false;

    const int result = RunInstaller(options);
    CoUninitialize();
    return result;
}