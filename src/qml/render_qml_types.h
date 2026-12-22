#pragma once

#include "render/panorama_canvas.h"
#include "render/png_viewport_item.h"
#include "render/qml_image_canvas.h"

#include <QtQmlIntegration/qqmlintegration.h>

namespace mvpview {

struct ImageCanvasForeign {
    Q_GADGET
    QML_FOREIGN(mvpview::QmlImageCanvas)
    QML_NAMED_ELEMENT(ImageCanvas)
};

struct PanoramaCanvasForeign {
    Q_GADGET
    QML_FOREIGN(mvpview::PanoramaCanvas)
    QML_NAMED_ELEMENT(PanoramaCanvas)
};

struct PngViewportForeign {
    Q_GADGET
    QML_FOREIGN(mvpview::PngViewportItem)
    QML_NAMED_ELEMENT(PngViewport)
};

} // namespace mvpview
