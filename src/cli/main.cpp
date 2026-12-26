/// @file main.cpp
/// Command line client of the service.
#include "client/DbusClient.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QTextStream>

#include <map>

using namespace etcmgr;

namespace {

constexpr int kFailure = 1;
constexpr int kUsage = 2;

QTextStream& out()
{
    static QTextStream stream(stdout);
    return stream;
}

QTextStream& err()
{
    static QTextStream stream(stderr);
    return stream;
}

/// Values shared by the commands.
struct Context
{
    ManagerClient& client;
    const QCommandLineParser& parser;
    QStringList arguments; ///< Without the name of the command.
    bool json;

    [[nodiscard]] QString directory() const { return parser.value(QStringLiteral("directory")); }
    [[nodiscard]] QString option(const char* name) const
    {
        return parser.value(QLatin1String(name));
    }

    /// Sends a request and waits for its reply.
    [[nodiscard]] Result<QJsonValue> call(const QString& name, QJsonObject parameters = {}) const
    {
        if (!parameters.contains(QLatin1String("directory"))) {
            parameters[QLatin1String("directory")] = directory();
        }
        QEventLoop loop;
        Result<QJsonValue> result = fail(ErrorCode::Unavailable, QStringLiteral("No answer."));
        client.request(name, parameters, &loop, [&](const Result<QJsonValue>& reply) {
            result = reply;
            loop.quit();
        });
        loop.exec();
        return result;
    }
};

int report(const Error& error)
{
    err() << "Error: " << error.fullText() << Qt::endl;
    return kFailure;
}

/// Prints a value as JSON when requested. Returns false otherwise.
bool printJson(const Context& context, const QJsonValue& value)
{
    if (!context.json) {
        return false;
    }
    const auto document =
        value.isArray() ? QJsonDocument(value.toArray()) : QJsonDocument(value.toObject());
    out() << document.toJson();
    out().flush();
    return true;
}

/// Terminals interpret control characters, which file names can contain.
QString printable(QString text)
{
    for (QChar& c : text) {
        if (!c.isPrint()) {
            c = QLatin1Char('?');
        }
    }
    return text;
}

void printRevision(const Revision& revision)
{
    const QString author =
        revision.actor.isKnown()
            ? QStringLiteral("%1 (%2)").arg(revision.actor.displayUser(), revision.actor.process)
            : QStringLiteral("-");
    out() << revision.id.left(10) << "  "
          << revision.time.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) << "  "
          << printable(author).leftJustified(24) << "  " << printable(revision.subject);
    if (!revision.tags.isEmpty()) {
        out() << "  [" << revision.tags.join(QStringLiteral(", ")) << ']';
    }
    out() << Qt::endl;
}

int runStatus(const Context& context)
{
    const auto reply = context.call(QStringLiteral("status"));
    if (!reply) {
        return report(reply.error());
    }
    if (printJson(context, *reply)) {
        return 0;
    }
    const auto status = fromJson<ServiceStatus>(*reply);
    out() << "Etc Manager " << status.version << Qt::endl;
    out() << "Process identification: "
          << (status.attribution ? QStringLiteral("active") : status.attributionDetail) << Qt::endl;
    int code = 0;
    for (const auto& entry : status.directories) {
        out() << Qt::endl << entry.directory.path << "  (" << entry.directory.id << ')' << Qt::endl;
        out() << "  State      " << (entry.watching ? "monitored" : "not monitored") << Qt::endl;
        out() << "  Files      " << entry.trackedFiles << " in " << entry.watchedDirectories
              << " directories" << Qt::endl;
        out() << "  Revisions  " << entry.revisions << ", latest "
              << entry.lastChange.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
              << Qt::endl;
        out() << "  History    " << entry.directory.gitDir << Qt::endl;
        if (!entry.problem.isEmpty()) {
            out() << "  Problem    " << entry.problem << Qt::endl;
            code = kFailure;
        }
    }
    return code;
}

int runLog(const Context& context)
{
    RevisionFilter filter;
    filter.text = context.option("search");
    filter.user = context.option("user");
    filter.process = context.option("process");
    filter.path = context.arguments.value(0);
    filter.limit = context.option("limit").toInt();
    const auto reply = context.call(QStringLiteral("log"), {{"filter", toJson(filter)}});
    if (!reply) {
        return report(reply.error());
    }
    if (!printJson(context, *reply)) {
        for (const auto& revision : listFromJson<Revision>(*reply)) {
            printRevision(revision);
        }
    }
    return 0;
}

int runShow(const Context& context)
{
    const auto reply =
        context.call(QStringLiteral("revision"), {{"id", context.arguments.value(0)}});
    if (!reply) {
        return report(reply.error());
    }
    if (printJson(context, *reply)) {
        return 0;
    }
    const auto revision = fromJson<Revision>((*reply)[QLatin1String("revision")]);
    printRevision(revision);
    if (revision.actor.isKnown()) {
        const auto& actor = revision.actor;
        const auto line = [](const char* label, const QString& value) {
            // A program that already ended leaves some of these values empty.
            if (!value.isEmpty()) {
                out() << "  " << label << printable(value) << Qt::endl;
            }
        };
        const QString program = actor.executable.isEmpty() ? actor.process : actor.executable;
        line("Command   ", actor.commandLine);
        line("Process   ", QStringLiteral("%1 (pid %2)").arg(program).arg(actor.pid).trimmed());
        line("Account   ",
             actor.loginUser.isEmpty()
                 ? actor.user
                 : QStringLiteral("%1, session of %2").arg(actor.user, actor.loginUser));
        line("Parents   ", actor.ancestry.join(QStringLiteral(" < ")));
    }
    for (const auto& file : listFromJson<FileChange>((*reply)[QLatin1String("files")])) {
        out() << "  " << changeKindName(file.kind).leftJustified(12) << printable(file.path);
        if (file.attributesBefore != file.attributesAfter) {
            out() << "  " << file.attributesBefore << " -> " << file.attributesAfter;
        }
        out() << Qt::endl;
    }
    return 0;
}

/// Finds the parent of a revision, to compare the revision with it.
Result<QPair<QString, QString>> range(const Context& context)
{
    if (context.arguments.size() > 1) {
        return QPair(context.arguments.at(0), context.arguments.at(1));
    }
    const auto reply =
        context.call(QStringLiteral("revision"), {{"id", context.arguments.value(0)}});
    if (!reply) {
        return std::unexpected(reply.error());
    }
    const auto revision = fromJson<Revision>((*reply)[QLatin1String("revision")]);
    return QPair(revision.parent(), revision.id);
}

int runPatch(const Context& context)
{
    const auto revisions = range(context);
    if (!revisions) {
        return report(revisions.error());
    }
    QJsonObject parameters{{"from", revisions->first}, {"to", revisions->second}};
    if (const QString path = context.option("path"); !path.isEmpty()) {
        parameters[QLatin1String("paths")] = QJsonArray{path};
    }
    const auto reply = context.call(QStringLiteral("patch"), parameters);
    if (!reply) {
        return report(reply.error());
    }
    const QByteArray patch = QByteArray::fromBase64(reply->toString().toLatin1());
    const QString output = context.option("output");
    QFile file(output);
    const bool opened = output.isEmpty() ? file.open(stdout, QIODevice::WriteOnly)
                                         : file.open(QIODevice::WriteOnly | QIODevice::Truncate);
    if (!opened || file.write(patch) != patch.size() || !file.flush()) {
        return report(
            {ErrorCode::Io, QStringLiteral("Cannot write %1.").arg(output), file.errorString()});
    }
    return 0;
}

int runRestore(const Context& context, const QString& name)
{
    QJsonObject parameters{{"id", context.arguments.value(0)},
                           {"paths", QJsonArray::fromStringList(context.arguments.mid(1))}};
    const auto preview = context.call(QStringLiteral("preview-") + name, parameters);
    if (!preview) {
        return report(preview.error());
    }
    if (!context.parser.isSet(QStringLiteral("yes"))) {
        out() << (*preview)[QLatin1String("text")].toString() << Qt::endl;
        out() << "Run the command again with --yes to apply these changes." << Qt::endl;
        return 0;
    }
    const auto reply = context.call(name, parameters);
    if (!reply) {
        return report(reply.error());
    }
    if (!printJson(context, *reply)) {
        printRevision(fromJson<Revision>(*reply));
    }
    return 0;
}

int runSimple(const Context& context, const QString& name, const QJsonObject& parameters,
              const QString& message)
{
    const auto reply = context.call(name, parameters);
    if (!reply) {
        return report(reply.error());
    }
    if (!printJson(context, *reply)) {
        out() << message << Qt::endl;
    }
    return 0;
}

int runWatch(const Context& context)
{
    QEventLoop loop;
    QObject::connect(&context.client, &ManagerClient::revisionRecorded, &loop,
                     [&](const QString& directory, const Revision& revision) {
                         if (directory == context.directory()) {
                             printRevision(revision);
                         }
                     });
    QObject::connect(&context.client, &ManagerClient::availabilityChanged, &loop,
                     [&](bool available) { available ? void() : loop.quit(); });
    loop.exec();
    return report({ErrorCode::Unavailable, QStringLiteral("The service stopped.")});
}

struct Command
{
    qsizetype minimum;
    qsizetype maximum;
    std::function<int(const Context&)> run;
};

const std::map<QString, Command>& commands()
{
    static const std::map<QString, Command> table{
        {QStringLiteral("status"), {0, 0, runStatus}},
        {QStringLiteral("log"), {0, 1, runLog}},
        {QStringLiteral("show"), {1, 1, runShow}},
        {QStringLiteral("patch"), {1, 2, runPatch}},
        {QStringLiteral("watch"), {0, 0, runWatch}},
        {QStringLiteral("revert"),
         {1, 1000, [](const Context& c) { return runRestore(c, QStringLiteral("revert")); }}},
        {QStringLiteral("restore"),
         {1, 1000, [](const Context& c) { return runRestore(c, QStringLiteral("restore")); }}},
        {QStringLiteral("snapshot"),
         {0, 1,
          [](const Context& c) {
              return runSimple(c, QStringLiteral("snapshot"), {{"note", c.arguments.value(0)}},
                               QStringLiteral("The current state is recorded."));
          }}},
        {QStringLiteral("tag"),
         {2, 2,
          [](const Context& c) {
              return runSimple(c, QStringLiteral("tag"),
                               {{"id", c.arguments.at(0)}, {"name", c.arguments.at(1)}},
                               QStringLiteral("The tag is created."));
          }}},
        {QStringLiteral("untag"),
         {1, 1,
          [](const Context& c) {
              return runSimple(c, QStringLiteral("untag"), {{"name", c.arguments.at(0)}},
                               QStringLiteral("The tag is deleted."));
          }}},
        {QStringLiteral("add"),
         {1, 2,
          [](const Context& c) {
              return runSimple(c, QStringLiteral("add-directory"),
                               {{"path", c.arguments.at(0)}, {"name", c.arguments.value(1)}},
                               QStringLiteral("The directory is monitored."));
          }}},
        {QStringLiteral("remove"),
         {1, 1,
          [](const Context& c) {
              return runSimple(
                  c, QStringLiteral("remove-directory"),
                  {{"directory", c.arguments.at(0)},
                   {"deleteHistory", c.parser.isSet(QStringLiteral("delete-history"))}},
                  QStringLiteral("The directory is not monitored anymore."));
          }}},
    };
    return table;
}

const char* const kDescription = R"(Command line client of Etc Manager.

Commands:
  status                    Show the monitored directories
  log [PATH]                Show the timeline, or the history of one path
  show REVISION             Show who made a change, how, and the files
  patch REVISION [TO]       Print a revision, or the difference between two
  revert REVISION [PATH...]   Undo a revision (preview without --yes)
  restore REVISION [PATH...]  Put files back to a revision (preview without --yes)
  snapshot [NOTE]           Record the current state now
  tag REVISION NAME         Name a revision
  untag NAME                Delete a name
  add PATH [NAME]           Monitor another directory
  remove PATH               Stop monitoring a directory
  watch                     Print the changes as they happen

Exit codes: 0 success, 1 failure, 2 invalid command.)";

} // namespace

int main(int argc, char* argv[])
{
    QCoreApplication application(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("etc-manager-cli"));
    QCoreApplication::setApplicationVersion(QStringLiteral(ETCMGR_VERSION));

    QCommandLineParser parser;
    parser.setApplicationDescription(QString::fromLatin1(kDescription));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("command"), QStringLiteral("Command to run."));
    const auto value = [&parser](const char* name, const char* description, const char* type,
                                 const char* initial = "") {
        parser.addOption({QLatin1String(name), QLatin1String(description), QLatin1String(type),
                          QLatin1String(initial)});
    };
    value("directory", "Path or identifier of the directory (default: etc).", "id", "etc");
    value("limit", "Maximum number of revisions.", "count", "50");
    value("search", "Text to search in the paths and the commands.", "text");
    value("user", "Keep the changes of one user.", "name");
    value("process", "Keep the changes of one process.", "name");
    value("path", "Limit a patch to one file.", "path");
    value("output", "Write the patch to a file.", "file");
    parser.addOption({QStringLiteral("json"), QStringLiteral("Print JSON.")});
    parser.addOption({QStringLiteral("yes"), QStringLiteral("Apply instead of previewing.")});
    parser.addOption({QStringLiteral("delete-history"),
                      QStringLiteral("Also delete the history with \"remove\".")});
    parser.addOption({QStringLiteral("session-bus"), QStringLiteral("Use the session bus.")});
    parser.process(application);

    QStringList arguments = parser.positionalArguments();
    const QString name = arguments.isEmpty() ? QString() : arguments.takeFirst();
    const auto command = commands().find(name);
    if (command == commands().end() || arguments.size() < command->second.minimum ||
        arguments.size() > command->second.maximum) {
        err() << (name.isEmpty() ? QStringLiteral("A command is required.")
                                 : QStringLiteral("Invalid command: %1").arg(name))
              << " See --help." << Qt::endl;
        return kUsage;
    }
    DbusClient client(parser.isSet(QStringLiteral("session-bus")) ? QDBusConnection::sessionBus()
                                                                  : QDBusConnection::systemBus());
    return command->second.run({client, parser, arguments, parser.isSet(QStringLiteral("json"))});
}
