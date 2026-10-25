#include "downloader.h"
#include "util.h"

#include <QDir>
#include <QFileInfo>
#include <QSaveFile>

namespace sp {

QString Downloader::download(const QString &url, const QString &destPath,
                             const QString &sha1, qint64 expectSize,
                             const QString &mirrorUrl)
{
    if (m_cancelled)
        return "fail";

    // 已存在且校验通过 -> 跳过
    if (fileExists(destPath)) {
        const qint64 sz = fileSize(destPath);
        if (sz > 0) {
            if (!sha1.isEmpty()) {
                if (sha1File(destPath).compare(sha1, Qt::CaseInsensitive) == 0) {
                    if (m_verbose) log("  跳过（已存在）: " + QFileInfo(destPath).fileName());
                    return "skip";
                }
            } else if (expectSize <= 0 || sz == expectSize) {
                if (m_verbose) log("  跳过（已存在）: " + QFileInfo(destPath).fileName());
                return "skip";
            }
        }
    }

    QStringList urls;
    if (!url.isEmpty()) urls << url;
    if (!mirrorUrl.isEmpty() && mirrorUrl != url) urls << mirrorUrl;

    for (const QString &u : urls) {
        if (m_cancelled)
            return "fail";
        QString err;
        const QByteArray data = httpGet(u, 60000, &err);
        if (data.isEmpty()) {
            if (m_verbose) log("  下载失败: " + QFileInfo(destPath).fileName() + " (" + err + ")");
            continue;
        }
        if (!sha1.isEmpty()) {
            const QString got = QString::fromLatin1(sha1Bytes(data));
            if (got.compare(sha1, Qt::CaseInsensitive) != 0) {
                if (m_verbose)
                    log("  SHA1 不符，换源重试: " + QFileInfo(destPath).fileName());
                continue;
            }
        }
        ensureDir(QFileInfo(destPath).absolutePath());
        QSaveFile f(destPath);
        if (!f.open(QIODevice::WriteOnly)) {
            if (m_verbose) log("  写入失败: " + destPath);
            continue;
        }
        f.write(data);
        if (!f.commit()) {
            if (m_verbose) log("  保存失败: " + destPath);
            continue;
        }
        if (m_verbose)
            log(QString("  完成: %1 (%2 MB)")
                    .arg(QFileInfo(destPath).fileName())
                    .arg(data.size() / 1048576.0, 0, 'f', 1));
        return "ok";
    }
    return "fail";
}

QString Downloader::downloadAny(const QStringList &urls, const QString &destPath,
                                const QString &sha1, qint64 expectSize)
{
    for (const QString &u : urls) {
        const QString r = download(u, destPath, sha1, expectSize);
        if (r != "fail")
            return r;
    }
    return "fail";
}

} // namespace sp
