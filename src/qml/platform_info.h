#pragma once

#include "core/platform_path.h"

#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

namespace mvpview {

// Centralized OS capability, naming, and path-helper singleton for QML.
// Replaces scattered Qt.platform.os checks and JS path/URL regexes.
class PlatformInfo final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool isMacOS READ isMacOS CONSTANT)
    Q_PROPERTY(bool isWindows READ isWindows CONSTANT)
    Q_PROPERTY(bool isLinux READ isLinux CONSTANT)
    Q_PROPERTY(bool caseInsensitivePaths READ caseInsensitivePaths CONSTANT)
    Q_PROPERTY(bool supportsFileCut READ supportsFileCut CONSTANT)
    Q_PROPERTY(bool supportsMoveHere READ supportsMoveHere CONSTANT)
    Q_PROPERTY(bool supportsBackgroundViewer READ supportsBackgroundViewer CONSTANT)
    Q_PROPERTY(bool supportsDefaultViewerSettings READ supportsDefaultViewerSettings CONSTANT)
    Q_PROPERTY(bool supportsEnterToOpen READ supportsEnterToOpen CONSTANT)
    Q_PROPERTY(bool supportsMetaModifierZoom READ supportsMetaModifierZoom CONSTANT)
    Q_PROPERTY(bool fullScreenShowsMaximized READ fullScreenShowsMaximized CONSTANT)
    Q_PROPERTY(int listRowHeight READ listRowHeight CONSTANT)
    Q_PROPERTY(QString modifierKeyLabel READ modifierKeyLabel CONSTANT)
    Q_PROPERTY(QVariantList redoSequences READ redoSequences CONSTANT)
    Q_PROPERTY(QString uiFontFamily READ uiFontFamily CONSTANT)
    Q_PROPERTY(QString fixedFontFamily READ fixedFontFamily CONSTANT)

  public:
    [[nodiscard]] bool isMacOS() const {
#ifdef Q_OS_MACOS
        return true;
#else
        return false;
#endif
    }

    [[nodiscard]] bool isWindows() const {
#ifdef Q_OS_WIN
        return true;
#else
        return false;
#endif
    }

    [[nodiscard]] bool isLinux() const {
#ifdef Q_OS_LINUX
        return true;
#else
        return false;
#endif
    }

    [[nodiscard]] bool caseInsensitivePaths() const { return isWindows(); }
    [[nodiscard]] bool supportsFileCut() const { return !isMacOS(); }
    [[nodiscard]] bool supportsMoveHere() const { return isMacOS(); }
    [[nodiscard]] bool supportsBackgroundViewer() const { return isMacOS() || isWindows() || isLinux(); }
    [[nodiscard]] bool supportsDefaultViewerSettings() const { return isMacOS() || isWindows(); }
    [[nodiscard]] bool supportsEnterToOpen() const { return !isMacOS(); }
    [[nodiscard]] bool supportsMetaModifierZoom() const { return isMacOS(); }
    [[nodiscard]] bool fullScreenShowsMaximized() const { return isMacOS(); }
    [[nodiscard]] int listRowHeight() const { return isMacOS() ? 30 : 32; }

    [[nodiscard]] QString modifierKeyLabel() const {
        return isMacOS() ? QStringLiteral("Cmd/Ctrl") : QStringLiteral("Ctrl");
    }

    [[nodiscard]] QVariantList redoSequences() const {
        return isMacOS()
            ? QVariantList{QStringLiteral("Ctrl+Shift+Z")}
            : QVariantList{QStringLiteral("Ctrl+Y"), QStringLiteral("Ctrl+Shift+Z")};
    }

    [[nodiscard]] QString uiFontFamily() const {
        static const QString family = QGuiApplication::font().family();
        return family;
    }

    [[nodiscard]] QString fixedFontFamily() const {
        // Lazily resolved on first access instead of forcing QFontDatabase
        // enumeration before the main window renders.
        static const QString family = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
        return family;
    }

    Q_INVOKABLE QString shortcut(const QString& macLabel, const QString& otherLabel) const {
        return isMacOS() ? macLabel : otherLabel;
    }

    Q_INVOKABLE QString urlToLocalPath(const QUrl& url) const {
        return url.isLocalFile() ? PlatformPath::normalizePath(url.toLocalFile()) : QString{};
    }

    Q_INVOKABLE QString normalizePath(const QString& path) const {
        return PlatformPath::normalizePath(path);
    }

    Q_INVOKABLE QString canonicalPathKey(const QString& path) const {
        return PlatformPath::canonicalKey(path);
    }

    Q_INVOKABLE bool samePath(const QString& left, const QString& right) const {
        return PlatformPath::samePath(left, right);
    }

    Q_INVOKABLE bool isPathInside(const QString& candidate, const QString& root) const {
        return PlatformPath::isPathInside(candidate, root);
    }

    Q_INVOKABLE QStringList relativePathSegments(const QString& path, const QString& root) const {
        return PlatformPath::relativePathSegments(path, root);
    }

    Q_INVOKABLE QString joinPath(const QString& base, const QString& child) const {
        if (base.isEmpty()) return PlatformPath::normalizePath(child);
        return PlatformPath::normalizePath(QDir(base).filePath(child));
    }
};

} // namespace mvpview
