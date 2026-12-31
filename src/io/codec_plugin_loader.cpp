#include "io/codec_plugin_loader.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>

#include <memory>

namespace mvpview {
namespace {

QString pluginFileName(const char* baseName) {
#if defined(Q_OS_MACOS)
    return QStringLiteral("%1.dylib").arg(QString::fromLatin1(baseName));
#elif defined(Q_OS_WIN)
    return QStringLiteral("%1.dll").arg(QString::fromLatin1(baseName));
#else
    return QStringLiteral("%1.so").arg(QString::fromLatin1(baseName));
#endif
}

QString locatePlugin(const char* baseName) {
    const QString file = pluginFileName(baseName);
    QStringList directories;
    if (QCoreApplication::instance()) {
        const QString appDir = QCoreApplication::applicationDirPath();
#if defined(Q_OS_MACOS)
        directories.append(QDir::cleanPath(appDir + QStringLiteral("/../PlugIns/codecs")));
#endif
        directories.append(QDir::cleanPath(appDir + QStringLiteral("/codecs")));
    }
#ifdef MVPVIEW_CODEC_PLUGIN_DIR
    directories.append(QStringLiteral(MVPVIEW_CODEC_PLUGIN_DIR));
#endif
    for (const QString& dir : directories) {
        const QString candidate = QDir(dir).filePath(file);
        if (QFileInfo::exists(candidate)) {
            return candidate;
        }
    }
    return {};
}

struct LoadedLibrary {
    QMutex loadMutex;
    std::unique_ptr<QLibrary> library;
    QHash<QByteArray, QFunctionPointer> symbols;
    bool attempted = false;
};

QFunctionPointer resolvePluginSymbol(const char* baseName, const char* symbolName) {
    static QMutex mutex;
    static QHash<QString, std::shared_ptr<LoadedLibrary>> cache;

    const QString key = QString::fromLatin1(baseName);
    std::shared_ptr<LoadedLibrary> slot;
    {
        const QMutexLocker lock(&mutex);
        auto& entry = cache[key];
        if (!entry) entry = std::make_shared<LoadedLibrary>();
        slot = entry;
    }

    // Serialize first load and symbol cache lookup per plugin (different plugins can load
    // concurrently while avoiding repeated dlsym/GetProcAddress calls on hot paths).
    const QMutexLocker loadLock(&slot->loadMutex);
    if (!slot->attempted) {
        slot->attempted = true;
        const QString path = locatePlugin(baseName);
        if (!path.isEmpty()) {
            auto lib = std::make_unique<QLibrary>(path);
            lib->setLoadHints(QLibrary::ResolveAllSymbolsHint);
            if (lib->load()) {
                slot->library = std::move(lib);
            } else {
                qWarning("Failed to load codec plugin %s: %s",
                         qPrintable(path), qPrintable(lib->errorString()));
            }
        }
    }
    if (!slot->library) return nullptr;
    const QByteArray symKey(symbolName);
    const auto found = slot->symbols.constFind(symKey);
    if (found != slot->symbols.cend()) return found.value();
    const QFunctionPointer fn = slot->library->resolve(symbolName);
    if (fn) slot->symbols.insert(symKey, fn);
    return fn;
}

} // namespace

QFunctionPointer resolveCodecPluginSymbol(const char* pluginBaseName, const char* symbolName) {
    return resolvePluginSymbol(pluginBaseName, symbolName);
}

} // namespace mvpview
