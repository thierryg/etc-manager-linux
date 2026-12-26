#include "gui/timeline/RevisionPanel.h"

#include "gui/Preferences.h"
#include "gui/Theme.h"
#include "gui/dialogs/Dialogs.h"
#include "gui/widgets/DiffView.h"
#include "gui/widgets/Widgets.h"

#include <QClipboard>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHeaderView>
#include <QInputDialog>
#include <QLocale>
#include <QMenu>
#include <QSaveFile>
#include <QSplitter>
#include <QStackedWidget>
#include <QTreeWidget>

namespace etcmgr {
namespace {

constexpr int kChangeRole = Qt::UserRole;

/// Page with a centered text and an optional button.
QWidget* messagePage(const QString& icon, const QString& text, QWidget* action = nullptr)
{
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->addStretch();
    auto* image = new QLabel;
    image->setPixmap(Theme::icon(icon, &Theme::Colors::muted).pixmap(36, 36));
    image->setAlignment(Qt::AlignCenter);
    layout->addWidget(image);
    auto* label = mutedLabel(text);
    label->setAlignment(Qt::AlignCenter);
    layout->addWidget(label);
    if (action != nullptr) {
        layout->addWidget(action, 0, Qt::AlignCenter);
    }
    layout->addStretch();
    return page;
}

} // namespace

RevisionPanel::RevisionPanel(AppContext& context, QWidget* parent)
    : QWidget(parent), m_context(context), m_stack(new QStackedWidget)
{
    setObjectName(QStringLiteral("details"));
    setAttribute(Qt::WA_StyledBackground);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(m_stack);
    m_stack->addWidget(messagePage(QStringLiteral("timeline"),
                                   tr("Select a change to see who made it and what it contains.\n"
                                      "Select two changes with Ctrl to compare them.")));

    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* header = new QVBoxLayout;
    header->setContentsMargins(18, 14, 18, 10);
    header->setSpacing(6);
    m_title = textLabel({});
    m_title->setObjectName(QStringLiteral("pageTitle"));
    m_title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    header->addWidget(m_title);
    m_details = mutedLabel({});
    m_details->setTextInteractionFlags(Qt::TextSelectableByMouse);
    header->addWidget(m_details);
    m_command = textLabel({});
    m_command->setObjectName(QStringLiteral("mono"));
    m_command->setTextInteractionFlags(Qt::TextSelectableByMouse);
    header->addWidget(m_command);
    header->addWidget(createActions());
    layout->addLayout(header);

    m_files = new QTreeWidget;
    m_files->setObjectName(QStringLiteral("files"));
    m_files->setColumnCount(3);
    m_files->setHeaderHidden(true);
    m_files->setRootIsDecorated(false);
    m_files->setUniformRowHeights(true);
    m_files->setContextMenuPolicy(Qt::CustomContextMenu);
    m_files->setAccessibleName(tr("Files"));
    m_files->header()->setStretchLastSection(false);
    m_files->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_files->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_files->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    connect(m_files, &QTreeWidget::currentItemChanged, this, &RevisionPanel::showCurrentFile);
    connect(m_files, &QTreeWidget::customContextMenuRequested, this, &RevisionPanel::showFileMenu);
    connect(m_files, &QTreeWidget::itemDoubleClicked, this,
            [this] { openExternal({currentPath()}); });

    m_diff = new DiffView;
    m_diffStack = new QStackedWidget;
    m_diffStack->addWidget(m_diff);
    auto* unlock = new QPushButton(tr("Show the content…"));
    connect(unlock, &QPushButton::clicked, this, &RevisionPanel::loadDiff);
    m_diffStack->addWidget(messagePage(
        QStringLiteral("lock"),
        tr("This file is not readable by every user. An administrator password is required."),
        unlock));

    auto* splitter = new QSplitter(Qt::Vertical);
    splitter->setHandleWidth(1);
    splitter->setChildrenCollapsible(false);
    splitter->addWidget(m_files);
    splitter->addWidget(m_diffStack);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({130, 400});
    layout->addWidget(splitter, 1);
    m_stack->addWidget(page);
}

QWidget* RevisionPanel::createActions()
{
    auto* holder = new QWidget;
    auto* row = new FlowLayout(holder, 4);
    row->setContentsMargins(0, 0, 0, 0);
    const auto add = [&](const QString& icon, const QString& text, const QString& toolTip) {
        auto* button = iconButton(icon, text, toolTip);
        row->addWidget(button);
        return button;
    };
    m_revert = add(QStringLiteral("revert"), tr("Revert"),
                   tr("Undo only this change, and keep the later ones"));
    m_restore = add(QStringLiteral("restore"), tr("Restore"),
                    tr("Put the whole directory back to this moment"));
    auto* patch = add(QStringLiteral("patch"), tr("Save patch"),
                      tr("Save the differences for git apply, git am or patch"));
    m_external = add(QStringLiteral("compare"), tr("Compare in…"),
                     tr("Open the differences in Meld or KDiff3"));
    m_tag = add(QStringLiteral("tag"), tr("Tag"), tr("Give a name to this moment"));
    auto* copy = add(QStringLiteral("copy"), tr("Copy ID"), tr("Copy the Git identifier"));
    connect(m_revert, &QToolButton::clicked, this, [this] { revert(); });
    connect(m_restore, &QToolButton::clicked, this, [this] { restore(); });
    connect(patch, &QToolButton::clicked, this, [this] { savePatch(); });
    connect(m_tag, &QToolButton::clicked, this, &RevisionPanel::editTag);
    connect(copy, &QToolButton::clicked, this, &RevisionPanel::copyIdentifier);

    m_external->setPopupMode(QToolButton::MenuButtonPopup);
    auto* menu = new QMenu(m_external);
    // The menu is filled when it opens: a tool can be installed meanwhile.
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
        menu->clear();
        addComparisonActions(*menu, {});
    });
    m_external->setMenu(menu);
    connect(m_external, &QToolButton::clicked, this, [this] { openExternal(); });
    return holder;
}

void RevisionPanel::clear()
{
    ++m_generation;
    m_stack->setCurrentIndex(0);
    m_files->clear();
}

void RevisionPanel::showRevision(const Revision& revision)
{
    m_comparison = false;
    m_from = Revision{revision.parent()};
    m_to = revision;
    m_title->setText(revision.subject);

    const auto& actor = revision.actor;
    QStringList details{QLocale().toString(revision.time, QStringLiteral("d MMMM yyyy, HH:mm:ss")),
                        authorText(revision)};
    if (actor.isKnown()) {
        details.append(tr("process %1").arg(actor.pid));
        if (!actor.loginUser.isEmpty() && actor.loginUser != actor.user) {
            details.append(tr("running as %1").arg(actor.user));
        }
        if (!actor.ancestry.isEmpty()) {
            details.append(tr("started by %1").arg(actor.ancestry.join(QStringLiteral(" < "))));
        }
    }
    details.append(sourceLabel(revision.source));
    details.append(revision.id.left(10));
    m_details->setText(details.join(QStringLiteral("  ·  ")));
    const QString extra = !revision.note.isEmpty() && revision.note != revision.subject
                              ? revision.note
                              : actor.commandLine;
    m_command->setText(extra);
    m_command->setVisible(!extra.isEmpty());

    m_revert->setVisible(!revision.parents.isEmpty());
    m_restore->show();
    m_tag->show();
    m_stack->setCurrentIndex(1);
    loadFiles();
}

void RevisionPanel::showComparison(const Revision& from, const Revision& to)
{
    m_comparison = true;
    m_from = from;
    m_to = to;
    const auto when = [](const Revision& revision) {
        return QLocale().toString(revision.time, QStringLiteral("d MMM yyyy, HH:mm:ss"));
    };
    m_title->setText(tr("Comparison of two moments"));
    m_details->setText(
        tr("From %1 (%2) to %3 (%4)").arg(when(from), from.id.left(10), when(to), to.id.left(10)));
    m_command->hide();
    m_revert->hide();
    m_restore->hide();
    m_tag->hide();
    m_stack->setCurrentIndex(1);
    loadFiles();
}

QJsonObject RevisionPanel::range() const
{
    return {{"from", m_from.id}, {"to", m_to.id}};
}

void RevisionPanel::loadFiles()
{
    const int generation = ++m_generation;
    m_files->clear();
    m_diffStack->setCurrentIndex(0);
    m_diff->setMessage(tr("Loading…"));
    m_context.request(QStringLiteral("compare"), range(), this,
                      [this, generation](const Result<QJsonValue>& reply) {
                          if (generation != m_generation) {
                              return;
                          }
                          if (!reply) {
                              m_diff->setMessage(reply.error().fullText());
                              return;
                          }
                          setFiles(listFromJson<FileChange>(*reply));
                      });
}

void RevisionPanel::setFiles(const QList<FileChange>& files)
{
    for (const auto& file : files) {
        auto* item = new QTreeWidgetItem(m_files);
        item->setText(0, kindLabel(file.kind));
        item->setForeground(0, kindColor(file.kind));
        item->setText(1, file.path);
        item->setToolTip(1, file.path);
        if (file.sensitive) {
            item->setIcon(1, Theme::icon(QStringLiteral("lock"), &Theme::Colors::muted));
        }
        if (file.kind == ChangeKind::Permissions) {
            item->setText(
                2, QStringLiteral("%1 → %2").arg(file.attributesBefore, file.attributesAfter));
        } else if (file.added < 0) {
            item->setText(2, tr("binary"));
        } else {
            item->setText(2, QStringLiteral("+%1  −%2").arg(file.added).arg(file.removed));
        }
        item->setForeground(2, Theme::colors().muted);
        item->setData(0, kChangeRole, QVariant::fromValue(file));
    }
    if (files.isEmpty()) {
        m_diff->setMessage(tr("No file was changed."));
    } else {
        m_files->setCurrentItem(m_files->topLevelItem(0));
    }
}

QString RevisionPanel::currentPath() const
{
    const auto* item = m_files->currentItem();
    return item != nullptr ? item->text(1) : QString();
}

void RevisionPanel::showCurrentFile()
{
    const auto* item = m_files->currentItem();
    if (item == nullptr) {
        return;
    }
    const auto change = item->data(0, kChangeRole).value<FileChange>();
    if (change.kind == ChangeKind::Permissions) {
        m_diffStack->setCurrentIndex(0);
        m_diff->setMessage(tr("The content is identical. Mode and owner before: %1. After: %2.")
                               .arg(change.attributesBefore, change.attributesAfter));
    } else if (change.sensitive) {
        // The password is asked only when the user wants to see the content.
        m_diffStack->setCurrentIndex(1);
    } else {
        loadDiff();
    }
}

void RevisionPanel::loadDiff()
{
    const QString path = currentPath();
    QJsonObject arguments = range();
    arguments[QLatin1String("path")] = path;
    m_context.request(QStringLiteral("diff"), arguments, this,
                      [this, path, generation = m_generation](const Result<QJsonValue>& reply) {
                          if (generation != m_generation || path != currentPath()) {
                              return; // Another file was selected meanwhile.
                          }
                          if (!reply) {
                              if (reply.error().code != ErrorCode::Denied) {
                                  m_diffStack->setCurrentIndex(0);
                                  m_diff->setMessage(reply.error().fullText());
                              }
                              return;
                          }
                          m_diffStack->setCurrentIndex(0);
                          m_diff->setDiff((*reply)[QLatin1String("text")].toString(),
                                          (*reply)[QLatin1String("truncated")].toBool());
                      });
}

void RevisionPanel::showFileMenu(const QPoint& position)
{
    const auto* item = m_files->itemAt(position);
    if (item == nullptr) {
        return;
    }
    const QStringList paths{item->text(1)};
    const auto change = item->data(0, kChangeRole).value<FileChange>();
    QMenu menu(this);
    if (!m_comparison) {
        if (!m_to.parents.isEmpty()) {
            menu.addAction(Theme::icon(QStringLiteral("revert")), tr("Revert this file…"), this,
                           [this, paths] { revert(paths); });
        }
        menu.addAction(Theme::icon(QStringLiteral("restore")),
                       change.kind == ChangeKind::Deleted ? tr("Delete the file again…")
                                                          : tr("Restore this version…"),
                       this, [this, paths] { restore(paths); });
        if (!m_to.parents.isEmpty() && change.kind != ChangeKind::Added) {
            menu.addAction(tr("Restore the previous version…"), this,
                           [this, paths] { restorePrevious(paths); });
        }
        menu.addSeparator();
    }
    if (change.kind != ChangeKind::Permissions) {
        addComparisonActions(menu, paths);
        menu.addAction(Theme::icon(QStringLiteral("patch")), tr("Save the patch of this file…"),
                       this, [this, paths] { savePatch(paths); });
    }
    menu.addAction(Theme::icon(QStringLiteral("history")), tr("History of this file"), this,
                   [this, paths] { emit historyRequested(paths.first()); });
    menu.addAction(Theme::icon(QStringLiteral("copy")), tr("Copy the path"), this, [this, paths] {
        QGuiApplication::clipboard()->setText(m_context.directory().path + QLatin1Char('/') +
                                              paths.first());
    });
    menu.exec(m_files->viewport()->mapToGlobal(position));
}

void RevisionPanel::addComparisonActions(QMenu& menu, const QStringList& paths)
{
    const auto tools = ExternalDiff::availableTools();
    for (const auto& tool : tools) {
        menu.addAction(Theme::icon(QStringLiteral("compare")), tr("Compare in %1").arg(tool.name),
                       this, [this, tool, paths] { startComparison(tool, paths); });
    }
    if (tools.isEmpty()) {
        menu.addAction(tr("Install meld or kdiff3 to compare"))->setEnabled(false);
    }
}

void RevisionPanel::openExternal(const QStringList& paths)
{
    const auto tool = ExternalDiff::selectTool(ExternalDiff::availableTools(),
                                               Preferences::load().comparisonTool);
    if (tool.program.isEmpty()) {
        showError(this,
                  {ErrorCode::NotFound,
                   tr("No comparison tool is installed. Install the meld or kdiff3 package.")});
        return;
    }
    startComparison(tool, paths);
}

void RevisionPanel::startComparison(const ComparisonTool& tool, const QStringList& paths)
{
    QJsonObject arguments = range();
    arguments[QLatin1String("paths")] = QJsonArray::fromStringList(paths);
    const QString before = m_from.id.isEmpty() ? QStringLiteral("empty") : m_from.id.left(10);
    const QString after = m_to.id.left(10);
    m_context.request(QStringLiteral("versions"), arguments, this,
                      [this, tool, before, after](const Result<QJsonValue>& reply) {
                          if (!reply) {
                              showError(this, reply.error());
                              return;
                          }
                          const auto status = m_context.externalDiff.open(
                              tool, listFromJson<FileVersions>(*reply), before, after);
                          if (!status) {
                              showError(this, status.error());
                          } else {
                              emit messageRequested(tr("%1 is starting.").arg(tool.name));
                          }
                      });
}

void RevisionPanel::revert(const QStringList& paths)
{
    openRestoreDialog(m_to.id, paths, true);
}

void RevisionPanel::restore(const QStringList& paths)
{
    openRestoreDialog(m_to.id, paths, false);
}

void RevisionPanel::restorePrevious(const QStringList& paths)
{
    openRestoreDialog(m_from.id, paths, false);
}

void RevisionPanel::openRestoreDialog(const QString& id, const QStringList& paths, bool revert)
{
    if (id.isEmpty()) {
        return;
    }
    auto* dialog = new RestoreDialog(m_context, id, paths, revert, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, this, [this] {
        emit messageRequested(tr("The files were restored. This operation can be reverted too."));
    });
    dialog->open();
}

void RevisionPanel::savePatch(const QStringList& paths)
{
    const QString suggestion =
        QStringLiteral("%1/%2-%3.patch")
            .arg(QDir::homePath(), m_context.directoryId(), m_to.id.left(10));
    const QString file = QFileDialog::getSaveFileName(this, tr("Save patch"), suggestion,
                                                      tr("Patches (*.patch *.diff)"));
    if (file.isEmpty()) {
        return;
    }
    QJsonObject arguments = range();
    arguments[QLatin1String("paths")] = QJsonArray::fromStringList(paths);
    m_context.request(
        QStringLiteral("patch"), arguments, this, [this, file](const Result<QJsonValue>& reply) {
            if (!reply) {
                showError(this, reply.error());
                return;
            }
            const QByteArray patch = QByteArray::fromBase64(reply->toString().toLatin1());
            QSaveFile output(file);
            // A patch can contain protected files: only its owner can read it.
            if (!output.open(QIODevice::WriteOnly) ||
                !output.setPermissions(QFile::ReadOwner | QFile::WriteOwner) ||
                output.write(patch) != patch.size() || !output.commit()) {
                showError(this,
                          {ErrorCode::Io, tr("Cannot write %1.").arg(file), output.errorString()});
                return;
            }
            emit messageRequested(tr("The patch was saved in %1.").arg(file));
        });
}

void RevisionPanel::editTag()
{
    bool accepted = false;
    const QString name =
        QInputDialog::getText(this, tr("Tag"),
                              tr("Name of this moment, for example before-upgrade:"),
                              QLineEdit::Normal, {}, &accepted)
            .trimmed();
    if (!accepted || name.isEmpty()) {
        return;
    }
    m_context.request(QStringLiteral("tag"), {{"id", m_to.id}, {"name", name}}, this,
                      [this, name](const Result<QJsonValue>& reply) {
                          if (!reply) {
                              showError(this, reply.error());
                          } else {
                              emit messageRequested(tr("The tag %1 was created.").arg(name));
                          }
                      });
}

void RevisionPanel::copyIdentifier()
{
    QGuiApplication::clipboard()->setText(m_to.id);
    emit messageRequested(tr("The identifier was copied."));
}

} // namespace etcmgr
