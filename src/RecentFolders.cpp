#include "RecentFolders.h"

#include "FileOps.h"
#include "Settings.h"
#include "Sidebar.h"
#include "Util.h"

#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QTimer>

namespace {
const QString kKey = QStringLiteral("recent/folders");

QString folderIdentity(const QString &path)
{
    const QString absolute = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    // Never resolve/stat an SSH mount just to update the sidebar. Work already happened there.
    QString identity = absolute;
    if (!util::usesGenericFileIcon(absolute)) {
        const QString canonical = QFileInfo(absolute).canonicalFilePath();
        if (!canonical.isEmpty())
            identity = canonical;
    }
#ifdef Q_OS_WIN
    identity = identity.toCaseFolded();
#endif
    return identity.normalized(QString::NormalizationForm_C);
}

QString parentOf(const QString &path)
{
    return QFileInfo(QDir::cleanPath(path)).absolutePath();
}
} // namespace

RecentFolders *RecentFolders::instance()
{
    static RecentFolders *r = new RecentFolders;
    return r;
}

RecentFolders::RecentFolders()
{
    m_watcher = new QFileSystemWatcher(this);
    m_watchDebounce = new QTimer(this);
    m_watchDebounce->setSingleShot(true);
    m_watchDebounce->setInterval(150);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, m_watchDebounce, qOverload<>(&QTimer::start));
    connect(m_watchDebounce, &QTimer::timeout, this, &RecentFolders::reconcileTracking);
    connect(Settings::instance(), &Settings::changed, this, [this](const QString &key) {
        if (key.isEmpty() || key == QLatin1String(Settings::Favorites)) {
            refreshTracking();
            emit changed();
        } else if (key == QLatin1String(Settings::RecentFoldersCount)) {
            emit changed();
        }
    });
    QTimer::singleShot(0, this, &RecentFolders::refreshTracking);
}

QStringList RecentFolders::stored() const
{
    const QStringList saved = QSettings().value(kKey).toStringList();
    QStringList unique;
    QSet<QString> seen;
    for (const QString &path : saved) {
        if (path.isEmpty())
            continue;
        const QString id = folderIdentity(path);
        if (!seen.contains(id)) {
            seen.insert(id);
            unique << QDir::cleanPath(QFileInfo(path).absoluteFilePath());
        }
    }
    // Migrate old alias duplicates while preserving the most recent display path/order.
    unique = unique.mid(0, kKept);
    if (unique != saved)
        QSettings().setValue(kKey, unique);
    return unique;
}

void RecentFolders::store(const QStringList &list)
{
    QSettings().setValue(kKey, list.mid(0, kKept));
    refreshTracking();
    emit changed();
}

void RecentFolders::replacePath(const QString &from, const QString &to)
{
    QStringList list = stored(), mapped;
    for (const QString &path : std::as_const(list)) {
        const QString next = util::remapPath(path, from, to);
        const QString id = folderIdentity(next);
        if (std::none_of(mapped.cbegin(), mapped.cend(), [&](const QString &p) { return folderIdentity(p) == id; }))
            mapped << next;
    }
    if (mapped != list)
        store(mapped);
}

void RecentFolders::reflectRecord(const UndoRecord &record, bool inverse)
{
    auto reflect = [this](const Step &step, bool backwards) {
        if (step.kind == Step::Move)
            replacePath(backwards ? step.to : step.from, backwards ? step.from : step.to);
    };
    if (inverse)
        for (auto it = record.steps.crbegin(); it != record.steps.crend(); ++it)
            reflect(*it, true);
    else
        for (const Step &step : record.steps)
            reflect(step, false);
    // Trash/create undo can make a saved path disappear or come back without changing its string.
    refreshTracking();
    emit changed();
}

void RecentFolders::refreshTracking()
{
    QStringList saved = stored();
    saved << Settings::instance()->value(Settings::Favorites).toStringList();
    QSet<QString> wanted, watchedParents;
    for (const QString &raw : std::as_const(saved)) {
        QString path = QDir::cleanPath(QFileInfo(raw).absoluteFilePath());
        if (path.isEmpty() || util::usesGenericFileIcon(path))
            continue;
        while (!path.isEmpty()) {
            wanted.insert(path);
            const QString parent = QFileInfo(path).absolutePath();
            if (parent == path)
                break;
            if (QFileInfo(parent).isDir())
                watchedParents.insert(parent);
            path = parent;
        }
    }
    QHash<QString, QByteArray> next;
    for (const QString &path : std::as_const(wanted)) {
        const QByteArray id = util::fileIdentity(path);
        if (!id.isEmpty())
            next.insert(path, id);
        else if (m_tracked.contains(path))
            next.insert(path, m_tracked.value(path)); // keep the identity long enough to see a rename
    }
    m_tracked = next;
    const QStringList old = m_watcher->directories();
    if (!old.isEmpty())
        m_watcher->removePaths(old);
    const QStringList parents = watchedParents.values();
    if (!parents.isEmpty())
        m_watcher->addPaths(parents);
}

void RecentFolders::reconcileTracking()
{
    QStringList missing;
    for (auto it = m_tracked.cbegin(); it != m_tracked.cend(); ++it)
        if (!util::exists(it.key()))
            missing << it.key();
    std::sort(missing.begin(), missing.end(), [](const QString &a, const QString &b) { return a.size() < b.size(); });
    for (const QString &old : std::as_const(missing)) {
        const QString parent = QFileInfo(old).absolutePath();
        if (!QFileInfo(parent).isDir())
            continue;
        const QByteArray wanted = m_tracked.value(old);
        const QFileInfoList entries = QDir(parent).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
        for (const QFileInfo &entry : entries) {
            const QString path = entry.absoluteFilePath();
            if (util::fileIdentity(path) == wanted) {
                Sidebar::replacePath(old, path);
                replacePath(old, path);
                QTimer::singleShot(0, this, &RecentFolders::reconcileTracking);
                return; // settings signals rebuilt the tracked set; continue from that snapshot
            }
        }
    }
    refreshTracking();
    emit changed(); // deleted paths disappear; a recreated path comes back
}

void RecentFolders::noteAll(const QStringList &folders)
{
    // The last one noted is the newest (a move: the source, then the destination on top).
    QStringList list = stored();
    const QStringList before = list;
    for (const QString &raw : folders) {
        if (raw.isEmpty())
            continue;
        const QString folder = QDir::cleanPath(QFileInfo(raw).absoluteFilePath());
        if (!util::usesGenericFileIcon(folder) && !QFileInfo(folder).isDir())
            continue;
        const QString id = folderIdentity(folder);
        list.removeIf([&](const QString &other) { return folderIdentity(other) == id; });
        list.prepend(folder);
    }
    if (list != before)
        store(list);
}

void RecentFolders::note(const QString &folder)
{
    noteAll({folder});
}

void RecentFolders::noteRecord(const UndoRecord &rec)
{
    QStringList folders;
    for (const Step &s : rec.steps) {
        switch (s.kind) {
        case Step::Move: // moved out of one folder into another (a rename: the same folder)
            folders << parentOf(s.from) << parentOf(s.to);
            break;
        case Step::Trash: // deleted from where it was
            folders << parentOf(s.from);
            break;
        case Step::Copy: // the copy is the work; the source was only read
        case Step::Create:
        case Step::Mkdir:
        case Step::Extract:
            folders << parentOf(s.to);
            break;
        }
    }
    noteAll(folders);
}

bool RecentFolders::isNavigationCommand(const QString &line)
{
    const QString first = line.trimmed().section(QRegularExpression(QStringLiteral("[\\s;|&]")), 0, 0).toLower();
    static const QSet<QString> looking = {
        QStringLiteral("cd"),  QStringLiteral("pushd"), QStringLiteral("popd"),         QStringLiteral("ls"),
        QStringLiteral("ll"),  QStringLiteral("la"),    QStringLiteral("l"),            QStringLiteral("dir"),
        QStringLiteral("pwd"), QStringLiteral("clear"), QStringLiteral("cls"),          QStringLiteral("exit"),
        QStringLiteral("z"),   QStringLiteral("set-location"), QStringLiteral("sl"),    QStringLiteral("get-childitem"),
        QStringLiteral("gci"), QStringLiteral("get-location"), QStringLiteral("gl"),    QStringLiteral("clear-host"),
    };
    return first.isEmpty() || looking.contains(first);
}

void RecentFolders::noteCommand(const QString &folder, const QString &line)
{
    if (!line.isEmpty() && isNavigationCommand(line))
        return;
    note(folder);
}

void RecentFolders::remove(const QString &folder)
{
    QStringList list = stored();
    const QString id = folderIdentity(folder);
    if (list.removeIf([&](const QString &other) { return folderIdentity(other) == id; }))
        store(list);
}

void RecentFolders::clear()
{
    if (!stored().isEmpty())
        store({});
}

QStringList RecentFolders::folders() const
{
    const int count = qBound(0, Settings::instance()->value(Settings::RecentFoldersCount).toInt(), kKept);
    QStringList out;
    for (const QString &f : stored()) {
        if (out.size() >= count)
            break;
        if (util::usesGenericFileIcon(f) || QFileInfo(f).isDir())
            out << f;
    }
    return out;
}
