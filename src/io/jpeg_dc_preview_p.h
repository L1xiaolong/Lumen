#pragma once

// A baseline JPEG thumbnail needs only the mean (DC) of each 8x8 block.
// libjpeg parses the header. For a single interleaved scan, skip AC values
// in groups instead of allocating and inverse-transforming coefficient blocks.
// Other layouts, truncated streams and malformed tables fall back to libjpeg.
#include <QFile>
#include <QImage>
#include <QScopeGuard>
#include <QtEndian>
#include <algorithm>
#include <array>
#include <jpeglib.h>
#include <system_error>
#include <thread>
#include <vector>

namespace mvpview::jpeg_preview {

struct Bits {
    const uchar* next;
    const uchar* end;
    quint64 word = 0;
    int count = 0;

    bool refill() {
        if (count >= 27) return true;
        if (end - next >= 4) {
            const quint32 chunk = qFromBigEndian<quint32>(next);
            const quint32 inverse = ~chunk;
            if (!((inverse - 0x01010101U) & ~inverse & 0x80808080U)) {
                word |= quint64(chunk) << (32 - count);
                count += 32;
                next += 4;
                return true;
            }
        }
        while (count < 27 && next < end) {
            if (*next == 0xff) {
                if (end - next < 2 || next[1] != 0) break;
                ++next;
                word |= quint64(255) << (56 - count);
            } else {
                word |= quint64(*next) << (56 - count);
            }
            ++next;
            count += 8;
        }
        return count > 0;
    }

    void drop(int n) { word <<= n; count -= n; }

    // Locate the next entropy bit, accounting for stuffed FF 00 pairs.
    qint64 position(const uchar* base) const {
        const auto* p = next;
        for (int n = count; n > 0; n -= 8) {
            --p;
            if (p > base && *p == 0 && p[-1] == 255) --p;
        }
        return (p - base) * 8 + ((8 - count) & 7);
    }
};

struct Table {
    static constexpr int width = 12;
    struct Code { uchar bits = 0, value = 0; };
    std::array<Code, 1 << width> fast{}, single{};
    std::array<int, 17> limit{}, offset{};
    const JHUFF_TBL* table = nullptr;

    bool init(const JHUFF_TBL* source, bool ac) {
        if (!source) return false;
        table = source;
        int code = 0, index = 0;
        for (int n = 1; n <= 16; ++n) {
            code *= 2;
            limit[n] = code + source->bits[n];
            offset[n] = index - code;
            if (limit[n] >= (1 << n) || index + source->bits[n] > 256) return false;
            for (; code < limit[n]; ++code, ++index) {
                const uchar symbol = source->huffval[index];
                if (ac ? ((symbol & 15) > 10 || (!(symbol & 15) && symbol && symbol != 240))
                       : symbol > 11) return false;
                if (n <= width) {
                    const int span = 1 << (width - n);
                    std::fill_n(fast.begin() + code * span, span, Code{uchar(n), symbol});
                }
            }
        }
        if (ac) {
            single = fast;
            for (int i = 0; i < int(fast.size()); ++i) {
                fast[i] = group(i, 0);
            }
        }
        return index != 0;
    }

    // A group records the consumed bits, the number of coefficients crossed
    // and an end-of-block flag in the high bit. An amplitude may extend
    // past the prefix as long as the entire Huffman code is known.
    Code group(int prefix, int used) const {
        int advance = 0;
        while (used < width) {
            const auto c = single[(prefix << used) & (fast.size() - 1)];
            if (!c.bits || used + c.bits > width) break;
            used += c.bits + (c.value & 15);
            if (!c.value) { advance |= 128; break; }
            advance += 1 + (c.value >> 4);
            if (advance >= 63) break;
        }
        return {uchar(used), uchar(advance)};
    }

    Code lookup(quint64 word, int remaining = 0) const {
        const auto prefix = word >> (64 - width);
        const auto c = fast[prefix];
        if (c.bits) {
            // The last non-zero coefficient can end a block without an EOB.
            // Never consume the next block's DC as part of a grouped lookup.
            if (remaining && (c.value & 127) >= remaining) {
                const auto first = single[prefix];
                return {uchar(first.bits + (first.value & 15)), uchar(1 + (first.value >> 4))};
            }
            return c;
        }
        for (int n = width + 1; n <= 16; ++n) {
            const int code = int(word >> (64 - n));
            if (code >= limit[n]) continue;
            const int index = code + offset[n];
            if (index < 0 || index >= 256) return {};
            const auto symbol = table->huffval[index];
            if (!remaining) return {uchar(n), symbol};
            return {uchar(n + (symbol & 15)), uchar(symbol ? 1 + (symbol >> 4) : 128)};
        }
        return {};
    }
};

struct Component {
    const Table* dc;
    const Table* ac;
    int step;
    int previous = 0;
    struct Delta { short diff; uchar bits; uchar advance; };
    static constexpr int width = Table::width;
    std::array<Delta, 1 << width> deltas{};

    // Most chroma blocks have a short DC difference and no AC coefficients.
    // Fold the difference and a complete end-of-block code into one lookup.
    void prepare() {
        for (int i = 0; i < int(deltas.size()); ++i) {
            const quint64 word = quint64(i) << (64 - width);
            const auto c = dc->lookup(word);
            int n = c.bits + c.value;
            if (!c.bits || n > width) continue;
            int diff = 0;
            if (c.value) {
                diff = (i >> (width - n)) & ((1 << c.value) - 1);
                if (diff < (1 << (c.value - 1))) diff -= (1 << c.value) - 1;
            }
            const auto group = ac->group(i, n);
            deltas[i] = {short(diff), group.bits, group.value};
        }
    }

    template<bool relative = false>
    Q_ALWAYS_INLINE int block(Bits& bits) {
        if (!bits.refill()) return -1;
        const auto delta = deltas[bits.word >> (64 - width)];
        if (delta.bits) {
            if (bits.count < delta.bits) return -1;
            bits.drop(delta.bits);
            previous += delta.diff;
        } else {
            const auto c = dc->lookup(bits.word);
            if (!c.bits || bits.count < c.bits + c.value) return -1;
            bits.drop(c.bits);
            if (c.value) {
                int diff = int(bits.word >> (64 - c.value));
                if (diff < (1 << (c.value - 1))) diff -= (1 << c.value) - 1;
                previous += diff;
                bits.drop(c.value);
            }
        }
        constexpr int limit = relative ? 4096 : 2048;
        if (previous < -limit || previous >= limit) return -1;
        int remaining = 63 - delta.advance;
        if (remaining < 0 && !(delta.advance & 128)) return -1;
        while (remaining > 0) {
            if (!bits.refill()) return -1;
            const auto skip = ac->lookup(bits.word, remaining);
            if (!skip.bits || bits.count < skip.bits) return -1;
            bits.drop(skip.bits);
            remaining -= skip.value & 127;
            if (remaining < 0) return -1;
            if (skip.value & 128) break;
        }
        if constexpr (relative) return previous + limit;
        return sample(previous);
    }

    int sample(int dcValue) const {
        return std::clamp(128 + ((dcValue * step + 4) >> 3), 0, 255);
    }
};

// Baseline JPEG can have a single scan with no restart markers. Decode
// overlapping sections independently, with local DC predictors. Only use the
// results when every section agrees on the exact next MCU bit position.
struct Section {
    qint64 begin = -1, end = -1;
    std::vector<short> values;
};

template<class Cancel>
bool readSection(Section& section, const Component* tables, const uchar* data, qint64 length,
                 qint64 from, qint64 to, int luma, int maxUnits, const Cancel& cancelled) {
    Component c[3]{tables[0], tables[1], tables[2]};
    Bits bits{data, data + length};
    const auto reset = [&] { for (auto& item : c) item.previous = 0; };
    const auto unit = [&](short* out) {
        for (int i = 0; i < luma + 2; ++i) {
            const int dc = c[std::max(0, i - luma + 1)].block<true>(bits);
            if (dc < 0) return false;
            if (out) out[i] = short(dc - 4096);
        }
        return true;
    };
    if (from) {
        // A wrong phase normally fails within a few symbols. Bound the search
        // and leave the serial reader in charge if no viable start is found.
        bool found = false;
        for (int trial = 0; trial < 512 && !found; ++trial) {
            const auto* p = data + from - 2048 + trial / 8;
            if (p[-1] == 255) continue;
            bits = Bits{p, data + length};
            if (!bits.refill() || bits.count <= (trial & 7)) continue;
            bits.drop(trial & 7);
            reset();
            while (unit(nullptr)) {
                if (bits.next >= data + from && bits.position(data) >= from * 8) {
                    found = true;
                    break;
                }
            }
            if (cancelled()) return false;
        }
        if (!found) return false;
    }
    section.begin = bits.position(data);
    reset();
    const int stride = luma + 2;
    for (int n = 0; n < maxUnits; ++n) {
        if (!(n & 4095) && cancelled()) return false;
        short dc[6];
        if (!unit(dc)) return false;
        section.values.insert(section.values.end(), dc, dc + stride);
        if (bits.next < data + to) continue;
        if (to == length - 2) {
            if (bits.count >= 8) continue;
        } else if (bits.position(data) < to * 8) continue;
        section.end = bits.position(data);
        return true;
    }
    return false;
}

template<class Cancel>
bool parallelPreview(QImage& result, const Component* tables, const uchar* data, qint64 length,
                     int cols, int rows, const Cancel& cancelled) {
    if (length < (4 << 20) || data[length-2] != 255 || data[length-1] != JPEG_EOI) return false;
    const int count = std::min<int>({8, int(std::thread::hardware_concurrency()/2), int(length >> 20)});
    if (count < 2) return false;
    const int width = result.width(), height = result.height();
    const int across = (width+cols-1)/cols, units = across * ((height+rows-1)/rows);
    const int stride = cols * rows + 2;
    std::vector<Section> sections(count);
    const auto read = [&](int i) {
        try {
            auto& s = sections[i];
            s.values.reserve((units/count + 64) * stride);
            readSection(s, tables, data, length, (length-2)*i/count, (length-2)*(i+1)/count,
                        cols*rows, std::min(units, (8 << 20)/stride), cancelled);
        } catch (const std::bad_alloc&) {}
    };
    try {
        std::vector<std::thread> workers;
        const auto joinWorkers = qScopeGuard([&] {
            for (auto& worker : workers) worker.join();
        });
        for (int i = 1; i < count; ++i) workers.emplace_back(read, i);
        read(0);
    } catch (const std::system_error&) {
        return false;
    }
    qint64 offset = 0;
    size_t total = 0;
    for (const auto& s : sections) {
        if (s.begin != offset || s.end <= offset) return false;
        total += s.values.size();
        offset = s.end;
    }
    if (total != size_t(units)*stride || (offset+7)/8 != length-2) return false;

    int base[3]{};
    int x = 0, y = 0;
    auto* pixels = reinterpret_cast<QRgb*>(result.bits());
    for (const auto& s : sections) {
        for (size_t k = 0; k < s.values.size(); k += stride) {
            const auto* dc = s.values.data()+k;
            const int cb = tables[1].sample(base[1] + dc[stride-2]) - 128;
            const int cr = tables[2].sample(base[2] + dc[stride-1]) - 128;
            const int r = (91881 * cr + 32768) >> 16;
            const int g = (-22554 * cb - 46802 * cr + 32768) >> 16;
            const int b = (116130 * cb + 32768) >> 16;
            for (int j = 0; j < rows && y+j < height; ++j) {
                auto* out = pixels + (y+j)*width + x;
                for (int i = 0; i < cols && x+i < width; ++i) {
                    const int v = tables[0].sample(base[0] + dc[j*cols+i]);
                    out[i] = qRgb(std::clamp(v+r,0,255),std::clamp(v+g,0,255),std::clamp(v+b,0,255));
                }
            }
            if ((x += cols) >= width) {
                if (cancelled()) return false;
                x = 0;
                y += rows;
            }
        }
        for (int i = 0; i < 3; ++i) {
            base[i] += s.values[s.values.size()-3+i];
            if (base[i] < -2048 || base[i] > 2047) return false;
        }
    }
    return true;
}

template<class Cancel>
QImage decode(const jpeg_decompress_struct& jpeg, QFile& file, const Cancel& cancelled) {
    if (jpeg.jpeg_color_space != JCS_YCbCr || jpeg.num_components != 3 ||
        jpeg.comps_in_scan != 3 || jpeg.arith_code || jpeg.progressive_mode ||
        jpeg.data_precision != 8 || jpeg.Ss != 0 || jpeg.Se != 63 || jpeg.Ah || jpeg.Al) return {};
    const int cols = jpeg.comp_info[0].h_samp_factor, rows = jpeg.comp_info[0].v_samp_factor;
    if (cols < 1 || cols > 2 || rows < 1 || rows > 2) return {};
    std::array<Table, NUM_HUFF_TBLS> dc{}, ac{};
    Component components[3]{};
    for (int i = 0; i < 3; ++i) {
        const auto& c = jpeg.comp_info[i];
        if (jpeg.cur_comp_info[i] != &c || (i && (c.h_samp_factor != 1 || c.v_samp_factor != 1)) ||
            unsigned(c.quant_tbl_no) >= NUM_QUANT_TBLS || unsigned(c.dc_tbl_no) >= dc.size() ||
            unsigned(c.ac_tbl_no) >= ac.size()) return {};
        const auto* q = jpeg.quant_tbl_ptrs[c.quant_tbl_no];
        auto& d = dc[c.dc_tbl_no];
        auto& a = ac[c.ac_tbl_no];
        if (!q || !q->quantval[0] || (!d.table && !d.init(jpeg.dc_huff_tbl_ptrs[c.dc_tbl_no], false)) ||
            (!a.table && !a.init(jpeg.ac_huff_tbl_ptrs[c.ac_tbl_no], true))) return {};
        components[i] = {&d, &a, int(q->quantval[0])};
        components[i].prepare();
    }
    const auto offset = file.pos() - qint64(jpeg.src->bytes_in_buffer);
    const auto length = file.size() - offset;
    if (offset < 0 || length < 2 || length > (96LL << 20)) return {};
    // Read the scan in place. Keep libjpeg's buffered file position intact
    // so it can take over immediately when the layout isn't supported.
    auto* start = file.map(offset, length);
    if (!start) return {};
    const auto unmap = qScopeGuard([&] { file.unmap(start); });
    Bits bits{start, start + length};
    const int width = (int(jpeg.image_width) + 7) / 8, height = (int(jpeg.image_height) + 7) / 8;
    QImage result(width, height, QImage::Format_RGB32);
    if (result.isNull()) return {};
    if (!jpeg.restart_interval &&
        parallelPreview(result, components, start, length, cols, rows, cancelled)) return result;
    unsigned untilRestart = jpeg.restart_interval, restart = 0;
    for (int y = 0; y < height; y += rows) {
        if (cancelled()) return {};
        for (int x = 0; x < width; x += cols) {
            if (jpeg.restart_interval && !untilRestart) {
                if (bits.count >= 8 || bits.end - bits.next < 2 || bits.next[0] != 0xff ||
                    bits.next[1] != JPEG_RST0 + (restart++ & 7)) return {};
                bits = Bits{bits.next + 2, bits.end};
                for (auto& c : components) c.previous = 0;
                untilRestart = jpeg.restart_interval;
            }
            if (untilRestart) --untilRestart;
            int luma[4];
            for (int j = 0; j < cols * rows; ++j) {
                luma[j] = components[0].block(bits);
                if (luma[j] < 0) return {};
            }
            const int cb = components[1].block(bits) - 128;
            const int cr = components[2].block(bits) - 128;
            if (cb < -128 || cr < -128) return {};
            const int r = (91881 * cr + 32768) >> 16;
            const int g = (-22554 * cb - 46802 * cr + 32768) >> 16;
            const int b = (116130 * cb + 32768) >> 16;
            for (int j = 0; j < rows && y + j < height; ++j) {
                auto* out = reinterpret_cast<QRgb*>(result.scanLine(y + j));
                for (int i = 0; i < cols && x + i < width; ++i) {
                    const int v = luma[j * cols + i];
                    out[x + i] = qRgb(std::clamp(v+r,0,255), std::clamp(v+g,0,255), std::clamp(v+b,0,255));
                }
            }
        }
    }
    if (bits.count >= 8 || bits.end - bits.next < 2 ||
        bits.next[0] != 0xff || bits.next[1] != JPEG_EOI) return {};
    return result;
}

} // namespace mvpview::jpeg_preview
