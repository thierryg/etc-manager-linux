#include "core/GitRepository.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryDir>

#include <algorithm>

namespace etcmgr {
namespace {

using namespace std::chrono_literals;

constexpr char kFieldSeparator = '\x1f';
constexpr auto kLogFormat = "--format=%H%x1f%P%x1f%at%x1f%D%x1f%an%x1f%B";

QStringList splitPaths(const QByteArray& output)
{
    QStringList paths;
    for (const auto& path : output.split('\0')) {
        const QString text = QString::fromUtf8(path);
        if (!text.isEmpty() && !text.contains(QChar::ReplacementCharacter) &&
            text != QLatin1String(Manifest::kFileName)) {
            paths.append(text);
        }
    }
    return paths;
}

QByteArray joinPaths(const QStringList& paths)
{
    QByteArray input;
    for (const auto& path : paths) {
        input += path.toUtf8() + '\0';
    }
    return input;
}

/// Writes a literal path with the syntax of .gitignore.
QString ignorePattern(const QString& path)
{
    QString pattern(QLatin1Char('/'));
    for (const QChar c : path) {
        if (QStringLiteral("\\*?[ ").contains(c)) {
            pattern += QLatin1Char('\\');
        }
        pattern += c;
    }
    return pattern;
}

Status writeFile(const QString& path, const QByteArray& content)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size() ||
        !file.commit()) {
        return fail(ErrorCode::Io, QStringLiteral("Cannot write %1.").arg(path),
                    file.errorString());
    }
    return {};
}

/// Reads the output of "git log" written with kLogFormat.
QList<Revision> parseRecords(const QByteArray& output)
{
    QList<Revision> revisions;
    for (const auto& record : output.split('\0')) {
        const auto fields = record.split(kFieldSeparator);
        if (fields.size() < 6) {
            continue;
        }
        Revision revision;
        revision.id = QString::fromLatin1(fields.at(0).trimmed());
        revision.parents =
            QString::fromLatin1(fields.at(1)).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        revision.time = QDateTime::fromSecsSinceEpoch(fields.at(2).toLongLong());
        const QStringList decorations =
            QString::fromUtf8(fields.at(3)).split(QStringLiteral(", "), Qt::SkipEmptyParts);
        for (const auto& decoration : decorations) {
            const QString prefix = QStringLiteral("tag: refs/tags/");
            if (decoration.startsWith(prefix)) {
                revision.tags.append(decoration.mid(prefix.size()));
            }
        }
        RevisionMessage::parse(QString::fromUtf8(fields.mid(5).join(kFieldSeparator)), revision);
        if (revision.source == RevisionSource::External) {
            revision.actor.user = QString::fromUtf8(fields.at(4));
        }
        revisions.append(revision);
    }
    return revisions;
}

} // namespace

GitRepository::GitRepository(std::shared_ptr<const IProcessRunner> runner, QString gitDir,
                             QString workTree)
    : m_runner(std::move(runner)), m_gitDir(std::move(gitDir)), m_workTree(std::move(workTree))
{
}

ProcessRequest GitRepository::request(const QStringList& arguments, const QByteArray& input) const
{
    // Nothing outside of the repository may influence Git: no system or user
    // configuration, no hook, no file system monitor and no external diff.
    const QStringList options{
        QStringLiteral("-c"), QStringLiteral("core.hooksPath=/dev/null"),
        QStringLiteral("-c"), QStringLiteral("core.fsmonitor=false"),
        QStringLiteral("-c"), QStringLiteral("core.quotePath=false"),
        QStringLiteral("-c"), QStringLiteral("core.attributesFile=/dev/null"),
        QStringLiteral("-c"), QStringLiteral("core.excludesFile=/dev/null"),
        QStringLiteral("-c"), QStringLiteral("diff.ignoreSubmodules=all"),
    };
    ProcessRequest result;
    result.program = QStringLiteral("git");
    result.arguments = options + arguments;
    result.input = input;
    result.environment = {
        {QStringLiteral("GIT_DIR"), m_gitDir},
        {QStringLiteral("GIT_WORK_TREE"), m_workTree},
        {QStringLiteral("GIT_CONFIG_NOSYSTEM"), QStringLiteral("1")},
        {QStringLiteral("GIT_CONFIG_GLOBAL"), QStringLiteral("/dev/null")},
        {QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0")},
        {QStringLiteral("GIT_LITERAL_PATHSPECS"), QStringLiteral("1")},
        {QStringLiteral("HOME"), QStringLiteral("/nonexistent")},
        {QStringLiteral("XDG_CONFIG_HOME"), QStringLiteral("/nonexistent")},
    };
    result.workingDirectory = m_workTree;
    result.timeout = 5min;
    return result;
}

Result<QByteArray> GitRepository::git(const QStringList& arguments, const QByteArray& input) const
{
    return mapResult(runChecked(*m_runner, request(arguments, input)),
                     [](const ProcessOutput& output) { return output.standardOutput; });
}

bool GitRepository::isManaged() const
{
    if (!QFile::exists(m_gitDir + QStringLiteral("/HEAD"))) {
        return false;
    }
    const auto marker = git({QStringLiteral("config"), QStringLiteral("--local"),
                             QStringLiteral("--get"), QLatin1String(kMarker)});
    return marker && marker->trimmed() == "true";
}

Status GitRepository::initialize() const
{
    if (!QDir().mkpath(m_gitDir)) {
        return fail(ErrorCode::Io, QStringLiteral("Cannot create %1.").arg(m_gitDir));
    }
    // The history contains password hashes and private keys: the directory is
    // closed before anything is written in it.
    if (!QFile::setPermissions(m_gitDir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner)) {
        return fail(ErrorCode::Io, QStringLiteral("Cannot protect %1.").arg(m_gitDir));
    }
    const QList<QStringList> commands{
        {QStringLiteral("-c"), QStringLiteral("init.defaultBranch=main"), QStringLiteral("init"),
         QStringLiteral("--quiet"), QStringLiteral("--template=")},
        {QStringLiteral("config"), QStringLiteral("core.bare"), QStringLiteral("false")},
        {QStringLiteral("config"), QStringLiteral("core.worktree"), m_workTree},
        {QStringLiteral("config"), QStringLiteral("core.fileMode"), QStringLiteral("true")},
        {QStringLiteral("config"), QStringLiteral("core.sharedRepository"), QStringLiteral("0600")},
        {QStringLiteral("config"), QLatin1String(kMarker), QStringLiteral("true")},
    };
    for (const auto& command : commands) {
        if (const auto output = git(command); !output) {
            return std::unexpected(output.error());
        }
    }
    QDir().mkpath(m_gitDir + QStringLiteral("/info"));
    // Contents are stored byte for byte, whatever a .gitattributes file says.
    return writeFile(m_gitDir + QStringLiteral("/info/attributes"),
                     "* -text -ident !eol !filter !diff !merge !working-tree-encoding\n");
}

Status GitRepository::setExclusions(const QStringList& patterns, const QStringList& oversized) const
{
    QByteArray content = "# Written by Etc Manager. Edit the exclusions in its settings.\n";
    for (const auto& pattern : patterns) {
        content += pattern.toUtf8() + '\n';
    }
    if (!oversized.isEmpty()) {
        content += "# Files larger than the limit\n";
        for (const auto& path : oversized) {
            content += ignorePattern(path).toUtf8() + '\n';
        }
    }
    const QString path = m_gitDir + QStringLiteral("/info/exclude");
    QFile current(path);
    if (current.open(QIODevice::ReadOnly) && current.readAll() == content) {
        return {};
    }
    return writeFile(path, content);
}

Result<QString> GitRepository::head() const
{
    const auto output =
        m_runner->run(request({QStringLiteral("rev-parse"), QStringLiteral("--verify"),
                               QStringLiteral("--quiet"), QStringLiteral("HEAD^{commit}")}));
    if (!output) {
        return std::unexpected(output.error());
    }
    if (output->exitCode > 1) {
        return fail(ErrorCode::Process,
                    QStringLiteral("Cannot read the history of %1.").arg(m_workTree),
                    output->errorText());
    }
    return QString::fromLatin1(output->standardOutput.trimmed());
}

Result<QStringList> GitRepository::trackedFiles() const
{
    return mapResult(git({QStringLiteral("ls-files"), QStringLiteral("-z")}), splitPaths);
}

Result<QList<ChangedPath>> GitRepository::pendingChanges() const
{
    const auto output =
        git({QStringLiteral("status"), QStringLiteral("--porcelain"), QStringLiteral("-z"),
             QStringLiteral("--untracked-files=all"), QStringLiteral("--no-renames"),
             QStringLiteral("--ignore-submodules=all")});
    if (!output) {
        return std::unexpected(output.error());
    }
    QList<ChangedPath> changes;
    for (const auto& record : output->split('\0')) {
        if (record.size() < 4) {
            continue;
        }
        const QStringList path = splitPaths(record.mid(3));
        // A trailing slash designates a nested repository, which is not followed.
        if (path.isEmpty() || path.first().endsWith(QLatin1Char('/'))) {
            continue;
        }
        const QByteArray state = record.left(2);
        const auto kind = state.contains('?') || state.contains('A') ? ChangeKind::Added
                          : state.contains('D')                      ? ChangeKind::Deleted
                                                                     : ChangeKind::Modified;
        changes.append({path.first(), kind});
    }
    return changes;
}

Result<QStringList> GitRepository::trackedButExcluded() const
{
    return mapResult(
        git({QStringLiteral("ls-files"), QStringLiteral("-z"), QStringLiteral("--cached"),
             QStringLiteral("--ignored"), QStringLiteral("--exclude-standard")}),
        splitPaths);
}

Status GitRepository::stage(const QStringList& paths) const
{
    return toStatus(
        git({QStringLiteral("update-index"), QStringLiteral("--add"), QStringLiteral("--remove"),
             QStringLiteral("--replace"), QStringLiteral("-z"), QStringLiteral("--stdin")},
            joinPaths(paths)));
}

Status GitRepository::unstage(const QStringList& paths) const
{
    return toStatus(git({QStringLiteral("update-index"), QStringLiteral("--force-remove"),
                         QStringLiteral("-z"), QStringLiteral("--stdin")},
                        joinPaths(paths)));
}

Status GitRepository::stageVirtualFile(const QString& path, const QByteArray& content) const
{
    const auto id = storeBlob(content);
    if (!id) {
        return std::unexpected(id.error());
    }
    const auto added =
        git({QStringLiteral("update-index"), QStringLiteral("--add"), QStringLiteral("--cacheinfo"),
             QStringLiteral("100644,%1,%2").arg(*id, path)});
    if (!added) {
        return std::unexpected(added.error());
    }
    // Otherwise "git status" would report the file as deleted.
    return toStatus(git({QStringLiteral("update-index"), QStringLiteral("--skip-worktree"), path}));
}

Result<QString> GitRepository::commit(const QByteArray& message, const QString& author,
                                      const QDateTime& time) const
{
    const auto parent = head();
    if (!parent) {
        return parent;
    }
    const auto tree = git({QStringLiteral("write-tree")});
    if (!tree) {
        return std::unexpected(tree.error());
    }
    QStringList arguments{QStringLiteral("commit-tree"), QString::fromLatin1(tree->trimmed())};
    if (!parent->isEmpty()) {
        arguments << QStringLiteral("-p") << *parent;
    }
    auto create = request(arguments, message);
    // Git refuses these characters in names, and an empty name.
    QString name = author;
    name.remove(QRegularExpression(QStringLiteral("[<>\\n\\x00-\\x1f]")));
    if (name.trimmed().isEmpty()) {
        name = QStringLiteral("unknown");
    }
    const QString email = QStringLiteral("etc-manager@localhost");
    create.environment.insert(QStringLiteral("GIT_AUTHOR_NAME"), name);
    create.environment.insert(QStringLiteral("GIT_AUTHOR_EMAIL"), email);
    create.environment.insert(QStringLiteral("GIT_AUTHOR_DATE"),
                              QStringLiteral("@%1 +0000").arg(time.toSecsSinceEpoch()));
    create.environment.insert(QStringLiteral("GIT_COMMITTER_NAME"), QStringLiteral("Etc Manager"));
    create.environment.insert(QStringLiteral("GIT_COMMITTER_EMAIL"), email);
    create.environment.insert(QStringLiteral("GIT_COMMITTER_DATE"),
                              QStringLiteral("@%1 +0000").arg(time.toSecsSinceEpoch()));
    const auto created = runChecked(*m_runner, create);
    if (!created) {
        return std::unexpected(created.error());
    }
    const QString id = QString::fromLatin1(created->standardOutput.trimmed());
    // The expected previous value protects against a concurrent commit.
    const QString previous = parent->isEmpty() ? QString(id.size(), QLatin1Char('0')) : *parent;
    return mapResult(git({QStringLiteral("update-ref"), QStringLiteral("-m"),
                          QStringLiteral("etc-manager"), QStringLiteral("HEAD"), id, previous}),
                     [&](const QByteArray&) { return id; });
}

Status GitRepository::collectGarbage() const
{
    return toStatus(
        git({QStringLiteral("gc"), QStringLiteral("--auto"), QStringLiteral("--quiet")}));
}

Result<QString> GitRepository::resolve(const QString& name) const
{
    static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._/-]{0,199}$"));
    if (!valid.match(name).hasMatch() || name.contains(QLatin1String(".."))) {
        return fail(ErrorCode::InvalidArgument,
                    QStringLiteral("\"%1\" is not a valid revision.").arg(name.left(80)));
    }
    const auto id = git({QStringLiteral("rev-parse"), QStringLiteral("--verify"),
                         QStringLiteral("--quiet"), name + QStringLiteral("^{commit}")});
    if (!id) {
        return fail(ErrorCode::NotFound,
                    QStringLiteral("The revision %1 does not exist.").arg(name));
    }
    return QString::fromLatin1(id->trimmed());
}

Result<QList<Revision>> GitRepository::log(const RevisionFilter& filter) const
{
    const auto latest = head();
    if (!latest) {
        return std::unexpected(latest.error());
    }
    if (latest->isEmpty()) {
        return QList<Revision>{};
    }
    QStringList arguments{
        QStringLiteral("log"),
        QStringLiteral("-z"),
        QStringLiteral("--no-show-signature"),
        QStringLiteral("--decorate=full"),
        QLatin1String(kLogFormat),
        QStringLiteral("--max-count=%1").arg(filter.limit),
        QStringLiteral("--skip=%1").arg(filter.skip),
        QStringLiteral("--extended-regexp"),
        QStringLiteral("--regexp-ignore-case"),
        QStringLiteral("--all-match"),
    };
    const auto grep = [&arguments](const QString& expression) {
        arguments << QStringLiteral("--grep=") + expression;
    };
    // QRegularExpression::escape() also protects letters outside of ASCII,
    // which POSIX expressions do not accept.
    const auto quote = [](const QString& text) {
        static const QRegularExpression special(QStringLiteral("([][\\\\.^$*+?(){}|])"));
        return QString(text).replace(special, QStringLiteral("\\\\1"));
    };
    if (!filter.text.isEmpty()) {
        grep(quote(filter.text));
    }
    if (!filter.user.isEmpty()) {
        grep(QStringLiteral("^Etc-Manager-(User|Login): %1 \\(").arg(quote(filter.user)));
    }
    if (!filter.process.isEmpty()) {
        grep(QStringLiteral("^Etc-Manager-Process: %1$").arg(quote(filter.process)));
    }
    if (filter.since.isValid()) {
        arguments << QStringLiteral("--since=@%1").arg(filter.since.toSecsSinceEpoch());
    }
    if (filter.until.isValid()) {
        arguments << QStringLiteral("--until=@%1").arg(filter.until.toSecsSinceEpoch());
    }
    arguments << *latest << QStringLiteral("--");
    if (!filter.path.isEmpty()) {
        arguments << filter.path;
    }
    const auto output = git(arguments);
    if (!output) {
        return std::unexpected(output.error());
    }

    return parseRecords(*output);
}

Result<Revision> GitRepository::revision(const QString& id) const
{
    const auto resolved = resolve(id);
    if (!resolved) {
        return std::unexpected(resolved.error());
    }
    const auto output =
        git({QStringLiteral("log"), QStringLiteral("-z"), QStringLiteral("--max-count=1"),
             QStringLiteral("--decorate=full"), QLatin1String(kLogFormat), *resolved});
    if (!output) {
        return std::unexpected(output.error());
    }
    return parseRecords(*output).value(0);
}

Result<int> GitRepository::revisionCount() const
{
    const auto latest = head();
    if (!latest) {
        return std::unexpected(latest.error());
    }
    if (latest->isEmpty()) {
        return 0;
    }
    return mapResult(git({QStringLiteral("rev-list"), QStringLiteral("--count"), *latest}),
                     [](const QByteArray& output) { return output.trimmed().toInt(); });
}

Result<QHash<QString, int>> GitRepository::fileActivity(const QDateTime& since) const
{
    const auto latest = head();
    if (!latest) {
        return std::unexpected(latest.error());
    }
    QHash<QString, int> counts;
    if (latest->isEmpty()) {
        return counts;
    }
    const auto output = git({QStringLiteral("log"), QStringLiteral("-z"),
                             QStringLiteral("--name-only"), QStringLiteral("--no-renames"),
                             QStringLiteral("--format="), QStringLiteral("--min-parents=1"),
                             QStringLiteral("--since=@%1").arg(since.toSecsSinceEpoch()), *latest});
    if (!output) {
        return std::unexpected(output.error());
    }
    for (const auto& path : splitPaths(*output)) {
        ++counts[path.trimmed()];
    }
    counts.remove(QString());
    return counts;
}

Result<QList<FileChange>> GitRepository::changes(const QString& from, const QString& to) const
{
    const QStringList common{QStringLiteral("-r"), QStringLiteral("-z"),
                             QStringLiteral("--no-renames"), from, to};
    const auto names =
        git(QStringList{QStringLiteral("diff-tree"), QStringLiteral("--name-status")} + common);
    if (!names) {
        return std::unexpected(names.error());
    }
    const auto counts =
        git(QStringList{QStringLiteral("diff-tree"), QStringLiteral("--numstat")} + common);
    if (!counts) {
        return std::unexpected(counts.error());
    }

    QMap<QString, FileChange> changes;
    const auto fields = names->split('\0');
    for (qsizetype i = 0; i + 1 < fields.size(); i += 2) {
        FileChange change;
        change.path = QString::fromUtf8(fields.at(i + 1));
        change.kind = fields.at(i) == "A"   ? ChangeKind::Added
                      : fields.at(i) == "D" ? ChangeKind::Deleted
                                            : ChangeKind::Modified;
        changes.insert(change.path, change);
    }
    for (const auto& record : counts->split('\0')) {
        const auto first = record.indexOf('\t');
        const auto second = record.indexOf('\t', first + 1);
        const auto found = changes.find(QString::fromUtf8(record.mid(second + 1)));
        if (first < 0 || second < 0 || found == changes.end()) {
            continue;
        }
        const auto number = [](const QByteArray& text) { return text == "-" ? -1 : text.toInt(); };
        found->added = number(record.left(first));
        found->removed = number(record.mid(first + 1, second - first - 1));
    }

    // Permissions are compared with the metadata of both revisions.
    const auto before = manifest(from);
    const auto after = manifest(to);
    if (!before || !after) {
        return std::unexpected(before ? after.error() : before.error());
    }
    changes.remove(QLatin1String(Manifest::kFileName));
    for (const auto& path : before->differences(*after)) {
        if (!changes.contains(path)) {
            changes.insert(path, FileChange{path, ChangeKind::Permissions});
        }
    }
    for (auto& change : changes) {
        const auto old = before->entries().constFind(change.path);
        const auto now = after->entries().constFind(change.path);
        const bool hasOld = old != before->entries().cend();
        const bool hasNow = now != after->entries().cend();
        change.attributesBefore = hasOld ? old->describe() : QString();
        change.attributesAfter = hasNow ? now->describe() : QString();
        const bool oldPublic = change.kind == ChangeKind::Added || before->isPublic(change.path);
        const bool nowPublic = change.kind == ChangeKind::Deleted || after->isPublic(change.path);
        change.sensitive = !oldPublic || !nowPublic;
    }
    return changes.values();
}

Result<QByteArray> GitRepository::diff(const QString& from, const QString& to,
                                       const QStringList& paths, bool includeBinary) const
{
    QStringList arguments{QStringLiteral("diff"),          QStringLiteral("--no-color"),
                          QStringLiteral("--no-ext-diff"), QStringLiteral("--no-textconv"),
                          QStringLiteral("--no-renames"),  QStringLiteral("--full-index")};
    if (includeBinary) {
        arguments << QStringLiteral("--binary");
    }
    arguments << from << to << QStringLiteral("--");
    auto command = request(arguments + paths);
    if (paths.isEmpty()) {
        command.environment.remove(QStringLiteral("GIT_LITERAL_PATHSPECS"));
        command.arguments << QStringLiteral(".")
                          << QStringLiteral(":(exclude)%1").arg(QLatin1String(Manifest::kFileName));
    }
    return mapResult(runChecked(*m_runner, command),
                     [](const ProcessOutput& output) { return output.standardOutput; });
}

Result<QByteArray> GitRepository::formatPatch(const QString& id) const
{
    auto command = request(
        {QStringLiteral("format-patch"), QStringLiteral("--stdout"), QStringLiteral("--root"),
         QStringLiteral("--no-ext-diff"), QStringLiteral("--no-textconv"),
         QStringLiteral("--no-renames"), QStringLiteral("--binary"), QStringLiteral("--full-index"),
         QStringLiteral("--no-signature"), QStringLiteral("--max-count=1"), id,
         QStringLiteral("--"), QStringLiteral("."),
         QStringLiteral(":(exclude)%1").arg(QLatin1String(Manifest::kFileName))});
    command.environment.remove(QStringLiteral("GIT_LITERAL_PATHSPECS"));
    return mapResult(runChecked(*m_runner, command),
                     [](const ProcessOutput& output) { return output.standardOutput; });
}

Result<QByteArray> GitRepository::diffBlobs(const QString& before, const QString& after) const
{
    return git({QStringLiteral("diff"), QStringLiteral("--no-color"),
                QStringLiteral("--no-ext-diff"), QStringLiteral("--no-textconv"), before, after});
}

Result<QMap<QString, TreeEntry>> GitRepository::tree(const QString& id) const
{
    const auto output = git({QStringLiteral("ls-tree"), QStringLiteral("-r"), QStringLiteral("-z"),
                             QStringLiteral("--full-tree"), id});
    if (!output) {
        return std::unexpected(output.error());
    }
    QMap<QString, TreeEntry> entries;
    for (const auto& record : output->split('\0')) {
        // "<mode> SP <type> SP <object> TAB <path>"
        const auto tab = record.indexOf('\t');
        const auto fields = record.left(tab).split(' ');
        const QString path = QString::fromUtf8(record.mid(tab + 1));
        if (tab > 0 && fields.size() == 3 && fields.at(1) == "blob" &&
            path != QLatin1String(Manifest::kFileName)) {
            entries.insert(path,
                           {QString::fromLatin1(fields.at(0)), QString::fromLatin1(fields.at(2))});
        }
    }
    return entries;
}

Result<Manifest> GitRepository::manifest(const QString& id) const
{
    const auto output =
        m_runner->run(request({QStringLiteral("cat-file"), QStringLiteral("blob"),
                               id + QLatin1Char(':') + QLatin1String(Manifest::kFileName)}));
    if (!output) {
        return std::unexpected(output.error());
    }
    // Revisions made by other programs have no metadata.
    return output->succeeded() ? Manifest::parse(output->standardOutput) : Manifest{};
}

Result<QByteArray> GitRepository::blob(const QString& id) const
{
    return git({QStringLiteral("cat-file"), QStringLiteral("blob"), id});
}

Result<QString> GitRepository::storeBlob(const QByteArray& content) const
{
    return mapResult(
        git({QStringLiteral("hash-object"), QStringLiteral("-w"), QStringLiteral("--stdin")},
            content),
        [](const QByteArray& id) { return QString::fromLatin1(id.trimmed()); });
}

Result<std::optional<QByteArray>> GitRepository::merge(const QString& current, const QString& base,
                                                       const QString& other) const
{
    // The temporary files stay inside the protected directory of the history.
    const QTemporaryDir directory(m_gitDir + QStringLiteral("/merge-XXXXXX"));
    QStringList files;
    for (const auto& id : {current, base, other}) {
        const auto content = blob(id);
        if (!content) {
            return std::unexpected(content.error());
        }
        files.append(directory.filePath(QString::number(files.size())));
        if (const auto status = writeFile(files.last(), *content); !status) {
            return std::unexpected(status.error());
        }
    }
    const auto output = m_runner->run(request(
        QStringList{QStringLiteral("merge-file"), QStringLiteral("-p"), QStringLiteral("--quiet")} +
        files));
    if (!output) {
        return std::unexpected(output.error());
    }
    // The exit code is the number of conflicts, or 255 for binary files.
    return output->succeeded() ? std::optional(output->standardOutput) : std::nullopt;
}

Status GitRepository::addTag(const QString& name, const QString& id) const
{
    static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]{0,99}$"));
    static const QRegularExpression hexadecimal(QStringLiteral("^[0-9a-f]{4,64}$"));
    if (!valid.match(name).hasMatch() || name.contains(QLatin1String("..")) ||
        name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1String(".lock")) ||
        name == QLatin1String("HEAD") || hexadecimal.match(name).hasMatch()) {
        return fail(ErrorCode::InvalidArgument,
                    QStringLiteral("A tag contains only letters, digits, dots, hyphens and "
                                   "underscores, and does not look like a revision identifier."));
    }
    const auto output = m_runner->run(request({QStringLiteral("tag"), name, id}));
    if (!output) {
        return std::unexpected(output.error());
    }
    if (!output->succeeded()) {
        return fail(ErrorCode::Conflict, QStringLiteral("Cannot create the tag %1.").arg(name),
                    output->errorText());
    }
    return {};
}

Status GitRepository::removeTag(const QString& name) const
{
    const auto output = m_runner->run(
        request({QStringLiteral("tag"), QStringLiteral("--delete"), QStringLiteral("--"), name}));
    if (!output) {
        return std::unexpected(output.error());
    }
    if (!output->succeeded()) {
        return fail(ErrorCode::NotFound, QStringLiteral("The tag %1 does not exist.").arg(name));
    }
    return {};
}

} // namespace etcmgr
