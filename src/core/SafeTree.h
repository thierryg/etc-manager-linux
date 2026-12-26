/// @file SafeTree.h
/// Modification of files as root inside a tree that other users may control.
#pragma once

#include "core/Manifest.h"

#include <QByteArray>

#include <memory>
#include <optional>
#include <utility>

namespace etcmgr {

/// Content and attributes of a file or of a symbolic link.
struct FileState
{
    QByteArray content; ///< Target of the link, for a symbolic link.
    FileAttributes attributes;

    bool operator==(const FileState&) const = default;
};

/// Every path is resolved by the kernel relative to the root with
/// openat2(RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS). A user who replaces a
/// directory by a symbolic link therefore cannot redirect a write.
class SafeTree
{
public:
    /// Prefix of the temporary files. The monitoring ignores them.
    static constexpr auto kTemporaryPrefix = ".etc-manager.";

    [[nodiscard]] static Result<SafeTree> open(const QString& root);

    /// Reads an entry. The value is empty when it does not exist.
    [[nodiscard]] Result<std::optional<FileState>> read(const QString& path) const;

    /// Replaces a file or a link atomically. The extended attributes of an
    /// existing file (SELinux label, access control list) are kept.
    [[nodiscard]] Status write(const QString& path, const FileState& state) const;

    [[nodiscard]] Status setAttributes(const QString& path, const FileAttributes& value) const;

    /// Deletes a file or a link. A missing file is not an error.
    [[nodiscard]] Status remove(const QString& path) const;

    /// Creates the missing parents of a path with the attributes of a manifest.
    [[nodiscard]] Status createParents(const QString& path, const Manifest& manifest) const;

    /// Deletes a directory if it is empty.
    void removeEmptyDirectory(const QString& path) const;

private:
    /// Owns a file descriptor.
    class Descriptor
    {
    public:
        explicit Descriptor(int value = -1) : m_value(value) {}
        ~Descriptor();
        Descriptor(Descriptor&& other) noexcept : m_value(std::exchange(other.m_value, -1)) {}
        Descriptor& operator=(Descriptor&& other) noexcept
        {
            std::swap(m_value, other.m_value);
            return *this;
        }
        Descriptor(const Descriptor&) = delete;
        Descriptor& operator=(const Descriptor&) = delete;
        [[nodiscard]] int get() const { return m_value; }
        [[nodiscard]] bool isValid() const { return m_value >= 0; }

    private:
        int m_value;
    };

    /// Parent directory of an entry, and its name.
    struct Location
    {
        Descriptor parent;
        QByteArray name;
    };

    explicit SafeTree(Descriptor root) : m_root(std::move(root)) {}
    [[nodiscard]] Descriptor openInside(const QString& path, int flags) const;
    [[nodiscard]] Result<Location> locate(const QString& path) const;

    Descriptor m_root;
};

} // namespace etcmgr
