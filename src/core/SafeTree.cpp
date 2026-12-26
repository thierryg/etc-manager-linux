#include "core/SafeTree.h"

#include <QFile>
#include <QRandomGenerator>

#include <array>
#include <cerrno>
#include <cstring>

#include <fcntl.h>
#include <linux/openat2.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/xattr.h>
#include <unistd.h>

namespace etcmgr {
namespace {

std::unexpected<Error> systemError(const QString& action, const QString& path)
{
    const int code = errno;
    return fail(code == ENOENT ? ErrorCode::NotFound : ErrorCode::Io,
                QStringLiteral("Cannot %1 %2.").arg(action, path),
                QString::fromLocal8Bit(std::strerror(code)));
}

bool writeAll(int descriptor, const QByteArray& content)
{
    const char* data = content.constData();
    auto remaining = static_cast<std::size_t>(content.size());
    while (remaining > 0) {
        const ssize_t written = ::write(descriptor, data, remaining);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        data += written;
        remaining -= static_cast<std::size_t>(written);
    }
    return true;
}

/// Copies the SELinux label, the access control lists and the capabilities.
/// Failures are ignored: some file systems do not support all of them.
void copyExtendedAttributes(int from, int to)
{
    std::array<char, 8192> names{};
    const ssize_t size = ::flistxattr(from, names.data(), names.size());
    QByteArray value(65536, Qt::Uninitialized);
    for (ssize_t offset = 0; offset < size;) {
        const char* name = names.data() + offset;
        const ssize_t length =
            ::fgetxattr(from, name, value.data(), static_cast<std::size_t>(value.size()));
        if (length >= 0) {
            ::fsetxattr(to, name, value.constData(), static_cast<std::size_t>(length), 0);
        }
        offset += static_cast<ssize_t>(std::strlen(name)) + 1;
    }
}

/// The owner is set before the mode, because chown clears set-user-ID.
bool applyAttributes(int descriptor, const FileAttributes& attributes)
{
    struct stat current
    {
    };
    if (::fstat(descriptor, &current) != 0) {
        return false;
    }
    if ((current.st_uid != attributes.uid || current.st_gid != attributes.gid) &&
        ::fchown(descriptor, attributes.uid, attributes.gid) != 0) {
        return false;
    }
    return ::fchmod(descriptor, attributes.mode) == 0;
}

QByteArray temporaryName()
{
    return SafeTree::kTemporaryPrefix +
           QByteArray::number(QRandomGenerator::system()->generate64(), 36);
}

} // namespace

SafeTree::Descriptor::~Descriptor()
{
    if (m_value >= 0) {
        ::close(m_value);
    }
}

Result<SafeTree> SafeTree::open(const QString& root)
{
    Descriptor descriptor(
        ::open(QFile::encodeName(root).constData(), O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (!descriptor.isValid()) {
        return systemError(QStringLiteral("open"), root);
    }
    return SafeTree(std::move(descriptor));
}

SafeTree::Descriptor SafeTree::openInside(const QString& path, int flags) const
{
    open_how how{};
    how.flags = static_cast<__u64>(flags | O_CLOEXEC);
    how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS;
    const QByteArray name = path.isEmpty() ? QByteArray(".") : QFile::encodeName(path);
    return Descriptor(
        static_cast<int>(::syscall(SYS_openat2, m_root.get(), name.constData(), &how, sizeof how)));
}

Result<SafeTree::Location> SafeTree::locate(const QString& path) const
{
    const auto parts = path.split(QLatin1Char('/'));
    for (const auto& part : parts) {
        if (part.isEmpty() || part == QLatin1String(".") || part == QLatin1String("..") ||
            part == QLatin1String(".git")) {
            return fail(ErrorCode::InvalidArgument,
                        QStringLiteral("\"%1\" is not a valid path.").arg(path));
        }
    }
    Location location{openInside(path.section(QLatin1Char('/'), 0, -2), O_RDONLY | O_DIRECTORY),
                      QFile::encodeName(parts.last())};
    if (!location.parent.isValid()) {
        return systemError(QStringLiteral("open the directory of"), path);
    }
    return location;
}

Result<std::optional<FileState>> SafeTree::read(const QString& path) const
{
    const auto location = locate(path);
    if (!location) {
        if (location.error().code == ErrorCode::NotFound) {
            return std::nullopt;
        }
        return std::unexpected(location.error());
    }
    const int parent = location->parent.get();
    struct stat info
    {
    };
    if (::fstatat(parent, location->name.constData(), &info, AT_SYMLINK_NOFOLLOW) != 0) {
        if (errno == ENOENT) {
            return std::nullopt;
        }
        return systemError(QStringLiteral("read"), path);
    }
    FileState state;
    state.attributes = {FileAttributes::Type::File, info.st_mode & 07777, info.st_uid, info.st_gid};
    if (S_ISLNK(info.st_mode)) {
        state.attributes.type = FileAttributes::Type::Link;
        std::array<char, 4096> target{};
        const ssize_t length =
            ::readlinkat(parent, location->name.constData(), target.data(), target.size());
        if (length < 0) {
            return systemError(QStringLiteral("read"), path);
        }
        state.content = QByteArray(target.data(), static_cast<qsizetype>(length));
        return state;
    }
    if (!S_ISREG(info.st_mode)) {
        return fail(ErrorCode::Conflict, QStringLiteral("%1 is not a regular file.").arg(path));
    }
    const Descriptor file(::openat(parent, location->name.constData(),
                                   O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    QFile reader;
    if (!file.isValid() || !reader.open(file.get(), QIODevice::ReadOnly)) {
        return systemError(QStringLiteral("read"), path);
    }
    state.content = reader.readAll();
    return state;
}

Status SafeTree::write(const QString& path, const FileState& state) const
{
    const auto location = locate(path);
    if (!location) {
        return std::unexpected(location.error());
    }
    const int parent = location->parent.get();
    const char* name = location->name.constData();
    const QByteArray temporary = temporaryName();
    const auto abandon = [&](const QString& action) {
        const auto error = systemError(action, path);
        ::unlinkat(parent, temporary.constData(), 0);
        return error;
    };

    if (state.attributes.type == FileAttributes::Type::Link) {
        if (::symlinkat(state.content.constData(), parent, temporary.constData()) != 0) {
            return systemError(QStringLiteral("create"), path);
        }
        if (::geteuid() == 0 && ::fchownat(parent, temporary.constData(), state.attributes.uid,
                                           state.attributes.gid, AT_SYMLINK_NOFOLLOW) != 0) {
            return abandon(QStringLiteral("change the owner of"));
        }
        if (::renameat(parent, temporary.constData(), parent, name) != 0) {
            return abandon(QStringLiteral("replace"));
        }
        return {};
    }

    // The file stays private until its final owner and mode are set.
    const Descriptor file(::openat(parent, temporary.constData(),
                                   O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (!file.isValid()) {
        return systemError(QStringLiteral("create"), path);
    }
    const Descriptor previous(
        ::openat(parent, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    if (!writeAll(file.get(), state.content)) {
        return abandon(QStringLiteral("write"));
    }
    if (previous.isValid()) {
        copyExtendedAttributes(previous.get(), file.get());
    }
    if (!applyAttributes(file.get(), state.attributes)) {
        return abandon(QStringLiteral("set the permissions of"));
    }
    if (::fsync(file.get()) != 0) {
        return abandon(QStringLiteral("write"));
    }
    if (::renameat(parent, temporary.constData(), parent, name) != 0) {
        if (errno != EBUSY) {
            return abandon(QStringLiteral("replace"));
        }
        // A mount point, such as /etc/hosts in a container, cannot be replaced.
        const Descriptor target(::openat(parent, name, O_WRONLY | O_NOFOLLOW | O_CLOEXEC));
        if (!target.isValid() || ::ftruncate(target.get(), 0) != 0 ||
            !writeAll(target.get(), state.content) ||
            !applyAttributes(target.get(), state.attributes)) {
            return abandon(QStringLiteral("write"));
        }
        ::unlinkat(parent, temporary.constData(), 0);
    }
    ::fsync(parent);
    return {};
}

Status SafeTree::setAttributes(const QString& path, const FileAttributes& value) const
{
    if (value.type == FileAttributes::Type::Link) {
        const auto location = locate(path);
        if (!location) {
            return std::unexpected(location.error());
        }
        if (::fchownat(location->parent.get(), location->name.constData(), value.uid, value.gid,
                       AT_SYMLINK_NOFOLLOW) != 0) {
            return systemError(QStringLiteral("change the owner of"), path);
        }
        return {};
    }
    const bool directory = value.type == FileAttributes::Type::Directory;
    const Descriptor target =
        openInside(path == QLatin1String(Manifest::kRoot) ? QString() : path,
                   O_RDONLY | O_NONBLOCK | (directory ? O_DIRECTORY : O_NOFOLLOW));
    if (!target.isValid() || !applyAttributes(target.get(), value)) {
        return systemError(QStringLiteral("set the permissions of"), path);
    }
    return {};
}

Status SafeTree::remove(const QString& path) const
{
    const auto location = locate(path);
    if (!location) {
        return location.error().code == ErrorCode::NotFound ? Status{}
                                                            : std::unexpected(location.error());
    }
    if (::unlinkat(location->parent.get(), location->name.constData(), 0) != 0 && errno != ENOENT) {
        return systemError(QStringLiteral("delete"), path);
    }
    return {};
}

Status SafeTree::createParents(const QString& path, const Manifest& manifest) const
{
    QStringList parents = Manifest::parents(path);
    parents.removeLast(); // The root exists.
    for (auto it = parents.crbegin(); it != parents.crend(); ++it) {
        if (openInside(*it, O_PATH | O_DIRECTORY).isValid()) {
            continue;
        }
        const auto location = locate(*it);
        if (!location) {
            return std::unexpected(location.error());
        }
        if (::mkdirat(location->parent.get(), location->name.constData(), 0700) != 0) {
            return systemError(QStringLiteral("create the directory"), *it);
        }
        const FileAttributes fallback{FileAttributes::Type::Directory, 0755, ::geteuid(),
                                      ::getegid()};
        if (const auto status = setAttributes(*it, manifest.entries().value(*it, fallback));
            !status) {
            return status;
        }
    }
    return {};
}

void SafeTree::removeEmptyDirectory(const QString& path) const
{
    if (const auto location = locate(path)) {
        ::unlinkat(location->parent.get(), location->name.constData(), AT_REMOVEDIR);
    }
}

} // namespace etcmgr
