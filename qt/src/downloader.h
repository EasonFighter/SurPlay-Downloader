#pragma once
#include <QString>
#include <QStringList>
#include <functional>
#include <atomic>

namespace sp {

// 多线程分段下载器：
//  - 按 Range 把文件切成 N 段并发下载（默认 64，可在设置里 32~96 调整）
//  - 每段独立 .partN 文件，中断后可从断点继续（不用重下）
//  - 合并后校验 SHA1；校验失败清理重来
class Downloader
{
public:
    using LogFn = std::function<void(const QString &)>;

    explicit Downloader(LogFn logFn = {}) : m_log(std::move(logFn)) {}

    void setThreads(int n) { m_threads = qBound(1, n, 96); }
    void setCancelFlag(std::atomic_bool *flag) { m_cancel = flag; }
    void cancel() { if (m_cancel) m_cancel->store(true); }

    // 返回 "ok" / "skip" / "fail" / "cancel"
    QString download(const QString &url, const QString &destPath,
                     const QString &sha1 = QString(), qint64 expectSize = -1,
                     const QString &mirrorUrl = QString());
    // 依次尝试多个源
    QString downloadAny(const QStringList &urls, const QString &destPath,
                        const QString &sha1 = QString(), qint64 expectSize = -1);

    void setVerbose(bool v) { m_verbose = v; }
    static int defaultThreads();

private:
    bool stopped() const { return m_cancel && m_cancel->load(); }
    void log(const QString &s) { if (m_log) m_log(s); }

    QString fetchSegmented(const QString &url, const QString &dest, qint64 total);
    QString fetchWhole(const QString &url, const QString &dest, qint64 expectSize);

    LogFn m_log;
    bool  m_verbose = false;
    int   m_threads = 64;
    std::atomic_bool *m_cancel = nullptr;
};

} // namespace sp
