#include <QApplication>
#include <QFont>
#include <QThreadPool>
#include <QPixmap>
#include <QTimer>

#include "mainwindow.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("SurPlay 下载器");
    QApplication::setApplicationVersion("1.0.0.1 Beta");
    QApplication::setOrganizationName("SurPlay");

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
