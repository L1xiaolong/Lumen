#pragma once

#include "../../third_party/deflate_stream/stream.h"
#include <QFile>
#include <QScopeGuard>
#include <QtEndian>
#include <libdeflate.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <system_error>
#include <thread>
#include <vector>

namespace mvpview::png_preview {

constexpr size_t history = 32768;
constexpr size_t overlap = 128 * 1024;

// Keep the file cursor and compressed scratch buffer local to each worker.
// A shared seek/read lock otherwise serializes hundreds of MB of reads.
struct Input {
    QFile file;
    QByteArray buffer;
};

// Encoders commonly use equal-sized IDAT chunks except for the tail.
// Infer their positions in constant time, then verify every prediction,
// including lengths, tags and CRCs, while the workers read the stream.
struct Chunks {
    QFile& file;
    const QString path;
    qint64 first = 0;
    size_t bytes = 0, total = 0, count = 0;
    quint32 checksum = 0;

    explicit Chunks(QFile& f) : file(f), path(f.fileName()) {}

    bool locate() {
        const qint64 size = file.size();
        if (size < (6 << 20) || size > (384 << 20) || !file.seek(8)) return false;
        uchar header[12];
        while ((first = file.pos()) < size-24 && first < (1<<20)) {
            if (file.read(reinterpret_cast<char*>(header), 8) != 8) return false;
            bytes = qFromBigEndian<quint32>(header);
            if (bytes > size_t(size-first-12)) return false;
            if (!std::memcmp(header+4, "IDAT", 4)) break;
            if (bytes > (1 << 20)) return false;
            const auto data = file.read(qint64(bytes)+4);
            if (size_t(data.size()) != bytes+4 ||
                libdeflate_crc32(libdeflate_crc32(0,header+4,4), data.constData(), bytes) !=
                    qFromBigEndian<quint32>(data.constData()+bytes)) return false;
        }
        if (first >= size-24 || first >= (1<<20) || bytes < 1024 || bytes > (1<<20)) return false;
        const size_t span = size_t(size-first-12);
        count = (span + bytes+11)/(bytes+12);
        const auto tail = span-(count-1)*(bytes+12);
        if (tail < 16 || !file.seek(size-20) || file.read(reinterpret_cast<char*>(header),4) != 4)
            return false;
        checksum = qFromBigEndian<quint32>(header);
        if (!file.seek(size-12) || file.read(reinterpret_cast<char*>(header),12) != 12 ||
            std::memcmp(header, "\0\0\0\0IEND\xae\x42\x60\x82",12)) return false;
        total = span-count*12;
        return total >= (6<<20);
    }

    const uchar* read(size_t begin, size_t end, Input& input) const {
        if (!input.file.isOpen()) {
            input.file.setFileName(path);
            if (!input.file.open(QIODevice::ReadOnly)) return nullptr;
        }
        const size_t start = begin/bytes, limit = (end+bytes-1)/bytes;
        const size_t n = std::min(limit*bytes,total)-start*bytes+(limit-start)*12;
        auto& buffer = input.buffer;
        buffer.resize(qsizetype(n));
        if (!input.file.seek(first + qint64(start*(bytes+12))) ||
            input.file.read(buffer.data(),qint64(n)) != qint64(n)) return nullptr;
        auto* p = reinterpret_cast<uchar*>(buffer.data());
        for (size_t i = start; i < limit; ++i) {
            const auto* tag = p + (i-start)*(bytes+12)+4;
            const auto len = std::min(bytes,total-i*bytes);
            if (qFromBigEndian<quint32>(tag-4) != len || std::memcmp(tag,"IDAT",4) ||
                libdeflate_crc32(0, tag, len+4) != qFromBigEndian<quint32>(tag+4+len)) return nullptr;
            std::memmove(p+(i-start)*bytes, tag+4, len);
        }
        return p + begin%bytes;
    }
};

// A dynamic DEFLATE block starts with a complete code-length alphabet.
// This cheap necessary condition eliminates most speculative starting bits.
// It is not used for validation. The preceding worker must independently
// reach the same block boundary with the exact same 32 KiB dictionary.
inline bool possibleHeader(const uchar* p, int shift) {
    const auto header = qFromLittleEndian<quint32>(p) >> shift;
    if ((header & 7) != 4 || ((header >> 3) & 31) > 29 || ((header >> 8) & 31) > 29)
        return false;
    int sum = 0;
    const int codes = 4 + ((header >> 13) & 15);
    // 19 * 3 = 57 bits start at bit (17 + shift) = byte 2, bit (1 + shift).
    // When shift == 7 (bitOffset == 8), bit 56 lives in p[10] bit 0; stitch it in
    // so valid dynamic Huffman headers with HCLEN == 15 are never truncated.
    const int bitOffset = shift + 1;
    quint64 lengths = qFromLittleEndian<quint64>(p + 2) >> bitOffset;
    if (bitOffset > 7) {
        lengths |= static_cast<quint64>(p[10]) << (64 - bitOffset);
    }
    for (int i = 0; i < codes; ++i, lengths >>= 3) {
        if (const int bits = static_cast<int>(lengths & 7)) sum += 128 >> bits;
        if (sum > 128) return false;
    }
    return sum == 128;
}

struct Part {
    QByteArray bytes;
    size_t begin = 0, end = 0, written = 0, offset = 0;
    quint32 adler = 0;
    bool valid = false;

    const uchar* pixels() const {
        return reinterpret_cast<const uchar*>(bytes.constData()) + history;
    }

    template<class Cancel>
    void decode(const Chunks& chunks, size_t rawSize, std::atomic_size_t& spare,
                size_t index, size_t count, const Cancel& cancelled, Input& input) {
        const size_t total = chunks.total;
        const size_t first = total * index / count, last = total * (index+1) / count;
        const size_t limit = std::min(total, last + 2*overlap);
        const auto* src = chunks.read(first, limit, input);
        if (!src || cancelled()) return;
        size_t start = 16;
        bytes.resize(qsizetype(4*rawSize/(3*count) + 4*overlap));
        auto* out = reinterpret_cast<uchar*>(bytes.data());
        if (!index) {
            if ((src[0]&15) != 8 || src[0] > 120 || (src[1]&32) || qFromBigEndian<quint16>(src)%31) return;
        } else {
            // Decompress a short overlap using dummy history. Only the verified
            // suffix becomes the dictionary. Never publish speculative bytes.
            std::memset(out, 0, history);
            bool found = false;
            for (size_t bit = 0; bit < overlap*4; ++bit) {
                if (!(bit & 4095) && cancelled()) return;
                const size_t pos = bit/8;
                if (!possibleHeader(src+pos, int(bit%8))) continue;
                lumen_range probe{unsigned(bit%8), history, overlap*8-pos*8, 0, 0, 0};
                if (!lumen_inflate_range(&probe, src+pos, limit-first-pos, out, bytes.size()) ||
                    probe.final_block || probe.written < history) continue;
                start = pos*8 + probe.end_bit;
                std::memcpy(out, out+probe.written, history);
                found = true;
                break;
            }
            if (!found) return;
        }
        if (cancelled()) return;
        const size_t pos = start/8;
        const size_t stop = (index+1 == count ? total : last+overlap) - first;
        if (pos >= stop) return;
        const size_t prefix = index ? history : 0;
        lumen_range block{unsigned(start%8), prefix, (stop-pos)*8, 0, 0, 0};
        const auto decodeBlock = [&] {
            return lumen_inflate_range(&block, src+pos, limit-first-pos, out+history-prefix,
                                       bytes.size()-history+prefix);
        };
        if (!decodeBlock()) {
            // Flat areas (e.g. sky) can span many more rows per compressed
            // byte. Allow one retry within the same two-raster memory budget.
            if (!block.end_bit) return;
            const size_t extra = std::min<quint64>(rawSize/3, quint64(bytes.size())*block.stop_bit/block.end_bit);
            auto remaining = spare.load();
            do {
                if (remaining < extra || cancelled()) return;
            } while (!spare.compare_exchange_weak(remaining, remaining-extra));
            bytes.resize(bytes.size()+qsizetype(extra));
            out = reinterpret_cast<uchar*>(bytes.data());
            if (!decodeBlock()) return;
        }
        if (block.written < history || bool(block.final_block) != (index+1 == count)) return;
        begin = first*8 + start;
        end = (first+pos)*8 + block.end_bit;
        written = block.written;
        adler = libdeflate_adler32(1, out+history, written);
        valid = true;
    }
};

template<class Scratch, class Function>
bool run(size_t count, Function task) {
    std::atomic_bool ok = true;
    std::atomic_size_t next{};
    const auto job = [&] {
        try {
            Scratch scratch;
            while (ok) {
                const size_t index = next++;
                if (index >= count) return;
                if (!task(index, scratch)) ok = false;
            }
        } catch (const std::bad_alloc&) { ok = false; }
    };
    try {
        std::vector<std::thread> threads;
        const auto joinThreads = qScopeGuard([&] {
            for (auto& thread : threads) thread.join();
        });
        const auto concurrency = std::min<size_t>({count, 20, std::thread::hardware_concurrency()});
        for (size_t i = 1; i < concurrency; ++i) threads.emplace_back(job);
        job();
    } catch (const std::system_error&) { return false; }
    return ok;
}

template<class Cancel>
bool inflate(QFile& file, size_t rawSize, std::vector<Part>& parts, const Cancel& cancelled) {
    if (rawSize > (640u << 20)) return false;
    Chunks chunks(file);
    if (!chunks.locate()) return false;
    const size_t total = chunks.total;
    // Smaller ranges reduce load imbalance on highly compressible images.
    const size_t rangeBytes = rawSize > 5*total/2 ? (1 << 20) : (2 << 20);
    const size_t count = std::min<size_t>(96, total/rangeBytes);
    if (count < 3) return false;
    parts.resize(count);
    std::atomic_size_t spare{2*rawSize/3};
    if (!run<Input>(count, [&](size_t i, Input& scratch) {
        parts[i].decode(chunks, rawSize, spare, i, count, cancelled, scratch);
        return parts[i].valid;
    })) return false;

    size_t next = 16, bytes = 0;
    quint64 a = 1, b = 0;
    for (size_t i = 0; i < count; ++i) {
        auto& p = parts[i];
        if (p.begin != next || p.written > rawSize-bytes) return false;
        if (i && std::memcmp(p.bytes.constData(), parts[i-1].pixels()+parts[i-1].written-history, history))
            return false;
        next = p.end;
        p.offset = bytes;
        bytes += p.written;
        // Concatenate the Adler-32 checksums of the disjoint output ranges.
        b = (b + (p.adler >> 16) + quint64(p.written)*(a+65520)) % 65521;
        a = (a + (p.adler & 65535) + 65520) % 65521;
    }
    return bytes == rawSize && (next+7)/8 == total-4 &&
           ((b << 16) | a) == chunks.checksum;
}

} // namespace mvpview::png_preview
