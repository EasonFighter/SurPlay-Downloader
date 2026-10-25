#include "mainwindow.h"

#include "downloader.h"
#include "loaders.h"
#include "mojang.h"
#include "theme.h"
#include "util.h"

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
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
#include <QSettings>
#include <QScrollBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QTableWidget>
#include <QThread>
#include <QThreadPool>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace {
const char *kCategories[] = { "全部", "正式版", "快照", "远古版" };

QString categoryOfType(const QString &type)
{
    if (type == "release") return "正式版";
    if (type == "snapshot") return "快照";
    if (type == "old_beta" || type == "old_alpha") return "远古版";
    return "其他";
}
} // namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    setWindowTitle(QString("SurPlay 资源下载器 %1").arg(APP_VERSION_STR));
    resize(1180, 760);

    m_dl = new sp::Downloader([this](const QString &s) {
        QMetaObject::invokeMethod(this, "appendLog", Qt::QueuedConnection, Q_ARG(QString, s));
    });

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
    body->addWidget(m_pages);
    root->addLayout(body, 1);
    setCentralWidget(central);

    connect(this, &MainWindow::logLine, this, &MainWindow::appendLog);
    connect(this, &MainWindow::progress, this, &MainWindow::setProgress);
    connect(this, &MainWindow::workDone, this,
            [this](const QString &title, const QString &msg, bool err) {
                appendLog(msg);
                if (err) QMessageBox::warning(this, title, msg);
                else     QMessageBox::information(this, title, msg);
            });

    // 主题（默认跟随上次选择，首次为浅色）
    QSettings st;
    m_dark = st.value("ui/dark", false).toBool();
    applyTheme();
    reloadInstalledVersions();
    setKind("mcver");
    appendLog("就绪：左侧选类型 → 输入关键词 → 搜索 → 双击结果下载安装。");
}

MainWindow::~MainWindow()
{
    if (m_dl)
        m_dl->cancel();
    delete m_dl;
}

QString MainWindow::mcRoot() const
{
    return m_editDir ? m_editDir->text().trimmed() : sp::kDefaultMcDir;
}

// ---------------------------------------------------------------- 顶栏
QWidget *MainWindow::buildHeader()
{
    auto *header = new QFrame(this);
    m_header = header;
    header->setObjectName("header");
    header->setFixedHeight(48);
    auto *h = new QHBoxLayout(header);
    h->setContentsMargins(16, 6, 16, 6);
    h->setSpacing(10);

    auto *title = new QLabel("SurPlay 资源下载器", header);
    QFont f = title->font();
    f.setPointSize(12);
    f.setBold(true);
    title->setFont(f);
    h->addWidget(title);

    auto *ver = new QLabel(QString("%1  ·  Mojang 官方源 + Modrinth").arg(APP_VERSION_STR), header);
    ver->setObjectName("headerSub");
    h->addWidget(ver);
    h->addStretch(1);

    m_btnTheme = new QPushButton(header);
    m_btnTheme->setMinimumWidth(96);
    m_btnTheme->setCursor(Qt::PointingHandCursor);
    connect(m_btnTheme, &QPushButton::clicked, this, &MainWindow::onToggleTheme);
    h->addWidget(m_btnTheme);

    m_btnComplete = new QPushButton("文件补全", header);
    m_btnComplete->setMinimumWidth(96);
    connect(m_btnComplete, &QPushButton::clicked, this, &MainWindow::onShowComplete);
    h->addWidget(m_btnComplete);

    m_btnTasks = new QPushButton("下载任务", header);
    m_btnTasks->setMinimumWidth(96);
    connect(m_btnTasks, &QPushButton::clicked, this, &MainWindow::onShowTasks);
    h->addWidget(m_btnTasks);
    return header;
}

// ---------------------------------------------------------------- 侧栏
QWidget *MainWindow::buildSidebar()
{
    auto *side = new QFrame(this);
    side->setFixedWidth(190);
    side->setFrameShape(QFrame::NoFrame);
    auto *v = new QVBoxLayout(side);
    v->setContentsMargins(0, 8, 0, 8);
    v->setSpacing(2);

    m_nav = new QListWidget(side);
    m_nav->setFrameShape(QFrame::NoFrame);
    m_nav->setObjectName("nav");
    auto addSection = [&](const QString &text) {
        auto *it = new QListWidgetItem(text, m_nav);
        it->setFlags(Qt::NoItemFlags);
        QFont sf = it->font();
        sf.setBold(true);
        sf.setPointSize(10);
        sf.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
        it->setFont(sf);
        it->setForeground(QColor(m_dark ? "#4EA1F3" : "#0078D4"));
        it->setSizeHint(QSize(0, 34));
    };
    auto addItem = [&](const QString &text, const QString &kind) {
        auto *it = new QListWidgetItem(text, m_nav);
        it->setData(Qt::UserRole, kind);
    };
    addSection("Minecraft");
    addItem("Minecraft", "mcver");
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
    v->setContentsMargins(16, 12, 16, 12);
    v->setSpacing(8);

    // 游戏目录
    auto *row0 = new QHBoxLayout;
    row0->addWidget(new QLabel("游戏目录"));
    m_editDir = new QLineEdit(sp::kDefaultMcDir);
    row0->addWidget(m_editDir, 1);
    auto *btnBrowse = new QPushButton("浏览");
    connect(btnBrowse, &QPushButton::clicked, this, &MainWindow::onBrowse);
    row0->addWidget(btnBrowse);
    v->addLayout(row0);

    // 搜索卡片
    auto *card = new QGroupBox("搜索", page);
    auto *cv = new QVBoxLayout(card);
    cv->setSpacing(8);

    auto *r1 = new QHBoxLayout;
    m_editQuery = new QLineEdit;
    m_editQuery->setPlaceholderText("输入关键词，例如 sodium / cobbblemon / faithful");
    connect(m_editQuery, &QLineEdit::returnPressed, this, &MainWindow::onSearch);
    r1->addWidget(m_editQuery, 1);
    auto *btnSearch = new QPushButton("搜索");
    btnSearch->setObjectName("accent");
    btnSearch->setDefault(true);
    btnSearch->setMinimumWidth(88);
    connect(btnSearch, &QPushButton::clicked, this, &MainWindow::onSearch);
    r1->addWidget(btnSearch);
    cv->addLayout(r1);

    auto *r2 = new QHBoxLayout;
    r2->addWidget(new QLabel("版本"));
    m_editMcVer = new QLineEdit;
    m_editMcVer->setFixedWidth(96);
    m_editMcVer->setPlaceholderText("如 26.1");
    r2->addWidget(m_editMcVer);
    r2->addSpacing(12);
    r2->addWidget(new QLabel("加载器"));
    m_cmbLoader = new QComboBox;
    m_cmbLoader->addItems({"原版", "fabric", "quilt", "forge", "neoforge"});
    m_cmbLoader->setMinimumWidth(120);
    r2->addWidget(m_cmbLoader);
    m_lblHint = new QLabel;
    m_lblHint->setObjectName("hint");
    r2->addWidget(m_lblHint);
    r2->addStretch(1);
    cv->addLayout(r2);

    // 分类胶囊（仅 MC 版本页）
    m_chips = new QWidget;
    auto *ch = new QHBoxLayout(m_chips);
    ch->setContentsMargins(0, 0, 0, 0);
    ch->setSpacing(6);
    for (const char *c : kCategories) {
        auto *btn = new QPushButton(QString::fromUtf8(c));
        btn->setCheckable(true);
        btn->setChecked(QString::fromUtf8(c) == m_category);
        btn->setMinimumWidth(64);
        connect(btn, &QPushButton::clicked, this, &MainWindow::onCategoryChip);
        ch->addWidget(btn);
        m_chipButtons << btn;
    }
    ch->addStretch(1);
    cv->addWidget(m_chips);
    v->addWidget(card);

    // 结果表
    m_table = new QTableWidget(0, 5);
    m_table->setHorizontalHeaderLabels({"名称", "简介", "分类 / 版本", "来源", "下载量"});
    m_table->verticalHeader()->setVisible(false);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->horizontalHeader()->setStretchLastSection(false);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->setColumnWidth(0, 250);
    m_table->setColumnWidth(2, 150);
    m_table->setColumnWidth(3, 120);
    m_table->setColumnWidth(4, 100);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, &MainWindow::onOpenDetail);
    v->addWidget(m_table, 1);

    // 安装目标
    auto *row4 = new QHBoxLayout;
    row4->addWidget(new QLabel("安装到版本"));
    m_cmbTarget = new QComboBox;
    m_cmbTarget->setMinimumWidth(240);
    row4->addWidget(m_cmbTarget);
    auto *btnRefresh = new QPushButton("刷新");
    connect(btnRefresh, &QPushButton::clicked, this, &MainWindow::onRefreshVersions);
    row4->addWidget(btnRefresh);
    m_btnDownload = new QPushButton("下载并安装");
    m_btnDownload->setObjectName("accent");
    m_btnDownload->setMinimumWidth(120);
    connect(m_btnDownload, &QPushButton::clicked, this, &MainWindow::onDownloadSelected);
    row4->addWidget(m_btnDownload);
    row4->addStretch(1);
    auto *btnTasks2 = new QPushButton("下载任务");
    connect(btnTasks2, &QPushButton::clicked, this, &MainWindow::onShowTasks);
    row4->addWidget(btnTasks2);
    v->addLayout(row4);

    m_progress = new QProgressBar;
    m_progress->setRange(0, 100);
    m_progress->setValue(0);
    m_progress->setTextVisible(true);
    v->addWidget(m_progress);

    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setFixedHeight(112);
    m_log->setMaximumBlockCount(2000);
    v->addWidget(m_log);
    return page;
}

QWidget *MainWindow::buildTasksPage()
{
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(16, 12, 16, 12);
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
    m_taskTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_taskTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Interactive);
    m_taskTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Interactive);
    m_taskTable->setColumnWidth(1, 220);
    m_taskTable->setColumnWidth(2, 150);
    m_taskTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    v->addWidget(m_taskTable, 1);

    auto *back = new QPushButton("返回列表", page);
    connect(back, &QPushButton::clicked, this, [this] { m_pages->setCurrentIndex(0); });
    auto *row = new QHBoxLayout;
    row->addStretch(1);
    row->addWidget(back);
    v->addLayout(row);
    return page;
}

// ---------------------------------------------------------------- 逻辑
void MainWindow::setKind(const QString &kind)
{
    m_kind = kind;
    if (kind == "mcver") {
        m_lblHint->setText("留空=全部；加载器可选 原版/Fabric/Quilt/Forge/NeoForge（下载时自动安装）");
        m_chips->setVisible(true);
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
        m_chips->setVisible(false);
        if (m_cmbLoader->currentIndex() == 0)
            m_cmbLoader->setCurrentIndex(1);
    }
}

void MainWindow::applyTheme()
{
    theme::apply(*qApp, m_dark);
    QSettings().setValue("ui/dark", m_dark);

    if (m_btnTheme)
        m_btnTheme->setText(m_dark ? "浅色模式" : "深色模式");

    if (m_header) {
        m_header->setStyleSheet(
            QString("#header { background: %1; }"
                    "#header QLabel { color: %2; }"
                    "#header QLabel#headerSub { color: %3; }"
                    "#header QPushButton { background: rgba(255,255,255,0.16); color: #FFFFFF;"
                    " border: 1px solid rgba(255,255,255,0.30); border-radius: 6px;"
                    " padding: 5px 12px; min-height: 18px; }"
                    "#header QPushButton:hover { background: rgba(255,255,255,0.28); }"
                    "#header QPushButton:pressed { background: rgba(255,255,255,0.40); }")
                .arg(theme::headerBg(m_dark), theme::headerText(m_dark),
                     theme::headerSubText(m_dark)));
    }

    // 侧栏分组标题颜色跟主题走
    if (m_nav) {
        for (int i = 0; i < m_nav->count(); ++i) {
            auto *it = m_nav->item(i);
            if (it->flags() == Qt::NoItemFlags)
                it->setForeground(QColor(m_dark ? "#4EA1F3" : "#0078D4"));
        }
    }
}

void MainWindow::onToggleTheme()
{
    m_dark = !m_dark;
    applyTheme();
    appendLog(m_dark ? "已切换到深色模式" : "已切换到浅色模式");
}

void MainWindow::onNavChanged(int row)
{
    if (row < 0 || !m_nav->item(row))
        return;
    const QString kind = m_nav->item(row)->data(Qt::UserRole).toString();
    if (kind.isEmpty())
        return;
    setKind(kind);
}

void MainWindow::onCategoryChip()
{
    auto *btn = qobject_cast<QPushButton *>(sender());
    if (!btn)
        return;
    m_category = btn->text();
    for (auto *b : m_chipButtons)
        b->setChecked(b == btn);
    if (!m_mcList.isEmpty())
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
    const QStringList vers = sp::installedVersions(mcRoot());
    m_cmbTarget->addItems(vers);
    if (!cur.isEmpty() && vers.contains(cur))
        m_cmbTarget->setCurrentText(cur);
}

void MainWindow::onRefreshVersions()
{
    reloadInstalledVersions();
    appendLog(QString("已刷新版本列表（%1 个）").arg(m_cmbTarget->count()));
}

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

void MainWindow::startWork(const QString &title, std::function<QString()> fn)
{
    if (m_taskTable) {
        const int row = m_taskTable->rowCount();
        m_taskTable->insertRow(row);
        m_taskTable->setItem(row, 0, new QTableWidgetItem(title));
        m_taskTable->setItem(row, 1, new QTableWidgetItem("进行中…"));
        m_taskTable->setItem(row, 2,
            new QTableWidgetItem(QDateTime::currentDateTime().toString("HH:mm:ss")));
    }
    emit progress(0);
    m_btnDownload->setEnabled(false);

    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, title]() {
        const QString msg = watcher->result();
        watcher->deleteLater();
        m_btnDownload->setEnabled(true);
        emit progress(100);
        if (m_taskTable && m_taskTable->rowCount() > 0) {
            const int row = m_taskTable->rowCount() - 1;
            if (auto *it = m_taskTable->item(row, 1))
                it->setText(msg.contains("失败") ? "有失败项" : "完成");
        }
        emit workDone(title, msg, false);
    });
    watcher->setFuture(QtConcurrent::run([fn]() { return fn(); }));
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
    m_table->setRowCount(0);
    m_hits.clear();
    m_mcList.clear();

    if (kind == "mcver") {
        appendLog("正在获取 Minecraft 版本清单…");
        const auto vers = sp::mojangVersions();
        m_table->setRowCount(0);
        for (const auto &v : vers) {
            const QString cat = categoryOfType(v.type);
            if (m_category != "全部" && cat != m_category)
                continue;
            if (!q.isEmpty() && !v.id.contains(q, Qt::CaseInsensitive))
                continue;
            m_mcList << v.id;
            const int row = m_table->rowCount();
            m_table->insertRow(row);
            m_table->setItem(row, 0, new QTableWidgetItem(v.id));
            m_table->setItem(row, 1, new QTableWidgetItem("Minecraft " + v.id));
            m_table->setItem(row, 2, new QTableWidgetItem(cat));
            m_table->setItem(row, 3, new QTableWidgetItem("Mojang"));
            m_table->setItem(row, 4, new QTableWidgetItem("-"));
        }
        appendLog(QString("共 %1 个版本").arg(m_mcList.size()));
        return;
    }

    appendLog(QString("正在搜索 Modrinth：%1").arg(q));
    QString err;
    const QList<sp::MrHit> hits = sp::mrSearch(q, kind, mcVer, loader, &err);
    if (hits.isEmpty()) {
        appendLog("没有结果" + (err.isEmpty() ? QString() : "（" + err + "）"));
        return;
    }
    m_hits = hits;
    for (const auto &h : hits) {
        const int row = m_table->rowCount();
        m_table->insertRow(row);
        m_table->setItem(row, 0, new QTableWidgetItem(h.title));
        m_table->setItem(row, 1, new QTableWidgetItem(h.description));
        m_table->setItem(row, 2, new QTableWidgetItem(h.gameVersions.mid(0, 2).join(", ")));
        m_table->setItem(row, 3, new QTableWidgetItem("Modrinth"));
        m_table->setItem(row, 4, new QTableWidgetItem(QString::number(h.downloads)));
    }
    appendLog(QString("找到 %1 个结果").arg(hits.size()));
}

void MainWindow::onOpenDetail(int row, int col)
{
    Q_UNUSED(col);
    if (row < 0)
        return;
    m_table->selectRow(row);
    onDownloadSelected();
}

void MainWindow::onDownloadSelected()
{
    const int row = m_table->currentRow();
    if (row < 0) {
        QMessageBox::information(this, "提示", "请先在列表里选中一项。");
        return;
    }
    const QString root = mcRoot();
    const QString target = m_cmbTarget->currentText();
    const QString mcVer = m_editMcVer->text().trimmed();
    const QString loader = (m_cmbLoader->currentIndex() <= 0)
                               ? QString()
                               : m_cmbLoader->currentText();

    if (m_kind == "mcver") {
        if (row >= m_mcList.size())
            return;
        const QString ver = m_mcList.at(row);
        const QString lk = (m_cmbLoader->currentIndex() <= 0)
                               ? QString()
                               : m_cmbLoader->currentText();
        const QString title = QString("安装 Minecraft %1 %2").arg(ver, lk);
        startWork(title, [this, root, ver, lk]() {
            return sp::installVersion(root, ver, *m_dl,
                [this](const QString &s) { QMetaObject::invokeMethod(this, "appendLog",
                        Qt::QueuedConnection, Q_ARG(QString, s)); },
                [this](int p) { QMetaObject::invokeMethod(this, "setProgress",
                        Qt::QueuedConnection, Q_ARG(int, p)); },
                lk);
        });
        return;
    }

    if (row >= m_hits.size())
        return;
    const sp::MrHit hit = m_hits.at(row);
    const QString type = m_kind;
    const QString title = QString("下载 %1").arg(hit.title);
    startWork(title, [this, hit, type, mcVer, loader, root, target]() {
        return sp::mrInstall(hit.id, type, mcVer, loader, root, target, *m_dl,
            [this](const QString &s) { QMetaObject::invokeMethod(this, "appendLog",
                    Qt::QueuedConnection, Q_ARG(QString, s)); });
    });
}

// ---------------------------------------------------------------- 任务页 / 补全
void MainWindow::onShowTasks()
{
    m_pages->setCurrentIndex(1);
}

void MainWindow::onShowComplete()
{
    QDialog dlg(this);
    dlg.setWindowTitle("文件补全");
    dlg.resize(520, 420);
    auto *v = new QVBoxLayout(&dlg);
    v->addWidget(new QLabel("选择 .minecraft 下的版本，补齐缺失文件（含资产对象与 Java 运行时）：", &dlg));

    auto *list = new QListWidget(&dlg);
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    for (const QString &id : sp::installedVersions(mcRoot()))
        list->addItem(id);
    v->addWidget(list, 1);

    auto *row = new QHBoxLayout;
    auto *btnAll = new QPushButton("补全全部", &dlg);
    auto *btnSel = new QPushButton("补全选中", &dlg);
    btnSel->setObjectName("accent");
    btnSel->setDefault(true);
    auto *btnClose = new QPushButton("关闭", &dlg);
    row->addWidget(btnAll);
    row->addStretch(1);
    row->addWidget(btnClose);
    row->addWidget(btnSel);
    v->addLayout(row);

    connect(btnClose, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(btnSel, &QPushButton::clicked, &dlg, [this, list, &dlg]() {
        QStringList sel;
        for (auto *it : list->selectedItems())
            sel << it->text();
        if (sel.isEmpty()) {
            QMessageBox::information(&dlg, "提示", "请先选择要补全的版本。");
            return;
        }
        dlg.accept();
        const QString root = mcRoot();
        for (const QString &vid : sel) {
            startWork("补全 " + vid, [this, root, vid]() {
                return sp::completeVersion(root, vid, *m_dl,
                    [this](const QString &s) { QMetaObject::invokeMethod(this, "appendLog",
                            Qt::QueuedConnection, Q_ARG(QString, s)); },
                    [this](int p) { QMetaObject::invokeMethod(this, "setProgress",
                            Qt::QueuedConnection, Q_ARG(int, p)); });
            });
        }
    });
    connect(btnAll, &QPushButton::clicked, &dlg, [this, list, &dlg]() {
        QStringList sel;
        for (int i = 0; i < list->count(); ++i)
            sel << list->item(i)->text();
        dlg.accept();
        const QString root = mcRoot();
        for (const QString &vid : sel) {
            startWork("补全 " + vid, [this, root, vid]() {
                return sp::completeVersion(root, vid, *m_dl,
                    [this](const QString &s) { QMetaObject::invokeMethod(this, "appendLog",
                            Qt::QueuedConnection, Q_ARG(QString, s)); },
                    [this](int p) { QMetaObject::invokeMethod(this, "setProgress",
                            Qt::QueuedConnection, Q_ARG(int, p)); });
            });
        }
    });
    dlg.exec();
}
