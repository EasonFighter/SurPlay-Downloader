#include <QApplication>
#include <QFont>
#include <QThreadPool>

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
    return app.exec();
}
