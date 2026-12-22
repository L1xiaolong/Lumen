#include "qml/icon_image_provider.h"

#include <QFile>
#include <QMutexLocker>
#include <QPainter>
#include <QSvgRenderer>

#include <algorithm>
#include <array>
#include <utility>

namespace mvpview {

namespace {

// Canonical light -> dark palette mapping matching the former assets/icons/ui-dark set.
// Multi-color icons (macos-folder, windows-folder, trash) preserve semantic hues, while
// pure white icons (caption-close-white) remain untouched.
QByteArray applyDarkPalette(QByteArray svg) {
    static constexpr std::array<std::pair<const char*, const char*>, 7> kReplacements{{
        {"#303036", "#DDDDE2"},
        {"#3D7FAD", "#7AB5DF"},
        {"#3d7fad", "#7AB5DF"},
        {"#A9771E", "#D7B06B"},
        {"#a9771e", "#D7B06B"},
        {"#B23138", "#EF8888"},
        {"#b23138", "#EF8888"},
    }};
    for (const auto& [lightHex, darkHex] : kReplacements) {
        svg.replace(lightHex, darkHex);
    }
    return svg;
}

QSize resolveRenderSize(const QSize& defaultSize, const QSize& requestedSize) {
    QSize base = defaultSize.isValid() && !defaultSize.isEmpty() ? defaultSize : QSize(20, 20);
    if (!requestedSize.isValid() || (requestedSize.width() <= 0 && requestedSize.height() <= 0)) {
        return base;
    }
    if (requestedSize.width() > 0 && requestedSize.height() > 0) {
        return requestedSize;
    }
    if (requestedSize.width() > 0) {
        const int height = std::max(1, qRound(static_cast<double>(base.height()) *
                                              static_cast<double>(requestedSize.width()) /
                                              static_cast<double>(base.width())));
        return {requestedSize.width(), height};
    }
    const int width = std::max(1, qRound(static_cast<double>(base.width()) *
                                         static_cast<double>(requestedSize.height()) /
                                         static_cast<double>(base.height())));
    return {width, requestedSize.height()};
}

} // namespace

IconImageProvider::IconImageProvider()
    : QQuickImageProvider(QQuickImageProvider::Image),
      imageCache_(256) {}

QByteArray IconImageProvider::loadSvgData(const QString& iconName, bool darkMode) {
    const QString cacheKey = (darkMode ? QStringLiteral("d:") : QStringLiteral("l:")) + iconName;
    if (const auto it = svgCache_.constFind(cacheKey); it != svgCache_.constEnd()) {
        return it.value();
    }
    QFile file(QStringLiteral(":/icons/ui/") + iconName);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QByteArray data = file.readAll();
    if (darkMode) {
        data = applyDarkPalette(std::move(data));
    }
    svgCache_.insert(cacheKey, data);
    return data;
}

QImage IconImageProvider::requestImage(const QString& id, QSize* size, const QSize& requestedSize) {
    bool darkMode = false;
    QString iconName = id;
    if (iconName.startsWith(QStringLiteral("dark/"))) {
        darkMode = true;
        iconName = iconName.mid(5);
    } else if (iconName.startsWith(QStringLiteral("light/"))) {
        iconName = iconName.mid(6);
    }
    // Reject path traversal or empty names.
    if (iconName.isEmpty() || iconName.contains(QLatin1Char('/')) ||
        iconName.contains(QLatin1Char('\\')) || iconName.contains(QStringLiteral(".."))) {
        if (size) *size = {};
        return {};
    }

    const QString renderKey = QStringLiteral("%1@%2x%3")
        .arg(id)
        .arg(requestedSize.width())
        .arg(requestedSize.height());

    QByteArray svgData;
    {
        QMutexLocker lock(&mutex_);
        if (const QImage* cached = imageCache_.object(renderKey)) {
            if (size) *size = cached->size();
            return *cached;
        }
        svgData = loadSvgData(iconName, darkMode);
    }

    if (svgData.isEmpty()) {
        if (size) *size = {};
        return {};
    }

    QSvgRenderer renderer(svgData);
    if (!renderer.isValid()) {
        if (size) *size = {};
        return {};
    }

    const QSize targetSize = resolveRenderSize(renderer.defaultSize(), requestedSize);
    QImage image(targetSize, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    renderer.render(&painter, QRectF(QPointF(0.0, 0.0), QSizeF(targetSize)));
    painter.end();

    if (size) *size = targetSize;
    {
        QMutexLocker lock(&mutex_);
        imageCache_.insert(renderKey, new QImage(image), 1);
    }
    return image;
}

} // namespace mvpview
