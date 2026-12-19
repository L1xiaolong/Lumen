#pragma once

#include <QFileInfo>
#include <QStringList>

namespace mvpview {

enum class LaunchMode { Workspace, Viewer, Compare };

struct LaunchIntent {
    LaunchMode mode = LaunchMode::Workspace;
    QStringList paths;
    bool valid = true;
    QFileInfo firstFile{};
};

QString localLaunchPath(const QString& argument);
LaunchIntent launchIntent(const QStringList& arguments, bool systemOpen = false);

} // namespace mvpview
