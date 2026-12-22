#pragma once

#include "core/platform_path.h"

#include <QFile>
#include <QFileInfo>
#include <QString>

#include <exiv2/basicio.hpp>
#include <exiv2/error.hpp>

#include <algorithm>
#include <cstdio>
#include <limits>
#include <string>

namespace mvpview {

// Read-only streaming Exiv2::BasicIo backed by QFile.
// Avoids Exiv2's narrow CRT fopen() ANSI code-page issues on Windows and
// eliminates whole-file readAll() allocations: reads stream on demand and
// mmap() delegates to OS virtual memory mapping (QFile::map).
class QFileExiv2Io final : public Exiv2::BasicIo {
  public:
    explicit QFileExiv2Io(const QString& path)
        : filePath_(PlatformPath::toWin32LongPath(path)),
          utf8Path_(QFile::encodeName(path).toStdString()),
          file_(filePath_) {}

    ~QFileExiv2Io() override {
        close();
    }

    int open() override {
        if (file_.isOpen()) {
            eof_ = false;
            error_ = 0;
            return file_.seek(0) ? 0 : 1;
        }
        if (!file_.open(QIODevice::ReadOnly)) {
            error_ = 1;
            return 1;
        }
        size_ = file_.size();
        eof_ = false;
        error_ = 0;
        return 0;
    }

    int close() override {
        (void)munmap();
        if (file_.isOpen()) {
            file_.close();
        }
        eof_ = false;
        error_ = 0;
        return 0;
    }

    size_t write(const Exiv2::byte*, size_t) override {
        error_ = 1;
        return 0;
    }

    size_t write(Exiv2::BasicIo&) override {
        error_ = 1;
        return 0;
    }

    int putb(Exiv2::byte) override {
        error_ = 1;
        return EOF;
    }

    Exiv2::DataBuf read(size_t rcount) override {
        if (!file_.isOpen() || rcount == 0) {
            return {};
        }
        const qint64 pos = std::max<qint64>(0, file_.pos());
        const qint64 available = std::max<qint64>(0, size_ - pos);
        const size_t clamped = std::min<size_t>(rcount, static_cast<size_t>(available));
        if (clamped == 0) {
            eof_ = true;
            return {};
        }
        Exiv2::DataBuf buffer(clamped);
        const size_t actual = read(buffer.data(), clamped);
        if (actual != clamped) {
            buffer.resize(actual);
        }
        return buffer;
    }

    size_t read(Exiv2::byte* buf, size_t rcount) override {
        if (!file_.isOpen() || !buf || rcount == 0) {
            return 0;
        }
        constexpr size_t kChunkLimit = 64U * 1024U * 1024U;
        size_t total = 0;
        while (total < rcount) {
            const size_t chunk = std::min<size_t>(rcount - total, kChunkLimit);
            const qint64 n = file_.read(reinterpret_cast<char*>(buf + total),
                                        static_cast<qint64>(chunk));
            if (n < 0) {
                error_ = 1;
                break;
            }
            if (n == 0) {
                eof_ = true;
                break;
            }
            total += static_cast<size_t>(n);
        }
        if (total < rcount && file_.atEnd()) {
            eof_ = true;
        }
        return total;
    }

    int getb() override {
        Exiv2::byte value = 0;
        return read(&value, 1) == 1 ? static_cast<int>(value) : EOF;
    }

    void transfer(Exiv2::BasicIo&) override {
        throw Exiv2::Error(Exiv2::ErrorCode::kerFileOpenFailed, utf8Path_, "read-only");
    }

    int seek(int64_t offset, Position pos) override {
        if (!file_.isOpen()) {
            return 1;
        }
        int64_t base = 0;
        switch (pos) {
        case beg:
            base = 0;
            break;
        case cur:
            base = file_.pos();
            break;
        case end:
            base = size_;
            break;
        }
        if ((offset > 0 && base > std::numeric_limits<int64_t>::max() - offset) ||
            (offset < 0 && base < std::numeric_limits<int64_t>::min() - offset)) {
            return 1;
        }
        const int64_t target = base + offset;
        if (target < 0) {
            return 1;
        }
        if (!file_.seek(static_cast<qint64>(target))) {
            return 1;
        }
        eof_ = false;
        return 0;
    }

    Exiv2::byte* mmap(bool isWriteable = false) override {
        if (isWriteable) {
            throw Exiv2::Error(Exiv2::ErrorCode::kerCallFailed, utf8Path_, "read-only mmap");
        }
        if (!file_.isOpen() && open() != 0) {
            throw Exiv2::Error(Exiv2::ErrorCode::kerFileOpenFailed, utf8Path_, "open");
        }
        if (mapped_) {
            return mapped_;
        }
        if (size_ <= 0) {
            return nullptr;
        }
        mapped_ = file_.map(0, size_, QFileDevice::NoOptions);
        if (!mapped_) {
            throw Exiv2::Error(Exiv2::ErrorCode::kerCallFailed, utf8Path_, "mmap");
        }
        return mapped_;
    }

    int munmap() override {
        if (!mapped_) {
            return 0;
        }
        const bool ok = file_.unmap(mapped_);
        mapped_ = nullptr;
        return ok ? 0 : 1;
    }

    [[nodiscard]] size_t tell() const override {
        if (!file_.isOpen()) {
            return 0;
        }
        return static_cast<size_t>(std::max<qint64>(0, file_.pos()));
    }

    [[nodiscard]] size_t size() const override {
        if (file_.isOpen()) {
            return static_cast<size_t>(std::max<qint64>(0, size_));
        }
        return static_cast<size_t>(std::max<qint64>(0, QFileInfo(filePath_).size()));
    }

    [[nodiscard]] bool isopen() const override {
        return file_.isOpen();
    }

    [[nodiscard]] int error() const override {
        return error_;
    }

    [[nodiscard]] bool eof() const override {
        return eof_;
    }

    [[nodiscard]] const std::string& path() const noexcept override {
        return utf8Path_;
    }

    void populateFakeData() override {}

  private:
    QString filePath_;
    std::string utf8Path_;
    QFile file_;
    qint64 size_ = 0;
    uchar* mapped_ = nullptr;
    int error_ = 0;
    bool eof_ = false;
};

} // namespace mvpview
