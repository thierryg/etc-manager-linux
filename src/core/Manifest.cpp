#include "core/Manifest.h"

#include "core/TextSafety.h"

#include <array>

#include <grp.h>
#include <pwd.h>

namespace etcmgr {

QString userName(uid_t uid)
{
    std::array<char, 16384> buffer{};
    passwd entry{};
    passwd* found = nullptr;
    ::getpwuid_r(uid, &entry, buffer.data(), buffer.size(), &found);
    return found != nullptr ? QString::fromLocal8Bit(found->pw_name) : QString::number(uid);
}

QString groupName(gid_t gid)
{
    std::array<char, 16384> buffer{};
    group entry{};
    group* found = nullptr;
    ::getgrgid_r(gid, &entry, buffer.data(), buffer.size(), &found);
    return found != nullptr ? QString::fromLocal8Bit(found->gr_name) : QString::number(gid);
}

QString FileAttributes::describe() const
{
    return QStringLiteral("%1 %2:%3")
        .arg(static_cast<uint>(mode), 4, 8, QLatin1Char('0'))
        .arg(userName(uid), groupName(gid));
}

Result<Manifest> Manifest::parse(const QByteArray& text)
{
    Entries entries;
    for (const auto& line : text.split('\n')) {
        if (line.isEmpty() || line.startsWith('#')) {
            continue;
        }
        // The path comes last because it can contain spaces.
        const QStringList fields = QString::fromUtf8(line).split(QLatin1Char(' '));
        bool modeOk = false;
        bool uidOk = false;
        bool gidOk = false;
        FileAttributes attributes;
        attributes.mode = fields.value(1).toUInt(&modeOk, 8);
        attributes.uid = fields.value(2).toUInt(&uidOk);
        attributes.gid = fields.value(3).toUInt(&gidOk);
        const char type = fields.value(0).size() == 1 ? fields.at(0).at(0).toLatin1() : '\0';
        if (fields.size() < 5 || !modeOk || !uidOk || !gidOk || attributes.mode > 07777 ||
            (type != 'f' && type != 'l' && type != 'd')) {
            return fail(ErrorCode::Format, QStringLiteral("The stored permissions are damaged."),
                        QString::fromUtf8(line));
        }
        attributes.type = static_cast<FileAttributes::Type>(type);
        entries.insert(unescapeControls(fields.mid(4).join(QLatin1Char(' '))), attributes);
    }
    return Manifest(std::move(entries));
}

QByteArray Manifest::serialize() const
{
    QByteArray text = "# Etc Manager metadata: type mode uid gid path\n";
    for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it) {
        text += static_cast<char>(it->type);
        text += ' ' + QByteArray::number(it->mode, 8).rightJustified(4, '0');
        text += ' ' + QByteArray::number(it->uid) + ' ' + QByteArray::number(it->gid);
        text += ' ' + escapeControls(it.key()).toUtf8() + '\n';
    }
    return text;
}

QStringList Manifest::parents(const QString& path)
{
    QStringList result;
    for (auto end = path.lastIndexOf(QLatin1Char('/')); end > 0;
         end = path.lastIndexOf(QLatin1Char('/'), end - 1)) {
        result.append(path.left(end));
    }
    if (path != QLatin1String(kRoot)) {
        result.append(QLatin1String(kRoot));
    }
    return result;
}

Manifest Manifest::restrictedTo(const QSet<QString>& files) const
{
    QSet<QString> wanted{QLatin1String(kRoot)};
    for (const auto& file : files) {
        wanted.insert(file);
        for (const auto& parent : parents(file)) {
            wanted.insert(parent);
        }
    }
    Entries kept;
    for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it) {
        if (wanted.contains(it.key())) {
            kept.insert(kept.cend(), it.key(), it.value());
        }
    }
    return Manifest(std::move(kept));
}

void Manifest::adopt(const Manifest& source, const QStringList& paths)
{
    const auto copy = [&](const QString& path) {
        const auto found = source.m_entries.constFind(path);
        if (found != source.m_entries.cend()) {
            m_entries.insert(path, *found);
        } else {
            m_entries.remove(path);
        }
    };
    for (const auto& path : paths) {
        copy(path);
        for (const auto& parent : parents(path)) {
            // An existing directory keeps its attributes: when they changed, the
            // directory is itself in the list of changes, with its own author.
            if (!m_entries.contains(parent) || !source.m_entries.contains(parent)) {
                copy(parent);
            }
        }
    }
}

QStringList Manifest::differences(const Manifest& other) const
{
    QStringList paths;
    for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it) {
        const auto found = other.m_entries.constFind(it.key());
        if (found != other.m_entries.cend() && *found != *it) {
            paths.append(it.key());
        }
    }
    return paths;
}

bool Manifest::isPublic(const QString& path) const
{
    const auto file = m_entries.constFind(path);
    if (file == m_entries.cend()) {
        return false;
    }
    if (file->type == FileAttributes::Type::File && (file->mode & 04) == 0) {
        return false;
    }
    if (file->type == FileAttributes::Type::Directory && (file->mode & 05) != 05) {
        return false;
    }
    for (const auto& parent : parents(path)) {
        const auto directory = m_entries.constFind(parent);
        if (directory == m_entries.cend() || (directory->mode & 01) == 0) {
            return false;
        }
    }
    return true;
}

} // namespace etcmgr
