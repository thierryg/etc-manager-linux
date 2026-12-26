#include "core/TextSafety.h"

#include <QRegularExpression>

namespace etcmgr {
namespace {

const QString kMask = QStringLiteral("********");

/// True for options whose value is a secret, such as --password or --api-key.
bool isSecretName(const QString& name)
{
    static const QRegularExpression pattern(
        QStringLiteral("(pass(word|wd|phrase)?|secret|token|api[-_]?key|private[-_]?key|"
                       "credentials?)$"),
        QRegularExpression::CaseInsensitiveOption);
    return pattern.match(name).hasMatch();
}

} // namespace

QString escapeControls(const QString& text)
{
    QString result;
    result.reserve(text.size());
    for (const QChar c : text) {
        if (c == QLatin1Char('\\')) {
            result += QStringLiteral("\\\\");
        } else if (c == QLatin1Char('\n')) {
            result += QStringLiteral("\\n");
        } else if (c == QLatin1Char('\t')) {
            result += QStringLiteral("\\t");
        } else if (c.unicode() < 0x20 || (c.unicode() >= 0x7f && c.unicode() < 0xa0)) {
            result += QStringLiteral("\\x%1").arg(uint{c.unicode()}, 2, 16, QLatin1Char('0'));
        } else {
            result += c;
        }
    }
    return result;
}

QString unescapeControls(const QString& text)
{
    QString result;
    result.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text.at(i) != QLatin1Char('\\') || i + 1 == text.size()) {
            result += text.at(i);
            continue;
        }
        const QChar kind = text.at(++i);
        if (kind == QLatin1Char('n')) {
            result += QLatin1Char('\n');
        } else if (kind == QLatin1Char('t')) {
            result += QLatin1Char('\t');
        } else if (kind == QLatin1Char('x') && i + 2 < text.size()) {
            result += QChar(static_cast<char16_t>(text.mid(i + 1, 2).toUShort(nullptr, 16)));
            i += 2;
        } else {
            result += kind;
        }
    }
    return result;
}

QString describeCommand(const QStringList& arguments, qsizetype maximum)
{
    static const QRegularExpression assignment(QStringLiteral("^([^=\\s]+)=(.+)$"),
                                               QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression urlPassword(QStringLiteral("(://[^/:@\\s]+:)[^@/\\s]+@"));
    const QString program = arguments.value(0).section(QLatin1Char('/'), -1);
    const bool takesHash =
        program == QLatin1String("usermod") || program == QLatin1String("useradd");

    QStringList words;
    bool maskNext = false;
    for (const auto& argument : arguments) {
        QString word = argument;
        if (maskNext) {
            word = kMask;
            maskNext = false;
        } else if (const auto match = assignment.match(argument);
                   match.hasMatch() && isSecretName(match.captured(1))) {
            word = match.captured(1) + QLatin1Char('=') + kMask;
        } else {
            word.replace(urlPassword, QStringLiteral("\\1") + kMask + QLatin1Char('@'));
            maskNext = argument.startsWith(QLatin1Char('-')) &&
                       ((argument.startsWith(QLatin1String("--")) && isSecretName(argument)) ||
                        (takesHash && argument == QLatin1String("-p")));
        }
        words.append(word.contains(QLatin1Char(' ')) ? QLatin1Char('\'') + word + QLatin1Char('\'')
                                                     : word);
    }
    const QString text = words.join(QLatin1Char(' '));
    return text.size() <= maximum ? text : text.left(maximum - 1) + QChar(0x2026);
}

} // namespace etcmgr
