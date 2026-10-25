#pragma once
#include <QString>
#include <QStringList>
#include <functional>

namespace sp {

class Downloader;
using LogFn  = std::function<void(const QString &)>;
using ProgFn = std::function<void(int)>;

struct LoaderResult {
    QString summary;
    QString versionId;
};

// NeoForge 版本线前缀："1.21.5" -> "21."，"26.1" -> "26.1."
QString neoforgePrefix(const QString &mcVersion);
QStringList neoforgeVersions(const QString &mcVersion);

// 安装加载器（fabric / quilt / forge / neoforge）
LoaderResult installLoader(const QString &mcRoot, const QString &game,
                           const QString &key, const QString &verOverride,
                           const QString &customName, Downloader &dl,
                           const LogFn &log, const ProgFn &prog);

// 修正 Forge/NeoForge 版本 json，使其能被 PCL 判定完整且被 FML 正常加载
QString fixVersionJson(const QString &mcRoot, const QString &vid, const LogFn &log);

// 列出已安装版本 id
QStringList installedVersions(const QString &mcRoot);

} // namespace sp
