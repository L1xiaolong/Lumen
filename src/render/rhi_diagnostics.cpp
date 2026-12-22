#include "render/rhi_diagnostics.h"

#include <QQuickWindow>
#include <QSGRendererInterface>
#include <rhi/qrhi.h>

namespace mvpview {

QJsonObject collectRhiDiagnostics(QQuickWindow* window) {
    QJsonObject context;
    if (!window) return context;
    const auto* renderer = window->rendererInterface();
    if (!renderer) return context;
    context.insert(QStringLiteral("graphicsApi"), static_cast<int>(renderer->graphicsApi()));
    auto* rhi = static_cast<QRhi*>(renderer->getResource(window, QSGRendererInterface::RhiResource));
    if (rhi) {
        const auto driver = rhi->driverInfo();
        context.insert(QStringLiteral("backendName"), QString::fromLatin1(rhi->backendName()));
        context.insert(QStringLiteral("device"), QString::fromUtf8(driver.deviceName));
        context.insert(QStringLiteral("deviceType"), static_cast<int>(driver.deviceType));
        context.insert(QStringLiteral("textureSizeMax"), rhi->resourceLimit(QRhi::TextureSizeMax));
        context.insert(QStringLiteral("r16Supported"), rhi->isTextureFormatSupported(QRhiTexture::R16));
    }
    return context;
}

} // namespace mvpview
