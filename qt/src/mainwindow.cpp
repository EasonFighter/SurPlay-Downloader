#include "mainwindow.h"

#include "downloader.h"
#include "loaders.h"
#include "mojang.h"
#include "theme.h"
#include "util.h"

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
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QThreadPool>
#include <QTreeWidget>
#include <QtConcurrent>

namespace {
const char *kCategories[] = { "全部", "正式版", "快照", "远古版" };
const char *kLoaders[] = { "原版", "fabric", "quilt", "forge", "neoforge" };

QString categoryOfType(const QString &type)
{
    if (type == "release") return "正式版";
    if (type == "snapshot") return "快照";
    if (type == "old_beta" || type == "old_alpha") return "远古版";
    return "其他";
}

QString majorOf(const QString &ver)
{
    const QStringList p = ver.split('.');
    if (p.size() >= 2 && p[0] == "1")
        return p[0] + "." + p[1];
    return p.isEmpty() ? ver : p[0];
}
} // namespace

// ---------------------------------------------------------------- 构造
MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    setWindowTitle(QString("SurPlay 资源下载器 %1").arg(APP_VERSION_STR));
    resize(1040, 640);

    QSettings st;
    m_themeMode = theme::fromString(st.value("ui/theme", "light").toString());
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
}

MainWindow::~MainWindow()
{
    m_cancelFlag.store(true);
    delete m_dl;
}

QString MainWindow::mcRoot() const
{
    return m_editDir ? m_editDir->text().trimmed() : sp::kDefaultMcDir;
}

bool MainWindow::debugOn() const { return m_debug; }

// ---------------------------------------------------------------- 顶栏
QWidget *MainWindow::buildHeader()
{
    auto *header = new QFrame(this);
    m_header = header;
    header->setObjectName("header");
    header->setFixedHeight(46);
    auto *h = new QHBoxLayout(header);
    h->setContentsMargins(14, 5, 12, 5);
    h->setSpacing(8);

    auto *title = new QLabel("SurPlay 资源下载器", header);
    QFont f = title->font();
    f.setPointSize(12);
    f.setBold(true);
    title->setFont(f);
    h->addWidget(title);

    auto *ver = new QLabel(QString("%1  ·  Mojang + Modrinth").arg(APP_VERSION_STR), header);
    ver->setObjectName("headerSub");
    h->addWidget(ver);
    h->addStretch(1);

    m_btnComplete = new QPushButton("文件补全", header);
    m_btnTasks = new QPushButton("下载任务", header);
    m_btnSettings = new QPushButton("设置", header);
    for (auto *b : {m_btnComplete, m_btnTasks, m_btnSettings}) {
        b->setMinimumSize(84, 30);
        b->setCursor(Qt::PointingHandCursor);
        h->addWidget(b);
    }
    connect(m_btnComplete, &QPushButton::clicked, this, &MainWindow::onShowComplete);
    connect(m_btnTasks, &QPushButton::clicked, this, &MainWindow::onShowTasks);
    connect(m_btnSettings, &QPushButton::clicked, this, &MainWindow::onOpenSettings);
    return header;
}

// ---------------------------------------------------------------- 侧栏
QWidget *MainWindow::buildSidebar()
{
    auto *side = new QFrame(this);
    side->setFixedWidth(176);
    auto *v = new QVBoxLayout(side);
    v->setContentsMargins(0, 6, 0, 6);
    v->setSpacing(1);

    m_nav = new QListWidget(side);
    m_nav->setObjectName("nav");
    m_nav->setFrameShape(QFrame::NoFrame);

    auto addSection = [&](const QString &text) {
        auto *it = new QListWidgetItem(text, m_nav);
        it->setFlags(Qt::NoItemFlags);
        QFont sf = it->font();
        sf.setBold(true);
        sf.setPointSize(11);
        it->setFont(sf);
        it->setSizeHint(QSize(0, 38));
        it->setData(Qt::UserRole + 1, true);      // 标记为分组标题
    };
    auto addItem = [&](const QString &text, const QString &kind) {
        auto *it = new QListWidgetItem(text, m_nav);
        it->setData(Qt::UserRole, kind);
        it->setSizeHint(QSize(0, 32));
    };

    addSection("Minecraft");
    addItem("Minecraft 版本", "mcver");
    addSection("社区资源");
    addItem("模组", "mod");
    addItem("整合包", "modpack");
    addItem("数据包", "datapack");
    addItem("资源包", "resourcepack");
    addItem("光影包", "shader");

    v->addWidget(m_nav);
    connect(m_nav, &QListWidget::currentRowChanged, this, &MainWindow::onNavChanged);
    return side;
}

// ---------------------------------------------------------------- 列表页
QWidget *MainWindow::buildListPage()
{
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(14, 10, 14, 10);
    v->setSpacing(7);

    auto *row0 = new QHBoxLayout;
    row0->addWidget(new QLabel("游戏目录"));
    m_editDir = new QLineEdit(sp::kDefaultMcDir);
    row0->addWidget(m_editDir, 1);
    auto *btnBrowse = new QPushButton("浏览");
    btnBrowse->setMinimumSize(64, 30);
    connect(btnBrowse, &QPushButton::clicked, this, &MainWindow::onBrowse);
    row0->addWidget(btnBrowse);
    v->addLayout(row0);

    auto *card = new QGroupBox("搜索", page);
    auto *cv = new QVBoxLayout(card);
    cv->setSpacing(7);

    auto *r1 = new QHBoxLayout;
    m_editQuery = new QLineEdit;
    m_editQuery->setPlaceholderText("关键词，如 sodium / faithful / cobblemon");
    m_editQuery->setMinimumHeight(30);
    connect(m_editQuery, &QLineEdit::returnPressed, this, &MainWindow::onSearch);
    r1->addWidget(m_editQuery, 1);
    auto *btnSearch = new QPushButton("搜索");
    btnSearch->setObjectName("accent");
    btnSearch->setMinimumSize(88, 30);
    btnSearch->setDefault(true);
    connect(btnSearch, &QPushButton::clicked, this, &MainWindow::onSearch);
    r1->addWidget(btnSearch);
    cv->addLayout(r1);

    auto *r2 = new QHBoxLayout;
    r2->addWidget(new QLabel("版本"));
    m_editMcVer = new QLineEdit;
    m_editMcVer->setFixedWidth(90);
    m_editMcVer->setPlaceholderText("如 26.1");
    r2->addWidget(m_editMcVer);
    r2->addSpacing(10);
    r2->addWidget(new QLabel("加载器"));
    m_cmbLoader = new QComboBox;
    for (const char *l : kLoaders)
        m_cmbLoader->addItem(QString::fromUtf8(l));
    m_cmbLoader->setMinimumWidth(116);
    r2->addWidget(m_cmbLoader);
    m_lblHint = new QLabel;
    m_lblHint->setObjectName("hint");
    r2->addWidget(m_lblHint);
    r2->addStretch(1);
    cv->addLayout(r2);

    m_chips = new QWidget;
    auto *ch = new QHBoxLayout(m_chips);
    ch->setContentsMargins(0, 0, 0, 0);
    ch->setSpacing(6);
    for (const char *c : kCategories) {
        auto *btn = new QPushButton(QString::fromUtf8(c));
        btn->setCheckable(true);
        btn->setChecked(QString::fromUtf8(c) == m_category);
        btn->setMinimumSize(62, 28);
        connect(btn, &QPushButton::clicked, this, &MainWindow::onCategoryChip);
        ch->addWidget(btn);
        m_chipButtons << btn;
    }
    ch->addStretch(1);
    cv->addWidget(m_chips);
    v->addWidget(card);

    m_results = new QStackedWidget;
    m_tree = new QTreeWidget;
    m_tree->setHeaderLabels({"版本 / 加载器", "分类", "说明"});
    m_tree->setRootIsDecorated(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setColumnWidth(0, 330);
    m_tree->setColumnWidth(1, 100);
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this,
            [this](QTreeWidgetItem *, int) { onResultsActivated(); });
    m_results->addWidget(m_tree);

    m_table = new QTableWidget(0, 5);
    m_table->setHorizontalHeaderLabels({"名称", "简介", "游戏版本", "来源", "下载量"});
    m_table->verticalHeader()->setVisible(false);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->setColumnWidth(0, 230);
    m_table->setColumnWidth(2, 130);
    m_table->setColumnWidth(3, 100);
    m_table->setColumnWidth(4, 90);
    connect(m_table, &QTableWidget::cellDoubleClicked, this,
            [this](int, int) { onResultsActivated(); });
    m_results->addWidget(m_table);
    v->addWidget(m_results, 1);

    auto *row4 = new QHBoxLayout;
    row4->addWidget(new QLabel("安装到版本"));
    m_cmbTarget = new QComboBox;
    m_cmbTarget->setMinimumWidth(220);
    row4->addWidget(m_cmbTarget);
    auto *btnRefresh = new QPushButton("刷新");
    btnRefresh->setMinimumSize(64, 30);
    connect(btnRefresh, &QPushButton::clicked, this, &MainWindow::onRefreshVersions);
    row4->addWidget(btnRefresh);
    m_btnDownload = new QPushButton("下载并安装");
    m_btnDownload->setObjectName("accent");
    m_btnDownload->setMinimumSize(118, 30);
    connect(m_btnDownload, &QPushButton::clicked, this, &MainWindow::onDownloadSelected);
    row4->addWidget(m_btnDownload);
    auto *btnDetail = new QPushButton("查看详情");
    btnDetail->setMinimumSize(92, 30);
    connect(btnDetail, &QPushButton::clicked, this, &MainWindow::onOpenDetailButton);
    row4->addWidget(btnDetail);
    row4->addStretch(1);
    v->addLayout(row4);

    m_progress = new QProgressBar;
    m_progress->setRange(0, 100);
    m_progress->setValue(0);
    m_progress->setFixedHeight(16);
    v->addWidget(m_progress);

    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setFixedHeight(100);
    m_log->setMaximumBlockCount(3000);
    m_log->setVisible(false);            // 默认隐藏，设置里开调试模式才显示
    v->addWidget(m_log);
    return page;
}

// ---------------------------------------------------------------- 任务页
QWidget *MainWindow::buildTasksPage()
{
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(14, 10, 14, 10);
    v->setSpacing(8);

    auto *title = new QLabel("下载任务", page);
    QFont f = title->font();
    f.setPointSize(11);
    f.setBold(true);
    title->setFont(f);
    v->addWidget(title);

    m_taskTable = new QTableWidget(0, 3);
    m_taskTable->setHorizontalHeaderLabels({"任务", "状态", "时间"});
    m_taskTable->verticalHeader()->setVisible(false);
    m_taskTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_taskTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_taskTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_taskTable->setColumnWidth(1, 200);
    m_taskTable->setColumnWidth(2, 120);
    v->addWidget(m_taskTable, 1);

    auto *row = new QHBoxLayout;
    auto *btnCancel = new QPushButton("中断");
    auto *btnResume = new QPushButton("继续");
    auto *btnDelete = new QPushButton("删除");
    auto *btnClear = new QPushButton("清空已结束");
    auto *btnBack = new QPushButton("返回列表");
    for (auto *b : {btnCancel, btnResume, btnDelete, btnClear, btnBack})
        b->setMinimumHeight(30);
    connect(btnCancel, &QPushButton::clicked, this, &MainWindow::onTaskCancel);
    connect(btnResume, &QPushButton::clicked, this, &MainWindow::onTaskResume);
    connect(btnDelete, &QPushButton::clicked, this, &MainWindow::onTaskDelete);
    connect(btnClear, &QPushButton::clicked, this, &MainWindow::onTaskClear);
    connect(btnBack, &QPushButton::clicked, this, [this] { m_pages->setCurrentIndex(0); });

    row->addWidget(btnCancel);
    row->addWidget(btnResume);
    row->addWidget(btnDelete);
    row->addWidget(btnClear);
    row->addStretch(1);
    row->addWidget(btnBack);
    v->addLayout(row);
    return page;
}

// ---------------------------------------------------------------- 详情页
QWidget *MainWindow::buildDetailPage()
{
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(14, 10, 14, 10);
    v->setSpacing(8);

    auto *top = new QHBoxLayout;
    auto *btnBack = new QPushButton("返回");
    btnBack->setMinimumSize(72, 30);
    connect(btnBack, &QPushButton::clicked, this, &MainWindow::onDetailBack);
    top->addWidget(btnBack);
    m_detTitle = new QLabel;
    QFont tf = m_detTitle->font();
    tf.setPointSize(13);
    tf.setBold(true);
    m_detTitle->setFont(tf);
    top->addWidget(m_detTitle);
    top->addStretch(1);
    auto *btnDl = new QPushButton("下载到选中版本");
    btnDl->setObjectName("accent");
    btnDl->setMinimumSize(140, 30);
    connect(btnDl, &QPushButton::clicked, this, &MainWindow::onDetailDownload);
    top->addWidget(btnDl);
    v->addLayout(top);

    m_detMeta = new QLabel;
    m_detMeta->setObjectName("hint");
    v->addWidget(m_detMeta);

    m_detBody = new QPlainTextEdit;
    m_detBody->setReadOnly(true);
    m_detBody->setMinimumHeight(110);
    v->addWidget(m_detBody, 2);

    auto *lbl = new QLabel("可用版本");
    QFont lf = lbl->font();
    lf.setBold(true);
    lbl->setFont(lf);
    v->addWidget(lbl);

    m_detTable = new QTableWidget(0, 4);
    m_detTable->setHorizontalHeaderLabels({"名称", "版本号", "游戏版本 / 加载器", "发布日期"});
    m_detTable->verticalHeader()->setVisible(false);
    m_detTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_detTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_detTable->setColumnWidth(1, 130);
    m_detTable->setColumnWidth(2, 240);
    m_detTable->setColumnWidth(3, 110);
    v->addWidget(m_detTable, 3);
    return page;
}

// ---------------------------------------------------------------- MC 版本详情页
QWidget *MainWindow::buildMcDetailPage()
{
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(14, 10, 14, 10);
    v->setSpacing(10);

    auto *top = new QHBoxLayout;
    auto *btnBack = new QPushButton("返回");
    btnBack->setMinimumSize(72, 30);
    connect(btnBack, &QPushButton::clicked, this, [this] { m_pages->setCurrentIndex(0); });
    top->addWidget(btnBack);
    m_mcTitle = new QLabel("Minecraft");
    QFont tf = m_mcTitle->font();
    tf.setPointSize(14);
    tf.setBold(true);
    m_mcTitle->setFont(tf);
    top->addWidget(m_mcTitle);
    top->addStretch(1);
    v->addLayout(top);

    m_mcMeta = new QLabel;
    m_mcMeta->setObjectName("hint");
    v->addWidget(m_mcMeta);

    auto *box = new QGroupBox("安装选项", page);
    auto *form = new QFormLayout(box);
    form->setContentsMargins(14, 14, 14, 12);
    form->setSpacing(9);

    m_mcLoader = new QComboBox(box);
    for (const char *l : kLoaders)
        m_mcLoader->addItem(QString::fromUtf8(l));
    m_mcLoader->setMinimumWidth(160);
    form->addRow("加载器", m_mcLoader);

    m_mcLoaderVer = new QLineEdit(box);
    m_mcLoaderVer->setPlaceholderText("留空 = 自动选最新稳定版（例如 0.20.1 / 62.0.9 / 26.1.2.122）");
    form->addRow("加载器版本", m_mcLoaderVer);

    auto *tip = new QLabel("选好加载器后点下面的「开始安装」；安装完成后会自动补全文件与 Java 运行时。", box);
    tip->setObjectName("hint");
    tip->setWordWrap(true);
    form->addRow(tip);
    v->addWidget(box);

    auto *lbl = new QLabel("本机已安装的相关版本");
    QFont lf = lbl->font();
    lf.setBold(true);
    lbl->setFont(lf);
    v->addWidget(lbl);

    m_mcInstalled = new QListWidget;
    v->addWidget(m_mcInstalled, 1);

    auto *row = new QHBoxLayout;
    row->addStretch(1);
    auto *btnBack2 = new QPushButton("返回列表");
    btnBack2->setMinimumSize(96, 32);
    connect(btnBack2, &QPushButton::clicked, this, [this] { m_pages->setCurrentIndex(0); });
    row->addWidget(btnBack2);
    auto *btnInstall = new QPushButton("开始安装");
    btnInstall->setObjectName("accent");
    btnInstall->setMinimumSize(120, 32);
    btnInstall->setDefault(true);
    connect(btnInstall, &QPushButton::clicked, this, &MainWindow::onMcInstall);
    row->addWidget(btnInstall);
    v->addLayout(row);
    return page;
}

void MainWindow::openMcDetail(const QString &verId)
{
    m_mcVer = verId;
    m_mcTitle->setText("Minecraft " + verId);
    m_mcMeta->setText("双击/点击「开始安装」才会下载；加载器可留空为原版。");

    // 本机已安装的相关版本（含加载器实例）
    m_mcInstalled->clear();
    for (const QString &id : sp::installedVersions(mcRoot())) {
        if (id.contains(verId))
            m_mcInstalled->addItem(id);
    }
    if (m_mcInstalled->count() == 0)
        m_mcInstalled->addItem("（本机还没有该版本的实例）");

    m_pages->setCurrentIndex(3);
}

void MainWindow::onMcInstall()
{
    if (m_mcVer.isEmpty())
        return;
    const QString ld = m_mcLoader->currentText();
    const QString lk = (ld == "原版") ? QString() : ld;
    const QString lv = m_mcLoaderVer->text().trimmed();

    QVariantMap payload;
    payload["ver"] = m_mcVer;
    payload["loader"] = lk;
    payload["loaderVer"] = lv;
    payload["root"] = mcRoot();

    enqueue(QString("安装 %1 %2").arg(m_mcVer, ld), "mc", payload, [this, payload]() {
        return sp::installVersion(payload["root"].toString(),
                                  payload["ver"].toString(), *m_dl,
            [this](const QString &s) { QMetaObject::invokeMethod(this, "appendLog",
                    Qt::QueuedConnection, Q_ARG(QString, s)); },
            [this](int p) { QMetaObject::invokeMethod(this, "setProgress",
                    Qt::QueuedConnection, Q_ARG(int, p)); },
            payload["loader"].toString(),
            payload["loaderVer"].toString());
    });
    m_pages->setCurrentIndex(1);
}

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

void MainWindow::setKind(const QString &kind)
{
    m_kind = kind;
    const bool mc = (kind == "mcver");
    m_results->setCurrentIndex(mc ? 0 : 1);
    m_chips->setVisible(mc);
    if (mc) {
        m_lblHint->setText("按大版本分组，双击子项安装；加载器可选");
        if (m_cmbLoader->currentIndex() > 0)
            m_cmbLoader->setCurrentIndex(0);
    } else {
        QString hint;
        if (kind == "mod") hint = "如 sodium / fabric api";
        else if (kind == "modpack") hint = "如 cobblemon";
        else if (kind == "resourcepack") hint = "如 faithful";
        else if (kind == "shader") hint = "如 complementary";
        else if (kind == "datapack") hint = "如 terralith";
        m_lblHint->setText(hint);
        if (m_cmbLoader->currentIndex() == 0)
            m_cmbLoader->setCurrentIndex(1);
    }
}

void MainWindow::onNavChanged(int row)
{
    if (row < 0 || !m_nav->item(row))
        return;
    const QString kind = m_nav->item(row)->data(Qt::UserRole).toString();
    if (kind.isEmpty())
        return;
    setKind(kind);
    m_pages->setCurrentIndex(0);
}

void MainWindow::onCategoryChip()
{
    auto *btn = qobject_cast<QPushButton *>(sender());
    if (!btn)
        return;
    m_category = btn->text();
    for (auto *b : m_chipButtons)
        b->setChecked(b == btn);
    onSearch();
}

void MainWindow::onBrowse()
{
    const QString d = QFileDialog::getExistingDirectory(this, "选择 .minecraft 目录", mcRoot());
    if (d.isEmpty())
        return;
    m_editDir->setText(QDir::toNativeSeparators(d));
    reloadInstalledVersions();
}

void MainWindow::reloadInstalledVersions()
{
    if (!m_cmbTarget)
        return;
    const QString cur = m_cmbTarget->currentText();
    m_cmbTarget->clear();
    m_cmbTarget->addItems(sp::installedVersions(mcRoot()));
    if (!cur.isEmpty())
        m_cmbTarget->setCurrentText(cur);
}

void MainWindow::onRefreshVersions()
{
    reloadInstalledVersions();
    appendLog(QString("已刷新版本列表（%1 个）").arg(m_cmbTarget->count()));
}

// ---------------------------------------------------------------- 搜索
void MainWindow::onSearch()
{
    const QString kind = m_kind;
    const QString q = m_editQuery->text().trimmed();
    const QString mcVer = m_editMcVer->text().trimmed();
    const QString loader = (m_cmbLoader->currentIndex() <= 0)
                               ? QString()
                               : m_cmbLoader->currentText();
    const QString cat = m_category;

    m_table->setRowCount(0);
    m_tree->clear();
    m_hits.clear();
    m_mcList.clear();

    if (kind == "mcver") {
        showSpinner(true, "正在获取版本列表…");
        auto *watcher = new QFutureWatcher<QList<sp::McVersionInfo>>(this);
        connect(watcher, &QFutureWatcher<QList<sp::McVersionInfo>>::finished, this,
                [this, watcher, q, cat, mcVer, loader]() {
            const auto vers = watcher->result();
            watcher->deleteLater();
            showSpinner(false);

            struct Group { QString major; QStringList ids; };
            QList<Group> groups;
            QHash<QString, QString> typeById;
            for (const auto &v : vers) {
                if (cat != "全部" && categoryOfType(v.type) != cat)
                    continue;
                if (!q.isEmpty() && !v.id.contains(q, Qt::CaseInsensitive))
                    continue;
                typeById.insert(v.id, categoryOfType(v.type));
                const QString mj = majorOf(v.id);
                int found = -1;
                for (int i = 0; i < groups.size(); ++i)
                    if (groups[i].major == mj) { found = i; break; }
                if (found < 0)
                    groups.append(Group{mj, QStringList{v.id}});
                else
                    groups[found].ids << v.id;
            }

            // 有版本筛选时，命中的系列排到最前并展开
            if (!mcVer.isEmpty()) {
                std::stable_partition(groups.begin(), groups.end(),
                                      [&](const Group &g) {
                    return g.major.startsWith(mcVer);
                });
            }

            for (const Group &g : groups) {
                auto *top = new QTreeWidgetItem(m_tree);
                top->setText(0, QString("%1 系列（%2）").arg(g.major).arg(g.ids.size()));
                QFont gf = top->font(0);
                gf.setBold(true);
                top->setFont(0, gf);

                for (const QString &id : g.ids) {
                    m_mcList << id;
                    auto *child = new QTreeWidgetItem(top);
                    child->setText(0, id);
                    child->setText(1, typeById.value(id));
                    child->setText(2, "双击查看详情 / 选择加载器");
                    child->setData(0, Qt::UserRole, id);
                }
                if (!mcVer.isEmpty() && g.major.startsWith(mcVer))
                    top->setExpanded(true);
            }
            appendLog(QString("共 %1 个版本").arg(m_mcList.size()));
        });
        watcher->setFuture(QtConcurrent::run([]() { return sp::mojangVersions(); }));
        return;
    }

    showSpinner(true, "正在搜索…");
    auto *watcher = new QFutureWatcher<QPair<QList<sp::MrHit>, QString>>(this);
    connect(watcher, &QFutureWatcher<QPair<QList<sp::MrHit>, QString>>::finished,
            this, [this, watcher]() {
        const auto res = watcher->result();
        watcher->deleteLater();
        showSpinner(false);
        m_hits = res.first;

        if (m_hits.isEmpty()) {
            appendLog("没有结果" + (res.second.isEmpty() ? QString()
                                                        : "（" + res.second + "）"));
            return;
        }
        for (const auto &h : m_hits) {
            const int row = m_table->rowCount();
            m_table->insertRow(row);
            m_table->setItem(row, 0, new QTableWidgetItem(h.title));
            m_table->setItem(row, 1, new QTableWidgetItem(h.description));
            m_table->setItem(row, 2, new QTableWidgetItem(h.gameVersions.mid(0, 3).join(", ")));
            m_table->setItem(row, 3, new QTableWidgetItem("Modrinth"));
            m_table->setItem(row, 4, new QTableWidgetItem(QString::number(h.downloads)));
        }
        appendLog(QString("找到 %1 个结果（双击查看详情）").arg(m_hits.size()));
    });
    watcher->setFuture(QtConcurrent::run([q, kind, mcVer, loader]() {
        QString err;
        const auto hits = sp::mrSearch(q, kind, mcVer, loader, &err);
        return qMakePair(hits, err);
    }));
}

void MainWindow::onResultsActivated()
{
    if (m_kind == "mcver") {
        auto *it = m_tree->currentItem();
        if (!it || !it->parent())
            return;                        // 点的是分组标题
        openMcDetail(it->data(0, Qt::UserRole).toString());
        return;
    }
    const int row = m_table->currentRow();
    if (row >= 0 && row < m_hits.size())
        openDetail(row);
}

// ---------------------------------------------------------------- 详情
void MainWindow::openDetail(int hitIndex)
{
    if (hitIndex < 0 || hitIndex >= m_hits.size())
        return;
    const sp::MrHit h = m_hits.at(hitIndex);
    m_detId = h.id;
    m_detType = m_kind;
    m_pages->setCurrentIndex(2);

    m_detTitle->setText(h.title);
    m_detMeta->setText(QString("作者 %1  ·  下载 %2")
                           .arg(h.author.isEmpty() ? "-" : h.author)
                           .arg(h.downloads));
    m_detBody->setPlainText("正在加载详情…");
    m_detTable->setRowCount(0);
    appendLog("打开详情页：" + h.title);

    const QString id = h.id;
    auto *watcher = new QFutureWatcher<QPair<sp::MrProject, QList<sp::MrVersionRow>>>(this);
    connect(watcher, &QFutureWatcher<QPair<sp::MrProject, QList<sp::MrVersionRow>>>::finished,
            this, [this, watcher]() {
        const auto res = watcher->result();
        watcher->deleteLater();
        const sp::MrProject &p = res.first;

        if (p.title.isEmpty() && res.second.isEmpty()) {
            m_detBody->setPlainText("详情获取失败（网络），可直接点右上角下载。原简介："
                                    + m_detMeta->text());
        } else {
            m_detBody->setPlainText(p.body.isEmpty() ? p.description : p.body);
        }
        m_detMeta->setText(QString("下载 %1  ·  加载器 %2  ·  版本 %3")
                               .arg(p.downloads)
                               .arg(p.loaders.join("/"))
                               .arg(p.gameVersions.mid(0, 6).join(", ")));

        for (const auto &v : res.second) {
            const int row = m_detTable->rowCount();
            m_detTable->insertRow(row);
            m_detTable->setItem(row, 0, new QTableWidgetItem(v.name));
            m_detTable->setItem(row, 1, new QTableWidgetItem(v.versionNumber));
            m_detTable->setItem(row, 2, new QTableWidgetItem(
                QString("%1 / %2").arg(v.gameVersions.join(","), v.loaders.join(","))));
            m_detTable->setItem(row, 3, new QTableWidgetItem(v.date));
        }
    });
    watcher->setFuture(QtConcurrent::run([id]() {
        return qMakePair(sp::mrProject(id), sp::mrVersions(id));
    }));
}

void MainWindow::onDetailBack() { m_pages->setCurrentIndex(0); }

void MainWindow::onDetailDownload()
{
    if (m_detId.isEmpty())
        return;
    QVariantMap payload;
    payload["id"] = m_detId;
    payload["type"] = m_detType;
    payload["mc"] = m_editMcVer->text().trimmed();
    payload["loader"] = (m_cmbLoader->currentIndex() <= 0)
                            ? QString() : m_cmbLoader->currentText();
    payload["root"] = mcRoot();
    payload["target"] = m_cmbTarget->currentText();

    enqueue("下载 " + m_detTitle->text(), "modrinth", payload, [this, payload]() {
        return sp::mrInstall(payload["id"].toString(), payload["type"].toString(),
                             payload["mc"].toString(), payload["loader"].toString(),
                             payload["root"].toString(), payload["target"].toString(),
                             *m_dl, [this](const QString &s) {
            QMetaObject::invokeMethod(this, "appendLog", Qt::QueuedConnection,
                                      Q_ARG(QString, s));
        });
    });
    m_pages->setCurrentIndex(1);
}

// ---------------------------------------------------------------- 下载
void MainWindow::onOpenDetailButton()
{
    onResultsActivated();
}

void MainWindow::onDownloadSelected()
{
    if (m_kind == "mcver") {
        // MC 版本：安装入口统一放在版本详情页里（选加载器后安装）
        auto *it = m_tree->currentItem();
        if (!it || !it->parent()) {
            QMessageBox::information(this, "提示", "请先选中一个 Minecraft 版本。");
            return;
        }
        openMcDetail(it->data(0, Qt::UserRole).toString());
        return;
    }

    const int row = m_table->currentRow();
    if (row < 0 || row >= m_hits.size()) {
        QMessageBox::information(this, "提示", "请先选中一项。");
        return;
    }
    const sp::MrHit hit = m_hits.at(row);

    QVariantMap payload;
    payload["id"] = hit.id;
    payload["type"] = m_kind;
    payload["mc"] = m_editMcVer->text().trimmed();
    payload["loader"] = (m_cmbLoader->currentIndex() <= 0)
                            ? QString() : m_cmbLoader->currentText();
    payload["root"] = mcRoot();
    payload["target"] = m_cmbTarget->currentText();

    enqueue("下载 " + hit.title, "modrinth", payload, [this, payload]() {
        return sp::mrInstall(payload["id"].toString(), payload["type"].toString(),
                             payload["mc"].toString(), payload["loader"].toString(),
                             payload["root"].toString(), payload["target"].toString(),
                             *m_dl, [this](const QString &s) {
            QMetaObject::invokeMethod(this, "appendLog", Qt::QueuedConnection,
                                      Q_ARG(QString, s));
        });
    });
    m_pages->setCurrentIndex(1);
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
