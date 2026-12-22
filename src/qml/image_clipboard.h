#pragma once

#include "io/image_loader.h"

#include <QObject>
#include <QtQml/qqmlregistration.h>

namespace mvpview {

class ImageClipboard final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Managed by C++")

public:
    explicit ImageClipboard(ImageLoader* loader, QObject* parent = nullptr);
    Q_INVOKABLE void copyNames(const QStringList& paths, bool absolute);
    Q_INVOKABLE void copyImage(const QString& path, int frame);

signals:
    void clipboardMessage(const QString& message);

private:
    ImageLoader* loader_;
    quint64 revision_ = 0;
    LoadHandle handle_;
};

} // namespace mvpview
