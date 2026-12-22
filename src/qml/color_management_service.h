#pragma once

#include "core/display_color_space.h"

#include <QColorSpace>
#include <QSettings>
#include <QString>

namespace mvpview {

// Owns display color space resolution ("auto" -> surface color space),
// embedded ICC profile toggle, high-bit-depth toggle, and EXIF orientation
// synchronization with DecodeOptions. Extracted from AppSettings.
class ColorManagementService final {
  public:
    void loadFromSettings(const QSettings& settings);

    [[nodiscard]] bool applyEmbeddedColorProfiles() const { return applyEmbeddedColorProfiles_; }
    [[nodiscard]] bool preserveHighBitDepth() const { return preserveHighBitDepth_; }
    [[nodiscard]] QString displayColorSpace() const { return displayColorSpace_; }
    [[nodiscard]] QString resolvedDisplayColorSpace() const;
    [[nodiscard]] bool honorExifOrientation() const { return honorExifOrientation_; }
    [[nodiscard]] bool colorManagementAvailable() const;

    bool setApplyEmbeddedColorProfiles(bool enabled);
    bool setPreserveHighBitDepth(bool enabled);
    bool setDisplayColorSpace(const QString& space);
    bool setSurfaceColorSpace(const QColorSpace& surface);
    bool setHonorExifOrientation(bool enabled);
    bool restoreDefaults();

    [[nodiscard]] static QString normalizedDisplayColorSpace(const QString& space);

  private:
    bool applyDisplayColorSpace();

    bool applyEmbeddedColorProfiles_ = true;
    bool preserveHighBitDepth_ = true;
    QString displayColorSpace_ = QStringLiteral("auto");
    DisplayColorSpace appliedDisplayColorSpace_ = DisplayColorSpace::Srgb;
    bool appliedOnce_ = false;
    QColorSpace surfaceColorSpace_;
    bool honorExifOrientation_ = true;
};

} // namespace mvpview
