#include "gui/Theme.h"

#include <QApplication>
#include <QStandardPaths>

#include <gmock/gmock.h>

int main(int argc, char* argv[])
{
    QStandardPaths::setTestModeEnabled(true); // Private QSettings files.
    QApplication application(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("etc-manager-linux-test"));
    QApplication::setApplicationName(QStringLiteral("test"));
    etcmgr::Theme::apply(application, etcmgr::ThemeMode::Light);
    testing::InitGoogleMock(&argc, argv);
    return RUN_ALL_TESTS();
}
