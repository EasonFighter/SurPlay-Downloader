// SurPlay 下载器 · 单文件打包工具（C++ 版）
// 把 staging 目录打成「一个 exe 就能跑」的 WinRAR SFX 单文件。
//
// 用法：
//     packsfx.exe <staging_dir> <out.exe>
//
// staging 里应有 SurPlayDownloader.exe + Qt DLL + 插件目录 + MinGW 运行库。
// SFX 行为：静默解压到 %TEMP%\RarSFX0 -> 运行 SurPlayDownloader.exe -> 退出后自动清理。
// 注意：不要用自写的自解压外壳，Windows Defender 会把「自己解压 + CreateProcessW 起子进程」
// 的未签名程序判定为投放器并拒绝执行；WinRAR 的 SFX 模块是正规签名组件。

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <string>
#include <vector>

static std::wstring joinPath(const std::wstring &a, const std::wstring &b) {
    if (a.empty()) return b;
    wchar_t last = a.back();
    if (last == L'\\' || last == L'/') return a + b;
    return a + L'\\' + b;
}

static bool fileExists(const std::wstring &p) {
    DWORD attr = GetFileAttributesW(p.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static std::wstring quote(const std::wstring &s) {
    return L"\"" + s + L"\"";
}

static std::wstring lastErrorText(DWORD code) {
    wchar_t *buf = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                   FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, code, 0, reinterpret_cast<wchar_t *>(&buf), 0, nullptr);
    std::wstring out = buf ? buf : L"";
    if (buf) LocalFree(buf);
    while (!out.empty() && (out.back() == L'\n' || out.back() == L'\r')) out.pop_back();
    return out;
}

static void err(const wchar_t *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfwprintf(stderr, fmt, ap);
    va_end(ap);
    fwprintf(stderr, L"\n");
}

int wmain(int argc, wchar_t **argv) {
    if (argc != 3) {
        err(L"用法: packsfx.exe <staging_dir> <out.exe>");
        return 2;
    }
    const std::wstring staging = argv[1];
    const std::wstring out = argv[2];

    // WinRAR 默认安装位置
    std::wstring winrar = L"C:\\Program Files\\WinRAR\\WinRAR.exe";
    if (!fileExists(winrar)) {
        std::wstring alt = L"C:\\Program Files\\WinRAR\\WinRAR.exe";
        if (!fileExists(alt)) {
            err(L"找不到 WinRAR: %ls", winrar.c_str());
            return 3;
        }
    }
    if (!fileExists(joinPath(staging, L"SurPlayDownloader.exe"))) {
        err(L"staging 里没有 SurPlayDownloader.exe: %ls", staging.c_str());
        return 4;
    }

    // 1) 写 SFX 注释文件
    wchar_t tmpDir[MAX_PATH + 1] = {0};
    DWORD n = GetTempPathW(MAX_PATH, tmpDir);
    if (n == 0 || n > MAX_PATH) return 5;
    std::wstring commentPath = joinPath(tmpDir, L"surplay_sfx_comment.txt");
    {
        HANDLE h = CreateFileW(commentPath.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            err(L"无法写注释文件: %ls", commentPath.c_str());
            return 5;
        }
        const char comment[] =
            "Setup=SurPlayDownloader.exe\r\n"
            "TempMode\r\n"
            "Silent=1\r\n"
            "Overwrite=1\r\n";
        DWORD written = 0;
        WriteFile(h, comment, sizeof(comment) - 1, &written, nullptr);
        CloseHandle(h);
    }

    // 2) 先结束残留的 WinRAR 进程（后台实例会缓存设置，导致 -z 注释没写进 SFX）
    {
        STARTUPINFOW si = {sizeof(si)};
        PROCESS_INFORMATION pi = {};
        std::wstring tk = L"taskkill /IM WinRAR.exe /F";
        std::vector<wchar_t> cmdbuf(tk.begin(), tk.end());
        cmdbuf.push_back(L'\0');
        if (CreateProcessW(nullptr, cmdbuf.data(), nullptr, nullptr, FALSE,
                           CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, 5000);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        }
        Sleep(1000);
    }

    // 3) 清理旧输出
    if (fileExists(out)) DeleteFileW(out.c_str());

    // 4) 运行 WinRAR: a -r -sfx -m5 -ibck -z<comment> <out> *
    std::wstring cmd = quote(winrar) + L" a -r -sfx -m5 -ibck " +
                       quote(L"-z" + commentPath) + L" " + quote(out) + L" *";

    std::vector<wchar_t> cmdline(cmd.begin(), cmd.end());
    cmdline.push_back(L'\0');
    std::vector<wchar_t> cwd(staging.begin(), staging.end());
    cwd.push_back(L'\0');

    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, cmdline.data(), nullptr, nullptr, FALSE, 0,
                        nullptr, cwd.data(), &si, &pi)) {
        DWORD e = GetLastError();
        err(L"启动 WinRAR 失败: %ls", lastErrorText(e).c_str());
        return 6;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exitCode = 0;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (exitCode != 0) {
        err(L"WinRAR 返回错误码: %lu", (unsigned long)exitCode);
        return 7;
    }

    // 5) 输出大小
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (GetFileAttributesExW(out.c_str(), GetFileExInfoStandard, &fad)) {
        LARGE_INTEGER sz;
        sz.HighPart = (LONG)fad.nFileSizeHigh;
        sz.LowPart = fad.nFileSizeLow;
        wprintf(L"输出 %ls (%.1f MB)\n", out.c_str(), (double)sz.QuadPart / 1048576.0);
    }
    return 0;
}
