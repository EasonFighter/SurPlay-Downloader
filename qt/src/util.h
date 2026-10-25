#pragma once
#include <QString>
#include <QByteArray>
#include <QJsonObject>
#include <QJsonArray>
#include <QStringList>
#include <functional>

namespace sp {

// ---- 常量 ----
extern const QString kMojangManifest;
extern const QString kLibrariesUrl;
extern const QString kLibrariesMirror;
extern const QString kAssetsUrl;
extern const QString kAssetsMirror;
extern const QString kModrinthApi;
extern const QString kJavaRuntimeIndex;
extern const QString kJavaRuntimeMirror;
extern const QString kJavaPlatform;
extern const QString kUserAgent;
extern const QString kDefaultMcDir;

// ---- 小工具 ----
QString sha1File(const QString &path);                 // 空字符串表示失败
QByteArray sha1Bytes(const QByteArray &data);
QString libraryRelPath(const QString &name);           // group:artifact:ver[:classifier] -> 相对路径
bool    writeJson(const QString &path, const QJsonObject &obj);
QJsonObject readJson(const QString &path, bool *ok = nullptr);
bool    ensureDir(const QString &path);
QString joinPath(const QString &a, const QString &b);
bool    fileExists(const QString &path);
qint64  fileSize(const QString &path);
QString pickLatestStable(const QStringList &versions);  // 剔除 beta/alpha/rc/snapshot 后按数字取最大
int     versionMajor(const QString &mcVersion);         // "1.21.5"->5, "26.1"->26（用于选 Java）

// 同步 HTTP（内部用 QEventLoop，只在工作线程里调用）
QByteArray httpGet(const QString &url, int timeoutMs = 45000,
                   QString *err = nullptr, int redirects = 6);
QJsonObject httpGetJson(const QString &url, int timeoutMs = 45000,
                        QString *err = nullptr);
// 带 Range 的 GET（分段下载用）；httpStatus 回传状态码，206 表示服务端支持分段
QByteArray httpGetRange(const QString &url, qint64 first, qint64 last,
                        int *httpStatus = nullptr, int timeoutMs = 60000);
// 探测远端文件大小（Range: bytes=0-0），失败返回 -1
qint64 httpContentLength(const QString &url, int timeoutMs = 20000);

QJsonArray  httpGetJsonArray(const QString &url, int timeoutMs = 45000,
                             QString *err = nullptr);

struct JavaInfo { QString path; int major = 0; };
// 按版本要求找 Java：PATH -> JAVA_HOME -> .minecraft/runtime -> PCL runtime
QList<JavaInfo> findAllJava(const QString &mcRoot);
JavaInfo findJava(const QString &mcRoot, int minMajor);

// 重写 jar：把 META-INF/MANIFEST.MF 换成最小清单（含额外属性行）。
// 其余条目按原压缩数据整段复制，不需要解压/压缩，因此无需 zlib。
bool rewriteJarManifest(const QString &srcJar, const QString &dstJar,
                        const QString &extraHeaderLine);

} // namespace sp
