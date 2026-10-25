// SurPlay 单文件自解压外壳（zip 载荷版）
// 纯 Win32，不依赖 Qt / CRT 动态库：
//   1) 从自身尾部读出内嵌 zip 的偏移与大小
//   2) 写临时 zip -> 调系统自带 tar.exe 解压到 %LOCALAPPDATA%\SurPlayDownloader\<tag>\
//   3) 启动 SurPlayDownloader.exe
//
// 为什么用 zip 而不是明文拼接：Windows Defender 会把「exe 内嵌明文 PE」当投放器拦掉，
// 压缩后即正常放行。
//
// 尾部索引 20 字节："SPK1" + uint64 offset + uint64 size

#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

const char kMagic[4] = { 'S', 'P', 'K', '1' };

struct Reader {
    HANDLE h = INVALID_HANDLE_VALUE;
    bool openSelf() {
        wchar_t path[MAX_PATH * 2];
        DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH * 2);
        if (n == 0) return false;
        h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr,
                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        return h != INVALID_HANDLE_VALUE;
    }
    bool readAt(unsigned long long off, void *buf, DWORD len) {
        LARGE_INTEGER li; li.QuadPart = static_cast<LONGLONG>(off);
        if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN)) return false;
        DWORD got = 0;
        return ReadFile(h, buf, len, &got, nullptr) && got == len;
    }
};

void ensureDir(const std::wstring &dir)
{
    if (dir.empty()) return;
    std::wstring cur;
    for (size_t i = 0; i < dir.size(); ++i) {
        cur.push_back(dir[i]);
        if (dir[i] == L'\\' || dir[i] == L'/' || i + 1 == dir.size()) {
            if (cur.size() > 3) CreateDirectoryW(cur.c_str(), nullptr);
        }
    }
}

std::wstring env(const wchar_t *name, const wchar_t *fallback)
{
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetEnvironmentVariableW(name, buf, MAX_PATH * 2);
    if (n == 0 || n >= MAX_PATH * 2) return fallback;
    return std::wstring(buf, n);
}

bool fileExists(const std::wstring &p)
{
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool runAndWait(const std::wstring &exe, std::wstring cmd, const std::wstring &cwd)
{
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, cwd.empty() ? nullptr : cwd.c_str(),
                        &si, &pi))
        return false;
    WaitForSingleObject(pi.hProcess, 120000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int)
{
    Reader rd;
    if (!rd.openSelf()) return 1;

    LARGE_INTEGER fsize;
    GetFileSizeEx(rd.h, &fsize);
    if (fsize.QuadPart < 20) return 1;

    unsigned char tr[20];
    if (!rd.readAt((unsigned long long)fsize.QuadPart - 20, tr, 20)) return 1;
    if (memcmp(tr, kMagic, 4) != 0) return 1;

    unsigned long long off = 0, size = 0;
    memcpy(&off, tr + 4, 8);
    memcpy(&size, tr + 12, 8);
    if (off == 0 || size == 0 || off + size > (unsigned long long)fsize.QuadPart)
        return 1;

    wchar_t tag[32];
    wsprintfW(tag, L"%llx", size);

    const std::wstring local = env(L"LOCALAPPDATA", L".");
    const std::wstring base = local + L"\\SurPlayDownloader\\";
    const std::wstring dir = base + tag;
    const std::wstring exe = dir + L"\\SurPlayDownloader.exe";

    if (!fileExists(exe)) {
        ensureDir(dir);

        // 1) 落临时 zip
        const std::wstring tmp = env(L"TEMP", L".") + L"\\SurPlay_" + tag + L".zip";
        HANDLE out = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr,
                                 CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (out == INVALID_HANDLE_VALUE) return 1;
        unsigned long long left = size;
        unsigned long long p = off;
        std::vector<char> buf(1 << 20);
        while (left > 0) {
            DWORD chunk = (DWORD)(left > buf.size() ? buf.size() : left);
            if (!rd.readAt(p, buf.data(), chunk)) { CloseHandle(out); return 1; }
            DWORD wrote = 0;
            WriteFile(out, buf.data(), chunk, &wrote, nullptr);
            if (wrote != chunk) { CloseHandle(out); return 1; }
            p += chunk;
            left -= chunk;
        }
        CloseHandle(out);

        // 2) 用系统自带 tar 解压（bsdtar 支持 zip）
        std::wstring tarExe = L"C:\\Windows\\System32\\tar.exe";
        if (!fileExists(tarExe))
            tarExe = L"tar.exe";
        std::wstring cmd = L"\"" + tarExe + L"\" -xf \"" + tmp + L"\" -C \"" + dir + L"\"";
        runAndWait(tarExe, cmd, dir);
        DeleteFileW(tmp.c_str());

        if (!fileExists(exe)) return 1;     // 解压失败
    }

    std::wstring cmd = L"\"" + exe + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0,
                        nullptr, dir.c_str(), &si, &pi))
        return 1;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}
