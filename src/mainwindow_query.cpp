// mainwindow_query.cpp — 搜索/详情/下载/安装动作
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

void MainWindow::openMcDetail(const QString &verId)
{
    m_mcVer = verId;
    m_mcLoaderVer->setText(verId);
    m_mcLoaderName.clear();
    for (auto *r : m_mcRows) {
        r->setProperty("selected", false);
        r->style()->unpolish(r);
        r->style()->polish(r);
    }
    m_pages->setCurrentIndex(3);
}

void MainWindow::onMcInstall()
{
    const QString ver = m_mcLoaderVer->text().trimmed();
    if (ver.isEmpty()) {
        QMessageBox::information(this, "提示", "请填写 Minecraft 版本号。");
        return;
    }
    const QString lk = m_mcLoaderName;                 // 空 = 原版
    const QString label = lk.isEmpty() ? QString("原版") : lk;

    QVariantMap payload;
    payload["ver"] = ver;
    payload["loader"] = lk;
    payload["loaderVer"] = QString();
    payload["root"] = mcRoot();

    enqueue(QString("安装 %1 %2").arg(ver, label), "mc", payload, [this, payload]() {
        return sp::installVersion(payload["root"].toString(),
                                  payload["ver"].toString(), *m_dl,
            [this](const QString &s) { QMetaObject::invokeMethod(this, "appendLog",
                    Qt::QueuedConnection, Q_ARG(QString, s)); },
            [this](int p) { QMetaObject::invokeMethod(this, "setProgress",
                    Qt::QueuedConnection, Q_ARG(int, p)); },
            payload["loader"].toString(),
            payload["loaderVer"].toString());
    });
    m_mcVer = ver;
    m_pages->setCurrentIndex(1);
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

    m_hits.clear();
    m_mcList.clear();

    if (kind == "mcver") {
        showSpinner(true, "正在获取版本列表…");
        auto *watcher = new QFutureWatcher<QList<sp::McVersionInfo>>(this);
        connect(watcher, &QFutureWatcher<QList<sp::McVersionInfo>>::finished, this,
                [this, watcher, q, cat, mcVer, loader]() {
            QElapsedTimer renderTimer;
            renderTimer.start();
            const auto vers = watcher->result();
            watcher->deleteLater();
            showSpinner(false);

            // 清空旧内容（保留末尾 stretch）
            while (m_mcLayout->count() > 1) {
                QLayoutItem *it = m_mcLayout->takeAt(0);
                if (it->widget())
                    it->widget()->deleteLater();
                delete it;
            }

            // ---- 最新版本卡 ----
            QString latestRel, latestSnap, relTime, snapTime;
            for (const auto &v : vers) {
                const QString t = v.releaseTime.left(10).replace('T', ' ');
                if (v.type == "release" && latestRel.isEmpty()) { latestRel = v.id; relTime = t; }
                if (v.type == "snapshot" && latestSnap.isEmpty()) { latestSnap = v.id; snapTime = t; }
                if (!latestRel.isEmpty() && !latestSnap.isEmpty())
                    break;
            }
            if (!latestRel.isEmpty()) {
                auto *card = new ui::Card(m_mcHost);
                auto *lbl = new QLabel("最新版本", card);
                QFont lf = lbl->font();
                lf.setPointSize(10);
                lf.setBold(true);
                lbl->setFont(lf);
                card->body()->addWidget(lbl);
                card->body()->addSpacing(4);
                if (!latestRel.isEmpty()) {
                    auto *r = new ui::ItemRow("MC", latestRel,
                                              "最新正式版，发布于 " + relTime, "正式版");
                    r->setClickable(true);
                    connect(r, &ui::ItemRow::clicked, this, [this, latestRel] { openMcDetail(latestRel); });
                    card->body()->addWidget(r);
                }
                if (!latestSnap.isEmpty()) {
                    auto *r = new ui::ItemRow("预览", latestSnap,
                                              "最新预览版，发布于 " + snapTime, "预览版");
                    r->setClickable(true);
                    connect(r, &ui::ItemRow::clicked, this, [this, latestSnap] { openMcDetail(latestSnap); });
                    card->body()->addWidget(r);
                }
                m_mcLayout->insertWidget(m_mcLayout->count() - 1, card);
            }

            // ---- 四个可折叠分组 ----
            struct Cat { QString name; QStringList ids; };
            QList<Cat> cats{{"正式版", {}}, {"预览版", {}}, {"远古版", {}}, {"愚人节版", {}}};
            for (const auto &v : vers) {
                if (!q.isEmpty() && !v.id.contains(q, Qt::CaseInsensitive))
                    continue;
                int idx = 0;
                if (isAprilFools(v.id))
                    idx = 3;                       // 愚人节版在清单里也是 snapshot，只能靠 id 认
                else if (v.type == "old_beta" || v.type == "old_alpha")
                    idx = 2;
                else if (v.type == "snapshot") {
                    // 早期快照（1.3 / 1.7.1 这类，没有 pre/rc/snapshot 字样）其实是老版本
                    static const QRegularExpression early("^1\\.[0-7](\\.\\d+)?$");
                    idx = early.match(v.id).hasMatch() ? 2 : 1;
                } else if (v.type == "release")
                    idx = 0;
                else
                    idx = 1;
                cats[idx].ids << v.id;
            }
            // 当前筛选想看的分类名（「全部」时为空）
            QString want;
            if (cat == "正式版")      want = "正式版";
            else if (cat == "快照")   want = "预览版";
            else if (cat == "远古版") want = "远古版";
            else if (cat == "愚人节") want = "愚人节版";

            for (const Cat &c : cats) {
                // 筛选时不隐藏其他分组（只是折叠），这样随时能看到还有哪些版本
                auto *sec = new ui::Section(c.name, m_mcHost);
                sec->setCount(c.ids.size());

                // 懒加载 + 分页：一次只建 60 行，其余点「显示更多」再补。
                // 之前是把上千个版本一次性建成控件，展开分组时要等好几秒。
                const QStringList ids = c.ids;
                const QString catName = c.name;
                sec->setLazyBuilder([this, ids, catName](QVBoxLayout *lay) {
                    if (ids.isEmpty()) {
                        auto *empty = new QLabel("没有匹配的版本");
                        empty->setObjectName("muted");
                        lay->addWidget(empty);
                        return;
                    }
                    auto shown = std::make_shared<int>(0);
                    auto *more = new QPushButton;
                    more->setObjectName("moreBtn");
                    more->setCursor(Qt::PointingHandCursor);
                    lay->addWidget(more);

                    auto addPage = std::make_shared<std::function<void()>>();
                    *addPage = [this, ids, catName, shown, addPage, more, lay]() {
                        const int total = ids.size();
                        const int end = qMin(total, *shown + 60);
                        for (int i = *shown; i < end; ++i) {
                            const QString id = ids.at(i);
                            auto *row = new ui::ItemRow(id.left(2), id, "", catName);
                            row->setClickable(true);
                            connect(row, &ui::ItemRow::clicked, this,
                                    [this, id] { openMcDetail(id); });
                            lay->insertWidget(lay->count() - 1, row);
                        }
                        *shown = end;
                        if (end >= total) {
                            more->hide();
                            more->deleteLater();
                        } else {
                            more->setText(QString("显示更多（还有 %1 个）").arg(total - end));
                        }
                    };
                    connect(more, &QPushButton::clicked, this,
                            [addPage]() { (*addPage)(); });
                    (*addPage)();
                });

                // 筛了某个分类就展开那个分类；没筛时默认展开「正式版」
                sec->setExpanded(want.isEmpty() ? (c.name == "正式版") : (c.name == want));
                m_mcLayout->insertWidget(m_mcLayout->count() - 1, sec);
            }
            appendLog(QString("共 %1 个版本，渲染 %2 ms")
                          .arg(vers.size()).arg(renderTimer.elapsed()));
            std::fprintf(stderr, "[BENCH] versions=%d render=%lldms\n",
                         int(vers.size()), (long long)renderTimer.elapsed());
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
        while (m_resLayout->count() > 1) {
            QLayoutItem *it = m_resLayout->takeAt(0);
            if (it->widget())
                it->widget()->deleteLater();
            delete it;
        }
        // 分批渲染：一次 30 张卡，其余点「显示更多」。一次建上百张卡片会明显卡顿。
        QElapsedTimer rt;
        rt.start();
        auto shown = std::make_shared<int>(0);
        auto *more = new QPushButton;
        more->setObjectName("moreBtn");
        more->setCursor(Qt::PointingHandCursor);
        m_resLayout->insertWidget(m_resLayout->count() - 1, more);

        auto addPage = std::make_shared<std::function<void()>>();
        *addPage = [this, shown, addPage, more]() {
            const int total = m_hits.size();
            const int end = qMin(total, *shown + 30);
            for (int i = *shown; i < end; ++i) {
                const sp::MrHit h = m_hits.at(i);
                const QString meta = QString("版本 %1   ·   下载 %2   ·   Modrinth")
                    .arg(h.gameVersions.mid(0, 3).join(", "))
                    .arg(h.downloads);
                auto *card = new ui::ResourceCard(h.title.left(1), h.title,
                                                  h.projectType, h.description, meta);
                card->setProperty("idx", i);
                connect(card, &ui::ResourceCard::clicked, this, [this, i] {
                    m_pickIdx = i;
                    openDetail(i);
                });
                // 卡片必须插在「显示更多」按钮之前（布局末尾有 stretch，不能用 count-1）
                const int moreIdx = m_resLayout->indexOf(more);
                m_resLayout->insertWidget(moreIdx >= 0 ? moreIdx : m_resLayout->count() - 1, card);
            }
            *shown = end;
            if (end >= total) {
                more->hide();
                more->deleteLater();
            } else {
                more->setText(QString("显示更多（还有 %1 个）").arg(total - end));
            }
        };
        connect(more, &QPushButton::clicked, this, [addPage]() { (*addPage)(); });
        (*addPage)();

        appendLog(QString("找到 %1 个结果（双击查看详情，渲染 %2 ms）")
                      .arg(m_hits.size()).arg(rt.elapsed()));
        std::fprintf(stderr, "[BENCH] results=%d render=%lldms\n",
                     int(m_hits.size()), (long long)rt.elapsed());
    });
    const QString sort = m_cmbSort ? m_cmbSort->currentData().toString() : QString();
    const QString tag = m_cmbTag ? m_cmbTag->currentText() : QString();
    watcher->setFuture(QtConcurrent::run([q, kind, mcVer, loader, sort, tag]() {
        QString err;
        const auto hits = sp::mrSearch(q, kind, mcVer, loader, &err, 100, sort, tag);
        return qMakePair(hits, err);
    }));
}

void MainWindow::onResultsActivated()
{
    if (m_kind == "mcver")
        return;                            // MC 页每行自带点击事件
    if (m_pickIdx >= 0 && m_pickIdx < m_hits.size())
        openDetail(m_pickIdx);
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
    while (m_detLayout && m_detLayout->count() > 1) {
        QLayoutItem *it = m_detLayout->takeAt(0);
        if (it->widget())
            it->widget()->deleteLater();
        delete it;
    }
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

        // 按「加载器 + 游戏版本」折叠分组，组内是具体文件行
        QHash<QString, QList<sp::MrVersionRow>> groups;
        QStringList order;
        for (const auto &v : res.second) {
            const QString ld = v.loaders.isEmpty() ? QString("any") : v.loaders.value(0);
            const QString gv = v.gameVersions.isEmpty() ? QString("-") : v.gameVersions.value(0);
            const QString key = QString("%1 %2").arg(ld, gv);
            if (!groups.contains(key))
                order << key;
            groups[key] << v;
        }
        for (const QString &key : order) {
            auto *sec = new ui::Section(key, m_detHost);
            sec->setCount(groups.value(key).size());
            sec->setExpanded(order.first() == key);
            for (const auto &v : groups.value(key)) {
                const QString sub = QString("%1 | %2 | %3 次下载")
                                        .arg(v.fileName, v.date, v.versionNumber);
                auto *row = new ui::ItemRow(v.name.left(1).toUpper(), v.name, sub, v.date);
                row->setClickable(true);
                connect(row, &ui::ItemRow::clicked, this, [this, v] {
                    appendLog("下载文件：" + v.fileName);
                });
                sec->content()->addWidget(row);
            }
            m_detLayout->insertWidget(m_detLayout->count() - 1, sec);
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
        QMessageBox::information(this, "提示", "请直接点击版本行进入详情页。");
        return;
    }

    const int row = m_pickIdx;
    if (row < 0 || row >= m_hits.size()) {
        QMessageBox::information(this, "提示", "请先点选一张资源卡片。");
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
    payload["dest"] = (m_kind == "modpack") ? QString() : m_editDlDir->text().trimmed();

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

