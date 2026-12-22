#include "qml/color_management_service.h"

#include "core/decode_options.h"
#include "diagnostics/diagnostics.h"
#include "io/encoded_color_management.h"
#include "qml/preferences_store.h"

namespace mvpview {

void ColorManagementService::loadFromSettings(const QSettings& settings) {
    applyEmbeddedColorProfiles_ =
        settings.value(QLatin1String(PreferencesStore::Keys::kApplyEmbeddedColorProfiles), true)
            .toBool();
    preserveHighBitDepth_ =
        settings.value(QLatin1String(PreferencesStore::Keys::kPreserveHighBitDepth), true).toBool();
    displayColorSpace_ = normalizedDisplayColorSpace(
        settings
            .value(QLatin1String(PreferencesStore::Keys::kDisplayColorSpace),
                   QStringLiteral("auto"))
            .toString());
    honorExifOrientation_ =
        settings.value(QLatin1String(PreferencesStore::Keys::kHonorExifOrientation), true).toBool();

    DecodeOptions::setColorManagementEnabled(applyEmbeddedColorProfiles_);
    DecodeOptions::setPreserveHighBitDepth(preserveHighBitDepth_);
    DecodeOptions::setAutoOrientationEnabled(honorExifOrientation_);
    applyDisplayColorSpace();
}

QString ColorManagementService::resolvedDisplayColorSpace() const {
    return displayColorSpaceName(currentDisplayColorSpace());
}

bool ColorManagementService::colorManagementAvailable() const {
    return EncodedColorManagement::isAvailable();
}

bool ColorManagementService::setApplyEmbeddedColorProfiles(bool enabled) {
    if (applyEmbeddedColorProfiles_ == enabled) return false;
    applyEmbeddedColorProfiles_ = enabled;
    DecodeOptions::setColorManagementEnabled(enabled);
    PreferencesStore::setValue(PreferencesStore::Keys::kApplyEmbeddedColorProfiles, enabled);
    return true;
}

bool ColorManagementService::setPreserveHighBitDepth(bool enabled) {
    if (preserveHighBitDepth_ == enabled) return false;
    preserveHighBitDepth_ = enabled;
    DecodeOptions::setPreserveHighBitDepth(enabled);
    PreferencesStore::setValue(PreferencesStore::Keys::kPreserveHighBitDepth, enabled);
    return true;
}

bool ColorManagementService::setDisplayColorSpace(const QString& space) {
    const QString normalized = normalizedDisplayColorSpace(space);
    if (displayColorSpace_ == normalized) return false;
    displayColorSpace_ = normalized;
    PreferencesStore::setValue(PreferencesStore::Keys::kDisplayColorSpace, normalized);
    applyDisplayColorSpace();
    return true;
}

bool ColorManagementService::setSurfaceColorSpace(const QColorSpace& surface) {
    if (surface == surfaceColorSpace_) return false;
    surfaceColorSpace_ = surface;
    if (displayColorSpace_ == QStringLiteral("auto")) {
        return applyDisplayColorSpace();
    }
    return false;
}

bool ColorManagementService::setHonorExifOrientation(bool enabled) {
    if (honorExifOrientation_ == enabled) return false;
    honorExifOrientation_ = enabled;
    DecodeOptions::setAutoOrientationEnabled(enabled);
    PreferencesStore::setValue(PreferencesStore::Keys::kHonorExifOrientation, enabled);
    return true;
}

bool ColorManagementService::restoreDefaults() {
    bool changed = false;
    if (!applyEmbeddedColorProfiles_) {
        applyEmbeddedColorProfiles_ = true;
        DecodeOptions::setColorManagementEnabled(true);
        changed = true;
    }
    if (!preserveHighBitDepth_) {
        preserveHighBitDepth_ = true;
        DecodeOptions::setPreserveHighBitDepth(true);
        changed = true;
    }
    if (displayColorSpace_ != QStringLiteral("auto")) {
        displayColorSpace_ = QStringLiteral("auto");
        changed = true;
    }
    if (!honorExifOrientation_) {
        honorExifOrientation_ = true;
        DecodeOptions::setAutoOrientationEnabled(true);
        changed = true;
    }
    PreferencesStore::remove(PreferencesStore::Keys::kApplyEmbeddedColorProfiles);
    PreferencesStore::remove(PreferencesStore::Keys::kPreserveHighBitDepth);
    PreferencesStore::remove(PreferencesStore::Keys::kDisplayColorSpace);
    PreferencesStore::remove(PreferencesStore::Keys::kHonorExifOrientation);
    if (applyDisplayColorSpace()) changed = true;
    return changed;
}

QString ColorManagementService::normalizedDisplayColorSpace(const QString& space) {
    const QString normalized = space.trimmed().toLower();
    if (normalized == QStringLiteral("auto")) {
        return normalized;
    }
    for (const DisplayColorSpace candidate : availableDisplayColorSpaces()) {
        if (displayColorSpaceKey(candidate) == normalized) {
            return normalized;
        }
    }
    return QStringLiteral("auto");
}

bool ColorManagementService::applyDisplayColorSpace() {
    const DisplayColorSpace resolved =
        displayColorSpace_ == QStringLiteral("auto")
            ? displayColorSpaceForSurface(surfaceColorSpace_, DisplayColorSpace::Srgb)
            : displayColorSpaceFromKey(displayColorSpace_);
    if (resolved == appliedDisplayColorSpace_ && appliedOnce_) {
        return false;
    }
    appliedDisplayColorSpace_ = resolved;
    appliedOnce_ = true;
    setCurrentDisplayColorSpace(resolved);
    if (displayColorSpace_ != QStringLiteral("auto") || surfaceColorSpace_.isValid()) {
        diagnostics::event(diagnostics::Level::Info, diagnostics::settings(),
                           QStringLiteral("settings.display_color_space"),
                           {{"preference", displayColorSpace_},
                            {"resolved", displayColorSpaceKey(resolved)},
                            {"surface", surfaceColorSpace_.isValid()
                                            ? surfaceColorSpace_.description()
                                            : QStringLiteral("unknown")}},
                           true);
    }
    return true;
}

} // namespace mvpview
