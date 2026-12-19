#include "qml/launch_intent.h"

#include "io/supported_image_formats.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QUrl>

namespace mvpview {

QString localLaunchPath(const QString& argument) {
    if (argument.isEmpty()) return {};
    if (argument.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive)) {
        const QUrl url(argument);
        if (!url.isValid() || !url.isLocalFile() || url.toLocalFile().isEmpty()) return {};
        return QDir::cleanPath(QFileInfo(url.toLocalFile()).absoluteFilePath());
    }
    return QDir::cleanPath(QFileInfo(argument).absoluteFilePath());
}

LaunchIntent launchIntent(const QStringList& arguments, bool systemOpen) {
    LaunchIntent intent;
    QStringList inputs = arguments;
    const QString first = inputs.value(0);
    const bool explicitViewer = first == QStringLiteral("--viewer");
    const bool explicitCompare = first == QStringLiteral("--compare");
    const bool explicitWorkspace = first == QStringLiteral("--workspace");
    if (explicitViewer || explicitCompare || explicitWorkspace) inputs.removeFirst();
    if (!explicitViewer && !explicitCompare && inputs.size() == 1) {
        const auto path = localLaunchPath(inputs.constFirst());
        if (!path.isEmpty() && QFileInfo(path).isDir()) {
            intent.paths = {path};
            return intent;
        }
    }
    if (explicitWorkspace || (inputs.isEmpty() && !explicitViewer && !explicitCompare)) {
        intent.valid = inputs.isEmpty() && !systemOpen;
        return intent;
    }

    intent.mode = explicitCompare ? LaunchMode::Compare : LaunchMode::Viewer;
    QSet<QString> seen;
    for (const auto& argument : inputs) {
        const QString path = localLaunchPath(argument);
        if (path.isEmpty()) continue;
        const QFileInfo file(path);
        if (!file.isFile()) continue;
        if (!explicitViewer && !systemOpen && !hasSupportedImageSuffix(path)) continue;
        QString key = path;
#ifdef Q_OS_MACOS
        key = key.normalized(QString::NormalizationForm_C);
#elif defined(Q_OS_WIN)
        key = key.toCaseFolded();
#endif
        if (seen.contains(key)) continue;
        seen.insert(key);
        if (intent.paths.isEmpty()) intent.firstFile = file;
        intent.paths.append(path);
    }
    intent.valid = !intent.paths.isEmpty();
    if (explicitCompare)
        intent.valid = intent.paths.size() >= 2 && intent.paths.size() <= 4 &&
                       intent.paths.size() == inputs.size();
    return intent;
}

} // namespace mvpview
