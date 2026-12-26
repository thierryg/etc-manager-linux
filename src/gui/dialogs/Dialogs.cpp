#include "gui/dialogs/Dialogs.h"

#include "gui/widgets/DiffView.h"
#include "gui/widgets/Widgets.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QRegularExpression>

namespace etcmgr {

RestoreDialog::RestoreDialog(AppContext& context, const QString& id, const QStringList& paths,
                             bool revert, QWidget* parent)
    : QDialog(parent),
      m_context(context), m_arguments{{"directory", context.directoryId()},
                                      {"id", id},
                                      {"paths", QJsonArray::fromStringList(paths)}},
      m_request(revert ? QStringLiteral("revert") : QStringLiteral("restore")),
      m_summary(textLabel(tr("Preparing…"))), m_warning(textLabel({})), m_diff(new DiffView),
      m_apply(primaryButton(revert ? tr("Revert") : tr("Restore")))
{
    setWindowTitle(revert ? tr("Revert a change") : tr("Restore files"));
    resize(760, 520);
    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(10);
    layout->addWidget(m_summary);
    m_warning->setObjectName(QStringLiteral("errorText"));
    m_warning->hide();
    layout->addWidget(m_warning);
    layout->addWidget(m_diff, 1);
    layout->addWidget(
        mutedLabel(tr("The current state is recorded first, so this operation can be undone.")));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    m_apply->setEnabled(false);
    buttons->addButton(m_apply, QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_apply, &QPushButton::clicked, this, &RestoreDialog::apply);
    preview();
}

bool RestoreDialog::isCritical(const QString& path)
{
    static const QRegularExpression pattern(QStringLiteral(
        "^(passwd|shadow|group|gshadow|sudoers|sudoers\\.d/.*|fstab|crypttab|pam\\.d/.*|"
        "nsswitch\\.conf|ssh/sshd_config.*|ld\\.so\\.conf.*|default/grub|security/.*)$"));
    return pattern.match(path).hasMatch();
}

void RestoreDialog::preview()
{
    m_context.request(
        QStringLiteral("preview-") + m_request, m_arguments, this,
        [this](const Result<QJsonValue>& reply) {
            if (!reply) {
                m_summary->setText(reply.error().message);
                m_diff->setMessage(reply.error().details);
                return;
            }
            const auto files = listFromJson<FileChange>((*reply)[QLatin1String("files")]);
            m_summary->setText(files.size() == 1
                                   ? tr("This file will change: %1").arg(files.first().path)
                                   : tr("%1 files will change.").arg(files.size()));
            QStringList critical;
            for (const auto& file : files) {
                if (isCritical(file.path)) {
                    critical.append(file.path);
                }
            }
            if (!critical.isEmpty()) {
                const QString more = critical.size() > 4 ? QStringLiteral("…") : QString();
                m_warning->setText(
                    tr("Check carefully: an error in these files can block logins or "
                       "the start of the computer. %1%2")
                        .arg(critical.mid(0, 4).join(QStringLiteral(", ")), more));
                m_warning->show();
            }
            m_diff->setDiff((*reply)[QLatin1String("text")].toString(),
                            (*reply)[QLatin1String("truncated")].toBool());
            m_apply->setEnabled(true);
            m_apply->setDefault(true);
        });
}

void RestoreDialog::apply()
{
    m_apply->setEnabled(false);
    m_context.request(m_request, m_arguments, this, [this](const Result<QJsonValue>& reply) {
        if (!reply) {
            m_apply->setEnabled(true);
            showError(this, reply.error());
            return;
        }
        accept();
    });
}

AddDirectoryDialog::AddDirectoryDialog(AppContext& context, QWidget* parent)
    : QDialog(parent), m_context(context), m_path(new QLineEdit), m_name(new QLineEdit),
      m_error(textLabel({})), m_add(primaryButton(tr("Add")))
{
    setWindowTitle(tr("Monitor another directory"));
    setMinimumWidth(460);
    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(12);
    layout->addWidget(textLabel(
        tr("Etc Manager takes a first snapshot, then records each change. The history is stored "
           "outside of this directory, which is not modified.")));
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    auto* row = new QHBoxLayout;
    m_path->setObjectName(QStringLiteral("directoryPath"));
    m_path->setPlaceholderText(QStringLiteral("/usr/local/etc"));
    auto* browse = new QPushButton(tr("Browse…"));
    row->addWidget(m_path, 1);
    row->addWidget(browse);
    form->addRow(tr("Directory"), row);
    m_name->setPlaceholderText(tr("Optional"));
    form->addRow(tr("Name"), m_name);
    layout->addLayout(form);
    m_error->setObjectName(QStringLiteral("errorText"));
    m_error->hide();
    layout->addWidget(m_error);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    buttons->addButton(m_add, QDialogButtonBox::ActionRole);
    m_add->setObjectName(QStringLiteral("addDirectory"));
    m_add->setDefault(true);
    m_add->setEnabled(false);
    layout->addWidget(buttons);

    connect(browse, &QPushButton::clicked, this, [this] {
        const QString path =
            QFileDialog::getExistingDirectory(this, windowTitle(), QStringLiteral("/"));
        if (!path.isEmpty()) {
            m_path->setText(path);
        }
    });
    connect(m_path, &QLineEdit::textChanged, this, [this](const QString& text) {
        m_error->hide();
        m_add->setEnabled(text.startsWith(QLatin1Char('/')));
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_add, &QPushButton::clicked, this, &AddDirectoryDialog::submit);
}

void AddDirectoryDialog::submit()
{
    m_add->setEnabled(false);
    m_add->setText(tr("Adding…"));
    m_context.request(QStringLiteral("add-directory"),
                      {{"path", m_path->text().trimmed()}, {"name", m_name->text()}}, this,
                      [this](const Result<QJsonValue>& reply) {
                          m_add->setText(tr("Add"));
                          m_add->setEnabled(true);
                          if (!reply) {
                              m_error->setText(reply.error().fullText());
                              m_error->show();
                              return;
                          }
                          m_context.selectDirectory(fromJson<Directory>(*reply).id);
                          accept();
                      });
}

AboutDialog::AboutDialog(QWidget* parent) : QDialog(parent)
{
    setWindowTitle(tr("About Etc Manager"));
    resize(600, 520);
    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(10);
    auto* header = new QHBoxLayout;
    header->setSpacing(14);
    auto* logo = new QLabel;
    logo->setPixmap(QApplication::windowIcon().pixmap(64, 64));
    header->addWidget(logo);
    auto* titles = new QVBoxLayout;
    auto* name = textLabel(tr("Etc Manager %1").arg(QStringLiteral(ETCMGR_VERSION)));
    name->setObjectName(QStringLiteral("pageTitle"));
    titles->addWidget(name);
    titles->addWidget(mutedLabel(tr("Records, explains and reverts the changes made in /etc")));
    header->addLayout(titles, 1);
    layout->addLayout(header);

    const QString url = QString::fromLatin1(kProjectUrl);
    auto* link = new QLabel(QStringLiteral("<a href=\"%1\">%1</a>").arg(url));
    link->setObjectName(QStringLiteral("projectLink"));
    link->setOpenExternalLinks(true);
    link->setTextInteractionFlags(Qt::TextBrowserInteraction);
    layout->addWidget(link);
    layout->addWidget(
        textLabel(tr("Built with Qt %1. License: MIT.").arg(QString::fromLatin1(qVersion()))));

    auto* license = new QPlainTextEdit;
    license->setObjectName(QStringLiteral("licenseText"));
    license->setReadOnly(true);
    QFile file(QStringLiteral(":/etc-manager/LICENSE"));
    if (file.open(QIODevice::ReadOnly)) {
        license->setPlainText(QString::fromUtf8(file.readAll()));
    }
    layout->addWidget(license, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto* aboutQt = buttons->addButton(tr("About Qt"), QDialogButtonBox::ActionRole);
    connect(aboutQt, &QPushButton::clicked, qApp, &QApplication::aboutQt);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

} // namespace etcmgr
