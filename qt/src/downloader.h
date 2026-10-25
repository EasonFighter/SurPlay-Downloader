#pragma once
#include <QString>
#include <QStringList>
#include <functional>
#include <atomic>

namespace sp {

// 单文件下载器：sha1 校验、已存在则跳过、可回退镜像
class Downloader
{
public:
    using LogFn = std::function<void(const QString &)>;

    explicit Downloader(LogFn logFn = {}) : m_log(std::move(logFn)) {}

    // 返回 "ok" / "skip" / "fail"
    QString download(const QString &url, const QString &destPath,
                     const QString &sha1 = QString(), qint64 expectSize = -1,
                     const QString &mirrorUrl = QString());
    // 依次尝试多个源
    QString downloadAny(const QStringList &urls, const QString &destPath,
                        const QString &sha1 = QString(), qint64 expectSize = -1);

    void setVerbose(bool v) { m_verbose = v; }
    void cancel() { m_cancelled = true; }
    void resetCancel() { m_cancelled = false; }
    bool cancelled() const { return m_cancelled; }

private:
    void log(const QString &s) { if (m_log) m_log(s); }

    LogFn m_log;
    bool  m_verbose = false;
    std::atomic_bool m_cancelled{false};
};

} // namespace sp
