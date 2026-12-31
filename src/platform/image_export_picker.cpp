#include "platform/image_export_picker.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMetaObject>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QWindow>

#include <memory>
#include <utility>

#if defined(Q_OS_MACOS)
#include <AppKit/AppKit.h>
#include <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

@interface LumenExportFormat : NSObject <NSOpenSavePanelDelegate>
@property(nonatomic, weak) NSSavePanel* savePanel;
@property(nonatomic, copy) NSArray<NSString*>* extensions;
@property(nonatomic, copy) NSString* selectedExtension;
- (void)changeFormat:(NSPopUpButton*)sender;
@end

@implementation LumenExportFormat
- (void)changeFormat:(NSPopUpButton*)sender {
    NSSavePanel* panel = self.savePanel;
    if (!panel) return;
    const NSInteger index = sender.indexOfSelectedItem;
    if (index < 0 || static_cast<NSUInteger>(index) >= self.extensions.count) return;
    self.selectedExtension = self.extensions[static_cast<NSUInteger>(index)];
    UTType* type = [UTType typeWithFilenameExtension:self.selectedExtension];
    if (type) {
        panel.allowedContentTypes = @[type];
        panel.allowsOtherFileTypes = NO;
    } else {
        panel.allowedContentTypes = @[];
        panel.allowsOtherFileTypes = YES;
    }
}

- (NSString*)panel:(id)sender userEnteredFilename:(NSString*)filename confirmed:(BOOL)confirmed {
    Q_UNUSED(sender);
    Q_UNUSED(confirmed);
    NSString* extension = filename.pathExtension.lowercaseString;
    // Update a previous format's suffix before AppKit checks the exact destination for replacement.
    if (![extension isEqualToString:self.selectedExtension] &&
        ([self.extensions containsObject:extension] || [extension isEqualToString:@"jpeg"])) {
        return [filename.stringByDeletingPathExtension stringByAppendingPathExtension:self.selectedExtension];
    }
    return filename;
}
@end
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#include <shobjidl.h>
#include <shlobj.h>

#include <memory>
#include <vector>
#endif

namespace mvpview {

namespace {

QString formatLabel() { return QCoreApplication::translate("ImageExport", "Format"); }

QString formatName(const QString& extension) {
    QString name = extension.toUpper();
    if (extension == QStringLiteral("raw") || extension == QStringLiteral("yuv"))
        return QCoreApplication::translate("ImageExport", "Original %1 (.%2)").arg(name, extension);
    if (extension == QStringLiteral("jpg")) name = QStringLiteral("JPEG");
    if (extension == QStringLiteral("tif")) name = QStringLiteral("TIFF");
    if (extension == QStringLiteral("webp")) name = QStringLiteral("WebP");
    if (extension == QStringLiteral("dcm")) name = QStringLiteral("DICOM");
    return QStringLiteral("%1 (.%2)").arg(name, extension);
}

void deliverAsync(std::function<void(ImageExportPickerResult)> finished,
                  ImageExportPickerResult result) {
    if (!finished) return;
    if (auto* app = QCoreApplication::instance()) {
        QMetaObject::invokeMethod(
            app,
            [finished = std::move(finished), result = std::move(result)]() mutable {
                finished(std::move(result));
            },
            Qt::QueuedConnection);
    } else {
        finished(std::move(result));
    }
}

#ifdef Q_OS_MACOS
NSView* makeFormatAccessory(NSTextField* label, NSPopUpButton* format, bool batch) {
    constexpr CGFloat rowHeight = 38;
    constexpr CGFloat fieldWidth = 232;
    constexpr CGFloat labelSpacing = 8;
    NSView* row = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 340, rowHeight)];
    row.autoresizingMask = NSViewWidthSizable;

    label.textColor = NSColor.secondaryLabelColor;
    label.alignment = batch ? NSTextAlignmentNatural : NSTextAlignmentRight;
    label.translatesAutoresizingMaskIntoConstraints = NO;
    format.translatesAutoresizingMaskIntoConstraints = NO;
    [row addSubview:label];
    [row addSubview:format];

    // Save panels center the filename and location fields in a form with a label column.
    // Folder panels place their controls at the leading inset of the browser pane.
    NSLayoutConstraint* horizontalPosition = batch
        ? [label.leadingAnchor constraintEqualToAnchor:row.leadingAnchor constant:20]
        : [format.centerXAnchor constraintEqualToAnchor:row.centerXAnchor constant:30];
    [NSLayoutConstraint activateConstraints:@[
        horizontalPosition,
        [format.widthAnchor constraintEqualToConstant:fieldWidth],
        [format.leadingAnchor constraintEqualToAnchor:label.trailingAnchor constant:labelSpacing],
        [label.centerYAnchor constraintEqualToAnchor:row.centerYAnchor],
        [format.centerYAnchor constraintEqualToAnchor:row.centerYAnchor]
    ]];
    return row;
}
#endif

#ifdef Q_OS_WIN
constexpr DWORD formatGroup = 101;
constexpr DWORD formatCombo = 102;

struct ReleaseCom {
    void operator()(IUnknown* object) const { object->Release(); }
};

template <typename T>
using ComPtr = std::unique_ptr<T, ReleaseCom>;

const wchar_t* wide(const QString& value) {
    return reinterpret_cast<const wchar_t*>(value.utf16());
}

struct ComApartment {
    const HRESULT status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool usable() const { return SUCCEEDED(status) || status == RPC_E_CHANGED_MODE; }
    ~ComApartment() { if (SUCCEEDED(status)) CoUninitialize(); }
};

ImageExportPickerResult showWindowsPicker(QWindow* parent, const ImageExportPickerOptions& options) {
    const ImageExportPickerResult failure{{}, {}, true};
    const ComApartment apartment;
    if (!apartment.usable()) return failure;

    IFileDialog* rawDialog = nullptr;
    const auto& classId = options.batch ? CLSID_FileOpenDialog : CLSID_FileSaveDialog;
    if (FAILED(CoCreateInstance(classId, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&rawDialog)))) return failure;
    const ComPtr<IFileDialog> dialog(rawDialog);
    FILEOPENDIALOGOPTIONS flags{};
    if (FAILED(dialog->GetOptions(&flags))) return failure;
    flags |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
    flags |= options.batch ? (FOS_PICKFOLDERS | FOS_FILEMUSTEXIST)
                           : (FOS_OVERWRITEPROMPT | FOS_NODEREFERENCELINKS | FOS_STRICTFILETYPES);
    if (FAILED(dialog->SetOptions(flags))) return failure;
    dialog->SetTitle(wide(options.title));

    ComPtr<IFileDialogCustomize> controls;
    if (options.batch) {
        dialog->SetOkButtonLabel(wide(options.exportLabel));
        // Folder pickers do not support native file-type filters.
        IFileDialogCustomize* rawControls = nullptr;
        if (FAILED(dialog->QueryInterface(IID_PPV_ARGS(&rawControls)))) return failure;
        controls.reset(rawControls);
        if (FAILED(controls->StartVisualGroup(formatGroup, wide(formatLabel()))) ||
            FAILED(controls->AddComboBox(formatCombo))) return failure;
        for (qsizetype index = 0; index < options.formats.size(); ++index) {
            const QString label = formatName(options.formats.at(index));
            if (FAILED(controls->AddControlItem(formatCombo, static_cast<DWORD>(index), wide(label)))) return failure;
        }
        if (FAILED(controls->EndVisualGroup()) ||
            FAILED(controls->SetSelectedControlItem(formatCombo, 0))) return failure;
    } else {
        QStringList names;
        QStringList patterns;
        for (const QString& extension : options.formats) {
            names.append(formatName(extension));
            patterns.append(extension == QStringLiteral("jpg") ? QStringLiteral("*.jpg;*.jpeg")
                                                               : QStringLiteral("*.") + extension);
        }
        std::vector<COMDLG_FILTERSPEC> filters;
        filters.reserve(static_cast<std::size_t>(options.formats.size()));
        for (qsizetype index = 0; index < options.formats.size(); ++index) {
            filters.push_back({wide(names.at(index)), wide(patterns.at(index))});
        }
        if (FAILED(dialog->SetFileTypes(static_cast<UINT>(filters.size()), filters.data())) ||
            FAILED(dialog->SetFileTypeIndex(1)) ||
            FAILED(dialog->SetDefaultExtension(wide(options.formats.first()))) ||
            FAILED(dialog->SetFileName(wide(options.fileName)))) return failure;
    }

    IShellItem* rawFolder = nullptr;
    const QString nativeDirectory = QDir::toNativeSeparators(options.directory);
    if (!nativeDirectory.isEmpty() &&
        SUCCEEDED(SHCreateItemFromParsingName(wide(nativeDirectory), nullptr, IID_PPV_ARGS(&rawFolder)))) {
        const ComPtr<IShellItem> folder(rawFolder);
        dialog->SetFolder(folder.get());
    }

    const HRESULT shown = dialog->Show(parent ? reinterpret_cast<HWND>(parent->winId()) : nullptr);
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    if (FAILED(shown)) return failure;

    qsizetype selected = 0;
    if (controls) {
        DWORD item = 0;
        if (FAILED(controls->GetSelectedControlItem(formatCombo, &item))) return failure;
        selected = static_cast<qsizetype>(item);
    } else {
        UINT fileType = 0;
        if (FAILED(dialog->GetFileTypeIndex(&fileType)) || fileType == 0) return failure;
        selected = static_cast<qsizetype>(fileType - 1);
    }
    if (selected >= options.formats.size()) return failure;
    IShellItem* rawResult = nullptr;
    if (FAILED(dialog->GetResult(&rawResult))) return failure;
    const ComPtr<IShellItem> result(rawResult);
    LPWSTR rawPath = nullptr;
    if (FAILED(result->GetDisplayName(SIGDN_FILESYSPATH, &rawPath))) return failure;
    const QUrl path = QUrl::fromLocalFile(QString::fromWCharArray(rawPath));
    CoTaskMemFree(rawPath);
    return {path, options.formats.at(selected)};
}
#endif

#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
QString matchLinuxFormat(const QString& chosenPath, const QStringList& formats) {
    QString suffix = QFileInfo(chosenPath).suffix().toLower();
    if (suffix == QStringLiteral("jpeg")) suffix = QStringLiteral("jpg");
    if (suffix == QStringLiteral("tiff")) suffix = QStringLiteral("tif");
    for (const QString& candidate : formats) {
        if (candidate.compare(suffix, Qt::CaseInsensitive) == 0) {
            return candidate;
        }
    }
    return formats.first();
}

void showLinuxPickerAsync(const ImageExportPickerOptions& options,
                          std::function<void(ImageExportPickerResult)> finished) {
    const QString zenity = QStandardPaths::findExecutable(QStringLiteral("zenity"));
    const QString kdialog = zenity.isEmpty()
        ? QStandardPaths::findExecutable(QStringLiteral("kdialog"))
        : QString{};
    if (zenity.isEmpty() && kdialog.isEmpty()) {
        deliverAsync(std::move(finished), {{}, {}, true});
        return;
    }

    auto* process = new QProcess(QCoreApplication::instance());
    const QString initialDir = options.directory.isEmpty() ? QDir::homePath() : options.directory;
    QString program;
    QStringList args;
    if (!zenity.isEmpty()) {
        program = zenity;
        args << QStringLiteral("--file-selection");
        if (!options.title.isEmpty()) {
            args << QStringLiteral("--title=%1").arg(options.title);
        }
        if (options.batch) {
            args << QStringLiteral("--directory")
                 << QStringLiteral("--filename=%1/").arg(QDir::cleanPath(initialDir));
        } else {
            const QString initialFile = QDir(initialDir).filePath(options.fileName);
            args << QStringLiteral("--save") << QStringLiteral("--confirm-overwrite")
                 << QStringLiteral("--filename=%1").arg(initialFile);
            for (const QString& extension : options.formats) {
                const QString pattern = extension == QStringLiteral("jpg")
                    ? QStringLiteral("*.jpg *.jpeg")
                    : QStringLiteral("*.%1").arg(extension);
                args << QStringLiteral("--file-filter=%1 | %2").arg(formatName(extension), pattern);
            }
        }
    } else {
        program = kdialog;
        if (!options.title.isEmpty()) {
            args << QStringLiteral("--title") << options.title;
        }
        if (options.batch) {
            args << QStringLiteral("--getexistingdirectory") << initialDir;
        } else {
            QStringList filters;
            for (const QString& extension : options.formats) {
                const QString pattern = extension == QStringLiteral("jpg")
                    ? QStringLiteral("*.jpg *.jpeg")
                    : QStringLiteral("*.%1").arg(extension);
                filters.append(QStringLiteral("%1 (%2)").arg(formatName(extension), pattern));
            }
            args << QStringLiteral("--getsavefilename")
                 << QDir(initialDir).filePath(options.fileName)
                 << filters.join(QLatin1Char('\n'));
        }
    }

    auto sharedFinished = std::make_shared<std::function<void(ImageExportPickerResult)>>(std::move(finished));
    auto completeOnce = [sharedFinished](ImageExportPickerResult result) {
        if (auto callback = std::exchange(*sharedFinished, nullptr)) {
            callback(std::move(result));
        }
    };

    QObject::connect(process, &QProcess::errorOccurred, process,
                     [process, completeOnce](QProcess::ProcessError) {
        completeOnce({{}, {}, true});
        process->deleteLater();
    });
    QObject::connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), process,
                     [process, options, completeOnce](int exitCode, QProcess::ExitStatus status) {
        const QString output = QString::fromLocal8Bit(process->readAllStandardOutput()).trimmed();
        process->deleteLater();
        if (status != QProcess::NormalExit || exitCode != 0 || output.isEmpty()) {
            completeOnce({});
            return;
        }
        QString selectedPath = output;
        const QString format = options.batch ? options.formats.first()
                                             : matchLinuxFormat(selectedPath, options.formats);
        if (!options.batch && QFileInfo(selectedPath).suffix().isEmpty()) {
            selectedPath += QLatin1Char('.') + format;
        }
        completeOnce({QUrl::fromLocalFile(selectedPath), format});
    });

    process->start(program, args);
}
#endif

} // namespace

void showImageExportPicker(QWindow* parent, const ImageExportPickerOptions& options,
                           std::function<void(ImageExportPickerResult)> finished) {
    if (options.formats.isEmpty()) {
        deliverAsync(std::move(finished), {{}, {}, true});
        return;
    }
#if defined(Q_OS_MACOS)
    if (QGuiApplication::platformName() != QStringLiteral("cocoa")) {
        deliverAsync(std::move(finished), {{}, {}, true});
        return;
    }
    NSOpenPanel* openPanel = options.batch ? [NSOpenPanel openPanel] : nil;
    NSSavePanel* panel = openPanel ? openPanel : [NSSavePanel savePanel];
    panel.title = options.title.toNSString();
    if (!options.directory.isEmpty()) {
        panel.directoryURL = [NSURL fileURLWithPath:options.directory.toNSString() isDirectory:YES];
    }
    panel.canCreateDirectories = YES;
    if (openPanel) {
        openPanel.canChooseDirectories = YES;
        openPanel.canChooseFiles = NO;
        openPanel.allowsMultipleSelection = NO;
        openPanel.prompt = options.exportLabel.toNSString();
    } else {
        panel.nameFieldStringValue = options.fileName.toNSString();
        panel.extensionHidden = YES;
        panel.allowsOtherFileTypes = NO;
    }

    NSTextField* label = [NSTextField labelWithString:formatLabel().toNSString()];
    NSPopUpButton* format = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
    auto* extensions = [NSMutableArray<NSString*> arrayWithCapacity:static_cast<NSUInteger>(options.formats.size())];
    for (const QString& extension : options.formats) {
        [extensions addObject:extension.toNSString()];
        [format addItemWithTitle:formatName(extension).toNSString()];
    }
    [format selectItemAtIndex:0];
    [format setAccessibilityLabel:label.stringValue];
    panel.accessoryView = makeFormatAccessory(label, format, options.batch);

    auto* handler = [LumenExportFormat new];
    handler.extensions = extensions;
    if (openPanel) openPanel.accessoryViewDisclosed = YES;
    else {
        handler.savePanel = panel;
        panel.delegate = handler;
        format.target = handler;
        format.action = @selector(changeFormat:);
        [handler changeFormat:format];
    }

    // Keep the format action target alive until AppKit dismisses the panel.
    auto completion = ^(NSModalResponse response) {
        if (response != NSModalResponseOK) {
            finished({});
            return;
        }
        const NSInteger index = format.indexOfSelectedItem;
        if (index < 0 || static_cast<NSUInteger>(index) >= handler.extensions.count || !panel.URL.isFileURL) {
            finished({{}, {}, true});
            return;
        }
        const QString path = QString::fromNSString(panel.URL.path).normalized(QString::NormalizationForm_C);
        finished({QUrl::fromLocalFile(path), QString::fromNSString(handler.extensions[static_cast<NSUInteger>(index)])});
    };
    NSView* view = parent ? (__bridge NSView*)reinterpret_cast<void*>(parent->winId()) : nil;
    if (view.window) [panel beginSheetModalForWindow:view.window completionHandler:completion];
    else [panel beginWithCompletionHandler:completion];
#elif defined(Q_OS_WIN)
    // Defer invocation to the next event loop turn so Windows matches the
    // non-reentrant asynchronous callback contract used on macOS and Linux.
    if (auto* app = QCoreApplication::instance()) {
        QMetaObject::invokeMethod(
            app,
            [parentGuard = QPointer<QWindow>(parent), options,
             finished = std::move(finished)]() mutable {
                if (finished) finished(showWindowsPicker(parentGuard.data(), options));
            },
            Qt::QueuedConnection);
    } else {
        if (finished) finished(showWindowsPicker(parent, options));
    }
#else
    Q_UNUSED(parent);
    showLinuxPickerAsync(options, std::move(finished));
#endif
}

} // namespace mvpview
