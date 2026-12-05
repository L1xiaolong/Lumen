#pragma once

#include "core/raw_image_parameters.h"

#include <QByteArray>
#include <QString>
#include <QTemporaryDir>
#include <QVector>

#include <memory>
#include <optional>

namespace mvpview {

// Exact, session-only undo data for one image. The original-image backup keeps
// its independent lifetime and is only copied when an edit would consume it.
class ImageEditSnapshot final {
  public:
    static std::shared_ptr<ImageEditSnapshot> capture(const QString& path, bool restoringOriginal,
                                                       QString& error);

    // Also keep a snapshot if an edit wrote part of the image state before failing.
    bool recordEditedState(bool operationSucceeded);
    [[nodiscard]] QString undo();
    [[nodiscard]] const QString& path() const { return path_; }

  private:
    explicit ImageEditSnapshot(const QString& path);

    struct SavedFile {
        QString path;
        QString copy;
        std::optional<QByteArray> editedDigest;
        bool restored = false;
    };

    QString path_;
    QTemporaryDir directory_;
    QVector<SavedFile> files_;
    std::optional<RawImageParameters> storedRaw_;
};

} // namespace mvpview
