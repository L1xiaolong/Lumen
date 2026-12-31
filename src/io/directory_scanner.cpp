#include "io/directory_scanner.h"

#include "io/supported_image_formats.h"

#include <QCollator>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutexLocker>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <utility>
#include <vector>

#ifdef Q_OS_MACOS
#include <fcntl.h>
#include <sys/attr.h>
#include <sys/stat.h>
#include <sys/vnode.h>
#include <unistd.h>
#elif defined(Q_OS_WIN)
#include "core/platform_path.h"
#include <qt_windows.h>
#elif defined(Q_OS_LINUX)
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace mvpview {
namespace {

constexpr int kScanBatchSize = 192;

// Locale-derived ASCII character order table (built once from QCollator) so natural sorting of
// standard ASCII filenames runs inline without allocating 10,000+ ICU QCollatorSortKey objects.
const std::array<uint8_t, 128>& asciiCollatorRanks() {
    static const std::array<uint8_t, 128> ranks = [] {
        QCollator collator;
        collator.setNumericMode(true);
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        std::array<int, 128> order{};
        for (int i = 0; i < 128; ++i) order[static_cast<std::size_t>(i)] = i;
        std::stable_sort(order.begin(), order.end(), [&collator](int a, int b) {
            const QChar ca(a >= 'A' && a <= 'Z' ? a - 'A' + 'a' : a);
            const QChar cb(b >= 'A' && b <= 'Z' ? b - 'A' + 'a' : b);
            return collator.compare(QStringView(&ca, 1), QStringView(&cb, 1)) < 0;
        });
        std::array<uint8_t, 128> table{};
        uint8_t rank = 0;
        for (std::size_t i = 0; i < 128; ++i) {
            if (i > 0) {
                const int prev = order[i - 1];
                const int curr = order[i];
                const QChar cp(prev >= 'A' && prev <= 'Z' ? prev - 'A' + 'a' : prev);
                const QChar cc(curr >= 'A' && curr <= 'Z' ? curr - 'A' + 'a' : curr);
                if (collator.compare(QStringView(&cp, 1), QStringView(&cc, 1)) != 0) {
                    ++rank;
                }
            }
            table[static_cast<std::size_t>(order[i])] = rank;
        }
        return table;
    }();
    return ranks;
}

inline bool isAsciiDigit(char16_t c) noexcept {
    return c >= u'0' && c <= u'9';
}

// Fast natural case-insensitive comparison matching QCollator(numericMode=true, CaseInsensitive)
// on ASCII filenames, seamlessly falling back to QCollator::compare for any non-ASCII character.
int fastNaturalCompareImpl(const QString& a, const QString& b, const QCollator& collator) {
    const auto& ranks = asciiCollatorRanks();
    const QChar* pa = a.constData();
    const QChar* pb = b.constData();
    const qsizetype la = a.size();
    const qsizetype lb = b.size();
    qsizetype ia = 0;
    qsizetype ib = 0;
    bool deferredLeadingZero = false;
    while (ia < la && ib < lb) {
        const char16_t ca = pa[ia].unicode();
        const char16_t cb = pb[ib].unicode();
        if (ca >= 128 || cb >= 128) {
            return collator.compare(a, b);
        }
        if (isAsciiDigit(ca) && isAsciiDigit(cb)) {
            qsizetype za = ia;
            while (za < la && pa[za].unicode() == u'0') ++za;
            qsizetype ea = za;
            while (ea < la && isAsciiDigit(pa[ea].unicode())) ++ea;
            qsizetype zb = ib;
            while (zb < lb && pb[zb].unicode() == u'0') ++zb;
            qsizetype eb = zb;
            while (eb < lb && isAsciiDigit(pb[eb].unicode())) ++eb;

            const qsizetype sigA = ea - za;
            const qsizetype sigB = eb - zb;
            if (sigA != sigB) return sigA < sigB ? -1 : 1;
            for (qsizetype k = 0; k < sigA; ++k) {
                const char16_t da = pa[za + k].unicode();
                const char16_t db = pb[zb + k].unicode();
                if (da != db) return da < db ? -1 : 1;
            }
            // Defer leading-zero tie breaking until the rest of both strings match,
            // matching ICU QCollator numeric collation order.
            if (ea - ia != eb - ib) deferredLeadingZero = true;
            ia = ea;
            ib = eb;
            continue;
        }
        const uint8_t ra = ranks[ca];
        const uint8_t rb = ranks[cb];
        if (ra != rb) return ra < rb ? -1 : 1;
        ++ia;
        ++ib;
    }
    if (ia == la && ib == lb) {
        return deferredLeadingZero ? collator.compare(a, b) : 0;
    }
    return ia == la ? -1 : 1;
}

QString internFolderType() {
    static const QString folder = QStringLiteral("folder");
    return folder;
}

template <typename EmitRecord>
bool emitBatchIfReady(QVector<ImageFileRecord>& batch, bool& firstBatch,
                      const QElapsedTimer& firstBatchTimer,
                      const EmitRecord& publishBatch) {
    if (!publishBatch) return false;
    if (batch.size() >= kScanBatchSize ||
        (firstBatch && (batch.size() >= 32 || firstBatchTimer.elapsed() >= 50))) {
        firstBatch = false;
        publishBatch(std::exchange(batch, {}));
        batch.reserve(kScanBatchSize);
        return true;
    }
    return false;
}

#ifdef Q_OS_MACOS
// Native APFS/HFS+ bulk enumeration via getattrlistbulk(): fetches names, types, flags,
// permissions, mtimes, and file sizes in 256 KiB kernel batches with zero per-file QFileInfo calls.
bool scanMacOsBulk(const QString& directory, DirectoryScanner::Contents contents,
                   const std::shared_ptr<std::atomic_bool>& cancelled,
                   const std::function<void(QVector<ImageFileRecord>)>& publishBatch,
                   QVector<ImageFileRecord>& result) {
    const QByteArray nativeDir = QFile::encodeName(directory);
    const int fd = ::open(nativeDir.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return false;

    struct attrlist attrList{};
    attrList.bitmapcount = ATTR_BIT_MAP_COUNT;
    attrList.commonattr = ATTR_CMN_RETURNED_ATTRS | ATTR_CMN_NAME | ATTR_CMN_OBJTYPE |
                          ATTR_CMN_MODTIME | ATTR_CMN_FLAGS | ATTR_CMN_USERACCESS;
    attrList.fileattr = (contents == DirectoryScanner::Contents::WorkspaceEntries)
                            ? ATTR_FILE_DATALENGTH : 0;

    QString dirPrefix = QDir(directory).absolutePath();
    if (!dirPrefix.endsWith(QLatin1Char('/'))) dirPrefix.append(QLatin1Char('/'));

    std::vector<char> buffer(256 * 1024);
    QVector<ImageFileRecord> batch;
    if (publishBatch) batch.reserve(kScanBatchSize);
    QElapsedTimer firstBatchTimer;
    firstBatchTimer.start();
    bool firstBatch = true;
    const QString folderType = internFolderType();

    bool supported = true;
    for (;;) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) {
            ::close(fd);
            result.clear();
            return true;
        }
        const int entryCount = ::getattrlistbulk(fd, &attrList, buffer.data(), buffer.size(), 0);
        if (entryCount == 0) break;
        if (entryCount < 0) {
            if (errno == EINTR) continue;
            supported = false;
            break;
        }

        const char* entryPtr = buffer.data();
        const char* const bufEnd = buffer.data() + buffer.size();
        for (int i = 0; i < entryCount; ++i) {
            if (entryPtr + sizeof(uint32_t) > bufEnd) {
                supported = false;
                break;
            }
            uint32_t entryLength = 0;
            std::memcpy(&entryLength, entryPtr, sizeof(entryLength));
            if (entryLength < sizeof(uint32_t) || entryPtr + entryLength > bufEnd) {
                supported = false;
                break;
            }
            const char* cursor = entryPtr + sizeof(uint32_t);
            const char* const entryEnd = entryPtr + entryLength;
            entryPtr = entryEnd;

            if (cursor + sizeof(attribute_set_t) > entryEnd) continue;
            attribute_set_t returned{};
            std::memcpy(&returned, cursor, sizeof(returned));
            cursor += sizeof(returned);

            std::string_view nameView;
            if (returned.commonattr & ATTR_CMN_NAME) {
                if (cursor + sizeof(attrreference_t) > entryEnd) continue;
                const char* refBase = cursor;
                attrreference_t nameRef{};
                std::memcpy(&nameRef, cursor, sizeof(nameRef));
                cursor += sizeof(nameRef);
                const char* nameStart = refBase + nameRef.attr_dataoffset;
                if (nameStart >= refBase && nameStart + nameRef.attr_length <= entryEnd &&
                    nameRef.attr_length > 0) {
                    std::size_t len = nameRef.attr_length;
                    while (len > 0 && nameStart[len - 1] == '\0') --len;
                    nameView = std::string_view(nameStart, len);
                }
            }

            fsobj_type_t objType = VNON;
            if (returned.commonattr & ATTR_CMN_OBJTYPE) {
                if (cursor + sizeof(objType) > entryEnd) continue;
                std::memcpy(&objType, cursor, sizeof(objType));
                cursor += sizeof(objType);
            }

            struct timespec modTime{};
            if (returned.commonattr & ATTR_CMN_MODTIME) {
                if (cursor + sizeof(modTime) > entryEnd) continue;
                std::memcpy(&modTime, cursor, sizeof(modTime));
                cursor += sizeof(modTime);
            }

            uint32_t flags = 0;
            if (returned.commonattr & ATTR_CMN_FLAGS) {
                if (cursor + sizeof(flags) > entryEnd) continue;
                std::memcpy(&flags, cursor, sizeof(flags));
                cursor += sizeof(flags);
            }

            uint32_t accessMask = R_OK;
            if (returned.commonattr & ATTR_CMN_USERACCESS) {
                if (cursor + sizeof(accessMask) > entryEnd) continue;
                std::memcpy(&accessMask, cursor, sizeof(accessMask));
                cursor += sizeof(accessMask);
            }

            off_t fileSize = 0;
            if (returned.fileattr & ATTR_FILE_DATALENGTH) {
                if (cursor + sizeof(fileSize) <= entryEnd) {
                    std::memcpy(&fileSize, cursor, sizeof(fileSize));
                }
            }

            if (nameView.empty() || nameView[0] == '.') continue;
            if ((flags & UF_HIDDEN) != 0) continue;
            if ((accessMask & R_OK) == 0) continue;

            const bool isDir = (objType == VDIR);
            const bool isReg = (objType == VREG);
            if (!isDir && !isReg) continue; // Skip symlinks, sockets, fifos, devices.
            if (isDir && contents == DirectoryScanner::Contents::ImagesOnly) continue;

            QString fileType;
            if (isDir) {
                fileType = folderType;
            } else if (!hasSupportedImageSuffixUtf8(nameView, &fileType)) {
                continue;
            }

            ImageFileRecord record{};
            record.fileName = QString::fromUtf8(nameView.data(), static_cast<qsizetype>(nameView.size()));
            record.path = dirPrefix + record.fileName;
            if (contents == DirectoryScanner::Contents::WorkspaceEntries) {
                record.isDirectory = isDir;
                record.fileSize = isDir ? 0 : static_cast<qint64>(fileSize);
                const qint64 mtimeMs = static_cast<qint64>(modTime.tv_sec) * 1000 +
                                       static_cast<qint64>(modTime.tv_nsec) / 1'000'000;
                record.modifiedAt = QDateTime::fromMSecsSinceEpoch(mtimeMs);
                record.fileType = std::move(fileType);
            }
            if (publishBatch) {
                batch.push_back(record);
                emitBatchIfReady(batch, firstBatch, firstBatchTimer, publishBatch);
            }
            result.push_back(std::move(record));
        }
        if (!supported) break;
    }

    ::close(fd);
    if (!supported) {
        result.clear();
        return false;
    }
    if (publishBatch && !batch.isEmpty()) publishBatch(std::move(batch));
    return true;
}
#endif

#ifdef Q_OS_WIN
qint64 fileTimeToEpochMs(const FILETIME& ft) noexcept {
    ULARGE_INTEGER uli;
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    constexpr quint64 kEpochDiff100ns = 116444736000000000ULL;
    if (uli.QuadPart < kEpochDiff100ns) return 0;
    return static_cast<qint64>((uli.QuadPart - kEpochDiff100ns) / 10000ULL);
}

bool scanWindowsBulk(const QString& directory, DirectoryScanner::Contents contents,
                     const std::shared_ptr<std::atomic_bool>& cancelled,
                     const std::function<void(QVector<ImageFileRecord>)>& publishBatch,
                     QVector<ImageFileRecord>& result) {
    QString dirPrefix = QDir(directory).absolutePath();
    if (!dirPrefix.endsWith(QLatin1Char('/'))) dirPrefix.append(QLatin1Char('/'));
    QString pattern = PlatformPath::toWin32LongPath(dirPrefix);
    if (!pattern.endsWith(QLatin1Char('\\'))) pattern.append(QLatin1Char('\\'));
    pattern.append(QLatin1Char('*'));

    WIN32_FIND_DATAW data{};
    HANDLE handle = FindFirstFileExW(reinterpret_cast<LPCWSTR>(pattern.utf16()),
                                     FindExInfoBasic, &data, FindExSearchNameMatch,
                                     nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (handle == INVALID_HANDLE_VALUE) {
        return GetLastError() == ERROR_FILE_NOT_FOUND;
    }

    QVector<ImageFileRecord> batch;
    if (publishBatch) batch.reserve(kScanBatchSize);
    QElapsedTimer firstBatchTimer;
    firstBatchTimer.start();
    bool firstBatch = true;
    const QString folderType = internFolderType();

    do {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) {
            FindClose(handle);
            result.clear();
            return true;
        }
        const wchar_t* wname = data.cFileName;
        if (!wname[0] || wname[0] == L'.') continue;
        if ((data.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
            continue;
        }
        const bool isDir = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (isDir && contents == DirectoryScanner::Contents::ImagesOnly) continue;

        const QString fileName = QString::fromWCharArray(wname);
        QString fileType;
        if (isDir) {
            fileType = folderType;
        } else {
            if (!hasSupportedImageSuffix(QStringView(fileName))) continue;
            const qsizetype dot = fileName.lastIndexOf(QLatin1Char('.'));
            fileType = dot >= 0 ? fileName.mid(dot + 1).toLower() : QString{};
        }

        ImageFileRecord record{};
        record.fileName = fileName;
        record.path = dirPrefix + fileName;
        if (contents == DirectoryScanner::Contents::WorkspaceEntries) {
            record.isDirectory = isDir;
            const quint64 size = (static_cast<quint64>(data.nFileSizeHigh) << 32) |
                                 static_cast<quint64>(data.nFileSizeLow);
            record.fileSize = isDir ? 0 : static_cast<qint64>(size);
            record.modifiedAt = QDateTime::fromMSecsSinceEpoch(fileTimeToEpochMs(data.ftLastWriteTime));
            record.fileType = std::move(fileType);
        }
        if (publishBatch) {
            batch.push_back(record);
            emitBatchIfReady(batch, firstBatch, firstBatchTimer, publishBatch);
        }
        result.push_back(std::move(record));
    } while (FindNextFileW(handle, &data) != 0);

    FindClose(handle);
    if (publishBatch && !batch.isEmpty()) publishBatch(std::move(batch));
    return true;
}
#endif

#ifdef Q_OS_LINUX
bool scanLinuxBulk(const QString& directory, DirectoryScanner::Contents contents,
                   const std::shared_ptr<std::atomic_bool>& cancelled,
                   const std::function<void(QVector<ImageFileRecord>)>& publishBatch,
                   QVector<ImageFileRecord>& result) {
    const QByteArray nativeDir = QFile::encodeName(directory);
    DIR* dir = ::opendir(nativeDir.constData());
    if (!dir) return false;
    const int dirFd = ::dirfd(dir);

    QString dirPrefix = QDir(directory).absolutePath();
    if (!dirPrefix.endsWith(QLatin1Char('/'))) dirPrefix.append(QLatin1Char('/'));

    QVector<ImageFileRecord> batch;
    if (publishBatch) batch.reserve(kScanBatchSize);
    QElapsedTimer firstBatchTimer;
    firstBatchTimer.start();
    bool firstBatch = true;
    const QString folderType = internFolderType();

    while (struct dirent* ent = ::readdir(dir)) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) {
            ::closedir(dir);
            result.clear();
            return true;
        }
        const std::string_view nameView(ent->d_name);
        if (nameView.empty() || nameView[0] == '.') continue;
        if (ent->d_type == DT_LNK) continue;

        bool isDir = (ent->d_type == DT_DIR);
        bool isReg = (ent->d_type == DT_REG);
        QString fileType;
        if (isReg) {
            if (!hasSupportedImageSuffixUtf8(nameView, &fileType)) continue;
        } else if (isDir) {
            if (contents == DirectoryScanner::Contents::ImagesOnly) continue;
            fileType = folderType;
        }

        struct stat st{};
        if (::fstatat(dirFd, ent->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) continue;
        if (S_ISLNK(st.st_mode)) continue;
        isDir = S_ISDIR(st.st_mode);
        isReg = S_ISREG(st.st_mode);
        if (!isDir && !isReg) continue;
        if (isDir && contents == DirectoryScanner::Contents::ImagesOnly) continue;
        if (::faccessat(dirFd, ent->d_name, R_OK, 0) != 0) continue;
        if (!isDir && fileType.isEmpty() && !hasSupportedImageSuffixUtf8(nameView, &fileType)) {
            continue;
        }
        if (isDir) fileType = folderType;

        ImageFileRecord record{};
        record.fileName = QString::fromUtf8(nameView.data(), static_cast<qsizetype>(nameView.size()));
        record.path = dirPrefix + record.fileName;
        if (contents == DirectoryScanner::Contents::WorkspaceEntries) {
            record.isDirectory = isDir;
            record.fileSize = isDir ? 0 : static_cast<qint64>(st.st_size);
            const qint64 mtimeMs = static_cast<qint64>(st.st_mtim.tv_sec) * 1000 +
                                   static_cast<qint64>(st.st_mtim.tv_nsec) / 1'000'000;
            record.modifiedAt = QDateTime::fromMSecsSinceEpoch(mtimeMs);
            record.fileType = std::move(fileType);
        }
        if (publishBatch) {
            batch.push_back(record);
            emitBatchIfReady(batch, firstBatch, firstBatchTimer, publishBatch);
        }
        result.push_back(std::move(record));
    }

    ::closedir(dir);
    if (publishBatch && !batch.isEmpty()) publishBatch(std::move(batch));
    return true;
}
#endif

} // namespace

DirectoryScanner::DirectoryScanner(QObject* parent)
    : QObject(parent), dispatchGuard_(std::make_shared<DispatchGuard>()) {
    dispatchGuard_->target = this;
    pool_.setMaxThreadCount(1);
    pool_.setExpiryTimeout(10'000);
}

DirectoryScanner::~DirectoryScanner() {
    {
        const QMutexLocker lock(&dispatchGuard_->mutex);
        dispatchGuard_->target = nullptr;
    }
    cancel();
    pool_.waitForDone();
}

void DirectoryScanner::cancel() {
    if (currentCancel_) currentCancel_->store(true, std::memory_order_relaxed);
    if (batchCredits_) batchCredits_->release(8);
    pool_.clear(); // Superseded scans must not accumulate behind a slow filesystem call.
}

void DirectoryScanner::acknowledgeBatch(quint64 generation) {
    if (generation == generation_ && batchCredits_) batchCredits_->release();
}

quint64 DirectoryScanner::scanAsync(const QString& directory, Contents contents) {
    cancel();
    const quint64 generation = ++generation_;
    const CancelFlag cancelled = std::make_shared<std::atomic_bool>(false);
    currentCancel_ = cancelled;
    const auto credits = batchBackpressure_ ? std::make_shared<QSemaphore>(8) : nullptr;
    batchCredits_ = credits;
    const auto guard = dispatchGuard_;
    pool_.start(
        [guard, directory, contents, generation, cancelled, credits] {
            std::function<void(QVector<ImageFileRecord>)> publishBatch;
            if (contents == Contents::WorkspaceEntries) {
                publishBatch = [guard, directory, generation, cancelled, credits](QVector<ImageFileRecord> batch) {
                    if (cancelled->load(std::memory_order_relaxed)) return;
                    if (credits) {
                        while (!credits->tryAcquire(1, 25))
                            if (cancelled->load(std::memory_order_relaxed)) return;
                        if (cancelled->load(std::memory_order_relaxed)) return;
                    }
                    const QMutexLocker lock(&guard->mutex);
                    if (!guard->target || cancelled->load(std::memory_order_relaxed)) return;
                    QMetaObject::invokeMethod(
                        guard->target,
                        [guard, directory, generation, batch = std::move(batch), cancelled] {
                            DirectoryScanner* target = nullptr;
                            {
                                const QMutexLocker invokeLock(&guard->mutex);
                                target = guard->target;
                            }
                            if (target && !cancelled->load(std::memory_order_relaxed)) {
                                emit target->scanBatchReady(directory, batch, generation);
                            }
                        },
                        Qt::QueuedConnection);
                };
            }
            auto files = scanBatched(directory, contents, cancelled, publishBatch);
            if (cancelled->load(std::memory_order_relaxed)) return;
            const QMutexLocker lock(&guard->mutex);
            if (!guard->target || cancelled->load(std::memory_order_relaxed)) return;
            QMetaObject::invokeMethod(
                guard->target,
                [guard, directory, files = std::move(files), generation, cancelled] {
                    DirectoryScanner* target = nullptr;
                    {
                        const QMutexLocker invokeLock(&guard->mutex);
                        target = guard->target;
                    }
                    if (target && !cancelled->load(std::memory_order_relaxed)) {
                        emit target->scanFinished(directory, files, generation);
                    }
                },
                Qt::QueuedConnection);
        },
        0);
    return generation;
}

QVector<ImageFileRecord> DirectoryScanner::scan(const QString& directory) {
    return scanBatched(directory, Contents::WorkspaceEntries, {}, {});
}

QVector<ImageFileRecord> DirectoryScanner::scanBatched(
    const QString& directory, Contents contents, const CancelFlag& cancelled,
    const std::function<void(QVector<ImageFileRecord>)>& publishBatch) {
    QVector<ImageFileRecord> result;
    bool usedNativeBulk = false;
#ifdef Q_OS_MACOS
    usedNativeBulk = scanMacOsBulk(directory, contents, cancelled, publishBatch, result);
#elif defined(Q_OS_WIN)
    usedNativeBulk = scanWindowsBulk(directory, contents, cancelled, publishBatch, result);
#elif defined(Q_OS_LINUX)
    usedNativeBulk = scanLinuxBulk(directory, contents, cancelled, publishBatch, result);
#endif
    if (cancelled && cancelled->load(std::memory_order_relaxed)) return {};

    if (!usedNativeBulk) {
        QVector<ImageFileRecord> batch;
        if (publishBatch) batch.reserve(kScanBatchSize);
        QElapsedTimer firstBatchTimer;
        firstBatchTimer.start();
        bool firstBatch = true;
        const QString folderType = internFolderType();
        const auto entries = contents == Contents::ImagesOnly ? QDir::Files : QDir::AllEntries;
        QDirIterator iterator(directory,
                              entries | QDir::Readable | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                              QDirIterator::NoIteratorFlags);
        while (iterator.hasNext()) {
            if (cancelled && cancelled->load(std::memory_order_relaxed)) return {};
            const QFileInfo info = iterator.nextFileInfo();
            if (!isBrowsableEntry(info)) continue;
            if (!info.isDir() && (!info.isFile() || !hasSupportedImageSuffix(info.fileName()))) {
                continue;
            }
            ImageFileRecord record{};
            record.path = info.absoluteFilePath();
            record.fileName = info.fileName();
            if (contents == Contents::WorkspaceEntries) {
                record.isDirectory = info.isDir();
                record.fileSize = record.isDirectory ? 0 : info.size();
                record.modifiedAt = info.lastModified();
                record.fileType = record.isDirectory ? folderType : info.suffix().toLower();
            }
            if (publishBatch) {
                batch.push_back(record);
                emitBatchIfReady(batch, firstBatch, firstBatchTimer, publishBatch);
            }
            result.push_back(std::move(record));
        }
        if (publishBatch && !batch.isEmpty()) publishBatch(std::move(batch));
    }

    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(result.begin(), result.end(), [&collator](const auto& left, const auto& right) {
        if (left.isDirectory != right.isDirectory) {
            return left.isDirectory;
        }
        return DirectoryScanner::fastNaturalCompare(left.fileName, right.fileName, collator) < 0;
    });
    return result;
}

int DirectoryScanner::fastNaturalCompare(const QString& a, const QString& b,
                                         const QCollator& collator) {
    return fastNaturalCompareImpl(a, b, collator);
}

bool DirectoryScanner::isSupportedImageFile(const QString& path) {
    const QFileInfo info(path);
    if (!isBrowsableEntry(info) || !info.isFile()) {
        return false;
    }
    return hasSupportedImageSuffix(info.fileName());
}

bool DirectoryScanner::isBrowsableEntry(const QFileInfo& info) {
    const QString name = info.fileName();
    return info.exists() && name != QStringLiteral(".") && name != QStringLiteral("..") &&
           !name.startsWith(QLatin1Char('.')) && !info.isHidden() && !info.isSymLink() &&
           info.isReadable();
}

} // namespace mvpview
