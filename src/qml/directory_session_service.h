#pragma once

#include "io/directory_scanner.h"

#include <QFutureWatcher>
#include <QList>
#include <QObject>
#include <QPair>
#include <QPromise>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>
#include <QVector>

#include <functional>
#include <memory>
#include <optional>
#include <type_traits>

namespace mvpview {

// Network I/O stays off the UI thread. Injectable access also lets regressions
// simulate an unresponsive redirector without depending on a real network share.
struct NetworkFolderAccess {
    std::function<bool(const QString&)> isRemote;
    std::function<std::optional<QVector<ImageFileRecord>>(const QString&)> read;
};

#ifdef Q_OS_MACOS
enum class DirectoryAccess { Allowed, Denied, Missing, NotDirectory, Unavailable };
#endif

// Shared directory-session utilities extracted from BrowseController:
// OS directory access probing, managed background pool, viewport scroll LRU,
// and drag/drop path identity normalization.
class DirectorySessionService final {
  public:
    static constexpr int kMaxSavedScrollPositions = 12;

    struct ViewportScrollLru {
        QList<QPair<QString, qreal>> entries;
        bool loaded = false;

        void ensureLoaded(const QSettings& settings);
        void touch(const QString& directory, qreal offset, bool appendTail = false);
        qreal lookupAndTouch(const QString& directory);
        void persist() const;
    };

    static ViewportScrollLru& sharedViewportScrollLru();

#ifdef Q_OS_MACOS
    [[nodiscard]] static DirectoryAccess checkDirectoryAccess(const QString& path);
#endif
    [[nodiscard]] static QString startupFallbackDirectory();
    [[nodiscard]] static std::optional<QString> resolveStartupDirectory(const QString& path);
    [[nodiscard]] static std::shared_ptr<const NetworkFolderAccess> defaultNetworkFolderAccess();
    [[nodiscard]] static std::shared_ptr<QThreadPool> directoryAccessPool();
    static void shutdownPools();

    [[nodiscard]] static QStringList localDropPaths(const QList<QUrl>& urls);
    [[nodiscard]] static QString dropPathIdentity(const QString& path);
    [[nodiscard]] static QStringList dragSelectionIdentity(const QStringList& paths);

    template <typename Work, typename OnFinished>
    static void runAccessTask(QObject* context, Work work, OnFinished onFinished) {
        using Result = std::invoke_result_t<Work>;
        auto* watcher = new QFutureWatcher<Result>(context);
        QObject::connect(watcher, &QFutureWatcher<Result>::finished, context,
                         [watcher, onFinished = std::move(onFinished)]() mutable {
                             watcher->deleteLater();
                             onFinished(watcher->future().takeResult());
                         });
        QPromise<Result> promise;
        watcher->setFuture(promise.future());
        auto task = [work = std::move(work), promise = std::move(promise)]() mutable {
            promise.start();
            promise.addResult(work());
            promise.finish();
        };
        if (auto pool = directoryAccessPool()) {
            pool->start(std::move(task));
        } else {
            task();
        }
    }
};

} // namespace mvpview
