#include "gui/pages/DirectoriesPage.h"

#include "gui/dialogs/Dialogs.h"

#include <QCheckBox>
#include <QLocale>
#include <QMessageBox>

namespace etcmgr {

DirectoriesPage::DirectoriesPage(AppContext& context, QWidget* parent)
    : ScrollPage(tr("Directories"),
                 tr("Each directory has its own history. Subdirectories are included."), parent),
      m_context(context), m_list(new QVBoxLayout)
{
    m_list->setSpacing(12);
    body()->addLayout(m_list);
    auto* add = primaryButton(tr("Monitor another directory…"));
    connect(add, &QPushButton::clicked, this, &DirectoriesPage::addDirectory);
    body()->addWidget(add, 0, Qt::AlignLeft);
    body()->addStretch();
    connect(&context, &AppContext::statusChanged, this, &DirectoriesPage::rebuild);
    rebuild();
}

void DirectoriesPage::rebuild()
{
    clearLayout(m_list);
    for (const auto& entry : m_context.status().directories) {
        auto* card = new Card(entry.directory.name);
        const QLocale locale;
        if (entry.directory.name != entry.directory.path) {
            card->body()->addWidget(textLabel(entry.directory.path));
        }
        QStringList facts{entry.watching ? tr("Monitored") : tr("Not monitored"),
                          tr("Files: %1").arg(locale.toString(entry.trackedFiles)),
                          tr("Revisions: %1").arg(locale.toString(entry.revisions))};
        if (entry.lastChange.isValid()) {
            facts.append(tr("Latest: %1")
                             .arg(locale.toString(entry.lastChange.toLocalTime(),
                                                  QStringLiteral("d MMM yyyy, HH:mm"))));
        }
        card->body()->addWidget(mutedLabel(facts.join(QStringLiteral("  ·  "))));
        auto* history = mutedLabel(entry.directory.gitDir);
        history->setObjectName(QStringLiteral("mono"));
        history->setToolTip(tr("Location of the Git repository, readable only by root"));
        history->setTextInteractionFlags(Qt::TextSelectableByMouse);
        card->body()->addWidget(history);
        if (!entry.problem.isEmpty()) {
            auto* problem = textLabel(entry.problem);
            problem->setObjectName(QStringLiteral("errorText"));
            card->body()->addWidget(problem);
        }
        auto* actions = new QHBoxLayout;
        auto* open = new QPushButton(tr("Open the timeline"));
        connect(open, &QPushButton::clicked, this,
                [this, id = entry.directory.id] { emit timelineRequested(id); });
        auto* remove = new QPushButton(tr("Stop monitoring…"));
        connect(remove, &QPushButton::clicked, this,
                [this, directory = entry.directory] { removeDirectory(directory); });
        actions->addWidget(open);
        actions->addWidget(remove);
        actions->addStretch();
        card->body()->addLayout(actions);
        m_list->addWidget(card);
    }
}

void DirectoriesPage::addDirectory()
{
    auto* dialog = new AddDirectoryDialog(m_context, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, this,
            [this] { emit messageRequested(tr("The directory is now monitored.")); });
    dialog->open();
}

void DirectoriesPage::removeDirectory(const Directory& directory)
{
    QMessageBox box(QMessageBox::Question, tr("Stop monitoring"),
                    tr("Stop monitoring %1?").arg(directory.path), QMessageBox::Cancel, this);
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(tr("The files of the directory are not modified. The history is kept "
                              "and continues if you add the directory again."));
    auto* erase = new QCheckBox(tr("Also delete the history permanently"));
    box.setCheckBox(erase);
    auto* stop = box.addButton(tr("Stop monitoring"), QMessageBox::AcceptRole);
    box.exec();
    if (box.clickedButton() != stop) {
        return;
    }
    m_context.request(QStringLiteral("remove-directory"),
                      {{"directory", directory.id}, {"deleteHistory", erase->isChecked()}}, this,
                      [this, path = directory.path](const Result<QJsonValue>& reply) {
                          if (!reply) {
                              showError(this, reply.error());
                          } else {
                              emit messageRequested(tr("%1 is not monitored anymore.").arg(path));
                          }
                      });
}

} // namespace etcmgr
