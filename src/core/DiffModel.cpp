#include "core/DiffModel.h"

#include <QRegularExpression>
#include <QStringList>

namespace etcmgr {

QList<DiffLine> parseUnifiedDiff(const QString& text)
{
    static const QRegularExpression hunk(
        QStringLiteral("^@@ -(\\d+)(?:,(\\d+))? \\+(\\d+)(?:,(\\d+))? @@"));
    static const QRegularExpression file(QStringLiteral("^diff --git a/(.*) b/\\1$"));
    QList<DiffLine> lines;
    int oldNumber = 0;
    int newNumber = 0;
    int oldRemaining = 0;
    int newRemaining = 0;
    QStringList source = text.split(QLatin1Char('\n'));
    if (!source.isEmpty() && source.last().isEmpty()) {
        source.removeLast();
    }
    for (const auto& line : source) {
        const QChar first = line.isEmpty() ? QLatin1Char(' ') : line.at(0);
        // The counters of the hunk tell "--- a" (header) from "-- a" (content).
        if (oldRemaining > 0 || newRemaining > 0) {
            if (first == QLatin1Char('+')) {
                lines.append({DiffLine::Kind::Added, line.mid(1), 0, newNumber++});
                --newRemaining;
            } else if (first == QLatin1Char('-')) {
                lines.append({DiffLine::Kind::Removed, line.mid(1), oldNumber++, 0});
                --oldRemaining;
            } else if (first == QLatin1Char('\\')) {
                lines.append({DiffLine::Kind::Note, line.mid(2), 0, 0});
            } else {
                lines.append({DiffLine::Kind::Context, line.mid(1), oldNumber++, newNumber++});
                --oldRemaining;
                --newRemaining;
            }
            continue;
        }
        if (const auto match = hunk.match(line); match.hasMatch()) {
            const auto count = [&match](int group) {
                return match.capturedLength(group) > 0 ? match.captured(group).toInt() : 1;
            };
            oldNumber = match.captured(1).toInt();
            newNumber = match.captured(3).toInt();
            oldRemaining = count(2);
            newRemaining = count(4);
            lines.append({DiffLine::Kind::Hunk, line, 0, 0});
        } else if (const auto header = file.match(line); header.hasMatch()) {
            lines.append({DiffLine::Kind::File, header.captured(1), 0, 0});
        } else if (first == QLatin1Char('\\')) {
            lines.append({DiffLine::Kind::Note, line.mid(2), 0, 0});
        } else if (line.startsWith(QLatin1String("Binary files")) ||
                   line.startsWith(QLatin1String("old mode")) ||
                   line.startsWith(QLatin1String("new mode")) ||
                   line.startsWith(QLatin1String("new file mode")) ||
                   line.startsWith(QLatin1String("deleted file mode"))) {
            lines.append({DiffLine::Kind::Note, line, 0, 0});
        }
    }
    return lines;
}

} // namespace etcmgr
