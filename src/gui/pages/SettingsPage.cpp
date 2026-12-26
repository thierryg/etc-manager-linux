#include "gui/pages/SettingsPage.h"

#include "gui/Preferences.h"
#include "gui/Theme.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QFormLayout>
#include <QPlainTextEdit>
#include <QSpinBox>

namespace etcmgr {

SettingsPage::SettingsPage(AppContext& context, QWidget* parent)
    : ScrollPage(tr("Settings"),
                 tr("The first three groups concern only you. The last one concerns the service."),
                 parent),
      m_context(context)
{
    addAppearance();
    addTray();
    addComparison();
    addMonitoring();
    body()->addStretch();
    connect(&context, &AppContext::statusChanged, this, &SettingsPage::loadService);
    loadService();
}

void SettingsPage::addAppearance()
{
    auto* card = new Card(tr("Theme"));
    auto* theme = new CalmComboBox;
    theme->setObjectName(QStringLiteral("theme"));
    theme->addItems({tr("Same as the desktop"), tr("Light"), tr("Dark")});
    theme->setCurrentIndex(static_cast<int>(Theme::savedMode()));
    connect(theme, &QComboBox::activated, this, [this](int index) {
        Theme::saveMode(static_cast<ThemeMode>(index));
        emit themeChanged();
    });
    card->body()->addWidget(theme, 0, Qt::AlignLeft);
    body()->addWidget(card);
}

void SettingsPage::addTray()
{
    auto* card =
        new Card(tr("Tray icon"),
                 tr("The service records the changes even when this application is closed."));
    const auto preferences = Preferences::load();
    const auto addOption = [&](const QString& text, bool checked, auto handler) {
        auto* box = new QCheckBox(text);
        box->setChecked(checked);
        connect(box, &QCheckBox::toggled, this, handler);
        card->body()->addWidget(box);
        return box;
    };
    addOption(tr("Notify each change"), preferences.notifications, [this](bool on) {
        auto current = Preferences::load();
        current.notifications = on;
        current.save();
        emit preferencesChanged();
    });
    addOption(tr("Stay in the tray when the window is closed"), preferences.closeToTray,
              [this](bool on) {
                  auto current = Preferences::load();
                  current.closeToTray = on;
                  current.save();
                  emit preferencesChanged();
              });
    addOption(tr("Start the tray icon when I log in"), Autostart::isEnabled(), [this](bool on) {
        if (const auto status = Autostart::setEnabled(on, QCoreApplication::applicationFilePath());
            !status) {
            showError(this, status.error());
        }
    });
    body()->addWidget(card);
}

void SettingsPage::addComparison()
{
    auto* card = new Card(tr("External comparison"),
                          tr("Tool opened by a double click on a file or by \"Compare in…\"."));
    const auto tools = ExternalDiff::availableTools();
    if (tools.isEmpty()) {
        card->body()->addWidget(textLabel(tr("Install the meld or kdiff3 package to use it.")));
    } else {
        auto* choice = new CalmComboBox;
        choice->setObjectName(QStringLiteral("comparisonTool"));
        for (const auto& tool : tools) {
            choice->addItem(tool.name, tool.id);
        }
        const auto selected = ExternalDiff::selectTool(tools, Preferences::load().comparisonTool);
        choice->setCurrentIndex(choice->findData(selected.id));
        connect(choice, &QComboBox::activated, this, [choice] {
            auto current = Preferences::load();
            current.comparisonTool = choice->currentData().toString();
            current.save();
        });
        card->body()->addWidget(choice, 0, Qt::AlignLeft);
    }
    body()->addWidget(card);
}

void SettingsPage::addMonitoring()
{
    auto* card = new Card(tr("Monitoring service"),
                          tr("Common to all directories and users. An administrator password is "
                             "required."));
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    m_quiet = new QSpinBox;
    m_quiet->setRange(1, 300);
    m_quiet->setSuffix(tr(" s"));
    m_quiet->setToolTip(tr("Changes separated by less than this delay are recorded together"));
    form->addRow(tr("Delay before recording"), m_quiet);
    m_size = new QSpinBox;
    m_size->setRange(1, 1024);
    m_size->setSuffix(tr(" MB"));
    form->addRow(tr("Ignore files larger than"), m_size);
    m_exclusions = new QPlainTextEdit;
    m_exclusions->setObjectName(QStringLiteral("exclusions"));
    m_exclusions->setMinimumHeight(150);
    m_exclusions->setToolTip(tr("One pattern per line, with the syntax of .gitignore"));
    form->addRow(tr("Excluded files"), m_exclusions);
    card->body()->addLayout(form);
    m_apply = primaryButton(tr("Apply"));
    m_apply->setObjectName(QStringLiteral("applySettings"));
    m_apply->setEnabled(false); // Enabled by the first edition.
    connect(m_apply, &QPushButton::clicked, this, &SettingsPage::applyService);
    card->body()->addWidget(m_apply, 0, Qt::AlignLeft);
    body()->addWidget(card);
    const auto update = [this] { m_apply->setEnabled(!(editedSettings() == m_loaded)); };
    connect(m_quiet, &QSpinBox::valueChanged, this, update);
    connect(m_size, &QSpinBox::valueChanged, this, update);
    connect(m_exclusions, &QPlainTextEdit::textChanged, this, update);
}

Settings SettingsPage::editedSettings() const
{
    Settings settings;
    settings.quietSeconds = m_quiet->value();
    settings.maximumFileMegabytes = m_size->value();
    settings.exclusions.clear();
    for (const auto& line : m_exclusions->toPlainText().split(QLatin1Char('\n'))) {
        if (!line.trimmed().isEmpty()) {
            settings.exclusions.append(line.trimmed());
        }
    }
    return settings;
}

void SettingsPage::loadService()
{
    // The status is refreshed after each change: an edition in progress is kept.
    const auto& current = m_context.status().settings;
    if (m_apply->isEnabled() && current == m_loaded) {
        return;
    }
    m_loaded = current;
    m_quiet->setValue(current.quietSeconds);
    m_size->setValue(current.maximumFileMegabytes);
    m_exclusions->setPlainText(current.exclusions.join(QLatin1Char('\n')));
    m_apply->setEnabled(false);
}

void SettingsPage::applyService()
{
    m_apply->setEnabled(false);
    m_context.request(QStringLiteral("configure"), {{"settings", toJson(editedSettings())}}, this,
                      [this](const Result<QJsonValue>& reply) {
                          if (!reply) {
                              m_apply->setEnabled(true);
                              showError(this, reply.error());
                          } else {
                              emit messageRequested(tr("The settings of the service were saved."));
                          }
                      });
}

} // namespace etcmgr
