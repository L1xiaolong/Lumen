#include "qml/native_file_dialog_qml.h"

#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QWindow>

namespace mvpview {

NativeFileDialog::NativeFileDialog(QObject* parent) : QObject(parent) {}

NativeFileDialog::~NativeFileDialog() {
    if (activeHandle_) {
        activeHandle_->cancel();
        activeHandle_.reset();
    }
}

void NativeFileDialog::setMode(Mode value) {
    if (mode_ == value) return;
    mode_ = value;
    emit modeChanged();
}

void NativeFileDialog::setTitle(const QString& value) {
    if (title_ == value) return;
    title_ = value;
    emit titleChanged();
}

void NativeFileDialog::setCurrentFolder(const QUrl& value) {
    if (currentFolder_ == value) return;
    currentFolder_ = value;
    emit currentFolderChanged();
}

void NativeFileDialog::setSelectedFile(const QUrl& value) {
    if (selectedFile_ == value) return;
    selectedFile_ = value;
    emit selectedFileChanged();
}

void NativeFileDialog::setNameFilters(const QStringList& value) {
    if (nameFilters_ == value) return;
    nameFilters_ = value;
    emit nameFiltersChanged();
}

void NativeFileDialog::setDefaultSuffix(const QString& value) {
    if (defaultSuffix_ == value) return;
    defaultSuffix_ = value;
    emit defaultSuffixChanged();
}

void NativeFileDialog::setVisibleInternal(bool value) {
    if (visible_ == value) return;
    visible_ = value;
    emit visibleChanged();
}

QWindow* NativeFileDialog::resolveParentWindow() const {
    for (QObject* current = parent(); current; current = current->parent()) {
        if (auto* window = qobject_cast<QWindow*>(current)) return window;
        if (auto* item = qobject_cast<QQuickItem*>(current)) {
            if (auto* window = item->window()) return window;
        }
    }
    if (auto* focused = QGuiApplication::focusWindow()) return focused;
    const auto windows = QGuiApplication::topLevelWindows();
    for (QWindow* window : windows) {
        if (window && window->isVisible()) return window;
    }
    return nullptr;
}

void NativeFileDialog::open() {
    if (visible_) return;

    NativeFileDialogOptions options;
    switch (mode_) {
    case OpenFile: options.mode = NativeFileDialogMode::OpenFile; break;
    case OpenFiles: options.mode = NativeFileDialogMode::OpenFiles; break;
    case SaveFile: options.mode = NativeFileDialogMode::SaveFile; break;
    case SelectFolder: options.mode = NativeFileDialogMode::SelectFolder; break;
    }
    options.title = title_;
    options.currentFolder = currentFolder_;
    options.initialFile = selectedFile_;
    options.nameFilters = nameFilters_;
    options.defaultSuffix = defaultSuffix_;

    setVisibleInternal(true);
    QPointer<NativeFileDialog> self(this);
    activeHandle_ = showNativeFileDialog(
        resolveParentWindow(),
        options,
        [self](NativeFileDialogResult result) {
            if (!self) return;
            self->activeHandle_.reset();
            self->setVisibleInternal(false);
            if (!result.accepted || result.urls.isEmpty()) {
                emit self->rejected();
                return;
            }
            const QUrl first = result.urls.first();
            if (self->selectedFiles_ != result.urls) {
                self->selectedFiles_ = result.urls;
                emit self->selectedFilesChanged();
            }
            if (self->selectedFile_ != first) {
                self->selectedFile_ = first;
                emit self->selectedFileChanged();
            }
            if (self->mode_ == SelectFolder) {
                if (self->selectedFolder_ != first) {
                    self->selectedFolder_ = first;
                    emit self->selectedFolderChanged();
                }
            }
            emit self->accepted();
        });
}

void NativeFileDialog::close() {
    if (activeHandle_) {
        auto handle = std::move(activeHandle_);
        handle->cancel();
    }
    setVisibleInternal(false);
}

} // namespace mvpview
