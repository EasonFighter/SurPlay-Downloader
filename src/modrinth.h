#pragma once
#include <QString>
#include <QStringList>
#include <QList>
#include <functional>

namespace sp {

class Downloader;
using LogFn = std::function<void(const QString &)>;

struct MrHit {
    QString id;
    QString slug;
    QString title;
    QString description;
    QString projectType;
    QString author;
    qint64  downloads = 0;
    QStringList gameVersions;
};

struct MrProject {
    QString id, title, description, body, iconUrl, author;
    qint64  downloads = 0;
    QStringList loaders, gameVersions;
};

struct MrVersionRow {
    QString name, versionNumber, date;
    QStringList gameVersions, loaders;
    QString fileName, downloadUrl, sha1;
};

MrProject mrProject(const QString &id);
QList<MrVersionRow> mrVersions(const QString &id);

// projectType: mod / modpack / resourcepack / shader / datapack
QList<MrHit> mrSearch(const QString &query, const QString &projectType,
                      const QString &mcVersion, const QString &loader,
                      QString *err = nullptr, int limit = 100,
                      const QString &sort = QStringLiteral("relevance"),
                      const QString &tag = QString());

// 下载并放到对应目录；targetVersion 用于整合包/数据包的版本隔离目录
QString mrInstall(const QString &projectId, const QString &projectType,
                  const QString &mcVersion, const QString &loader,
                  const QString &mcRoot, const QString &targetVersion,
                  Downloader &dl, const LogFn &log,
                  const QString &destOverride = QString());

} // namespace sp
