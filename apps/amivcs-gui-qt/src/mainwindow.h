/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Ronny Krueger
 */
#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>

extern "C" {
#include "session.h"
}

#include "remotejob.h"

class QListWidget;
class QPlainTextEdit;
class QCheckBox;
class QPushButton;
class QTableView;
class QLabel;
class QListWidgetItem;
class QFrame;
class LogTableModel;
class GraphDelegate;

/* Single-window git-gui-style AMIVCS frontend -- staged/unstaged split,
 * commit box, full multi-branch history with a drawn commit graph, and
 * clone/push/pull with a cancellable progress dialog. Opens the current
 * working directory as the repository (no picker), matching the CLI's
 * "must be run from the repository root" rule (repo.h). All VCS/staging
 * logic goes through VcsGuiSession (libcloudvcsgui) -- this class only
 * owns widgets and wires them to it. */
class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(const QString &cwd, const AcConfig &cfg, QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void onStageSelected();
    void onUnstageSelected();
    void onStageAll();
    void onCommit();
    void onRefresh();
    void onNewBranch();
    void onSwitchBranch();
    void onMerge();
    void onInitRepoHere();
    void onClone();
    void onPush();
    void onPull();
    void onAbout();
    void onSettings();
    void onAbortMerge();
    void onTakeOurs();
    void onTakeTheirs();
    void onMarkResolved();
    void onHistorySelected();
    void onNewTag();
    void onDeleteTag();
    void onBlame();
    void onPushTags();

private:
    void openOrOfferInit(const QString &dir);
    void refreshUI();
    void updateActionsEnabled();
    void showPreview(QListWidgetItem *item);
    void showConflictPreview(QListWidgetItem *item);
    void resolveSelected(int how);   // 0 ours, 1 theirs, 2 marked by hand
    bool selectedOrHeadCommit(VcsOid *out, QString *label);
    QString pickBranch(const QString &title, const QString &label);
    void startRemoteJob(RemoteJob::Kind kind, const QString &url, const QString &extra, int attempt);

    VcsGuiSession m_session;
    AcConfig m_cfg;
    QString m_cwd;

    QListWidget *m_unstagedList;
    QListWidget *m_stagedList;
    QPushButton *m_stageBtn;
    QPushButton *m_unstageBtn;
    QPushButton *m_stageAllBtn;
    QPlainTextEdit *m_commitMsg;
    QCheckBox *m_stageAllCheck;
    QPushButton *m_commitBtn;
    QTableView *m_historyView;
    LogTableModel *m_logModel;
    GraphDelegate *m_graphDelegate;
    QLabel *m_branchLabel;
    QLabel *m_previewTitle;
    QPlainTextEdit *m_preview;
    QFrame *m_mergeBanner;
    QLabel *m_mergeLabel;
    QWidget *m_conflictBox;
    QListWidget *m_conflictList;
    QPlainTextEdit *m_commitDiff;
    QString m_mergeMsgShown;   // the "Merge branch ..." text put into the message box
    QPushButton *m_rescanBtn;
    QPushButton *m_pushBtn;
    QPushButton *m_pullBtn;
    QPushButton *m_mergeBtn;

    QAction *m_actInit;
    QAction *m_actClone;
    QAction *m_actPush;
    QAction *m_actPull;
    QAction *m_actNewBranch;
    QAction *m_actSwitch;
    QAction *m_actMerge;
    QAction *m_actAbortMerge;
    QAction *m_actRefresh;
    QAction *m_actSettings;
    QAction *m_actNewTag;
    QAction *m_actDeleteTag;
    QAction *m_actBlame;
    QAction *m_actPushTags;
    QString m_lastUser;   // the user typed in last, offered again

    RemoteJob *m_job;
};

#endif // MAINWINDOW_H
