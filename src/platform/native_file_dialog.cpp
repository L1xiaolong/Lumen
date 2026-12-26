#include "platform/native_file_dialog.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMetaObject>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QWindow>

#include <atomic>
#include <utility>
#include <vector>

#if defined(Q_OS_MACOS)
#include <AppKit/AppKit.h>
#include <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#endif

namespace mvpview {

namespace {

struct ParsedFilter {
    QString label;
    QStringList patterns;
    QStringList extensions;
    bool allowsAny = false;
};

std::vector<ParsedFilter> parseNameFilters(const QStringList& rawFilters) {
    static const QRegularExpression parensRe(
        QStringLiteral(R"([(\x{FF08}]([^()\x{FF08}\x{FF09}]*)[)\x{FF09}]\s*$)"));
    std::vector<ParsedFilter> result;
    result.reserve(static_cast<std::size_t>(rawFilters.size()));
    for (const QString& entry : rawFilters) {
        const QString trimmed = entry.trimmed();
        if (trimmed.isEmpty()) continue;
        ParsedFilter parsed;
        parsed.label = trimmed;
        const auto match = parensRe.match(trimmed);
        const QString patternBlock = match.hasMatch() ? match.captured(1) : trimmed;
        const QStringList tokens =
            patternBlock.split(QRegularExpression(QStringLiteral(R"([\s;]+)")), Qt::SkipEmptyParts);
        for (const QString& token : tokens) {
            if (token == QStringLiteral("*") || token == QStringLiteral("*.*")) {
                parsed.allowsAny = true;
                parsed.patterns.append(QStringLiteral("*.*"));
            } else if (token.startsWith(QStringLiteral("*."))) {
                const QString ext = token.mid(2).toLower();
                if (!ext.isEmpty()) {
                    parsed.extensions.append(ext);
                    parsed.patterns.append(QStringLiteral("*.") + ext);
                }
            } else {
                parsed.patterns.append(token);
            }
        }
        if (parsed.patterns.isEmpty()) {
            parsed.allowsAny = true;
            parsed.patterns.append(QStringLiteral("*.*"));
        }
        result.push_back(std::move(parsed));
    }
    return result;
}

QString resolvedDirectory(const NativeFileDialogOptions& options) {
    if (options.currentFolder.isLocalFile()) {
        const QString path = options.currentFolder.toLocalFile();
        if (!path.isEmpty() && QFileInfo(path).isDir()) return path;
    } else if (!options.currentFolder.isEmpty()) {
        const QString path = options.currentFolder.toString();
        if (QFileInfo(path).isDir()) return path;
    }
    if (options.initialFile.isLocalFile()) {
        const QFileInfo info(options.initialFile.toLocalFile());
        if (info.dir().exists()) return info.absolutePath();
    }
    return QDir::homePath();
}

QString resolvedInitialFileName(const NativeFileDialogOptions& options) {
    QString fileName;
    if (options.initialFile.isLocalFile()) {
        fileName = QFileInfo(options.initialFile.toLocalFile()).fileName();
    } else if (!options.initialFile.isEmpty()) {
        fileName = QFileInfo(options.initialFile.path()).fileName();
    }
    if (!fileName.isEmpty() && !options.defaultSuffix.isEmpty() &&
        QFileInfo(fileName).suffix().isEmpty()) {
        const QString cleanSuffix = options.defaultSuffix.startsWith(QLatin1Char('.'))
            ? options.defaultSuffix.mid(1)
            : options.defaultSuffix;
        if (!cleanSuffix.isEmpty()) {
            fileName += QLatin1Char('.') + cleanSuffix;
        }
    }
    return fileName;
}

QString ensureDefaultSuffix(QString path, const QString& defaultSuffix) {
    if (path.isEmpty() || defaultSuffix.isEmpty()) return path;
    if (!QFileInfo(path).suffix().isEmpty()) return path;
    const QString cleanSuffix = defaultSuffix.startsWith(QLatin1Char('.'))
        ? defaultSuffix.mid(1)
        : defaultSuffix;
    if (!cleanSuffix.isEmpty()) {
        path += QLatin1Char('.') + cleanSuffix;
    }
    return path;
}

class BasicDialogHandle final : public NativeFileDialogHandle {
public:
    std::atomic<bool> cancelled{false};
    std::function<void()> onCancel;

    void cancel() override {
        if (cancelled.exchange(true)) return;
        if (onCancel) {
            auto callback = std::move(onCancel);
            callback();
        }
    }
};

void deliverAsync(std::function<void(NativeFileDialogResult)> finished,
                  NativeFileDialogResult result) {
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

#if defined(Q_OS_WIN)
struct ComReleaser {
    void operator()(IUnknown* value) const {
        if (value) value->Release();
    }
};

template <typename T>
using ComPtr = std::unique_ptr<T, ComReleaser>;

struct ComInitGuard {
    bool initialized = false;
    ComInitGuard() {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        initialized = (hr == S_OK || hr == S_FALSE);
    }
    ~ComInitGuard() {
        if (initialized) CoUninitialize();
    }
};

std::wstring toWide(const QString& text) {
    return text.toStdWString();
}

NativeFileDialogResult showWindowsDialog(QWindow* parent, const NativeFileDialogOptions& options) {
    ComInitGuard com;
    const bool isSave = options.mode == NativeFileDialogMode::SaveFile;
    IFileDialog* rawDialog = nullptr;
    const HRESULT created = CoCreateInstance(
        isSave ? CLSID_FileSaveDialog : CLSID_FileOpenDialog,
        nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&rawDialog));
    if (FAILED(created) || !rawDialog) return {};
    const ComPtr<IFileDialog> dialog(rawDialog);

    DWORD flags = 0;
    if (SUCCEEDED(dialog->GetOptions(&flags))) {
        flags |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR;
        switch (options.mode) {
        case NativeFileDialogMode::SelectFolder:
            flags |= FOS_PICKFOLDERS | FOS_PATHMUSTEXIST;
            break;
        case NativeFileDialogMode::OpenFiles:
            flags |= FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST;
            break;
        case NativeFileDialogMode::OpenFile:
            flags |= FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST;
            break;
        case NativeFileDialogMode::SaveFile:
            flags |= FOS_OVERWRITEPROMPT | FOS_PATHMUSTEXIST;
            break;
        }
        dialog->SetOptions(flags);
    }

    if (!options.title.isEmpty()) {
        dialog->SetTitle(toWide(options.title).c_str());
    }

    const QString initialDir = QDir::toNativeSeparators(resolvedDirectory(options));
    IShellItem* rawFolder = nullptr;
    if (!initialDir.isEmpty() &&
        SUCCEEDED(SHCreateItemFromParsingName(toWide(initialDir).c_str(), nullptr,
                                              IID_PPV_ARGS(&rawFolder)))) {
        const ComPtr<IShellItem> folder(rawFolder);
        dialog->SetFolder(folder.get());
    }

    std::vector<std::wstring> filterNames;
    std::vector<std::wstring> filterSpecs;
    std::vector<COMDLG_FILTERSPEC> comSpecs;
    if (options.mode != NativeFileDialogMode::SelectFolder) {
        const auto filters = parseNameFilters(options.nameFilters);
        filterNames.reserve(filters.size());
        filterSpecs.reserve(filters.size());
        comSpecs.reserve(filters.size());
        for (const auto& filter : filters) {
            filterNames.push_back(toWide(filter.label));
            filterSpecs.push_back(toWide(filter.patterns.join(QLatin1Char(';'))));
            comSpecs.push_back({filterNames.back().c_str(), filterSpecs.back().c_str()});
        }
        if (!comSpecs.empty()) {
            dialog->SetFileTypes(static_cast<UINT>(comSpecs.size()), comSpecs.data());
            dialog->SetFileTypeIndex(1);
        }
        if (isSave) {
            const QString fileName = resolvedInitialFileName(options);
            if (!fileName.isEmpty()) {
                dialog->SetFileName(toWide(fileName).c_str());
            }
            if (!options.defaultSuffix.isEmpty()) {
                const QString cleanSuffix = options.defaultSuffix.startsWith(QLatin1Char('.'))
                    ? options.defaultSuffix.mid(1)
                    : options.defaultSuffix;
                if (!cleanSuffix.isEmpty()) {
                    dialog->SetDefaultExtension(toWide(cleanSuffix).c_str());
                }
            }
        }
    }

    const HWND owner = parent ? reinterpret_cast<HWND>(parent->winId()) : nullptr;
    const HRESULT shown = dialog->Show(owner);
    if (FAILED(shown)) return {};

    NativeFileDialogResult output;
    if (options.mode == NativeFileDialogMode::OpenFiles) {
        IFileOpenDialog* rawOpen = nullptr;
        if (SUCCEEDED(dialog->QueryInterface(IID_PPV_ARGS(&rawOpen))) && rawOpen) {
            const ComPtr<IFileOpenDialog> openDialog(rawOpen);
            IShellItemArray* rawItems = nullptr;
            if (SUCCEEDED(openDialog->GetResults(&rawItems)) && rawItems) {
                const ComPtr<IShellItemArray> items(rawItems);
                DWORD count = 0;
                if (SUCCEEDED(items->GetCount(&count))) {
                    for (DWORD i = 0; i < count; ++i) {
                        IShellItem* rawItem = nullptr;
                        if (SUCCEEDED(items->GetItemAt(i, &rawItem)) && rawItem) {
                            const ComPtr<IShellItem> item(rawItem);
                            LPWSTR rawPath = nullptr;
                            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &rawPath)) && rawPath) {
                                output.urls.append(QUrl::fromLocalFile(QString::fromWCharArray(rawPath)));
                                CoTaskMemFree(rawPath);
                            }
                        }
                    }
                }
            }
        }
    } else {
        IShellItem* rawItem = nullptr;
        if (SUCCEEDED(dialog->GetResult(&rawItem)) && rawItem) {
            const ComPtr<IShellItem> item(rawItem);
            LPWSTR rawPath = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &rawPath)) && rawPath) {
                QString path = QString::fromWCharArray(rawPath);
                CoTaskMemFree(rawPath);
                if (isSave) {
                    path = ensureDefaultSuffix(std::move(path), options.defaultSuffix);
                }
                output.urls.append(QUrl::fromLocalFile(path));
            }
        }
    }

    output.accepted = !output.urls.isEmpty();
    return output;
}
#endif

#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
void showLinuxDialogAsync(const NativeFileDialogOptions& options,
                          const std::shared_ptr<BasicDialogHandle>& handle,
                          std::function<void(NativeFileDialogResult)> finished) {
    const QString zenity = QStandardPaths::findExecutable(QStringLiteral("zenity"));
    const QString kdialog = zenity.isEmpty()
        ? QStandardPaths::findExecutable(QStringLiteral("kdialog"))
        : QString{};
    if (zenity.isEmpty() && kdialog.isEmpty()) {
        deliverAsync(std::move(finished), {});
        return;
    }

    const QString initialDir = resolvedDirectory(options);
    const auto filters = parseNameFilters(options.nameFilters);
    QString program;
    QStringList args;
    if (!zenity.isEmpty()) {
        program = zenity;
        args << QStringLiteral("--file-selection");
        if (!options.title.isEmpty()) {
            args << QStringLiteral("--title=%1").arg(options.title);
        }
        switch (options.mode) {
        case NativeFileDialogMode::SelectFolder:
            args << QStringLiteral("--directory")
                 << QStringLiteral("--filename=%1/").arg(QDir::cleanPath(initialDir));
            break;
        case NativeFileDialogMode::SaveFile: {
            const QString fileName = resolvedInitialFileName(options);
            const QString initialTarget = fileName.isEmpty()
                ? QDir::cleanPath(initialDir) + QLatin1Char('/')
                : QDir(initialDir).filePath(fileName);
            args << QStringLiteral("--save") << QStringLiteral("--confirm-overwrite")
                 << QStringLiteral("--filename=%1").arg(initialTarget);
            break;
        }
        case NativeFileDialogMode::OpenFiles:
            args << QStringLiteral("--multiple")
                 << QStringLiteral("--separator=\n")
                 << QStringLiteral("--filename=%1/").arg(QDir::cleanPath(initialDir));
            break;
        case NativeFileDialogMode::OpenFile:
            args << QStringLiteral("--filename=%1/").arg(QDir::cleanPath(initialDir));
            break;
        }
        if (options.mode != NativeFileDialogMode::SelectFolder) {
            for (const auto& filter : filters) {
                const QString pattern = filter.allowsAny
                    ? QStringLiteral("*")
                    : filter.patterns.join(QLatin1Char(' '));
                args << QStringLiteral("--file-filter=%1 | %2").arg(filter.label, pattern);
            }
        }
    } else {
        program = kdialog;
        if (!options.title.isEmpty()) {
            args << QStringLiteral("--title") << options.title;
        }
        QStringList kFilters;
        for (const auto& filter : filters) {
            const QString pattern = filter.allowsAny
                ? QStringLiteral("*")
                : filter.patterns.join(QLatin1Char(' '));
            kFilters.append(QStringLiteral("%1 (%2)").arg(filter.label, pattern));
        }
        switch (options.mode) {
        case NativeFileDialogMode::SelectFolder:
            args << QStringLiteral("--getexistingdirectory") << initialDir;
            break;
        case NativeFileDialogMode::SaveFile: {
            const QString fileName = resolvedInitialFileName(options);
            args << QStringLiteral("--getsavefilename")
                 << (fileName.isEmpty() ? initialDir : QDir(initialDir).filePath(fileName));
            if (!kFilters.isEmpty()) args << kFilters.join(QLatin1Char('\n'));
            break;
        }
        case NativeFileDialogMode::OpenFiles:
            args << QStringLiteral("--getopenfilename") << QStringLiteral("--multiple")
                 << QStringLiteral("--separate-output") << initialDir;
            if (!kFilters.isEmpty()) args << kFilters.join(QLatin1Char('\n'));
            break;
        case NativeFileDialogMode::OpenFile:
            args << QStringLiteral("--getopenfilename") << initialDir;
            if (!kFilters.isEmpty()) args << kFilters.join(QLatin1Char('\n'));
            break;
        }
    }

    auto* process = new QProcess(QCoreApplication::instance());
    QPointer<QProcess> processGuard(process);
    handle->onCancel = [processGuard]() {
        if (processGuard && processGuard->state() != QProcess::NotRunning) {
            processGuard->kill();
        }
    };

    auto sharedFinished = std::make_shared<std::function<void(NativeFileDialogResult)>>(std::move(finished));
    auto completeOnce = [sharedFinished, handle](NativeFileDialogResult result) {
        handle->onCancel = nullptr;
        if (auto callback = std::exchange(*sharedFinished, nullptr)) {
            callback(std::move(result));
        }
    };

    QObject::connect(process, &QProcess::errorOccurred, process,
                     [process, completeOnce](QProcess::ProcessError) {
        completeOnce({});
        process->deleteLater();
    });
    QObject::connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), process,
                     [process, options, handle, completeOnce](int exitCode, QProcess::ExitStatus status) {
        const QString stdoutText = QString::fromLocal8Bit(process->readAllStandardOutput());
        process->deleteLater();
        if (handle->cancelled.load() || status != QProcess::NormalExit || exitCode != 0) {
            completeOnce({});
            return;
        }
        NativeFileDialogResult result;
        if (options.mode == NativeFileDialogMode::OpenFiles) {
            const QStringList lines = stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            for (const QString& line : lines) {
                const QString trimmed = line.trimmed();
                if (!trimmed.isEmpty()) result.urls.append(QUrl::fromLocalFile(trimmed));
            }
        } else {
            QString chosen = stdoutText.trimmed();
            if (!chosen.isEmpty()) {
                if (options.mode == NativeFileDialogMode::SaveFile) {
                    chosen = ensureDefaultSuffix(std::move(chosen), options.defaultSuffix);
                }
                result.urls.append(QUrl::fromLocalFile(chosen));
            }
        }
        result.accepted = !result.urls.isEmpty();
        completeOnce(std::move(result));
    });

    process->start(program, args);
}
#endif

} // namespace

std::shared_ptr<NativeFileDialogHandle> showNativeFileDialog(
    QWindow* parent,
    const NativeFileDialogOptions& options,
    std::function<void(NativeFileDialogResult)> finished) {
    auto handle = std::make_shared<BasicDialogHandle>();
    const QString platform = QGuiApplication::platformName();
    if (platform == QStringLiteral("offscreen") || platform == QStringLiteral("minimal")) {
        deliverAsync(std::move(finished), {});
        return handle;
    }

#if defined(Q_OS_MACOS)
    if (platform != QStringLiteral("cocoa")) {
        deliverAsync(std::move(finished), {});
        return handle;
    }
    const bool isSave = options.mode == NativeFileDialogMode::SaveFile;
    NSOpenPanel* openPanel = isSave ? nil : [NSOpenPanel openPanel];
    NSSavePanel* panel = isSave ? [NSSavePanel savePanel] : openPanel;
    if (!options.title.isEmpty()) {
        panel.title = options.title.toNSString();
    }
    const QString initialDir = resolvedDirectory(options);
    if (!initialDir.isEmpty()) {
        panel.directoryURL = [NSURL fileURLWithPath:initialDir.toNSString() isDirectory:YES];
    }

    const auto filters = parseNameFilters(options.nameFilters);
    bool allowsAny = false;
    QStringList extensions;
    for (const auto& filter : filters) {
        if (filter.allowsAny) allowsAny = true;
        for (const QString& ext : filter.extensions) {
            if (!extensions.contains(ext)) extensions.append(ext);
        }
    }
    if (isSave && extensions.isEmpty() && !options.defaultSuffix.isEmpty()) {
        const QString cleanSuffix = options.defaultSuffix.startsWith(QLatin1Char('.'))
            ? options.defaultSuffix.mid(1).toLower()
            : options.defaultSuffix.toLower();
        if (!cleanSuffix.isEmpty()) extensions.append(cleanSuffix);
    }

    if (openPanel) {
        if (options.mode == NativeFileDialogMode::SelectFolder) {
            openPanel.canChooseDirectories = YES;
            openPanel.canChooseFiles = NO;
            openPanel.canCreateDirectories = YES;
            openPanel.allowsMultipleSelection = NO;
        } else {
            openPanel.canChooseDirectories = NO;
            openPanel.canChooseFiles = YES;
            openPanel.allowsMultipleSelection = (options.mode == NativeFileDialogMode::OpenFiles);
            if (!allowsAny && !extensions.isEmpty()) {
                auto* types = [NSMutableArray<UTType*> array];
                for (const QString& ext : extensions) {
                    if (UTType* ut = [UTType typeWithFilenameExtension:ext.toNSString()]) {
                        [types addObject:ut];
                    }
                }
                if (types.count > 0) openPanel.allowedContentTypes = types;
            }
        }
    } else {
        panel.canCreateDirectories = YES;
        const QString fileName = resolvedInitialFileName(options);
        if (!fileName.isEmpty()) {
            panel.nameFieldStringValue = fileName.toNSString();
        }
        if (!extensions.isEmpty()) {
            auto* types = [NSMutableArray<UTType*> array];
            for (const QString& ext : extensions) {
                if (UTType* ut = [UTType typeWithFilenameExtension:ext.toNSString()]) {
                    [types addObject:ut];
                }
            }
            if (types.count > 0) {
                panel.allowedContentTypes = types;
                panel.allowsOtherFileTypes = allowsAny ? YES : NO;
            }
        }
    }

    __weak NSSavePanel* weakPanel = panel;
    handle->onCancel = [weakPanel]() {
        NSSavePanel* activePanel = weakPanel;
        if (activePanel) {
            [activePanel cancel:nil];
        }
    };

    auto sharedFinished = std::make_shared<std::function<void(NativeFileDialogResult)>>(std::move(finished));
    const QString defaultSuffix = options.defaultSuffix;
    auto completion = ^(NSModalResponse response) {
        handle->onCancel = nullptr;
        auto callback = std::exchange(*sharedFinished, nullptr);
        if (!callback) return;
        if (handle->cancelled.load() || response != NSModalResponseOK) {
            callback({});
            return;
        }
        NativeFileDialogResult result;
        if (openPanel && options.mode == NativeFileDialogMode::OpenFiles) {
            for (NSURL* url in openPanel.URLs) {
                if (!url.isFileURL) continue;
                const QString path = QString::fromNSString(url.path).normalized(QString::NormalizationForm_C);
                if (!path.isEmpty()) result.urls.append(QUrl::fromLocalFile(path));
            }
        } else if (panel.URL && panel.URL.isFileURL) {
            QString path = QString::fromNSString(panel.URL.path).normalized(QString::NormalizationForm_C);
            if (isSave) {
                path = ensureDefaultSuffix(std::move(path), defaultSuffix);
            }
            if (!path.isEmpty()) result.urls.append(QUrl::fromLocalFile(path));
        }
        result.accepted = !result.urls.isEmpty();
        callback(std::move(result));
    };

    NSView* view = parent ? (__bridge NSView*)reinterpret_cast<void*>(parent->winId()) : nil;
    if (view && view.window) {
        [panel beginSheetModalForWindow:view.window completionHandler:completion];
    } else {
        [panel beginWithCompletionHandler:completion];
    }
    return handle;
#elif defined(Q_OS_WIN)
    if (auto* app = QCoreApplication::instance()) {
        QMetaObject::invokeMethod(
            app,
            [parentGuard = QPointer<QWindow>(parent), options, handle,
             finished = std::move(finished)]() mutable {
                if (handle->cancelled.load()) {
                    if (finished) finished({});
                    return;
                }
                NativeFileDialogResult result = showWindowsDialog(parentGuard.data(), options);
                if (handle->cancelled.load()) result = {};
                if (finished) finished(std::move(result));
            },
            Qt::QueuedConnection);
    } else if (finished) {
        finished(showWindowsDialog(parent, options));
    }
    return handle;
#else
    Q_UNUSED(parent);
    showLinuxDialogAsync(options, handle, std::move(finished));
    return handle;
#endif
}

} // namespace mvpview
