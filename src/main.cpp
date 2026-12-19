#include <QApplication>
#include <QFont>
#include <QThreadPool>
#include <QPixmap>
#include <QTimer>

#include "mainwindow.h"
#include "updater.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("SurPlay 下载器");
    QApplication::setApplicationVersion(APP_VERSION_STR);
    QApplication::setOrganizationName("SurPlay");

    // 自动更新辅助模式（由旧版本以 --apply-update 启动）：等旧进程退出 → 覆盖 exe → 重启
    {
        const QStringList a = app.arguments();
        const int ai = a.indexOf("--apply-update");
        if (ai >= 0 && ai + 3 < a.size())
            return sp::runApplyUpdateHelper(a.at(ai + 1), a.at(ai + 2), a.at(ai + 3));
    }

    // Qt 原生（Windows vista 风格）外观，不套自定义主题
    QApplication::setStyle("windowsvista");
    QFont f("Microsoft YaHei UI", 9);
    QApplication::setFont(f);

    // 下载并发：8 线程足够，太多容易被服务器限速
    QThreadPool::globalInstance()->setMaxThreadCount(8);

    MainWindow w;
    w.show();

    // 调试用：--shot <文件> 启动后自动截图并退出（用于确认界面渲染）
    const QStringList args = app.arguments();
    const int di = args.indexOf("--demo-detail");
    if (di >= 0 && di + 1 < args.size())
        w.demoOpenDetail(args.at(di + 1));
    const int dsi = args.indexOf("--demo-search");
    if (dsi >= 0 && dsi + 2 < args.size())
        w.demoSearch(args.at(dsi + 1), args.at(dsi + 2));
    const int si = args.indexOf("--shot");
    if (si >= 0 && si + 1 < args.size()) {
        const QString path = args.at(si + 1);
        QTimer::singleShot(3500, &app, [&w, path]() {
            w.grab().save(path);
            QApplication::quit();
        });
    }
    return app.exec();
}
