// mainwindow_update.cpp — 检查更新 / GitHub 版本列表对话框 / 自动更新安装
#include "mainwindow.h"

#include "theme.h"
#include "updater.h"
#include "util.h"

#include <QApplication>
#include <QDateTime>
#include <QDialog>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QFutureWatcher>
#include <QtConcurrent>

// ---------------------------------------------------------------- 入口
void MainWindow::onCheckUpdate()
{
    startUpdateCheck(false);
}

void MainWindow::startUpdateCheck(bool silent)
{
    if (m_updateChecking)
        return;
    m_updateChecking = true;
    if (!silent) {
        showSpinner(true, "检查更新…");
        appendLog("正在获取 GitHub 版本列表…");
    }

    auto *watcher = new QFutureWatcher<QList<sp::ReleaseInfo>>(this);
    connect(watcher, &QFutureWatcher<QList<sp::ReleaseInfo>>::finished, this,
            [this, watcher, silent]() {
        const QList<sp::ReleaseInfo> rels = watcher->result();
        watcher->deleteLater();
        m_updateChecking = false;
        if (!silent) {
            showSpinner(false);
            setProgress(0);
        }

        if (rels.isEmpty()) {
            appendLog("检查更新失败：无法获取 GitHub 版本列表（请检查网络）。");
            if (!silent)
                QMessageBox::warning(this, "检查更新", "无法获取 GitHub 版本列表，请检查网络后重试。");
            return;
        }

        QString bestTag = rels.first().tag;
        for (const auto &r : rels)
            if (sp::isNewerVersion(r.tag, bestTag))
                bestTag = r.tag;
        bool bestUsable = false;
        for (const auto &r : rels)
            if (r.tag == bestTag && r.usable())
                bestUsable = true;

        const bool newer = sp::isNewerVersion(bestTag, APP_VERSION_STR);
        appendLog(QString("版本检查：当前 %1，GitHub 最新 %2%3")
                      .arg(sp::cleanVersion(APP_VERSION_STR),
                           sp::cleanVersion(bestTag),
                           newer ? "（有更新）" : "（已是最新）"));

        if (silent) {
            if (!newer || !bestUsable)
                return;
            QSettings st;
            if (st.value("update/skip", "").toString() == bestTag)
                return;
            QTimer::singleShot(0, this, [this, rels]() { showUpdateDialog(rels, true); });
        } else {
            showUpdateDialog(rels, false);
        }
    });
    watcher->setFuture(QtConcurrent::run([]() { return sp::fetchReleases(); }));
}

// ---------------------------------------------------------------- 版本列表对话框
void MainWindow::showUpdateDialog(const QList<sp::ReleaseInfo> &rels, bool autoTriggered)
{
    if (rels.isEmpty())
        return;

    QDialog dlg(this);
    dlg.setWindowTitle("检查更新");
    dlg.resize(660, 500);

    auto *v = new QVBoxLayout(&dlg);
    v->setContentsMargins(16, 14, 16, 12);
    v->setSpacing(9);

    const QString cur = sp::cleanVersion(APP_VERSION_STR);
    QString bestTag = rels.first().tag;
    for (const auto &r : rels)
        if (sp::isNewerVersion(r.tag, bestTag))
            bestTag = r.tag;
    const bool hasNewer = sp::isNewerVersion(bestTag, APP_VERSION_STR);

    auto *lblHead = new QLabel(&dlg);
    lblHead->setText(QString("当前版本 <b>%1</b>　·　GitHub 最新 <b>%2</b>　·　%3")
                         .arg(cur.toHtmlEscaped(), sp::cleanVersion(bestTag).toHtmlEscaped(),
                              hasNewer ? QStringLiteral("<span style='color:#2EA043'>有可用更新</span>")
                                       : QStringLiteral("已是最新版本")));
    v->addWidget(lblHead);

    auto *list = new QListWidget(&dlg);
    list->setMinimumHeight(140);
    for (int i = 0; i < rels.size(); ++i) {
        const sp::ReleaseInfo &r = rels.at(i);
        const bool eqCur = !sp::isNewerVersion(r.tag, APP_VERSION_STR)
                           && !sp::isNewerVersion(APP_VERSION_STR, r.tag);
        QStringList marks;
        if (r.tag == bestTag) marks << "最新";
        if (eqCur) marks << "当前版本";
        if (sp::isNewerVersion(r.tag, APP_VERSION_STR)) marks << "可更新";
        if (r.prerelease) marks << "预发布";

        QString date = r.publishedAt;
        const QDateTime dt = QDateTime::fromString(r.publishedAt, Qt::ISODate);
        if (dt.isValid())
            date = dt.toLocalTime().toString("yyyy-MM-dd");

        auto *it = new QListWidgetItem(
            QString("%1  ·  %2  ·  %3").arg(sp::cleanVersion(r.tag), date, marks.join(" / ")), list);
        it->setData(Qt::UserRole, i);
        if (!r.usable())
            it->setForeground(QColor(150, 150, 150));
    }
    v->addWidget(list);

    auto *notes = new QPlainTextEdit(&dlg);
    notes->setReadOnly(true);
    notes->setMinimumHeight(150);
    notes->setPlaceholderText("选择上面的版本查看更新说明");
    v->addWidget(notes, 1);

    auto *progress = new QProgressBar(&dlg);
    progress->setRange(0, 100);
    progress->setValue(0);
    progress->setVisible(false);
    v->addWidget(progress);

    auto *status = new QLabel(&dlg);
    status->setObjectName("hint");
    status->setWordWrap(true);
    v->addWidget(status);

    auto *row = new QHBoxLayout;
    auto *btnSkip = new QPushButton("跳过此版本", &dlg);
    auto *btnUpdate = new QPushButton("立即更新", &dlg);
    btnUpdate->setObjectName("accent");
    auto *btnClose = new QPushButton("关闭", &dlg);
    for (auto *b : {btnSkip, btnUpdate, btnClose})
        b->setMinimumSize(90, 30);
    btnSkip->setVisible(autoTriggered && hasNewer);
    row->addWidget(btnSkip);
    row->addStretch(1);
    row->addWidget(btnClose);
    row->addWidget(btnUpdate);
    v->addLayout(row);

    auto selectedRelease = [&]() -> const sp::ReleaseInfo * {
        auto *it = list->currentItem();
        if (!it)
            return nullptr;
        const int idx = it->data(Qt::UserRole).toInt();
        if (idx < 0 || idx >= rels.size())
            return nullptr;
        return &rels.at(idx);
    };

    auto refreshNotes = [&]() {
        const sp::ReleaseInfo *r = selectedRelease();
        if (!r) {
            notes->clear();
            btnUpdate->setEnabled(false);
            return;
        }
        QString txt;
        txt += r->name + "\n";
        txt += QString("标签：%1    发布时间：%2    %3\n")
                   .arg(r->tag,
                        QDateTime::fromString(r->publishedAt, Qt::ISODate)
                            .toLocalTime().toString("yyyy-MM-dd HH:mm"),
                        r->prerelease ? "预发布版本" : "正式版本");
        if (r->usable())
            txt += QString("安装包：%1（%2）\n").arg(r->assetName, sp::formatSize(r->assetSize));
        else
            txt += "安装包：该版本没有可用的 .exe 安装包\n";
        txt += "----------------------------------------\n";
        txt += r->body.trimmed().isEmpty() ? QString("（无更新说明）") : r->body.trimmed();
        notes->setPlainText(txt);
        btnUpdate->setEnabled(r->usable() && sp::isNewerVersion(r->tag, APP_VERSION_STR));
    };

    connect(list, &QListWidget::currentRowChanged, &dlg, [&](int) { refreshNotes(); });

    // 默认选中：有更新 → 最新版本；否则当前版本（若列表里没有则第一条）
    int pickRow = 0;
    for (int i = 0; i < list->count(); ++i) {
        const auto &r = rels.at(list->item(i)->data(Qt::UserRole).toInt());
        if (hasNewer && r.tag == bestTag) { pickRow = i; break; }
        if (!hasNewer && !sp::isNewerVersion(r.tag, APP_VERSION_STR)
            && !sp::isNewerVersion(APP_VERSION_STR, r.tag)) { pickRow = i; break; }
    }
    list->setCurrentRow(pickRow);
    refreshNotes();
    status->setText(hasNewer ? "选择要更新的版本后点击「立即更新」，下载完成后会自动替换并重启。"
                             : "当前已是最新版本。");

    connect(btnClose, &QPushButton::clicked, &dlg, &QDialog::reject);

    connect(btnSkip, &QPushButton::clicked, &dlg, [&]() {
        QSettings st;
        st.setValue("update/skip", bestTag);
        appendLog("已跳过版本：" + bestTag);
        dlg.reject();
    });

    connect(btnUpdate, &QPushButton::clicked, &dlg, [&]() {
        const sp::ReleaseInfo *rp = selectedRelease();
        if (!rp || !rp->usable())
            return;
        const sp::ReleaseInfo rel = *rp;        // 拷贝，避免列表变动失效
        if (!sp::isNewerVersion(rel.tag, APP_VERSION_STR)) {
            QMessageBox::information(&dlg, "检查更新", "所选版本不比当前版本新。");
            return;
        }

        btnUpdate->setEnabled(false);
        btnSkip->setEnabled(false);
        btnClose->setEnabled(false);
        list->setEnabled(false);
        progress->setVisible(true);
        progress->setValue(0);
        status->setText(QString("正在下载 %1 …").arg(rel.assetName));
        appendLog(QString("开始下载更新 %1：%2（%3）")
                      .arg(rel.tag, rel.assetName, sp::formatSize(rel.assetSize)));

        QPointer<QDialog> guard(&dlg);
        QPointer<QProgressBar> pbar(progress);
        QPointer<QLabel> plbl(status);

        auto *watcher = new QFutureWatcher<QString>(&dlg);
        connect(watcher, &QFutureWatcher<QString>::finished, &dlg, [=]() {
            const QString file = watcher->result();
            watcher->deleteLater();
            if (!guard)
                return;

            btnClose->setEnabled(true);
            if (file.isEmpty()) {
                btnUpdate->setEnabled(true);
                btnSkip->setEnabled(autoTriggered && hasNewer);
                list->setEnabled(true);
                if (plbl) plbl->setText("下载失败。");
                appendLog("更新包下载失败。");
                QMessageBox::warning(guard, "检查更新", "更新包下载失败，请检查网络后重试。");
                return;
            }

            const QString target = sp::updateTargetExe();
            QString err;
            if (!sp::scheduleApplyUpdate(file, target, &err)) {
                btnUpdate->setEnabled(true);
                btnSkip->setEnabled(autoTriggered && hasNewer);
                list->setEnabled(true);
                if (plbl) plbl->setText("启动更新失败：" + err);
                appendLog("启动更新失败：" + err);
                QMessageBox::warning(guard, "检查更新", "启动更新失败：" + err);
                return;
            }

            appendLog(QString("更新 %1 已就绪，程序即将退出并重启。目标：%2")
                          .arg(sp::cleanVersion(rel.tag), target));
            if (plbl) plbl->setText("更新已就绪，正在重启…");
            QMessageBox::information(guard, "自动更新",
                QString("新版本 %1 已下载完成。\n\n点击「确定」后程序退出，自动替换并重新启动。")
                    .arg(sp::cleanVersion(rel.tag)));
            guard->accept();
            QTimer::singleShot(300, qApp, &QCoreApplication::quit);
        });

        watcher->setFuture(QtConcurrent::run([rel, pbar, plbl]() {
            return sp::downloadReleaseAsset(rel, [pbar, plbl](int pct) {
                QMetaObject::invokeMethod(qApp, [pbar, plbl, pct]() {
                    if (pbar) pbar->setValue(pct);
                    if (plbl) plbl->setText(QString("正在下载更新包… %1%").arg(pct));
                }, Qt::QueuedConnection);
            });
        }));
    });

    dlg.exec();
}
