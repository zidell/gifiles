#include "Util.h"
#ifdef Q_OS_LINUX
#include "LinuxMounts.h"
#endif
#ifdef Q_OS_MACOS
#include "MacWindow.h"
#endif

#include <cmath>

#include <QDir>
#include <QFile>
#include <QFileIconProvider>
#include <vector>
#include <QHash>
#include <QKeySequence>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QStorageInfo>
#include <QUrl>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <sys/stat.h>
#endif

#ifdef Q_OS_MACOS
#include <sys/mount.h>
#endif

namespace util {

#ifdef Q_OS_LINUX
namespace {
const QList<LinuxMounts::Mount> &linuxMounts()
{
    // Re-read kernel metadata so a newly mounted share is protected immediately. Only
    // reparse when it changed; each thread owns its cache (callers include worker threads).
    thread_local QByteArray previous;
    thread_local QList<LinuxMounts::Mount> mounts;
    QFile file(QStringLiteral("/proc/self/mountinfo"));
    if (!file.open(QIODevice::ReadOnly))
        return mounts;
    const QByteArray data = file.readAll();
    if (data != previous) {
        mounts = LinuxMounts::parse(data);
        previous = data;
    }
    return mounts;
}
}
#endif

QString elapsedTime(qint64 milliseconds)
{
    const qint64 seconds = milliseconds / 1000;
    return QStringLiteral("%1:%2:%3").arg(seconds / 3600, 2, 10, QLatin1Char('0'))
        .arg(seconds / 60 % 60, 2, 10, QLatin1Char('0')).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

bool usesGenericFileIcon(const QString &path)
{
#ifdef Q_OS_MACOS
    // Use the kernel's cached mount table, never statfs(path) or QStorageInfo(path): a slow
    // or disconnected NFS/FUSE mount must not block the GUI just to decide which icon to use.
    const int count = getfsstat(nullptr, 0, MNT_NOWAIT);
    if (count < 0)
        return true;
    std::vector<struct statfs> mounts(count + 8);
    const int n = getfsstat(mounts.data(), int(mounts.size() * sizeof(struct statfs)), MNT_NOWAIT);
    if (n < 0)
        return true;
    qsizetype longest = -1;
    bool remote = false;
    for (int i = 0; i < n; ++i) {
        const QString root = QString::fromUtf8(mounts[i].f_mntonname);
        if (root.size() > longest && isInside(path, root)) {
            longest = root.size();
            remote = !(mounts[i].f_flags & MNT_LOCAL);
        }
    }
    return remote;
#elif defined(Q_OS_LINUX)
    const auto &mounts = linuxMounts();
    return mounts.isEmpty() || LinuxMounts::containing(mounts, path).remote;
#elif defined(Q_OS_WIN)
    const QString native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    if (native.startsWith(QLatin1String("\\\\")))
        return true; // UNC: don't ask the server for attributes just to draw/track a sidebar row
    const QString root = QDir::toNativeSeparators(QDir(path).rootPath());
    const UINT type = GetDriveTypeW(reinterpret_cast<LPCWSTR>(root.utf16()));
    return type == DRIVE_REMOTE || type == DRIVE_NO_ROOT_DIR;
#else
    Q_UNUSED(path);
    return false;
#endif
}

QList<Volume> userVolumes()
{
    QList<Volume> out;
#ifdef Q_OS_MACOS
    const int count = getfsstat(nullptr, 0, MNT_NOWAIT);
    if (count < 0)
        return out;
    std::vector<struct statfs> mounts(count + 8);
    const int n = getfsstat(mounts.data(), int(mounts.size() * sizeof(struct statfs)), MNT_NOWAIT);
    for (int i = 0; i < n; ++i) {
        const auto &m = mounts[i];
        if (m.f_flags & MNT_DONTBROWSE)
            continue;
        const QString root = QString::fromUtf8(m.f_mntonname);
        out << Volume{root, root == QLatin1String("/") ? Gifiles::tr("컴퓨터") : QFileInfo(root).fileName(),
                      qint64(m.f_bavail) * qint64(m.f_bsize), root != QLatin1String("/")};
    }
#elif defined(Q_OS_LINUX)
    const auto mounts = linuxMounts();
    for (const auto &mount : mounts) {
        if (mount.remote) {
            // Keep implementation mounts (document portal, AppImage, automount triggers)
            // out of the sidebar, and ignore mounts hidden by a later overmount.
            if (mount.type != "autofs" && mount.type != "fuse.portal" && mount.type != "fuse.dwarfs"
                && LinuxMounts::containing(mounts, mount.root).remote)
                out << Volume{mount.root, QFileInfo(mount.root).fileName(), -1};
        } else if (mount.root == QLatin1String("/") || mount.root.startsWith(QLatin1String("/media/"))
                   || mount.root.startsWith(QLatin1String("/run/media/")) || mount.root.startsWith(QLatin1String("/mnt/"))) {
            const QStorageInfo si(mount.root);
            if (si.rootPath() == mount.root && isUserVolume(si))
                out << Volume{si.rootPath(), si.displayName(), si.bytesAvailable(),
                              mount.root.startsWith(QLatin1String("/media/")) || mount.root.startsWith(QLatin1String("/run/media/"))};
        }
    }
#else
    for (const QStorageInfo &si : QStorageInfo::mountedVolumes())
        if (isUserVolume(si))
            out << Volume{si.rootPath(), si.displayName(), si.bytesAvailable(), canEject(si)};
#endif
    return out;
}

QString volumeRoot(const QString &path)
{
#ifdef Q_OS_MACOS
    QString root = QDir::rootPath();
    for (const Volume &v : userVolumes())
        if (v.root.size() > root.size() && isInside(path, v.root))
            root = v.root;
    return root;
#elif defined(Q_OS_LINUX)
    return LinuxMounts::containing(linuxMounts(), path).root;
#else
    return QStorageInfo(path).rootPath();
#endif
}

qint64 availableBytes(const QString &path)
{
#ifdef Q_OS_MACOS
    qsizetype longest = -1;
    qint64 available = -1;
    for (const Volume &v : userVolumes())
        if (v.root.size() > longest && isInside(path, v.root)) {
            longest = v.root.size();
            available = v.available;
        }
    return available;
#elif defined(Q_OS_LINUX)
    if (usesGenericFileIcon(path))
        return -1; // statfs on FUSE can wait for a network request (Drive quota, SSH disconnect).
    const QStorageInfo si(path);
    return si.isValid() ? si.bytesAvailable() : -1;
#else
    const QStorageInfo si(path);
    return si.isValid() ? si.bytesAvailable() : -1;
#endif
}

QIcon folderIcon(const QString &path)
{
    QFileIconProvider provider;
    if (usesGenericFileIcon(path))
        return provider.icon(QFileIconProvider::Folder); // no extra stat, even for an uncached path
    return provider.icon(QFileInfo(path));
}

QString humanSize(qint64 n)
{
    if (n < 1000)
        return Gifiles::tr("%1바이트").arg(n);
    static const char *units[] = {"KB", "MB", "GB", "TB", "PB"};
    // Shown with one decimal below 10, none above; the unit steps up when the rounded value reaches
    // 1000, so 999,999 bytes is "1.0 MB", not "1000 KB".
    const auto rounded = [](double v) { return v < 9.95 ? std::round(v * 10) / 10 : std::round(v); };
    double f = n / 1000.0;
    int i = 0;
    while (rounded(f) >= 1000 && i < 4) {
        f /= 1000;
        ++i;
    }
    const double r = rounded(f);
    return QStringLiteral("%1 %2").arg(QLocale().toString(r, 'f', r < 10 ? 1 : 0), units[i]);
}

QString humanDate(const QDateTime &t)
{
    if (!t.isValid())
        return QStringLiteral("--");
    return QStringLiteral("%1. %2. %3. %4").arg(t.date().year()).arg(t.date().month()).arg(t.date().day())
                                             .arg(t.toString(QStringLiteral("HH:mm")));
}

namespace {
enum Cat { File, Dir, Image, Text, Code, Audio, Video, Archive, Pdf, Exec, App };

const QHash<QString, Cat> &extMap()
{
    static const QHash<QString, Cat> m = [] {
        QHash<QString, Cat> h;
        auto reg = [&](Cat c, std::initializer_list<const char *> exts) {
            for (auto e : exts)
                h.insert(QString::fromLatin1(e), c);
        };
        reg(Image, {"png", "jpg", "jpeg", "gif", "bmp", "webp", "tif", "tiff", "heic", "heif", "svg", "ico", "icns", "avif"});
        reg(Text, {"txt", "md", "markdown", "rst", "log", "csv", "tsv", "rtf"});
        reg(Code, {"go", "py", "js", "mjs", "ts", "tsx", "jsx", "c", "h", "cpp", "hpp", "cc", "rs", "java", "kt",
                   "swift", "rb", "php", "sh", "zsh", "bash", "fish", "lua", "pl", "sql", "html", "htm", "css",
                   "scss", "json", "yaml", "yml", "toml", "xml", "ini", "conf", "cfg", "kdl", "vue", "svelte",
                   "dart", "ex", "exs", "cmake", "gradle", "m", "mm", "cs", "ps1"});
        reg(Audio, {"mp3", "wav", "flac", "aac", "m4a", "ogg", "opus", "aiff", "aif"});
        reg(Video, {"mp4", "mov", "mkv", "avi", "webm", "m4v", "wmv", "mpg", "mpeg"});
        reg(Archive, {"zip", "tar", "gz", "tgz", "bz2", "xz", "7z", "rar", "zst", "dmg", "pkg", "iso"});
        reg(Pdf, {"pdf"});
        reg(Exec, {"exe", "bat", "cmd", "msi", "com"});
        return h;
    }();
    return m;
}

Cat categoryOf(const QFileInfo &fi)
{
    if (fi.isDir())
        return isPackage(fi) ? App : Dir;
    auto it = extMap().constFind(fi.suffix().toLower());
    if (it != extMap().constEnd())
        return *it;
    if (fi.isExecutable())
        return Exec;
    return File;
}
} // namespace

QString kindOf(const QFileInfo &fi)
{
    const QString ext = fi.suffix().toUpper();
    switch (categoryOf(fi)) {
    case Dir: return Gifiles::tr("폴더");
    case App: return Gifiles::tr("응용 프로그램");
    case Image: return ext + Gifiles::tr(" 이미지");
    case Text: return Gifiles::tr("텍스트");
    case Code: return ext + Gifiles::tr(" 소스");
    case Audio: return ext + Gifiles::tr(" 오디오");
    case Video: return ext + Gifiles::tr(" 동영상");
    case Archive: return ext + Gifiles::tr(" 압축 파일");
    case Pdf: return Gifiles::tr("PDF 문서");
    case Exec: return Gifiles::tr("실행 파일");
    case File: break;
    }
    return ext.isEmpty() ? Gifiles::tr("문서") : ext + Gifiles::tr(" 파일");
}

void splitExt(const QString &name, QString *base, QString *ext)
{
    const int dot = name.lastIndexOf(QLatin1Char('.'));
    if (dot <= 0) {
        *base = name;
        ext->clear();
        return;
    }
    *base = name.left(dot);
    *ext = name.mid(dot);
}

bool exists(const QString &path)
{
    QFileInfo fi(path);
    return fi.exists() || fi.isSymLink();
}

QString uniqueCopyName(const QString &dir, const QString &name, bool forceCopy)
{
    if (!forceCopy && !exists(QDir(dir).filePath(name)))
        return name;
    QString base, ext;
    splitExt(name, &base, &ext);
    // "a 복사본 2" → "a", so repeated copies don't nest.
    static const QRegularExpression copySuffix(Gifiles::tr(" 복사본( \\d+)?$"));
    base.remove(copySuffix);
    for (int i = 1;; ++i) {
        QString cand = i == 1 ? base + Gifiles::tr(" 복사본") + ext
                              : Gifiles::tr("%1 복사본 %2%3").arg(base).arg(i).arg(ext);
        if (!exists(QDir(dir).filePath(cand)))
            return cand;
    }
}

QString uniquePlainName(const QString &dir, const QString &name)
{
    if (!exists(QDir(dir).filePath(name)))
        return name;
    QString base, ext;
    splitExt(name, &base, &ext);
    for (int i = 2;; ++i) {
        QString cand = QStringLiteral("%1 %2%3").arg(base).arg(i).arg(ext);
        if (!exists(QDir(dir).filePath(cand)))
            return cand;
    }
}

bool isUserVolume(const QStorageInfo &si)
{
    if (!si.isValid() || !si.isReady())
        return false;
    const QString root = si.rootPath();
#if defined(Q_OS_MACOS)
    // Finder's rule: every mount not flagged nobrowse (system volumes, Recovery, simulators are), so a share
    // mounted outside /Volumes (fuse-t, sshfs under ~/mnt) shows too. MNT_NOWAIT: a dead share never blocks.
    if (root == QLatin1String("/"))
        return true;
    struct statfs *mounts = nullptr;
    const int n = getmntinfo(&mounts, MNT_NOWAIT);
    for (int i = 0; i < n; ++i)
        if (root == QString::fromUtf8(mounts[i].f_mntonname))
            return !(mounts[i].f_flags & MNT_DONTBROWSE);
    return false;
#elif defined(Q_OS_WIN)
    return true;
#else
    return root == QLatin1String("/") || root.startsWith(QLatin1String("/media/")) ||
           root.startsWith(QLatin1String("/run/media/")) || root.startsWith(QLatin1String("/mnt/"));
#endif
}

bool isInside(const QString &child, const QString &parent)
{
    const QString c = QDir::cleanPath(child), p = QDir::cleanPath(parent);
    if (c == p)
        return true;
    return c.startsWith(p.endsWith(QLatin1Char('/')) ? p : p + QLatin1Char('/'));
}

QString remapPath(const QString &path, const QString &from, const QString &to)
{
    const QString p = QDir::cleanPath(QDir::fromNativeSeparators(path));
    const QString source = QDir::cleanPath(QDir::fromNativeSeparators(from));
    const QString target = QDir::cleanPath(QDir::fromNativeSeparators(to));
#ifdef Q_OS_WIN
    const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
    if (p.compare(source, cs) == 0)
        return target;
    const QString prefix = source.endsWith(QLatin1Char('/')) ? source : source + QLatin1Char('/');
    if (p.startsWith(prefix, cs))
        return target + QLatin1Char('/') + p.mid(prefix.size());
    return path;
}

QByteArray fileIdentity(const QString &path)
{
    const QString clean = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    if (usesGenericFileIcon(clean))
        return {};
#ifdef Q_OS_WIN
    const std::wstring native = QDir::toNativeSeparators(clean).toStdWString();
    const HANDLE h = CreateFileW(native.c_str(), FILE_READ_ATTRIBUTES,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return {};
    BY_HANDLE_FILE_INFORMATION info{};
    const bool ok = GetFileInformationByHandle(h, &info);
    CloseHandle(h);
    if (!ok)
        return {};
    QByteArray id;
    id.append(reinterpret_cast<const char *>(&info.dwVolumeSerialNumber), sizeof(info.dwVolumeSerialNumber));
    id.append(reinterpret_cast<const char *>(&info.nFileIndexHigh), sizeof(info.nFileIndexHigh));
    id.append(reinterpret_cast<const char *>(&info.nFileIndexLow), sizeof(info.nFileIndexLow));
    return id;
#else
    struct stat st {};
    if (::lstat(QFile::encodeName(clean).constData(), &st) != 0)
        return {};
    QByteArray id;
    id.append(reinterpret_cast<const char *>(&st.st_dev), sizeof(st.st_dev));
    id.append(reinterpret_cast<const char *>(&st.st_ino), sizeof(st.st_ino));
    return id;
#endif
}

int naturalCompare(QStringView a, QStringView b)
{
    qsizetype i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (a[i].isDigit() && b[j].isDigit()) {
            qsizetype ie = i, je = j;
            while (ie < a.size() && a[ie].isDigit())
                ++ie;
            while (je < b.size() && b[je].isDigit())
                ++je;
            QStringView na = a.sliced(i, ie - i), nb = b.sliced(j, je - j);
            while (na.size() > 1 && na.front() == u'0')
                na = na.sliced(1);
            while (nb.size() > 1 && nb.front() == u'0')
                nb = nb.sliced(1);
            if (na.size() != nb.size())
                return na.size() < nb.size() ? -1 : 1;
            if (const int c = na.compare(nb))
                return c;
            i = ie;
            j = je;
            continue;
        }
        const QChar ca = a[i].toCaseFolded(), cb = b[j].toCaseFolded();
        if (ca != cb)
            return ca < cb ? -1 : 1;
        ++i;
        ++j;
    }
    if (i < a.size() || j < b.size())
        return i < a.size() ? 1 : -1;
    return a.compare(b);
}

bool isPackage(const QFileInfo &fi)
{
#ifdef Q_OS_MACOS
    // Remote folders use lexical package suffixes; NSURL resource lookup can block on SSHFS.
    if (usesGenericFileIcon(fi.absoluteFilePath())) {
        static const QSet<QString> packages{QStringLiteral("app"), QStringLiteral("bundle"), QStringLiteral("framework"),
                                            QStringLiteral("plugin"), QStringLiteral("kext"), QStringLiteral("pkg"),
                                            QStringLiteral("rtfd"), QStringLiteral("photoslibrary")};
        return packages.contains(fi.suffix().toLower()) && fi.isDir();
    }
    return fi.isDir() && macIsPackage(fi.absoluteFilePath());
#else
    Q_UNUSED(fi);
    return false;
#endif
}

bool isHexColor(const QString &s)
{
    static const QRegularExpression re(QRegularExpression::anchoredPattern(QStringLiteral("#[0-9A-Fa-f]{6}"))); // "$" would let "\n" through
    return re.match(s).hasMatch();
}

QStringList extensionList(const QString &text)
{
    QStringList out;
    for (QString e : text.split(QRegularExpression(QStringLiteral("[,\\s]+")), Qt::SkipEmptyParts)) {
        while (e.startsWith(QLatin1Char('.')))
            e.remove(0, 1);
        if (!e.isEmpty() && !out.contains(e.toLower()))
            out << e.toLower();
    }
    return out;
}

QString validateName(const QString &name)
{
    if (name.trimmed().isEmpty())
        return Gifiles::tr("이름이 비어 있습니다.");
    if (name == QLatin1String(".") || name == QLatin1String(".."))
        return Gifiles::tr("사용할 수 없는 이름입니다.");
#ifdef Q_OS_WIN
    static const QString bad = QStringLiteral("\\/:*?\"<>|");
#else
    static const QString bad = QStringLiteral("/");
#endif
    for (QChar c : bad)
        if (name.contains(c))
            return Gifiles::tr("이름에 \"%1\" 문자를 쓸 수 없습니다.").arg(bad);
    return {};
}

QString displayName(const QString &path)
{
    QFileInfo fi(path);
    QString n = fi.fileName();
    if (!n.isEmpty())
        return n;
    QStorageInfo si(path);
    if (si.isValid() && !si.displayName().isEmpty() && si.rootPath() == QDir::cleanPath(path))
        return si.displayName();
    return QDir::toNativeSeparators(path);
}

QString nativeShortcutText(const QString &portable)
{
    return QKeySequence(portable).toString(QKeySequence::NativeText);
}

Command revealCommand(const QString &path)
{
    const QFileInfo fi(path);
    const QString abs = fi.absoluteFilePath();
#if defined(Q_OS_MACOS)
    return fi.isDir() ? Command{QStringLiteral("open"), {abs}} : Command{QStringLiteral("open"), {QStringLiteral("-R"), abs}};
#elif defined(Q_OS_WIN)
    const QString target = QDir::toNativeSeparators(abs);
    return {QStringLiteral("explorer.exe"), {fi.isDir() ? target : QStringLiteral("/select,") + target}};
#else
    // dbus-send splits array items at commas.
    const QString url = QUrl::fromLocalFile(abs).toString(QUrl::FullyEncoded).replace(QLatin1Char(','), QLatin1String("%2C"));
    return {QStringLiteral("dbus-send"),
            {QStringLiteral("--session"), QStringLiteral("--print-reply"), QStringLiteral("--dest=org.freedesktop.FileManager1"),
             QStringLiteral("--type=method_call"), QStringLiteral("/org/freedesktop/FileManager1"),
             fi.isDir() ? QStringLiteral("org.freedesktop.FileManager1.ShowFolders") : QStringLiteral("org.freedesktop.FileManager1.ShowItems"),
             QStringLiteral("array:string:") + url, QStringLiteral("string:")}};
#endif
}

bool canEject(const QStorageInfo &si)
{
    const QString root = si.rootPath();
#if defined(Q_OS_MACOS)
    // A drive or share the user mounted: what 위치 lists but the system drive, and any image in /Volumes
    // (a nobrowse one too, though 위치 doesn't list it).
    return si.isValid() && si.isReady() && root != QLatin1String("/") &&
           (root.startsWith(QLatin1String("/Volumes/")) || isUserVolume(si));
#elif defined(Q_OS_WIN)
    if (!isUserVolume(si))
        return false;
    const UINT type = GetDriveTypeW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(root).utf16()));
    return type == DRIVE_REMOVABLE || type == DRIVE_CDROM || type == DRIVE_REMOTE;
#else
    return isUserVolume(si) && (root.startsWith(QLatin1String("/media/")) || root.startsWith(QLatin1String("/run/media/")));
#endif
}

QString ejectTarget(const QList<Volume> &volumes, const QString &sidebarPlace, const QStringList &selected,
                    const QString &folder)
{
    auto driveAt = [&volumes](const QString &path) {
        if (path.isEmpty())
            return QString();
        for (const Volume &v : volumes)
            if (v.ejectable && QDir::cleanPath(path) == QDir::cleanPath(v.root))
                return v.root;
        return QString();
    };
    if (const QString root = driveAt(sidebarPlace); !root.isEmpty())
        return root;
    if (selected.size() == 1)
        if (const QString root = driveAt(selected.constFirst()); !root.isEmpty())
            return root;
    QString best;
    for (const Volume &v : volumes)
        if (v.ejectable && v.root.size() > best.size() && isInside(folder, v.root))
            best = v.root;
    return best;
}

Command ejectCommand(const QStorageInfo &si)
{
    const QString root = si.rootPath();
#if defined(Q_OS_MACOS)
    // diskutil eject needs a disk; a network share is only unmounted.
    static const QStringList network = {QStringLiteral("smbfs"), QStringLiteral("afpfs"), QStringLiteral("nfs"),
                                        QStringLiteral("webdav"), QStringLiteral("ftp")};
    const bool share = network.contains(QString::fromLatin1(si.fileSystemType()));
    return {QStringLiteral("/usr/sbin/diskutil"), {share ? QStringLiteral("unmount") : QStringLiteral("eject"), root}};
#elif defined(Q_OS_WIN)
    const QString drive = QDir::toNativeSeparators(root).left(2); // "E:"
    if (GetDriveTypeW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(root).utf16())) == DRIVE_REMOTE)
        return {QStringLiteral("net.exe"), {QStringLiteral("use"), drive, QStringLiteral("/delete"), QStringLiteral("/y")}};
    // Explorer's own Eject verb (it gives no exit code: the caller checks that the drive went away).
    return {QStringLiteral("powershell.exe"),
            {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-Command"),
             QStringLiteral("(New-Object -ComObject Shell.Application).Namespace(17).ParseName('%1').InvokeVerb('Eject')").arg(drive)}};
#else
    return {QStringLiteral("/bin/sh"),
            {QStringLiteral("-c"), QStringLiteral("gio mount -e \"$1\" || umount \"$1\""), QStringLiteral("sh"), root}};
#endif
}

QString revealActionId()
{
#if defined(Q_OS_MACOS)
    return QString::fromUtf8(QT_TRANSLATE_NOOP("Gifiles", "Finder에서 열기"));
#elif defined(Q_OS_WIN)
    return QString::fromUtf8(QT_TRANSLATE_NOOP("Gifiles", "탐색기에서 열기"));
#else
    return QString::fromUtf8(QT_TRANSLATE_NOOP("Gifiles", "파일 관리자에서 열기"));
#endif
}

QString revealActionText()
{
    return Gifiles::tr(revealActionId().toUtf8().constData());
}

QString revealShowText()
{
#if defined(Q_OS_MACOS)
    return Gifiles::tr("Finder에서 보기");
#elif defined(Q_OS_WIN)
    return Gifiles::tr("탐색기에서 보기");
#else
    return Gifiles::tr("파일 관리자에서 보기");
#endif
}

} // namespace util
