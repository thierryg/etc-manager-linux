#include "core/PathPolicy.h"

#include "core/TreeScanner.h"

#include <QCryptographicHash>
#include <QFileInfo>
#include <QRegularExpression>

namespace etcmgr {
namespace {

/// True when `path` is `parent` or is located inside.
bool isInside(const QString& path, const QString& parent)
{
    return path == parent || path.startsWith(parent + QLatin1Char('/'));
}

} // namespace

Result<QString> PathPolicy::validate(const QString& path, const QList<Directory>& existing,
                                     const ServiceLayout& layout)
{
    const QFileInfo info(path);
    if (!info.isAbsolute()) {
        return fail(ErrorCode::InvalidArgument, QStringLiteral("Enter an absolute path."));
    }
    const QString canonical = info.canonicalFilePath();
    if (canonical.isEmpty() || !info.isDir()) {
        return fail(ErrorCode::NotFound, QStringLiteral("%1 is not a directory.").arg(path));
    }
    if (canonical == QLatin1String("/")) {
        return fail(ErrorCode::InvalidArgument,
                    QStringLiteral("The whole file system cannot be monitored. Choose a smaller "
                                   "directory."));
    }
    for (const auto* system : {"/proc", "/sys", "/dev", "/run"}) {
        if (isInside(canonical, QLatin1String(system))) {
            return fail(
                ErrorCode::InvalidArgument,
                QStringLiteral("%1 is managed by the kernel and has no history.").arg(canonical));
        }
    }
    // Recording a change would modify the directory again, without end.
    const QString state = QFileInfo(layout.stateDirectory).canonicalFilePath();
    if (!state.isEmpty() && (isInside(state, canonical) || isInside(canonical, state))) {
        return fail(ErrorCode::InvalidArgument,
                    QStringLiteral("%1 contains the data of Etc Manager.").arg(canonical));
    }
    for (const auto& directory : existing) {
        if (isInside(canonical, directory.path) || isInside(directory.path, canonical)) {
            return fail(ErrorCode::Conflict,
                        QStringLiteral("%1 overlaps %2, which is already monitored.")
                            .arg(canonical, directory.path));
        }
    }
    if (TreeScanner::countEntries(canonical, kMaximumEntries) > kMaximumEntries) {
        return fail(ErrorCode::InvalidArgument,
                    QStringLiteral("%1 contains more than %2 files. Choose a smaller directory.")
                        .arg(canonical)
                        .arg(kMaximumEntries));
    }
    return canonical;
}

QString PathPolicy::identifier(const QString& canonicalPath)
{
    static const QRegularExpression separators(QStringLiteral("[^A-Za-z0-9]+"));
    QString name = canonicalPath.toLower().replace(separators, QStringLiteral("-")).mid(1).left(40);
    if (canonicalPath == QLatin1String("/etc")) {
        return name;
    }
    const auto digest =
        QCryptographicHash::hash(canonicalPath.toUtf8(), QCryptographicHash::Sha256).toHex();
    return name + QLatin1Char('-') + QString::fromLatin1(digest.left(6));
}

bool PathPolicy::isPublicDirectory(const QString& path)
{
    if (!QFileInfo(path).permission(QFile::ReadOther)) {
        return false;
    }
    for (QString current = path; !current.isEmpty();
         current = current.section(QLatin1Char('/'), 0, -2)) {
        if (!QFileInfo(current).permission(QFile::ExeOther)) {
            return false;
        }
    }
    return true;
}

} // namespace etcmgr
