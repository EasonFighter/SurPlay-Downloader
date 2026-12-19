#include "mojang.h"
#include "downloader.h"
#include "loaders.h"
#include "util.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <QDateTime>
#include <QtConcurrent>

namespace sp {

namespace {

QVector<QJsonObject> chainJson(const QString &mcRoot, const QString &vid,
                               QList<QPair<QString, QJsonObject>> *outIds)
{
    QVector<QJsonObject> out;
    QString cur = vid;
    int guard = 0;
    while (!cur.isEmpty() && guard++ < 30) {
        bool ok = false;
        QJsonObject d = readJson(
            joinPath(joinPath(joinPath(mcRoot, "versions"), cur), cur + ".json"), &ok);
        if (!ok) {
            d = mojangDetailById(cur);
            if (d.isEmpty())
                break;
        }
        out.append(d);
        if (outIds)
            outIds->append({cur, d});
        cur = d.value("inheritsFrom").toString();
    }
    return out;
}

struct Job {
    QString url1, url2, dest, sha1;
    qint64 size = -1;
};

} // namespace

void ensureMcStructure(const QString &mcRoot)
{
    for (const QString &sub : {QString("saves"), QString("mods"), QString("resourcepacks"),
                               QString("shaderpacks"), QString("logs"), QString("crash-reports"),
                               QString("screenshots"), QString("config"), QString("libraries"),
                               QString("assets"), QString("versions"), QString("runtime")})
        ensureDir(joinPath(mcRoot, sub));

    const QString lp = joinPath(mcRoot, "launcher_profiles.json");
    if (!fileExists(lp)) {
        QJsonObject o;
        o["profiles"] = QJsonObject();
        o["settings"] = QJsonObject();
        o["version"] = 3;
        writeJson(lp, o);
    }
}

QList<McVersionInfo> mojangVersions()
{
    // 版本清单约 1MB，每次进 Minecraft 栏都重新拉网络会很慢。
    // 缓存 24 小时；网络失败时退回旧缓存（哪怕过期），保证列表仍能显示。
    const QString cacheDir = QStandardPaths::writableLocation(
        QStandardPaths::AppDataLocation);
    const QString cacheFile = QDir(cacheDir).filePath("mojang_versions.json");

    QFileInfo fi(cacheFile);
    const bool fresh = fi.exists()
        && fi.lastModified().secsTo(QDateTime::currentDateTime()) < 24 * 3600;

    QJsonObject root;
    bool fromCache = false;
    if (fresh) {
        QFile f(cacheFile);
        if (f.open(QIODevice::ReadOnly)) {
            root = QJsonDocument::fromJson(f.readAll()).object();
            fromCache = !root.isEmpty();
        }
    }
    if (!fromCache) {
        QString err;
        const QJsonObject net = httpGetJson(kMojangManifest, 45000, &err);
        if (!net.isEmpty()) {
            root = net;
            QDir().mkpath(cacheDir);
            QFile f(cacheFile);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                f.write(QJsonDocument(net).toJson(QJsonDocument::Compact));
                f.close();
            }
        } else {
            // 网络失败：用过期缓存兜底
            QFile f(cacheFile);
            if (f.open(QIODevice::ReadOnly))
                root = QJsonDocument::fromJson(f.readAll()).object();
        }
    }

    QList<McVersionInfo> out;
    const QJsonArray arr = root.value("versions").toArray();
    for (const auto &v : arr) {
        const QJsonObject o = v.toObject();
        out.append(McVersionInfo{o.value("id").toString(),
                                 o.value("url").toString(),
                                 o.value("type").toString(),
                                 o.value("releaseTime").toString()});
    }
    return out;
}

QJsonObject mojangDetail(const QString &url)
{
    return httpGetJson(url, 45000, nullptr);
}

QJsonObject mojangDetailById(const QString &id)
{
    for (const auto &v : mojangVersions())
        if (v.id == id)
            return mojangDetail(v.url);
    return {};
}

bool rulesAllow(const QJsonObject &lib)
{
    const QJsonArray rules = lib.value("rules").toArray();
    if (rules.isEmpty())
        return true;
    bool allow = false;
    for (const auto &rv : rules) {
        const QJsonObject r = rv.toObject();
        const QJsonObject os = r.value("os").toObject();
        const QString name = os.value("name").toString();
        const QString arch = os.value("arch").toString();
        bool match = (name.isEmpty() || name == "windows")
                  && (arch.isEmpty() || arch == "x86_64");
        if (match)
            allow = (r.value("action").toString() == "allow");
    }
    return allow;
}

QList<QPair<QString, QJsonObject>> buildChain(const QString &mcRoot, const QString &vid)
{
    QList<QPair<QString, QJsonObject>> ids;
    chainJson(mcRoot, vid, &ids);
    return ids;
}

// ---------------------------------------------------------------- 安装
QString installVersion(const QString &mcRoot, const QString &versionId,
                       Downloader &dl, const LogFn &log, const ProgFn &prog,
                       const QString &loaderKey, const QString &loaderVersion,
                       const QString &customName)
{
    ensureMcStructure(mcRoot);

    McVersionInfo info;
    bool found = false;
    for (const auto &v : mojangVersions()) {
        if (v.id == versionId) { info = v; found = true; break; }
    }
    if (!found)
        return "官方清单里没有这个版本";

    QJsonObject data = mojangDetail(info.url);
    if (data.isEmpty())
        return "版本详情获取失败（网络）";

    const QString vid = data.value("id").toString(versionId);
    const QString vdir = joinPath(joinPath(mcRoot, "versions"), vid);
    ensureDir(vdir);
    writeJson(joinPath(vdir, vid + ".json"), data);

    // client.jar
    const QJsonObject cli = data.value("downloads").toObject().value("client").toObject();
    if (!cli.value("url").toString().isEmpty()) {
        prog(2);
        const QString st = dl.download(cli.value("url").toString(),
                                       joinPath(vdir, vid + ".jar"),
                                       cli.value("sha1").toString(),
                                       static_cast<qint64>(cli.value("size").toDouble(-1)));
        if (st == "fail")
            log("  本体 jar 下载失败（可稍后补全）");
        prog(15);
    }

    // 依赖库
    auto chain = buildChain(mcRoot, vid);
    int ok = 0, skip = 0, fail = 0;
    QStringList failedNames;
    QVector<Job> jobs;
    for (const auto &kv : chain) {
        const QJsonArray libs = kv.second.value("libraries").toArray();
        for (const auto &lv : libs) {
            const QJsonObject lib = lv.toObject();
            if (!rulesAllow(lib))
                continue;
            const QJsonObject art = lib.value("downloads").toObject()
                                        .value("artifact").toObject();
            QString path = art.value("path").toString();
            if (path.isEmpty())
                path = libraryRelPath(lib.value("name").toString());
            if (path.isEmpty())
                continue;
            const QString dest = joinPath(joinPath(mcRoot, "libraries"), path);
            if (fileExists(dest) && fileSize(dest) > 0) { ++skip; continue; }
            Job j;
            j.url1 = kLibrariesUrl + path;
            j.url2 = kLibrariesMirror + path;
            j.dest = dest;
            j.sha1 = art.value("sha1").toString();
            jobs << j;
        }
    }
    if (!jobs.isEmpty()) {
        const int total = jobs.size();
        QAtomicInt done{0};
        QtConcurrent::blockingMap(jobs, [&](Job &j) {
            const QString st = dl.downloadAny({j.url1, j.url2}, j.dest, j.sha1);
            if (st == "ok") ok++;
            else if (st == "fail") fail++;
            else skip++;
            const int d = done.fetchAndAddOrdered(1) + 1;
            prog(15 + 45 * d / qMax(1, total));
        });
    }

    // 资产索引 + logging 配置
    QString idxId, idxUrl, idxSha;
    for (const auto &kv : chain) {
        const QJsonObject ai = kv.second.value("assetIndex").toObject();
        if (!ai.value("id").toString().isEmpty() && !ai.value("url").toString().isEmpty()) {
            idxId = ai.value("id").toString();
            idxUrl = ai.value("url").toString();
            idxSha = ai.value("sha1").toString();
            break;
        }
    }
    if (!idxId.isEmpty()) {
        dl.downloadAny({kAssetsMirror + "indexes/" + idxId + ".json",
                        kAssetsMirror + "indexes/" + idxId + ".json", idxUrl},
                       joinPath(joinPath(joinPath(mcRoot, "assets"), "indexes"), idxId + ".json"),
                       idxSha);
    }
    for (const auto &kv : chain) {
        const QJsonObject lf = kv.second.value("logging").toObject()
                                   .value("client").toObject().value("file").toObject();
        if (lf.value("id").toString().isEmpty() || lf.value("url").toString().isEmpty())
            continue;
        dl.download(lf.value("url").toString(),
                    joinPath(joinPath(joinPath(mcRoot, "assets"), "log_configs"),
                             lf.value("id").toString()),
                    lf.value("sha1").toString());
        break;
    }
    prog(62);

    // 加载器
    QString extra;
    QString finalVid = vid;
    if (!loaderKey.isEmpty() && loaderKey != "原版" && loaderKey != "vanilla") {
        log(QString("  开始安装加载器：%1").arg(loaderKey));
        LoaderResult lr = installLoader(mcRoot, vid, loaderKey, loaderVersion,
                                        customName, dl, log, prog);
        extra = "\n" + lr.summary;
        if (!lr.versionId.isEmpty())
            finalVid = lr.versionId;
    }

    // 自动补全（含版本 json 修正 + Java 运行时）
    log("安装完成，开始自动补全缺失文件…");
    const QString comp = completeVersion(mcRoot, finalVid, dl, log, prog);

    QString body;
    if (fail == 0)
        body = QString("新下载 %1 个依赖，%2 个已存在").arg(ok).arg(skip);
    else
        body = QString("依赖库：新增 %1 / 已存在 %2 / 失败 %3").arg(ok).arg(skip).arg(fail);
    return QString("版本 %1 已就绪\n\n本体：已下载\n%2%3\n\n%4")
        .arg(finalVid, body, extra, comp);
}

// ---------------------------------------------------------------- 补全
QString completeVersion(const QString &mcRoot, const QString &vid,
                        Downloader &dl, const LogFn &log, const ProgFn &prog)
{
    ensureMcStructure(mcRoot);
    auto chain = buildChain(mcRoot, vid);
    if (chain.isEmpty())
        return QString("找不到版本 %0 的本地信息，无法补全").arg(vid);

    log(QString("开始补全版本 %1：缺失文件自动下载，已存在则跳过…").arg(vid));

    QVector<Job> jobs;
    for (const auto &kv : chain) {
        const QJsonObject cli = kv.second.value("downloads").toObject()
                                    .value("client").toObject();
        if (!cli.value("url").toString().isEmpty()) {
            const QString jarname = kv.second.value("jar").toString(kv.first);
            jobs << Job{cli.value("url").toString(), QString(),
                        joinPath(joinPath(joinPath(mcRoot, "versions"), jarname),
                                 jarname + ".jar"),
                        cli.value("sha1").toString(),
                        static_cast<qint64>(cli.value("size").toDouble(-1))};
        }
        for (const auto &lv : kv.second.value("libraries").toArray()) {
            const QJsonObject lib = lv.toObject();
            if (!rulesAllow(lib))
                continue;
            const QJsonObject art = lib.value("downloads").toObject()
                                        .value("artifact").toObject();
            QString path = art.value("path").toString();
            if (path.isEmpty())
                path = libraryRelPath(lib.value("name").toString());
            if (path.isEmpty())
                continue;
            jobs << Job{kLibrariesUrl + path, kLibrariesMirror + path,
                        joinPath(joinPath(mcRoot, "libraries"), path),
                        art.value("sha1").toString(),
                        static_cast<qint64>(art.value("size").toDouble(-1))};
        }
        const QJsonObject lf = kv.second.value("logging").toObject()
                                   .value("client").toObject().value("file").toObject();
        if (!lf.value("id").toString().isEmpty()) {
            jobs << Job{lf.value("url").toString(), QString(),
                        joinPath(joinPath(joinPath(mcRoot, "assets"), "log_configs"),
                                 lf.value("id").toString()),
                        lf.value("sha1").toString(),
                        static_cast<qint64>(lf.value("size").toDouble(-1))};
        }
    }

    // 资产索引（沿继承链找第一个声明的）
    QString idxId, idxUrl, idxSha;
    for (const auto &kv : chain) {
        const QJsonObject ai = kv.second.value("assetIndex").toObject();
        if (!ai.value("id").toString().isEmpty() && !ai.value("url").toString().isEmpty()) {
            idxId = ai.value("id").toString();
            idxUrl = ai.value("url").toString();
            idxSha = ai.value("sha1").toString();
            break;
        }
    }
    const QString idxPath = idxId.isEmpty()
        ? QString()
        : joinPath(joinPath(joinPath(mcRoot, "assets"), "indexes"), idxId + ".json");
    if (!idxPath.isEmpty())
        jobs << Job{kAssetsMirror + "indexes/" + idxId + ".json", idxUrl,
                    idxPath, idxSha, -1};

    int ok = 0, skip = 0, fail = 0;
    QStringList failed;
    if (!jobs.isEmpty()) {
        const int total = jobs.size();
        QAtomicInt done{0};
        QtConcurrent::blockingMap(jobs, [&](Job &j) {
            const QString st = j.url2.isEmpty()
                ? dl.download(j.url1, j.dest, j.sha1, j.size)
                : dl.downloadAny({j.url1, j.url2}, j.dest, j.sha1, j.size);
            if (st == "ok") ok++;
            else if (st == "fail") { fail++; failed << QFileInfo(j.dest).fileName(); }
            else skip++;
            const int d = done.fetchAndAddOrdered(1) + 1;
            prog(50 * d / qMax(1, total));
        });
    }

    // 资产对象
    if (!idxPath.isEmpty() && fileExists(idxPath)) {
        bool okj = false;
        const QJsonObject idx = readJson(idxPath, &okj);
        if (okj) {
            QVector<Job> objs;
            const QJsonObject objects = idx.value("objects").toObject();
            for (auto it = objects.begin(); it != objects.end(); ++it) {
                const QString hash = it.value().toObject().value("hash").toString();
                if (hash.isEmpty())
                    continue;
                const QString dest = joinPath(joinPath(joinPath(joinPath(mcRoot, "assets"),
                                                               "objects"), hash.left(2)), hash);
                if (fileExists(dest) && fileSize(dest) > 0)
                    continue;
                objs << Job{kAssetsMirror + "objects/" + hash.left(2) + "/" + hash,
                            kAssetsUrl + hash.left(2) + "/" + hash, dest, hash, -1};
            }
            if (!objs.isEmpty()) {
                log(QString("  补资产对象 %1 个…").arg(objs.size()));
                const int total = objs.size();
                QAtomicInt done{0};
                QtConcurrent::blockingMap(objs, [&](Job &j) {
                    const QString st = dl.downloadAny({j.url1, j.url2}, j.dest, j.sha1);
                    if (st == "ok") ok++;
                    else if (st == "fail") fail++;
                    else skip++;
                    const int d = done.fetchAndAddOrdered(1) + 1;
                    prog(50 + 45 * d / qMax(1, total));
                });
            }
        }
    }

    // 版本 json 修正（jar 字段 / 本体库 / patched jar）
    const QString fixMsg = fixVersionJson(mcRoot, vid, log);

    // Java 运行时
    QString javaMsg;
    QJsonObject jv;
    for (const auto &kv : chain) {
        if (kv.second.value("javaVersion").toObject().isEmpty())
            continue;
        jv = kv.second.value("javaVersion").toObject();
        break;
    }
    if (!jv.value("component").toString().isEmpty()) {
        javaMsg = ensureJavaRuntime(mcRoot, jv.value("component").toString(),
                                    jv.value("majorVersion").toInt(), dl, log);
    }

    prog(100);
    QString summary = QString("文件补全完成：版本 %1\n新增 %2 / 已存在 %3 / 失败 %4")
                          .arg(vid).arg(ok).arg(skip).arg(fail);
    if (!fixMsg.isEmpty()) summary += "\n" + fixMsg;
    if (!javaMsg.isEmpty()) summary += "\n" + javaMsg;
    if (!failed.isEmpty())
        summary += "\n失败项（可重试）: " + failed.mid(0, 8).join(", ");
    log(summary);
    return summary;
}

// ---------------------------------------------------------------- Java 运行时
QString ensureJavaRuntime(const QString &mcRoot, const QString &component,
                          int major, Downloader &dl, const LogFn &log)
{
    if (component.isEmpty())
        return QString();
    const QString base = joinPath(joinPath(joinPath(mcRoot, "runtime"), component), kJavaPlatform);
    const QString root = joinPath(base, component);
    const QString exe = joinPath(joinPath(root, "bin"), "java.exe");
    if (fileExists(exe))
        return QString("Java %1 运行时已存在").arg(major);

    QJsonObject all;
    QString err;
    for (const QString &u : {kJavaRuntimeMirror, kJavaRuntimeIndex}) {
        all = httpGetJson(u, 30000, &err);
        if (!all.isEmpty())
            break;
    }
    if (all.isEmpty())
        return "Java 运行时清单获取失败（网络不可达，可稍后重试补全）";

    const QJsonArray entries = all.value(kJavaPlatform).toObject()
                                  .value(component).toArray();
    if (entries.isEmpty())
        return QString("官方清单里没有 %1 / %2 运行时").arg(kJavaPlatform, component);
    const QString manUrl = entries.at(0).toObject().value("manifest").toObject()
                               .value("url").toString();
    if (manUrl.isEmpty())
        return "Java 运行时 manifest 地址缺失";

    const QJsonObject man = httpGetJson(manUrl, 40000, &err);
    const QJsonObject files = man.value("files").toObject();
    if (files.isEmpty())
        return QString("Java 运行时 manifest 下载失败: %1").arg(err);

    QVector<Job> jobs;
    for (auto it = files.begin(); it != files.end(); ++it) {
        const QJsonObject meta = it.value().toObject();
        if (meta.value("type").toString("file") != "file")
            continue;
        const QJsonObject raw = meta.value("downloads").toObject().value("raw").toObject();
        if (raw.value("url").toString().isEmpty())
            continue;
        jobs << Job{raw.value("url").toString(), QString(),
                    joinPath(root, it.key()), raw.value("sha1").toString(),
                    static_cast<qint64>(raw.value("size").toDouble(-1))};
    }
    if (jobs.isEmpty())
        return "Java 运行时清单里没有可下载文件";

    log(QString("  正在补 Java %1 运行时（%2 个文件，约 180MB，请稍候）…")
            .arg(major).arg(jobs.size()));
    int ok = 0, skip = 0, fail = 0;
    QAtomicInt done{0};
    QtConcurrent::blockingMap(jobs, [&](Job &j) {
        const QString st = dl.download(j.url1, j.dest, j.sha1, j.size);
        if (st == "ok") ok++;
        else if (st == "fail") fail++;
        else skip++;
        const int d = done.fetchAndAddOrdered(1) + 1;
        Q_UNUSED(d);
    });

    QString msg = QString("Java %1 运行时：新增 %2 / 已存在 %3 / 失败 %4")
                      .arg(major).arg(ok).arg(skip).arg(fail);
    msg += fileExists(exe) ? "\n  Java 已就位：" + exe
                           : "\n  未生成 java.exe，可能是下载失败，请重试补全";
    log("  " + msg.replace("\n", "\n  "));
    return msg;
}

} // namespace sp
