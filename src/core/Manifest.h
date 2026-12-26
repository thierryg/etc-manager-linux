/// @file Manifest.h
/// Permissions and owners, which Git does not store.
#pragma once

#include "core/Result.h"

#include <QByteArray>
#include <QMap>
#include <QSet>
#include <QString>

#include <sys/types.h>

namespace etcmgr {

/// Attributes of a file, a symbolic link or a directory.
struct FileAttributes
{
    enum class Type : char { File = 'f', Link = 'l', Directory = 'd' };

    Type type{Type::File};
    mode_t mode{0644}; ///< Permission bits only, including set-user-ID and sticky.
    uid_t uid{0};
    gid_t gid{0};

    bool operator==(const FileAttributes&) const = default;

    /// Text for users, for example "0640 root:shadow".
    [[nodiscard]] QString describe() const;
};

/// Attributes of a whole tree, stored in every revision next to the contents.
/// Without it, putting back /etc/shadow would make it readable by everyone.
class Manifest
{
public:
    /// Name of the entry inside the revisions. It never exists on the disk.
    static constexpr auto kFileName = ".etc-manager-metadata";

    /// The root of the tree uses the path ".".
    static constexpr auto kRoot = ".";

    using Entries = QMap<QString, FileAttributes>;

    Manifest() = default;
    explicit Manifest(Entries entries) : m_entries(std::move(entries)) {}

    [[nodiscard]] static Result<Manifest> parse(const QByteArray& text);
    [[nodiscard]] QByteArray serialize() const;

    [[nodiscard]] const Entries& entries() const { return m_entries; }
    [[nodiscard]] bool isEmpty() const { return m_entries.isEmpty(); }

    /// Keeps the given files and their parent directories.
    [[nodiscard]] Manifest restrictedTo(const QSet<QString>& files) const;

    /// Copies the entries of `paths` and of their parents from `source`, and
    /// removes the ones that `source` does not have.
    void adopt(const Manifest& source, const QStringList& paths);

    /// Paths whose attributes were changed. Additions and removals are ignored.
    [[nodiscard]] QStringList differences(const Manifest& other) const;

    /// True when every user of the computer can read this file. An unknown file
    /// is considered private.
    [[nodiscard]] bool isPublic(const QString& path) const;

    /// Parent directories of a relative path, closest first, ending with ".".
    [[nodiscard]] static QStringList parents(const QString& path);

    bool operator==(const Manifest&) const = default;

private:
    Entries m_entries;
};

/// Name of an account or of a group, or its number when it has none.
[[nodiscard]] QString userName(uid_t uid);
[[nodiscard]] QString groupName(gid_t gid);

} // namespace etcmgr
