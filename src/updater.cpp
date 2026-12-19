// updater.cpp — 自动更新内核：GitHub Releases 列表 / 版本比较 / 下载 / 自替换重启
#include "updater.h"

#include "util.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QThread>
#include <QCryptographicHash>

#include <algorithm>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace sp {

const QString kReleasesApi =
    QStringLiteral("https://api.github.com/repos/EasonFighter/SurPlay-Downloader/releases?per_page=30");

// ---------------------------------------------------------------- 版本工具
QString cleanVersion(const QString &v)
{
    QString s = v.trimmed();
    if (s.size() > 1 && (s[0] == 'v' || s[0] == 'V') && s[1].isDigit())
        s.remove(0, 1);
    return s;
}

static QList<int> versionNumbers(const QString &v)
{
    const QString s = cleanVersion(v);
    int i = 0;
    while (i < s.size() && (s[i].isDigit() || s[i] == '.'))
        ++i;
    QList<int> out;
    for (const QString &p : s.left(i).split('.', Qt::SkipEmptyParts))
        out << p.toInt();
    return out;
}

static bool looksPrerelease(const QString &v)
{
    const QString low = cleanVersion(v).toLower();
    return low.contains("beta") || low.contains("alpha") || low.contains("pre")
        || low.contains("-rc") || low.contains("rc.");
}

bool isNewerVersion(const QString &remote, const QString &local)
{
    const QList<int> a = versionNumbers(remote);
    const QList<int> b = versionNumbers(local);
    if (a.isEmpty() || b.isEmpty())
        return false;
    const int n = qMax(a.size(), b.size());
    for (int i = 0; i < n; ++i) {
        const int x = i < a.size() ? a[i] : 0;
        const int y = i < b.size() ? b[i] : 0;
        if (x != y)
            return x > y;
    }
    // 版本号相同：正式版 > 预发布
    return looksPrerelease(local) && !looksPrerelease(remote);
}

QString formatSize(qint64 bytes)
{
    if (bytes < 1024)
        return QString("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QString("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    if (bytes < 1024LL * 1024 * 1024)
        return QString("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
    return QString("%1 GB").arg(bytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
}

QString sha256File(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash h(QCryptographicHash::Sha256);
    if (!h.addData(&f))
        return {};
    return QString::fromLatin1(h.result().toHex());
}

// ---------------------------------------------------------------- Releases
QList<ReleaseInfo> fetchReleases(QString *err)
{
    QList<ReleaseInfo> out;
    QString e;
    const QJsonArray arr = httpGetJsonArray(kReleasesApi, 30000, &e);
    if (arr.isEmpty() && !e.isEmpty()) {
        if (err) *err = e;
        return out;
    }
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        if (o.value("draft").toBool())
            continue;
        ReleaseInfo r;
        r.tag = o.value("tag_name").toString();
        r.name = o.value("name").toString();
        if (r.name.isEmpty()) r.name = r.tag;
        r.body = o.value("body").toString();
        r.publishedAt = o.value("published_at").toString();
        r.prerelease = o.value("prerelease").toBool();

        // 资产挑选：优先名字带 Single / Qt 的 .exe
        QString bestScore;
        const QJsonArray assets = o.value("assets").toArray();
        for (const QJsonValue &av : assets) {
            const QJsonObject a = av.toObject();
            const QString an = a.value("name").toString();
            if (!an.endsWith(".exe", Qt::CaseInsensitive))
                continue;
            const QString low = an.toLower();
            QString score = "1";
            if (low.contains("single")) score = "3";
            else if (low.contains("qt")) score = "2";
            if (score > bestScore) {
                bestScore = score;
                r.assetName = an;
                r.assetUrl = a.value("browser_download_url").toString();
                r.assetSize = static_cast<qint64>(a.value("size").toDouble());
                r.assetDigest = a.value("digest").toString();
            }
        }
        out.append(r);
    }
    // 按版本号从新到旧排（API 默认按创建时间，这里按版本号排一次更稳）
    std::sort(out.begin(), out.end(), [](const ReleaseInfo &x, const ReleaseInfo &y) {
        return isNewerVersion(x.tag, y.tag);
    });
    return out;
}

// ---------------------------------------------------------------- 下载
QString downloadReleaseAsset(const ReleaseInfo &rel,
                             const std::function<void(int)> &onProgress,
                             const std::function<void(const QString &)> &onLog)
{
    if (!rel.usable())
        return {};
    const QString dirPath = QDir::tempPath() + "/SurPlayUpdate";
    QDir dir(dirPath);
    if (!dir.exists() && !QDir().mkpath(dirPath)) {
        if (onLog) onLog("无法创建临时目录：" + dirPath);
        return {};
    }
    QString base = QFileInfo(rel.assetName).fileName();
    if (base.isEmpty())
        base = "SurPlayUpdate.exe";
    const QString dst = dir.filePath(base);

    QNetworkAccessManager nam;
    QNetworkRequest req{QUrl(rel.assetUrl)};
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(60000);

    QNetworkReply *reply = nam.get(req);
    QFile f(dst);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (onLog) onLog("无法写入：" + dst);
        reply->abort();
        reply->deleteLater();
        return {};
    }

    qint64 total = rel.assetSize;
    qint64 got = 0;
    int lastPct = -1;
    bool timedOut = false;

    QEventLoop loop;
    QTimer guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, &loop, [&]() {
        timedOut = true;
        reply->abort();
        loop.quit();
    });
    QObject::connect(reply, &QNetworkReply::readyRead, &loop, [&]() {
        const QByteArray chunk = reply->readAll();
        if (!chunk.isEmpty()) {
            f.write(chunk);
            got += chunk.size();
            if (total <= 0) {
                const QVariant cl = reply->header(QNetworkRequest::ContentLengthHeader);
                if (cl.isValid() && cl.toLongLong() > 0)
                    total = cl.toLongLong();
            }
            if (total > 0 && onProgress) {
                const int pct = static_cast<int>(qBound<qint64>(0LL, got * 100 / total, 100LL));
                if (pct != lastPct) {
                    lastPct = pct;
                    onProgress(pct);
                }
            }
        }
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    guard.start(600000);
    loop.exec();

    const QByteArray rest = reply->readAll();
    if (!rest.isEmpty()) {
        f.write(rest);
        got += rest.size();
    }
    f.flush();
    f.close();

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool ok = (reply->error() == QNetworkReply::NoError)
                    && (status == 0 || status == 200)
                    && got > 0
                    && (total <= 0 || got == total);
    const QString errStr = timedOut ? QStringLiteral("超时") : reply->errorString();
    reply->deleteLater();

    if (!ok) {
        if (onLog) onLog(QString("下载更新包失败：%1（已收 %2 字节 / 共 %3）")
                             .arg(errStr).arg(got).arg(total));
        QFile::remove(dst);
        return {};
    }

    if (rel.assetDigest.startsWith("sha256:", Qt::CaseInsensitive)) {
        const QString want = rel.assetDigest.mid(7).trimmed().toLower();
        const QString actual = sha256File(dst);
        if (actual.compare(want, Qt::CaseInsensitive) != 0) {
            if (onLog) onLog("更新包 SHA256 校验失败，已删除。");
            QFile::remove(dst);
            return {};
        }
    }
    if (onProgress) onProgress(100);
    return dst;
}

// ---------------------------------------------------------------- 进程/路径工具
#ifdef Q_OS_WIN
static DWORD parentPidOf(DWORD pid)
{
    DWORD ppid = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == pid) {
                ppid = pe.th32ParentProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return ppid;
}

static QString processImagePath(DWORD pid)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h)
        return {};
    wchar_t buf[MAX_PATH * 4];
    DWORD n = MAX_PATH * 4;
    QString out;
    if (QueryFullProcessImageNameW(h, 0, buf, &n))
        out = QString::fromWCharArray(buf, static_cast<int>(n));
    CloseHandle(h);
    return QDir::fromNativeSeparators(out);
}
#endif

static QString normPath(const QString &p)
{
    return QDir::cleanPath(QDir::fromNativeSeparators(p));
}

#ifdef Q_OS_WIN
// 当前进程所在目录若在系统临时目录下（WinRAR SFX 解压运行），往上找外层的单文件 exe
static QString findSfxOuterExe()
{
    const QString self = normPath(QCoreApplication::applicationFilePath());
    const QString temp = normPath(QDir::tempPath());
    if (!self.startsWith(temp + '/', Qt::CaseInsensitive))
        return {};
    DWORD pid = GetCurrentProcessId();
    for (int depth = 0; depth < 5; ++depth) {
        const DWORD ppid = parentPidOf(pid);
        if (ppid == 0 || ppid == pid)
            break;
        const QString ppath = processImagePath(ppid);
        if (!ppath.isEmpty()) {
            const QString clean = normPath(ppath);
            if (!clean.startsWith(temp + '/', Qt::CaseInsensitive)) {
                const QString base = QFileInfo(clean).fileName().toLower();
                if (base.contains("surplay"))
                    return QDir::toNativeSeparators(clean);
                break;      // 不是我们的外壳（例如 explorer.exe）
            }
        }
        pid = ppid;
    }
    return {};
}
#endif

QString updateTargetExe()
{
#ifdef Q_OS_WIN
    const QString outer = findSfxOuterExe();
    if (!outer.isEmpty())
        return outer;
#endif
    return QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
}

// ---------------------------------------------------------------- 自替换重启
// 辅助进程模式：由旧版本以 `新exe --apply-update <新exe> <目标exe> <pid列表>` 启动。
// 等旧进程退出 → 用新 exe 覆盖目标 → 启动目标。全程不依赖 shell / 脚本宿主。
int runApplyUpdateHelper(const QString &newExePath, const QString &targetExePath,
                         const QString &pidList)
{
#ifdef Q_OS_WIN
    // 1) 等旧进程退出（当前进程 + 可能的 SFX 外层进程）
    for (const QString &s : pidList.split(',', Qt::SkipEmptyParts)) {
        const DWORD pid = static_cast<DWORD>(s.trimmed().toUInt());
        if (!pid)
            continue;
        HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
        if (h) {
            WaitForSingleObject(h, 120000);
            CloseHandle(h);
        }
    }
    QThread::msleep(400);

    // 2) 覆盖目标 exe（旧进程刚退出时文件句柄可能还没完全释放，重试）
    const QString src = QDir::toNativeSeparators(newExePath);
    const QString dst = QDir::toNativeSeparators(targetExePath);
    const std::wstring wsrc = src.toStdWString();
    const std::wstring wdst = dst.toStdWString();
    bool copied = false;
    for (int i = 0; i < 60; ++i) {
        if (CopyFileW(wsrc.c_str(), wdst.c_str(), FALSE)) {
            copied = true;
            break;
        }
        QThread::msleep(700);
    }
    if (!copied)
        return 1;

    // 3) 启动更新后的程序（工作目录设为目标 exe 所在目录）
    const QString workDir = QDir::toNativeSeparators(QFileInfo(dst).absolutePath());
    QString cmd = "\"" + dst + "\"";
    std::wstring wcmd = cmd.toStdWString();
    std::wstring wdir = workDir.toStdWString();
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    CreateProcessW(wdst.c_str(), &wcmd[0], nullptr, nullptr, FALSE, 0,
                   nullptr, wdir.c_str(), &si, &pi);
    if (pi.hProcess) CloseHandle(pi.hProcess);
    if (pi.hThread) CloseHandle(pi.hThread);
    return 0;
#else
    Q_UNUSED(newExePath); Q_UNUSED(targetExePath); Q_UNUSED(pidList);
    return 1;
#endif
}

bool scheduleApplyUpdate(const QString &newExePath, const QString &targetExePath, QString *err)
{
    const QString newP = normPath(newExePath);
    const QString tgtP = normPath(targetExePath);
    if (!QFileInfo::exists(newP)) {
        if (err) *err = "更新包不存在：" + newP;
        return false;
    }
    if (newP.compare(tgtP, Qt::CaseInsensitive) == 0) {
        if (err) *err = "更新包与目标文件相同。";
        return false;
    }
#ifndef Q_OS_WIN
    if (err) *err = "自动更新仅支持 Windows。";
    return false;
#else
    // 需要等的进程：当前进程 +（若为 SFX）外层进程链里指向目标 exe 的进程
    QStringList idList;
    idList << QString::number(GetCurrentProcessId());
    const QString selfPath = normPath(QCoreApplication::applicationFilePath());
    if (selfPath.compare(tgtP, Qt::CaseInsensitive) != 0) {
        DWORD pid = GetCurrentProcessId();
        for (int depth = 0; depth < 5; ++depth) {
            const DWORD ppid = parentPidOf(pid);
            if (ppid == 0 || ppid == pid)
                break;
            const QString pp = normPath(processImagePath(ppid));
            if (pp.compare(tgtP, Qt::CaseInsensitive) == 0) {
                idList << QString::number(ppid);
                break;
            }
            pid = ppid;
        }
    }

    const QString exeNative = QDir::toNativeSeparators(newP);
    const QString tgtNative = QDir::toNativeSeparators(tgtP);
    const QString cmdLine = "\"" + exeNative + "\" --apply-update \"" + exeNative
                            + "\" \"" + tgtNative + "\" " + idList.join(',');

    std::wstring wcmd = cmdLine.toStdWString();
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(nullptr, &wcmd[0], nullptr, nullptr, FALSE,
                                   CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    if (!ok) {
        if (err) *err = QString("无法启动更新辅助进程（错误码 %1）").arg(GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
#endif
}

} // namespace sp
