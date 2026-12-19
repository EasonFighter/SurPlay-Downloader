#pragma once
#include <QString>
#include <QStringList>
#include <QJsonObject>
#include <QList>
#include <functional>

namespace sp {

class Downloader;

struct McVersionInfo {
    QString id;
    QString url;
    QString type;
    QString releaseTime;      // ISO8601，manifest v2 自带
};

using LogFn  = std::function<void(const QString &)>;
using ProgFn = std::function<void(int)>;          // 0-100

// 版本清单 / 详情
QList<McVersionInfo> mojangVersions();
QJsonObject mojangDetail(const QString &url);
QJsonObject mojangDetailById(const QString &id);

// 判断某条库在当前平台（Windows x64）是否适用
bool rulesAllow(const QJsonObject &lib);

// 安装原版 + 可选加载器；返回给用户看的摘要
QString installVersion(const QString &mcRoot, const QString &versionId,
                       Downloader &dl, const LogFn &log, const ProgFn &prog,
                       const QString &loaderKey = QString(),
                       const QString &loaderVersion = QString(),
                       const QString &customName = QString());

// 文件补全：jar / 依赖库 / 资产索引 / 资产对象 / Java 运行时
QString completeVersion(const QString &mcRoot, const QString &vid,
                        Downloader &dl, const LogFn &log, const ProgFn &prog);

// Java 运行时（Mojang 官方 runtime 布局，PCL 能直接识别）
QString ensureJavaRuntime(const QString &mcRoot, const QString &component,
                          int major, Downloader &dl, const LogFn &log);

// 建好标准子目录
void ensureMcStructure(const QString &mcRoot);

// 读版本 json 的继承链（子 -> 父 ...）
QList<QPair<QString, QJsonObject>> buildChain(const QString &mcRoot,
                                              const QString &vid);

} // namespace sp
