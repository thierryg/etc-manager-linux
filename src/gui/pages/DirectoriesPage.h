/// @file DirectoriesPage.h
/// List of the monitored directories.
#pragma once

#include "gui/AppContext.h"
#include "gui/widgets/Widgets.h"

namespace etcmgr {

class DirectoriesPage final : public ScrollPage
{
    Q_OBJECT

public:
    explicit DirectoriesPage(AppContext& context, QWidget* parent = nullptr);

public slots:
    void addDirectory();

signals:
    void timelineRequested(const QString& directory);
    void messageRequested(const QString& text);

private:
    void rebuild();
    void removeDirectory(const Directory& directory);

    AppContext& m_context;
    QVBoxLayout* m_list;
};

} // namespace etcmgr
