#include "core/RevisionMessage.h"

#include "core/TextSafety.h"

#include <algorithm>

namespace etcmgr {
namespace {

const QString kPrefix = QStringLiteral("Etc-Manager-");
constexpr qsizetype kMaximumListed = 500;

QString verb(ChangeKind kind)
{
    switch (kind) {
    case ChangeKind::Added:
        return QStringLiteral("Add");
    case ChangeKind::Modified:
        return QStringLiteral("Modify");
    case ChangeKind::Deleted:
        return QStringLiteral("Delete");
    case ChangeKind::Permissions:
        return QStringLiteral("Change permissions of");
    }
    return {};
}

/// Splits "root (0)" into a name and a number.
void parseAccount(const QString& text, QString& name, qint64& id)
{
    const auto open = text.lastIndexOf(QLatin1String(" ("));
    name = open < 0 ? text : text.left(open);
    bool ok = false;
    const auto number = open < 0 ? 0 : text.mid(open + 2, text.size() - open - 3).toLongLong(&ok);
    id = ok ? number : -1;
}

} // namespace

QString RevisionMessage::summarize(const QList<ChangedPath>& changes)
{
    if (changes.isEmpty()) {
        return QStringLiteral("No change");
    }
    const auto first = changes.first();
    const bool sameKind = std::ranges::all_of(
        changes, [&](const ChangedPath& change) { return change.kind == first.kind; });
    const QString action = verb(sameKind ? first.kind : ChangeKind::Modified);
    if (changes.size() == 1) {
        return action + QLatin1Char(' ') + escapeControls(first.path);
    }
    QString directory = first.path.section(QLatin1Char('/'), 0, -2);
    for (const auto& change : changes) {
        while (!directory.isEmpty() && !change.path.startsWith(directory + QLatin1Char('/'))) {
            directory = directory.section(QLatin1Char('/'), 0, -2);
        }
    }
    return QStringLiteral("%1 %2 files%3")
        .arg(action)
        .arg(changes.size())
        .arg(directory.isEmpty() ? QString() : QStringLiteral(" in ") + escapeControls(directory));
}

QByteArray RevisionMessage::compose(const Revision& revision, const QList<ChangedPath>& changes)
{
    QString text = escapeControls(revision.subject) + QStringLiteral("\n\n");
    // The first snapshot contains everything: its list would have no interest.
    if (revision.source != RevisionSource::Baseline && !changes.isEmpty()) {
        for (qsizetype i = 0; i < std::min(changes.size(), kMaximumListed); ++i) {
            text +=
                QStringLiteral("%1: %2\n")
                    .arg(changeKindName(changes.at(i).kind), escapeControls(changes.at(i).path));
        }
        if (changes.size() > kMaximumListed) {
            text += QStringLiteral("... and %1 more\n").arg(changes.size() - kMaximumListed);
        }
        text += QLatin1Char('\n');
    }

    const auto add = [&text](const char* name, const QString& value) {
        if (!value.isEmpty()) {
            text += kPrefix + QLatin1String(name) + QStringLiteral(": ") + escapeControls(value) +
                    QLatin1Char('\n');
        }
    };
    const auto account = [](const QString& name, qint64 id) {
        return id < 0 ? name : QStringLiteral("%1 (%2)").arg(name).arg(id);
    };
    add("Source", sourceName(revision.source));
    add("Files", QString::number(changes.size()));
    add("Target", revision.target);
    add("Note", revision.note);
    if (revision.actor.isKnown()) {
        const auto& actor = revision.actor;
        add("Process", actor.process);
        add("Pid", QString::number(actor.pid));
        add("Executable", actor.executable);
        add("Command", actor.commandLine);
        add("User", account(actor.user, actor.uid));
        if (actor.loginUid >= 0) {
            add("Login", account(actor.loginUser, actor.loginUid));
        }
        add("Parents", actor.ancestry.join(QStringLiteral(" < ")));
    }
    return text.toUtf8();
}

void RevisionMessage::parse(const QString& message, Revision& revision)
{
    const QStringList lines = message.trimmed().split(QLatin1Char('\n'));
    revision.subject = unescapeControls(lines.value(0));
    // Trailers form the last paragraph, so a path cannot imitate them.
    for (auto it = lines.crbegin(); it != lines.crend() && it->startsWith(kPrefix); ++it) {
        const auto separator = it->indexOf(QLatin1String(": "));
        if (separator < 0) {
            continue;
        }
        const QString name = it->mid(kPrefix.size(), separator - kPrefix.size());
        const QString value = unescapeControls(it->mid(separator + 2));
        auto& actor = revision.actor;
        if (name == QLatin1String("Source")) {
            revision.source = sourceFromName(value);
        } else if (name == QLatin1String("Files")) {
            revision.fileCount = value.toInt();
        } else if (name == QLatin1String("Target")) {
            revision.target = value;
        } else if (name == QLatin1String("Note")) {
            revision.note = value;
        } else if (name == QLatin1String("Process")) {
            actor.process = value;
        } else if (name == QLatin1String("Pid")) {
            actor.pid = value.toLongLong();
        } else if (name == QLatin1String("Executable")) {
            actor.executable = value;
        } else if (name == QLatin1String("Command")) {
            actor.commandLine = value;
        } else if (name == QLatin1String("User")) {
            parseAccount(value, actor.user, actor.uid);
        } else if (name == QLatin1String("Login")) {
            parseAccount(value, actor.loginUser, actor.loginUid);
        } else if (name == QLatin1String("Parents")) {
            actor.ancestry = value.split(QStringLiteral(" < "), Qt::SkipEmptyParts);
        }
    }
}

} // namespace etcmgr
