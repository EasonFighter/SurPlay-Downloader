// mainwindow_ui.cpp — 页面构建与导航（顶栏/侧栏/列表/任务/详情/MC详情页）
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
#include <QStyle>
#include <QTreeWidget>
#include <QtConcurrent>
#include "mw_helpers.h"

using namespace sp::mw;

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
    m_btnUpdate = new QPushButton("检查更新", header);
    m_btnSettings = new QPushButton("设置", header);
    for (auto *b : {m_btnComplete, m_btnTasks, m_btnUpdate, m_btnSettings}) {
        b->setMinimumSize(84, 30);
        b->setCursor(Qt::PointingHandCursor);
        h->addWidget(b);
    }
    connect(m_btnComplete, &QPushButton::clicked, this, &MainWindow::onShowComplete);
    connect(m_btnTasks, &QPushButton::clicked, this, &MainWindow::onShowTasks);
    connect(m_btnUpdate, &QPushButton::clicked, this, &MainWindow::onCheckUpdate);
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
    m_mcScroll = new QScrollArea;
    m_mcScroll->setWidgetResizable(true);
    m_mcScroll->setFrameShape(QFrame::NoFrame);
    m_mcScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_mcHost = new QWidget;
    m_mcLayout = new QVBoxLayout(m_mcHost);
    m_mcLayout->setContentsMargins(0, 0, 6, 0);
    m_mcLayout->setSpacing(10);
    m_mcLayout->addStretch(1);
    m_mcScroll->setWidget(m_mcHost);
    m_results->addWidget(m_mcScroll);

    m_resScroll = new QScrollArea;
    m_resScroll->setWidgetResizable(true);
    m_resScroll->setFrameShape(QFrame::NoFrame);
    m_resScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_resHost = new QWidget;
    m_resLayout = new QVBoxLayout(m_resHost);
    m_resLayout->setContentsMargins(0, 0, 6, 0);
    m_resLayout->setSpacing(8);
    m_resLayout->addStretch(1);
    m_resScroll->setWidget(m_resHost);
    m_results->addWidget(m_resScroll);
    v->addWidget(m_results, 1);

    // 筛选行（来源 / 标签 / 排序）
    auto *rowF = new QHBoxLayout;
    rowF->addWidget(new QLabel("来源"));
    auto *cmbSrc = new QComboBox;
    cmbSrc->addItem("Modrinth");
    cmbSrc->setFixedWidth(120);
    rowF->addWidget(cmbSrc);
    rowF->addSpacing(10);
    rowF->addWidget(new QLabel("标签"));
    m_cmbTag = new QComboBox;
    m_cmbTag->addItems({"全部", "optimization", "decoration", "technology",
                        "storage", "adventure", "worldgen", "library"});
    m_cmbTag->setFixedWidth(140);
    rowF->addWidget(m_cmbTag);
    rowF->addSpacing(10);
    rowF->addWidget(new QLabel("排序"));
    m_cmbSort = new QComboBox;
    m_cmbSort->addItem("默认", "relevance");
    m_cmbSort->addItem("下载量", "downloads");
    m_cmbSort->addItem("最近更新", "updated");
    m_cmbSort->setFixedWidth(120);
    rowF->addWidget(m_cmbSort);
    auto *btnReload = new QPushButton("刷新");
    btnReload->setFixedSize(60, 28);
    connect(btnReload, &QPushButton::clicked, this, &MainWindow::onSearch);
    rowF->addWidget(btnReload);
    rowF->addStretch(1);
    m_filterBox = new QWidget;
    auto *fb = new QVBoxLayout(m_filterBox);
    fb->setContentsMargins(0, 0, 0, 0);
    fb->setSpacing(6);
    fb->addLayout(rowF);
    v->addWidget(m_filterBox);

    // 下载位置（整合包除外，可自选）
    auto *rowDl = new QHBoxLayout;
    rowDl->addWidget(new QLabel("下载位置"));
    m_editDlDir = new QLineEdit;
    m_editDlDir->setPlaceholderText("留空 = 自动放到对应目录（mods / resourcepacks / shaderpacks）");
    rowDl->addWidget(m_editDlDir, 1);
    m_btnDlDir = new QPushButton("浏览");
    m_btnDlDir->setFixedSize(64, 30);
    connect(m_btnDlDir, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, "选择下载目录", mcRoot());
        if (!d.isEmpty())
            m_editDlDir->setText(QDir::toNativeSeparators(d));
    });
    rowDl->addWidget(m_btnDlDir);
    fb->addLayout(rowDl);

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
    fb->addLayout(row4);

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

    m_detScroll = new QScrollArea;
    m_detScroll->setWidgetResizable(true);
    m_detScroll->setFrameShape(QFrame::NoFrame);
    m_detScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_detHost = new QWidget;
    m_detLayout = new QVBoxLayout(m_detHost);
    m_detLayout->setContentsMargins(0, 0, 6, 0);
    m_detLayout->setSpacing(8);
    m_detLayout->addStretch(1);
    m_detScroll->setWidget(m_detHost);
    v->addWidget(m_detScroll, 3);
    return page;
}

// ---------------------------------------------------------------- MC 版本详情页（PCL 风格）
QWidget *MainWindow::buildMcDetailPage()
{
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(16, 12, 16, 12);
    v->setSpacing(12);

    // 顶部：返回 + 图标 + 版本号
    auto *topCard = new ui::Card(page);
    auto *back = new QPushButton("<", topCard);
    back->setObjectName("iconBtn");
    back->setFixedSize(30, 30);
    back->setCursor(Qt::PointingHandCursor);
    connect(back, &QPushButton::clicked, this, [this] { m_pages->setCurrentIndex(0); });
    topCard->row()->insertWidget(0, back);

    auto *badge = new QLabel("MC", topCard);
    badge->setFixedSize(34, 34);
    badge->setAlignment(Qt::AlignCenter);
    badge->setStyleSheet("background:#3A6B3A; color:#FFFFFF; border-radius:8px; font-weight:700;");
    topCard->row()->insertWidget(1, badge);

    m_mcLoaderVer = new QLineEdit(topCard);          // 这里放版本号，可改
    m_mcLoaderVer->setMinimumHeight(32);
    m_mcLoaderVer->setObjectName("versionEdit");
    topCard->row()->addWidget(m_mcLoaderVer, 1);
    v->addWidget(topCard);

    // 中间：加载器条目
    auto *listCard = new ui::Card(page);

    struct LoaderDef { const char *name; const char *key; const char *status; bool usable; };
    const LoaderDef defs[] = {
        {"Forge",    "forge",    "可以添加",     true},
        {"NeoForge", "neoforge", "可以添加",     true},
        {"Fabric",   "fabric",   "可以添加",     true},
        {"Quilt",    "quilt",    "可以添加",     true},
        {"LabyMod",  "labymod",  "暂不支持",     false},
        {"OptiFine", "optifine", "无可用版本",   false},
    };
    for (const auto &d : defs) {
        const QString nm = QString::fromUtf8(d.name);
        auto *row = new ui::ItemRow(nm.left(1), nm, "", QString::fromUtf8(d.status));
        row->setClickable(d.usable);
        const QString key = QString::fromUtf8(d.key);
        const QString name = QString::fromUtf8(d.name);
        row->setProperty("loaderKey", key);
        connect(row, &ui::ItemRow::clicked, this, [this, key, name] {
            m_mcLoaderName = key;
            for (auto *r : m_mcRows)
                r->setProperty("selected", r->property("loaderKey").toString() == key);
            for (auto *r : m_mcRows) {
                r->style()->unpolish(r);
                r->style()->polish(r);
            }
            appendLog("已选择加载器：" + name);
        });
        m_mcRows << row;
        listCard->body()->addWidget(row);
    }
    v->addWidget(listCard, 1);

    // 底部：居中开始下载
    auto *row = new QHBoxLayout;
    row->addStretch(1);
    auto *btnInstall = new QPushButton("开始下载");
    btnInstall->setObjectName("accent");
    btnInstall->setMinimumSize(150, 38);
    btnInstall->setCursor(Qt::PointingHandCursor);
    connect(btnInstall, &QPushButton::clicked, this, &MainWindow::onMcInstall);
    row->addWidget(btnInstall);
    row->addStretch(1);
    v->addLayout(row);
    return page;
}

void MainWindow::setKind(const QString &kind)
{
    m_kind = kind;
    const bool mc = (kind == "mcver");
    m_results->setCurrentIndex(mc ? 0 : 1);
    m_chips->setVisible(mc);
    if (m_filterBox)
        m_filterBox->setVisible(!mc);   // 筛选/下载位置只对社区资源有意义
    if (m_editDlDir) {
        const bool fixed = (kind == "modpack");
        m_editDlDir->setEnabled(!fixed);
        m_btnDlDir->setEnabled(!fixed);
        m_editDlDir->setPlaceholderText(fixed
            ? "整合包固定安装到所选版本（不可自选）"
            : "留空 = 自动放到对应目录（mods / resourcepacks / shaderpacks）");
    }
    if (mc) {
        m_lblHint->setText("点击版本行进入详情页，再选加载器");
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

