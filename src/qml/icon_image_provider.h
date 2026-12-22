#pragma once

#include <QByteArray>
#include <QCache>
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QQuickImageProvider>
#include <QString>

namespace mvpview {

// Renders UI SVG icons on demand from the single canonical :/icons/ui/ resource
// set, recoloring dark-mode variants at runtime to avoid duplicating every SVG
// inside the executable.
class IconImageProvider final : public QQuickImageProvider {
public:
    IconImageProvider();

    QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override;

private:
    QByteArray loadSvgData(const QString& iconName, bool darkMode);

    QMutex mutex_;
    QHash<QString, QByteArray> svgCache_;
    QCache<QString, QImage> imageCache_;
};

} // namespace mvpview
