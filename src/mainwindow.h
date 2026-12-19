#pragma once
#include <QMainWindow>
#include <QStringList>
#include <QList>
#include <QVector>
#include <QVariantMap>
#include <QHash>
#include <atomic>
#include <functional>

#include "modrinth.h"
#include "theme.h"
#include "updater.h"
#include "widgets.h"

class QLineEdit;
class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;
class QTreeWidget;
class QScrollArea;
class QVBoxLayout;
class QPlainTextEdit;
class QProgressBar;
class QListWidget;
class QStackedWidget;
class QWidget;
class QFrame;

namespace sp { class Downloader; }

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;
    void demoOpenDetail(const QString &vid);
    void demoSearch(const QString &kind, const QString &query);

signals:
    void logLine(const QString &line);
    void progress(int value);

private slots:
    void onNavChanged(int row);
    void onSearch();
    void onBrowse();
    void onRefreshVersions();
    void onDownloadSelected();
    void onResultsActivated();
    void onShowTasks();
    void onShowComplete();
    void onCategoryChip();
    void onOpenSettings();
    void appendLog(const QString &line);
    void setProgress(int v);
    void onTaskCancel();
    void onTaskResume();
    void onTaskDelete();
    void onTaskClear();
    void onDetailBack();
    void onDetailDownload();
    void onMcInstall();
    void onOpenDetailButton();
    void onCheckUpdate();

private:
    QWidget *buildHeader();
    QWidget *buildSidebar();
    QWidget *buildListPage();
    QWidget *buildTasksPage();
    QWidget *buildDetailPage();
    QWidget *buildMcDetailPage();
    void     applyTheme();
    void     setKind(const QString &kind);
    void     reloadInstalledVersions();
    QString  mcRoot() const;
    bool     debugOn() const;
    void     showSpinner(bool on, const QString &text = QString());

    struct Task {
        int     id = 0;
        QString title;
        QString status;
        QString kind;
        QVariantMap payload;
        QString time;
    };
    void enqueue(const QString &title, const QString &kind,
                 const QVariantMap &payload, std::function<QString()> fn);
    void pumpTasks();
    void refreshTaskTable();
    int  selectedTaskId() const;

    void openDetail(int hitIndex);
    void openMcDetail(const QString &verId);
    void fillDetail(const QString &projectId, const QString &title);
    void startUpdateCheck(bool silent);
    void showUpdateDialog(const QList<sp::ReleaseInfo> &rels, bool autoTriggered);

    QFrame         *m_header = nullptr;
    QLineEdit      *m_editDir = nullptr;
    QLineEdit      *m_editQuery = nullptr;
    QLineEdit      *m_editMcVer = nullptr;
    QComboBox      *m_cmbLoader = nullptr;
    QComboBox      *m_cmbTarget = nullptr;
    QLabel         *m_lblHint = nullptr;
    QPushButton    *m_btnSettings = nullptr;
    QPushButton    *m_btnComplete = nullptr;
    QPushButton    *m_btnTasks = nullptr;
    QPushButton    *m_btnUpdate = nullptr;
    QPushButton    *m_btnDownload = nullptr;
    QScrollArea    *m_resScroll = nullptr;
    QWidget        *m_resHost = nullptr;
    QVBoxLayout    *m_resLayout = nullptr;
    QComboBox      *m_cmbTag = nullptr;
    QComboBox      *m_cmbSort = nullptr;
    QLineEdit      *m_editDlDir = nullptr;
    QPushButton    *m_btnDlDir = nullptr;
    QScrollArea    *m_mcScroll = nullptr;
    QWidget        *m_mcHost = nullptr;
    QVBoxLayout    *m_mcLayout = nullptr;
    QStackedWidget *m_results = nullptr;
    QTableWidget   *m_taskTable = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QProgressBar   *m_progress = nullptr;
    QListWidget    *m_nav = nullptr;
    QStackedWidget *m_pages = nullptr;
    QWidget        *m_chips = nullptr;
    QWidget        *m_filterBox = nullptr;
    QList<QPushButton *> m_chipButtons;

    // MC 版本详情页
    QLabel         *m_mcTitle = nullptr;
    QLabel         *m_mcMeta = nullptr;
    QComboBox      *m_mcLoader = nullptr;
    QLineEdit      *m_mcLoaderVer = nullptr;
    QList<ui::ItemRow *> m_mcRows;
    QString         m_mcLoaderName;
    QString         m_mcVer;
    int             m_pickIdx = -1;
    QString         m_dlDirOverride;

    QLabel         *m_detTitle = nullptr;
    QLabel         *m_detMeta = nullptr;
    QPlainTextEdit *m_detBody = nullptr;
    QScrollArea    *m_detScroll = nullptr;
    QWidget        *m_detHost = nullptr;
    QVBoxLayout    *m_detLayout = nullptr;
    QString         m_detId;
    QString         m_detType;

    theme::Mode m_themeMode = theme::Mode::Light;
    bool        m_dark = false;
    bool        m_debug = false;
    int         m_threads = 64;
    QString     m_kind = "mcver";
    QString     m_category = "全部";
    QList<sp::MrHit> m_hits;
    QStringList m_mcList;
    sp::Downloader *m_dl = nullptr;
    QVector<Task> m_tasks;
    QHash<int, std::function<QString()>> m_taskRunners;
    int         m_nextTaskId = 1;
    int         m_runningTask = -1;
    std::atomic_bool m_cancelFlag{false};
    bool        m_updateChecking = false;
};
