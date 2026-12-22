#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <functional>
#include <memory>

class QWindow;

namespace mvpview {

enum class NativeFileDialogMode {
    OpenFile,
    OpenFiles,
    SaveFile,
    SelectFolder,
};

struct NativeFileDialogOptions {
    NativeFileDialogMode mode = NativeFileDialogMode::OpenFile;
    QString title;
    QUrl currentFolder;
    QUrl initialFile;
    QStringList nameFilters;
    QString defaultSuffix;
};

struct NativeFileDialogResult {
    bool accepted = false;
    QList<QUrl> urls;
};

class NativeFileDialogHandle {
public:
    virtual ~NativeFileDialogHandle() = default;
    virtual void cancel() = 0;
};

// Shows a native OS file or folder dialog asynchronously without requiring
// QtQuick.Dialogs or QtWidgets.  Safe to cancel via the returned handle.
std::shared_ptr<NativeFileDialogHandle> showNativeFileDialog(
    QWindow* parent,
    const NativeFileDialogOptions& options,
    std::function<void(NativeFileDialogResult)> finished);

} // namespace mvpview
