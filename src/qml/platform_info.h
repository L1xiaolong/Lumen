#pragma once

#include "core/platform_path.h"

#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QObject>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QStyleHints>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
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
    Q_PROPERTY(int startDragDistance READ startDragDistance CONSTANT)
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
    [[nodiscard]] int startDragDistance() const {
        return QGuiApplication::styleHints() ? QGuiApplication::styleHints()->startDragDistance() : 10;
    }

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

    Q_INVOKABLE QVariantList breadcrumbSegments(const QString& rawPath,
                                                const QVariantList& projectList) const {
        const QString path = rawPath.trimmed();
        if (path.isEmpty()) return {};
        QVariantList segments;
        const auto appendSegment = [&segments](const QString& label, const QString& fullPath) {
            segments.append(QVariantMap{
                {QStringLiteral("label"), label},
                {QStringLiteral("fullPath"), fullPath},
            });
        };

        if (path.startsWith(QStringLiteral("\\\\")) || path.startsWith(QStringLiteral("//"))) {
            QString cleaned = path;
            while (cleaned.endsWith(QLatin1Char('/')) || cleaned.endsWith(QLatin1Char('\\'))) {
                cleaned.chop(1);
            }
            const QStringList parts = cleaned.mid(2).split(
                QRegularExpression(QStringLiteral("[\\\\/]+")), Qt::SkipEmptyParts);
            QString acc = QStringLiteral("\\\\");
            for (qsizetype i = 0; i < parts.size(); ++i) {
                acc = (i == 0) ? (QStringLiteral("\\\\") + parts.at(i))
                               : (acc + QLatin1Char('\\') + parts.at(i));
                appendSegment(parts.at(i), acc);
            }
        } else if (path.size() >= 2 && path.at(0).isLetter() && path.at(1) == QLatin1Char(':') &&
                   (path.size() == 2 || path.at(2) == QLatin1Char('/') ||
                    path.at(2) == QLatin1Char('\\'))) {
            const QString drive = path.left(2);
            appendSegment(drive, drive + QLatin1Char('/'));
            const QStringList rest = path.mid(3).split(
                QRegularExpression(QStringLiteral("[\\\\/]+")), Qt::SkipEmptyParts);
            QString acc = drive;
            for (const QString& part : rest) {
                acc += QLatin1Char('/') + part;
                appendSegment(part, acc);
            }
        } else {
            const bool isAbsolute = path.startsWith(QLatin1Char('/'));
            const QStringList parts = path.split(
                QRegularExpression(QStringLiteral("[\\\\/]+")), Qt::SkipEmptyParts);
            if (isAbsolute) appendSegment(QStringLiteral("/"), QStringLiteral("/"));
            QString acc;
            for (qsizetype i = 0; i < parts.size(); ++i) {
                acc = isAbsolute ? (acc + QLatin1Char('/') + parts.at(i))
                                 : (i == 0 ? parts.at(i) : (acc + QLatin1Char('/') + parts.at(i)));
                appendSegment(parts.at(i), acc);
            }
        }

        const QString normCurrent = PlatformPath::canonicalKey(path);
        qsizetype bestMatchIndex = -1;
        for (const QVariant& item : projectList) {
            const QString projPath = item.toMap().value(QStringLiteral("path")).toString();
            const QString projNorm = PlatformPath::canonicalKey(projPath);
            if (projNorm.isEmpty()) continue;
            if (normCurrent == projNorm || normCurrent.startsWith(projNorm + QLatin1Char('/'))) {
                for (qsizetype s = 0; s < segments.size(); ++s) {
                    const QString segFull =
                        segments.at(s).toMap().value(QStringLiteral("fullPath")).toString();
                    if (PlatformPath::canonicalKey(segFull) == projNorm) {
                        if (s > bestMatchIndex) bestMatchIndex = s;
                        break;
                    }
                }
            }
        }
        if (bestMatchIndex >= 0) {
            return segments.mid(bestMatchIndex);
        }
        return segments.size() > 3 ? segments.mid(segments.size() - 3) : segments;
    }
};

} // namespace mvpview
