// Component tests: one widget at a time (the preview, the terminal, the sidebar, the settings
// window, the "다음으로 열기" dialog), without a MainWindow. Like every suite they run on Qt's
// offscreen platform (tests/Headless.h): no window reaches the screen or takes the keyboard.
//
// Untranslated (Korean source text), with GIFILES_CONFIG_DIR in a temporary folder.

#include "Headless.h"
#include "TestShell.h"

#include "App.h"
#include "BrowserTab.h"
#include "AccessibleTabs.h"
#include "FileProxy.h"
#include "Log.h"
#include "OpenWith.h"
#include "Permissions.h"
#include "Preview.h"
#include "Pty.h"
#include "RecentFolders.h"
#include "Settings.h"
#include "Shortcuts.h"
#include "Sidebar.h"
#include "SystemPreview.h"
#include "TerminalWidget.h"
#include "TerminalLauncher.h"
#include "Theme.h"
#include "Thumbnails.h"
#include "Util.h"

#include <QApplication>
#include <QAccessible>
#include <QTabBar>
#include <QToolButton>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QClipboard>
#include <QColorDialog>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QDataStream>
#include <QImageWriter>
#include <QFontDatabase>
#include <QInputMethodEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMediaPlayer>
#include <QMenu>
#include <QMessageBox>
#include <QRegularExpression>
#include <QMimeData>
#include <QSignalSpy>
#include <QTimer>
#include <QFutureWatcher>
#include <QFileSystemModel>
#include <QSemaphore>
#include <QThreadPool>
#include <QtConcurrent>
#include <QPainter>
#include <QPdfWriter>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSettings>
#include <QScrollBar>
#include <QSlider>
#include <QStackedWidget>
#include <QStyleOptionMenuItem>
#include <QStyleOptionHeader>
#include <QTemporaryDir>
#include <QVideoFrame>
#include <QVideoSink>
#include <QVideoWidget>
#include <QWheelEvent>
#include <QtTest>

#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#endif

// Settings::save retries a busy config.toml for about 35 s (Windows CI's scanner holds it for seconds).
constexpr int kConfigWait = 40000;

#ifdef Q_OS_MACOS
constexpr Qt::KeyboardModifiers kTerminalMods = Qt::MetaModifier; // the Control key
#else
constexpr Qt::KeyboardModifiers kTerminalMods = Qt::ControlModifier;
#endif

class Widgets : public QObject {
    Q_OBJECT

    QTemporaryDir m_tmp;
    QTemporaryDir m_cfg;
    QWidget *m_win = nullptr; // parent of the dialogs, as the main window would be
    Sidebar *m_sidebar = nullptr;

    QString p(const QString &rel) const { return QDir(m_tmp.path()).filePath(rel); }
    QString np(const QString &rel) const { return QDir::toNativeSeparators(p(rel)); }
    void write(const QString &rel, const QByteArray &data)
    {
        QFile f(p(rel));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    void shot(const QString &name, QWidget *w)
    {
        if (const QString out = qEnvironmentVariable("OUT"); !out.isEmpty()) {
            QDir().mkpath(out);
            w->grab().save(QDir(out).filePath(name + QStringLiteral(".png")));
        }
    }
    static bool showsText(QWidget *w, const QString &text)
    {
        for (QLabel *l : w->findChildren<QLabel *>())
            if (l->isVisibleTo(w) && l->text().contains(text))
                return true;
        return false;
    }
    static QPushButton *buttonNamed(QWidget *w, const QString &text)
    {
        for (QPushButton *b : w->findChildren<QPushButton *>())
            if (b->text().remove(QLatin1Char('&')) == text)
                return b;
        return nullptr;
    }
    // Replaces a file the way an editor does (Windows can hold it a moment after the app's own save).
    static bool replaceFile(const QString &path, const QByteArray &data)
    {
        for (int attempt = 0; attempt < 30; ++attempt) {
            QSaveFile out(path);
            if (out.open(QIODevice::WriteOnly) && out.write(data) == data.size() && out.commit())
                return true;
            QTest::qWait(100);
        }
        return false;
    }
    // Seconds of silence (8 kHz, 8-bit mono WAV).
    static QByteArray silentWav(int seconds)
    {
        const int rate = 8000, len = rate * seconds;
        QByteArray wav;
        QDataStream ds(&wav, QIODevice::WriteOnly);
        ds.setByteOrder(QDataStream::LittleEndian);
        ds.writeRawData("RIFF", 4);
        ds << quint32(36 + len);
        ds.writeRawData("WAVEfmt ", 8);
        ds << quint32(16) << quint16(1) << quint16(1) << quint32(rate) << quint32(rate) << quint16(1) << quint16(8);
        ds.writeRawData("data", 4);
        ds << quint32(len);
        wav.append(QByteArray(len, char(0x80)));
        return wav;
    }
    // Answers the next QMessageBox::question (a modal loop of its own) with the given button.
    void answerNextQuestion(QMessageBox::StandardButton answer)
    {
        auto *timer = new QTimer(this);
        auto tries = std::make_shared<int>(0);
        connect(timer, &QTimer::timeout, this, [timer, tries, answer] {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (box || ++*tries > 250) {
                timer->stop();
                timer->deleteLater();
                if (box)
                    box->button(answer)->click();
            }
        });
        timer->start(20);
    }
    QWidget *settingsAt(const QString &page)
    {
        SettingsDialog::showSingleton(m_win, page);
        for (QWidget *w : QApplication::topLevelWidgets())
            if (qobject_cast<SettingsDialog *>(w) && w->isVisible())
                return w;
        return nullptr;
    }
    static void useTestShell()
    {
#ifndef Q_OS_WIN
        const QString shell = gifiles_test::shell();
        QVERIFY2(!shell.isEmpty(), "could not create the isolated test shell");
        Settings::instance()->setValue(Settings::TermShell, shell);
#endif
    }

private slots:
    void confirmedRemoteTrashHidesCachedRow()
    {
#ifdef Q_OS_UNIX
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        const QString path = QDir(root).filePath(QStringLiteral("cached.txt"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        BrowserTab browser(root, BrowserTab::List, false);
        auto *proxy = browser.findChild<FileProxy *>();
        QVERIFY(proxy);
        const auto rowCount = [&] {
            const auto folder = proxy->indexForPath(root);
            return folder.isValid() ? proxy->rowCount(folder) : -1;
        };
        QTRY_COMPARE(rowCount(), 1);

        App *app = App::instance();
        emit app->remoteTrashChanged({path}, {});
        QCOMPARE(rowCount(), 0);
        QCOMPARE(proxy->fs()->rowCount(proxy->fs()->index(root)), 1);
        emit app->remoteTrashChanged({}, {path});
        QCOMPARE(rowCount(), 1);

        emit app->remoteTrashChanged({path}, {});
        QVERIFY(file.remove());
        QTRY_COMPARE(proxy->fs()->rowCount(proxy->fs()->index(root)), 0);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        QTRY_COMPARE(rowCount(), 1);
#endif
    }

    void mountedRemoteFoldersStayResponsive()
    {
        // Explicit opt-in only: CI and normal tests must never contact a user's server.
        const QStringList paths = qEnvironmentVariable("GIFILES_TEST_REMOTE_FOLDERS").split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        if (paths.isEmpty())
            QSKIP("Set GIFILES_TEST_REMOTE_FOLDERS to newline-separated mounted test folders");
        for (const QString &path : paths) {
            QVERIFY(util::usesGenericFileIcon(path));
            BrowserTab browser(path, BrowserTab::List, false);
            auto *fs = browser.findChild<QFileSystemModel *>();
            QVERIFY(fs);
            QSignalSpy loaded(fs, &QFileSystemModel::directoryLoaded);
            QTRY_VERIFY_WITH_TIMEOUT(!loaded.isEmpty(), 30000);
            const QModelIndex root = fs->index(path);
            QVERIFY(root.isValid());
            for (int row = 0; row < fs->rowCount(root); ++row) {
                const auto index = fs->index(row, 0, root);
                QVERIFY(!fs->fileIcon(index).isNull());
                fs->type(index); // both native icons and type lookup used to sniff remote contents
            }
            QCOMPARE(util::availableBytes(path), qint64(-1));
            bool ticked = false;
            QTimer::singleShot(0, &browser, [&] { ticked = true; });
            QTRY_VERIFY(ticked);
            QCOMPARE(browser.path(), path);
        }
    }

    void tabAccessibilityIncludesRealCloseButtons()
    {
        installAccessibleTabs();
        QTabBar bar;
        bar.setTabsClosable(true);
        bar.addTab(QStringLiteral("First"));
        bar.addTab(QStringLiteral("Second"));
        bar.resize(400, 40);
        bar.show();
        QApplication::processEvents();
        auto *ax = QAccessible::queryAccessibleInterface(&bar);
        QCOMPARE(ax->role(), QAccessible::PageTabList);
        QCOMPARE(ax->child(0)->role(), QAccessible::PageTab);
        QVERIFY(ax->selectionInterface());
        QVERIFY(ax->selectionInterface()->select(ax->child(1)));
        QCOMPARE(bar.currentIndex(), 1);
        bar.setFocusPolicy(Qt::NoFocus);
        QVERIFY(ax->child(1)->state().focused);
        QSignalSpy close(&bar, &QTabBar::tabCloseRequested);
        auto *button = bar.tabButton(0, QTabBar::RightSide);
        if (!button) button = bar.tabButton(0, QTabBar::LeftSide);
        QVERIFY(button);
        auto *closeAx = QAccessible::queryAccessibleInterface(button);
        QVERIFY(ax->indexOfChild(closeAx) >= 2);
        QCOMPARE(ax->child(ax->indexOfChild(closeAx)), closeAx);
        QCOMPARE(closeAx->parent(), ax);
        QCOMPARE(closeAx->rect(), QRect(button->mapToGlobal(QPoint()), button->size()));
        QCOMPARE(ax->childAt(closeAx->rect().center().x(), closeAx->rect().center().y()), closeAx);
        QVERIFY(closeAx->actionInterface());
        closeAx->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        QTRY_COMPARE(close.size(), 1);
        QCOMPARE(close.first().first().toInt(), 0);
        QCOMPARE(bar.currentIndex(), 1); // Close is independent from selecting its tab.
        bar.moveTab(0, 1);
        QCOMPARE(ax->child(0)->text(QAccessible::Name), QStringLiteral("Second"));
        QCOMPARE(ax->child(1)->text(QAccessible::Name), QStringLiteral("First"));
        bar.removeTab(1);
        QCOMPARE(ax->child(0)->text(QAccessible::Name), QStringLiteral("Second"));
        bar.setTabsClosable(false);
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        for (int i = bar.count(); i < ax->childCount(); ++i)
            QVERIFY(ax->child(i)->object() != button);
    }

    void headerSortArrowPointsInSortDirection()
    {
        // Qt's header passes SortDown for ascending and SortUp for descending.
        // Check the rendered triangle, rather than just the stored sort order.
        for (const auto indicator : {QStyleOptionHeader::SortDown, QStyleOptionHeader::SortUp}) {
            QImage image(24, 24, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QStyleOptionHeader option;
            option.rect = image.rect();
            option.state = QStyle::State_Enabled;
            option.palette = QApplication::palette();
            option.sortIndicator = indicator;
            QPainter painter(&image);
            QApplication::style()->drawPrimitive(QStyle::PE_IndicatorHeaderArrow, &option, &painter);
            painter.end();
            int top = -1, bottom = -1, topWidth = 0, bottomWidth = 0;
            for (int y = 0; y < image.height(); ++y) {
                int width = 0;
                for (int x = 0; x < image.width(); ++x)
                    width += qAlpha(image.pixel(x, y)) > 0;
                if (!width)
                    continue;
                if (top < 0) {
                    top = y;
                    topWidth = width;
                }
                bottom = y;
                bottomWidth = width;
            }
            QVERIFY(bottom > top);
            if (indicator == QStyleOptionHeader::SortDown)
                QVERIFY(topWidth < bottomWidth); // ascending: tip at the top
            else
                QVERIFY(topWidth > bottomWidth); // descending: tip at the bottom
        }
    }

    void initTestCase()
    {
        PreviewWidget::chooseMediaBackend(); // as main() does
        qputenv("GIFILES_CONFIG_DIR", m_cfg.path().toUtf8());
        QCoreApplication::setOrganizationName(QStringLiteral("gifiles-widgets"));
        QSettings().clear();
        Theme::instance()->install();
        QVERIFY(m_tmp.isValid());
        for (const char *d : {"Alpha", "Beta", "감마"})
            QVERIFY(QDir().mkpath(p(QString::fromUtf8(d))));
        write(QStringLiteral("README.md"), "# Title\n");
#ifdef Q_OS_MACOS
        // The offscreen platform runs Qt's own event loop, not Cocoa's: AVFoundation's callbacks
        // (on the main dispatch queue) would never arrive and the media tests could only skip. Run
        // the CoreFoundation run loop briefly from a timer, as the Cocoa platform's loop would.
        auto *cf = new QTimer(this);
        connect(cf, &QTimer::timeout, this, [] { CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, true); });
        cf->start(5);
#endif
        m_win = new QWidget;
        m_win->resize(900, 600);
        m_sidebar = new Sidebar(m_win);
        m_sidebar->setGeometry(0, 0, 260, 600);
        m_win->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_win));
    }

    void cleanupTestCase() { delete m_win; }

    void cleanup() { Settings::instance()->setValue(Settings::TermShell, QString()); }

    void terminalPreferencesAndExternalArguments()
    {
        const auto restore = qScopeGuard([] {
            Settings::instance()->remove(Settings::TermApp);
            Settings::instance()->remove(Settings::TermStartupCommand);
        });
        Settings::instance()->setValue(Settings::TermShell, QString());
        QWidget *dialog = settingsAt(QStringLiteral("터미널"));
        QVERIFY(dialog);
        auto *apps = dialog->findChild<QComboBox *>(QStringLiteral("terminalApp"));
        auto *startup = dialog->findChild<QLineEdit *>(QStringLiteral("terminalStartupCommand"));
        QVERIFY(apps && startup);
        QCOMPARE(apps->currentData().toString(), QStringLiteral("internal"));
        startup->setText(QStringLiteral("claude"));
        emit startup->editingFinished();
        QCOMPARE(Settings::instance()->value(Settings::TermStartupCommand).toString(), QStringLiteral("claude"));
        Settings::instance()->setValue(Settings::TermStartupCommand, QStringLiteral("codex"));
        QCOMPARE(startup->text(), QStringLiteral("codex"));
        for (const auto &app : TerminalLauncher::available()) {
            QVERIFY(apps->findData(app.id) >= 0);
            const QString directory = p(QStringLiteral("space ' 한글"));
            const QString line = QStringLiteral("echo 'a; $b'\nclaude");
            const auto cmd = TerminalLauncher::command(app, directory, line);
            QCOMPARE(cmd.directory, directory);
            QCOMPARE(cmd.program, app.program);
#ifdef Q_OS_WIN
            const int encoded = cmd.arguments.indexOf(QStringLiteral("-EncodedCommand"));
            QVERIFY(encoded >= 0);
            const QByteArray bytes = QByteArray::fromBase64(cmd.arguments.at(encoded + 1).toLatin1());
            QCOMPARE(bytes.size(), line.size() * 2);
            for (qsizetype i = 0; i < line.size(); ++i)
                QCOMPARE(quint16(quint8(bytes[2*i])) | (quint16(quint8(bytes[2*i+1])) << 8), int(line[i].unicode()));
#else
            QVERIFY(cmd.arguments.contains(QStringLiteral("-i")));
            QVERIFY(cmd.arguments.last().startsWith(line + QLatin1Char('\n')));
#endif
            // Nothing to run: the external terminal starts its own shell.
            if (app.id == QLatin1String("wt") || app.id == QLatin1String("wezterm"))
                QVERIFY(!TerminalLauncher::command(app, directory, QString()).arguments.contains(TerminalLauncher::defaultShell()));
        }

        // The shell is the built-in terminal's: shown only for it, newest PowerShell by default on Windows.
        auto *shell = dialog->findChild<QComboBox *>(QStringLiteral("terminalShell"));
        auto *shellPath = dialog->findChild<QLineEdit *>(QStringLiteral("terminalShellPath"));
        QVERIFY(shell && shellPath);
        QFormLayout *form = nullptr;
        for (auto *candidate : shell->parentWidget()->parentWidget()->findChildren<QFormLayout *>())
            if (candidate->indexOf(shell->parentWidget()) >= 0)
                form = candidate;
        QVERIFY(form);
        QVERIFY(form->isRowVisible(shell->parentWidget()));
        const int customIndex = shell->count() - 1;
        QCOMPARE(shell->currentIndex(), 0); // 자동
#ifdef Q_OS_WIN
        const auto installed = TerminalLauncher::shells();
        QVERIFY(!installed.isEmpty());
        QCOMPARE(TerminalLauncher::defaultShell(), installed.first().program);
        QVERIFY(installed.last().name == QLatin1String("Windows PowerShell"));
#endif
        if (shell->count() > 2) {
            shell->setCurrentIndex(1);
            QCOMPARE(Settings::instance()->value(Settings::TermShell).toString(), shell->itemData(1).toString());
            QCOMPARE(TerminalLauncher::defaultShell(), shell->itemData(1).toString());
        }
        Settings::instance()->setValue(Settings::TermShell, QStringLiteral("/opt/own/shell"));
        QCOMPARE(shell->currentIndex(), customIndex);
        QVERIFY(!shellPath->isHidden());
        QCOMPARE(shellPath->text(), QStringLiteral("/opt/own/shell"));
        shell->setCurrentIndex(0);
        QVERIFY(shellPath->isHidden());
        QVERIFY(Settings::instance()->value(Settings::TermShell).toString().isEmpty());
        if (apps->count() > 1) {
            apps->setCurrentIndex(1);
            QVERIFY(!form->isRowVisible(shell->parentWidget()));
            apps->setCurrentIndex(0);
            QVERIFY(form->isRowVisible(shell->parentWidget()));
        }
        shot(QStringLiteral("settings-terminal"), dialog);
        dialog->close();
    }

    void selectionHighlightUsesWindowsTone()
    {
#ifdef Q_OS_WIN
        QVERIFY(Theme::colors().selection.value() < Theme::colors().accent.value());
#elif defined(Q_OS_LINUX)
        if (Theme::colors().dark) {
            const QColor accent = Theme::colors().accent;
            QCOMPARE(Theme::colors().selection, QColor(qRound(accent.red() * 0.68), qRound(accent.green() * 0.68), qRound(accent.blue() * 0.68), accent.alpha()));
        } else {
            QCOMPARE(Theme::colors().selection, Theme::colors().accent);
        }
#else
        QCOMPARE(Theme::colors().selection, Theme::colors().accent);
#endif
    }

    void fileSelectionColorFollowsPlatformAndMode()
    {
        const QVariant original = Settings::instance()->value(Settings::ThemeMode);
        const auto restore = qScopeGuard([original] { Settings::instance()->setValue(Settings::ThemeMode, original); });
        Settings::instance()->setValue(Settings::ThemeMode, QStringLiteral("light"));
        QTRY_VERIFY(!Theme::colors().dark);
        const QColor accent = Theme::colors().accent;
#ifdef Q_OS_WIN
        QCOMPARE(Theme::colors().selection, accent.darker(135));
#else
        QCOMPARE(Theme::colors().selection, accent);
#endif
        Settings::instance()->setValue(Settings::ThemeMode, QStringLiteral("dark"));
        QTRY_VERIFY(Theme::colors().dark);
        QCOMPARE(Theme::colors().accent, accent);
        QCOMPARE(Theme::colors().selText, QColor(Qt::white));
#ifdef Q_OS_LINUX
        const QColor selected = Theme::colors().selection;
        QVERIFY(qAbs(selected.red() - accent.red() * 0.68) <= 0.5);
        QVERIFY(qAbs(selected.green() - accent.green() * 0.68) <= 0.5);
        QVERIFY(qAbs(selected.blue() - accent.blue() * 0.68) <= 0.5);
#elif defined(Q_OS_WIN)
        QCOMPARE(Theme::colors().selection, accent.darker(135));
#else
        QCOMPARE(Theme::colors().selection, accent);
#endif
    }

    void appIconResourceRenders()
    {
        const QIcon icon(QStringLiteral(":/gifiles.svg"));
        QVERIFY(!icon.isNull());
        for (int size : {16, 32, 64, 256})
            QVERIFY(!icon.pixmap(size, size).isNull());
    }

    void menuSelectionRendersWithReadableBackground()
    {
        const QVariant original = Settings::instance()->value(Settings::ThemeMode);
        const auto restore = qScopeGuard([original] { Settings::instance()->setValue(Settings::ThemeMode, original); });
        QMenu general;
        Theme::ShortcutMenu context;
        QMenu parent;
        QMenu *submenu = parent.addMenu(QStringLiteral("Submenu"));
        for (const QString &mode : {QStringLiteral("light"), QStringLiteral("dark")}) {
            Settings::instance()->setValue(Settings::ThemeMode, mode);
            QTRY_COMPARE(Theme::colors().dark, mode == QStringLiteral("dark"));
            const auto &colors = Theme::colors();
            QColor expected = colors.accent;
#ifdef Q_OS_WIN
            if (colors.dark)
                expected = colors.nameSelection;
#endif
            // QSS serializes colors to 8-bit channels; verify the painted row, not only the palette.
            expected = QColor(expected.name());
            for (QMenu *menu : {&general, static_cast<QMenu *>(&context), submenu}) {
                menu->clear();
                QAction *action = menu->addAction(QStringLiteral("Readable label"));
                action->setShortcut(QKeySequence(QStringLiteral("Ctrl+K")));
                menu->ensurePolished();
                menu->resize(menu->sizeHint());
                menu->setActiveAction(action);
                const QRect row = menu->actionGeometry(action);
                const QImage image = menu->grab().toImage();
                const qreal dpr = menu->devicePixelRatioF();
                QCOMPARE(image.pixelColor(qRound((row.left() + 7) * dpr), qRound(row.center().y() * dpr)), expected);
                shot(mode + (menu == &context ? QStringLiteral("-context-menu")
                             : menu == submenu ? QStringLiteral("-submenu") : QStringLiteral("-general-menu")), menu);
            }
        }
    }

    void menuShortcutTextHasHalfOpacity()
    {
        class Menu : public Theme::ShortcutMenu {
        public:
            using QMenu::initStyleOption;
        } menu;
        QAction *action = menu.addAction(QStringLiteral("Label"));
        action->setShortcut(QKeySequence(QStringLiteral("Ctrl+K")));
        menu.ensurePolished();
        menu.resize(menu.sizeHint());
        for (bool selected : {false, true}) {
            menu.setActiveAction(selected ? action : nullptr);
            QStyleOptionMenuItem item;
            menu.initStyleOption(&item, action);
            const QRect row = menu.actionGeometry(action);
            auto renderBare = [&] {
                QImage result(row.size(), QImage::Format_ARGB32_Premultiplied);
                result.fill(Theme::colors().menuBg);
                QPainter painter(&result);
                painter.setFont(menu.font());
                QStyleOptionMenuItem option(item);
                option.rect = QRect(QPoint(), row.size());
                option.text = option.text.left(option.text.indexOf(QLatin1Char('\t')) + 1);
                menu.style()->drawControl(QStyle::CE_MenuItem, &option, &painter, &menu);
                return result;
            };
            QImage expected = renderBare();
            {
                QPainter painter(&expected);
                painter.setFont(menu.font());
                QColor color = selected ? Theme::colors().selText : Theme::colors().text;
                color.setAlphaF(color.alphaF() * 0.5);
                painter.setPen(color);
                painter.drawText(QRect(QPoint(), row.size()).adjusted(0, 0, -Theme::scale(12), 0),
                                 Qt::AlignRight | Qt::AlignVCenter, item.text.mid(item.text.indexOf(QLatin1Char('\t')) + 1));
            }
            const QImage actual = menu.grab(row).toImage();
            int shortcutPixels = 0;
            const QImage bare = renderBare();
            for (int y = 0; y < expected.height(); ++y)
                for (int x = 0; x < expected.width(); ++x) {
                    QCOMPARE(actual.pixel(x, y), expected.pixel(x, y));
                    shortcutPixels += expected.pixel(x, y) != bare.pixel(x, y);
                }
            QVERIFY(shortcutPixels > 20);
        }
    }

    void shortcutMenuLeavesRoomBetweenLabelAndShortcut()
    {
        class Menu : public Theme::ShortcutMenu {
        public:
            using QMenu::initStyleOption;
        } menu;
        QAction *action = menu.addAction(QStringLiteral("새로운 윈도우에서 열기 (E)"));
        action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+O")));
        menu.ensurePolished();
        QStyleOptionMenuItem option;
        menu.initStyleOption(&option, action);
        const int tab = option.text.indexOf(QLatin1Char('\t'));
        QVERIFY(tab > 0);
        const int textWidth = option.fontMetrics.horizontalAdvance(option.text.left(tab));
        const int shortcutWidth = option.fontMetrics.horizontalAdvance(option.text.mid(tab + 1));
        QVERIFY(menu.sizeHint().width() >= textWidth + shortcutWidth + Theme::scale(138));
    }

    void previewFontSizesPerKind()
    {
        // Documents (txt, md) use the UI font at the document size, other text the fixed-width font.
        write(QStringLiteral("notes.md"), "# Notes\nsome prose\n");
        write(QStringLiteral("main.py"), "print('hi')\n");
        Settings::instance()->setValue(Settings::PreviewDocFontSize, 17);
        Settings::instance()->setValue(Settings::PreviewTextFontSize, 11);
        PreviewWidget pw(PreviewWidget::Pane);
        pw.resize(400, 300);
        auto *text = pw.findChild<QPlainTextEdit *>();
        QVERIFY(text);
        pw.setPath(p("notes.md"));
        QCOMPARE(text->font().pointSize(), 17);
        QCOMPARE(text->font().family(), QApplication::font().family());
        QCOMPARE(text->lineWrapMode(), QPlainTextEdit::WidgetWidth);
        Settings::instance()->setValue(Settings::PreviewDocFontSize, 19); // applies to what is shown
        QCOMPARE(text->font().pointSize(), 19);
        pw.setPath(p("main.py"));
        QCOMPARE(text->font().pointSize(), 11);
        QCOMPARE(text->font().family(), QFontDatabase::systemFont(QFontDatabase::FixedFont).family());
        QCOMPARE(text->lineWrapMode(), QPlainTextEdit::NoWrap);
        Settings::instance()->setValue(Settings::PreviewDocFontSize, 14);
        Settings::instance()->setValue(Settings::PreviewTextFontSize, 12);
        QFile::remove(p("notes.md"));
        QFile::remove(p("main.py"));
    }

    void officeDocumentsUseTheSystemPreview()
    {
        // Word/Excel/… go to the system's preview (Quick Look, a preview handler, LibreOffice on
        // Linux); without one (the offscreen platform) an info card, never the zip's bytes as text.
        QVERIFY(SystemPreview::isOfficeDocument(QStringLiteral("a/보고서.DOCX")));
        QVERIFY(SystemPreview::isOfficeDocument(QStringLiteral("b.xlsx")));
        QVERIFY(SystemPreview::isOfficeDocument(QStringLiteral("c.pages")));
        QVERIFY(!SystemPreview::isOfficeDocument(QStringLiteral("d.txt")));
        QVERIFY(!SystemPreview::available()); // tests run offscreen
        write(QStringLiteral("report.docx"), QByteArray("PK\x03\x04", 4) + QByteArray(64, '\0'));
        PreviewWidget pw(PreviewWidget::Pane);
        pw.setPath(p("report.docx"));
        auto *stack = pw.findChild<QStackedWidget *>();
        QVERIFY(stack && !qobject_cast<QPlainTextEdit *>(stack->currentWidget()));
        QFile::remove(p("report.docx"));
    }

    void previewShutdownStopsProcessCallbacks()
    {
        auto *pw = new PreviewWidget(PreviewWidget::Pane);
        auto *proc = new QProcess(pw);
        int callbacks = 0;
        connect(proc, &QProcess::finished, pw, [&callbacks] { ++callbacks; });
        proc->start(QCoreApplication::applicationFilePath(), {QStringLiteral("-help")});
        QVERIFY(proc->waitForStarted());
        delete pw; // conversion shutdown must not call into partially destroyed child widgets
        QCOMPARE(callbacks, 0);
    }

    void previewShowsEveryKindOrSaysWhy()
    {
        // Empty files, broken pictures and PDFs say so; a PDF, an animated GIF and a folder are shown;
        // a long text is cut with a note; a zoomed picture can be dragged around.
        QVERIFY(QDir().mkpath(p(QStringLiteral("kinds"))));
        const auto restore = qScopeGuard([this] { QDir(p("kinds")).removeRecursively(); });
        write(QStringLiteral("kinds/empty.txt"), QByteArray());
        write(QStringLiteral("kinds/broken.png"), QByteArray("\x89PNG\r\n\x1a\nnot really", 18));
        write(QStringLiteral("kinds/broken.pdf"), QByteArray("not a pdf at all"));
        write(QStringLiteral("kinds/long.txt"), QByteArray(600 * 1024, 'a'));
        {
            QPdfWriter pdf(p("kinds/doc.pdf"));
            QPainter painter(&pdf);
            painter.drawText(100, 100, QStringLiteral("hello pdf"));
        }
        // Two 1×1 frames.
        const QByteArray frame = QByteArray::fromHex("21f904000a0000002c0000000001000100000202440100");
        write(QStringLiteral("kinds/anim.gif"),
              QByteArray::fromHex("47494638396101000100800000000000ffffff") + frame + frame + QByteArray("\x3b", 1));
        QImage big(2400, 1800, QImage::Format_RGB32);
        big.fill(Qt::darkYellow);
        QVERIFY(big.save(p("kinds/big.png")));

        PreviewWidget pw(PreviewWidget::QuickLook);
        pw.resize(500, 400);
        pw.show();
        QVERIFY(QTest::qWaitForWindowExposed(&pw));
        auto *stack = pw.findChild<QStackedWidget *>();
        QVERIFY(stack);
        pw.setPath(p("kinds/empty.txt"));
        QTRY_VERIFY(showsText(&pw, Gifiles::tr("빈 파일")));
        pw.setPath(p("kinds/broken.png"));
        QTRY_VERIFY(showsText(&pw, Gifiles::tr("이미지를 열 수 없습니다")));
        pw.setPath(p("kinds/long.txt"));
        auto *text = pw.findChild<QPlainTextEdit *>();
        QTRY_VERIFY(text && text->isVisible());
        QVERIFY(text->toPlainText().endsWith(Gifiles::tr("\n\n— 처음 %1만 표시 —").arg(util::humanSize(512 * 1024))));
        pw.setPath(p("kinds"));
        QTRY_VERIFY(showsText(&pw, Gifiles::tr("%1개 항목").arg(QDir(p("kinds")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).size())));
#ifdef HAVE_QTPDF
        pw.setPath(p("kinds/broken.pdf"));
        QTRY_VERIFY(showsText(&pw, Gifiles::tr("PDF를 열 수 없습니다")));
        pw.setPath(p("kinds/doc.pdf"));
        QTRY_VERIFY(stack->currentWidget() && stack->currentWidget()->inherits("QPdfView"));
#endif
        pw.setPath(p("kinds/anim.gif"));
        ZoomArea *area = pw.findChild<ZoomArea *>();
        QVERIFY(area);
        QTRY_COMPARE(stack->currentWidget(), static_cast<QWidget *>(area));
        auto *image = qobject_cast<QLabel *>(area->widget());
        QVERIFY(image);
        QTRY_VERIFY(image->movie()); // played, not a still
        QCOMPARE(area->naturalSize(), QSize(1, 1));

        pw.setPath(p("kinds/big.png"));
        QTRY_COMPARE(area->naturalSize(), big.size());
        QTRY_VERIFY(!image->pixmap().isNull());
        QTest::mouseClick(area->widget(), Qt::LeftButton, {}, area->widget()->rect().center()); // 100%
        QTRY_VERIFY(area->isActualSize());
        const QPoint start = area->viewport()->rect().center();
        const int h0 = area->horizontalScrollBar()->value(), v0 = area->verticalScrollBar()->value();
        QTest::mousePress(area->viewport(), Qt::LeftButton, {}, start);
        QTest::mouseMove(area->viewport(), start - QPoint(30, 20));
        QTest::mouseMove(area->viewport(), start - QPoint(80, 60));
        QTest::mouseRelease(area->viewport(), Qt::LeftButton, {}, start - QPoint(80, 60));
        QTRY_COMPARE(area->horizontalScrollBar()->value(), h0 + 80); // the picture follows the hand
        QCOMPARE(area->verticalScrollBar()->value(), v0 + 60);
        QVERIFY(area->isActualSize()); // a drag is not a click: still 100%
        pw.setPath(QString());
    }

    // Quick Look on a sound: Return plays and pauses, ← / → go 5 s back and on (↑ / ↓ still move
    // the selection, forwarded to the list).
    void quickLookMediaKeys()
    {
        write(QStringLiteral("long.wav"), silentWav(20));
        const auto restore = qScopeGuard([this] { QFile::remove(p("long.wav")); });
        QuickLookWindow ql(m_win);
        QWidget list; // stands for the file list the arrows go to
        QStringList forwarded;
        struct Spy : QObject {
            QStringList *out;
            bool eventFilter(QObject *, QEvent *e) override
            {
                if (e->type() == QEvent::KeyPress) {
                    auto *key = static_cast<QKeyEvent *>(e);
                    *out << QKeySequence(QKeyCombination(key->modifiers(), Qt::Key(key->key()))).toString();
                }
                return false;
            }
        } spy;
        spy.out = &forwarded;
        list.installEventFilter(&spy);
        ql.setForwardTarget(&list);
        ql.showPath(p("long.wav"));
        ql.present();
        QTRY_VERIFY(ql.isVisible());
        auto *player = ql.findChild<QMediaPlayer *>();
        QVERIFY(player);
        QTRY_VERIFY_WITH_TIMEOUT(player->duration() > 15000, 10000);
        QTRY_COMPARE(player->playbackState(), QMediaPlayer::PlayingState); // Quick Look plays at once
        QTest::keyClick(&ql, Qt::Key_Return);
        QTRY_COMPARE(player->playbackState(), QMediaPlayer::PausedState);
        const qint64 at = player->position();
        QTest::keyClick(&ql, Qt::Key_Right);
        QTRY_VERIFY(qAbs(player->position() - (at + 5000)) < 300);
        QTest::keyClick(&ql, Qt::Key_Left);
        QTest::keyClick(&ql, Qt::Key_Left);
        QTRY_COMPARE(player->position(), qint64(0)); // not before the start
        QTest::keyClick(&ql, Qt::Key_Return);
        QTRY_COMPARE(player->playbackState(), QMediaPlayer::PlayingState);
        QTest::keyClick(&ql, Qt::Key_Down);
        QTest::keyClick(&ql, Qt::Key_Up, Qt::ShiftModifier);
        QCOMPARE(forwarded, QStringList({QStringLiteral("Down"), QStringLiteral("Shift+Up")}));
        QTest::keyClick(&ql, Qt::Key_Escape);
        QTRY_VERIFY(!ql.isVisible());
        QVERIFY(player->source().isEmpty()); // closing stops it
    }

    void quickLookPendingMediaAppearsImmediately()
    {
        // A video without a first frame yet must still show the Quick Look window at once.
        // It starts at the user's size and a later frame must fill, not resize, that window.
        write(QStringLiteral("pending.mp4"), QByteArray("not a decoded frame"));
        QSettings state;
        const QVariant oldSize = state.value(QStringLiteral("quickLook/size"));
        const QSize chosen(700, 500);
        state.setValue(QStringLiteral("quickLook/size"), chosen);
        const auto restore = qScopeGuard([this, &state, oldSize] {
            QFile::remove(p("pending.mp4"));
            if (oldSize.isValid())
                state.setValue(QStringLiteral("quickLook/size"), oldSize);
            else
                state.remove(QStringLiteral("quickLook/size"));
        });
        QuickLookWindow ql(m_win);
        ql.showPath(p("pending.mp4"));
        QVERIFY(ql.preview()->sizePending());
        QCOMPARE(ql.size(), chosen);
        ql.present();
        QVERIFY(ql.isVisible());
        QCOMPARE(ql.size(), chosen);
        ql.close();
    }

    void quickLookDefersGeometryRendering()
    {
        QSettings state;
        const QVariant old = state.value(QStringLiteral("quickLook/size"));
        const auto restore = qScopeGuard([&] {
            if (old.isValid()) state.setValue(QStringLiteral("quickLook/size"), old);
            else state.remove(QStringLiteral("quickLook/size"));
        });
        write(QStringLiteral("geometry.txt"), QByteArray("preview"));
        QuickLookWindow ql(m_win);
        ql.showPath(p("geometry.txt"));
        ql.show();
        QTest::qWait(250);
        const QSize before = ql.preview()->size();
        for (int i = 1; i <= 3; ++i) {
            ql.resize(ql.width() + 15, ql.height() + 10);
            QCoreApplication::processEvents();
            QVERIFY(!ql.preview()->updatesEnabled());
            QCOMPARE(ql.preview()->size(), before);
            QTest::qWait(50);
        }
        QTRY_VERIFY(ql.preview()->updatesEnabled());
        QVERIFY(ql.preview()->size() != before);
        ql.move(ql.pos() + QPoint(10, 10));
        QVERIFY(!ql.preview()->updatesEnabled());
        QTRY_VERIFY(ql.preview()->updatesEnabled());
        ql.resize(ql.size() + QSize(10, 10));
        ql.close();
        QVERIFY(ql.preview()->updatesEnabled());
    }

    void videoLoadingCoverWaitsForFrame()
    {
        QVERIFY(QFile::copy(QStringLiteral(GIFILES_SOURCE_DIR "/tests/data/resume.mp4"), p("loading.mp4")));
        write(QStringLiteral("loading-next.txt"), QByteArray("next"));
        const auto removeFiles = qScopeGuard([this] { QFile::remove(p("loading.mp4")); QFile::remove(p("loading-next.txt")); });
        PreviewWidget pw(PreviewWidget::Pane); // no autoplay needed for synthetic backend events
        pw.resize(600, 400);
        pw.setPath(p("loading.mp4"));
        pw.show();
        auto *video = pw.findChild<QVideoWidget *>();
        auto *cover = pw.findChild<QWidget *>(QStringLiteral("videoLoading"));
        auto *player = pw.findChild<QMediaPlayer *>();
        QVERIFY(video && cover && player);
        QVERIFY(cover->isVisible());
        QVERIFY(video->isVisible()); // keep AVFoundation decoding while the spinner is up
        const QImage loading = video->videoSink()->videoFrame().toImage();
        QCOMPARE(loading.pixelColor(0, 0), QColor(Qt::black));
        if (const QString shot = qEnvironmentVariable("GIFILES_TEST_PREVIEW_SNAPSHOT"); !shot.isEmpty())
            QVERIFY(loading.save(shot));
        for (int i = 0; i < 100 && player->mediaStatus() != QMediaPlayer::LoadedMedia; ++i)
            QTest::qWait(50);
        if (player->mediaStatus() != QMediaPlayer::LoadedMedia)
            QSKIP("media backend did not load offscreen");
        // A real decoded frame is required; metadata alone must not uncover the surface.
        QVideoFrame frame(QImage(320, 180, QImage::Format_RGB32));
        player->videoSink()->setVideoFrame(frame);
        QVERIFY(!cover->isVisible());
        QVERIFY(video->isVisible());
        pw.setPath(p("loading-next.txt"));
        QVERIFY(!cover->isVisible());
        pw.close();
    }

    // The size a picture is shown at comes from its header before it is decoded: a 144 dpi JPEG
    // (JFIF) at half its pixels, a camera picture turned by its EXIF orientation.
    void previewImageSizeFromHeader()
    {
        QImage img(400, 200, QImage::Format_RGB32);
        img.fill(Qt::darkGreen);
        img.setDotsPerMeterX(5669); // 144 dpi
        img.setDotsPerMeterY(5669);
        QVERIFY(img.save(p("retina.jpg")));
        QImage plain(400, 200, QImage::Format_RGB32);
        plain.fill(Qt::darkRed);
        plain.setDotsPerMeterX(2835); // 72 dpi: as is
        plain.setDotsPerMeterY(2835);
        QVERIFY(plain.save(p("plain.jpg")));
        QImageWriter turned(p("turned.jpg"));
        turned.setTransformation(QImageIOHandler::TransformationRotate90);
        QVERIFY(turned.write(plain));
        const auto restore = qScopeGuard([this] {
            for (const char *f : {"retina.jpg", "plain.jpg", "turned.jpg"})
                QFile::remove(p(QString::fromLatin1(f)));
        });
        PreviewWidget pw(PreviewWidget::QuickLook);
        pw.resize(600, 400);
        auto *area = pw.findChild<ZoomArea *>();
        QVERIFY(area);
        pw.setPath(p("retina.jpg"));
        QCOMPARE(area->naturalSize(), QSize(200, 100));
        pw.setPath(p("plain.jpg"));
        QCOMPARE(area->naturalSize(), QSize(400, 200));
        pw.setPath(p("turned.jpg"));
        QCOMPARE(area->naturalSize(), QSize(200, 400)); // standing, as the camera held it
        pw.setPath(QString());
    }

    // Quick Look shows a web page through the system's preview and ⌘U switches to its source; with
    // no system preview (Linux, the offscreen tests) the source is shown either way.
    void webPageSourceToggle()
    {
        write(QStringLiteral("page.html"), "<html><body><h1>Hello</h1></body></html>");
        const auto restore = qScopeGuard([this] { QFile::remove(p("page.html")); });
        PreviewWidget pw(PreviewWidget::QuickLook);
        pw.resize(600, 400);
        auto *text = pw.findChild<QPlainTextEdit *>();
        QVERIFY(text);
        pw.setPath(p("page.html"));
        QTRY_VERIFY(text->toPlainText().contains(QStringLiteral("<h1>Hello</h1>")));
        QVERIFY(!pw.showsWebSource());
        QVERIFY(pw.toggleWebSource());
        QVERIFY(pw.showsWebSource());
        QCOMPARE(pw.path(), p("page.html"));
        QVERIFY(text->toPlainText().contains(QStringLiteral("<h1>Hello</h1>")));
        pw.setPath(p("missing.txt")); // stays on source for the next page, does nothing for others
        QVERIFY(!pw.toggleWebSource());
        QVERIFY(pw.showsWebSource());
        pw.setPath(QString());
    }

    // The magnifier is on the picture only while it is shown: a cursor set on a hidden Quick Look
    // window still reaches the screen on macOS and stayed over the browser after closing.
    void zoomCursorOnlyWhileShown()
    {
        QImage big(2000, 1000, QImage::Format_RGB32);
        big.fill(Qt::darkGreen);
        QVERIFY(big.save(p("zoom.png")));
        const auto restore = qScopeGuard([this] { QFile::remove(p("zoom.png")); });
        PreviewWidget pw(PreviewWidget::QuickLook);
        pw.resize(300, 200);
        auto *area = pw.findChild<ZoomArea *>();
        QVERIFY(area);
        auto hasCursor = [area] { return area->viewport()->testAttribute(Qt::WA_SetCursor) || area->widget()->testAttribute(Qt::WA_SetCursor); };
        pw.setPath(p("zoom.png"));
        QTRY_VERIFY(!area->widget()->property("pixmap").value<QPixmap>().isNull());
        QVERIFY(area->isZoomable());
        QVERIFY(!hasCursor()); // loaded while hidden
        pw.show();
        QVERIFY(QTest::qWaitForWindowExposed(&pw));
        QVERIFY(hasCursor());
        pw.hide();
        QVERIFY(!hasCursor());
        pw.setPath(QString());
        pw.setPath(p("zoom.png")); // the next file, loaded before Quick Look appears again
        QTRY_VERIFY(!area->widget()->property("pixmap").value<QPixmap>().isNull());
        QVERIFY(!hasCursor());
        pw.setPath(QString());
    }

    // Gallery thumbnails: made in the background, at most 256 px a side, a PDF's first page on white;
    // a file that can't be read is tried once; a changed file (new mtime) gets a new one.
    void thumbnailsInTheBackground()
    {
        Thumbnails *t = Thumbnails::instance();
        QVERIFY(QDir().mkpath(p("thumbs")));
        const auto restore = qScopeGuard([this] { QDir(p("thumbs")).removeRecursively(); });
        QImage big(1200, 600, QImage::Format_RGB32);
        big.fill(Qt::darkBlue);
        QVERIFY(big.save(p("thumbs/big.png")));
        write(QStringLiteral("thumbs/broken.jpg"), "not an image");
        {
            QPdfWriter pdf(p("thumbs/doc.pdf"));
            QPainter painter(&pdf);
            painter.drawText(100, 100, QStringLiteral("page one"));
        }
        QVERIFY(Thumbnails::canThumbnail(p("thumbs/big.png")));
        QVERIFY(Thumbnails::canThumbnail(p("thumbs/X.JPG")));
        QVERIFY(!Thumbnails::canThumbnail(p("thumbs/notes.txt")));
        QSignalSpy ready(t, &Thumbnails::ready);
        auto mtime = [this](const char *rel) { return QFileInfo(p(QString::fromLatin1(rel))).lastModified(); };
        QVERIFY(t->get(p("thumbs/big.png"), mtime("thumbs/big.png")).isNull()); // not yet: on its way
        QTRY_VERIFY(ready.contains(QVariantList{p("thumbs/big.png")}));
        const QPixmap pm = t->get(p("thumbs/big.png"), mtime("thumbs/big.png"));
        QCOMPARE(pm.size(), QSize(256, 128));
        QVERIFY(t->get(p("thumbs/broken.jpg"), mtime("thumbs/broken.jpg")).isNull());
        QTest::qWait(300);
        QVERIFY(!ready.contains(QVariantList{p("thumbs/broken.jpg")}));
        ready.clear();
        QVERIFY(t->get(p("thumbs/broken.jpg"), mtime("thumbs/broken.jpg")).isNull()); // not tried again
        QTest::qWait(200);
        QVERIFY(ready.isEmpty());
        // A new mtime is a new picture.
        QVERIFY(t->get(p("thumbs/big.png"), mtime("thumbs/big.png").addSecs(5)).isNull());
        QTRY_VERIFY(ready.contains(QVariantList{p("thumbs/big.png")}));
#ifdef HAVE_QTPDF
        QVERIFY(Thumbnails::canThumbnail(p("thumbs/doc.pdf")));
        QVERIFY(t->get(p("thumbs/doc.pdf"), mtime("thumbs/doc.pdf")).isNull());
        QTRY_VERIFY(ready.contains(QVariantList{p("thumbs/doc.pdf")}));
        const QImage page = t->get(p("thumbs/doc.pdf"), mtime("thumbs/doc.pdf")).toImage();
        QVERIFY(page.height() == 256 || page.width() == 256);
        QCOMPARE(page.pixelColor(2, 2), QColor(Qt::white)); // paper, not transparent
#endif
    }

    void mediaBarsJumpWhereClicked()
    {
        // A click on a bar's groove moves it there at once (not a page step); the volume is kept.
        write(QStringLiteral("tone.mp3"), QByteArray(256, '\0'));
        PreviewWidget pw(PreviewWidget::QuickLook);
        pw.resize(600, 300);
        pw.setPath(p("tone.mp3"));
        pw.show();
        QVERIFY(QTest::qWaitForWindowExposed(&pw));
        auto *volume = pw.findChild<QSlider *>(QStringLiteral("volume"));
        QVERIFY(volume);
        volume->setValue(90);
        QTest::mouseClick(volume, Qt::LeftButton, {}, QPoint(volume->width() / 4, volume->height() / 2));
        QVERIFY2(volume->value() < 45, qPrintable(QString::number(volume->value())));
        QCOMPARE(Settings::instance()->value(Settings::MediaVolume).toInt(), volume->value());
        Settings::instance()->remove(Settings::MediaVolume);
        pw.close();
        QFile::remove(p("tone.mp3"));
    }

    void mediaResumesWhereItStopped()
    {
        // 10 s of silence (8 kHz, 8-bit mono WAV).
        const int rate = 8000, len = rate * 10;
        QByteArray wav;
        QDataStream ds(&wav, QIODevice::WriteOnly);
        ds.setByteOrder(QDataStream::LittleEndian);
        ds.writeRawData("RIFF", 4);
        ds << quint32(36 + len);
        ds.writeRawData("WAVEfmt ", 8);
        ds << quint32(16) << quint16(1) << quint16(1) << quint32(rate) << quint32(rate) << quint16(1) << quint16(8);
        ds.writeRawData("data", 4);
        ds << quint32(len);
        wav.append(QByteArray(len, char(0x80)));
        write(QStringLiteral("quiet.wav"), wav);
        write(QStringLiteral("other.txt"), "x");

        PreviewWidget pw(PreviewWidget::Pane); // no autoplay
        pw.resize(500, 300);
        pw.show();
        auto loaded = [&](QMediaPlayer *pl) {
            for (int i = 0; i < 100 && pl->mediaStatus() != QMediaPlayer::LoadedMedia && pl->mediaStatus() != QMediaPlayer::BufferedMedia; ++i)
                QTest::qWait(50);
            return pl->mediaStatus() == QMediaPlayer::LoadedMedia || pl->mediaStatus() == QMediaPlayer::BufferedMedia;
        };
        pw.setPath(p("quiet.wav"));
        auto *player = pw.findChild<QMediaPlayer *>();
        QVERIFY(player);
        if (!loaded(player))
            QSKIP("the media backend didn't load the file (macOS offscreen: AVFoundation needs the Cocoa run loop)");
        player->setPosition(4000);
        QTRY_VERIFY(player->position() >= 3500);
        pw.setPath(p("other.txt"));
        pw.setPath(p("quiet.wav")); // back: goes on from 4 s
        QVERIFY(loaded(player));
        QTRY_VERIFY2(player->position() >= 3500, qPrintable(QString::number(player->position())));
        pw.setPath(p("other.txt"));
        pw.forgetPlaybackOutside(p("감마")); // the browser went to another folder
        pw.setPath(p("quiet.wav"));
        QVERIFY(loaded(player));
        QTest::qWait(200);
        QCOMPARE(player->position(), 0);
        // Played to the end: next time from the start.
        player->setPosition(9600);
        player->play();
        QTRY_COMPARE_WITH_TIMEOUT(player->mediaStatus(), QMediaPlayer::EndOfMedia, 5000);
        pw.setPath(p("other.txt"));
        pw.setPath(p("quiet.wav"));
        QVERIFY(loaded(player));
        QTest::qWait(200);
        QCOMPARE(player->position(), 0);
        pw.setPath(QString());
        QFile::remove(p("quiet.wav"));
        QFile::remove(p("other.txt"));
    }

    void videoResumesAtTheExactSpot()
    {
        // A fresh file seeks in whole seconds on macOS; going on must still start where it stopped.
        QFile::copy(QStringLiteral(GIFILES_SOURCE_DIR "/tests/data/resume.mp4"), p("resume.mp4"));
        write(QStringLiteral("other.txt"), "x");
        PreviewWidget pw(PreviewWidget::QuickLook); // autoplay
        pw.resize(400, 300);
        pw.show();
        pw.setPath(p("resume.mp4"));
        auto *player = pw.findChild<QMediaPlayer *>();
        auto *video = pw.findChild<QVideoWidget *>();
        QVERIFY(player && video);
        for (int i = 0; i < 100 && player->position() < 1500; ++i)
            QTest::qWait(30);
        if (player->position() < 1500)
            QSKIP("the media backend didn't play the file (macOS offscreen: AVFoundation needs the Cocoa run loop)");
        player->pause();
        player->setPosition(2450);
        QTRY_VERIFY(qAbs(player->position() - 2450) < 40);
        pw.setPath(p("other.txt"));
        qint64 firstShown = -1;
        connect(video->videoSink(), &QVideoSink::videoFrameChanged, &pw, [&](const QVideoFrame &f) {
            const auto *loading = pw.findChild<QWidget *>(QStringLiteral("videoLoading"));
            if (firstShown < 0 && video->isVisible() && loading && !loading->isVisible() && player->mediaStatus() != QMediaPlayer::LoadingMedia)
                firstShown = f.startTime() >= 0 ? f.startTime() / 1000 : player->position(); // Qt 6.10 (macOS): frames carry no time
        });
        pw.setPath(p("resume.mp4"));
        QTRY_VERIFY(player->position() > 2600); // goes on playing from there
#ifdef Q_OS_MACOS
        QVERIFY2(firstShown >= 2400 && firstShown < 2600, qPrintable(QString::number(firstShown)));
#endif
        pw.setPath(QString());
        QFile::remove(p("resume.mp4"));
        QFile::remove(p("other.txt"));
    }

    void terminalShowsKoreanNames()
    {
        // Apps started from Finder/Dock have no locale variables; reproduce that.
        for (const char *v : {"LANG", "LC_ALL", "LC_CTYPE"})
            qunsetenv(v);
        write(QStringLiteral("한글파일.txt"), "x");
        TerminalWidget term;
        term.resize(900, 300);
        term.show();
        term.start(m_tmp.path()); // the user's real login shell
        QTRY_VERIFY2_WITH_TIMEOUT(term.isRunning(), qPrintable(term.screenText()), 5000);
        QTest::qWait(1500); // shell startup files
        term.setFocus();
#ifdef Q_OS_WIN
        QTest::keyClicks(&term, "Get-ChildItem -Name"); // one name per line; the default table wraps them
#else
        QTest::keyClicks(&term, "ls");
#endif
        QTest::keyClick(&term, Qt::Key_Return);
        QTest::qWait(1000);
        const QString screen = term.screenText().normalized(QString::NormalizationForm_C);
        QVERIFY2(screen.contains(QStringLiteral("한글파일.txt")), qPrintable(screen));
        QVERIFY(screen.contains(QStringLiteral("감마")));

        // Korean typed through an input method reaches the shell intact.
        QTest::keyClicks(&term, "echo ");
        QInputMethodEvent ime;
        ime.setCommitString(QStringLiteral("가나다"));
        QApplication::sendEvent(&term, &ime);
        QTest::keyClick(&term, Qt::Key_Return);
        QTRY_VERIFY(term.screenText().normalized(QString::NormalizationForm_C).count(QStringLiteral("가나다")) >= 2);
    }

    void terminalBoxGlyphsFillTheCell()
    {
        // Border lines reach the cell's edges whatever the line height, so a column of │ stays one line.
        auto draw = [](char32_t ch) {
            QImage img(8, 20, QImage::Format_ARGB32);
            img.fill(Qt::transparent);
            QPainter p(&img);
            const bool drawn = TerminalWidget::drawBoxGlyph(p, QRectF(0, 0, 8, 20), ch, Qt::black);
            return std::make_pair(drawn, img);
        };
        auto inked = [](const QImage &img, int x, int y) { return qAlpha(img.pixel(x, y)) > 0; };
        const auto [vDrawn, v] = draw(U'│');
        QVERIFY(vDrawn);
        QVERIFY(inked(v, 4, 0) && inked(v, 4, 19) && !inked(v, 0, 10));
        const auto [hDrawn, hz] = draw(U'─');
        QVERIFY(hDrawn && inked(hz, 0, 10) && inked(hz, 7, 10) && !inked(hz, 4, 0));
        const auto [cDrawn, corner] = draw(U'╭'); // rounded: down to the bottom, out to the right
        QVERIFY(cDrawn && inked(corner, 4, 19) && inked(corner, 7, 10) && !inked(corner, 4, 0) && !inked(corner, 0, 10));
        const auto [bDrawn, block] = draw(U'█');
        QVERIFY(bDrawn && inked(block, 0, 0) && inked(block, 7, 19));
        QVERIFY(!draw(U'┄').first); // dashed lines and text keep the font's glyph
        QVERIFY(!draw(U'a').first);
    }

    // 설정 → 터미널: 글꼴 (terminal.font_family, empty = the bundled D2Coding) and 줄간격 (terminal.line_height, %) apply at
    // once; the input method's cursor rectangle is one cell.
    void terminalFontAndLineHeightSettings()
    {
        auto *s = Settings::instance();
        const auto restore = qScopeGuard([s] {
            s->setValue(Settings::TermFontFamily, QString());
            s->setValue(Settings::TermLineHeight, 100);
        });
        TerminalWidget term;
        term.resize(600, 400);
        QWidget *w = &term;
        auto cellHeight = [w] { return w->inputMethodQuery(Qt::ImCursorRectangle).toRect().height(); };
        const int normal = cellHeight();
        s->setValue(Settings::TermLineHeight, 200);
        QVERIFY2(cellHeight() >= 2 * normal - 1, qPrintable(QStringLiteral("%1 → %2").arg(normal).arg(cellHeight())));
        s->setValue(Settings::TermLineHeight, 100);
        QCOMPARE(cellHeight(), normal);
        const QString family = QStringLiteral("Gifiles Test Mono"); // QFont keeps the asked name (no font list offscreen on Windows)
        s->setValue(Settings::TermFontFamily, family);
        QCOMPARE(w->inputMethodQuery(Qt::ImFont).value<QFont>().family(), family);
        s->setValue(Settings::TermFontFamily, QString());
        QCOMPARE(TerminalWidget::bundledFont(), QStringLiteral("D2Coding"));
        QCOMPARE(w->inputMethodQuery(Qt::ImFont).value<QFont>().family(), QStringLiteral("D2Coding"));
    }

    void terminalKeepsSplitCharactersWhole()
    {
        // The end of a pty read can stop inside a character; those bytes wait for the next read.
        const QByteArray s = QStringLiteral("이동 ←").toUtf8(); // 3 + 3 + 1 + 3 bytes
        QCOMPARE(TerminalWidget::incompleteUtf8Tail(s), 0);
        QCOMPARE(TerminalWidget::incompleteUtf8Tail(s.left(4)), 1);  // "이" + first byte of "동"
        QCOMPARE(TerminalWidget::incompleteUtf8Tail(s.left(5)), 2);
        QCOMPARE(TerminalWidget::incompleteUtf8Tail(s.left(9)), 2); // "←" missing its last byte
        QCOMPARE(TerminalWidget::incompleteUtf8Tail(QByteArray("abc")), 0);
        QCOMPARE(TerminalWidget::incompleteUtf8Tail(QByteArray()), 0);
    }

    void terminalDropsWhatAnAgentLeft()
    {
        // Gifiles relaunched by Codex or Claude Code after a build: their tool shell's NO_COLOR=1 had turned every
        // color off in the terminal. Without an agent the same variables are the user's own and stay.
        QProcessEnvironment env;
        env.insert(QStringLiteral("NO_COLOR"), QStringLiteral("1"));
        env.insert(QStringLiteral("PAGER"), QStringLiteral("cat"));
        env.insert(QStringLiteral("GIT_PAGER"), QStringLiteral("less"));
        env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C.UTF-8"));
        env.insert(QStringLiteral("LANG"), QStringLiteral("ko_KR.UTF-8"));
        env.insert(QStringLiteral("PATH"), QStringLiteral("/bin"));
        QCOMPARE(TerminalWidget::agentLeftovers(env), QStringList());
        for (const QString &marker : {QStringLiteral("CODEX_CI"), QStringLiteral("CLAUDECODE")}) {
            QProcessEnvironment agent = env;
            agent.insert(marker, QStringLiteral("1"));
            agent.insert(QStringLiteral("CLAUDE_CODE_ENTRYPOINT"), QStringLiteral("cli"));
            QStringList left = TerminalWidget::agentLeftovers(agent);
            left.sort();
            QStringList expected{QStringLiteral("CLAUDE_CODE_ENTRYPOINT"), QStringLiteral("LC_ALL"), QStringLiteral("NO_COLOR"),
                                 QStringLiteral("PAGER"), marker};
            expected.sort();
            QCOMPARE(left, expected);
        }
    }

    void terminalKeepsFaintText()
    {
#ifdef VTERM_HAS_DIM
        // The bundled libvterm is patched to keep SGR 2 (faint); upstream 0.3.3 drops it, so dimmed
        // text such as Claude Code's suggestions showed at full brightness.
        VTerm *vt = vterm_new(2, 20);
        vterm_set_utf8(vt, 1);
        VTermScreen *screen = vterm_obtain_screen(vt);
        vterm_screen_reset(screen, 1);
        const char s[] = "\x1b[2mab\x1b[22mc\x1b[1;2md\x1b[0me";
        vterm_input_write(vt, s, sizeof s - 1);
        VTermScreenCell cell;
        auto dim = [&](int col) { vterm_screen_get_cell(screen, VTermPos{0, col}, &cell); return bool(cell.attrs.dim); };
        QVERIFY(dim(0) && dim(1));
        QVERIFY(!dim(2)); // 22 ends faint
        QVERIFY(dim(3));
        QVERIFY(!dim(4)); // 0 resets
        vterm_free(vt);

#ifndef Q_OS_WIN
        // Drawn: a faint line has less contrast against the background than the same line without it.
        useTestShell();
        TerminalWidget term;
        term.resize(600, 200);
        term.show();
        QVERIFY(QTest::qWaitForWindowExposed(&term));
        term.start(m_tmp.path());
        QTRY_VERIFY2_WITH_TIMEOUT(term.isReady(), qPrintable(term.screenText()), 15000);
        term.setFocus();
        QTest::keyClicks(&term, "clear; printf '\\033[2mMMMMMMMM\\033[0m\\nMMMMMMMM\\n'; sleep 5");
        QTest::keyClick(&term, Qt::Key_Return);
        QTRY_VERIFY2(term.screenText().startsWith(QStringLiteral("MMMMMMMM\nMMMMMMMM")), qPrintable(term.screenText()));
        QTest::qWait(100);
        const QImage img = term.grab().toImage();
        const int bgL = img.pixelColor(1, 1).lightness();
        QList<int> bands; // strongest contrast of each run of rows holding ink
        bool inBand = false;
        for (int y = 0; y < img.height(); ++y) {
            int best = 0;
            for (int x = 0; x < img.width() / 2; ++x)
                best = qMax(best, qAbs(img.pixelColor(x, y).lightness() - bgL));
            if (best > 20) {
                if (!inBand)
                    bands << 0;
                bands.last() = qMax(bands.last(), best);
            }
            inBand = best > 20;
        }
        QVERIFY2(bands.size() >= 2, qPrintable(QString::number(bands.size())));
        QVERIFY2(bands[0] < bands[1] * 3 / 4, qPrintable(QStringLiteral("%1 vs %2").arg(bands[0]).arg(bands[1])));
#endif
#endif
    }

    void terminalDrawsColors()
    {
#ifndef Q_OS_WIN
        // Colored output (palette and direct RGB) is drawn in its colors, not in the default foreground.
        useTestShell();
        TerminalWidget term;
        term.resize(600, 200);
        term.show();
        QVERIFY(QTest::qWaitForWindowExposed(&term));
        term.start(m_tmp.path());
        QTRY_VERIFY2_WITH_TIMEOUT(term.isReady(), qPrintable(term.screenText()), 15000);
        term.setFocus();
        QTest::keyClicks(&term, "clear; printf '\\033[31m\\342\\226\\210\\342\\226\\210\\342\\226\\210\\033[0m\\033[38;2;0;0;255m\\342\\226\\210\\342\\226\\210\\342\\226\\210\\033[0m\\n'; sleep 5");
        QTest::keyClick(&term, Qt::Key_Return);
        QTRY_VERIFY2(term.screenText().startsWith(QStringLiteral("██████")), qPrintable(term.screenText()));
        QTest::qWait(100);
        const QImage img = term.grab().toImage();
        bool red = false, blue = false;
        for (int y = 0; y < img.height() / 2; ++y)
            for (int x = 0; x < img.width() / 2; ++x) {
                const QColor c = img.pixelColor(x, y);
                red = red || (c.red() > 150 && c.green() < 100 && c.blue() < 100);
                blue = blue || (c.blue() > 150 && c.red() < 100 && c.green() < 100);
            }
        QVERIFY2(red, "palette red not drawn");
        QVERIFY2(blue, "RGB blue not drawn");
#endif
    }

    void terminalBrightensFaintText()
    {
        // 256-color 235 (#262626) on the dark background is moved until readable; readable colors stay.
        const QColor bg(0x17, 0x17, 0x19), faint(0x26, 0x26, 0x26), fine(0xd4, 0xd4, 0xd8);
        const QColor out = TerminalWidget::readable(faint, bg, 3.0);
        QVERIFY2(out.lightness() > 90, qPrintable(out.name()));
        QCOMPARE(TerminalWidget::readable(fine, bg, 3.0), fine);
        // On a light background faint text gets darker.
        QVERIFY(TerminalWidget::readable(QColor(0xee, 0xee, 0xee), QColor(0xfb, 0xfb, 0xfc), 3.0).lightness() < 0xee);
    }

    void terminalKeysSelectionAndScrollback()
    {
        // The terminal's own keys: editing the line, ⌃C, exit and restart with Return, selecting and
        // copying with the mouse, ⌘V, ⌘K, scrolling back, and window titles / folders the shell reports.
        useTestShell();
        TerminalWidget term;
        term.resize(1200, 300); // wide: CI prompts carry long paths, and a wrapped line is two lines
        term.show();
        QVERIFY(QTest::qWaitForWindowExposed(&term));
        term.start(m_tmp.path());
        QTRY_VERIFY2_WITH_TIMEOUT(term.isReady(), qPrintable(term.screenText()), 15000);
        term.activateWindow();
        term.setFocus();
        QTRY_VERIFY(term.hasFocus());
        auto *pty = term.findChild<Pty *>();
        QVERIFY(pty);
        auto lines = [&] { return term.screenText().split(QLatin1Char('\n')); };
        auto hasLine = [&](const QString &l) { return lines().contains(l); };

        // Backspace edits the line; Return runs it.
        QTest::keyClicks(&term, "echo abcX");
        QTest::keyClick(&term, Qt::Key_Backspace);
        QTest::keyClick(&term, Qt::Key_Return);
        QTRY_VERIFY2(hasLine(QStringLiteral("abc")), qPrintable(term.screenText()));

#ifndef Q_OS_WIN
        // A half-typed line holds back the browser's cd; erased again, the cd goes through.
        QTest::keyClicks(&term, "ab");
        term.followFolder(p("Alpha"));
        QTest::qWait(900); // two polls
        QVERIFY(!term.isAt(p("Alpha")));
        QTest::keyClick(&term, Qt::Key_Backspace);
        QTest::keyClick(&term, Qt::Key_Backspace);
        QTRY_VERIFY2(term.isAt(p("Alpha")), qPrintable(term.screenText()));

        // A command taken back from the history is a line too: the cd must wait for it.
        QTRY_VERIFY(!term.isBusy());
        QTest::keyClick(&term, Qt::Key_Up);
        QTest::qWait(300); // the shell puts "echo abc" back on the line
        term.followFolder(p("Beta"));
        QTest::qWait(900);
        QVERIFY2(!term.isAt(p("Beta")), "a line recalled with ↑ must not be replaced by the browser's cd");
        QTest::keyClick(&term, Qt::Key_C, kTerminalMods); // ⌃C: drop the line, then the cd goes through
        QTRY_VERIFY(term.isAt(p("Beta")));

        // ⌃C interrupts a running program.
        QTest::keyClicks(&term, "sleep 30");
        QTest::keyClick(&term, Qt::Key_Return);
        QTRY_VERIFY(term.isBusy());
        QTest::keyClick(&term, Qt::Key_C, kTerminalMods);
        QTRY_VERIFY(!term.isBusy());
#endif

#ifndef Q_OS_WIN // ConPTY repaints the screen from its own buffer: text fed in below wouldn't stay
        // Titles and folders reported by programs (OSC 2 / OSC 7).
        QSignalSpy titled(&term, &TerminalWidget::titleChanged);
        pty->dataReceived(QByteArray("\x1b]2;My Title\x07"));
        QCOMPARE(term.tabTitle(), QStringLiteral("My Title"));
        QVERIFY(!titled.isEmpty());
        QSignalSpy moved(&term, &TerminalWidget::cwdChanged);
        pty->dataReceived("\x1b]7;" + QUrl::fromLocalFile(p("감마")).toEncoded() + "\x07");
        QCOMPARE(term.shellCwd(), p("감마"));
        QCOMPARE(moved.size(), 1);
        pty->dataReceived(QByteArray("\x1b]2;\x07"));
        QCOMPARE(term.tabTitle(), QStringLiteral("감마")); // no title: the folder's name

        // ⌘K clears the screen and the history.
        QTest::keyClick(&term, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY(!hasLine(QStringLiteral("abc")));
        QTest::qWait(300); // the shell redraws its prompt

        // Selecting with the mouse and ⌘C copy (Ctrl+C copies too, but only with a selection).
        pty->dataReceived(QByteArray("\x1b[2J\x1b[HCOPYME rest-of-line\r\n"));
        QTest::mouseDClick(&term, Qt::LeftButton, {}, QPoint(3, 3));
        QTest::keyClick(&term, Qt::Key_C, Qt::ControlModifier);
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("COPYME"));
        QTest::mousePress(&term, Qt::LeftButton, {}, QPoint(3, 3));
        QTest::mouseMove(&term, QPoint(term.width() - 4, 3));
        QTest::mouseRelease(&term, Qt::LeftButton, {}, QPoint(term.width() - 4, 3));
        QTest::keyClick(&term, Qt::Key_C, Qt::ControlModifier);
        QTRY_COMPARE(QGuiApplication::clipboard()->text().trimmed(), QStringLiteral("COPYME rest-of-line"));

        // Scrolling back: the wheel shows earlier lines (a double-click there selects from them).
        QByteArray many;
        for (int i = 1; i <= 120; ++i)
            many += QStringLiteral("L%1\r\n").arg(i, 3, 10, QLatin1Char('0')).toLatin1();
        pty->dataReceived(many);
        QWheelEvent up(QPointF(50, 50), term.mapToGlobal(QPointF(50, 50)), QPoint(), QPoint(0, 120 * 100), Qt::NoButton,
                       Qt::NoModifier, Qt::NoScrollPhase, false);
        auto wordAtTop = [&] {
            QGuiApplication::clipboard()->setText(QStringLiteral("-"));
            QTest::mouseDClick(&term, Qt::LeftButton, {}, QPoint(3, 3));
            QTest::keyClick(&term, Qt::Key_C, Qt::ControlModifier);
            return QGuiApplication::clipboard()->text();
        };
        QApplication::sendEvent(&term, &up);
        QCOMPARE(wordAtTop(), QStringLiteral("COPYME")); // the top of the history
        QTest::keyClick(&term, Qt::Key_PageDown, Qt::ShiftModifier); // a page further down
        const QString paged = wordAtTop();
        QVERIFY2(paged.startsWith(QLatin1Char('L')) && paged.mid(1).toInt() > 1, qPrintable(paged));
        QTest::keyClick(&term, Qt::Key_PageUp, Qt::ShiftModifier);
        QCOMPARE(wordAtTop(), QStringLiteral("COPYME"));
        QTest::keyClick(&term, Qt::Key_K, Qt::ControlModifier); // the history goes too
        QTest::qWait(300);
        QApplication::sendEvent(&term, &up);
        QVERIFY(!wordAtTop().startsWith(QLatin1Char('L')));
        QVERIFY(wordAtTop() != QStringLiteral("COPYME"));

        // ⌘V pastes; Ctrl+Backspace (⌘⌫) clears the half-typed line; dropped text is typed in.
        QGuiApplication::clipboard()->setText(QStringLiteral("echo pasted_ok"));
        QTest::keyClick(&term, Qt::Key_V, Qt::ControlModifier);
        QTRY_VERIFY(term.screenText().contains(QStringLiteral("echo pasted_ok")));
        QTest::keyClick(&term, Qt::Key_Backspace, Qt::ControlModifier);
        QTRY_VERIFY(!term.screenText().contains(QStringLiteral("echo pasted_ok")));
        QMimeData text;
        text.setText(QStringLiteral("echo dropped_ok"));
        QDragEnterEvent enter(QPoint(20, 20), Qt::CopyAction, &text, Qt::LeftButton, {});
        QApplication::sendEvent(&term, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(20, 20), Qt::CopyAction, &text, Qt::LeftButton, {});
        QApplication::sendEvent(&term, &drop);
        QVERIFY(drop.isAccepted());
        QTRY_VERIFY2(term.screenText().contains(QStringLiteral("echo dropped_ok")), qPrintable(term.screenText()));
        QTest::keyClick(&term, Qt::Key_Return);
        QTRY_VERIFY2(hasLine(QStringLiteral("dropped_ok")), qPrintable(term.screenText()));

        // The shell exits: a note, and Return starts a new one in the same folder.
        QTest::keyClicks(&term, "exit");
        QTest::keyClick(&term, Qt::Key_Return);
        QTRY_VERIFY(!term.isRunning());
        QTRY_VERIFY(term.screenText().contains(QStringLiteral("프로세스가 종료됨")));
        QTest::keyClicks(&term, "x"); // ignored while nothing runs
        QTest::keyClick(&term, Qt::Key_Return);
        QTRY_VERIFY(term.isRunning());
        QTRY_VERIFY_WITH_TIMEOUT(term.isReady(), 15000);
#endif
        Settings::instance()->setValue(Settings::TermShell, QString());
    }

#ifndef Q_OS_WIN // the shells' line editing and cat -v below are Unix's
    // Once the cursor moves inside the line (←, Home, ⌃A, …) what is typed or erased no longer adds
    // up: the browser's cd, which clears the line first, must wait — or it wiped a half-typed command.
    void terminalCursorKeysKeepTheLine()
    {
        useTestShell();
        TerminalWidget term;
        term.resize(1200, 300);
        term.show();
        QVERIFY(QTest::qWaitForWindowExposed(&term));
        term.start(m_tmp.path());
        QTRY_VERIFY2_WITH_TIMEOUT(term.isReady(), qPrintable(term.screenText()), 15000);
        term.setFocus();
        QTRY_VERIFY(term.hasFocus());
        QTest::keyClicks(&term, "echo ab");
        QTest::keyClick(&term, Qt::Key_Home);
        QTest::keyClick(&term, Qt::Key_Backspace); // at the line's start: erases nothing
        QTest::keyClick(&term, Qt::Key_Backspace);
        QTest::keyClick(&term, Qt::Key_Backspace);
        QTest::keyClick(&term, Qt::Key_Backspace);
        QTest::keyClick(&term, Qt::Key_Backspace);
        QTest::keyClick(&term, Qt::Key_Backspace);
        QTest::keyClick(&term, Qt::Key_Backspace); // seven: as many as were typed
        term.followFolder(p("Alpha"));
        QTest::qWait(900); // two polls
        QVERIFY2(!term.isAt(p("Alpha")), qPrintable(term.screenText()));
        QVERIFY(term.screenText().contains(QStringLiteral("echo ab")));
        QTest::keyClick(&term, Qt::Key_C, kTerminalMods); // ⌃C: the line is dropped, the cd goes through
        QTRY_VERIFY(term.isAt(p("Alpha")));
        // The same for ⌃A / ⌃E (line start / end, the shell's own keys).
        QTRY_VERIFY(!term.isBusy());
        QTest::keyClicks(&term, "x");
        QTest::keyClick(&term, Qt::Key_A, kTerminalMods);
        QTest::keyClick(&term, Qt::Key_Backspace);
        term.followFolder(p("Beta"));
        QTest::qWait(900);
        QVERIFY(!term.isAt(p("Beta")));
        QTest::keyClick(&term, Qt::Key_C, kTerminalMods);
        QTRY_VERIFY(term.isAt(p("Beta")));
    }

    // Full-screen programs (less, vim): the wheel becomes arrow keys, or wheel buttons once they track
    // the mouse; clicks and double-clicks go to them too. cat -v writes down what it receives.
    void terminalFullScreenProgramsGetWheelAndMouse()
    {
        useTestShell();
        TerminalWidget term;
        term.resize(1200, 300);
        term.show();
        QVERIFY(QTest::qWaitForWindowExposed(&term));
        term.start(m_tmp.path());
        QTRY_VERIFY2_WITH_TIMEOUT(term.isReady(), qPrintable(term.screenText()), 15000);
        term.setFocus();
        auto *pty = term.findChild<Pty *>();
        QVERIFY(pty);
        QFile::remove(p("keys.txt"));
        QTest::keyClicks(&term, "cat -v > keys.txt");
        QTest::keyClick(&term, Qt::Key_Return);
        QTRY_VERIFY(term.isBusy());
        pty->dataReceived(QByteArray("\x1b[?1049h")); // the program switches to the alternate screen
        QWheelEvent up(QPointF(50, 50), term.mapToGlobal(QPointF(50, 50)), QPoint(), QPoint(0, 120), Qt::NoButton,
                       Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&term, &up); // one notch: three lines
        pty->dataReceived(QByteArray("\x1b[?1000h")); // ... and asks for the mouse
        // A double click as the system delivers it: press, release, double-click (for the second press), release.
        QTest::mouseClick(&term, Qt::LeftButton, {}, QPoint(20, 20));
        QMouseEvent dbl(QEvent::MouseButtonDblClick, QPointF(20, 20), term.mapToGlobal(QPointF(20, 20)), Qt::LeftButton,
                        Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&term, &dbl);
        QTest::mouseRelease(&term, Qt::LeftButton, {}, QPoint(20, 20));
        QApplication::sendEvent(&term, &up);
        QTest::keyClick(&term, Qt::Key_Return);
        QTest::keyClick(&term, Qt::Key_D, kTerminalMods); // end of input: cat exits
        QTRY_VERIFY(!term.isBusy());
        QFile f(p("keys.txt"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray got = f.readAll();
        const int arrows = got.count("^[[A") + got.count("^[OA");
        QVERIFY2(arrows == 3, got.constData());
        QVERIFY2(got.count("^[[M ") == 2, got.constData()); // presses: the click's and the double-click's second
        QVERIFY2(got.count("^[[M#") == 2 + 3, got.constData()); // their releases, and the wheel's
        QVERIFY2(got.count("^[[M`") == 3, got.constData()); // wheel up, as buttons now (64 + 32)
        pty->dataReceived(QByteArray("\x1b[?1000l\x1b[?1049l"));
    }

    // A program that takes the mouse gets a click on release, with its modifiers: Shift-click (range selection)
    // and ⌘-click as Ctrl-click (the report has no ⌘; a toggle in Ginote's list). A drag selects text and sends nothing.
    void terminalMouseClicksCarryModifiers()
    {
        useTestShell();
        TerminalWidget term;
        term.resize(1200, 300);
        term.show();
        QVERIFY(QTest::qWaitForWindowExposed(&term));
        term.start(m_tmp.path());
        QTRY_VERIFY2_WITH_TIMEOUT(term.isReady(), qPrintable(term.screenText()), 15000);
        term.setFocus();
        auto *pty = term.findChild<Pty *>();
        QVERIFY(pty);
        QFile::remove(p("mouse.txt"));
        QTest::keyClicks(&term, "cat -v > mouse.txt");
        QTest::keyClick(&term, Qt::Key_Return);
        QTRY_VERIFY(term.isBusy());
        pty->dataReceived(QByteArray("\x1b[?1000h"));
        QTest::mouseClick(&term, Qt::LeftButton, Qt::ShiftModifier, QPoint(20, 20));
        QTest::mouseClick(&term, Qt::LeftButton, Qt::ControlModifier, QPoint(20, 20)); // ⌘ on macOS, Ctrl elsewhere
        QTest::mousePress(&term, Qt::LeftButton, {}, QPoint(20, 20));
        QTest::mouseMove(&term, QPoint(300, 20));
        QTest::mouseRelease(&term, Qt::LeftButton, {}, QPoint(300, 20));
        pty->dataReceived(QByteArray("\x1b[?1000l"));
        QTest::keyClick(&term, Qt::Key_Return);
        QTest::keyClick(&term, Qt::Key_D, kTerminalMods);
        QTRY_VERIFY(!term.isBusy());
        QFile f(p("mouse.txt"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray got = f.readAll();
        QVERIFY2(got.count("^[[M") == 4, got.constData()); // two clicks, nothing for the drag
        QVERIFY2(got.count("^[[M$") == 1 && got.count("^[[M'") == 1, got.constData()); // Shift: press 0|4, release 3|4
        QVERIFY2(got.count("^[[M0") == 1 && got.count("^[[M3") == 1, got.constData()); // Ctrl: press 0|16, release 3|16
    }

    // A full-screen program that follows drags (Claude Code: it selects and scrolls its own text) gets the whole
    // drag; Option-drag selects here instead.
    void terminalFullScreenProgramsGetDrags()
    {
        useTestShell();
        TerminalWidget term;
        term.resize(1200, 300);
        term.show();
        QVERIFY(QTest::qWaitForWindowExposed(&term));
        term.start(m_tmp.path());
        QTRY_VERIFY2_WITH_TIMEOUT(term.isReady(), qPrintable(term.screenText()), 15000);
        term.setFocus();
        auto *pty = term.findChild<Pty *>();
        QVERIFY(pty);
        QFile::remove(p("drag.txt"));
        QTest::keyClicks(&term, "cat -v > drag.txt");
        QTest::keyClick(&term, Qt::Key_Return);
        QTRY_VERIFY(term.isBusy());
        pty->dataReceived(QByteArray("\x1b[?1049h\x1b[?1002h\x1b[HHELLO WORLD"));
        QTest::mousePress(&term, Qt::LeftButton, {}, QPoint(20, 20));
        QTest::mouseMove(&term, QPoint(300, 20));
        QTest::mouseRelease(&term, Qt::LeftButton, {}, QPoint(300, 20));
        QGuiApplication::clipboard()->setText(QStringLiteral("-"));
        QTest::mousePress(&term, Qt::LeftButton, Qt::AltModifier, QPoint(3, 3));
        QTest::mouseMove(&term, QPoint(100, 3));
        QTest::mouseRelease(&term, Qt::LeftButton, Qt::AltModifier, QPoint(100, 3));
        QTest::keyClick(&term, Qt::Key_C, Qt::ControlModifier);
        QTRY_VERIFY2(QGuiApplication::clipboard()->text().startsWith(QStringLiteral("HELLO")),
                     qPrintable(QGuiApplication::clipboard()->text()));
        pty->dataReceived(QByteArray("\x1b[?1002l\x1b[?1049l"));
        QTest::keyClick(&term, Qt::Key_Return);
        QTest::keyClick(&term, Qt::Key_D, kTerminalMods);
        QTRY_VERIFY(!term.isBusy());
        QFile f(p("drag.txt"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray got = f.readAll();
        QVERIFY2(got.count("^[[M") == 3, got.constData()); // press, a move with the button held, release; nothing for Option
        QVERIFY2(got.count("^[[M ") == 1 && got.count("^[[M@") == 1 && got.count("^[[M#") == 1, got.constData());
    }

    // A program that announces drag zones (OSC 7790, Ginote's sidebar border) gets only the drags pressed inside
    // them; a drag elsewhere selects here. Leaving the alternate screen forgets the zones.
    void terminalDragZones()
    {
        useTestShell();
        TerminalWidget term;
        term.resize(1200, 300);
        term.show();
        QVERIFY(QTest::qWaitForWindowExposed(&term));
        term.start(m_tmp.path());
        QTRY_VERIFY2_WITH_TIMEOUT(term.isReady(), qPrintable(term.screenText()), 15000);
        term.setFocus();
        auto *pty = term.findChild<Pty *>();
        QVERIFY(pty);
        QFile::remove(p("zones.txt"));
        QTest::keyClicks(&term, "cat -v > zones.txt");
        QTest::keyClick(&term, Qt::Key_Return);
        QTRY_VERIFY(term.isBusy());
        pty->dataReceived(QByteArray("\x1b[?1049h\x1b[?1002h\x1b[HHELLO WORLD\x1b]7790;0,0,2,1\x07"));
        QTest::mousePress(&term, Qt::LeftButton, {}, QPoint(3, 3)); // in the zone: to the program
        QTest::mouseMove(&term, QPoint(300, 3));
        QTest::mouseRelease(&term, Qt::LeftButton, {}, QPoint(300, 3));
        QGuiApplication::clipboard()->setText(QStringLiteral("-"));
        QTest::mousePress(&term, Qt::LeftButton, {}, QPoint(40, 3)); // outside: a selection here
        QTest::mouseMove(&term, QPoint(300, 3));
        QTest::mouseRelease(&term, Qt::LeftButton, {}, QPoint(300, 3));
        QTest::keyClick(&term, Qt::Key_C, Qt::ControlModifier);
        QTRY_VERIFY2(QGuiApplication::clipboard()->text().contains(QStringLiteral("WORLD")),
                     qPrintable(QGuiApplication::clipboard()->text()));
        pty->dataReceived(QByteArray("\x1b[?1002l\x1b[?1049l"));
        QTest::keyClick(&term, Qt::Key_Return);
        QTest::keyClick(&term, Qt::Key_D, kTerminalMods);
        QTRY_VERIFY(!term.isBusy());
        QFile f(p("zones.txt"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray got = f.readAll();
        QVERIFY2(got.count("^[[M") == 3, got.constData()); // press, a move with the button held, release; nothing outside
    }

    // A selection dragged in the history goes on over the lines the wheel scrolls in, and past the top edge
    // the history scrolls by itself (faster the farther past it).
    void terminalSelectionFollowsScrolling()
    {
        useTestShell();
        TerminalWidget term;
        term.resize(1200, 300);
        term.show();
        QVERIFY(QTest::qWaitForWindowExposed(&term));
        term.start(m_tmp.path());
        QTRY_VERIFY(term.isRunning());
        auto *pty = term.findChild<Pty *>();
        QByteArray many;
        for (int i = 1; i <= 200; ++i)
            many += QStringLiteral("L%1\r\n").arg(i, 3, 10, QLatin1Char('0')).toLatin1();
        pty->dataReceived(many);
        const int rows = term.screenText().count(QLatin1Char('\n')) + 1;
        auto copied = [&] {
            QTest::keyClick(&term, Qt::Key_C, Qt::ControlModifier);
            return QGuiApplication::clipboard()->text().count(QLatin1Char('L'));
        };

        QTest::mousePress(&term, Qt::LeftButton, {}, QPoint(3, 3));
        QTest::mouseMove(&term, QPoint(40, 3));
        QWheelEvent up(QPointF(40, 3), term.mapToGlobal(QPointF(40, 3)), QPoint(), QPoint(0, 120 * 10), Qt::LeftButton,
                       Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&term, &up); // thirty lines further up
        QTest::mouseRelease(&term, Qt::LeftButton, {}, QPoint(40, 3));
        QVERIFY(copied() >= 30); // one line before the fix

        QTest::mousePress(&term, Qt::LeftButton, {}, QPoint(3, 3));
        QCursor::setPos(term.mapToGlobal(QPoint(40, -80)));
        QTest::mouseMove(&term, QPoint(40, -80));
        QTest::qWait(500);
        QTest::mouseRelease(&term, Qt::LeftButton, {}, QPoint(40, -80));
        const int scrolled = copied();
        QVERIFY2(scrolled > rows, qPrintable(QString::number(scrolled)));
    }

    // The composing text stays where the cursor was last shown while a program repaints with the cursor hidden
    // (Bubble Tea does, every frame). A click commits it once, even when the IME commits it again afterwards.
    void terminalComposingTextFollowsTheShownCursor()
    {
        useTestShell();
        TerminalWidget term;
        term.resize(1200, 300);
        term.show();
        QVERIFY(QTest::qWaitForWindowExposed(&term));
        term.start(m_tmp.path());
        QTRY_VERIFY2_WITH_TIMEOUT(term.isReady(), qPrintable(term.screenText()), 15000);
        term.setFocus();
        auto *pty = term.findChild<Pty *>();
        QVERIFY(pty);
        QFile::remove(p("ime.txt"));
        QTest::keyClicks(&term, "cat > ime.txt");
        QTest::keyClick(&term, Qt::Key_Return);
        QTRY_VERIFY(term.isBusy());
        QWidget *w = &term;
        pty->dataReceived(QByteArray("\x1b[5;10H"));
        const QRect at = w->inputMethodQuery(Qt::ImCursorRectangle).toRect();
        pty->dataReceived(QByteArray("\x1b[?25l\x1b[1;1Hxx\x1b[9;1H")); // a repaint elsewhere, cursor hidden
        QCOMPARE(w->inputMethodQuery(Qt::ImCursorRectangle).toRect(), at);
        pty->dataReceived(QByteArray("\x1b[5;12H\x1b[?25h")); // shown again at its new place
        QCOMPARE(w->inputMethodQuery(Qt::ImCursorRectangle).toRect().top(), at.top());
        QVERIFY(w->inputMethodQuery(Qt::ImCursorRectangle).toRect().left() > at.left());
        QInputMethodEvent composing(QStringLiteral("가"), {});
        QApplication::sendEvent(&term, &composing);
        QTest::mouseClick(&term, Qt::LeftButton, {}, QPoint(20, 20));
        QInputMethodEvent late;
        late.setCommitString(QStringLiteral("가"));
        QApplication::sendEvent(&term, &late);
        QTest::keyClick(&term, Qt::Key_Return);
        QTest::keyClick(&term, Qt::Key_D, kTerminalMods);
        QTRY_VERIFY(!term.isBusy());
        QFile f(p("ime.txt"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(f.readAll()), QStringLiteral("가\n"));
    }
#endif

    // Two terminals whose programs set their titles in pieces, interleaved: each keeps its own.
    void terminalTitlesStayPerTab()
    {
        useTestShell();
        TerminalWidget a, b;
        a.start(m_tmp.path());
        b.start(m_tmp.path());
        // Past the first prompt: the shells' own folder reports (OSC 7) are in by then.
        QTRY_VERIFY_WITH_TIMEOUT(a.isReady() && b.isReady(), 15000);
        auto *pa = a.findChild<Pty *>(), *pb = b.findChild<Pty *>();
        QVERIFY(pa && pb);
        pa->dataReceived(QByteArray("\x1b]2;Fir"));
        pb->dataReceived(QByteArray("\x1b]2;Sec"));
        pa->dataReceived(QByteArray("st\x07"));
        pb->dataReceived(QByteArray("ond\x07"));
        QCOMPARE(a.tabTitle(), QStringLiteral("First"));
        QCOMPARE(b.tabTitle(), QStringLiteral("Second"));
        pa->dataReceived("\x1b]7;" + QUrl::fromLocalFile(p("Al")).toEncoded());
        pb->dataReceived("\x1b]7;" + QUrl::fromLocalFile(p("Be")).toEncoded());
        pa->dataReceived(QByteArray("pha\x07"));
        pb->dataReceived(QByteArray("ta\x07"));
        QCOMPARE(a.shellCwd(), p("Alpha"));
        QCOMPARE(b.shellCwd(), p("Beta"));
    }

#ifndef Q_OS_WIN // ConPTY repaints the screen from its own buffer: text fed in below wouldn't stay
    // Scrolled back into a full history (5000 lines kept), new output doesn't move what is shown.
    void terminalFullHistoryStaysStill()
    {
        useTestShell();
        TerminalWidget term;
        term.resize(1200, 300);
        term.show();
        QVERIFY(QTest::qWaitForWindowExposed(&term));
        term.start(m_tmp.path());
        QTRY_VERIFY(term.isRunning());
        auto *pty = term.findChild<Pty *>();
        QByteArray many;
        for (int i = 0; i < 5200; ++i)
            many += QStringLiteral("L%1\r\n").arg(i, 5, 10, QLatin1Char('0')).toLatin1();
        pty->dataReceived(many);
        auto wordAtTop = [&] {
            QGuiApplication::clipboard()->setText(QStringLiteral("-"));
            QTest::mouseDClick(&term, Qt::LeftButton, {}, QPoint(3, 3));
            QTest::keyClick(&term, Qt::Key_C, Qt::ControlModifier);
            return QGuiApplication::clipboard()->text();
        };
        QWheelEvent up(QPointF(50, 50), term.mapToGlobal(QPointF(50, 50)), QPoint(), QPoint(0, 120 * 10), Qt::NoButton,
                       Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&term, &up);
        const QString shown = wordAtTop();
        QVERIFY2(shown.startsWith(QLatin1Char('L')), qPrintable(shown));
        pty->dataReceived(QByteArray("more\r\nand more\r\n"));
        QCOMPARE(wordAtTop(), shown);
    }

#endif

    // Right click without a program that takes the mouse: 복사 (only with a selection), 붙여넣기, 지우기.
    void terminalContextMenu()
    {
        useTestShell();
        TerminalWidget term;
        term.resize(1000, 300);
        term.show();
        QVERIFY(QTest::qWaitForWindowExposed(&term));
        term.start(m_tmp.path());
        QTRY_VERIFY2_WITH_TIMEOUT(term.isReady(), qPrintable(term.screenText()), 15000);
        auto menu = [&](const QString &item) {
            QStringList enabled;
            QTimer::singleShot(50, this, [&] {
                if (auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                    for (QAction *a : m->actions())
                        if (a->isEnabled() && !a->isSeparator())
                            enabled << a->text();
                    for (QAction *a : m->actions())
                        if (a->text() == item)
                            a->trigger();
                    m->close();
                }
            });
            QTest::mousePress(&term, Qt::RightButton, {}, QPoint(30, 30));
            QTest::mouseRelease(&term, Qt::RightButton, {}, QPoint(30, 30));
            return enabled;
        };
        QGuiApplication::clipboard()->setText(QStringLiteral("echo menu_paste_ok"));
        QCOMPARE(menu(QStringLiteral("붙여넣기")), (QStringList{QStringLiteral("붙여넣기"), QStringLiteral("지우기")}));
        QTRY_VERIFY2(term.screenText().contains(QStringLiteral("echo menu_paste_ok")), qPrintable(term.screenText()));
        QTest::keyClick(&term, Qt::Key_Return);
        QTRY_VERIFY(term.screenText().split(QLatin1Char('\n')).contains(QStringLiteral("menu_paste_ok")));
#ifndef Q_OS_WIN // ConPTY owns its screen; Unix can use a deterministic selection fixture.
        // The first shell row may be blank (for example after macOS bash startup).
        // Put known text under the click instead of depending on the prompt layout.
        auto *pty = term.findChild<Pty *>();
        QVERIFY(pty);
        pty->dataReceived(QByteArray("\x1b[2J\x1b[HCOPYME menu_paste_ok\r\n"));
#endif
        QTest::mouseDClick(&term, Qt::LeftButton, {}, QPoint(3, 3));
        QVERIFY(menu(QString()).contains(QStringLiteral("복사")));
        QGuiApplication::clipboard()->clear();
        menu(QStringLiteral("복사"));
        QVERIFY(!QGuiApplication::clipboard()->text().isEmpty());
#ifndef Q_OS_WIN // ConPTY keeps its own copy of the screen
        menu(QStringLiteral("지우기"));
        QTRY_VERIFY(!term.screenText().contains(QStringLiteral("menu_paste_ok")));
#endif
    }

    // The app-wide undo history keeps the last 100 actions; a new action empties redo.
    void undoHistoryKeepsTheLast100()
    {
        App *app = App::instance();
        while (app->canUndo())
            app->takeUndo();
        while (app->canRedo())
            app->takeRedo();
        const QString dir = p("Alpha");
        for (int i = 0; i < 105; ++i)
            app->recordDone({QStringLiteral("기록 %1").arg(i), {{Step::Mkdir, QString(), dir + QStringLiteral("/n%1").arg(i)}}});
        QCOMPARE(app->undoLabel(), QStringLiteral("기록 104"));
        int kept = 0;
        QString oldest;
        while (app->canUndo()) {
            const UndoRecord r = app->takeUndo();
            app->recordUndone(r);
            oldest = r.label;
            ++kept;
        }
        QCOMPARE(kept, 100);
        QCOMPARE(oldest, QStringLiteral("기록 5"));
        QCOMPARE(app->redoLabel(), QStringLiteral("기록 5"));
        app->recordDone({QStringLiteral("새 작업"), {{Step::Mkdir, QString(), dir + QStringLiteral("/new")}}});
        QVERIFY(!app->canRedo());
        app->recordDone({}); // nothing done: no record
        QCOMPARE(app->undoLabel(), QStringLiteral("새 작업"));
        app->takeUndo();
        RecentFolders::instance()->clear();
    }

    void sidebarFavoritesInsertAtPosition()
    {
        Sidebar *sb = m_sidebar;
        const QStringList before = Sidebar::favorites();
        sb->insertFavorites({p("Alpha"), p("README.md")}, 1);
        QStringList favs = Sidebar::favorites();
        QCOMPARE(favs.mid(1, 2), (QStringList{p("Alpha"), p("README.md")}));
        QCOMPARE(favs.size(), before.size() + 2);
        sb->insertFavorites({p("Alpha")}, 0); // existing entry moves instead of duplicating
        favs = Sidebar::favorites();
        QCOMPARE(favs.first(), p("Alpha"));
        QCOMPARE(favs.count(p("Alpha")), 1);
        Sidebar::setFavorites(before);
    }

    // macOS Full Disk Access guide: asked once at start unless granted or "다시 묻지 않기"; from the menu
    // (force) always, saying so when it is already granted. (설정 열기 opens System Settings: not pressed.)
    void fullDiskAccessGuide()
    {
        const auto restore = qScopeGuard([] { Settings::instance()->remove(Settings::DontAskFullDisk); });
        auto shown = [this]() -> QDialog * {
            for (QDialog *d : m_win->findChildren<QDialog *>())
                if (d->isVisible())
                    return d;
            return nullptr;
        };
#ifdef Q_OS_MACOS
        if (Permissions::hasFullDiskAccess()) { // the terminal running the tests may have it
            QTimer::singleShot(100, this, [] {
                if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                    box->accept();
            });
            Permissions::showDialog(m_win, true); // "already granted"
            Permissions::showDialog(m_win, false);
            QVERIFY(!shown());
            QSKIP("Full Disk Access is granted here: the guide itself isn't shown");
        }
        Permissions::showDialog(m_win, false);
        QPointer<QDialog> dlg = shown();
        QVERIFY(dlg);
        QVERIFY(showsText(dlg, QStringLiteral("폴더 접근을 한 번에 허용해 주세요")));
        auto *dontAsk = dlg->findChild<QCheckBox *>();
        QVERIFY(dontAsk);
        dontAsk->setChecked(true);
        buttonNamed(dlg, QStringLiteral("나중에"))->click();
        QTRY_VERIFY(!dlg);
        QVERIFY(Settings::instance()->flag(Settings::DontAskFullDisk));
        Permissions::showDialog(m_win, false); // not again at start
        QVERIFY(!shown());
        Permissions::showDialog(m_win, true); // from the menu: yes, without the checkbox
        dlg = shown();
        QVERIFY(dlg && !dlg->findChild<QCheckBox *>());
        buttonNamed(dlg, QStringLiteral("나중에"))->click();
        QTRY_VERIFY(!dlg);
#else
        QVERIFY(Permissions::hasFullDiskAccess()); // nothing to grant elsewhere
        Permissions::showDialog(m_win, false);
        QVERIFY(!shown());
        QTimer::singleShot(100, this, [] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                box->accept();
        });
        Permissions::showDialog(m_win, true);
#endif
    }

    // A drive in 위치 has Finder's ⏏ at the row's right end: a click there (or a quick double click)
    // ejects without opening the drive; the rest of the row still opens it.
    void sidebarEjectButton()
    {
        Sidebar *sb = m_sidebar;
        const auto restore = qScopeGuard([] { emit Theme::instance()->changed(); }); // rebuilds: real drives only
        emit Theme::instance()->changed();
        QTreeWidgetItem *row = nullptr;
        for (int i = 0; i < sb->topLevelItemCount(); ++i)
            for (int j = 0; j < sb->topLevelItem(i)->childCount(); ++j)
                if (sb->topLevelItem(i)->child(j)->toolTip(0) == QDir::toNativeSeparators(QDir::rootPath()))
                    row = sb->topLevelItem(i)->child(j);
        QVERIFY(row);
        QVERIFY(!row->data(0, Sidebar::EjectRole).toBool()); // the system drive has none
        const QRect r = sb->visualItemRect(row);
        const QPoint button(r.right() - Theme::scale(15), r.center().y());
        QVERIFY(sb->ejectButtonAt(button).isEmpty());
        row->setData(0, Sidebar::EjectRole, true); // as a USB drive's row
        const QString root = row->data(0, Qt::UserRole + 1).toString();
        QCOMPARE(sb->ejectButtonAt(button), root);
        QVERIFY(sb->ejectButtonAt(r.center()).isEmpty());

        QSignalSpy ejected(sb, &Sidebar::ejectRequested);
        QSignalSpy opened(sb, &Sidebar::placeActivated);
        QTest::mouseClick(sb->viewport(), Qt::LeftButton, {}, button);
        QCOMPARE(ejected.size(), 1);
        QCOMPARE(ejected.constFirst().constFirst().toString(), root);
        QCOMPARE(opened.size(), 0);
        QTest::mouseDClick(sb->viewport(), Qt::LeftButton, {}, button);
        QCOMPARE(opened.size(), 0);
        ejected.clear();
        QTest::mouseClick(sb->viewport(), Qt::RightButton, {}, button);
        QCOMPARE(ejected.size(), 0); // a right click doesn't eject
        QTest::mouseClick(sb->viewport(), Qt::LeftButton, {}, r.center());
        QCOMPARE(opened.size(), 1);
        QCOMPARE(ejected.size(), 0);
    }

    // Section titles fold and unfold with one click (and Return), show ⌄ / › beside them, and stay as
    // they were left (the next start too).
    void sidebarSectionsFoldWithOneClick()
    {
        Sidebar *sb = m_sidebar;
        const auto restore = qScopeGuard([sb] {
            QSettings().remove(QStringLiteral("sidebar/folded"));
            emit Theme::instance()->changed(); // rebuilds: all open again
            sb->clearFocus();
        });
        emit Theme::instance()->changed();
        auto section = [sb](const QString &title) -> QTreeWidgetItem * {
            for (int i = 0; i < sb->topLevelItemCount(); ++i)
                if (sb->topLevelItem(i)->text(0) == title)
                    return sb->topLevelItem(i);
            return nullptr;
        };
        QTreeWidgetItem *fav = section(QStringLiteral("즐겨찾기"));
        QVERIFY(fav && fav->isExpanded() && fav->childCount() > 0);
        QVERIFY(section(QStringLiteral("최근 폴더")) && section(QStringLiteral("위치")));
        const QImage openShot = sb->viewport()->grab().toImage();
        QTest::mouseClick(sb->viewport(), Qt::LeftButton, {}, sb->visualItemRect(fav).center());
        QVERIFY(!fav->isExpanded());
        QVERIFY(!sb->visualItemRect(fav->child(0)).isValid()); // its rows are gone
        QCOMPARE(QSettings().value(QStringLiteral("sidebar/folded")).toStringList(), QStringList{QStringLiteral("favorites")});
        QVERIFY(sb->viewport()->grab().toImage() != openShot); // › instead of ⌄ (and the rows)
        // Kept through a rebuild (and so the next start).
        emit Theme::instance()->changed();
        fav = section(QStringLiteral("즐겨찾기"));
        QVERIFY(!fav->isExpanded());
        QVERIFY(section(QStringLiteral("위치"))->isExpanded());
        // One more click opens it; a double click is two clicks, so it ends where it was.
        QTest::mouseClick(sb->viewport(), Qt::LeftButton, {}, sb->visualItemRect(fav).center());
        QVERIFY(fav->isExpanded());
        { // as the system delivers a double click: press, release, double click, release
            const QPoint at = sb->visualItemRect(fav).center();
            QTest::mouseClick(sb->viewport(), Qt::LeftButton, {}, at);
            QMouseEvent dbl(QEvent::MouseButtonDblClick, QPointF(at), sb->viewport()->mapToGlobal(QPointF(at)), Qt::LeftButton,
                            Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(sb->viewport(), &dbl);
            QTest::mouseRelease(sb->viewport(), Qt::LeftButton, {}, at);
        }
        QVERIFY(fav->isExpanded());
        QVERIFY(QSettings().value(QStringLiteral("sidebar/folded")).toStringList().isEmpty());
        // From the keyboard: Return on a title folds it, a click on a place still opens it.
        sb->setFocus();
        sb->setCurrentItem(section(QStringLiteral("위치")), 0, QItemSelectionModel::NoUpdate);
        QTest::keyClick(sb, Qt::Key_Return);
        QVERIFY(!section(QStringLiteral("위치"))->isExpanded());
        QTest::keyClick(sb, Qt::Key_Return);
        QVERIFY(section(QStringLiteral("위치"))->isExpanded());
        QSignalSpy opened(sb, &Sidebar::placeActivated);
        QTest::mouseClick(sb->viewport(), Qt::LeftButton, {}, sb->visualItemRect(section(QStringLiteral("위치"))->child(0)).center());
        QCOMPARE(opened.size(), 1);
    }

    void navigationDropsCurrentIndexOfPreviousFolder()
    {
        QVERIFY(QDir().mkpath(p("navigation/old")));
        QVERIFY(QDir().mkpath(p("navigation/new")));
        write(QStringLiteral("navigation/old/file.txt"), "data");
        BrowserTab browser(p("navigation/old"), BrowserTab::List, false);
        browser.selectPaths({p("navigation/old/file.txt")});
        QTRY_COMPARE(browser.selectedPaths(), QStringList{p("navigation/old/file.txt")});
        QVERIFY(browser.view()->currentIndex().isValid());
        browser.navigate(p("navigation/new"));
        QVERIFY(!browser.view()->currentIndex().isValid());
        QVERIFY(browser.selectedPaths().isEmpty());
        // The old root can disappear while events are processed by a modal dialog.
        QVERIFY(QDir(p("navigation/old")).removeRecursively());
        QVERIFY(QDir().mkpath(p("navigation/old")));
        QTest::qWait(200);
        QCOMPARE(browser.path(), p("navigation/new"));
        QVERIFY(!browser.view()->currentIndex().isValid());
    }

    void staleFolderScanIsBoundedAndIgnoresLateResult()
    {
        QThreadPool *pool = QThreadPool::globalInstance();
        const int oldMax = pool->maxThreadCount();
        auto gate = std::make_shared<QSemaphore>();
        const auto restore = qScopeGuard([=] {
            gate->release(); // also release on a failed assertion
            pool->setMaxThreadCount(oldMax);
        });
        BrowserTab browser(p("Alpha"), BrowserTab::List, false);
        auto *fs = browser.findChild<QFileSystemModel *>();
        QVERIFY(fs);
        QSignalSpy loaded(fs, &QFileSystemModel::directoryLoaded);
        QTRY_VERIFY(!loaded.isEmpty());
        QTimer *stale = nullptr;
        for (QTimer *timer : browser.findChildren<QTimer *>())
            if (timer->isSingleShot() && timer->interval() == 1000)
                stale = timer;
        QVERIFY(stale);
        pool->setMaxThreadCount(1);
        auto started = std::make_shared<QSemaphore>();
        const auto blocker = QtConcurrent::run([gate, started] { started->release(); gate->acquire(); });
        QTRY_VERIFY(started->available() > 0);
        // A delayed server/listing must not block navigation or enqueue a scan per timer tick.
        QVERIFY(QMetaObject::invokeMethod(stale, "timeout", Qt::DirectConnection));
        QVERIFY(QMetaObject::invokeMethod(stale, "timeout", Qt::DirectConnection));
        QCOMPARE(browser.findChildren<QFutureWatcherBase *>().size(), 1);
        browser.navigate(p("Beta"));
        QCOMPARE(browser.path(), p("Beta"));
        gate->release();
        QTRY_VERIFY(browser.findChildren<QFutureWatcherBase *>().isEmpty());
        QCOMPARE(fs->rootPath(), p("Beta"));
        QCOMPARE(browser.path(), p("Beta"));
    }

    // "최근 폴더": a section between the favorites and the volumes (its title alone while empty);
    // a click opens one, the menu adds it to the favorites or takes it off the list.
    void sidebarShowsRecentFolders()
    {
        Sidebar *sb = m_sidebar;
        RecentFolders *r = RecentFolders::instance();
        const QStringList favorites = Sidebar::favorites();
        const auto restore = qScopeGuard([r, favorites] {
            r->clear();
            Sidebar::setFavorites(favorites);
            Settings::instance()->remove(Settings::RecentFoldersCount);
            emit Theme::instance()->changed();
        });
        r->clear();
        auto titles = [sb] {
            QStringList out;
            for (int i = 0; i < sb->topLevelItemCount(); ++i)
                out << sb->topLevelItem(i)->text(0);
            return out;
        };
        auto recentPaths = [sb] {
            QStringList out;
            for (int i = 0; i < sb->topLevelItemCount(); ++i)
                if (sb->topLevelItem(i)->text(0) == QStringLiteral("최근 폴더"))
                    for (int j = 0; j < sb->topLevelItem(i)->childCount(); ++j)
                        out << QDir::fromNativeSeparators(sb->topLevelItem(i)->child(j)->toolTip(0));
            return out;
        };
        auto rowOf = [sb](const QString &path) -> QTreeWidgetItem * {
            for (int i = 0; i < sb->topLevelItemCount(); ++i)
                if (sb->topLevelItem(i)->text(0) == QStringLiteral("최근 폴더"))
                    for (int j = 0; j < sb->topLevelItem(i)->childCount(); ++j)
                        if (sb->topLevelItem(i)->child(j)->toolTip(0) == QDir::toNativeSeparators(path))
                            return sb->topLevelItem(i)->child(j);
            return nullptr;
        };
        const QStringList withRecent{QStringLiteral("즐겨찾기"), QStringLiteral("최근 폴더"), QStringLiteral("위치")};
        QTRY_COMPARE(titles(), withRecent); // empty: the title alone
        QVERIFY(recentPaths().isEmpty());
        r->note(p("Alpha"));
        r->note(p("Beta"));
        QTRY_COMPARE(recentPaths(), (QStringList{p("Beta"), p("Alpha")}));
        QCOMPARE(rowOf(p("Beta"))->text(0), QStringLiteral("Beta"));

        // The open folder is marked there too; a click asks for it.
        sb->setCurrentPath(p("Alpha"));
        QVERIFY(rowOf(p("Alpha"))->isSelected());
        QSignalSpy activated(sb, &Sidebar::placeActivated);
        QTest::mouseClick(sb->viewport(), Qt::LeftButton, {}, sb->visualItemRect(rowOf(p("Beta"))).center());
        QCOMPARE(activated.size(), 1);
        QCOMPARE(activated.first().first().toString(), p("Beta"));

        // Files dropped on a recent folder go into it.
        QSignalSpy dropped(sb, &Sidebar::dropRequested);
        {
            QMimeData md;
            md.setUrls({QUrl::fromLocalFile(p("README.md"))});
            const QPoint at = sb->visualItemRect(rowOf(p("Alpha"))).center();
            QDragEnterEvent enter(at, Qt::CopyAction | Qt::MoveAction, &md, Qt::LeftButton, {});
            QApplication::sendEvent(sb->viewport(), &enter);
            QDragMoveEvent move(at, Qt::CopyAction | Qt::MoveAction, &md, Qt::LeftButton, {});
            QApplication::sendEvent(sb->viewport(), &move);
            QVERIFY(move.isAccepted());
            QDropEvent drop(QPointF(at), Qt::CopyAction | Qt::MoveAction, &md, Qt::LeftButton, {});
            QApplication::sendEvent(sb->viewport(), &drop);
        }
        QTRY_COMPARE(dropped.size(), 1);
        QCOMPARE(dropped.first().at(1).toString(), p("Alpha"));

        // Context menu: 즐겨찾기에 추가, 최근 폴더에서 제거, 최근 폴더 모두 지우기.
        auto menuOn = [&](const QString &path, const QString &item) {
            QStringList offered;
            QTimer::singleShot(50, this, [&] {
                if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                    for (QAction *a : menu->actions()) {
                        offered << a->text();
                        if (a->text() == item)
                            a->trigger();
                    }
                    menu->close();
                }
            });
            const QPoint at = sb->visualItemRect(rowOf(path)).center();
            QContextMenuEvent e(QContextMenuEvent::Mouse, at, sb->viewport()->mapToGlobal(at));
            QApplication::sendEvent(sb->viewport(), &e);
            return offered;
        };
        Sidebar::setFavorites({});
        emit Theme::instance()->changed(); // rebuilds the sidebar (it doesn't follow the setting itself)
        QCOMPARE(menuOn(p("Beta"), QStringLiteral("즐겨찾기에 추가")),
                 (QStringList{QStringLiteral("새로운 윈도우에서 열기"), QStringLiteral("즐겨찾기에 추가"), QStringLiteral("최근 폴더에서 제거"),
                              QStringLiteral("최근 폴더 모두 지우기")}));
        QCOMPARE(Sidebar::favorites(), QStringList{p("Beta")});
        QTRY_VERIFY(rowOf(p("Beta")));
        QVERIFY(!menuOn(p("Beta"), QString()).contains(QStringLiteral("즐겨찾기에 추가"))); // already one
        menuOn(p("Beta"), QStringLiteral("최근 폴더에서 제거"));
        QTRY_COMPARE(recentPaths(), QStringList{p("Alpha")});
        QSignalSpy newWindow(sb, &Sidebar::openInNewWindow);
        menuOn(p("Alpha"), QStringLiteral("새로운 윈도우에서 열기"));
        QCOMPARE(newWindow.size(), 1);
        r->note(p("Beta"));
        QTRY_COMPARE(recentPaths().size(), 2);
        menuOn(p("Alpha"), QStringLiteral("최근 폴더 모두 지우기"));
        QTRY_VERIFY(recentPaths().isEmpty());
        QCOMPARE(titles(), withRecent); // the title stays

        // sidebar.recent_folders: how many; 0 hides the section.
        for (const char *d : {"Alpha", "Beta", "감마"})
            r->note(p(QString::fromUtf8(d)));
        Settings::instance()->setValue(Settings::RecentFoldersCount, 2);
        QTRY_COMPARE(recentPaths(), (QStringList{p("감마"), p("Beta")}));
        Settings::instance()->setValue(Settings::RecentFoldersCount, 0);
        QTRY_COMPARE(titles(), (QStringList{QStringLiteral("즐겨찾기"), QStringLiteral("위치")}));
    }

    void savedPlacesFollowExternalRenameAndDeletion()
    {
        RecentFolders *r = RecentFolders::instance();
        const QStringList before = Sidebar::favorites();
        const QString old = p(QStringLiteral("tracked-old"));
        const QString renamed = p(QStringLiteral("tracked-renamed"));
        const auto restore = qScopeGuard([&] {
            r->clear();
            Sidebar::setFavorites(before);
            QDir(old).removeRecursively();
            QDir(renamed).removeRecursively();
        });
        QVERIFY(QDir().mkpath(old));
        Sidebar::setFavorites({old});
        r->clear();
        r->note(old);
        QTest::qWait(250); // the tracker installs its parent watch after the settings changes

        QVERIFY(QDir().rename(old, renamed)); // outside Gifiles: no UndoRecord helps it
        QTRY_COMPARE_WITH_TIMEOUT(Sidebar::favorites(), QStringList{renamed}, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(r->folders(), QStringList{renamed}, 5000);

        QVERIFY(QDir(renamed).removeRecursively());
        auto shownFavorite = [this, &renamed] {
            QTreeWidgetItem *section = m_sidebar->topLevelItem(0);
            for (int i = 0; section && i < section->childCount(); ++i)
                if (QDir::fromNativeSeparators(section->child(i)->toolTip(0)) == renamed)
                    return true;
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(!shownFavorite(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(r->folders().isEmpty(), 5000);
    }

    // 설정 → 선택 항목 메뉴: 추가 opens the command editor (name, letter, command, terminal), 편집 changes
    // a command, 위로 / 아래로 reorder, 삭제 removes a command of one's own, 기본값으로 (asked first) resets.
    void selectionMenuPageEditsCommands()
    {
        Settings *st = Settings::instance();
        const auto restore = qScopeGuard([st] { st->remove(Settings::SelectionCommands); });
        st->remove(Settings::SelectionCommands);
        QPointer<QWidget> dlg = settingsAt(QStringLiteral("선택 항목 메뉴"));
        QVERIFY(dlg);
        auto *list = dlg->findChild<QListWidget *>(QStringLiteral("commandList"));
        QVERIFY(list);
        const int builtins = list->count();
        auto labels = [st] {
            QStringList out;
            for (const QVariant &c : st->value(Settings::SelectionCommands).toList())
                out << c.toMap().value(QStringLiteral("label")).toString();
            return out;
        };
        auto editor = [] () -> QDialog * {
            for (QWidget *w : QApplication::topLevelWidgets())
                if (w->isVisible() && w->objectName() == QLatin1String("commandEdit"))
                    return qobject_cast<QDialog *>(w);
            return nullptr;
        };
        // Examples replace only the command and enable the terminal; saving still needs OK.
        list->setCurrentRow(2); // built-in AI
        const QVariantMap originalAi = st->value(Settings::SelectionCommands).toList().at(2).toMap();
        const QString claudeExample = originalAi.value(QStringLiteral("command")).toString();
        dlg->findChild<QPushButton *>(QStringLiteral("commandEdit"))->click();
        QPointer<QDialog> exampleEditor;
        QTRY_VERIFY((exampleEditor = editor()));
        auto *exampleText = exampleEditor->findChild<QPlainTextEdit *>(QStringLiteral("commandText"));
        auto *exampleTerminal = exampleEditor->findChild<QCheckBox *>(QStringLiteral("commandTerminal"));
        auto *codexButton = exampleEditor->findChild<QPushButton *>(QStringLiteral("commandCodexExample"));
        auto *claudeButton = exampleEditor->findChild<QPushButton *>(QStringLiteral("commandClaudeExample"));
        QVERIFY(exampleText && exampleTerminal && codexButton && claudeButton);
        exampleTerminal->setChecked(false);
        codexButton->click();
        const QString codexExample = exampleText->toPlainText();
        QVERIFY(codexExample.contains(QStringLiteral("codex exec --skip-git-repo-check --sandbox workspace-write")));
        for (const char *placeholder : {"{dir}", "{prompt}", "{files}"})
            QVERIFY(codexExample.contains(QString::fromLatin1(placeholder)));
        QVERIFY(exampleTerminal->isChecked());
        QCOMPARE(st->value(Settings::SelectionCommands).toList().at(2).toMap(), originalAi);
        claudeButton->click();
        QCOMPARE(exampleText->toPlainText(), claudeExample);
        codexButton->click();
        shot(QStringLiteral("command-ai-examples"), exampleEditor);
        buttonNamed(exampleEditor, QStringLiteral("확인"))->click();
        QTRY_VERIFY(!exampleEditor);
        QVariantMap expectedAi = originalAi;
        expectedAi.insert(QStringLiteral("command"), codexExample);
        QCOMPARE(st->value(Settings::SelectionCommands).toList().at(2).toMap(), expectedAi);
        dlg->findChild<QPushButton *>(QStringLiteral("commandEdit"))->click();
        QTRY_VERIFY((exampleEditor = editor()));
        exampleEditor->findChild<QPushButton *>(QStringLiteral("commandClaudeExample"))->click();
        buttonNamed(exampleEditor, QStringLiteral("취소"))->click();
        QTRY_VERIFY(!exampleEditor);
        QCOMPARE(st->value(Settings::SelectionCommands).toList().at(2).toMap(), expectedAi);
        dlg->findChild<QPushButton *>(QStringLiteral("commandAdd"))->click();
        QPointer<QDialog> ed;
        QTRY_VERIFY((ed = editor()));
        auto *label = ed->findChild<QLineEdit *>(QStringLiteral("commandLabel"));
        auto *letter = ed->findChild<QLineEdit *>(QStringLiteral("commandKey"));
        auto *text = ed->findChild<QPlainTextEdit *>(QStringLiteral("commandText"));
        auto *terminal = ed->findChild<QCheckBox *>(QStringLiteral("commandTerminal"));
        auto *extensions = ed->findChild<QLineEdit *>(QStringLiteral("commandExtensions"));
        QVERIFY(extensions);
        QCOMPARE(extensions->text(), QStringLiteral("*"));
        extensions->setText(QStringLiteral("txt,md"));
        QPushButton *ok = buttonNamed(ed, QStringLiteral("확인"));
        QVERIFY(label && letter && text && terminal && ok);
        label->clear();
        QVERIFY(!ok->isEnabled()); // a name and a command are needed
        label->setText(QStringLiteral("내 명령"));
        QVERIFY(ok->isEnabled());
        QTest::keyClicks(letter, QStringLiteral("q!")); // one letter or digit
        QCOMPARE(letter->text(), QStringLiteral("q"));
        text->setPlainText(QStringLiteral("echo {names}"));
        terminal->setChecked(false);
        ok->click();
        QTRY_VERIFY(!ed);
        QCOMPARE(list->count(), builtins + 1);
        const QVariantMap mine = st->value(Settings::SelectionCommands).toList().last().toMap();
        QCOMPARE(mine.value(QStringLiteral("label")).toString(), QStringLiteral("내 명령"));
        QCOMPARE(mine.value(QStringLiteral("key")).toString(), QStringLiteral("Q"));
        QCOMPARE(mine.value(QStringLiteral("extensions")).toString(), QStringLiteral("txt,md"));
        QCOMPARE(mine.value(QStringLiteral("terminal")).toBool(), false);
        QCOMPARE(mine.value(QStringLiteral("command")).toString(), QStringLiteral("echo {names}"));
        QCOMPARE(list->currentRow(), builtins);
        QVERIFY(list->currentItem()->text().contains(QStringLiteral("(Q)")));
        QVERIFY(list->currentItem()->text().contains(QStringLiteral("터미널 없이")));

        // 편집, then 위로 / 아래로.
        dlg->findChild<QPushButton *>(QStringLiteral("commandEdit"))->click();
        QTRY_VERIFY((ed = editor()));
        ed->findChild<QLineEdit *>(QStringLiteral("commandLabel"))->setText(QStringLiteral("고친 명령"));
        QCOMPARE(ed->findChild<QLineEdit *>(QStringLiteral("commandExtensions"))->text(), QStringLiteral("txt,md"));
        buttonNamed(ed, QStringLiteral("확인"))->click();
        QTRY_VERIFY(!ed);
        QCOMPARE(labels().last(), QStringLiteral("고친 명령"));
        auto *down = dlg->findChild<QPushButton *>(QStringLiteral("commandDown"));
        auto *up = dlg->findChild<QPushButton *>(QStringLiteral("commandUp"));
        QVERIFY(!down->isEnabled()); // already last
        up->click();
        QCOMPARE(labels().at(builtins - 1), QStringLiteral("고친 명령"));
        QCOMPARE(list->currentRow(), builtins - 1);
        down->click();
        QCOMPARE(labels().last(), QStringLiteral("고친 명령"));
        // 취소 in the editor changes nothing.
        dlg->findChild<QPushButton *>(QStringLiteral("commandEdit"))->click();
        QTRY_VERIFY((ed = editor()));
        ed->findChild<QLineEdit *>(QStringLiteral("commandLabel"))->setText(QStringLiteral("버릴 이름"));
        buttonNamed(ed, QStringLiteral("취소"))->click();
        QTRY_VERIFY(!ed);
        QCOMPARE(labels().last(), QStringLiteral("고친 명령"));

        // 기본값으로 asks; 취소 keeps it, 예 resets.
        auto *defaults = dlg->findChild<QPushButton *>(QStringLiteral("commandDefaults"));
        answerNextQuestion(QMessageBox::Cancel);
        defaults->click();
        QCOMPARE(list->count(), builtins + 1);
        answerNextQuestion(QMessageBox::Yes);
        defaults->click();
        QCOMPARE(list->count(), builtins);
        // 삭제 on one's own command (a built-in's 삭제 is off: selectionMenuKeepsBuiltins).
        st->setValue(Settings::SelectionCommands, st->value(Settings::SelectionCommands).toList() << mine);
        QTRY_COMPARE(list->count(), builtins + 1); // the page follows config.toml
        list->setCurrentRow(builtins);
        dlg->findChild<QPushButton *>(QStringLiteral("commandRemove"))->click();
        QCOMPARE(list->count(), builtins);
        dlg->close();
    }

    // 설정 → 단축키 초기화 / 전부 제거 and 모양 및 색상 → 색 초기화 ask first; 취소 leaves everything.
    void settingsResetsAskFirst()
    {
        Shortcuts *sc = Shortcuts::instance();
        Settings *st = Settings::instance();
        const auto restore = qScopeGuard([sc, st] {
            sc->resetAll();
            st->remove(Settings::FolderColor);
        });
        sc->assign(QStringLiteral("열기"), QKeySequence(QStringLiteral("F6")));
        QPointer<QWidget> dlg = settingsAt(QStringLiteral("단축키"));
        QVERIFY(dlg);
        auto *reset = dlg->findChild<QPushButton *>(QStringLiteral("shortcutsReset"));
        auto *clear = dlg->findChild<QPushButton *>(QStringLiteral("shortcutsClear"));
        QVERIFY(reset && clear);
        answerNextQuestion(QMessageBox::Cancel);
        reset->click();
        QVERIFY(sc->isCustom(QStringLiteral("열기")));
        answerNextQuestion(QMessageBox::Yes);
        reset->click();
        QVERIFY(!sc->isCustom(QStringLiteral("열기")));
        answerNextQuestion(QMessageBox::Yes);
        clear->click();
        QVERIFY(sc->keys(QStringLiteral("열기")).isEmpty());
        sc->resetAll();

        st->setValue(Settings::FolderColor, QStringLiteral("#123456"));
        dlg = settingsAt(Gifiles::tr("모양 및 색상"));
        auto *colorsReset = dlg->findChild<QPushButton *>(QStringLiteral("colorsReset"));
        QVERIFY(colorsReset);
        answerNextQuestion(QMessageBox::Cancel);
        colorsReset->click();
        QCOMPARE(st->value(Settings::FolderColor).toString(), QStringLiteral("#123456"));
        answerNextQuestion(QMessageBox::Yes);
        colorsReset->click();
        QVERIFY(st->value(Settings::FolderColor).toString().isEmpty());
        // A choice (theme) on the 모양 page writes config.toml at once.
        QComboBox *theme = nullptr;
        for (QComboBox *c : dlg->findChildren<QComboBox *>())
            if (c->findData(QStringLiteral("dark")) >= 0)
                theme = c;
        QVERIFY(theme);
        const int was = theme->currentIndex();
        theme->setCurrentIndex((was + 1) % theme->count());
        QCOMPARE(st->value(Settings::ThemeMode).toString(), theme->currentData().toString());
        theme->setCurrentIndex(was);
        dlg->close();
    }

    void fileNamesColoredByExtension()
    {
        Settings *st = Settings::instance();
        st->remove(Settings::FileColors);
        st->remove(Settings::FolderColor);
        auto color = [](const char *name) { return Theme::fileColor(QString::fromLatin1(name)); };
        auto shown = [](const char *hex) { return Theme::colors().dark ? QColor(hex) : Theme::lightModeColor(QColor(hex)); };
        // Built-in groups: one color per group, different groups differ.
        QCOMPARE(color("a.png"), color("b.jpg"));
        QCOMPARE(color("a.cpp"), color("a.h"));
        QCOMPARE(color("a.zip"), color("a.tar.gz"));
        QCOMPARE(color("a.zip"), color("a.iso")); // disk images are containers
        QCOMPARE(color("a.exe"), color("a.apk")); // installers go with the programs
        QCOMPARE(color("a.exe"), color("a.dmg"));
        QCOMPARE(color("a.sql"), color("a.py"));
        QVERIFY(color("a.png") != color("a.mp3"));
        QVERIFY(color("a.png") != color("a.mp4")); // pictures and video: two greens
        QVERIFY(color("a.exe") != color("a.bat"));
        QCOMPARE(color("x.JPG"), color("y.jpg"));
        QVERIFY(!color("Makefile").isValid()); // no extension: plain
        QVERIFY(!color("a.qqq").isValid());    // not listed: plain
        QVERIFY(!Theme::folderColor().isValid()); // folders: the normal text color unless set

        // config.toml decides: the first group naming an extension wins, the dot and case don't matter.
        st->setValue(Settings::FileColors, QVariantList{
            QVariantMap{{QStringLiteral("extensions"), QStringLiteral("qqq, .ZIP")}, {QStringLiteral("color"), QStringLiteral("#123456")}},
            QVariantMap{{QStringLiteral("extensions"), QStringLiteral("zip")}, {QStringLiteral("color"), QStringLiteral("#FF0000")}}});
        QCOMPARE(color("a.qqq"), shown("#123456"));
        QCOMPARE(color("a.zip"), shown("#123456"));
        QVERIFY(!color("a.png").isValid());
        st->setValue(Settings::FolderColor, QStringLiteral("#00FF00"));
        QCOMPARE(Theme::folderColor(), shown("#00FF00"));
        // Light mode: the same hue, darker and stronger.
        const QColor light = Theme::lightModeColor(QColor(0xFA, 0x85, 0xEE));
        QVERIFY(light.lightness() < 110);
        QVERIFY(qAbs(light.hslHue() - QColor(0xFA, 0x85, 0xEE).hslHue()) <= 2);
        // ...and hues of the same weight on black keep it on white: yellow no lighter than blue (HSL scaling left it pale).
        auto luma = [](const QColor &c) { return 0.2126 * c.redF() + 0.7152 * c.greenF() + 0.0722 * c.blueF(); };
        QVERIFY(qAbs(luma(Theme::lightModeColor(QColor(0xCE, 0xB8, 0x2E))) - luma(Theme::lightModeColor(QColor(0x7B, 0xBE, 0xF9)))) < 0.06);
        // A wrong value is reported.
        QVERIFY(!Settings::check(QStringLiteral("[file_colors]\ngroups = [ { extensions = \"a\", color = \"red\" } ]\n")).isEmpty());
        QVERIFY(!Settings::check(QStringLiteral("[file_colors]\nfolder = \"#12345\"\n")).isEmpty());
        QVERIFY(Settings::check(QStringLiteral("[file_colors]\nfolder = \"#123456\"\ngroups = []\n")).isEmpty());
        QVERIFY(Settings::check(QStringLiteral("[file_colors]\nfolder = \"\"\n")).isEmpty());
        QVERIFY(Settings::check(QStringLiteral("[appearance]\nnative_title_bar = true\n")).isEmpty()); // removed option: ignored

        // The 색상 page: one row per group; a new row is saved once it has extensions.
        st->remove(Settings::FileColors);
        // Unchanged colors are written commented out, so later default colors still reach this file.
        QVERIFY(st->render().contains(QStringLiteral("\n# groups = [\n")));
        QVERIFY(Settings::check(st->render()).isEmpty());
        SettingsDialog::showSingleton(m_win, Gifiles::tr("모양 및 색상"));
        QPointer<QWidget> dlg;
        for (QWidget *w : QApplication::topLevelWidgets())
            if (qobject_cast<SettingsDialog *>(w) && w->isVisible())
                dlg = w;
        QVERIFY(dlg);
        auto *body = dlg->findChild<QWidget *>(QStringLiteral("colorRows"));
        QVERIFY(body);
        // 초기화 sits small above the colors: at the bottom center it was taken for the OK button.
        auto *colorsReset = dlg->findChild<QPushButton *>(QStringLiteral("colorsReset"));
        QVERIFY(colorsReset && colorsReset->isVisible());
        QVERIFY(colorsReset->mapTo(dlg, QPoint()).y() < body->mapTo(dlg, QPoint()).y());
        auto rows = [body] { return body->findChildren<QWidget *>(QStringLiteral("colorRow"), Qt::FindDirectChildrenOnly); };
        QCOMPARE(rows().size(), Settings::defaultFileColors().size());
        dlg->findChild<QPushButton *>(QStringLiteral("colorAdd"))->click();
        QCOMPARE(rows().size(), Settings::defaultFileColors().size() + 1);
        QCOMPARE(st->value(Settings::FileColors).toList().size(), Settings::defaultFileColors().size()); // empty: not yet
        QWidget *row = rows().last();
        auto *ext = row->findChild<QLineEdit *>(QStringLiteral("colorExt"));
        auto *hex = row->findChild<QLineEdit *>(QStringLiteral("colorHex"));
        hex->setText(QStringLiteral("abcdef"));
        emit hex->editingFinished();
        QCOMPARE(hex->text(), QStringLiteral("#ABCDEF"));
        ext->setText(QStringLiteral("qqq"));
        emit ext->editingFinished();
        QCOMPARE(st->value(Settings::FileColors).toList().last().toMap().value(QStringLiteral("color")).toString(), QStringLiteral("#ABCDEF"));
        QCOMPARE(color("a.qqq"), shown("#ABCDEF"));
        row->findChild<QPushButton *>(QStringLiteral("colorRemove"))->click();
        QVERIFY(!color("a.qqq").isValid());
        QCOMPARE(rows().size(), Settings::defaultFileColors().size());
        // The picker previews each color in the lists at once; 취소 puts the stored one back, 확인 keeps it.
        {
            QWidget *first = rows().first();
            const QColor before = color("a.exe");
            first->findChild<QPushButton *>(QStringLiteral("colorSwatch"))->click();
            QColorDialog *picker = nullptr;
            QTRY_VERIFY((picker = dlg->window()->findChild<QColorDialog *>(QStringLiteral("colorPicker"))) != nullptr);
            picker->setCurrentColor(QColor(0x12, 0x34, 0x56));
            QCOMPARE(color("a.exe"), shown("#123456"));
            picker->reject();
            QCOMPARE(color("a.exe"), before);
            first->findChild<QPushButton *>(QStringLiteral("colorSwatch"))->click();
            QTRY_VERIFY((picker = dlg->window()->findChild<QColorDialog *>(QStringLiteral("colorPicker"))) != nullptr);
            picker->setCurrentColor(QColor(0x65, 0x43, 0x21));
            picker->accept();
            QCOMPARE(first->findChild<QLineEdit *>(QStringLiteral("colorHex"))->text(), QStringLiteral("#654321"));
            QCOMPARE(color("a.exe"), shown("#654321"));
            st->remove(Settings::FileColors);
        }
        auto *folder = dlg->findChild<QLineEdit *>(QStringLiteral("folderColorHex"));
        QCOMPARE(folder->text(), QStringLiteral("#00FF00"));
        st->remove(Settings::FolderColor); // config.toml changed elsewhere: the page follows
        QCOMPARE(folder->text(), QString());
        folder->setText(QStringLiteral("#cd6a51"));
        emit folder->editingFinished();
        QCOMPARE(st->value(Settings::FolderColor).toString(), QStringLiteral("#CD6A51"));
        folder->clear(); // empty: back to the text color
        emit folder->editingFinished();
        QVERIFY(!Theme::folderColor().isValid());
        dlg->close();
        st->remove(Settings::FileColors);
    }

    void selectionMenuKeepsBuiltins()
    {
        // The three built-in commands can be changed but not removed: one left out of the file
        // comes back; a key letter and terminal = false survive the round trip.
        Settings *s = Settings::instance();
        QVariantMap mine{{QStringLiteral("label"), QStringLiteral("내 스크립트")}, {QStringLiteral("key"), QStringLiteral("R")},
                         {QStringLiteral("terminal"), false}, {QStringLiteral("command"), QStringLiteral("echo {files}")}};
        s->setValue(Settings::SelectionCommands, QVariantList{mine});
        const QVariantList all = s->value(Settings::SelectionCommands).toList();
        QCOMPARE(all.size(), 4);
        QCOMPARE(all.first().toMap().value(QStringLiteral("label")).toString(), QStringLiteral("내 스크립트"));
        QVERIFY(!s->selectionCommand(QStringLiteral("ai")).isEmpty());
        // Windows may refuse to replace the file for a moment (a scanner still has it open); Settings::save then
        // writes again shortly after, so wait for it.
        QString text;
        QTRY_VERIFY2_WITH_TIMEOUT(([&] {
                         QFile cfg(Settings::configPath());
                         text = cfg.open(QIODevice::ReadOnly) ? QString::fromUtf8(cfg.readAll()) : QString();
                         return text.contains(QStringLiteral("{ label = \"내 스크립트\", key = \"R\", terminal = false, command = \"echo {files}\" }"));
                     }()),
                     qPrintable(text), kConfigWait);
        QVERIFY(Settings::check(text).isEmpty());
        QVERIFY(!Settings::check(QStringLiteral("[selection_menu]\ncommands = [ { label = \"a\", key = \"ab\", command = \"x\" } ]\n")).isEmpty());
        QVERIFY(!Settings::check(QStringLiteral("[selection_menu]\ncommands = [ { id = \"nope\", label = \"a\", command = \"x\" } ]\n")).isEmpty());
        QVERIFY(Settings::check(QStringLiteral("[ai]\ntool = \"claude\"\n")).isEmpty()); // the old AI settings are dropped quietly
        // In the settings window a built-in one can't be deleted.
        SettingsDialog::showSingleton(m_win, QStringLiteral("선택 항목 메뉴"));
        QPointer<QWidget> dlg;
        for (QWidget *w : QApplication::topLevelWidgets())
            if (qobject_cast<SettingsDialog *>(w) && w->isVisible())
                dlg = w;
        QVERIFY(dlg);
        auto *list = dlg->findChild<QListWidget *>(QStringLiteral("commandList"));
        auto *remove = dlg->findChild<QPushButton *>(QStringLiteral("commandRemove"));
        QVERIFY(list && remove);
        list->setCurrentRow(0);
        QVERIFY(remove->isEnabled());
        list->setCurrentRow(1);
        QVERIFY(!remove->isEnabled());
        dlg->close();
        QTRY_VERIFY(!dlg);
        s->remove(Settings::SelectionCommands);
    }

    void renamedShortcutIdsKeepTheirKeys()
    {
        // 훑어보기 became 퀵 뷰어: a key saved under the old name still applies to the new one.
        const QStringList renamedProblems = Settings::check(QStringLiteral("[shortcuts]\n\"훑어보기\" = [\"F9\"]\n\"컨텍스트 메뉴 새 탭에서 열기\" = [\"T\"]\n"));
        QVERIFY2(renamedProblems.isEmpty(), qPrintable(renamedProblems.join(QLatin1Char('|'))));
        QVERIFY(!Settings::check(QStringLiteral("[shortcuts]\n\"없는 항목\" = [\"F9\"]\n")).isEmpty());
        const QString path = Settings::configPath();
        // From the settings in memory, not the file: a save can still be pending there (Windows).
        const QString original = Settings::instance()->render();
        QVERIFY(original.contains(QStringLiteral("[shortcuts]")));
        auto writeConfig = [&](const QString &text) {
            QVERIFY(replaceFile(path, text.toUtf8())); // like an editor: replace the file
        };
        writeConfig(QString(original).replace(QStringLiteral("[shortcuts]"), QStringLiteral("[shortcuts]\n\"훑어보기\" = [\"F9\"]")));
        QTRY_COMPARE(Shortcuts::instance()->keys(QStringLiteral("퀵 뷰어")), QList<QKeySequence>{QKeySequence(QStringLiteral("F9"))});
        QVERIFY(Settings::instance()->problems().isEmpty());
        writeConfig(original);
        QTRY_VERIFY(!Shortcuts::instance()->isCustom(QStringLiteral("퀵 뷰어")));
    }

    void openWithListsApps()
    {
        const QList<OpenWith::App> apps = OpenWith::appsFor(p("README.md"));
#ifdef Q_OS_MACOS
        QVERIFY2(!apps.isEmpty(), "NSWorkspace returned no apps for .md");
        QVERIFY(apps.first().isDefault);
        QStringList names;
        for (const auto &a : apps)
            names << a.name;
        qInfo().noquote() << "apps for .md:" << names.mid(0, 6).join(QStringLiteral(", "));
        OpenWith::showDialog(m_win, {p("README.md")});
        QDialog *dlg = nullptr;
        QTRY_VERIFY((dlg = m_win->findChild<QDialog *>(QString(), Qt::FindDirectChildrenOnly)) && dlg->isVisible());
        shot("10-open-with", dlg);
        dlg->reject();
#else
        Q_UNUSED(apps);
#endif
    }

    void openWithRemembersTheChosenApp()
    {
        // "항상 이 앱으로 열기": the remembered app comes first in 다음으로 열기, even if the system
        // doesn't list it, and is preselected with the switch on.
        write(QStringLiteral("doc.qqq"), "x");
        QVERIFY(QDir().mkpath(p("Fake Editor.app")));
        const QString key = QStringLiteral("open_with/qqq");
        const auto restore = qScopeGuard([this, key] {
            Settings::instance()->remove(key);
            QFile::remove(p("doc.qqq"));
            QDir(p("Fake Editor.app")).removeRecursively();
        });
        QVERIFY(!OpenWith::hasRememberedApp(p("doc.qqq")));
        Settings::instance()->setValue(key, p("Fake Editor.app"));
        QVERIFY(OpenWith::hasRememberedApp(p("doc.qqq")));
        QVERIFY(OpenWith::hasRememberedApp(p("other.QQQ"))); // per extension, any case
        const QList<OpenWith::App> apps = OpenWith::appsFor(p("doc.qqq"));
        QVERIFY(!apps.isEmpty());
        QCOMPARE(apps.first().id, p("Fake Editor.app"));
        QCOMPARE(apps.first().name, QStringLiteral("Fake Editor"));
#ifndef Q_OS_WIN // Windows shows its own dialog
        OpenWith::showDialog(m_win, {p("doc.qqq")});
        QPointer<QDialog> dlg;
        auto shownDialog = [this] {
            for (QDialog *d : m_win->findChildren<QDialog *>(QString(), Qt::FindDirectChildrenOnly))
                if (d->isVisible() && d->windowTitle() == Gifiles::tr("다음으로 열기"))
                    return d;
            return static_cast<QDialog *>(nullptr);
        };
        QTRY_VERIFY((dlg = shownDialog()));
        auto *list = dlg->findChild<QListWidget *>();
        QVERIFY(list && list->currentItem());
        QCOMPARE(list->currentItem()->data(Qt::UserRole).toString(), p("Fake Editor.app"));
        auto *always = dlg->findChild<QCheckBox *>();
        QVERIFY(always && always->isChecked() && always->text().contains(QStringLiteral(".qqq")));
        buttonNamed(dlg, Gifiles::tr("취소"))->click(); // nothing opens, nothing changes
        QTRY_VERIFY(!dlg);
        QVERIFY(OpenWith::hasRememberedApp(p("doc.qqq")));
#endif
    }

    void shortcutsCanBeRebound()
    {
        Shortcuts *sc = Shortcuts::instance();
        SettingsDialog::showSingleton(m_win);
        QPointer<QWidget> dlg;
        for (QWidget *w : QApplication::topLevelWidgets())
            if (qobject_cast<SettingsDialog *>(w) && w->isVisible())
                dlg = w;
        QVERIFY(dlg);
        auto *rebind = dlg->findChild<QPushButton *>(QStringLiteral("rebind:열기"));
        QVERIFY(rebind);
        // 재지정 opens a small window that shows the key pressed; Return and Esc are keys too
        // (they can be shortcuts): only 확인 / 취소 close it.
        auto capture = [&] {
            rebind->click();
            QDialog *cap = nullptr;
            for (int i = 0; i < 100 && !cap; ++i, QTest::qWait(10))
                for (QWidget *w : QApplication::topLevelWidgets())
                    if (w->objectName() == QLatin1String("keyCapture") && w->isVisible())
                        cap = qobject_cast<QDialog *>(w);
            return QPointer<QDialog>(cap);
        };
        QPointer<QDialog> cap = capture();
        QVERIFY(cap);
        QTest::keyClick(cap, Qt::Key_Escape);
        QVERIFY(cap && cap->isVisible());
        QCOMPARE(cap->findChild<QLabel *>(QStringLiteral("keyCaptureText"))->text(), QKeySequence(Qt::Key_Escape).toString(QKeySequence::NativeText));
        QTest::keyClick(cap, Qt::Key_D, Qt::ControlModifier); // ⌘D belongs to 복제: said so, in red
        QVERIFY(cap->findChild<QLabel *>(QStringLiteral("warning"))->text().contains(QStringLiteral("복제")));
        cap->findChild<QPushButton *>(QStringLiteral("keyCaptureCancel"))->click();
        QTRY_VERIFY(!cap);
        QCOMPARE(sc->keys(QStringLiteral("열기")), sc->defaults(QStringLiteral("열기"))); // unchanged
        QCOMPARE(sc->keys(QStringLiteral("복제")).size(), 1);
        cap = capture();
        QVERIFY(cap);
        QTest::keyClick(cap, Qt::Key_J, Qt::ControlModifier | Qt::ShiftModifier);
        QTest::keyClick(cap, Qt::Key_Return); // replaces ⇧⌘J in the box, …
        QTest::keyClick(cap, Qt::Key_J, Qt::ControlModifier | Qt::ShiftModifier); // … and the last key pressed counts
        QVERIFY(cap->isVisible());
        cap->findChild<QPushButton *>(QStringLiteral("keyCaptureOk"))->click();
        QTRY_VERIFY(!cap);
        QCOMPARE(sc->keys(QStringLiteral("열기")), QList<QKeySequence>{QKeySequence(QStringLiteral("Ctrl+Shift+J"))});
        QVERIFY(sc->isCustom(QStringLiteral("열기")));
        dlg->close();
        QTRY_VERIFY(!dlg);
        // Saved in config.toml (that the window's key then works: smoke reboundKeyWorksInTheWindow).
        auto saved = [] {
            QFile cfg(Settings::configPath());
            return cfg.open(QIODevice::ReadOnly) && QString::fromUtf8(cfg.readAll()).contains(QStringLiteral("\"열기\" = [\"Ctrl+Shift+J\"]"));
        };
        QTRY_VERIFY_WITH_TIMEOUT(saved(), kConfigWait);
        // A key taken by another action moves over; resetting gives the built-in keys back.
        QCOMPARE(sc->assign(QStringLiteral("열기"), QKeySequence(QStringLiteral("Ctrl+D"))), QStringList{QStringLiteral("복제")});
        QVERIFY(sc->keys(QStringLiteral("복제")).isEmpty());
        sc->reset(QStringLiteral("복제"));
        QCOMPARE(sc->keys(QStringLiteral("복제")), QList<QKeySequence>{QKeySequence(QStringLiteral("Ctrl+D"))});
        QVERIFY(sc->keys(QStringLiteral("열기")).isEmpty()); // ⌘D went back to 복제
        sc->reset(QStringLiteral("열기"));
        QCOMPARE(sc->keys(QStringLiteral("열기")), sc->defaults(QStringLiteral("열기"))); // ⌘↓, ⌘O
        QVERIFY(!sc->isCustom(QStringLiteral("열기")));
        // The page's 전부 제거 / 초기화 act on every shortcut.
        sc->clearAll();
        QVERIFY(sc->keys(QStringLiteral("열기")).isEmpty() && sc->keys(QStringLiteral("복제")).isEmpty());
        sc->resetAll();
        QCOMPARE(sc->keys(QStringLiteral("열기")), sc->defaults(QStringLiteral("열기")));
        QVERIFY(!sc->isCustom(QStringLiteral("복제")));
    }

    // The debug log (only started on the development machine): one file a day, a week kept; keys with
    // their modifiers, typing only counted (never its text), message boxes, Qt warnings. Last: once
    // started it stays on for the process.
    void debugLogRecordsKeysNotText()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto touch = [&](const QString &name) {
            QFile f(dir.filePath(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
        };
        const QString old = QStringLiteral("gifiles-%1.log").arg(QDate::currentDate().addDays(-8).toString(Qt::ISODate));
        const QString recent = QStringLiteral("gifiles-%1.log").arg(QDate::currentDate().addDays(-2).toString(Qt::ISODate));
        touch(old);
        touch(recent);
        touch(QStringLiteral("notes.txt"));
        QVERIFY(!Log::enabled());
        Log::write("test", QStringLiteral("not yet")); // off: nothing happens
        Log::start(dir.path());
        QVERIFY(Log::enabled());
        QVERIFY(!QFileInfo::exists(dir.filePath(old)));   // older than a week: gone
        QVERIFY(QFileInfo::exists(dir.filePath(recent))); // kept
        QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("notes.txt"))));

        QWidget host;
        auto *edit = new QLineEdit(&host);
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        edit->setFocus();
        QTRY_VERIFY(edit->hasFocus());
        // As the system delivers keys: a ShortcutOverride first, each key with its own timestamp
        // (QTest's carry none, and the log tells one key from its repeats by the timestamp).
        ulong stamp = 1000;
        auto press = [&](int key, Qt::KeyboardModifiers mods, const QString &text) {
            QKeyEvent over(QEvent::ShortcutOverride, key, mods, text);
            over.setTimestamp(++stamp);
            QApplication::sendEvent(edit, &over);
            QKeyEvent down(QEvent::KeyPress, key, mods, text);
            down.setTimestamp(stamp);
            QApplication::sendEvent(edit, &down);
        };
        for (const QChar c : QStringLiteral("secret"))
            press(Qt::Key_A + (c.unicode() - 'a'), Qt::NoModifier, QString(c));
        QCOMPARE(edit->text(), QStringLiteral("secret"));
        press(Qt::Key_A, Qt::ControlModifier, QString()); // a command key: recorded
        QCOMPARE(Log::recentKey(), QKeySequence(Qt::CTRL | Qt::Key_A).toString(QKeySequence::NativeText));
        QTest::qWait(1700); // the typing count is flushed after a pause
        // Rename editors disappear on commit/model changes before the 1.5 s flush. Both a
        // subsequent key and the timer must log the saved name without touching the dead object.
        edit->setObjectName(QStringLiteral("renameEdit"));
        press(Qt::Key_X, Qt::NoModifier, QStringLiteral("x"));
        delete edit;
        edit = new QLineEdit(&host);
        edit->setObjectName(QStringLiteral("replacement"));
        edit->show();
        edit->setFocus();
        QTRY_VERIFY(edit->hasFocus());
        press(Qt::Key_Z, Qt::NoModifier, QStringLiteral("z"));
        delete edit;
        QTest::qWait(1700);
        auto *box = new QMessageBox(QMessageBox::Information, QStringLiteral("제목"), QStringLiteral("본문"), QMessageBox::Ok, &host);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->show();
        box->close();
        qWarning("a warning for the log");
        Log::write("test", QStringLiteral("한글 줄"));

        QFile f(dir.filePath(QStringLiteral("gifiles-%1.log").arg(QDate::currentDate().toString(Qt::ISODate))));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(f.readAll());
        QVERIFY2(!text.contains(QStringLiteral("secret")), qPrintable(text)); // what was typed never is
        QVERIFY2(text.contains(QStringLiteral("[typing] 6 characters (QLineEdit)")), qPrintable(text));
        QVERIFY(text.contains(QStringLiteral("[typing] 1 characters (QLineEdit#renameEdit)")));
        QVERIFY(text.contains(QStringLiteral("[typing] 1 characters (QLineEdit#replacement)")));
        QVERIFY2(text.contains(QStringLiteral("[key] ") + Log::recentKey()), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral(" | 본문")) && text.contains(QStringLiteral("[dialog] ")), qPrintable(text)); // macOS boxes have no title
        QVERIFY(text.contains(QStringLiteral("[qt-warning] a warning for the log")));
        QVERIFY(text.contains(QStringLiteral("[test] 한글 줄")));
        QVERIFY(!text.contains(QStringLiteral("not yet")));
        QVERIFY(QRegularExpression(QStringLiteral("^\\d\\d:\\d\\d:\\d\\d\\.\\d{3} \\[")).match(text).hasMatch());
    }

};

QTEST_MAIN(Widgets)
#include "unit_widgets.moc"
