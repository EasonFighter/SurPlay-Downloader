#pragma once
#include <QString>
#include <QList>
#include <functional>

namespace sp {

// 一条 GitHub Release 记录（取其中适用于 Windows 的单文件 exe 资产）
struct ReleaseInfo {
    QString tag;            // v1.0.1.3-beta
    QString name;           // 发布标题
    QString publishedAt;    // ISO8601
    QString body;           // 更新说明（Markdown）
    bool    prerelease = false;
    QString assetName;      // SurPlay-Qt-1.0.1.3-Beta-Single.exe
    QString assetUrl;       // browser_download_url
    qint64  assetSize = 0;
    QString assetDigest;    // "sha256:<hex>"（GitHub 新版返回）
    bool usable() const { return !assetUrl.isEmpty(); }
};

// GitHub Releases API（全部已发布版本，含预发布）
extern const QString kReleasesApi;

// 同步拉取版本列表（只应在工作线程调用）
QList<ReleaseInfo> fetchReleases(QString *err = nullptr);

// 版本比较：remote 是否比 local 新（按点分数字逐段比较；数字相同则正式版 > 预发布）
bool isNewerVersion(const QString &remote, const QString &local);
QString cleanVersion(const QString &v);       // 去掉前导 v 与首尾空白
QString formatSize(qint64 bytes);             // "12.3 MB"

QString sha256File(const QString &path);      // 空串表示失败

// 下载更新包到临时目录（%TEMP%/SurPlayUpdate/<asset>）。
// onProgress(0~100) 在下载线程里回调；成功返回本地文件路径，失败返回空串。
QString downloadReleaseAsset(const ReleaseInfo &rel,
                             const std::function<void(int)> &onProgress,
                             const std::function<void(const QString &)> &onLog = {});

// 当前进程实际要替换的 exe：
//  - 普通/静态单 exe 部署：就是自身
//  - 运行在 WinRAR SFX 解压目录（%TEMP%\RarSFX*）里：返回外层的单文件 exe
QString updateTargetExe();

// 启动自更新：以「新版本 exe --apply-update <新exe> <目标exe> <pid列表>」拉起一个辅助
// 进程，等旧进程（当前进程 / SFX 外层）退出后覆盖目标 exe 并重新启动。成功返回 true。
bool scheduleApplyUpdate(const QString &newExePath, const QString &targetExePath,
                         QString *err = nullptr);

// 辅助模式入口（main 里检测到 --apply-update 时调用）：
// 等 pidList 里的进程退出 → 用 newExe 覆盖 targetExe → 启动 targetExe。
// 返回进程退出码（0 成功）。
int runApplyUpdateHelper(const QString &newExePath, const QString &targetExePath,
                         const QString &pidList);

} // namespace sp
