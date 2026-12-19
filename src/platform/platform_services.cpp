#include "platform/platform_services.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QUrl>

#ifdef Q_OS_WINDOWS
#include <qt_windows.h>
#elif defined(Q_OS_MACOS)
#include <sys/mount.h>
#endif

namespace mvpview {

bool PlatformServices::revealInFileManager(const QString& path) {
#if defined(Q_OS_MACOS)
    return QProcess::startDetached(QStringLiteral("open"), {QStringLiteral("-R"), path});
#elif defined(Q_OS_WINDOWS)
    return QProcess::startDetached(
        QStringLiteral("explorer.exe"),
        {QStringLiteral("/select,%1").arg(QDir::toNativeSeparators(path))});
#else
    return QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

bool PlatformServices::openDirectoryInFileManager(const QString& path) {
    const QFileInfo info(path);
    const QString directory = info.isDir() ? info.absoluteFilePath() : info.absolutePath();
    return !directory.isEmpty() && QDesktopServices::openUrl(QUrl::fromLocalFile(directory));
}

bool PlatformServices::isRemoteNetworkPath(const QString& path) {
    if (path.isEmpty()) return false;
#if defined(Q_OS_WINDOWS)
    const QString native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    if (native.startsWith(QStringLiteral("\\\\"))) return true;
    if (native.size() >= 2 && native.at(1) == QLatin1Char(':')) {
        const QString root = native.left(2) + QStringLiteral("\\");
        return GetDriveTypeW(reinterpret_cast<LPCWSTR>(root.utf16())) == DRIVE_REMOTE;
    }
    return false;
#elif defined(Q_OS_MACOS)
    QString probe = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    while (!probe.isEmpty() && !QFileInfo::exists(probe)) {
        const QString parent = QFileInfo(probe).absolutePath();
        if (parent == probe) break;
        probe = parent;
    }
    struct statfs fs{};
    if (statfs(QFile::encodeName(probe).constData(), &fs) != 0) return false;
    return (fs.f_flags & MNT_LOCAL) == 0;
#else
    Q_UNUSED(path);
    return false;
#endif
}

} // namespace mvpview
