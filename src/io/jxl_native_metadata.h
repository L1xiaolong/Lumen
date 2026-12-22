#pragma once

#include "core/image_types.h"

#include <QString>

namespace mvpview {

// Reads JPEG XL codestream/container metadata using libjxl. Returns true when
// generic Exiv2 container inspection should also run.
bool readJxlNativeMetadata(const QString& path, ImageMetadata& metadata);

} // namespace mvpview
