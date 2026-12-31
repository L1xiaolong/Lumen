#include "core/platform_path.h"

#include <QDir>
#include <QFileInfo>

namespace mvpview::PlatformPath {
namespace {

QString stripExtendedPrefix(QString path) {
    if (path.startsWith(QStringLiteral("//?/UNC/"), Qt::CaseInsensitive)) {
        return QStringLiteral("//") + path.mid(8);
    }
    if (path.startsWith(QStringLiteral("//?/"))) {
        path.remove(0, 4);
    }
    return path;
}

QStringList splitNormalizedSegments(const QString& normalized) {
    if (normalized.isEmpty()) return {};
    if (normalized.startsWith(QStringLiteral("//"))) {
        QStringList parts = normalized.mid(2).split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (!parts.isEmpty()) {
            parts[0].prepend(QStringLiteral("//"));
        }
        return parts;
    }
    if (normalized.startsWith(QLatin1Char('/'))) {
        QStringList parts = normalized.mid(1).split(QLatin1Char('/'), Qt::SkipEmptyParts);
        parts.prepend(QStringLiteral("/"));
        return parts;
    }
    return normalized.split(QLatin1Char('/'), Qt::SkipEmptyParts);
}

} // namespace

QString normalizePath(const QString& path) {
    if (path.isEmpty()) return {};

    QString normalized = path;
#ifdef Q_OS_WIN
    normalized = QDir::fromNativeSeparators(normalized);
#else
    if (normalized.startsWith(QStringLiteral("\\\\?\\"))) {
        normalized.replace(QLatin1Char('\\'), QLatin1Char('/'));
    }
#endif
    normalized = stripExtendedPrefix(std::move(normalized));

    const bool isUnc = normalized.startsWith(QStringLiteral("//")) &&
                       normalized.size() > 2 &&
                       normalized.at(2) != QLatin1Char('/');
    if (isUnc) {
        normalized = QLatin1Char('/') + QDir::cleanPath(normalized.mid(1));
    } else {
        normalized = QDir::cleanPath(normalized);
    }

#ifdef Q_OS_MACOS
    normalized = normalized.normalized(QString::NormalizationForm_C);
#endif
    return normalized;
}

QString normalizeAbsolutePath(const QString& path) {
    if (path.isEmpty()) return {};
    return normalizePath(QFileInfo(path).absoluteFilePath());
}

QString canonicalKey(const QString& path) {
    const QString normalized = normalizePath(path);
#ifdef Q_OS_WIN
    return normalized.toCaseFolded();
#else
    return normalized;
#endif
}

bool samePath(const QString& left, const QString& right) {
    if (left.isEmpty() || right.isEmpty()) return false;
    return canonicalKey(left) == canonicalKey(right);
}

bool isPathInside(const QString& candidate, const QString& root) {
    if (candidate.isEmpty() || root.isEmpty()) return false;
    const QString child = canonicalKey(normalizeAbsolutePath(candidate));
    const QString parent = canonicalKey(normalizeAbsolutePath(root));
    if (child.isEmpty() || parent.isEmpty()) return false;
    if (child == parent) return true;
    if (parent.endsWith(QLatin1Char('/'))) {
        return child.startsWith(parent);
    }
    return child.startsWith(parent + QLatin1Char('/'));
}

QStringList relativePathSegments(const QString& path, const QString& root) {
    if (path.isEmpty() || root.isEmpty()) return {};
    const QString normalizedPath = normalizePath(path);
    const QString normalizedRoot = normalizePath(root);
    const QStringList pathSegments = splitNormalizedSegments(normalizedPath);
    const QStringList rootSegments = splitNormalizedSegments(normalizedRoot);
    if (rootSegments.isEmpty() || pathSegments.size() <= rootSegments.size()) {
        return {};
    }
    for (qsizetype i = 0; i < rootSegments.size(); ++i) {
        if (canonicalKey(pathSegments.at(i)) != canonicalKey(rootSegments.at(i))) {
            return {};
        }
    }
    return pathSegments.mid(rootSegments.size());
}

QString formatWin32LongPath(const QString& path) {
    if (path.isEmpty()) return {};
    QString native = path;
    native.replace(QLatin1Char('/'), QLatin1Char('\\'));
    if (native.startsWith(QStringLiteral("\\\\?\\")) ||
        native.startsWith(QStringLiteral("\\\\.\\"))) {
        return native;
    }
    if (native.size() < kWindowsLongPathThreshold) {
        return native;
    }
    if (native.startsWith(QStringLiteral("\\\\"))) {
        return QStringLiteral("\\\\?\\UNC\\") + native.mid(2);
    }
    if (native.size() >= 2 && native.at(1) == QLatin1Char(':')) {
        return QStringLiteral("\\\\?\\") + native;
    }
    return native;
}

QString toWin32LongPath(const QString& path) {
    if (path.isEmpty()) return {};
#ifdef Q_OS_WIN
    return formatWin32LongPath(QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
#else
    return QDir::toNativeSeparators(QDir::cleanPath(path));
#endif
}

} // namespace mvpview::PlatformPath
