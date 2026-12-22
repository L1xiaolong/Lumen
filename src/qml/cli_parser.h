#pragma once

#include "qml/launch_intent.h"

#include <QString>
#include <QStringList>

namespace mvpview {

struct CliOptions {
    QString initialDirectory;
    QStringList positionalArguments;
    QString launchMode;
    QString screenshotPath;
    QString selectedPath;
    QStringList initialComparePaths;
    QStringList initialFullScreenPaths;
    QString displayMode;
    int initialFileManagerCount = 1;
    bool nativeScreenshot = false;
    bool showSettings = false;
    int settingsStartupSection = 0;
    int screenshotDelay = 1800;
    bool legacyLaunch = false;
    LaunchIntent startup;
    bool valid = true;
};

[[nodiscard]] CliOptions parseCliArguments(const QStringList& arguments, bool uiTestsActive);

} // namespace mvpview
