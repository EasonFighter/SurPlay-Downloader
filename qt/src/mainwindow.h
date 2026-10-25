#pragma once
#include <QMainWindow>
#include <QStringList>
#include <QList>
#include <QAtomicInt>

#include "modrinth.h"

class QLineEdit;
class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;
class QPlainTextEdit;
class QProgressBar;
class QListWidget;
class QStackedWidget;
class QWidget;
class QFrame;

namespace sp {
class Downloader;
}

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

signals:
    void logLine(const QString &line);
    void progress(int value);
    void taskRow(int row, const QString &status);
    void workDone(const QString &title, const QString &message, bool isError);

private slots:
    void onNavChanged(int row);
    void onSearch();
    void onBrowse();
    void onRefreshVersions();
    void onDownloadSelected();
    void onOpenDetail(int row, int col);
    void onShowTasks();
    void onShowComplete();
    void onCategoryChip();
    void onToggleTheme();
    void appendLog(const QString &line);
    void setProgress(int v);

private:
    QWidget *buildHeader();
    QWidget *buildSidebar();
    QWidget *buildListPage();
    QWidget *buildTasksPage();
    void    setKind(const QString &kind);
    void    applyTheme();
    void    reloadInstalledVersions();
    QString mcRoot() const;
    void    startWork(const QString &title, std::function<QString()> fn);

    QLineEdit      *m_editDir = nullptr;
    QLineEdit      *m_editQuery = nullptr;
    QLineEdit      *m_editMcVer = nullptr;
    QComboBox      *m_cmbLoader = nullptr;
    QComboBox      *m_cmbTarget = nullptr;
    QLabel         *m_lblHint = nullptr;
    QPushButton    *m_btnComplete = nullptr;
    QPushButton    *m_btnTasks = nullptr;
    QPushButton    *m_btnDownload = nullptr;
    QPushButton    *m_btnTheme = nullptr;
    QFrame         *m_header = nullptr;
    QTableWidget   *m_table = nullptr;
    QTableWidget   *m_taskTable = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QProgressBar   *m_progress = nullptr;
    QListWidget    *m_nav = nullptr;
    QStackedWidget *m_pages = nullptr;
    QWidget        *m_chips = nullptr;
    QList<QPushButton *> m_chipButtons;

    bool    m_dark = false;
    QString m_kind = "mcver";
    QString m_category = "全部";
    QList<sp::MrHit> m_hits;
    QStringList  m_mcList;
    sp::Downloader *m_dl = nullptr;
};
