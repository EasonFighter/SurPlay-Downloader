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

// Modrinth 官方 API 在国内经常 TLS 握手超时（实测 30s 都连不上），
// 所以优先走国内镜像，失败再回退官方。镜像不改变响应结构。
QStringList apiBases()
{
    static const QStringList bases{
        QStringLiteral("https://mod.mcimirror.top/modrinth/v2"),
        QStringLiteral("https://api.modrinth.com/v2"),
    };
    return bases;
}

QJsonObject getJsonAny(const QString &path, QString *err = nullptr, int timeoutMs = 15000)
{
    QString lastErr;
    for (const QString &base : apiBases()) {
        QString e;
        const QJsonObject o = httpGetJson(base + path, timeoutMs, &e);
        if (!o.isEmpty())
            return o;
        if (lastErr.isEmpty())
            lastErr = e;
    }
    if (err)
        *err = lastErr;
    return {};
}

QJsonArray getArrayAny(const QString &path, int timeoutMs = 15000)
{
    for (const QString &base : apiBases()) {
        QString e;
        const QJsonArray a = httpGetJsonArray(base + path, timeoutMs, &e);
        if (!a.isEmpty())
            return a;
    }
    return {};
}

} // namespace

QList<MrHit> mrSearch(const QString &query, const QString &projectType,
                      const QString &mcVersion, const QString &loader, QString *err,
                      int limit, const QString &sort, const QString &tag)
{
    QList<MrHit> out;
    QJsonArray facets;
    facets.append(QJsonArray{ "project_type:" + projectType });
    if (!mcVersion.isEmpty())
        facets.append(QJsonArray{ "versions:" + mcVersion });
    // 只有 mod / modpack 才按加载器过滤；资源包/光影/数据包没有加载器概念
    if (!loader.isEmpty() && (projectType == "mod" || projectType == "modpack"))
        facets.append(QJsonArray{ "categories:" + loader });
    if (!tag.isEmpty() && tag != "全部")
        facets.append(QJsonArray{ "categories:" + tag });

    QUrlQuery q;
    q.addQueryItem("query", query);
    q.addQueryItem("limit", QString::number(qBound(1, limit, 100)));
    q.addQueryItem("index", sort.isEmpty() ? QStringLiteral("relevance") : sort);
    q.addQueryItem("facets", QString::fromUtf8(
        QJsonDocument(facets).toJson(QJsonDocument::Compact)));

    QString e;
    const QJsonObject root = getJsonAny("/search?" + q.toString(QUrl::FullyEncoded), &e);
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
    const QJsonObject o = getJsonAny("/project/" + id);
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
    const QJsonArray arr = getArrayAny("/project/" + id + "/version");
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
                  Downloader &dl, const LogFn &log, const QString &destOverride)
{
    QUrlQuery q;
    if (!mcVersion.isEmpty())
        q.addQueryItem("game_versions", QString("[\"%1\"]").arg(mcVersion));
    if (!loader.isEmpty())
        q.addQueryItem("loaders", QString("[\"%1\"]").arg(loader));

    QString path = "/project/" + projectId + "/version";
    if (!q.isEmpty())
        path += "?" + q.toString(QUrl::FullyEncoded);

    QString err;
    const QJsonArray versions = getArrayAny(path, 20000);
    if (versions.isEmpty())
        return QStringLiteral("没有匹配的版本（网络或镜像均不可用）");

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
    if (!destOverride.isEmpty() && projectType != "modpack") {
        // MOD / 资源包 / 光影 / 数据包：用户自选目录
        destDir = destOverride;
    } else if (!sub.isEmpty()) {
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
