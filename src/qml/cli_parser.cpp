#include "qml/cli_parser.h"

#include <QFileInfo>
#include <QtGlobal>

namespace mvpview {

CliOptions parseCliArguments(const QStringList& arguments, bool uiTestsActive) {
    CliOptions options;
    for (int i = 1; i < arguments.size(); ++i) {
        const QString& arg = arguments.at(i);
        if (arg == QStringLiteral("--screenshot") && i + 1 < arguments.size()) {
            options.screenshotPath = arguments.at(++i);
        } else if (arg == QStringLiteral("--screenshot-native")) {
            options.nativeScreenshot = true;
        } else if (arg == QStringLiteral("--show-settings")) {
            options.showSettings = true;
        } else if (arg == QStringLiteral("--show-diagnostics-settings")) {
            options.showSettings = true;
            options.settingsStartupSection = 3;
        } else if (arg == QStringLiteral("--show-appearance-settings")) {
            options.showSettings = true;
            options.settingsStartupSection = 1;
        } else if (arg == QStringLiteral("--show-shortcuts-settings")) {
            options.showSettings = true;
            options.settingsStartupSection = 2;
        } else if (arg == QStringLiteral("--show-color-settings")) {
            options.showSettings = true;
            options.settingsStartupSection = 1;
        } else if (arg == QStringLiteral("--show-update-settings")) {
            options.showSettings = true;
            options.settingsStartupSection = 0;
        } else if (arg == QStringLiteral("--select") && i + 1 < arguments.size()) {
            options.selectedPath = QFileInfo(arguments.at(++i)).absoluteFilePath();
        } else if (arg == QStringLiteral("--display-mode") && i + 1 < arguments.size()) {
            options.displayMode = arguments.at(++i).toLower();
        } else if (arg == QStringLiteral("--screenshot-delay") && i + 1 < arguments.size()) {
            options.screenshotDelay = qMax(250, arguments.at(++i).toInt());
        } else if (arg == QStringLiteral("--file-managers") && i + 1 < arguments.size()) {
            options.initialFileManagerCount = qBound(1, arguments.at(++i).toInt(), 4);
        } else if (arg == QStringLiteral("--qml-fullscreen") && i + 1 < arguments.size()) {
            options.initialFullScreenPaths.append(QFileInfo(arguments.at(++i)).absoluteFilePath());
        } else if (arg == QStringLiteral("--qml-compare")) {
            while (i + 1 < arguments.size() && !arguments.at(i + 1).startsWith(QLatin1Char('-'))) {
                options.initialComparePaths.append(QFileInfo(arguments.at(++i)).absoluteFilePath());
            }
        } else if (arg == QStringLiteral("--viewer") || arg == QStringLiteral("--compare") ||
                   arg == QStringLiteral("--workspace")) {
            options.launchMode = arg;
        } else if (arg == QStringLiteral("--")) {
            options.positionalArguments.append(arguments.mid(i + 1));
            break;
        } else if (!arg.startsWith(QLatin1Char('-'))) {
            options.positionalArguments.append(arg);
        }
    }

    options.legacyLaunch = !options.initialComparePaths.isEmpty() ||
                           !options.initialFullScreenPaths.isEmpty() || options.showSettings ||
                           !options.displayMode.isEmpty() || !options.selectedPath.isEmpty() ||
                           options.initialFileManagerCount != 1 || uiTestsActive;

    if (options.launchMode.isEmpty() && options.legacyLaunch) {
        options.initialDirectory =
            options.positionalArguments.value(options.positionalArguments.size() - 1);
    } else {
        QStringList intentArgs = options.positionalArguments;
        if (!options.launchMode.isEmpty()) intentArgs.prepend(options.launchMode);
        options.startup = launchIntent(intentArgs);
        if (!options.startup.valid) {
            options.valid = false;
            return options;
        }
        if (options.startup.mode == LaunchMode::Workspace) {
            options.initialDirectory = options.startup.paths.value(0);
        } else if (options.startup.mode == LaunchMode::Compare) {
            options.initialComparePaths = options.startup.paths;
        }
    }
    return options;
}

} // namespace mvpview
