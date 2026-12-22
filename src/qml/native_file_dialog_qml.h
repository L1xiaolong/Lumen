#pragma once

#include "platform/native_file_dialog.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <memory>

namespace mvpview {

// Native OS file/folder dialog exposed to QML without pulling QtQuick.Dialogs
// or QtWidgets into the runtime package.
class NativeFileDialog : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(NativeFileDialog)

    Q_PROPERTY(Mode mode READ mode WRITE setMode NOTIFY modeChanged)
    Q_PROPERTY(QString title READ title WRITE setTitle NOTIFY titleChanged)
    Q_PROPERTY(QUrl currentFolder READ currentFolder WRITE setCurrentFolder NOTIFY currentFolderChanged)
    Q_PROPERTY(QUrl selectedFile READ selectedFile WRITE setSelectedFile NOTIFY selectedFileChanged)
    Q_PROPERTY(QList<QUrl> selectedFiles READ selectedFiles NOTIFY selectedFilesChanged)
    Q_PROPERTY(QUrl selectedFolder READ selectedFolder NOTIFY selectedFolderChanged)
    Q_PROPERTY(QStringList nameFilters READ nameFilters WRITE setNameFilters NOTIFY nameFiltersChanged)
    Q_PROPERTY(QString defaultSuffix READ defaultSuffix WRITE setDefaultSuffix NOTIFY defaultSuffixChanged)
    Q_PROPERTY(bool visible READ visible NOTIFY visibleChanged)

public:
    enum Mode {
        OpenFile = 0,
        OpenFiles = 1,
        SaveFile = 2,
        SelectFolder = 3,
    };
    Q_ENUM(Mode)

    explicit NativeFileDialog(QObject* parent = nullptr);
    ~NativeFileDialog() override;

    [[nodiscard]] Mode mode() const { return mode_; }
    void setMode(Mode value);

    [[nodiscard]] QString title() const { return title_; }
    void setTitle(const QString& value);

    [[nodiscard]] QUrl currentFolder() const { return currentFolder_; }
    void setCurrentFolder(const QUrl& value);

    [[nodiscard]] QUrl selectedFile() const { return selectedFile_; }
    void setSelectedFile(const QUrl& value);

    [[nodiscard]] QList<QUrl> selectedFiles() const { return selectedFiles_; }
    [[nodiscard]] QUrl selectedFolder() const { return selectedFolder_; }

    [[nodiscard]] QStringList nameFilters() const { return nameFilters_; }
    void setNameFilters(const QStringList& value);

    [[nodiscard]] QString defaultSuffix() const { return defaultSuffix_; }
    void setDefaultSuffix(const QString& value);

    [[nodiscard]] bool visible() const { return visible_; }

    Q_INVOKABLE void open();
    Q_INVOKABLE void close();

signals:
    void modeChanged();
    void titleChanged();
    void currentFolderChanged();
    void selectedFileChanged();
    void selectedFilesChanged();
    void selectedFolderChanged();
    void nameFiltersChanged();
    void defaultSuffixChanged();
    void visibleChanged();
    void accepted();
    void rejected();

private:
    QWindow* resolveParentWindow() const;
    void setVisibleInternal(bool value);

    Mode mode_ = OpenFile;
    QString title_;
    QUrl currentFolder_;
    QUrl selectedFile_;
    QList<QUrl> selectedFiles_;
    QUrl selectedFolder_;
    QStringList nameFilters_;
    QString defaultSuffix_;
    bool visible_ = false;
    std::shared_ptr<NativeFileDialogHandle> activeHandle_;
};

} // namespace mvpview
