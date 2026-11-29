#pragma once

#include "BrowserTab.h"
#include "FileOps.h"
#include "Settings.h"

#include <QMainWindow>
#include <QPointer>
#include <QUrl>
#include <QVariantMap>

class QAction;
class QActionGroup;
class QLabel;
class QLineEdit;
class QSlider;
class QSplitter;
class QStackedWidget;
class QTabBar;
class QTabWidget;
class QMenu;
class QTimer;
class QToolButton;
class TaskTerminal;
class PathBar;
class PreviewWidget;
class QuickLookWindow;
class Sidebar;
class FolderTreePanel;
class TerminalWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const QStringList &tabPaths, QWidget *parent = nullptr);

    BrowserTab *tab() const;
    BrowserTab *addTab(const QString &path, bool activate = true, bool atEnd = false); // else after the current tab
    QVariantMap saveState() const;
    void restoreState(const QVariantMap &state);
    // A "선택한 항목들로…" command: asks for {prompt} if it has one, then runs it in the terminal.
    // Runs a "선택한 항목들로…" command (config.toml [selection_menu]) on these items: asks for
    // {prompt} first if it has one; in the terminal, or quietly when its terminal = false.
    void runSelectionCommand(const QVariantMap &command, const QStringList &paths);

    // Tabs between windows (Finder, Chrome): a tab dragged off the tab bar becomes a window of its own; dropped on
    // another window's tab area (toolbar + tab bar) it joins that window. A window dragged by its toolbar onto
    // another window's tab area joins it with all its tabs. The tab keeps its history, selection and view.
    void moveTabTo(int index, MainWindow *target); // after the target's current tab; the last tab closes this window
    MainWindow *detachTab(int index, const QPoint &globalPos); // into a new window under that point
    void mergeAllWindows(); // 윈도우 → 모든 윈도우 합치기
    QRect tabDropZone() const; // global
    MainWindow *tabDropTarget(const QPoint &globalPos) const; // another window whose tab area has the point

protected:
    void closeEvent(QCloseEvent *e) override;
    bool eventFilter(QObject *obj, QEvent *ev) override;
    void showEvent(QShowEvent *e) override;

private:
    void createActions();
    void createMenus();
    void createToolbar();
    void createStatusBar();
    QToolButton *flatButton(QAction *action, const QString &glyph, QWidget *parent);
    void refreshIcons();
    void updateToolbarInset();
    void showMessage(const QString &text, int ms);
    void showFileJobError(const QString &title, const QString &summary, const QStringList &details = {});
    TaskTerminal *addTask(const QString &title, const QStringList &details, std::function<void()> cancel);
    void showTask(QWidget *task);
    static bool stopTask(QWidget *task);
    void closeTask(QWidget *task);
    QAction *act(const QString &text, void (MainWindow::*slot)());
    QAction *act(const QString &text, std::function<void()> fn);

    void connectTab(BrowserTab *t);
    BrowserTab *takeTab(int index);
    void adoptTab(BrowserTab *t);
    bool tabBarEvent(QEvent *ev);
    void finishTabDrag(const QPoint &globalPos);
    void setDropHighlight(MainWindow *target); // outlines the tab area a drop would go to (nullptr: none)
    void watchWindowMove(); // while the system moves this window: a drop on another window's tab area merges
    void onTabChanged();
    void forgetPlaybackOutside(const QString &folder);
    void updateNav();
    void updateStatus();
    void updateTabTitle(BrowserTab *t);
    void updateUndoActions();
    void closeTab(int index, bool confirmed = false); // a program running in its terminals asks first
    void go(const QString &path);
    void setMode(BrowserTab::Mode m);
    void focusSidebar();

    // File operations
    void newFolder();
    void newFolderWithSelection();
    void duplicate();
    void moveToTrash();
    void copyToClipboard(bool cut);
    void paste(bool forceMove);
    void copyPath();
    void undo();
    void redo();
    void rename(const QString &path, const QString &newName);
    void handleDrop(const QList<QUrl> &urls, const QString &targetDir, Qt::DropAction proposed, Qt::KeyboardModifiers mods);
    void runTransfer(const QStringList &sources, const QString &destDir, bool move);
    void runJob(const Job &job, const QString &selectAfter = {});
    bool resolveConflicts(const QStringList &sources, const QString &destDir, QHash<QString, Conflict> *out);

    void toggleQuickLook();
    void toggleFolderTree(); // ` : the NCD-style tree of every folder
    void placeFolderTree();
    // keepHeight: unfolding by dragging the edge, the panel keeps the dragged height.
    // takeFocus: unfolding gives the terminal the keyboard, folding gives it to the list.
    // runStartup: a first shell started here runs terminal.startup_command (not for restored or explicit runs).
    void setTerminalVisible(bool visible, bool keepHeight = false, bool takeFocus = true, bool runStartup = true, bool remember = true);
    bool openExternalTerminal(const QString &command = {});
    void setTerminalExpanded(bool expanded);
    QString debugState() const; // one line for the debug log: folder, view, selection, focus
    // Terminal tabs (Chrome-like, in the panel's bar) belong to a browser tab (BrowserTab::terminals());
    // the panel shows the current browser tab's. term() is its current one, or none yet.
    TerminalWidget *term() const;
    QWidget *terminalPage() const;
    QWidget *terminalTabPage(int index) const;
    void selectTerminalPage(QWidget *page);
    void rebuildTerminalTabs();
    TerminalWidget *addTerminal(BrowserTab *owner, const QString &cwd, bool runStartup = true);
    void connectTerminal(BrowserTab *owner, TerminalWidget *t);
    void closeTerminal(BrowserTab *owner, TerminalWidget *t);
    void showTerminalsOf(BrowserTab *t); // the panel's stack, bar and fold state become this tab's
    void updateTerminalTab(TerminalWidget *t);
    bool terminalHasFocus() const;
    // A browser tab moved: its current terminal cd's along when idle; when a program is running in
    // it, a new terminal tab of that browser tab opens at the folder instead.
    void terminalFollow(BrowserTab *owner, const QString &path);
    // AI button: asks for a one-line request and runs the configured CLI (claude -p, codex exec)
    // in the terminal panel with the request and the selected items' paths.
    void runCommandNow(const QVariantMap &command, const QStringList &paths, const QString &prompt);
    struct CommandOutputTarget {
        QPointer<BrowserTab> tab;
        QString path;
        bool renameFolder;
    };
    void runQuietly(const QString &label, const QString &command, const QString &dir, const CommandOutputTarget &target);
    void eject(const QString &root);
    bool closeFrontWindow();
    // One line of input in a small popup under `anchor`; `done` gets the text on Enter.
    void askLine(const QString &placeholder, const QString &note, std::function<void(const QString &)> done);
    void runInTerminal(const QString &label, const QString &command, const QString &dir, const CommandOutputTarget &target);
    void selectCommandOutput(const QString &dir, const QStringList &before, const CommandOutputTarget &target);
    void showInfo();
    void revealInFileManager(); // Finder / Explorer / the desktop's file manager
    void checkForUpdates();     // 업데이트 확인…: the result in a message box
    void restartToUpdate();     // install the downloaded version now (the app quits and comes back)
    void showContextMenu(const QPoint &globalPos, bool onItem);

    QTabWidget *m_tabs;
    QWidget *m_toolbar = nullptr;
    QWidget *m_toolbarInset = nullptr;
    QWidget *m_sidebarPanel = nullptr;
    QWidget *m_sidebarTop = nullptr;
    QWidget *m_statusStrip = nullptr;
    QAction *m_searchIcon = nullptr;
    QTimer *m_messageTimer = nullptr;
    QList<QPair<QPointer<QToolButton>, QString>> m_themed;
    QList<QMenu *> m_menus;
    QSplitter *m_vsplit = nullptr;       // file views above, terminal below
    QWidget *m_termPanel = nullptr;
    QStackedWidget *m_termStacks = nullptr; // each browser tab's terminals() stack; the current tab's is shown
    QTabBar *m_termTabs = nullptr;
    QList<QWidget *> m_tasks;        // tasks of this window, available across its browser tabs
    bool m_taskPanelOpened = false;        // the task opened a folded panel without changing the browser tab's preference
    QLabel *m_termTitle = nullptr; // "터미널" until the first shell starts
    QWidget *m_termHeader = nullptr;
    QToolButton *m_termToggle = nullptr;
    QToolButton *m_termExpand = nullptr;
    bool m_termExpanded = false;
    QToolButton *m_termAdd = nullptr; // "+": hidden while the terminal is folded
    QToolButton *m_updateButton = nullptr; // shown once a new version is downloaded and ready
    int m_termHeight = 0; // last unfolded height of the terminal panel
    bool m_termOpen = false; // the panel as shown; each browser tab remembers its own (terminalOpen())
    void setTerminalHeight(int h);
    static constexpr int kTermHeaderHeight = 28;
    QAction *m_terminalAct = nullptr;
    QAction *m_terminalExpandAct = nullptr;
    Sidebar *m_sidebar;
    PreviewWidget *m_previewPane;
    QSplitter *m_splitter;
    PathBar *m_pathBar;
    QLineEdit *m_search;
    QLabel *m_statusLabel;
    QString m_statusMessage;
    QSlider *m_iconSlider;
    QuickLookWindow *m_quickLook = nullptr;
    QPointer<QWidget> m_quickLookTarget;
    QPointer<BrowserTab> m_connectedTab;
    int m_runningJobs = 0;
    // ⌘Z / ⇧⌘Z pressed while a job runs (true = undo): they wait for its undo record, or they
    // would undo the operation before it.
    QList<bool> m_deferredUndo;

    QAction *m_back, *m_forward, *m_up;
    QAction *m_modeList, *m_modeGallery, *m_modeColumns;
    QActionGroup *m_modeGroup;
    QAction *m_undo, *m_redo;
    QAction *m_showHidden, *m_showSidebar, *m_showPreview;
    QAction *m_quickLookAct, *m_revealAct, *m_openAct, *m_openTabAct, *m_renameAct, *m_duplicateAct, *m_trashAct, *m_infoAct;
    QAction *m_cutAct, *m_copyAct, *m_pasteAct, *m_moveHereAct, *m_copyPathAct, *m_selectAllAct;
    QAction *m_permissionsAct, *m_newFolderWithAct, *m_settingsAct, *m_openWithAct, *m_updateAct;
    QAction *m_newWindowAct, *m_newTabAct, *m_newFolderAct, *m_closeTabAct, *m_closeWindowAct, *m_quitAct;
    QAction *m_findAct, *m_gotoAct, *m_biggerAct, *m_smallerAct, *m_nextTabAct, *m_prevTabAct;
    QAction *m_fontBiggerAct, *m_fontSmallerAct, *m_fontResetAct;
    QAction *m_focusSidebarAct, *m_focusFilesAct, *m_focusTerminalAct;
    QList<QAction *> m_goPlaces;
    QAction *m_folderTreeAct = nullptr;
    FolderTreePanel *m_folderTree = nullptr;

    // Dragging a tab off the bar (tabBarEvent)
    QPointer<BrowserTab> m_tabDragTab;
    QPoint m_tabDragStart;
    bool m_tabDragging = false, m_tabSyntheticRelease = false;
    QLabel *m_tabDragGhost = nullptr;
    QPointer<MainWindow> m_dropHighlightOn;
    QWidget *m_dropOutline = nullptr; // shown on this window while a drop would land here
    QTimer *m_moveWatch = nullptr;
    QPoint m_moveStartPos;
};
