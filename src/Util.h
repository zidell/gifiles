#pragma once

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QIcon>
#include <QString>
#include <QStringList>

// Translation context for all user-facing text: Gifiles::tr("한국어 원문"). Korean is the source
// language; i18n/gifiles_{en,ja,zh_CN}.ts hold the translations (scripts/i18n.sh).
struct Gifiles {
    Q_DECLARE_TR_FUNCTIONS(Gifiles)
};

class QStorageInfo;

namespace util {

// Finder-style decimal sizes: "12 KB", "1.2 MB".
QString humanSize(qint64 bytes);
// "오늘 15:04", "어제 15:04", "9월 30일 15:04", "2025. 9. 30."
QString humanDate(const QDateTime &t);
// Korean kind label, e.g. "PNG 이미지", "폴더".
QString kindOf(const QFileInfo &fi);

// Split "a.tar.gz" -> ("a.tar", ".gz"); dotfiles have no extension.
void splitExt(const QString &name, QString *base, QString *ext);
// Free name in dir: "name" or Finder-style "name 복사본", "name 복사본 2"... (forceCopy: never the plain name)
QString uniqueCopyName(const QString &dir, const QString &name, bool forceCopy);
// "name", "name 2", "name 3"...
QString uniquePlainName(const QString &dir, const QString &name);

// macOS/Linux remote mounts use generic icons: native icon lookup performs synchronous network I/O.
bool usesGenericFileIcon(const QString &path);
// Kernel mount metadata on macOS/Linux: remote volumes never require filesystem probes.
// ejectable: the sidebar's ⏏ and ⌘E offer 추출 (what canEject says, decided from the mount table
// alone so that listing never waits on a slow share).
struct Volume { QString root; QString label; qint64 available = -1; bool ejectable = false; };
QList<Volume> userVolumes();
QString volumeRoot(const QString &path);
qint64 availableBytes(const QString &path);
QIcon folderIcon(const QString &path);
QString elapsedTime(qint64 milliseconds);

bool isInside(const QString &child, const QString &parent);
// Rewrites `from` itself and anything below it to the same place below `to`.
// Used by saved sidebar paths when a file operation moves or renames their target.
QString remapPath(const QString &path, const QString &from, const QString &to);
// Stable for the lifetime of a local filesystem object across a rename/move. Empty for a
// missing path or a remote/FUSE path (sidebar tracking must never block on those mounts).
QByteArray fileIdentity(const QString &path);
// A drive the user would pick (the sidebar's 위치, the folder tree's drive list): no system mounts.
bool isUserVolume(const QStorageInfo &si);
bool exists(const QString &path); // does not follow symlinks
// Directories that should open with the system instead of being browsed (macOS bundles).
bool isPackage(const QFileInfo &fi);
// Natural order by hand (FileProxy in the C/POSIX locale, where QCollator ignores numeric mode, e.g.
// Linux sessions with LANG=C.UTF-8; the folder tree): digit runs compare by value, the rest
// case-insensitively.
int naturalCompare(QStringView a, QStringView b);
bool isHexColor(const QString &s);                // "#RRGGBB"
QStringList extensionList(const QString &text);    // "ZIP, .7z tar" -> {"zip", "7z", "tar"}
QString validateName(const QString &name); // empty if OK, otherwise an error message
QString displayName(const QString &path);  // last path component, or the volume/root label
QString nativeShortcutText(const QString &portable);

// Showing an item in the system file manager (Finder, Explorer, the Linux desktop's own via the
// freedesktop FileManager1 D-Bus interface): a folder opens as itself, a file opens its folder
// with the file selected.
struct Command {
    QString program;
    QStringList args;
};
Command revealCommand(const QString &path);
QString revealActionText(); // "Finder에서 열기", "탐색기에서 열기", "파일 관리자에서 열기" (translated)
QString revealActionId();   // the same, untranslated: the menu action's id (Shortcuts, config.toml)
QString revealShowText();   // "Finder에서 보기", ... for a button that shows one file

// 추출 (Finder's Eject) of a drive in the sidebar's 위치: removable, external, network and disk-image
// volumes; never the system drive or a fixed disk (Windows). The command ejects (or, for a network
// share, unmounts) it; it exits non-zero when that fails (e.g. a program still uses the drive).
bool canEject(const QStorageInfo &si);
// Finder's ⌘E: the drive picked in the sidebar (`sidebarPlace`, empty unless the sidebar has the
// keyboard), else the one drive selected in the list, else the drive of `folder`. Only ejectable
// volumes; empty when there is none.
QString ejectTarget(const QList<Volume> &volumes, const QString &sidebarPlace, const QStringList &selected,
                    const QString &folder);
Command ejectCommand(const QStorageInfo &si);

} // namespace util
