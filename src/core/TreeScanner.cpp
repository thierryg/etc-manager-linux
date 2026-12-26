#include "core/TreeScanner.h"

#include <QFile>

#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include <sys/stat.h>

namespace etcmgr {
namespace {

namespace fs = std::filesystem;

/// Calls `visit(relative path, stat)` for each entry. The function returns
/// false to stop. Entries that disappear during the scan are skipped: only an
/// unreadable root is an error.
template <typename Visitor> std::error_code walk(const QString& root, Visitor visit)
{
    const std::string base = QFile::encodeName(root).toStdString();
    std::vector<std::string> pending{std::string()};
    while (!pending.empty()) {
        const std::string parent = std::move(pending.back());
        pending.pop_back();
        std::error_code error;
        fs::directory_iterator it(parent.empty() ? base : base + '/' + parent, error);
        if (error && parent.empty()) {
            return error;
        }
        for (const fs::directory_iterator end; !error && it != end; it.increment(error)) {
            const std::string name = it->path().filename().string();
            const std::string relative = parent.empty() ? name : parent + '/' + name;
            struct stat info
            {
            };
            if (name == ".git" || ::lstat((base + '/' + relative).c_str(), &info) != 0) {
                continue;
            }
            // A name that is not valid UTF-8 cannot be represented reliably.
            const QString path = QString::fromStdString(relative);
            if (path.contains(QChar::ReplacementCharacter)) {
                continue;
            }
            if (!visit(path, info)) {
                return {};
            }
            if (S_ISDIR(info.st_mode)) {
                pending.push_back(relative);
            }
        }
    }
    return {};
}

std::optional<FileAttributes> attributesOf(const struct stat& info)
{
    FileAttributes attributes;
    if (S_ISREG(info.st_mode)) {
        attributes.type = FileAttributes::Type::File;
    } else if (S_ISLNK(info.st_mode)) {
        attributes.type = FileAttributes::Type::Link;
    } else if (S_ISDIR(info.st_mode)) {
        attributes.type = FileAttributes::Type::Directory;
    } else {
        return std::nullopt; // Sockets, pipes and devices have no content to record.
    }
    attributes.mode = info.st_mode & 07777;
    attributes.uid = info.st_uid;
    attributes.gid = info.st_gid;
    return attributes;
}

} // namespace

Result<TreeSnapshot> TreeScanner::scan(const QString& root, qint64 maximumFileBytes)
{
    struct stat rootInfo
    {
    };
    if (::lstat(QFile::encodeName(root).constData(), &rootInfo) != 0 ||
        !S_ISDIR(rootInfo.st_mode)) {
        return fail(ErrorCode::NotFound, QStringLiteral("%1 is not a directory.").arg(root));
    }
    TreeSnapshot snapshot;
    Manifest::Entries entries;
    entries.insert(QLatin1String(Manifest::kRoot), *attributesOf(rootInfo));
    const auto error = walk(root, [&](const QString& path, const struct stat& info) {
        if (const auto attributes = attributesOf(info)) {
            entries.insert(path, *attributes);
            if (attributes->type == FileAttributes::Type::File && info.st_size > maximumFileBytes) {
                snapshot.oversized.append(path);
            }
        }
        return true;
    });
    if (error) {
        return fail(ErrorCode::Io, QStringLiteral("Cannot read %1.").arg(root),
                    QString::fromStdString(error.message()));
    }
    snapshot.manifest = Manifest(std::move(entries));
    return snapshot;
}

QStringList TreeScanner::directories(const QString& root)
{
    QStringList result{root};
    walk(root, [&](const QString& path, const struct stat& info) {
        if (S_ISDIR(info.st_mode)) {
            result.append(root + QLatin1Char('/') + path);
        }
        return true;
    });
    return result;
}

int TreeScanner::countEntries(const QString& root, int maximum)
{
    int count = 0;
    walk(root, [&](const QString&, const struct stat&) { return ++count <= maximum; });
    return count;
}

} // namespace etcmgr
