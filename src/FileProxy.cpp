#include "FileProxy.h"

#include <QGuiApplication>
#include "Settings.h"
#include "Util.h"

#include <QMimeData>
#include <QSet>

FileProxy::FileProxy(QFileSystemModel *fs, QObject *parent) : QSortFilterProxyModel(parent), m_fs(fs)
{
    m_collator.setNumericMode(true);
    m_collator.setCaseSensitivity(Qt::CaseInsensitive);
    setSourceModel(fs);
    setDynamicSortFilter(true);
    setSortCaseSensitivity(Qt::CaseInsensitive);
    connect(fs, &QAbstractItemModel::rowsRemoved, this, [this] {
        m_trashedRows.removeIf([](auto it) { return !it.value().isValid(); });
    });
}

QString FileProxy::filePath(const QModelIndex &idx) const
{
    return idx.isValid() ? m_fs->filePath(mapToSource(idx)) : QString();
}

bool FileProxy::isDir(const QModelIndex &idx) const
{
    return idx.isValid() && m_fs->isDir(mapToSource(idx));
}

QModelIndex FileProxy::indexForPath(const QString &path) const
{
    return mapFromSource(m_fs->index(path));
}

void FileProxy::refilter(const std::function<void()> &change)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    change();
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    change();
    invalidateRowsFilter();
#endif
}

void FileProxy::setSearchRoot(const QString &path)
{
    const QPersistentModelIndex root(m_fs->index(path));
    if (m_search.isEmpty())
        m_searchRoot = root;
    else
        refilter([&] { m_searchRoot = root; });
}

void FileProxy::setSearch(const QString &text)
{
    if (text == m_search)
        return;
    refilter([&] { m_search = text; });
}

QModelIndex FileProxy::cachedDirectory(const QString &path) const
{
    // QFileSystemModel::index(path) can stat a missing entry. Walk loaded rows only.
    QModelIndex parent = m_fs->index(0, 0);
    if (m_fs->filePath(parent) != QLatin1String("/"))
        return {};
    for (const QString &part : path.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        QModelIndex child;
        for (int row = 0; row < m_fs->rowCount(parent); ++row) {
            const auto index = m_fs->index(row, 0, parent);
            if (m_fs->fileName(index) == part) {
                child = index;
                break;
            }
        }
        if (!child.isValid())
            return {};
        parent = child;
    }
    return parent;
}

void FileProxy::reflectRemoteTrash(const QStringList &trashed, const QStringList &created)
{
    if (trashed.isEmpty() && (created.isEmpty() || m_trashedRows.isEmpty()))
        return;
    auto hidden = m_trashedRows;
    QHash<QString, QSet<QString>> byDirectory;
    for (const QString &path : trashed) {
        const QFileInfo item(path);
        byDirectory[item.absolutePath()].insert(item.fileName());
    }
    for (auto it = byDirectory.cbegin(); it != byDirectory.cend(); ++it) {
        const QModelIndex parent = cachedDirectory(it.key());
        if (!parent.isValid())
            continue;
        for (int row = 0; row < m_fs->rowCount(parent); ++row) {
            const auto index = m_fs->index(row, 0, parent);
            if (it.value().contains(m_fs->fileName(index)))
                hidden.insert(m_fs->filePath(index), index);
        }
    }
    for (const QString &path : created)
        hidden.remove(path);
    if (hidden != m_trashedRows)
        refilter([&] { m_trashedRows.swap(hidden); });
}

bool FileProxy::filterAcceptsRow(int row, const QModelIndex &sourceParent) const
{
    if (!m_trashedRows.isEmpty()) {
        const auto index = m_fs->index(row, 0, sourceParent);
        const auto hidden = m_trashedRows.constFind(m_fs->filePath(index));
        if (hidden != m_trashedRows.cend() && hidden.value() == index)
            return false;
    }
    if (m_search.isEmpty() || sourceParent != m_searchRoot)
        return true;
    const QString name = m_fs->fileName(m_fs->index(row, 0, sourceParent));
    return name.contains(m_search, Qt::CaseInsensitive);
}

bool FileProxy::lessThan(const QModelIndex &l, const QModelIndex &r) const
{
    const bool ld = m_fs->isDir(l), rd = m_fs->isDir(r);
    if (ld != rd && Settings::instance()->flag(Settings::FoldersFirst)) // whichever direction we sort in
        return sortOrder() == Qt::AscendingOrder ? ld : rd;
    int c = 0;
    switch (l.column()) {
    case ColSize:
        if (!ld)
            c = m_fs->size(l) < m_fs->size(r) ? -1 : m_fs->size(l) > m_fs->size(r) ? 1 : 0;
        break;
    case ColKind:
        c = m_collator.compare(util::kindOf(m_fs->fileInfo(l)), util::kindOf(m_fs->fileInfo(r)));
        break;
    case ColDate: {
        const QDateTime a = m_fs->lastModified(l), b = m_fs->lastModified(r);
        c = a < b ? -1 : a > b ? 1 : 0;
        break;
    }
    default:
        break;
    }
    if (c == 0)
        c = m_collator.locale().language() == QLocale::C ? util::naturalCompare(m_fs->fileName(l), m_fs->fileName(r))
                                                         : m_collator.compare(m_fs->fileName(l), m_fs->fileName(r));
    return c < 0;
}

QVariant FileProxy::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return {};
    const int col = index.column();
    if (role == Qt::DisplayRole && col != ColName) {
        const QModelIndex src = mapToSource(index);
        switch (col) {
        case ColSize:
            return m_fs->isDir(src) ? QStringLiteral("--") : util::humanSize(m_fs->size(src));
        case ColKind:
            return util::kindOf(m_fs->fileInfo(src));
        case ColDate:
            return util::humanDate(m_fs->lastModified(src));
        }
    }
    if (role == Qt::TextAlignmentRole && col == ColSize)
        return QVariant::fromValue(Qt::AlignRight | Qt::AlignVCenter);
    if (role == Qt::ToolTipRole && col == ColName)
        return QDir::toNativeSeparators(filePath(index));
    return QSortFilterProxyModel::data(index, role);
}

// App bundles and other packages are opened, not browsed: no disclosure chevron, no column.
bool FileProxy::hasChildren(const QModelIndex &parent) const
{
    if (parent.isValid() && util::isPackage(m_fs->fileInfo(mapToSource(parent))))
        return false;
    return QSortFilterProxyModel::hasChildren(parent);
}

bool FileProxy::canFetchMore(const QModelIndex &parent) const
{
    if (parent.isValid() && util::isPackage(m_fs->fileInfo(mapToSource(parent))))
        return false;
    return QSortFilterProxyModel::canFetchMore(parent);
}

Qt::ItemFlags FileProxy::flags(const QModelIndex &index) const
{
    Qt::ItemFlags f = QSortFilterProxyModel::flags(index);
    // QFileSystemModel only marks items editable after it has read their permissions in the
    // background, so a rename right after opening a folder would be ignored. Always allow it;
    // FileOps::rename reports permission errors.
    if (index.isValid() && index.column() == ColName)
        f |= Qt::ItemIsEditable;
    return f;
}

QVariant FileProxy::headerData(int section, Qt::Orientation o, int role) const
{
    if (o == Qt::Horizontal && role == Qt::DisplayRole) {
        switch (section) {
        case ColName: return Gifiles::tr("이름");
        case ColSize: return Gifiles::tr("크기");
        case ColKind: return Gifiles::tr("종류");
        case ColDate: return Gifiles::tr("수정일");
        }
    }
    if (o == Qt::Horizontal && role == Qt::TextAlignmentRole)
        return QVariant::fromValue((section == ColSize ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    return QSortFilterProxyModel::headerData(section, o, role);
}

QString FileProxy::dropTarget(const QModelIndex &parent) const
{
    if (!parent.isValid())
        return {};
    const QModelIndex src = mapToSource(parent);
    if (!m_fs->isDir(src) || util::isPackage(m_fs->fileInfo(src)))
        return {};
    return m_fs->filePath(src);
}

bool FileProxy::canDropMimeData(const QMimeData *data, Qt::DropAction, int, int, const QModelIndex &parent) const
{
    if (!data->hasUrls() || dropTarget(parent).isEmpty())
        return false;
    const QString target = dropTarget(parent);
    for (const QUrl &u : data->urls()) {
        if (!u.isLocalFile())
            return false;
        // Can't drop a folder into itself or onto itself.
        if (util::isInside(target, u.toLocalFile()))
            return false;
    }
    return true;
}

bool FileProxy::dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
                             const QModelIndex &parent)
{
    if (!canDropMimeData(data, action, row, column, parent))
        return false;
    emit dropRequested(data->urls(), dropTarget(parent), action, QGuiApplication::queryKeyboardModifiers());
    // Returning false keeps the source view from trying to remove the dragged rows itself.
    return false;
}
