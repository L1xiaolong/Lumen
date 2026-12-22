#include "platform/platform_services.h"

#include "core/platform_path.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

#ifdef Q_OS_WINDOWS
#include <qt_windows.h>
#include <objbase.h>
#include <shlobj.h>
#elif defined(Q_OS_MACOS)
#include <sys/mount.h>
#elif defined(Q_OS_LINUX)
#include <sys/statfs.h>
#endif

namespace mvpview {

bool PlatformServices::revealInFileManager(const QString& path) {
    if (path.isEmpty()) return false;
#if defined(Q_OS_MACOS)
    return QProcess::startDetached(QStringLiteral("open"), {QStringLiteral("-R"), path});
#elif defined(Q_OS_WINDOWS)
    const QString native = PlatformPath::toWin32LongPath(QFileInfo(path).absoluteFilePath());
    const HRESULT comResult =
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool revealed = false;
    if (PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(reinterpret_cast<LPCWSTR>(native.utf16()))) {
        revealed = SUCCEEDED(SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0));
        ILFree(pidl);
    }
    if (SUCCEEDED(comResult)) {
        CoUninitialize();
    }
    return revealed || openDirectoryInFileManager(path);
#elif defined(Q_OS_LINUX)
    const QString absolutePath = QFileInfo(path).absoluteFilePath();
    if (!QStandardPaths::findExecutable(QStringLiteral("gdbus")).isEmpty()) {
        QString encodedUri = QString::fromLatin1(QUrl::fromLocalFile(absolutePath).toEncoded());
        encodedUri.replace(QLatin1Char('\''), QStringLiteral("%27"));
        const QStringList args{
            QStringLiteral("call"),
            QStringLiteral("--session"),
            QStringLiteral("--dest"), QStringLiteral("org.freedesktop.FileManager1"),
            QStringLiteral("--object-path"), QStringLiteral("/org/freedesktop/FileManager1"),
            QStringLiteral("--method"), QStringLiteral("org.freedesktop.FileManager1.ShowItems"),
            QStringLiteral("['%1']").arg(encodedUri),
            QStringLiteral(""),
        };
        if (QProcess::startDetached(QStringLiteral("gdbus"), args)) {
            return true;
        }
    }
    return openDirectoryInFileManager(path);
#else
    return openDirectoryInFileManager(path);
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
#elif defined(Q_OS_LINUX)
    QString probe = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    while (!probe.isEmpty() && !QFileInfo::exists(probe)) {
        const QString parent = QFileInfo(probe).absolutePath();
        if (parent == probe) break;
        probe = parent;
    }
    struct statfs fs{};
    if (statfs(QFile::encodeName(probe).constData(), &fs) != 0) return false;
    const auto magic = static_cast<unsigned long>(fs.f_type);
    constexpr unsigned long kNfsMagic = 0x6969UL;
    constexpr unsigned long kSmbMagic = 0x517BUL;
    constexpr unsigned long kCifsMagic = 0xFF534D42UL;
    constexpr unsigned long kSmb2Magic = 0xFE534D42UL;
    constexpr unsigned long kFuseMagic = 0x65735546UL;
    return magic == kNfsMagic || magic == kSmbMagic || magic == kCifsMagic ||
           magic == kSmb2Magic || magic == kFuseMagic;
#else
    Q_UNUSED(path);
    return false;
#endif
}

} // namespace mvpview
