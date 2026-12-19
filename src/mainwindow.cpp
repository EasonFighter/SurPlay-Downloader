// mainwindow.cpp — 主窗口核心：构造/主题/设置/日志/任务队列
#include "mainwindow.h"

#include "downloader.h"
#include "loaders.h"
#include "mojang.h"
#include "theme.h"
#include "util.h"
#include "widgets.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QElapsedTimer>
#include <cstdio>
#include <memory>
#include <functional>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QRegularExpression>
#include <QTableWidget>
#include <QThreadPool>
#include <QTimer>
#include <QStyle>
#include <QTreeWidget>
#include <QtConcurrent>
#include "mw_helpers.h"

using namespace sp::mw;

// ---------------------------------------------------------------- 构造
MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    setWindowTitle(QString("SurPlay 资源下载器 %1").arg(APP_VERSION_STR));
    resize(1040, 640);

    QSettings st;
    m_themeMode = theme::fromString(st.value("ui/theme", "dark").toString());
    m_debug = st.value("ui/debug", false).toBool();
    m_threads = qBound(32, st.value("net/threads", 64).toInt(), 96);

    m_dl = new sp::Downloader([this](const QString &s) {
        QMetaObject::invokeMethod(this, "appendLog", Qt::QueuedConnection, Q_ARG(QString, s));
    });
    m_dl->setThreads(m_threads);
    m_dl->setCancelFlag(&m_cancelFlag);

    auto *central = new QWidget(this);
    auto *root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(buildHeader());

    auto *body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    body->addWidget(buildSidebar());

    m_pages = new QStackedWidget(central);
    m_pages->addWidget(buildListPage());
    m_pages->addWidget(buildTasksPage());
    m_pages->addWidget(buildDetailPage());     // 2: 模组/资源详情
    m_pages->addWidget(buildMcDetailPage());   // 3: MC 版本详情
    body->addWidget(m_pages);
    root->addLayout(body, 1);
    setCentralWidget(central);

    connect(this, &MainWindow::logLine, this, &MainWindow::appendLog);
    connect(this, &MainWindow::progress, this, &MainWindow::setProgress);

    applyTheme();
    reloadInstalledVersions();
    appendLog("就绪：左侧选类型 → 输入关键词 → 搜索 → 双击结果下载安装。");

    // 默认落在 Minecraft 栏，并自动加载版本列表
    for (int i = 0; i < m_nav->count(); ++i) {
        if (m_nav->item(i)->data(Qt::UserRole).toString() == "mcver") {
            m_nav->setCurrentRow(i);
            break;
        }
    }
    QMetaObject::invokeMethod(this, "onSearch", Qt::QueuedConnection);

    // 启动后延迟 1.5 秒静默检查 GitHub Releases，有新版本再弹窗
    if (QSettings().value("update/autoCheck", true).toBool())
        QTimer::singleShot(1500, this, [this]() { startUpdateCheck(true); });
}

MainWindow::~MainWindow()
{
    m_cancelFlag.store(true);
    delete m_dl;
}

void MainWindow::demoOpenDetail(const QString &vid) { openMcDetail(vid); }

void MainWindow::demoSearch(const QString &kind, const QString &query)
{
    for (int i = 0; i < m_nav->count(); ++i) {
        if (m_nav->item(i)->data(Qt::UserRole).toString() == kind) {
            m_nav->setCurrentRow(i);
            break;
        }
    }
    setKind(kind);
    m_editQuery->setText(query);
    onSearch();
}

QString MainWindow::mcRoot() const
{
    return m_editDir ? m_editDir->text().trimmed() : sp::kDefaultMcDir;
}

bool MainWindow::debugOn() const { return m_debug; }

// ---------------------------------------------------------------- 主题
void MainWindow::applyTheme()
{
    theme::apply(*qApp, m_themeMode);
    m_dark = theme::isDark(m_themeMode);

    if (m_header) {
        m_header->setStyleSheet(
            QString("#header { background: %1; }"
                    "#header QLabel { color: %2; }"
                    "#header QLabel#headerSub { color: %3; }"
                    "#header QPushButton { background: rgba(255,255,255,0.16); color: #FFFFFF;"
                    " border: 1px solid rgba(255,255,255,0.32); border-radius: 6px;"
                    " padding: 4px 10px; min-height: 20px; }"
                    "#header QPushButton:hover { background: rgba(255,255,255,0.28); }"
                    "#header QPushButton:pressed { background: rgba(255,255,255,0.42); }")
                .arg(theme::headerBg(m_dark), theme::headerText(m_dark),
                     theme::headerSubText(m_dark)));
    }

    // 分组标题：整块底色 + 白字，一眼能分开
    if (m_nav) {
        for (int i = 0; i < m_nav->count(); ++i) {
            auto *it = m_nav->item(i);
            if (!it->data(Qt::UserRole + 1).toBool())
                continue;
            it->setBackground(QColor(m_dark ? "#0E639C" : "#0078D4"));
            it->setForeground(QColor("#FFFFFF"));
        }
    }
    if (m_log)
        m_log->setVisible(m_debug);
}

// ---------------------------------------------------------------- 设置
void MainWindow::onOpenSettings()
{
    QDialog dlg(this);
    dlg.setWindowTitle("设置");
    dlg.setMinimumWidth(380);

    auto *form = new QFormLayout(&dlg);
    form->setContentsMargins(18, 16, 18, 12);
    form->setSpacing(10);

    auto *cmbTheme = new QComboBox(&dlg);
    cmbTheme->addItem("深色", "dark");
    cmbTheme->addItem("浅色", "light");
    cmbTheme->addItem("跟随系统", "system");
    cmbTheme->setCurrentIndex(cmbTheme->findData(theme::toString(m_themeMode)));
    form->addRow("外观", cmbTheme);

    auto *chkDebug = new QCheckBox("显示调试日志", &dlg);
    chkDebug->setChecked(m_debug);
    form->addRow("调试模式", chkDebug);

    auto *spThreads = new QSpinBox(&dlg);
    spThreads->setRange(32, 96);
    spThreads->setValue(m_threads);
    spThreads->setSuffix(" 线程");
    form->addRow("下载线程", spThreads);

    QSettings stPrev;
    auto *chkAutoUpdate = new QCheckBox("启动时自动检查 GitHub 更新", &dlg);
    chkAutoUpdate->setChecked(stPrev.value("update/autoCheck", true).toBool());
    form->addRow("自动更新", chkAutoUpdate);

    auto *tip = new QLabel("线程越多越快，过高可能被服务器限速；默认 64。", &dlg);
    tip->setObjectName("hint");
    tip->setWordWrap(true);
    form->addRow(tip);

    auto *row = new QHBoxLayout;
    auto *btnOk = new QPushButton("确定", &dlg);
    btnOk->setObjectName("accent");
    btnOk->setMinimumSize(84, 30);
    auto *btnCancel = new QPushButton("取消", &dlg);
    btnCancel->setMinimumSize(84, 30);
    row->addStretch(1);
    row->addWidget(btnCancel);
    row->addWidget(btnOk);
    form->addRow(row);

    connect(btnCancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(btnOk, &QPushButton::clicked, &dlg, &QDialog::accept);

    if (dlg.exec() != QDialog::Accepted)
        return;

    m_themeMode = theme::fromString(cmbTheme->currentData().toString());
    m_debug = chkDebug->isChecked();
    m_threads = spThreads->value();

    QSettings st;
    st.setValue("ui/theme", theme::toString(m_themeMode));
    st.setValue("ui/debug", m_debug);
    st.setValue("net/threads", m_threads);
    st.setValue("update/autoCheck", chkAutoUpdate->isChecked());

    if (m_dl) m_dl->setThreads(m_threads);
    QThreadPool::globalInstance()->setMaxThreadCount(m_threads);
    applyTheme();
    appendLog(QString("设置已保存：主题=%1，调试=%2，线程=%3")
                  .arg(theme::toString(m_themeMode))
                  .arg(m_debug ? "开" : "关")
                  .arg(m_threads));
}

// ---------------------------------------------------------------- 通用
void MainWindow::appendLog(const QString &line)
{
    if (!m_log)
        return;
    const QString ts = QDateTime::currentDateTime().toString("HH:mm:ss");
    m_log->appendPlainText(QString("[%1] %2").arg(ts, line));
    m_log->verticalScrollBar()->setValue(m_log->verticalScrollBar()->maximum());
}

void MainWindow::setProgress(int v)
{
    if (m_progress)
        m_progress->setValue(qBound(0, v, 100));
}

void MainWindow::showSpinner(bool on, const QString &text)
{
    if (!m_progress)
        return;
    if (on) {
        m_progress->setRange(0, 0);      // 转圈
        m_progress->setFormat(text.isEmpty() ? "加载中…" : text);
    } else {
        m_progress->setRange(0, 100);
        m_progress->setFormat("%p%");
        m_progress->setValue(0);
    }
}

// ---------------------------------------------------------------- 任务
void MainWindow::enqueue(const QString &title, const QString &kind,
                         const QVariantMap &payload, std::function<QString()> fn)
{
    Task t;
    t.id = m_nextTaskId++;
    t.title = title;
    t.kind = kind;
    t.payload = payload;
    t.status = "排队中";
    t.time = QDateTime::currentDateTime().toString("HH:mm:ss");
    m_tasks.append(t);
    m_taskRunners.insert(t.id, fn);
    refreshTaskTable();
    pumpTasks();
}

void MainWindow::pumpTasks()
{
    if (m_runningTask >= 0)
        return;

    int idx = -1;
    for (int i = 0; i < m_tasks.size(); ++i) {
        if (m_tasks[i].status == "排队中") { idx = i; break; }
    }
    if (idx < 0)
        return;

    m_runningTask = idx;
    m_tasks[idx].status = "进行中";
    refreshTaskTable();
    m_cancelFlag.store(false);
    m_dl->setThreads(m_threads);

    const int id = m_tasks[idx].id;
    auto fn = m_taskRunners.value(id);
    if (!fn) {
        m_tasks[idx].status = "失败（无任务体）";
        m_runningTask = -1;
        refreshTaskTable();
        pumpTasks();
        return;
    }

    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, id]() {
        const QString msg = watcher->result();
        watcher->deleteLater();
        for (auto &t : m_tasks) {
            if (t.id != id)
                continue;
            if (m_cancelFlag.load())
                t.status = "已中断";
            else if (msg.contains("失败"))
                t.status = "失败";
            else
                t.status = "完成";
            break;
        }
        m_runningTask = -1;
        refreshTaskTable();
        appendLog(msg);
        reloadInstalledVersions();
        pumpTasks();
    });
    watcher->setFuture(QtConcurrent::run([fn]() { return fn(); }));
}

void MainWindow::refreshTaskTable()
{
    if (!m_taskTable)
        return;
    m_taskTable->setRowCount(m_tasks.size());
    for (int i = 0; i < m_tasks.size(); ++i) {
        const Task &t = m_tasks.at(i);
        m_taskTable->setItem(i, 0, new QTableWidgetItem(t.title));
        m_taskTable->setItem(i, 1, new QTableWidgetItem(t.status));
        m_taskTable->setItem(i, 2, new QTableWidgetItem(t.time));
        m_taskTable->item(i, 0)->setData(Qt::UserRole, t.id);
    }
}

int MainWindow::selectedTaskId() const
{
    if (!m_taskTable || m_taskTable->currentRow() < 0)
        return -1;
    auto *it = m_taskTable->item(m_taskTable->currentRow(), 0);
    return it ? it->data(Qt::UserRole).toInt() : -1;
}

void MainWindow::onTaskCancel()
{
    const int id = selectedTaskId();
    if (id < 0)
        return;
    if (m_runningTask >= 0 && m_tasks[m_runningTask].id == id) {
        m_cancelFlag.store(true);
        m_dl->cancel();
        appendLog("已请求中断：" + m_tasks[m_runningTask].title + "（分段已保留，可继续）");
    } else {
        for (auto &t : m_tasks)
            if (t.id == id && t.status == "排队中")
                t.status = "已取消";
        refreshTaskTable();
    }
}

void MainWindow::onTaskResume()
{
    const int id = selectedTaskId();
    if (id < 0)
        return;
    for (auto &t : m_tasks) {
        if (t.id != id)
            continue;
        if (t.status == "完成")
            return;
        t.status = "排队中";
        t.time = QDateTime::currentDateTime().toString("HH:mm:ss");
        refreshTaskTable();
        pumpTasks();
        appendLog("继续任务：" + t.title + "（已下载分段会自动跳过）");
        return;
    }
}

void MainWindow::onTaskDelete()
{
    const int id = selectedTaskId();
    if (id < 0)
        return;
    if (m_runningTask >= 0 && m_tasks[m_runningTask].id == id) {
        QMessageBox::information(this, "提示", "任务正在运行，请先中断。");
        return;
    }
    for (int i = 0; i < m_tasks.size(); ++i) {
        if (m_tasks[i].id == id) {
            m_taskRunners.remove(id);
            m_tasks.removeAt(i);
            break;
        }
    }
    refreshTaskTable();
}

void MainWindow::onTaskClear()
{
    for (int i = m_tasks.size() - 1; i >= 0; --i) {
        const QString s = m_tasks[i].status;
        if (s == "完成" || s == "失败" || s == "已中断" || s == "已取消") {
            m_taskRunners.remove(m_tasks[i].id);
            m_tasks.removeAt(i);
        }
    }
    refreshTaskTable();
}

void MainWindow::onShowTasks() { m_pages->setCurrentIndex(1); }

// ---------------------------------------------------------------- 文件补全
void MainWindow::onShowComplete()
{
    QDialog dlg(this);
    dlg.setWindowTitle("文件补全");
    dlg.resize(520, 420);
    auto *v = new QVBoxLayout(&dlg);
    v->addWidget(new QLabel("选择版本补齐缺失文件（含资产对象与 Java 运行时）：", &dlg));

    auto *list = new QListWidget(&dlg);
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    const QStringList vers = sp::installedVersions(mcRoot());
    list->addItems(vers);
    v->addWidget(list, 1);

    auto *row = new QHBoxLayout;
    auto *btnAll = new QPushButton("补全全部", &dlg);
    auto *btnSel = new QPushButton("补全选中", &dlg);
    btnSel->setObjectName("accent");
    auto *btnClose = new QPushButton("关闭", &dlg);
    for (auto *b : {btnAll, btnSel, btnClose})
        b->setMinimumHeight(30);
    row->addWidget(btnAll);
    row->addStretch(1);
    row->addWidget(btnClose);
    row->addWidget(btnSel);
    v->addLayout(row);

    connect(btnClose, &QPushButton::clicked, &dlg, &QDialog::reject);

    auto doComplete = [this, &dlg](const QStringList &sel) {
        if (sel.isEmpty())
            return;
        dlg.accept();
        for (const QString &vid : sel) {
            QVariantMap payload;
            payload["vid"] = vid;
            payload["root"] = mcRoot();
            enqueue("补全 " + vid, "complete", payload, [this, payload]() {
                return sp::completeVersion(payload["root"].toString(),
                                           payload["vid"].toString(), *m_dl,
                    [this](const QString &s) { QMetaObject::invokeMethod(this, "appendLog",
                            Qt::QueuedConnection, Q_ARG(QString, s)); },
                    [this](int p) { QMetaObject::invokeMethod(this, "setProgress",
                            Qt::QueuedConnection, Q_ARG(int, p)); });
            });
        }
        m_pages->setCurrentIndex(1);
    };

    connect(btnSel, &QPushButton::clicked, &dlg, [&]() {
        QStringList sel;
        for (auto *it : list->selectedItems())
            sel << it->text();
        if (sel.isEmpty()) {
            QMessageBox::information(&dlg, "提示", "请先选择要补全的版本。");
            return;
        }
        doComplete(sel);
    });
    connect(btnAll, &QPushButton::clicked, &dlg, [&]() { doComplete(vers); });
    dlg.exec();
}
