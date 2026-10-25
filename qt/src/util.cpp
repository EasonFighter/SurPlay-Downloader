#include "util.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>

namespace sp {

const QString kMojangManifest   = "https://piston-meta.mojang.com/mc/game/version_manifest_v2.json";
const QString kLibrariesUrl     = "https://libraries.minecraft.net/";
const QString kLibrariesMirror  = "https://bmclapi2.bangbang93.com/maven/";
const QString kAssetsUrl        = "https://resources.download.minecraft.net/";
const QString kAssetsMirror     = "https://bmclapi2.bangbang93.com/assets/";
const QString kModrinthApi      = "https://api.modrinth.com/v2";
const QString kJavaRuntimeIndex =
    "https://launchermeta.mojang.com/v1/products/java-runtime/"
    "2ec0cc96c44e5a76b9c8b7c39df7210883d12871/all.json";
const QString kJavaRuntimeMirror =
    "https://bmclapi2.bangbang93.com/v1/products/java-runtime/"
    "2ec0cc96c44e5a76b9c8b7c39df7210883d12871/all.json";
const QString kJavaPlatform     = "windows-x64";
const QString kUserAgent        = "SurPlayDownloader/1.0 (Qt)";
const QString kDefaultMcDir     = "E:/Eason(单独版)/cm/CE/.minecraft";

// ---------------------------------------------------------------- 小工具
QByteArray sha1Bytes(const QByteArray &data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex();
}

QString sha1File(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    QCryptographicHash h(QCryptographicHash::Sha1);
    if (!h.addData(&f))
        return QString();
    return QString::fromLatin1(h.result().toHex());
}

QString libraryRelPath(const QString &name)
{
    QStringList p = name.split(':');
    if (p.size() < 3)
        return QString();
    QString g = p[0], a = p[1], v = p[2];
    QString cls = p.size() > 3 ? p[3] : QString();
    QString file = a + "-" + v + (cls.isEmpty() ? "" : "-" + cls) + ".jar";
    return g.replace('.', '/') + "/" + a + "/" + v + "/" + file;
}

bool ensureDir(const QString &path)
{
    if (path.isEmpty())
        return false;
    QDir d(path);
    return d.exists() || QDir().mkpath(path);
}

bool writeJson(const QString &path, const QJsonObject &obj)
{
    QFileInfo fi(path);
    ensureDir(fi.absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    return true;
}

QJsonObject readJson(const QString &path, bool *ok)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (ok) *ok = false;
        return {};
    }
    QJsonParseError e{};
    auto doc = QJsonDocument::fromJson(f.readAll(), &e);
    if (ok) *ok = (e.error == QJsonParseError::NoError && doc.isObject());
    return doc.object();
}

QString joinPath(const QString &a, const QString &b)
{
    if (a.isEmpty()) return b;
    if (b.isEmpty()) return a;
    return QDir(a).filePath(b);
}

bool fileExists(const QString &path) { return QFileInfo::exists(path); }

qint64 fileSize(const QString &path) { return QFileInfo(path).size(); }

static QList<int> numericParts(const QString &v)
{
    QList<int> out;
    static const QRegularExpression re("(\\d+)");
    auto it = re.globalMatch(v);
    while (it.hasNext())
        out << it.next().captured(1).toInt();
    return out;
}

static bool isPreRelease(const QString &v)
{
    const QString s = v.toLower();
    return s.contains("beta") || s.contains("alpha") || s.contains("rc")
        || s.contains("snapshot") || s.contains("pre");
}

QString pickLatestStable(const QStringList &versions)
{
    QStringList pool;
    for (const auto &v : versions)
        if (!isPreRelease(v))
            pool << v;
    if (pool.isEmpty())
        pool = versions;
    QString best;
    QList<int> bestKey;
    for (const auto &v : pool) {
        const QList<int> k = numericParts(v);
        if (best.isEmpty() || k > bestKey) {
            best = v;
            bestKey = k;
        }
    }
    return best;
}

int versionMajor(const QString &mcVersion)
{
    const QStringList p = mcVersion.split('.');
    if (p.size() >= 2 && p[0] == "1")
        return p[1].toInt();
    return p.isEmpty() ? 0 : p[0].toInt();
}

// ---------------------------------------------------------------- HTTP
QByteArray httpGet(const QString &url, int timeoutMs, QString *err, int redirects)
{
    // 每个线程一个 manager：并发下载时 QNetworkAccessManager 不能跨线程共享
    thread_local QNetworkAccessManager *nam = nullptr;
    if (!nam) {
        nam = new QNetworkAccessManager();
        nam->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
    }
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(timeoutMs);

    QNetworkReply *reply = nam->get(req);
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    bool timedOut = false;
    QObject::connect(&timer, &QTimer::timeout, &loop, [&]() {
        timedOut = true;
        reply->abort();
        loop.quit();
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timer.start(timeoutMs + 2000);
    loop.exec();

    QByteArray data;
    if (reply->error() == QNetworkReply::NoError) {
        data = reply->readAll();
    } else if (err) {
        *err = timedOut ? QStringLiteral("超时") : reply->errorString();
    }
    reply->deleteLater();
    return data;
}

QByteArray httpGetRange(const QString &url, qint64 first, qint64 last,
                        int *httpStatus, int timeoutMs)
{
    thread_local QNetworkAccessManager *nam = nullptr;
    if (!nam)
        nam = new QNetworkAccessManager();

    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setRawHeader("Range", QString("bytes=%1-%2").arg(first).arg(last).toUtf8());
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(timeoutMs);

    QNetworkReply *reply = nam->get(req);
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, [&]() { reply->abort(); loop.quit(); });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timer.start(timeoutMs + 2000);
    loop.exec();

    QByteArray data;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (httpStatus) *httpStatus = status;
    if (reply->error() == QNetworkReply::NoError || status == 206)
        data = reply->readAll();
    reply->deleteLater();
    return data;
}

qint64 httpContentLength(const QString &url, int timeoutMs)
{
    thread_local QNetworkAccessManager *nam = nullptr;
    if (!nam)
        nam = new QNetworkAccessManager();
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setRawHeader("Range", "bytes=0-0");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(timeoutMs);
    QNetworkReply *reply = nam->get(req);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    qint64 total = -1;
    const QByteArray cr = reply->rawHeader("Content-Range");
    if (!cr.isEmpty()) {
        const int slash = cr.lastIndexOf('/');
        if (slash > 0) total = cr.mid(slash + 1).trimmed().toLongLong();
    }
    if (total < 0)
        total = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
    reply->deleteLater();
    return total > 0 ? total : -1;
}

QJsonObject httpGetJson(const QString &url, int timeoutMs, QString *err)
{
    QString e;
    const QByteArray d = httpGet(url, timeoutMs, &e);
    if (d.isEmpty()) {
        if (err) *err = e;
        return {};
    }
    QJsonParseError pe{};
    auto doc = QJsonDocument::fromJson(d, &pe);
    if (!doc.isObject()) {
        if (err) *err = QStringLiteral("JSON 解析失败");
        return {};
    }
    return doc.object();
}

QJsonArray httpGetJsonArray(const QString &url, int timeoutMs, QString *err)
{
    QString e;
    const QByteArray d = httpGet(url, timeoutMs, &e);
    if (d.isEmpty()) {
        if (err) *err = e;
        return {};
    }
    QJsonParseError pe{};
    auto doc = QJsonDocument::fromJson(d, &pe);
    if (!doc.isArray()) {
        if (err) *err = QStringLiteral("JSON 解析失败");
        return {};
    }
    return doc.array();
}

// ---------------------------------------------------------------- Java
static int probeJavaMajor(const QString &exe)
{
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(exe, {"-version"});
    if (!p.waitForStarted(3000))
        return 0;
    if (!p.waitForFinished(6000)) {
        p.kill();
        return 0;
    }
    const QString out = QString::fromLocal8Bit(p.readAll());
    static const QRegularExpression re("version \"(\\d+)");
    auto m = re.match(out);
    if (m.hasMatch())
        return m.captured(1).toInt();
    static const QRegularExpression re2("(\\d+)\\.\\d+");
    auto m2 = re2.match(out);
    return m2.hasMatch() ? m2.captured(1).toInt() : 0;
}

QList<JavaInfo> findAllJava(const QString &mcRoot)
{
    QList<JavaInfo> out;
    QStringList cands;

    // 1) JAVA_HOME / PATH 常见位置
    const QString jh = qEnvironmentVariable("JAVA_HOME");
    if (!jh.isEmpty())
        cands << joinPath(jh, "bin/javaw.exe") << joinPath(jh, "bin/java.exe");

    // 2) .minecraft/runtime（本工具下载的官方运行时，PCL 也认）
    QDirIterator it(joinPath(mcRoot, "runtime"),
                    {"javaw.exe", "java.exe"}, QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
        cands << it.next();

    // 3) PCL 自身的 runtime 与常见安装目录
    QDirIterator it2(joinPath(QFileInfo(mcRoot).absolutePath(), "PCL/runtime"),
                     {"javaw.exe", "java.exe"}, QDir::Files,
                     QDirIterator::Subdirectories);
    while (it2.hasNext())
        cands << it2.next();

    for (const QString &c : {QString("C:/Program Files/Java"),
                             QString("C:/Program Files/Eclipse Adoptium"),
                             QString("C:/Program Files/Microsoft")}) {
        QDirIterator it3(c, {"javaw.exe"}, QDir::Files, QDirIterator::Subdirectories);
        int guard = 0;
        while (it3.hasNext() && guard++ < 200)
            cands << it3.next();
    }

    for (const QString &c : cands) {
        if (!fileExists(c))
            continue;
        const int major = probeJavaMajor(c);
        if (major > 0)
            out << JavaInfo{c, major};
    }
    return out;
}

JavaInfo findJava(const QString &mcRoot, int minMajor)
{
    QList<JavaInfo> all = findAllJava(mcRoot);
    JavaInfo best;
    for (const auto &j : all) {
        if (j.major >= minMajor && j.major > best.major)
            best = j;
    }
    return best;
}


// ---------------------------------------------------------------- ZIP 重写
namespace {

quint32 crc32Of(const QByteArray &data)
{
    static quint32 table[256];
    static bool init = false;
    if (!init) {
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        init = true;
    }
    quint32 crc = 0xFFFFFFFFu;
    for (char ch : data)
        crc = table[(crc ^ static_cast<quint8>(ch)) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

inline quint16 rd16(const QByteArray &b, int o)
{
    return static_cast<quint16>(static_cast<quint8>(b[o])
                                | (static_cast<quint8>(b[o + 1]) << 8));
}
inline quint32 rd32(const QByteArray &b, int o)
{
    return static_cast<quint32>(static_cast<quint8>(b[o]))
         | (static_cast<quint32>(static_cast<quint8>(b[o + 1])) << 8)
         | (static_cast<quint32>(static_cast<quint8>(b[o + 2])) << 16)
         | (static_cast<quint32>(static_cast<quint8>(b[o + 3])) << 24);
}
inline void wr16(QByteArray &b, quint16 v)
{
    b.append(static_cast<char>(v & 0xFF));
    b.append(static_cast<char>((v >> 8) & 0xFF));
}
inline void wr32(QByteArray &b, quint32 v)
{
    for (int i = 0; i < 4; ++i)
        b.append(static_cast<char>((v >> (8 * i)) & 0xFF));
}

struct ZEntry {
    QByteArray name;
    quint16 method = 0, time = 0, date = 0, flags = 0;
    quint32 crc = 0, compSize = 0, uncompSize = 0, localOff = 0;
    QByteArray raw;          // 原始（可能压缩的）数据
};

} // namespace

bool rewriteJarManifest(const QString &srcJar, const QString &dstJar,
                        const QString &extraHeaderLine)
{
    QFile in(srcJar);
    if (!in.open(QIODevice::ReadOnly))
        return false;
    const QByteArray buf = in.readAll();
    in.close();

    // 找 EOCD
    int eocd = -1;
    for (int i = buf.size() - 22; i >= 0 && i > buf.size() - 65558; --i) {
        if (rd32(buf, i) == 0x06054b50u) { eocd = i; break; }
    }
    if (eocd < 0)
        return false;
    const quint16 count = rd16(buf, eocd + 10);
    const quint32 cdOff = rd32(buf, eocd + 16);

    QList<ZEntry> entries;
    int p = static_cast<int>(cdOff);
    for (int i = 0; i < count; ++i) {
        if (rd32(buf, p) != 0x02014b50u)
            return false;
        ZEntry e;
        e.flags    = rd16(buf, p + 8);
        e.method   = rd16(buf, p + 10);
        e.time     = rd16(buf, p + 12);
        e.date     = rd16(buf, p + 14);
        e.crc      = rd32(buf, p + 16);
        e.compSize = rd32(buf, p + 20);
        e.uncompSize = rd32(buf, p + 24);
        const quint16 nameLen  = rd16(buf, p + 28);
        const quint16 extraLen = rd16(buf, p + 30);
        const quint16 cmtLen   = rd16(buf, p + 32);
        e.localOff = rd32(buf, p + 42);
        e.name = buf.mid(p + 46, nameLen);
        p += 46 + nameLen + extraLen + cmtLen;

        // 读本地头拿真实数据偏移
        const int lh = static_cast<int>(e.localOff);
        if (rd32(buf, lh) != 0x04034b50u)
            return false;
        const quint16 lNameLen  = rd16(buf, lh + 26);
        const quint16 lExtraLen = rd16(buf, lh + 28);
        const int dataOff = lh + 30 + lNameLen + lExtraLen;
        e.raw = buf.mid(dataOff, static_cast<int>(e.compSize));
        entries << e;
    }

    const QByteArray manifest = [&]() {
        QByteArray m = "Manifest-Version: 1.0\r\n";
        if (!extraHeaderLine.isEmpty())
            m += extraHeaderLine.toUtf8() + "\r\n";
        m += "\r\n";
        return m;
    }();

    QByteArray out;
    out.reserve(buf.size() + 256);
    QByteArray cd;
    for (ZEntry &e : entries) {
        const bool isManifest = (e.name == "META-INF/MANIFEST.MF");
        QByteArray data = e.raw;
        quint16 method = e.method;
        quint32 comp = e.compSize, uncomp = e.uncompSize, crc = e.crc;
        if (isManifest) {
            data = manifest;
            method = 0;
            comp = uncomp = static_cast<quint32>(data.size());
            crc = crc32Of(data);
        }
        const quint32 localOff = static_cast<quint32>(out.size());
        // 本地头
        wr32(out, 0x04034b50u);
        wr16(out, 20);
        wr16(out, static_cast<quint16>(e.flags & ~0x0008));   // 清 data descriptor 位
        wr16(out, method);
        wr16(out, e.time);
        wr16(out, e.date);
        wr32(out, crc);
        wr32(out, comp);
        wr32(out, uncomp);
        wr16(out, static_cast<quint16>(e.name.size()));
        wr16(out, 0);
        out.append(e.name);
        out.append(data);
        // 中央目录
        wr32(cd, 0x02014b50u);
        wr16(cd, 20);
        wr16(cd, 20);
        wr16(cd, static_cast<quint16>(e.flags & ~0x0008));
        wr16(cd, method);
        wr16(cd, e.time);
        wr16(cd, e.date);
        wr32(cd, crc);
        wr32(cd, comp);
        wr32(cd, uncomp);
        wr16(cd, static_cast<quint16>(e.name.size()));
        wr16(cd, 0);
        wr16(cd, 0);
        wr16(cd, 0);
        wr16(cd, 0);
        wr32(cd, 0);
        wr32(cd, localOff);
        cd.append(e.name);
    }
    const quint32 cdStart = static_cast<quint32>(out.size());
    out.append(cd);
    wr32(out, 0x06054b50u);
    wr16(out, 0);
    wr16(out, 0);
    wr16(out, static_cast<quint16>(entries.size()));
    wr16(out, static_cast<quint16>(entries.size()));
    wr32(out, static_cast<quint32>(cd.size()));
    wr32(out, cdStart);
    wr16(out, 0);

    QFile of(dstJar);
    if (!of.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const bool ok = (of.write(out) == out.size());
    of.close();
    return ok;
}

} // namespace sp
