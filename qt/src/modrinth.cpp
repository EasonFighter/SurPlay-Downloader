#include "modrinth.h"
#include "downloader.h"
#include "util.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QUrlQuery>

namespace sp {

namespace {
QString subDirFor(const QString &type)
{
    if (type == "mod") return "mods";
    if (type == "resourcepack") return "resourcepacks";
    if (type == "shader") return "shaderpacks";
    return QString();
}
} // namespace

QList<MrHit> mrSearch(const QString &query, const QString &projectType,
                      const QString &mcVersion, const QString &loader, QString *err)
{
    QList<MrHit> out;
    QJsonArray facets;
    facets.append(QJsonArray{ "project_type:" + projectType });
    if (!mcVersion.isEmpty())
        facets.append(QJsonArray{ "versions:" + mcVersion });
    if (!loader.isEmpty())
        facets.append(QJsonArray{ "categories:" + loader });

    QUrl url(kModrinthApi + "/search");
    QUrlQuery q;
    q.addQueryItem("query", query);
    q.addQueryItem("limit", "50");
    q.addQueryItem("index", "relevance");
    q.addQueryItem("facets", QString::fromUtf8(
        QJsonDocument(facets).toJson(QJsonDocument::Compact)));
    url.setQuery(q);

    QString e;
    const QJsonObject root = httpGetJson(url.toString(), 40000, &e);
    if (root.isEmpty()) {
        if (err) *err = e;
        return out;
    }
    for (const auto &hv : root.value("hits").toArray()) {
        const QJsonObject h = hv.toObject();
        MrHit m;
        m.id = h.value("project_id").toString();
        m.slug = h.value("slug").toString();
        m.title = h.value("title").toString();
        m.description = h.value("description").toString();
        m.projectType = h.value("project_type").toString();
        m.author = h.value("author").toString();
        m.downloads = static_cast<qint64>(h.value("downloads").toDouble());
        for (const auto &gv : h.value("versions").toArray())
            m.gameVersions << gv.toString();
        out << m;
    }
    return out;
}

MrProject mrProject(const QString &id)
{
    MrProject p;
    const QJsonObject o = httpGetJson(kModrinthApi + "/project/" + id, 40000, nullptr);
    p.id = o.value("id").toString();
    p.title = o.value("title").toString();
    p.description = o.value("description").toString();
    p.body = o.value("body").toString();
    p.iconUrl = o.value("icon_url").toString();
    p.downloads = static_cast<qint64>(o.value("downloads").toDouble());
    for (const auto &g : o.value("game_versions").toArray())
        p.gameVersions << g.toString();
    for (const auto &l : o.value("loaders").toArray())
        p.loaders << l.toString();
    return p;
}

QList<MrVersionRow> mrVersions(const QString &id)
{
    QList<MrVersionRow> out;
    const QJsonArray arr = httpGetJsonArray(
        kModrinthApi + "/project/" + id + "/version", 40000, nullptr);
    for (const auto &vv : arr) {
        const QJsonObject v = vv.toObject();
        MrVersionRow r;
        r.name = v.value("name").toString();
        r.versionNumber = v.value("version_number").toString();
        r.date = v.value("date_published").toString().left(10);
        for (const auto &g : v.value("game_versions").toArray())
            r.gameVersions << g.toString();
        for (const auto &l : v.value("loaders").toArray())
            r.loaders << l.toString();
        const QJsonArray files = v.value("files").toArray();
        QJsonObject file;
        for (const auto &fv : files)
            if (fv.toObject().value("primary").toBool()) { file = fv.toObject(); break; }
        if (file.isEmpty() && !files.isEmpty())
            file = files.at(0).toObject();
        r.fileName = file.value("filename").toString();
        r.downloadUrl = file.value("url").toString();
        r.sha1 = file.value("hashes").toObject().value("sha1").toString();
        out << r;
    }
    return out;
}

QString mrInstall(const QString &projectId, const QString &projectType,
                  const QString &mcVersion, const QString &loader,
                  const QString &mcRoot, const QString &targetVersion,
                  Downloader &dl, const LogFn &log)
{
    QUrl url(kModrinthApi + "/project/" + projectId + "/version");
    QUrlQuery q;
    if (!mcVersion.isEmpty())
        q.addQueryItem("game_versions", QString("[\"%1\"]").arg(mcVersion));
    if (!loader.isEmpty())
        q.addQueryItem("loaders", QString("[\"%1\"]").arg(loader));
    url.setQuery(q);

    QString err;
    const QJsonArray versions = httpGetJsonArray(url.toString(), 40000, &err);
    if (versions.isEmpty())
        return QString("没有匹配的版本（%1）").arg(err);

    const QJsonObject ver = versions.at(0).toObject();
    const QJsonArray files = ver.value("files").toArray();
    if (files.isEmpty())
        return "该版本没有可下载文件";

    QJsonObject file = files.at(0).toObject();
    for (const auto &fv : files) {
        if (fv.toObject().value("primary").toBool()) {
            file = fv.toObject();
            break;
        }
    }
    const QString url2 = file.value("url").toString();
    const QString fname = file.value("filename").toString();
    const QJsonObject hashes = file.value("hashes").toObject();
    const QString sha1 = hashes.value("sha1").toString();

    QString destDir;
    const QString sub = subDirFor(projectType);
    if (!sub.isEmpty()) {
        destDir = joinPath(mcRoot, sub);
    } else if (!targetVersion.isEmpty()) {
        destDir = joinPath(joinPath(joinPath(mcRoot, "versions"), targetVersion), "mods");
    } else {
        destDir = mcRoot;
    }
    ensureDir(destDir);
    const QString dest = joinPath(destDir, fname);
    log("  下载: " + fname);
    const QString st = dl.download(url2, dest, sha1);
    if (st == "fail")
        return "下载失败: " + fname;
    return QString("安装完成 -> %1").arg(dest);
}

} // namespace sp
