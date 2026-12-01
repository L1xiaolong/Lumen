#pragma once

#include <QStringList>
#include <QUrl>

#include <functional>

QT_BEGIN_NAMESPACE
class QWindow;
QT_END_NAMESPACE

namespace mvpview {

struct ImageExportPickerOptions {
    QString directory;
    QString fileName;
    QString title;
    QString exportLabel;
    QStringList formats;
    bool batch = false;
};

struct ImageExportPickerResult {
    QUrl destination;
    QString format;
    bool failed = false;
};

// A result with neither a destination nor a failure indicates cancellation.
void showImageExportPicker(QWindow* parent, const ImageExportPickerOptions& options,
                           std::function<void(ImageExportPickerResult)> finished);

} // namespace mvpview
