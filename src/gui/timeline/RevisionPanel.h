/// @file RevisionPanel.h
/// Author, files, differences and actions of a revision or of a comparison.
#pragma once

#include "gui/AppContext.h"

#include <QWidget>

class QLabel;
class QMenu;
class QStackedWidget;
class QToolButton;
class QTreeWidget;

namespace etcmgr {

class DiffView;

class RevisionPanel final : public QWidget
{
    Q_OBJECT

public:
    explicit RevisionPanel(AppContext& context, QWidget* parent = nullptr);

    /// Shows one revision, compared with the previous one.
    void showRevision(const Revision& revision);
    /// Compares two revisions, the oldest first.
    void showComparison(const Revision& from, const Revision& to);
    void clear();

    [[nodiscard]] QString currentPath() const;
    [[nodiscard]] DiffView* diffView() const { return m_diff; }
    [[nodiscard]] QTreeWidget* fileList() const { return m_files; }

public slots:
    void revert(const QStringList& paths = {});
    void restore(const QStringList& paths = {});
    /// Puts files back to their state before the revision.
    void restorePrevious(const QStringList& paths);
    void savePatch(const QStringList& paths = {});
    void openExternal(const QStringList& paths = {});
    void editTag();
    void copyIdentifier();

signals:
    void historyRequested(const QString& path);
    void messageRequested(const QString& text);

private:
    [[nodiscard]] QWidget* createActions();
    void loadFiles();
    void setFiles(const QList<FileChange>& files);
    void showCurrentFile();
    void loadDiff();
    void showFileMenu(const QPoint& position);
    void addComparisonActions(QMenu& menu, const QStringList& paths);
    void startComparison(const ComparisonTool& tool, const QStringList& paths);
    void openRestoreDialog(const QString& id, const QStringList& paths, bool revert);
    [[nodiscard]] QJsonObject range() const;

    AppContext& m_context;
    Revision m_from;
    Revision m_to;
    bool m_comparison{false};
    int m_generation{0};

    QStackedWidget* m_stack{nullptr};
    QLabel* m_title{nullptr};
    QLabel* m_details{nullptr};
    QLabel* m_command{nullptr};
    QToolButton* m_revert{nullptr};
    QToolButton* m_restore{nullptr};
    QToolButton* m_external{nullptr};
    QToolButton* m_tag{nullptr};
    QTreeWidget* m_files{nullptr};
    QStackedWidget* m_diffStack{nullptr};
    DiffView* m_diff{nullptr};
};

} // namespace etcmgr
