#include "downloader.h"
#include "util.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>
#include <QVector>
#include <QtConcurrent>

namespace sp {

int Downloader::defaultThreads()
{
    QSettings st;
    return qBound(32, st.value("net/threads", 64).toInt(), 96);
}

// ---------------------------------------------------------------- 公开接口
QString Downloader::download(const QString &url, const QString &destPath,
                             const QString &sha1, qint64 expectSize,
                             const QString &mirrorUrl)
{
    if (stopped())
        return "cancel";

    // 已存在且校验通过 -> 跳过
    if (fileExists(destPath) && fileSize(destPath) > 0) {
        if (!sha1.isEmpty()) {
            if (sha1File(destPath).compare(sha1, Qt::CaseInsensitive) == 0)
                return "skip";
        } else if (expectSize <= 0 || fileSize(destPath) == expectSize) {
            return "skip";
        }
    }

    QStringList urls;
    if (!url.isEmpty()) urls << url;
    if (!mirrorUrl.isEmpty() && mirrorUrl != url) urls << mirrorUrl;

    for (const QString &u : urls) {
        if (stopped())
            return "cancel";

        qint64 total = expectSize;
        if (total <= 0)
            total = httpContentLength(u);

        QString st;
        if (total >= 512 * 1024 && m_threads > 1)
            st = fetchSegmented(u, destPath, total);
        else
            st = fetchWhole(u, destPath, total);

        if (st == "cancel")
            return st;
        if (st != "ok")
            continue;                       // 换源重试
        if (!sha1.isEmpty()
            && sha1File(destPath).compare(sha1, Qt::CaseInsensitive) != 0) {
            log("  SHA1 不符，换源重试: " + QFileInfo(destPath).fileName());
            QFile::remove(destPath);
            continue;
        }
        if (m_verbose)
            log(QString("  完成: %1 (%2 MB)")
                    .arg(QFileInfo(destPath).fileName())
                    .arg(fileSize(destPath) / 1048576.0, 0, 'f', 1));
        return "ok";
    }
    return "fail";
}

QString Downloader::downloadAny(const QStringList &urls, const QString &destPath,
                                const QString &sha1, qint64 expectSize)
{
    for (const QString &u : urls) {
        const QString r = download(u, destPath, sha1, expectSize);
        if (r == "ok" || r == "skip" || r == "cancel")
            return r;
    }
    return "fail";
}

// ---------------------------------------------------------------- 单请求
QString Downloader::fetchWhole(const QString &url, const QString &dest, qint64 expectSize)
{
    QString err;
    const QByteArray data = httpGet(url, 120000, &err);
    if (data.isEmpty())
        return "fail";
    if (expectSize > 0 && data.size() != expectSize)
        return "fail";                      // 多半是错误页
    ensureDir(QFileInfo(dest).absolutePath());
    QSaveFile f(dest);
    if (!f.open(QIODevice::WriteOnly))
        return "fail";
    f.write(data);
    return f.commit() ? "ok" : "fail";
}

// ---------------------------------------------------------------- 分段下载
QString Downloader::fetchSegmented(const QString &url, const QString &dest, qint64 total)
{
    ensureDir(QFileInfo(dest).absolutePath());

    // 每段至少 256KB，段数不超过设置里的线程数
    const qint64 minChunk = 256 * 1024;
    const qint64 bySize = total / minChunk;
    int segs = static_cast<int>(qBound<qint64>(qint64(1), bySize, qint64(m_threads)));
    const qint64 chunk = (total + segs - 1) / segs;

    struct Seg { int idx; qint64 from; qint64 to; bool ok; };
    QVector<Seg> list;
    for (int i = 0; i < segs; ++i) {
        const qint64 from = i * chunk;
        if (from >= total)
            break;
        const qint64 to = qMin(total - 1, from + chunk - 1);
        list.append(Seg{i, from, to, false});
    }

    // 每段独立 .partN：已完整存在即视为断点续传，跳过该段
    QtConcurrent::blockingMap(list, [&](Seg &s) {
        if (stopped())
            return;
        const QString part = QString("%1.part%2").arg(dest).arg(s.idx);
        const qint64 want = s.to - s.from + 1;
        if (fileExists(part) && fileSize(part) == want) {
            s.ok = true;
            return;
        }
        int status = 0;
        QByteArray data = httpGetRange(url, s.from, s.to, &status, 120000);
        if (data.isEmpty() && s.idx == 0 && status == 200) {
            // 服务端忽略 Range 返回整个文件
            QString err;
            data = httpGet(url, 120000, &err);
        }
        if (data.isEmpty())
            return;
        if (data.size() > want)
            data = data.left(static_cast<int>(want));
        QSaveFile f(part);
        if (!f.open(QIODevice::WriteOnly))
            return;
        f.write(data);
        if (!f.commit())
            return;
        s.ok = (fileSize(part) == want);
    });

    if (stopped())
        return "cancel";                    // 保留 .partN，下次续传
    for (const Seg &s : list)
        if (!s.ok)
            return "fail";

    const QString tmp = dest + ".merging";
    QSaveFile out(tmp);
    if (!out.open(QIODevice::WriteOnly))
        return "fail";
    for (const Seg &s : list) {
        QFile pf(QString("%1.part%2").arg(dest).arg(s.idx));
        if (!pf.open(QIODevice::ReadOnly))
            return "fail";
        while (!pf.atEnd()) {
            const QByteArray blk = pf.read(1 << 20);
            if (blk.isEmpty())
                break;
            if (out.write(blk) != blk.size())
                return "fail";
        }
        pf.close();
    }
    if (!out.commit())
        return "fail";
    QFile::remove(dest);
    if (!QFile::rename(tmp, dest))
        return "fail";

    for (const Seg &s : list)
        QFile::remove(QString("%1.part%2").arg(dest).arg(s.idx));
    return "ok";
}

} // namespace sp
