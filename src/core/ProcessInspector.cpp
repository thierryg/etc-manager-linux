#include "core/ProcessInspector.h"

#include "core/Manifest.h"
#include "core/TextSafety.h"

#include <QFile>

#include <limits>

namespace etcmgr {
namespace {

constexpr int kMaximumAncestors = 8;

/// Returns the value of a line such as "PPid:\t42".
QByteArray field(const QByteArray& status, const QByteArray& name)
{
    for (const auto& line : status.split('\n')) {
        if (line.startsWith(name + ':')) {
            return line.mid(name.size() + 1).trimmed();
        }
    }
    return {};
}

} // namespace

QByteArray ProcessInspector::read(qint64 pid, const char* name) const
{
    QFile file(QStringLiteral("%1/%2/%3").arg(m_root).arg(pid).arg(QLatin1String(name)));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

std::optional<Actor> ProcessInspector::inspect(qint64 pid) const
{
    const QByteArray status = read(pid, "status");
    if (pid <= 0 || status.isEmpty()) {
        return std::nullopt;
    }
    Actor actor;
    actor.pid = pid;
    actor.process = QString::fromLocal8Bit(field(status, "Name"));

    // "Uid:" lists the real, effective, saved and file system identifiers.
    const auto uids = field(status, "Uid").split('\t');
    if (uids.size() >= 2) {
        const uint uid = uids.at(1).toUInt();
        actor.uid = uid;
        actor.user = userName(uid);
    }
    bool ok = false;
    const uint login = read(pid, "loginuid").trimmed().toUInt(&ok);
    if (ok && login != std::numeric_limits<uint>::max()) {
        actor.loginUid = login;
        actor.loginUser = userName(login);
    }

    actor.executable = QFile::symLinkTarget(QStringLiteral("%1/%2/exe").arg(m_root).arg(pid));
    QStringList arguments;
    QByteArray command = read(pid, "cmdline");
    while (command.endsWith('\0')) {
        command.chop(1);
    }
    if (!command.isEmpty()) {
        for (const auto& argument : command.split('\0')) {
            arguments.append(QString::fromLocal8Bit(argument));
        }
    }
    actor.commandLine = describeCommand(arguments);

    qint64 parent = field(status, "PPid").toLongLong();
    while (parent > 0 && actor.ancestry.size() < kMaximumAncestors) {
        const QByteArray parentStatus = read(parent, "status");
        if (parentStatus.isEmpty()) {
            break;
        }
        actor.ancestry.append(QString::fromLocal8Bit(field(parentStatus, "Name")));
        parent = field(parentStatus, "PPid").toLongLong();
    }
    return actor;
}

} // namespace etcmgr
