#include "loaders.h"
#include "downloader.h"
#include "util.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStringConverter>
#include <QThread>

namespace sp {

namespace {
const QString kForgeMavenBmcl = "https://bmclapi2.bangbang93.com/maven/net/minecraftforge/forge";
const QString kForgeMaven     = "https://maven.minecraftforge.net/net/minecraftforge/forge";
const QString kNeoMavenBmcl   = "https://bmclapi2.bangbang93.com/maven/net/neoforged/neoforge";
const QString kNeoMaven       = "https://maven.neoforged.net/releases/net/neoforged/neoforge";
const QString kMavenMirror    = "https://bmclapi2.bangbang93.com/maven/";

QString argValue(const QJsonObject &json, const QString &key)
{
    const QJsonArray args = json.value("arguments").toObject().value("game").toArray();
    for (int i = 0; i + 1 < args.size(); ++i) {
        if (args.at(i).toString() == key)
            return args.at(i + 1).toString();
    }
    return QString();
}

QStringList allLibraryNames(const QJsonObject &json)
{
    QStringList out;
    const QJsonArray libs = json.value("libraries").toArray();
    for (const auto &v : libs)
        out << v.toObject().value("name").toString();
    return out;
}

bool runInstaller(const QString &javaExe, const QString &jar,
                  const QString &mcRoot, const QString &mirror,
                  QString *output)
{
    QProcess p;
    p.setWorkingDirectory(mcRoot);
    p.setProcessChannelMode(QProcess::MergedChannels);
    QStringList args{"-jar", jar, "--installClient", mcRoot};
    if (!mirror.isEmpty())
        args << "--mirror" << mirror;
    p.start(javaExe, args);
    if (!p.waitForStarted(15000))
        return false;
    p.waitForFinished(900000);           // 最多 15 分钟
    if (output)
        *output = QString::fromUtf8(p.readAll());
    return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}
} // namespace

QString neoforgePrefix(const QString &mcVersion)
{
    const QStringList p = mcVersion.split('.');
    if (p.size() >= 2 && p[0] == "1")
        return QString::number(p[1].toInt()) + ".";
    return mcVersion + ".";
}

QStringList neoforgeVersions(const QString &mcVersion)
{
    const QString pref = neoforgePrefix(mcVersion);
    const QStringList metas{
        "https://bmclapi2.bangbang93.com/maven/net/neoforged/neoforge/maven-metadata.xml",
        "https://maven.neoforged.net/releases/net/neoforged/neoforge/maven-metadata.xml"};
    for (const QString &u : metas) {
        QString err;
        const QByteArray xml = httpGet(u, 25000, &err);
        if (xml.isEmpty())
            continue;
        const QString text = QString::fromUtf8(xml);
        static const QRegularExpression re("<version>([^<]+)</version>");
        QStringList hits;
        auto it = re.globalMatch(text);
        while (it.hasNext()) {
            const QString v = it.next().captured(1);
            if (v.startsWith(pref))
                hits << v;
        }
        if (!hits.isEmpty())
            return hits;
    }
    return {};
}

QStringList installedVersions(const QString &mcRoot)
{
    QStringList out;
    QDir dir(joinPath(mcRoot, "versions"));
    if (!dir.exists())
        return out;
    const auto list = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const auto &fi : list) {
        if (fi.isDir())
            out << fi.fileName();
    }
    return out;
}

// ------------------------------------------------------------ 加载器安装
LoaderResult installLoader(const QString &mcRoot, const QString &game,
                           const QString &key, const QString &verOverride,
                           const QString &customName, Downloader &dl,
                           const LogFn &log, const ProgFn &prog)
{
    LoaderResult r;
    const QString k = key.toLower();

    // ---------- Fabric / Quilt：纯 HTTP 拉 profile ----------
    if (k == "fabric" || k == "quilt") {
        const QString base = (k == "fabric")
            ? "https://meta.fabricmc.net/v2/versions/loader"
            : "https://meta.quiltmc.org/v3/versions/loader";
        QString loaderVer = verOverride;
        if (loaderVer.isEmpty()) {
            QString err;
            const QJsonArray arr = httpGetJsonArray(QString("%1/%2").arg(base, game), 40000, &err);
            if (arr.isEmpty()) {
                r.summary = QString("%1 没有 %2 的可用加载器版本").arg(k, game);
                return r;
            }
            QStringList vs;
            for (const auto &v : arr)
                vs << v.toObject().value("loader").toObject().value("version").toString();
            loaderVer = pickLatestStable(vs);
        }

        QString err;
        const QJsonObject profile =
            httpGetJson(QString("%1/%2/%3/profile/json").arg(base, game, loaderVer), 40000, &err);
        if (profile.isEmpty()) {
            r.summary = QString("%1 加载器 profile 获取失败: %2").arg(k, err);
            return r;
        }
        QJsonObject data = profile;
        QString vid = data.value("id").toString(
            QString("%1-loader-%2-%3").arg(k, loaderVer, game));
        if (!customName.isEmpty())
            vid = customName;
        data["id"] = vid;

        const QString vdir = joinPath(joinPath(mcRoot, "versions"), vid);
        ensureDir(vdir);
        writeJson(joinPath(vdir, vid + ".json"), data);
        r.versionId = vid;

        const QJsonArray libs = data.value("libraries").toArray();
        int ok = 0, skip = 0, fail = 0;
        int i = 0;
        for (const auto &lv : libs) {
            const QJsonObject lib = lv.toObject();
            QString path = lib.value("downloads").toObject().value("artifact")
                               .toObject().value("path").toString();
            if (path.isEmpty())
                path = libraryRelPath(lib.value("name").toString());
            if (path.isEmpty())
                continue;

            QString url = lib.value("downloads").toObject().value("artifact")
                              .toObject().value("url").toString();
            if (url.isEmpty()) {
                QString baseUrl = lib.value("url").toString().trimmed();
                if (baseUrl.isEmpty())
                    continue;
                url = baseUrl.endsWith(".jar", Qt::CaseInsensitive)
                          ? baseUrl
                          : baseUrl.endsWith('/') ? baseUrl + path : baseUrl + "/" + path;
            }
            const QString sha1 = lib.value("sha1").toString();
            const QString st = dl.downloadAny({url, kLibrariesMirror + path},
                                              joinPath(joinPath(mcRoot, "libraries"), path), sha1);
            if (st == "ok") ++ok;
            else if (st == "skip") ++skip;
            else ++fail;
            prog(10 + 80 * (++i) / qMax(1, libs.size()));
        }
        r.summary = QString("已装 %1 loader %2 → 版本 %3（依赖 新增 %4/跳过 %5/失败 %6）")
                        .arg(k, loaderVer, vid).arg(ok).arg(skip).arg(fail);
        prog(100);
        return r;
    }

    // ---------- Forge / NeoForge：调用官方安装器 ----------
    QString ver = verOverride;
    QString label;
    QString installerUrl;
    if (k == "forge") {
        if (ver.isEmpty()) {
            QString err;
            const QJsonObject promos = httpGetJson(
                "https://files.minecraftforge.net/net/minecraftforge/forge/"
                "promotions_slim.json", 25000, &err).value("promos").toObject();
            ver = promos.value(game + "-recommended").toString();
            if (ver.isEmpty())
                ver = promos.value(game + "-latest").toString();
            if (ver.isEmpty()) {
                r.summary = QString("Forge 还没有 %1 的构建").arg(game);
                return r;
            }
        }
        const QString full = game + "-" + ver;
        label = "Forge " + full;
        const QString rel = QString("%1/forge-%1-installer.jar").arg(full);
        installerUrl = kForgeMavenBmcl + "/" + rel;
    } else {
        if (ver.isEmpty()) {
            QStringList vers = neoforgeVersions(game);
            if (vers.isEmpty()) {
                r.summary = QString("NeoForge 还没有 %1 的构建（或版本列表获取失败，请检查网络后重试）")
                                .arg(game);
                return r;
            }
            ver = pickLatestStable(vers);
        }
        label = "NeoForge " + ver;
        const QString rel = QString("%1/neoforge-%1-installer.jar").arg(ver);
        installerUrl = kNeoMavenBmcl + "/" + rel;
    }

    // 需要 Java：Forge 17+，NeoForge 21+（26.x 实际要 25，取本机最高版本）
    const int minMajor = (k == "neoforge") ? 21 : 17;
    const JavaInfo java = findJava(mcRoot, minMajor);
    if (java.path.isEmpty()) {
        r.summary = QString("%1 需要 Java %2+，但本机没找到。\n"
                            "解决办法：先用 PCL CE 启动一次新版原版游戏让它自动下载 Java，"
                            "或自行安装 JDK 并加入 PATH/JAVA_HOME。")
                        .arg(label).arg(minMajor);
        return r;
    }

    const QString tmpDir = joinPath(mcRoot, ".surplay_tmp");
    ensureDir(tmpDir);
    const QString jar = joinPath(tmpDir, k + "-installer.jar");
    log(QString("  下载 %1 安装器…").arg(label));
    if (dl.download(installerUrl, jar) == "fail") {
        r.summary = label + " installer 下载失败（所有源均不可用）";
        return r;
    }
    prog(20);
    log(QString("  运行 %1 安装器（可能几分钟，请耐心等）…").arg(label));
    QString out;
    const bool ok = runInstaller(java.path, jar, mcRoot, kMavenMirror, &out);
    QFile::remove(jar);
    prog(80);
    if (!ok) {
        r.summary = QString("%1 安装器返回失败：%2")
                        .arg(label, out.right(200).trimmed());
        return r;
    }

    // 安装器自己决定版本夹名（如 26.1-forge-62.0.9），扫一下最新生成的那个
    QString vid;
    QDir vdirRoot(joinPath(mcRoot, "versions"));
    qint64 newest = 0;
    for (const auto &fi : vdirRoot.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString name = fi.fileName();
        if (!name.contains(ver) || !name.contains("forge", Qt::CaseInsensitive))
            continue;
        if (!fileExists(joinPath(fi.absoluteFilePath(), name + ".json")))
            continue;
        if (fi.lastModified().toMSecsSinceEpoch() > newest) {
            newest = fi.lastModified().toMSecsSinceEpoch();
            vid = name;
        }
    }
    if (vid.isEmpty())
        vid = (k == "neoforge") ? ("neoforge-" + ver) : (game + "-forge-" + ver);

    const QString fixMsg = fixVersionJson(mcRoot, vid, log);
    r.versionId = vid;
    r.summary = QString("%1 安装完成（版本 %2 已生成）").arg(label, vid);
    if (!fixMsg.isEmpty())
        r.summary += "\n" + fixMsg;
    prog(100);
    return r;
}

// ------------------------------------------------------------ 版本 json 修正
QString fixVersionJson(const QString &mcRoot, const QString &vid, const LogFn &log)
{
    const QString vdir = joinPath(joinPath(mcRoot, "versions"), vid);
    const QString vjson = joinPath(vdir, vid + ".json");
    bool ok = false;
    QJsonObject d = readJson(vjson, &ok);
    if (!ok)
        return QString();
    const QString parent = d.value("inheritsFrom").toString();
    if (parent.isEmpty())
        return QString();                 // 扁平化实例，自包含，不动

    QString nfVer = argValue(d, "--fml.neoForgeVersion");
    QString forgeVer = argValue(d, "--fml.forgeVersion");
    QString mcVer = argValue(d, "--fml.mcVersion");
    QString nfBuild = argValue(d, "--fml.neoFormVersion");
    if (mcVer.isEmpty()) mcVer = parent;

    // 现代 Forge/NeoForge 的 json 往往不带 --fml.*Version，从 libraries 兜底推断
    const QStringList names = allLibraryNames(d);
    if (nfVer.isEmpty()) {
        for (const QString &n : names)
            if (n.startsWith("net.neoforged:neoforge:")) { nfVer = n.split(':').value(2); break; }
    }
    if (forgeVer.isEmpty()) {
        for (const QString &n : names) {
            if (n.startsWith("net.minecraftforge:forge:") && n.endsWith(":universal")) {
                const QString full = n.split(':').value(2);
                if (full.contains('-'))
                    forgeVer = full.section('-', 1);
                break;
            }
        }
    }

    QJsonArray libs = d.value("libraries").toArray();
    QStringList notes;
    bool dirty = false;
    auto hasLib = [&](const QString &coord) {
        for (const auto &v : libs)
            if (v.toObject().value("name").toString() == coord)
                return true;
        return false;
    };
    const QString strayJar = joinPath(vdir, vid + ".jar");

    // 1) 游戏 jar：NeoForge 不能放 <id>.jar（会被判 dev jar）；Forge 必须放 patched client
    if (!forgeVer.isEmpty() && nfVer.isEmpty()) {
        if (d.contains("jar")) {
            d.remove("jar");
            dirty = true;
            notes << "移除 jar 字段";
        }
        const QString full = mcVer + "-" + forgeVer;
        const QString cj = joinPath(mcRoot, "libraries/net/minecraftforge/forge/" + full
                                     + "/forge-" + full + "-client.jar");
        if (fileExists(cj) && !fileExists(strayJar)) {
            if (QFile::copy(cj, strayJar))
                notes << "版本 jar = patched client";
        }
    } else {
        if (d.value("jar").toString() != parent) {
            d["jar"] = parent;
            dirty = true;
            notes << "jar→" + parent;
        }
        if (fileExists(strayJar)) {
            if (QFile::remove(strayJar))
                notes << "删除多余 " + vid + ".jar";
        }
    }

    // 2) 本体库
    if (!nfVer.isEmpty() || !forgeVer.isEmpty()) {
        QString rel, coord;
        if (!nfVer.isEmpty()) {
            rel = QString("net/neoforged/neoforge/%1/neoforge-%1-universal.jar").arg(nfVer);
            coord = QString("net.neoforged:neoforge:%1:universal").arg(nfVer);
        } else {
            const QString full = mcVer + "-" + forgeVer;
            rel = QString("net/minecraftforge/forge/%1/forge-%1-universal.jar").arg(full);
            coord = QString("net.minecraftforge:forge:%1:universal").arg(full);
        }
        const QString uf = joinPath(joinPath(mcRoot, "libraries"), rel);
        if (fileExists(uf) && !hasLib(coord)) {
            QJsonObject art;
            art["path"] = rel;
            art["sha1"] = sha1File(uf);
            art["size"] = static_cast<double>(fileSize(uf));
            art["url"] = kMavenMirror + rel;
            QJsonObject dlObj; dlObj["artifact"] = art;
            QJsonObject lib; lib["name"] = coord; lib["downloads"] = dlObj;
            libs.append(lib);
            dirty = true;
            notes << "补本体库";
        }
    }

    // 3) NeoForge 26.x：patched 客户端放到 FML 期望的坐标，并注入 Minecraft-Dists
    if (!nfVer.isEmpty()) {
        const QString coordVer = nfBuild.isEmpty() ? nfVer : mcVer + "-" + nfBuild;
        const QString prel = QString("net/neoforged/minecraft-client-patched/%1/"
                                     "minecraft-client-patched-%1.jar").arg(coordVer);
        const QString pj = joinPath(joinPath(mcRoot, "libraries"), prel);
        const QString src = joinPath(mcRoot, "libraries/net/neoforged/minecraft-client-patched/"
                                     + nfVer + "/minecraft-client-patched-" + nfVer + ".jar");
        if (!fileExists(pj) && fileExists(src)) {
            ensureDir(QFileInfo(pj).absolutePath());
            if (QFile::copy(src, pj))
                notes << "patched→" + coordVer;
        }
        if (fileExists(pj)) {
            // FML 用 MANIFEST 里的 Minecraft-Dists 区分生产/开发环境
            const QString tmpJar = pj + ".tmp";
            if (rewriteJarManifest(pj, tmpJar, "Minecraft-Dists: client")) {
                QFile::remove(pj);
                QFile::rename(tmpJar, pj);
            }
            const QString pcoord = "net.neoforged:minecraft-client-patched:" + coordVer;
            const QString sha = sha1File(pj);
            bool updated = false;
            for (int i = 0; i < libs.size(); ++i) {
                QJsonObject lib = libs.at(i).toObject();
                if (lib.value("name").toString() != pcoord)
                    continue;
                QJsonObject dlObj = lib.value("downloads").toObject();
                QJsonObject art = dlObj.value("artifact").toObject();
                if (art.value("sha1").toString() != sha) {
                    art["path"] = prel;
                    art["sha1"] = sha;
                    art["size"] = static_cast<double>(fileSize(pj));
                    dlObj["artifact"] = art;
                    lib["downloads"] = dlObj;
                    libs.replace(i, lib);
                    notes << "更新 patched 库";
                }
                updated = true;
                break;
            }
            if (!updated) {
                QJsonObject art;
                art["path"] = prel;
                art["sha1"] = sha;
                art["size"] = static_cast<double>(fileSize(pj));
                art["url"] = kMavenMirror + prel;
                QJsonObject dlObj; dlObj["artifact"] = art;
                QJsonObject lib; lib["name"] = pcoord; lib["downloads"] = dlObj;
                libs.append(lib);
                notes << "补 patched 库";
            }
            dirty = true;
        }
    }

    if (dirty) {
        d["libraries"] = libs;
        writeJson(vjson, d);
    }
    if (notes.isEmpty())
        return QString();
    const QString msg = "版本已修正（" + notes.join("、") + "）";
    if (log) log("  " + msg);
    return msg;
}

} // namespace sp
